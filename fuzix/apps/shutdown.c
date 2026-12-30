/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  fuzix/apps/shutdown.c
 * Version : 0.2.0
 * Date    : 2026-10-18
 * History :
 *   0.1.0  2026-10-18  Initial release.
 *   0.2.0  2026-10-18  Also installed as `reboot`: the system resets itself (YSD8F00 RESET).
 * ============================================================ */
/* shutdown, halt, reboot (one program, three names): unmount the SD card (the file system is marked clean), write the buffers back, then
   - shutdown, halt: stop the machine.  The kernel prints "Halted." and writes the exit port (YSD8F00): on the board the OS-run LED goes out and
     the stop LED comes on; after that it is safe to switch the power off or to press the reset button.
   - reboot: reset the system (YSD8F00 RESET): the boot loader runs again and the system starts from the card. */
#include <unistd.h>
#include <string.h>
#include <sys/mount.h>

int main(int argc, char **argv)
{
	const char *n = argc > 0 ? strrchr(argv[0], '/') : NULL;
	n = n ? n + 1 : (argc > 0 ? argv[0] : "shutdown");
	umount("/dev/hd1");		/* not mounted (no card, read only): nothing to do */
	sync();
	uadmin(strcmp(n, "reboot") == 0 ? A_REBOOT : A_SHUTDOWN, 0, 0);
	return 1;			/* only if not root */
}
