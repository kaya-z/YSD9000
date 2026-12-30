/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  fuzix/apps/init.c
 * Version : 0.2.0
 * Date    : 2026-11-08
 * History :
 *   0.2.0  2026-11-08  The terminal runs getty (login: / password) instead of the shell; the shell is the fallback.
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* A small /init: open the console, run /etc/rc-less boot, then keep a login on /dev/tty1 (getty -> login -> the shell of the user). */
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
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
	/* the file system of the SD card is marked dirty while it is mounted read/write; after a reset the kernel mounts it read only until
	   fsck has cleaned it, so check it first (only if the card can be written: SDIO_WRITABLE of the driver, devsd.c) */
	fd = open("/dev/hd1", O_RDONLY);
	if (fd >= 0) {
		int writable = ioctl(fd, 0x5301, 0);
		static unsigned char sb[512];
		int valid = 0;
		/* only a FUZIX file system is checked: fsck -a would "fix" the superblock of any other card (it writes the magic number back) */
		if (lseek(fd, 512L, 0) == 512L && read(fd, sb, 512) == 512) {
			unsigned magic = sb[0] | (sb[1] << 8), isize = sb[2] | (sb[3] << 8), fsize = sb[4] | (sb[5] << 8);
			valid = (magic == 12742 && isize >= 3 && isize < fsize);		/* SMOUNTED */
		}
		close(fd);
		if (!valid) {
			say("init: the SD card has no FUZIX file system (left alone)\n");
		} else if (writable > 0) {
			pid = fork();
			if (pid == 0) {
				close(0);
				open("/etc/yes", O_RDONLY);		/* fsck asks "Continue?" even with -a: its answers are the lines of this file */
				execl("/bin/fsck-fuzix", "fsck-fuzix", "-a", "/dev/hd1", (char *)0);
				_exit(1);
			}
			if (pid > 0)
				while (wait(&status) != pid)
					;
		}
		if (valid) {
			if (mount("/dev/hd1", "/mnt", 0) == 0)
				say("init: /mnt is the SD card (read-write)\n");
			else if (mount("/dev/hd1", "/mnt", MS_RDONLY) == 0)
				say("init: /mnt is the SD card (read only)\n");
			else
				say("init: cannot mount the SD card\n");
		}
	} else
		say("init: no SD card\n");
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
			execl("/bin/getty", "getty", "/dev/tty1", (char *)0);		/* the login prompt: getty, then login, then the shell of the user */
			say("init: cannot run /bin/getty, starting /bin/sh\n");
			execl("/bin/sh", "sh", (char *)0);
			say("init: cannot run /bin/sh\n");
			_exit(1);
		}
		while (wait(&status) != pid)
			;
		say("init: the session ended, restarting\n");
	}
	return 0;
}
