/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/ysdtrap.c
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* Exception / system call / interrupt handling, context switch support and user memory access for FUZIX on the
   YSD9000_poc.  The assembler part is in ysd.s.  Everything here runs on the kernel stack of the current process. */
#include <kernel.h>
#include <kdata.h>
#include <printf.h>
#include <timer.h>
#include <tty.h>
#include <devtty.h>
#include <device.h>
#include "ysd.h"

struct frame {                      /* what pushm #0x7FFF and the exception entry leave on the stack */
    uint16_t r[15];
    uint16_t pc;
    uint16_t psw;
};

#define PSW_U	0x0100
#define PSW_IE	0x0010

uint8_t need_resched;
uaddr_t ramtop;
uint16_t sw_sp;                     /* saved kernel sp of the process that is being switched in */

/* ---- user memory: word access through the user map (LDU/STU).  The callers have checked the range. ---------------- */
int _uget(const uint8_t *user, uint8_t *dst, usize_t count)
{
    uint16_t a = (uint16_t)user, w;
    while (count) {
        if (!(a & 1) && count >= 2) {
            w = ysd_ldu(a);
            *dst++ = (uint8_t)w;
            *dst++ = (uint8_t)(w >> 8);
            a += 2;
            count -= 2;
        } else {
            w = ysd_ldu(a & 0xFFFE);
            *dst++ = (a & 1) ? (uint8_t)(w >> 8) : (uint8_t)w;
            a++;
            count--;
        }
    }
    return 0;
}

int _uput(const uint8_t *src, uint8_t *user, usize_t count)
{
    uint16_t a = (uint16_t)user, w;
    while (count) {
        if (!(a & 1) && count >= 2) {
            w = src[0] | ((uint16_t)src[1] << 8);
            ysd_stu(a, w);
            src += 2;
            a += 2;
            count -= 2;
        } else {
            w = ysd_ldu(a & 0xFFFE);
            if (a & 1)
                w = (w & 0x00FF) | ((uint16_t)*src << 8);
            else
                w = (w & 0xFF00) | *src;
            ysd_stu(a & 0xFFFE, w);
            src++;
            a++;
            count--;
        }
    }
    return 0;
}

int _uzero(uint8_t *user, usize_t count)
{
    uint16_t a = (uint16_t)user, w;
    while (count) {
        if (!(a & 1) && count >= 2) {
            ysd_stu(a, 0);
            a += 2;
            count -= 2;
        } else {
            w = ysd_ldu(a & 0xFFFE);
            w = (a & 1) ? (w & 0x00FF) : (w & 0xFF00);
            ysd_stu(a & 0xFFFE, w);
            a++;
            count--;
        }
    }
    return 0;
}

int16_t _ugetc(const uint8_t *user)
{
    uint16_t w = ysd_ldu((uint16_t)user & 0xFFFE);
    return ((uint16_t)user & 1) ? (w >> 8) : (w & 0xFF);
}

uint16_t _ugetw(const uint16_t *user)
{
    uint8_t b[2];
    _uget((const uint8_t *)user, b, 2);
    return b[0] | ((uint16_t)b[1] << 8);
}

int _uputc(uint16_t value, uint8_t *user)
{
    uint8_t b = (uint8_t)value;
    return _uput(&b, user, 1);
}

int _uputw(uint16_t value, uint16_t *user)
{
    uint8_t b[2];
    b[0] = (uint8_t)value;
    b[1] = (uint8_t)(value >> 8);
    return _uput(b, (uint8_t *)user, 2);
}

/* ---- the process memory map (ysdmm.c) ------------------------------------------------------------------------- */

/* ---- signals: run a handler on the user stack, return through TRAP #1 --------------------------------------------- */
#define SIGFRAME	34		/* r0..r14, pc, psw */

/* A signal is pending for the process that is about to return to user mode: build the call of its handler.  The user
   stack gets  [trampoline][signo][saved r0..r14, pc, psw].  The trampoline (the 16-byte stub area at the start of the
   program) is  trap #1  which restores the saved context. */
static void dispatch_signal(struct frame *f)
{
    uint16_t sp, handler;
    uint8_t sig = udata.u_cursig;
    uint8_t buf[SIGFRAME];

    if (!sig)
        return;
    handler = (uint16_t)udata.u_sigvec[sig];
    udata.u_cursig = 0;
    udata.u_sigvec[sig] = 0;				/* back to the default after delivery */
    memcpy(buf, f, SIGFRAME);
    sp = udata.u_syscall_sp - SIGFRAME - 4;
    sp &= 0xFFFE;
    if (_uput((uint8_t *)&udata.u_codebase, (uint8_t *)sp, 2) ||	/* return address = start of the program */
        _uputw(sig, (uint16_t *)(sp + 2)) ||
        _uput(buf, (uint8_t *)(sp + 4), SIGFRAME)) {
        ssig(udata.u_ptab, SIGKILL);
        return;
    }
    udata.u_syscall_sp = sp;
    f->pc = handler;
}

static void sigreturn(struct frame *f)
{
    uint16_t sp = ysd_rd_usp();			/* after the handler's return: points at signo */
    uint8_t buf[SIGFRAME];
    struct frame *saved = (struct frame *)buf;

    if (_uget((uint8_t *)(sp + 2), buf, SIGFRAME)) {
        ssig(udata.u_ptab, SIGKILL);
        return;
    }
    memcpy(f->r, saved->r, sizeof(f->r));
    f->pc = saved->pc;
    f->psw = (f->psw & ~0x0F) | (saved->psw & 0x0F);	/* flags only */
    udata.u_syscall_sp = sp + 2 + SIGFRAME;
}

