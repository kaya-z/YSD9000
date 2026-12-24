/* SPDX-License-Identifier: MIT */
/*
 * kernel.c - the MK09 microkernel (portable part)
 *
 * What the kernel does:  tasks (a fixed table), a priority scheduler with round robin
 * time slices, synchronous message passing (send, receive, call, reply), asynchronous
 * notifications, sleeping, the tick of the timer, memory regions of the tasks and the
 * copying of bulk data between a client and the server that serves it.
 *
 * What it does not do: console, disk, files, programs - those are servers (servers/).
 *
 * The kernel runs to completion with interrupts disabled, on its own stack.  A task is
 * suspended with its registers saved on its own stack; 'sp' in the task table points to
 * them (struct frame, see arch.h).  Machine dependent things are in arch.h / entry.s and
 * bsp.h.
 *
 * YSD9000 port: every task has its own address space (arch.c); the kernel reaches a task's memory
 * only through arch_from_user() / arch_to_user() / arch_xcopy() (arch.h), so the checks below are the
 * same as on a flat machine.
 */
#include "types.h"
#include "mk09.h"
#include "sysnum.h"
#include "arch.h"
#include "bsp.h"
#include "memmap.h"

#ifndef FASTPATH
#define FASTPATH    1
#endif
#define QUANTUM     2           /* time slice in ticks */
#define MAXCOPY     1024        /* largest single mk_copyfrom/mk_copyto (interrupts are off) */
#define BLOCKED     0xFF        /* internal: the system call has not completed */
#define STACKGUARD  16
#ifndef HOOKDIV
#define HOOKDIV     4           /* the task that hooked the tick (the console server: it also polls the UART, which has an interrupt here) gets it every 4th tick when the fast path is on */
#endif
#ifndef FASTTICK
#define FASTTICK    1           /* the timer tick is counted in entry.s (xs_irq0) when nothing needs the kernel */
#endif

typedef struct task {
    u8  state;                  /* TS_* */
    u8  prio;
    u8  peer;                   /* TS_RECV: awaited sender; TS_SEND: destination */
    u8  call;                   /* TS_SEND: it is a call, wait for the reply afterwards */
    u8  priv;                   /* may use the privileged calls */
    u8  gfl;                    /* GR_* granted to the server it is calling */
    u8  exitcode;
    u8  pad;
    u16 nbits;                  /* pending notifications */
    u16 sp;                     /* saved stack pointer (struct frame *) */
    u16 wake;                   /* TS_SLEEP: tick to wake up */
    u16 ubuf;                   /* user address of the message to receive */
    u16 lo, hi;                 /* memory region */
    u16 gptr, glen;             /* granted area */
    u16 cpu;
    msg_t m;                    /* message of a blocked sender */
} task_t;

static task_t tasks[NTASK];
static u8 sendhint;             /* not 0: a task may be blocked in a send (set when one blocks, cleared by a receive that finds none) */
u16 cur_sp;                     /* used by entry.s */
static u8  cur;                 /* the running task */
u8  slice;                      /* ticks left of its time slice (entry.s: the timer fast path) */
static u8  resched;             /* something may have changed: the scheduler has to look at all tasks */
u16 ticks;                      /* (entry.s) */
u16 tickhi;                     /* the high word of the tick count: ticks and tickhi are the 32 bit uptime (entry.s adds the carry) */
/* what the timer fast path (entry.s, xs_irq0) needs; k_schedule fills it in at the end of every kernel event: the tick can be counted in the interrupt
 * entry when the task is a user task that stays (nobody sleeps, no hook, the stack is in its region) and, when its time slice is used up, nobody else is READY */
