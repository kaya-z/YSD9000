/* SPDX-License-Identifier: MIT */
/* YSD9000_poc  fuzix/apps/hello.c  0.1.0 2026-10-09 */
#include <unistd.h>
#include <stdio.h>

int main(int argc, char **argv)
{
	int i;
	write(1, "Hello from FUZIX on the YSD9000\n", 32);
	for (i = 0; i < argc; i++)
		printf("arg %d = %s\n", i, argv[i]);
	return 0;
}
