/* ============================================================
 * YSD9000_poc  tests/kc/kc.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  Clear the shared page (RAM is undefined at power-on).
 * ============================================================ */
/* A complete preemptive protected-mode kernel written ONLY in C (+ a few asm() stubs inside the same file).
 * Freestanding: no libc, no crt0, no separate .s file -- the vector table, reset code, trap/IRQ entry stubs,
 * MMU programming, context restore and the user-mode tasks are all in this one translation unit.
 *
 *   - vector table: const array of function pointers placed in section .vectors
 *   - reset / entry stubs: file-scope asm() and __attribute__((naked))
 *   - MMU: MAPW/MTSR through asm() with operands; kernel map (ROM, RAM, I/O, shared page) + per-task user maps
 *   - 5 user-mode tasks + idle: sleep, preemption by the YSD8002 tick, yield, memory-protection fault, privilege fault
 *   - round-robin scheduler; system calls through TRAP #0
 * Prints PASS on the simulator debug port when every check holds.
 */
typedef unsigned int u16;

typedef struct { u16 r[15]; u16 pc, psw; } frame_t;            /* what pushm #0x7FFF + exception entry leave on the stack */
enum { S_FREE, S_READY, S_SLEEP, S_DEAD };
#define NT 6
typedef struct {
    frame_t ctx;                   /* must be first: &tcb == &ctx; KSP ends up at the end of this frame after reti */
    u16 usp;
    int state;
    u16 wake;
    int code;                      /* exit code, or 0x100|cause when killed by a fault */
    u16 umap[16];                  /* user page map */
} tcb_t;

typedef struct {                   /* page shared between kernel (kmap page D) and every user task (umap page D) */
    volatile u16 ticks, cnt1, spin, yields;
    volatile u16 pid[NT];
} shared_t;
#define SH ((volatile shared_t *)0xD000)

#define PE_RX 0xA000u
#define PE_RW 0xC000u
#define PSW_U 0x0100u
#define PSW_IE 0x0010u
#define UT __attribute__((section(".utext")))

enum { SYS_YIELD, SYS_SLEEP, SYS_EXIT, SYS_GETPID };

/* ---------------------------------------------------------------- hardware access */
static void wr_usp(u16 v)   { __asm__ volatile ("mtsr usp, %0" :: "r"(v)); }
static u16  rd_usp(void)    { u16 v; __asm__ volatile ("mfsr %0, usp" : "=r"(v)); return v; }
static void mapw(u16 idx, u16 e) { __asm__ volatile ("mapw %0, %1" :: "r"(idx), "r"(e)); }
static void kputc(int c)    { *(volatile unsigned char *)0xFF02 = (unsigned char)c; }
static void kputs(const char *s) { while (*s) kputc(*s++); }
static void khex(u16 v) { int i; for (i = 12; i >= 0; i -= 4) kputc("0123456789ABCDEF"[(v >> i) & 15]); }
static void kexit(int code) { *(volatile unsigned char *)0xFF00 = (unsigned char)code; for (;;) __asm__ volatile ("halt"); }

/* ---------------------------------------------------------------- entry stubs (asm) */
#define STUB(n, c) ".global _" #n "\n_" #n ":\n\tpushm #0x7FFF\n\tmov r0,#" #c "\n\tbra kentry\n"
asm(".text\n.align 2\n"
    STUB(xs_illegal, 1) STUB(xs_priv, 2) STUB(xs_addr, 3) STUB(xs_pfault, 4) STUB(xs_prot, 5)
    STUB(xs_div0, 6) STUB(xs_bus, 7) STUB(xs_brk, 8) STUB(xs_trap, 16) STUB(xs_irq0, 32) STUB(xs_bad, 63)
    ".align 2\n"
    "kentry:\n"                         /* r0 = cause, frame (r0..r14, pc, psw) at sp */
    "\tmov r1,sp\n"
    "\tmov sp,#__stack_top\n"
    "\tst r1,-[sp]\n"                   /* arg1: frame */
    "\tst r0,-[sp]\n"                   /* arg0: cause */
    "\tcall _kernel_event\n"
    "\tmov sp,r0\n"                     /* returned frame of the task to run */
    "\tpopm #0x7FFF\n"
    "\treti\n");