u8  fp_ok, fp_alone, fp_hook, fp_hcnt;   /* fp_hook: a task wants the tick; fp_hcnt: ticks until it gets it (every HOOKDIV-th tick takes the full path) */
u16 fp_lo, fp_hi;               /* the stack pointer must be in fp_lo .. fp_hi */
u16 *fp_cpu;                    /* &tasks[cur].cpu */
static u8 fp_for = 0xFF;        /* the task that fp_lo, fp_hi and fp_cpu are for */
static u8 others;               /* pick: a task besides the chosen one and the idle task is READY (a task that becomes READY later sets resched) */
static u8 sleep_any;            /* a task may be asleep (set by SYS_SLEEP, cleared by the tick when it finds none) */
static u8  hook_task;           /* receives hook_bits at every tick (0 = nobody) */
static u16 hook_bits;
static u16 sval;                /* the value result (X) of the system call being handled */

/* The UART receive queue.  The receiver interrupt (entry.s, xs_irq1) moves every character from the 16 character FIFO into this ring
 * at once, also while the kernel is working (the kernel runs with IRQ1 open): a long system call must not overrun the FIFO.
 * The console server takes the characters with SYS_RXGET. */
u8 rx_ring[256];
volatile u16 rx_head, rx_tail;  /* the interrupt writes at rx_head, SYS_RXGET reads at rx_tail */
volatile u16 rx_drop;           /* characters lost because the ring was full */
volatile u16 sd_flag;           /* the storage controller finished a command (IRQ1, INTC bit 1): tell the disk server (entry.s sets it, k_irq1 / k_rxcheck take it) */
volatile u8 rx_flag;            /* the interrupt found data while the kernel was running: tell the console server before the next task runs */
volatile u16 rx_notified;       /* the console server has been told about data and has not looked at the ring since: the interrupt from a task
                                 * need not take the long way again (one character per 4170 clocks would keep the CPU busy with entries) */

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */
static u8 uok(task_t *t, u16 addr, u16 len)
{
    u16 end = addr + len;
    return end >= addr && addr >= t->lo && end <= t->hi;
}
#define UOK(t, a, n) ((u16)((a) + (n)) >= (a) && (a) >= (t)->lo && (u16)((a) + (n)) <= (t)->hi)

/* complete the blocked system call of task t */
static void wake(u8 t, u8 status, u16 value)
{
    struct frame *f = (struct frame *)tasks[t].sp;
    SC_STATUS(f, status);
    SC_VALUE(f, value);
    tasks[t].state = TS_READY;
    tasks[t].gfl = 0;
    resched = 1;
}

static void deliver(u8 dst, const msg_t *m)
{
    arch_msg_to_user(dst, tasks[dst].ubuf, m);
    wake(dst, E_OK, 0);
}

/* ------------------------------------------------------------------ */
/* IPC                                                                 */
/* ------------------------------------------------------------------ */
#define M_SEND  0
#define M_CALL  1
#define M_REPLY 2

static u8 ipc_send(u8 me, u8 dst, u16 ubuf, u8 mode, u8 gfl)
{
    task_t *s = &tasks[me];
    task_t *d;

    if (dst >= NTASK || dst == me) return E_NOTASK;
    d = &tasks[dst];
    if (d->state == TS_FREE || d->state == TS_NEW) return E_NOTASK;
    if (d->state == TS_ZOMBIE) return E_DEAD;
    if (!uok(s, ubuf, MSG_SIZE)) return E_FAULT;
    arch_msg_from_user(me, &s->m, ubuf);
    s->m.src = me;
    s->gfl = 0;
    if (mode == M_CALL && gfl) {
        if (!uok(s, s->m.b, s->m.c)) return E_FAULT;
        s->gptr = s->m.b;
        s->glen = s->m.c;
        s->gfl = gfl;
    }
    if (d->state == TS_RECV && (d->peer == TID_ANY || d->peer == me)) {
        deliver(dst, &s->m);
        if (mode == M_CALL) {                   /* now wait for the reply */
            s->state = TS_RECV;
            s->peer = dst;
            s->ubuf = ubuf;
            return BLOCKED;
        }
        return E_OK;
    }
    if (mode == M_REPLY) return E_NOTWAIT;
    s->state = TS_SEND;
    sendhint = 1;
    s->peer = dst;
    s->call = (mode == M_CALL);
    s->ubuf = ubuf;
    return BLOCKED;
}

