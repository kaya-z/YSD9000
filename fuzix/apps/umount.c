/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  fuzix/apps/umount.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* umount DIR: the umount system call (the FUZIX util version reads /etc/mtab, which this port does not have).  The file system is marked clean. */
#include <stdio.h>
#include <sys/mount.h>

int main(int argc, char **argv)
{
	if (argc != 2) {
		fputs("usage: umount dir\n", stderr);
		return 1;
	}
	if (umount(argv[1])) {
		perror(argv[1]);
		return 1;
	}
	return 0;
}
