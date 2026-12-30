/* SPDX-License-Identifier: MIT */
/* YSD9000_poc  fuzix/apps/forktest.c  0.1.0 2026-10-09 -- several CPU-bound children (pre-emption), exit codes, pipe, sbrk */
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

int main(int argc, char **argv)
{
	int i, pid, st, fds[2], n;
	long acc;
	char buf[32], *p;

	for (i = 0; i < 3; i++) {
		pid = fork();
		if (pid == 0) {
			for (acc = 0; acc < 20000L + i * 5000L; acc++)
				;
			_exit(10 + i);
		}
	}
	for (i = 0; i < 3; i++) {
		pid = wait(&st);
		printf("child %d exited with %d\n", pid > 0, (st >> 8) & 0xFF);
	}
	pipe(fds);
	if (fork() == 0) {
		close(fds[0]);
		write(fds[1], "through the pipe", 16);
		_exit(0);
	}
	close(fds[1]);
	n = read(fds[0], buf, sizeof buf - 1);
	buf[n > 0 ? n : 0] = 0;
	printf("pipe: %s\n", buf);
	wait(&st);
	p = malloc(6000);
	memset(p, 0x5A, 6000);
	printf("malloc ok %d\n", p[5999] == 0x5A);
	free(p);
	printf("forktest done\n");
	return 0;
}
