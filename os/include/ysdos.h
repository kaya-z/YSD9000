/* ============================================================
 * YSD9000_poc  os/include/ysdos.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  Added SYS_SHUTDOWN (20) to match os/kernel/defs.fs.
 * ============================================================ */
/* YMK user API for C programs (system calls over IPC, console service protocol). */
#ifndef _YSDOS_H
#define _YSDOS_H

typedef struct { int tag, w1, w2, w3; } ysd_msg_t;      /* message = r2..r5 */

/* system call numbers (os/kernel/defs.fs) */
#define SYS_SEND 0
#define SYS_RECV 1
#define SYS_CALL 2
#define SYS_REPLY 3
#define SYS_REPLYRECV 4
#define SYS_YIELD 5
#define SYS_EXIT 6
#define SYS_SLEEP 7
#define SYS_TICKS 8
#define SYS_SPAWN 9
#define SYS_IRQ_ATTACH 10
#define SYS_IRQ_DONE 11
#define SYS_SBRK 12
#define SYS_SETSVC 13
#define SYS_GETSVC 14
#define SYS_GETTID 15
#define SYS_DEBUG 16
#define SYS_KILL 17
#define SYS_PS 18
#define SYS_PROGNAME 19
#define SYS_SHUTDOWN 20

#define YSD_ANY (-1)
#define SVC_CONSOLE 0
#define SVC_TIMER 1
#define F_IO 1
#define F_SPAWN 2
#define F_IRQ 4
#define P_SERVER 0
#define P_NORMAL 1
#define P_LOW 2

/* console service */
#define CON_PUTC 1
#define CON_WRITE 2
#define CON_GETC 3

int _ipc(int nr, int peer, ysd_msg_t *m);             /* raw system call; returns r0 */
int ysd_send(int dest, ysd_msg_t *m);
int ysd_recv(int from, ysd_msg_t *m);                  /* returns sender tid */
int ysd_call(int dest, ysd_msg_t *m);
int ysd_reply(int dest, ysd_msg_t *m);
int ysd_replyrecv(int dest, ysd_msg_t *m);
void ysd_yield(void);
void ysd_sleep(int ticks);
unsigned long ysd_ticks(void);
int ysd_gettid(void);
int ysd_spawn(int prog, int flags, int prio);
int ysd_getsvc(int svc);
int ysd_setsvc(int svc);
int ysd_progname(int id, char *name9);
int ysd_findprog(const char *name);                    /* program id by name or -1 */                 /* 8-char name -> NUL terminated; 0 if ok */
int ysd_ps(int slot, int *state, int *prio, int *prog);
void *sbrk(int n);
void ysd_flush(void);
unsigned long ysd_cycles(void);                         /* 32-bit clock counter (mfsr cyclo/cychi) */

#endif
