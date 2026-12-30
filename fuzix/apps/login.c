/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  fuzix/apps/login.c
 * Version : 0.1.0
 * Date    : 2026-11-08
 * History :
 *   0.1.0  2026-11-08  Initial release.
 * ============================================================ */
/* login [name]: checks the name and the password in /etc/passwd and runs the shell of the user (as "-sh", a login shell).  getty runs it with
 * the name it has read.  A password is asked for if the entry has one (crypt(3), the first two characters are the salt); an entry with an empty
 * password logs in without asking.  The terminal becomes the user's, the group and user ids are set, HOME, SHELL, LOGNAME and PATH are made,
 * /etc/motd is shown.  After a wrong name or password login says so, waits a second and ends (init starts getty again).  The job of
 * spawn_login() of the FUZIX init (Applications/util/init.c), without utmp. */
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <stdlib.h>
#include <pwd.h>
#include <sys/stat.h>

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

static char *env[8];
static int envn;

static void envset(const char *a, const char *b)
{
	char *p = malloc(strlen(a) + strlen(b) + 2);

	if (!p)
		return;
	strcpy(p, a);
	strcat(p, "=");
	strcat(p, b);
	env[envn++] = p;
}

int main(int argc, char **argv)
{
	char name[34], arg0[34];
	struct passwd *pw;
	const char *sh, *p;
	int ok, n;

	if (argc > 1) {
		strncpy(name, argv[1], sizeof name - 1);
		name[sizeof name - 1] = 0;
	} else {
		putstr("login: ");
		n = read(0, name, sizeof name - 1);
		if (n <= 0)
			return 1;
		while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r'))
			n--;
		name[n] = 0;
	}
	pw = getpwnam(name);
	ok = 0;
	if (pw && !*pw->pw_passwd)
		ok = 1;
	else {
		char salt[3];
		char *pass = getpass("Password: ");

		if (pw && strlen(pw->pw_passwd) >= 2) {
			salt[0] = pw->pw_passwd[0];
			salt[1] = pw->pw_passwd[1];
			salt[2] = 0;
			ok = strcmp(crypt(pass, salt), pw->pw_passwd) == 0;
		} else
			crypt(pass, "ZZ");			/* (so that the time does not tell whether the name exists) */
	}
	if (!ok) {
		putstr("\nLogin incorrect\n\n");
		sleep(1);
		return 1;
	}
	fchown(0, pw->pw_uid, pw->pw_gid);			/* the terminal belongs to the user (it does not matter if this fails) */
	if (setgid(pw->pw_gid) == -1 || setuid(pw->pw_uid) == -1)
		_exit(255);
	envset("PATH", "/bin:/usr/bin");
	envset("LOGNAME", pw->pw_name);
	envset("HOME", pw->pw_dir);
	sh = *pw->pw_shell ? pw->pw_shell : "/bin/sh";
	envset("SHELL", sh);
	umask(022);
	if (chdir(pw->pw_dir) < 0) {
		putstr("login: cannot change to the home directory, using /\n");
		chdir("/");
	}
	showfile("/etc/motd");
	putstr("\n");
	p = strrchr(sh, '/');
	arg0[0] = '-';
	strncpy(arg0 + 1, p ? p + 1 : sh, sizeof arg0 - 2);
	arg0[sizeof arg0 - 1] = 0;
	{
		char *av[2];

		av[0] = arg0;
		av[1] = 0;
		execve(sh, av, env);
	}
	putstr("login: cannot run the shell\n");
	return 1;
}