static u8 ipc_recv(u8 me, u8 from, u16 ubuf)
{
    task_t *r = &tasks[me];
    task_t *s;
    u8 i;

    if (!uok(r, ubuf, MSG_SIZE)) return E_FAULT;
    if ((from == TID_ANY || from == TID_HW) && r->nbits) {        /* (TID_HW: only notifications: the disk server waits for its interrupt and takes no request meanwhile) */
        msg_t m;
        m.src = TID_HW;
        m.op = OP_NOTIFY;
        m.a = r->nbits;
        m.b = m.c = m.d = 0;
        r->nbits = 0;
        arch_msg_to_user(me, ubuf, &m);
        return E_OK;
    }
    if (from == TID_HW) {                       /* nothing to take: sleep until a notification comes */
        r->state = TS_RECV;
        r->peer = TID_HW;
        r->ubuf = ubuf;
        return BLOCKED;
    }
    if (sendhint) {                             /* (nobody blocked in a send: no need to look at the tasks) */
    u8 seen = 0;
    for (i = 0; i < NTASK; i++) {
        s = &tasks[i];
        if (s->state == TS_SEND) seen = 1;
        if (s->state == TS_SEND && s->peer == me && (from == TID_ANY || from == i)) {
            arch_msg_to_user(me, ubuf, &s->m);
            if (s->call) {                      /* a call: it waits for the reply now */
                s->state = TS_RECV;
                s->peer = me;
                s->call = 0;
            } else {
                wake(i, E_OK, 0);
            }
            return E_OK;
        }
    }
    if (!seen) sendhint = 0;
    }
    if (from != TID_ANY) {
        if (from >= NTASK) return E_NOTASK;
        if (tasks[from].state == TS_ZOMBIE || tasks[from].state == TS_FREE) return E_DEAD;
    }
    r->state = TS_RECV;
    r->peer = from;
    r->ubuf = ubuf;
    return BLOCKED;
}

static u8 notify(u8 dst, u16 bits)
{
    task_t *d;
    if (dst >= NTASK) return E_NOTASK;
    d = &tasks[dst];
    if (d->state == TS_FREE || d->state == TS_NEW) return E_NOTASK;
    if (d->state == TS_ZOMBIE) return E_DEAD;
    if (d->state == TS_RECV && (d->peer == TID_ANY || d->peer == TID_HW)) {
        msg_t m;
        m.src = TID_HW;
        m.op = OP_NOTIFY;
        m.a = bits | d->nbits;
        m.b = m.c = m.d = 0;
        d->nbits = 0;
        deliver(dst, &m);
    } else {
        d->nbits |= bits;
    }
    return E_OK;
}

/* copy between the memory of the caller (a server) and the area granted by a client
 * that is waiting for the caller's reply */
static u8 grant_copy(u8 me, u8 client, u16 off, u16 mem, u16 n, u8 to_client)
{
    task_t *c;
    u8 need = to_client ? GR_WRITE : GR_READ;
    if (client >= NTASK) return E_NOTASK;
    c = &tasks[client];
    if (c->state != TS_RECV || c->peer != me || !(c->gfl & need)) return E_PERM;
    if (n > MAXCOPY) return E_INVAL;
    if (off > c->glen || n > c->glen - off) return E_FAULT;
    if (!uok(&tasks[me], mem, n)) return E_FAULT;
    if (to_client)
        arch_xcopy(client, c->gptr + off, me, mem, n);
    else
        arch_xcopy(me, mem, client, c->gptr + off, n);
    return E_OK;
}

/* ------------------------------------------------------------------ */
/* tasks                                                               */
/* ------------------------------------------------------------------ */
static void task_exit(u8 t, u8 code)
{
    u8 i;
    task_t *x = &tasks[t];
    x->state = TS_ZOMBIE;
    x->exitcode = code;
    x->nbits = 0;
    for (i = 0; i < NTASK; i++) {               /* everybody who waits for it gets an error */
        task_t *o = &tasks[i];
        if ((o->state == TS_SEND || o->state == TS_RECV) && o->peer == t)
            wake(i, E_DEAD, 0);
    }
    if (hook_task == t) hook_task = 0;
    if (t != TID_PM) notify(TID_PM, NFY_EXIT);
}