extern void xs_illegal(void);
extern void xs_priv(void);
extern void xs_addr(void);
extern void xs_pfault(void);
extern void xs_prot(void);
extern void xs_div0(void);
extern void xs_bus(void);
extern void xs_brk(void);
extern void xs_trap(void);
extern void xs_irq0(void);
extern void xs_bad(void);

void reset(void) __attribute__((naked));
void kmain(void);
void reset(void) { __asm__ volatile ("mov sp,#__stack_top\n\tcall _kmain\n\thalt"); }

typedef void (*vec_t)(void);
const vec_t vectors[64] __attribute__((section(".vectors"))) = {
    reset, xs_illegal, xs_priv, xs_addr, xs_pfault, xs_prot, xs_div0, xs_bus, xs_brk,
    xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad,
    xs_trap, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad,
    xs_irq0, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad,
    xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad, xs_bad
};

asm(".text\n.align 2\n.global _resume\n_resume:\n"       /* void resume(frame_t *f): enter the task, never returns */
    "\tmov r0,[sp+2]\n\tmov sp,r0\n\tpopm #0x7FFF\n\treti\n");
void resume(frame_t *f);

/* ---------------------------------------------------------------- the kernel */
static tcb_t tcb[NT];
static int cur_id, killed;

static void finish(void)
{
    int bad = 0;
    if (SH->cnt1 != 5) bad |= 1;
    if (SH->spin == 0 || SH->ticks < 3) bad |= 2;      /* the spinner only ends if the tick preempts it */
    if (SH->yields != 10) bad |= 4;
    if (killed != 2) bad |= 8;
    if (SH->pid[1] != 1) bad |= 16;
    if (tcb[1].code != 11 || tcb[2].code != 22 || tcb[4].code != 44) bad |= 32;
    if (tcb[3].code != 0x104 || tcb[5].code != 0x102) bad |= 64;    /* page fault (4) / privilege violation (2) */
    if (!bad) { kputs("PASS\n"); kexit(0); }
    kputs("FAIL "); khex((u16)bad); kputc('\n'); kexit(1);
}

static void schedule(void)
{
    int i, n, alive = 0;
    for (i = 1; i < NT; i++) if (tcb[i].state == S_READY || tcb[i].state == S_SLEEP) alive++;
    if (!alive) finish();
    for (i = 1; i <= NT; i++) {
        n = (cur_id + i) % NT;
        if (n && tcb[n].state == S_READY) { cur_id = n; return; }
    }
    cur_id = 0;                                         /* nothing runnable: idle task */
}

static void kill_cur(int code) { tcb[cur_id].state = S_DEAD; tcb[cur_id].code = code; }

static void syscall(frame_t *f)
{
    tcb_t *t = &tcb[cur_id];
    switch (f->r[0]) {
    case SYS_YIELD:  f->r[0] = 0; break;
    case SYS_SLEEP:  t->wake = SH->ticks + f->r[1]; t->state = S_SLEEP; f->r[0] = 0; break;
    case SYS_EXIT:   kill_cur(f->r[1]); break;
    case SYS_GETPID: f->r[0] = (u16)cur_id; break;
    default:         f->r[0] = (u16)-1; break;
    }
}

frame_t *kernel_event(int cause, frame_t *f)
{
    int i;
    tcb_t *t;
    if (!(f->psw & PSW_U)) { kputs("KERNEL PANIC cause "); khex((u16)cause); kputs(" pc "); khex(f->pc); kputc('\n'); kexit(2); }
    tcb[cur_id].usp = rd_usp();
    if (cause == 16) syscall(f);
    else if (cause == 32) {
        *(volatile unsigned char *)0xFC90 = 0x23;       /* YSD8002: acknowledge + re-arm */
        SH->ticks++;
        for (i = 1; i < NT; i++)
            if (tcb[i].state == S_SLEEP && (int)(SH->ticks - tcb[i].wake) >= 0) tcb[i].state = S_READY;
    } else { kill_cur(0x100 | cause); killed++; }       /* fault in user mode: terminate the task */
    schedule();
    t = &tcb[cur_id];
    for (i = 0; i < 16; i++) mapw(i, t->umap[i]);       /* user map of the next task */
    wr_usp(t->usp);
    return &t->ctx;
}

