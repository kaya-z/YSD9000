/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  fuzix/tools/mkfuzixbin.c
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 *   0.1.0  2026-10-09  Default memory = program + 8 KB.
 * ============================================================ */
/* ysd-mkfuzixbin : turn the output of  ysd-ld -T fuzix/lib/user.ld -f bin -m prog.map  into a FUZIX executable.
 *   usage: ysd-mkfuzixbin [-s KBYTES] -m prog.map -o prog prog.bin
 * The image starts at logical 0110; the 16-byte header (struct exec, FUZIX Kernel/include/exec.h) goes in front of it
 * and is overwritten by the kernel's stub area when the program is loaded at 0100.  -s is the memory the program is
 * given (code + data + bss + heap + stack); the default is the size of the program plus 8 KB, rounded up to 4 KB. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define BASE	0x0100u
#define LOADOFF	0x0110u
#define TOPMAX	0xF000u

static void die(const char *m, const char *a) { fprintf(stderr, "ysd-mkfuzixbin: %s %s\n", m, a ? a : ""); exit(1); }

int main(int argc, char **argv)
{
	const char *mapf = NULL, *out = NULL, *in = NULL;
	unsigned kb = 0, i;
	unsigned data_vma = 0, data_size = 0, bss_size = 0, text_vma = 0, have_data = 0;
	uint8_t hdr[16];
	FILE *f;
	char line[512];
	long n;
	uint8_t *img;

	for (i = 1; i < (unsigned)argc; i++) {
		if (!strcmp(argv[i], "-m") && i + 1 < (unsigned)argc) mapf = argv[++i];
		else if (!strcmp(argv[i], "-o") && i + 1 < (unsigned)argc) out = argv[++i];
		else if (!strcmp(argv[i], "-s") && i + 1 < (unsigned)argc) kb = strtoul(argv[++i], NULL, 0);
		else if (argv[i][0] != '-') in = argv[i];
		else die("usage: ysd-mkfuzixbin [-s KBYTES] -m prog.map -o prog prog.bin", NULL);
	}
	if (!mapf || !out || !in)
		die("usage: ysd-mkfuzixbin [-s KBYTES] -m prog.map -o prog prog.bin", NULL);
	f = fopen(mapf, "r");
	if (!f) die("cannot read", mapf);
	while (fgets(line, sizeof line, f)) {
		char sec[64];
		unsigned vma, lma, size;
		if (sscanf(line, "# section %63s vma=%x lma=%x size=%u", sec, &vma, &lma, &size) == 4) {
			if (!strcmp(sec, ".text")) text_vma = vma;
			else if (!strcmp(sec, ".data")) { data_vma = vma; data_size = size; have_data = 1; }
			else if (!strcmp(sec, ".bss")) bss_size = size;
		}
	}
	fclose(f);
	f = fopen(in, "rb");
	if (!f) die("cannot read", in);
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	img = malloc(n + 1);
	if (fread(img, 1, n, f) != (size_t)n) die("read error", in);
	fclose(f);
	if (text_vma != LOADOFF) die("the image must start at 0110 (use fuzix/lib/user.ld)", NULL);
	if (!have_data) { data_vma = LOADOFF + n; data_size = 0; }
	{
		unsigned text = data_vma - BASE, total = BASE + 16 + n - 16 + bss_size;	/* header replaces nothing: image follows it */
		unsigned size = kb * 1024u, top;
		(void)total;
		if (!kb)
			size = (16 + (unsigned)n + bss_size + 8192 + 4095) & ~4095u;
		if (BASE + size > TOPMAX) size = TOPMAX - BASE;
		top = BASE + size;
		if (16 + (unsigned)n + 1024 + bss_size > size) {
			fprintf(stderr, "ysd-mkfuzixbin: %s: needs %u bytes + 1 KB stack, only %u KB available\n", out, 16 + (unsigned)n + bss_size, size / 1024);
			return 1;
		}
		memset(hdr, 0, sizeof hdr);
		hdr[0] = 0xA8; hdr[1] = 0x80;		/* EXEC_MAGIC 0x80A8 */
		hdr[2] = 14;				/* A_YSD9000 */
		hdr[3] = 0;
		hdr[4] = BASE >> 8;			/* a_base */
		hdr[5] = 0;
		hdr[6] = text & 0xFF; hdr[7] = text >> 8;
		hdr[8] = data_size & 0xFF; hdr[9] = data_size >> 8;
		hdr[10] = bss_size & 0xFF; hdr[11] = bss_size >> 8;
		hdr[12] = 16;				/* a_entry */
		hdr[13] = (top - BASE) >> 8;		/* a_size in 256-byte pages */
	}
	f = fopen(out, "wb");
	if (!f) die("cannot write", out);
	fwrite(hdr, 1, 16, f);
	fwrite(img, 1, n, f);
	fclose(f);
	return 0;
}