static u8 task_create(tcreate_t *p, u16 *tid)
{
    u8 i;
    task_t *n = 0;
    if (p->lo >= p->hi || p->top < p->lo + UFRAME_SIZE || p->top > p->hi) return E_INVAL;
    if (p->entry < p->lo || p->entry >= p->hi) return E_INVAL;
    if (p->prio >= PRIO_IDLE) return E_INVAL;
    for (i = TID_USER0; i < NTASK; i++)
        if (tasks[i].state == TS_FREE) { n = &tasks[i]; break; }
    if (!n) return E_NOSLOT;
    if (arch_space_new(i, p->lo, p->hi, p->fr)) return E_NOMEM;   /* a new address space: the frames that PM's memory manager chose */
    n->state = TS_NEW;
    n->prio = p->prio;
    n->peer = 0;
    n->call = 0;
    n->priv = 0;
    n->gfl = 0;
    n->nbits = 0;
    n->cpu = 0;
    n->lo = p->lo;
    n->hi = p->hi;
    if (i == fp_for) fp_for = 0xFF;             /* the slot has a new region */
    n->sp = arch_frame_init(i, p->top, p->entry, p->arg);
    *tid = i;
    return E_OK;
}

static void boot_task(u8 tid, u16 entry, u16 lo, u16 hi, u8 prio, u8 priv, u8 io)
{
    task_t *t = &tasks[tid];
    arch_space_boot(tid, io);                   /* its image is in the boot frames */
    t->state = TS_READY;
    t->prio = prio;
    t->priv = priv;
    t->lo = lo;
    t->hi = hi;
    t->sp = arch_frame_init(tid, hi, entry, 0);
}

/* ------------------------------------------------------------------ */
/* scheduler                                                           */
/* ------------------------------------------------------------------ */
static u8 rrlast[8];            /* the task that ran last, for each priority (round robin) */

/* the best priority among the READY tasks; among the tasks of that priority round robin from the one that ran last at this
 * priority (a server that wakes at every tick must not restart the rotation); the current task stays while its slice lasts
 * and nothing more urgent waits (as in MK09 1.1 of sim09) */
static u8 pick(void)
{
    u8 best = NTASK, bp = 255, bd = 255, i, p, d, n = 0;
    task_t *t = tasks;

    for (i = 0; i < NTASK; i++, t++) {          /* one pass: a task is better than the best so far if its priority is better, or the same and it comes sooner after the one that ran last */
        if (t->state != TS_READY) continue;
        if (i) n++;
        p = t->prio;
        if (p > bp) continue;
        d = (u8)(i - rrlast[p & 7] - 1);
        if (i <= rrlast[p & 7]) d += NTASK;
        if (p < bp || d < bd) { best = i; bp = p; bd = d; }
    }
    others = n > 1;                             /* (one of them runs; the idle task is chosen only when n is 0) */
    if (best == NTASK) return cur;              /* (cannot happen: the idle task is always READY) */
    t = &tasks[cur];
    if (t->state == TS_READY && slice && t->prio <= bp) return cur;
    rrlast[bp & 7] = best;
    return best;
}

static u16 sched_core(void)
{
    u8 n;
    if (FASTPATH && !resched && slice && tasks[cur].state == TS_READY)   /* nothing happened that could change the choice */
        return tasks[cur].sp;
    resched = 0;
    n = pick();
    if (n != cur || !slice) slice = QUANTUM;
    if (n != cur) arch_space_switch(n);
    cur = n;
    return tasks[n].sp;
}

