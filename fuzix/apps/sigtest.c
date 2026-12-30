/* SPDX-License-Identifier: MIT */
/* YSD9000_poc  fuzix/apps/sigtest.c  0.1.0 2026-10-09 -- signal handler delivery, kill, alarm, SIGINT default action */
#include <unistd.h>
#include <stdio.h>
#include <signal.h>
#include <sys/wait.h>

static volatile int got;
static void handler(int sig) { got = sig; signal(sig, handler); }	/* V7 semantics: the handler is reset on delivery */

int main(void)
{
	int pid, st, i;
	volatile long spin;

	signal(SIGUSR1, handler);
	kill(getpid(), SIGUSR1);
	printf("handler ran, signal %d (expect %d)\n", got, SIGUSR1);
	got = 0;
	kill(getpid(), SIGUSR1);
	printf("again: %d\n", got);

	got = 0;
	signal(SIGALRM, handler);
	alarm(1);
	pause();
	printf("alarm: %d (expect %d)\n", got, SIGALRM);

	pid = fork();
	if (pid == 0) {
		for (;;) ;			/* spin until killed */
	}
	for (spin = 0; spin < 3000; spin++) ;
	kill(pid, SIGKILL);
	waitpid(pid, &st, 0);
	printf("child killed, status %x\n", st);

	pid = fork();
	if (pid == 0) {
		int *p = (int *)0x7000;		/* beyond this process' memory */
		*p = 1;
		_exit(0);
	}
	waitpid(pid, &st, 0);
	printf("child faulted, status %x\n", st);

	pid = fork();
	if (pid == 0) {
		volatile int z = 0;
		z = 5 / z;			/* divide by zero */
		_exit(0);
	}
	waitpid(pid, &st, 0);
	printf("child divided by zero, status %x\n", st);
	printf("sigtest done\n");
	return 0;
}
