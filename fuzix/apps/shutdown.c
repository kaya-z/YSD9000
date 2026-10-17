/* ============================================================
 * YSD9000_poc  fuzix/apps/shutdown.c
 * Version : 0.1.0
 * Date    : 2026-10-18
 * History :
 *   0.1.0  2026-10-18  Initial release.
 * ============================================================ */
/* shutdown (also installed as halt): unmount the SD card (the file system is marked clean), write the buffers back and stop the machine.
   The kernel prints "Halted." and writes the exit port (YSD8F00): on the board the OS-run LED goes out and the stop LED comes on;
   after that it is safe to switch the power off or to press the reset button. */
#include <unistd.h>
#include <sys/mount.h>

int main(int argc, char **argv)
{
	umount("/dev/hd1");		/* not mounted (no card, read only): nothing to do */
	sync();
	uadmin(A_SHUTDOWN, 0, 0);
	return 1;			/* only if not root */
}
