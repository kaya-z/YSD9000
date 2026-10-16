/* ============================================================
 * YSD9000_poc  fuzix/apps/init.c
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* A small /init: open the console, run /etc/rc-less boot, then keep a shell on /dev/tty1. */
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <sys/mount.h>

static void say(const char *s)
{
	write(1, s, strlen(s));
}

int main(int argc, char **argv)
{
	int fd, pid, status;

	close(0);
	close(1);
	close(2);
	fd = open("/dev/tty1", O_RDWR);
	dup(fd);
	dup(fd);
	say("init: YSD9000 FUZIX\n");
	if (remount("/dev/hd0", 0))
		say("init: cannot remount / read-write\n");
	else
		say("init: / is read-write (RAM disk)\n");
	if (mount("/dev/hd1", "/mnt", 0) == 0)
		say("init: /mnt is the SD card (read-write)\n");
	else if (mount("/dev/hd1", "/mnt", MS_RDONLY) == 0)
		say("init: /mnt is the SD card (read only)\n");
	else
		say("init: no file system on the SD card\n");
	for (;;) {
		pid = fork();
		if (pid < 0) {
			say("init: fork failed\n");
			sleep(5);
			continue;
		}
		if (pid == 0) {
			setsid();
			close(0);
			close(1);
			close(2);
			open("/dev/tty1", O_RDWR);
			dup(0);
			dup(0);
			execl("/bin/sh", "sh", (char *)0);
			say("init: cannot run /bin/sh\n");
			_exit(1);
		}
		while (wait(&status) != pid)
			;
		say("init: shell exited, restarting\n");
	}
	return 0;
}