/* ---- system call ------------------------------------------------------------------------------------------------- */
static void syscall(struct frame *f)
{
    uint16_t usp = ysd_rd_usp();
    uint16_t a[4];

    udata.u_syscall_sp = usp;
    udata.u_callno = (uint8_t)f->r[0];
    /* arguments: the user stack holds the return address, then the arguments */
    if (usp >= PROGBASE && usp + 10 <= udata.u_top && !(usp & 1))
        _uget((uint8_t *)(usp + 2), (uint8_t *)a, 8);
    else
        a[0] = a[1] = a[2] = a[3] = 0;
    udata.u_argn = a[0];
    udata.u_argn1 = a[1];
    udata.u_argn2 = a[2];
    udata.u_argn3 = a[3];
    udata.u_insys = 1;
    ei();
    unix_syscall();
    di();
    udata.u_insys = 0;
    if (udata.u_error) {
        f->r[0] = (uint16_t)-1;
        f->r[1] = udata.u_error;
    } else {
        f->r[0] = udata.u_retval;
        f->r[1] = 0;
    }
    dispatch_signal(f);
    ysd_wr_usp(udata.u_syscall_sp);
}

/* ---- faults ------------------------------------------------------------------------------------------------------ */
static void fault(unsigned cause, struct frame *f)
{
    uint8_t sig;
    if (!(f->psw & PSW_U)) {
        kprintf("\nKERNEL FAULT cause %d pc %x addr %x sp %x\n", cause, f->pc, ysd_faddr(), f);
        plt_monitor();
    }
    switch (cause) {
    case 1: case 2: sig = SIGILL; break;
    case 4: case 5: sig = SIGSEGV; break;
    case 6: sig = SIGFPE; break;
    case 8: sig = SIGTRAP; break;
    default: sig = SIGBUS; break;
    }
    udata.u_syscall_sp = ysd_rd_usp();
    kprintf("[pid %d: fault %d pc %x addr %x sp %x]\n", udata.u_ptab->p_pid, cause, f->pc, ysd_faddr(), udata.u_syscall_sp);
    ssig(udata.u_ptab, sig);
    udata.u_insys = 1;
    ei();
    chksigs();
    di();
    udata.u_insys = 0;
    dispatch_signal(f);
    ysd_wr_usp(udata.u_syscall_sp);
}

/* ---- interrupts ---------------------------------------------------------------------------------------------------- */
static void irq(unsigned cause, struct frame *f)
{
    uint8_t from_user = (f->psw & PSW_U) != 0;
    uint16_t usp = 0;

    if (from_user) {
        usp = ysd_rd_usp();
        udata.u_syscall_sp = usp;
    }
    udata.u_ininterrupt = 1;
    if (cause == 32)
        ysd_timer_ack();
    else
        ysd_irq1();
    if (cause == 32)
        plt_interrupt();
    udata.u_ininterrupt = 0;
    if (!from_user)
        return;
    if (need_resched) {
        need_resched = 0;
        udata.u_insys = 1;
        chksigs();
        if (udata.u_ptab->p_status == P_RUNNING)
            udata.u_ptab->p_status = P_READY;
        plt_switchout();
        udata.u_insys = 0;
    } else if (udata.u_ptab->p_flags & PFL_CHKSIG) {	/* a signal for a process that was only running (^C) */
        udata.u_insys = 1;
        chksigs();
        udata.u_insys = 0;
    }
    dispatch_signal(f);
    ysd_wr_usp(udata.u_syscall_sp);
}

void ysd_event(unsigned cause, struct frame *f)
{
    switch (cause) {
    case 16: syscall(f); break;
    case 17: sigreturn(f); ysd_wr_usp(udata.u_syscall_sp); break;
    case 32: case 33: irq(cause, f); break;
    default: fault(cause, f); break;
    }
}

/* ---- process switching ---------------------------------------------------------------------------------------------- */
void ysd_switchout(uint16_t sp)
{
    ptptr p;
    udata.u_ptab->p_page2 = sp;
    udata.u_sp = (void *)sp;
    p = getproc();
    switchin(p);
}

/* called by switchin (ysd.s): load the user map of p and return the kernel map entry for page C */
uint16_t ysd_prepare_switch(ptptr p)
{
    if (!p->p_page)
        panic("switch to a dead process");
    p->p_status = P_RUNNING;
    runticks = 0;
    ysd_load_umap(p);
    sw_sp = p->p_page2;
    return 0xC000 | p->p_page;
}

uint16_t ysd_doexec(uaddr_t start)
{
    ysd_load_umap(udata.u_ptab);
    ysd_wr_usp((uint16_t)udata.u_isp);
    udata.u_syscall_sp = (uint16_t)udata.u_isp;
    udata.u_insys = 0;
    return start;
}

void ysd_fork_finish(uint16_t sp, ptptr child)
{
    makeproc(child, &udata);
    ysd_load_umap(child);				/* the child runs on its own copy of the pages */
    runticks = 0;
}

/* ---- misc platform functions ------------------------------------------------------------------------------------------ */
void program_vectors(uint16_t *pageptr)
{
}

void plt_idle(void)
{
    ei();
    ysd_wait();
    di();
    ei();
}

void plt_monitor(void)
{
    di();
    kputs("\n-- system halted --\n");
    ysd_halt(1);
}

void plt_reboot(void)
{
    di();
    ysd_reset();                    /* the system resets itself (YSD8F00 RESET) and boots again from the card */
}

uint8_t plt_param(char *p)
{
    return 0;
}

void plt_discard(void)
{
}

void plt_interrupt(void)
{
    timer_interrupt();
    ysd_tty_tick();
}

uint8_t plt_tick_present = 1;

void do_beep(void)
{
}

void memzero(void *p, usize_t len)
{
    memset(p, 0, len);
}
