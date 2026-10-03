/* ============================================================
 * YSD9000_poc  tests/c/t_osc.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* "OS in C": a small preemption-aware kernel written entirely in C with inline assembly:
 *   - interrupt function (__attribute__((interrupt))) for the YSD8002 timer tick,
 *   - context switch routine in file-scope asm(),
 *   - cooperative tasks with sleep() driven by the tick, a semaphore and a mutex-protected counter. */
#include "check.h"
#include "ysd9000.h"

#define NTASK 3
typedef struct { unsigned int sp; int state; unsigned int wake; int id; } tcb_t;
enum { T_FREE, T_READY, T_SLEEP, T_DONE };

static tcb_t tcb[NTASK];
static int cur;
static volatile unsigned int ticks;
static char stacks[NTASK][400];
static int sem_ping, sem_pong;
static int shared_counter;
static int done_count;

/* void ctx_switch(unsigned int *save_sp, unsigned int new_sp) : callee-saved registers + return address live on the task stack */
asm(".text\n"
    ".global _ctx_switch\n"
    "_ctx_switch:\n"
    "   mov   r0, [sp+2]\n"
    "   mov   r1, [sp+4]\n"
    "   pushm {r4-r14}\n"
    "   st    sp, [r0]\n"
    "   mov   sp, r1\n"
    "   popm  {r4-r14}\n"
    "   ret\n");
void ctx_switch(unsigned int *save_sp, unsigned int new_sp);

void isr_irq0(void) __attribute__((interrupt));
void isr_irq0(void)
{
    TMR_TCR = 0x23;                         /* YSD8002: acknowledge + re-arm */
    ticks++;
}

static void schedule(void)
{
    int i, prev = cur;
    for (i = 1; i <= NTASK; i++) {
        int n = (prev + i) % NTASK;
        if (tcb[n].state == T_SLEEP && (int)(ticks - tcb[n].wake) >= 0) tcb[n].state = T_READY;
        if (tcb[n].state == T_READY) {
            if (n == prev) return;
            cur = n;
            ctx_switch(&tcb[prev].sp, tcb[n].sp);
            return;
        }
    }
    /* nothing runnable: idle (wait for the timer) */
    for (;;) {
        __asm__ volatile ("wait");
        for (i = 0; i < NTASK; i++)
            if (tcb[i].state == T_SLEEP && (int)(ticks - tcb[i].wake) >= 0) { tcb[i].state = T_READY; }
        for (i = 0; i < NTASK; i++) if (tcb[i].state == T_READY) { if (i == prev) return; cur = i; ctx_switch(&tcb[prev].sp, tcb[i].sp); return; }
    }
}
static void yield(void) { schedule(); }
static void os_sleep(unsigned int n) { tcb[cur].wake = ticks + n; tcb[cur].state = T_SLEEP; schedule(); }
static void task_exit(void) { tcb[cur].state = T_DONE; done_count++; for (;;) schedule(); }

static void create_task(int n, void (*entry)(void))
{
    unsigned int *sp = (unsigned int *)(stacks[n] + sizeof stacks[n]);
    int i;
    *--sp = (unsigned int)task_exit;        /* return address of the entry function */
    *--sp = (unsigned int)entry;            /* popped by ret in ctx_switch */
    for (i = 0; i < 11; i++) *--sp = 0;     /* r4..r14 */
    tcb[n].sp = (unsigned int)sp; tcb[n].state = T_READY; tcb[n].id = n;
}

static char log_[64];
static int logn;
static void task_a(void)
{
    int i;
    for (i = 0; i < 4; i++) {
        while (!sem_ping) yield();
        sem_ping = 0; log_[logn++] = 'a'; shared_counter++;
        sem_pong = 1;
    }
}
static void task_b(void)
{
    int i;
    for (i = 0; i < 4; i++) {
        while (!sem_pong) yield();
        sem_pong = 0; log_[logn++] = 'b'; shared_counter++;
        os_sleep(1);                         /* sleeps until the next timer tick */
        sem_ping = 1;
    }
}

int main(void)
{
    unsigned int t0;
    create_task(1, task_a);
    create_task(2, task_b);
    tcb[0].state = T_READY; tcb[0].id = 0;   /* main runs as task 0 */
    __asm__ volatile ("ei");
    t0 = ticks;
    sem_ping = 1;
    while (done_count < 2) yield();
    CHECK((log_[8] == 0 && log_[0] == 'a' && log_[1] == 'b' && log_[6] == 'a' && log_[7] == 'b' && logn == 8));
    CHECK(shared_counter == 8);
    CHECK(ticks - t0 >= 4);                  /* four sleeps of one tick */
    DONE();
}