u16 k_schedule(void)
{
    u16 r = sched_core();                       /* (after it the running task is READY and resched is 0) */
    fp_ok = 0;
    if (FASTTICK && !sleep_any) {
        if (cur != fp_for) {                    /* these change only with the task */
            task_t *c = &tasks[cur];
            fp_for = cur;
            if (cur == 0) { fp_lo = 0; fp_hi = 0xFFFF; }          /* (check_stack does not look at the idle task) */
            else { fp_lo = c->lo + STACKGUARD; fp_hi = c->hi - UFRAME_SIZE; }
            fp_cpu = &c->cpu;
        }
        fp_hook = hook_task != 0;
        fp_alone = !others;
        fp_ok = 1;
    }
    return r;
}

/* ------------------------------------------------------------------ */
/* traps                                                               */
/* ------------------------------------------------------------------ */
static u8 check_stack(struct frame *f)
{
    task_t *t = &tasks[cur];
    u16 sp = FRAME_SP(f);
    if (cur == 0) return 1;
    if (sp < t->lo + STACKGUARD || sp + UFRAME_SIZE > t->hi) {
        task_exit(cur, 0xFD);                   /* stack out of its region */
        return 0;
    }
    return 1;
}

/* a fault (page fault, protection, illegal instruction ...): the task that caused it is stopped */
void k_fault(struct frame *f, u8 cause)
{
    tasks[cur].sp = (u16)f;
    if (cur == 0 || !arch_user_frame(f)) arch_panic(f, cause);
    task_exit(cur, 0xFC);
}

void k_irq(struct frame *f)
{
    u8 i;
    tasks[cur].sp = (u16)f;
    if (!bsp_timer_fired()) return;
    if (!++ticks) tickhi++;
    tasks[cur].cpu++;
    if (slice && !--slice) resched = 1;
    sleep_any = 0;
    for (i = 1; i < NTASK; i++)
        if (tasks[i].state == TS_SLEEP) {
            if ((s16)(ticks - tasks[i].wake) >= 0) wake(i, E_OK, 0);
            else sleep_any = 1;
        }
    if (hook_task) { notify(hook_task, hook_bits); fp_hcnt = HOOKDIV; }
    check_stack(f);
}

/* IRQ1 from a task (xs_irq1 in entry.s has already moved the characters into rx_ring): tell the console server. */
void k_irq1(struct frame *f)
{
    tasks[cur].sp = (u16)f;
    if (sd_flag) {
        sd_flag = 0;
        if (tasks[TID_DISK].state != TS_FREE) notify(TID_DISK, NFY_DISK);
    }
    if (rx_head != rx_tail && tasks[TID_TTY].state != TS_FREE) notify(TID_TTY, NFY_RX);
    check_stack(f);
}

/* at the end of every kernel event (interrupts off): the receiver interrupt came while the kernel was running */
void k_rxcheck(void)
{
    if (sd_flag) {
        sd_flag = 0;
        if (tasks[TID_DISK].state != TS_FREE) notify(TID_DISK, NFY_DISK);
    }
    if (rx_flag) {
        rx_flag = 0;
        if (tasks[TID_TTY].state != TS_FREE) notify(TID_TTY, NFY_RX);
    }
}

static u8 sc_tinfo(u8 me, u8 tid, u16 ubuf, struct frame *mf)
{
    taskinfo_t ti;
    task_t *t;
    if (tid >= NTASK) return E_NOTASK;
    if (!uok(&tasks[me], ubuf, sizeof(ti))) return E_FAULT;
    arch_from_user(me, &ti, ubuf, sizeof(ti));                  /* (ti.stk != 0: the caller wants the stack figures) */
    t = &tasks[tid];
    if (ti.stk && t->state != TS_FREE && t->state != TS_NEW) ti.stk = arch_a5run(tid, t->lo, t->hi, &ti.stkend);
    else ti.stk = ti.stkend = 0;
    ti.state = (tid == me) ? TS_RUN : t->state;
    ti.prio = t->prio;
    ti.lo = t->lo;
    ti.hi = t->hi;
    ti.sp = (tid == me) ? FRAME_SP(mf) : (t->state == TS_FREE || t->state == TS_NEW) ? 0 : FRAME_SP((struct frame *)t->sp);
    ti.cpu = t->cpu;
    arch_to_user(me, ubuf, &ti, sizeof(ti));
    return E_OK;
}