/* ---------------------------------------------------------------- user tasks (run in user mode from the .utext page) */
asm(".section .utext,\"x\"\n.align 2\n.global _usys\n_usys:\n"      /* int usys(int nr, int arg) */
    "\tmov r0,[sp+2]\n\tmov r1,[sp+4]\n\ttrap #0\n\tret\n");
int usys(int nr, int arg);

UT void task_idle(void)    { for (;;) __asm__ volatile ("wait"); }
UT void task_counter(void) { int i; for (i = 0; i < 5; i++) { SH->cnt1++; usys(SYS_SLEEP, 1); } SH->pid[1] = usys(SYS_GETPID, 0); usys(SYS_EXIT, 11); }
UT void task_spin(void)    { while (SH->ticks < 3) SH->spin++; usys(SYS_EXIT, 22); }
UT void task_fault(void)   { *(volatile u16 *)0x8000 = 1; usys(SYS_EXIT, 33); }     /* kernel RAM is not in the user map */
UT void task_yield(void)   { int i; for (i = 0; i < 10; i++) { SH->yields++; usys(SYS_YIELD, 0); } usys(SYS_EXIT, 44); }
UT void task_priv(void)    { __asm__ volatile ("di"); usys(SYS_EXIT, 55); }       /* privileged instruction */

static void new_task(int id, void (*entry)(void))
{
    tcb_t *t = &tcb[id];
    t->ctx.pc = (u16)entry;
    t->ctx.psw = PSW_U | PSW_IE;
    t->usp = 0xF000;
    t->state = S_READY;
    t->umap[4]  = PE_RX | 0xF4;                         /* page 4: user text (ROM, execute only via RX) */
    t->umap[13] = PE_RW | 0x20;                         /* page D: shared page */
    t->umap[14] = PE_RW | (0x10 + id);                  /* page E: private stack page (grows down from F000) */
}

extern char __data_start[], __data_end[], __data_load[], __bss_start[], __bss_end[];

void kmain(void)
{
    int i;
    char *s, *d;
    for (s = __data_load, d = __data_start; d < __data_end; ) *d++ = *s++;     /* MMU is still off: ROM window */
    for (d = __bss_start; d < __bss_end; ) *d++ = 0;

    for (i = 0; i < 8; i++)  mapw(16 + i, PE_RX | (0xF0 + i));   /* kernel map: ROM */
    for (i = 0; i < 4; i++)  mapw(16 + 8 + i, PE_RW | (0xF8 + i));   /* boot RAM */
    mapw(16 + 13, PE_RW | 0x20);                                 /* shared page */
    mapw(16 + 15, PE_RW | 0xFF);                                 /* I/O */
    __asm__ volatile ("mtsr mmuctl, %0" :: "r"(1));
    for (i = 0; i < (int)(sizeof(shared_t) / 2); i++) ((volatile u16 *)0xD000)[i] = 0;   /* RAM is undefined at power-on */

    new_task(0, task_idle);
    new_task(1, task_counter);
    new_task(2, task_spin);
    new_task(3, task_fault);
    new_task(4, task_yield);
    new_task(5, task_priv);
    __asm__ volatile ("mtsr irqmask, %0" :: "r"(1));            /* IRQ0 (timer) only */
    for (cur_id = 1; ; ) {
        tcb_t *t = &tcb[cur_id];
        for (i = 0; i < 16; i++) mapw(i, t->umap[i]);
        wr_usp(t->usp);
        resume(&t->ctx);
    }
}
