/* ============================================================
 * YSD9000_poc  os/user/memwild.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* /bin/memwild: writes to a page that is neither mapped nor in its heap: an ordinary fault, killed by the kernel
 * (exit code -1) without bothering the memory server. */
int main(void) { *(volatile int *)0x7000 = 1; return 0; }
