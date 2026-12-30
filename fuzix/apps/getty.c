/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  fuzix/apps/getty.c
 * Version : 0.2.0
 * Date    : 2026-11-09
 * History :
 *   0.1.0  2026-11-08  Initial release.
 *   0.2.0  2026-11-09  The name keeps printable characters only (BS / DEL erase); /etc/issue is the FUZIX banner.
 * ============================================================ */
/* getty: the login prompt of the YSD9000 FUZIX.  init makes the terminal the standard input / output / error of getty (a new session) and runs
 *     /bin/getty /dev/tty1
 * getty shows /etc/issue (if it is there) and the host name, asks "login: " and runs /bin/login with the name.  An empty line asks again;
 * the end of the file (Ctrl-D) ends getty (init starts it again).  The same job as the getty of the FUZIX init (Applications/util/init.c),
 * without the tty set-up (the console of this port has no baud rate or window) and without utmp. */
#include <unistd.h>
#include <fcntl.h>
#include <string.h>

static void putstr(const char *s)
{
	write(1, s, strlen(s));
}

static void showfile(const char *name)
{
	char buf[128];
	int fd = open(name, O_RDONLY), n;

	if (fd < 0)
		return;
	while ((n = read(fd, buf, sizeof buf)) > 0)
		write(1, buf, n);
	close(fd);
}

int main(int argc, char **argv)
{
	char name[34], host[64];
	int n;

	(void)argc;
	(void)argv;
	showfile("/etc/issue");
	host[0] = 0;
	gethostname(host, sizeof host);
	for (;;) {
		if (host[0]) {
			putstr(host);
			putstr(" ");
		}
		putstr("login: ");
		n = read(0, name, sizeof name - 1);
		if (n == 0)
			return 0;			/* the end of the file */
		if (n < 0)
			continue;			/* (a signal) */
		/* keep the printable characters only (line noise and stray control characters on the serial line made "root" fail); BS / DEL erase */
		{
			int i, m = 0;

			for (i = 0; i < n; i++) {
				unsigned char c = (unsigned char)name[i];

				if (c == 8 || c == 127) {
					if (m)
						m--;
				} else if (c > ' ' && c < 127)
					name[m++] = c;
				else if (c == ' ' && m)
					break;
			}
			n = m;
		}
		name[n] = 0;
		if (n == 0)
			continue;
		execl("/bin/login", "login", name, (char *)0);
		putstr("getty: cannot run /bin/login\n");
		return 1;
	}
}