static u8 sc_priv(u8 me, struct frame *f)
{
    u8 nr = SC_NR(f);
    task_t *t = &tasks[me];
    tcreate_t c;
    u8 tid;
    u16 tidv;
    u8 r = E_OK;

    if (!t->priv && nr != SYS_XBLK && nr != SYS_RXGET) return E_PERM;
    switch (nr) {
    case SYS_HOOK:
        hook_task = me;
        fp_hcnt = HOOKDIV;
        hook_bits = SC_X(f);
        break;
    case SYS_TCREATE:
        if (!uok(t, SC_X(f), sizeof(tcreate_t))) return E_FAULT;
        arch_from_user(me, &c, SC_X(f), sizeof(tcreate_t));
        r = task_create(&c, &tidv);
        sval = tidv;
        break;
    case SYS_TSTART:
        tid = SC_B(f);
        if (tid < TID_USER0 || tid >= NTASK || tasks[tid].state != TS_NEW) return E_NOTASK;
        tasks[tid].state = TS_READY;
        resched = 1;
        break;
    case SYS_TKILL:
        tid = SC_B(f);
        if (tid < TID_USER0 || tid >= NTASK) return E_NOTASK;
        if (tasks[tid].state == TS_FREE || tasks[tid].state == TS_ZOMBIE) return E_NOTASK;
        task_exit(tid, (u8)SC_X(f));
        break;
    case SYS_TLOAD: {                           /* B = tid, X = address, Y = source, U = length */
        task_t *d;
        tid = SC_B(f);
        if (tid < TID_USER0 || tid >= NTASK) return E_NOTASK;
        d = &tasks[tid];
        if (d->state != TS_NEW) return E_NOTASK;
        if (!uok(d, SC_X(f), SC_U(f)) || !uok(t, SC_Y(f), SC_U(f))) return E_FAULT;
        arch_xcopy(tid, SC_X(f), me, SC_Y(f), SC_U(f));
        break;
    }
    case SYS_TREAP:
        for (tid = TID_USER0; tid < NTASK; tid++)
            if (tasks[tid].state == TS_ZOMBIE) {
                sval = ((u16)tid << 8) | tasks[tid].exitcode;
                tasks[tid].state = TS_FREE;
                tasks[tid].lo = tasks[tid].hi = 0;
                arch_space_free(tid);
                return E_OK;
            }
        return E_NOTASK;
    case SYS_POWER:
        bsp_power_off();
        break;
    case SYS_REBOOT:
        bsp_reboot();
        break;
    case SYS_XBLK:                              /* B = 0 read / 1 write, X = block, Y = 512 byte buffer: the RAM block store */
        if (!arch_io(me)) return E_PERM;
        if (SC_X(f) >= XBLK_COUNT) return E_INVAL;
        if (!uok(t, SC_Y(f), 512)) return E_FAULT;
        arch_xblk(me, SC_X(f), SC_Y(f), SC_B(f) ? 1 : 0);
        break;
    case SYS_RXGET: {                           /* X = buffer, Y = size: the characters of the receive ring; the value is the count */
        u8 tmp[32];
        u16 n, i, tail;
        if (!arch_io(me)) return E_PERM;
        n = (u16)(rx_head - rx_tail) & 255;
        if (n > SC_Y(f)) n = SC_Y(f);
        if (n > sizeof(tmp)) n = sizeof(tmp);
        if (!uok(t, SC_X(f), n)) return E_FAULT;
        tail = rx_tail;
        for (i = 0; i < n; i++) {
            tmp[i] = rx_ring[tail];
            tail = (tail + 1) & 255;
        }
        if (n) arch_to_user(me, SC_X(f), tmp, n);
        rx_tail = tail;
        rx_notified = 0;                        /* (an interrupt that comes after this finds the ring non-empty and tells us again) */
        sval = n;
        break;
    }
    default:
        r = E_NOSYS;
    }
    return r;
}

void k_swi(struct frame *f)
{
    u8 me = cur;
    task_t *t = &tasks[me];
    u8 r = E_NOSYS;

    t->sp = (u16)f;
    if (!check_stack(f)) return;
    sval = 0;
    switch (SC_NR(f)) {
    case SYS_SEND:    r = ipc_send(me, SC_B(f), SC_X(f), M_SEND, 0); break;
    case SYS_CALL:    r = ipc_send(me, SC_B(f), SC_X(f), M_CALL, 0); break;
    case SYS_CALLG:   r = ipc_send(me, SC_B(f), SC_X(f), M_CALL, (u8)SC_Y(f)); break;
    case SYS_REPLY:   r = ipc_send(me, SC_B(f), SC_X(f), M_REPLY, 0); break;
    case SYS_RECV:    r = ipc_recv(me, SC_B(f), SC_X(f)); break;
    case SYS_REPLYRECV:                         /* (as after SYS_REPLY, a client that is gone does not matter) */
        ipc_send(me, SC_B(f), SC_X(f), M_REPLY, 0);
        r = ipc_recv(me, TID_ANY, SC_Y(f));
        break;
    case SYS_NOTIFY:  r = notify(SC_B(f), SC_X(f)); break;
    case SYS_COPYFROM: r = grant_copy(me, SC_B(f), SC_X(f), SC_Y(f), SC_U(f), 0); break;
    case SYS_COPYTO:  r = grant_copy(me, SC_B(f), SC_X(f), SC_Y(f), SC_U(f), 1); break;
    case SYS_SLEEP:
        if (SC_X(f)) {
            t->wake = ticks + SC_X(f);
            t->state = TS_SLEEP;
            sleep_any = 1;
            r = BLOCKED;
        } else {
            slice = 0;
            resched = 1;
            r = E_OK;
        }
        break;
    case SYS_TICKS:   sval = ticks; r = E_OK; break;
    case SYS_TICKHI:  sval = tickhi; r = E_OK; break;
    case SYS_YIELD:   slice = 0; resched = 1; r = E_OK; break;
    case SYS_SELF:    sval = me; r = E_OK; break;
    case SYS_EXIT:    task_exit(me, SC_B(f)); r = BLOCKED; break;
    case SYS_TINFO:   r = sc_tinfo(me, SC_B(f), SC_X(f), f); break;
    default:          r = sc_priv(me, f); break;
    }
    if (r != BLOCKED) {
        SC_STATUS(f, r);
        SC_VALUE(f, sval);
    }
}

/* ------------------------------------------------------------------ */
/* start                                                               */
/* ------------------------------------------------------------------ */
u16 kmain(void)
{
    task_t *i = &tasks[0];
    i->state = TS_READY;
    i->prio = PRIO_IDLE;
    arch_space_idle();                          /* the idle task's memory: a page with the wait loop and its stack */
    i->lo = IDLE_BASE;
    i->hi = IDLE_BASE + IDLE_SIZE;
    i->sp = arch_frame_init(0, i->hi, IDLE_BASE, 0);

    boot_task(TID_TTY,  MOD_BASE, MOD_BASE, MOD_BASE + TTY_REGN  * 4096u, PRIO_CONSOLE, 1, 1);
    boot_task(TID_DISK, MOD_BASE, MOD_BASE, MOD_BASE + DISK_REGN * 4096u, PRIO_SERVER, 0, 1);
    boot_task(TID_FS,   MOD_BASE, MOD_BASE, MOD_BASE + FS_REGN   * 4096u, PRIO_SERVER, 0, 0);
    boot_task(TID_PM,   MOD_BASE, MOD_BASE, MOD_BASE + PM_REGN   * 4096u, PRIO_SERVER, 1, 0);
    boot_task(TID_MM,   MOD_BASE, MOD_BASE, MOD_BASE + MM_REGN   * 4096u, PRIO_SERVER, 0, 0);

    bsp_timer_start();
    cur = 0;
    slice = 0;
    arch_space_switch(0);
    return k_schedule();
}
