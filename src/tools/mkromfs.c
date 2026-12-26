/* ============================================================
 * YSD9000_poc  src/tools/mkromfs.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  -b PPN (physical frame of the archive; DOS-mode archives).
 *   0.1.0  2026-12-26  an archive that does not fit is an error (program ROM up to 0xEFFFF; RAM archives up to 0xAFFFF).
 * ============================================================ */
/* ysd-mkromfs : pack YXE user executables into the program ROM image (physical 0xB0000).
 *   usage: ysd-mkromfs [-b PPN] -o rom.bin name=prog.yxe ...      (-b: physical frame of the archive; default 0xB0 = program ROM)
 * Layout (4 KB pages): page 0 = directory 'RF', count, {name[8], ppn, size, rsv[4]}*;
 * then per image: header page (the 16-byte YXE header), text starting at the next page (executed in place),
 * then the even-padded initialised data. */
#include "../common/util.h"

#define PAGE 4096
#define ROM_BASE 0xB0000u                                       /* program ROM; RAM is below it */
#define ROM_END  0xF0000u                                       /* the boot ROM starts here */
static unsigned rom_page0 = 0xB0;                               /* physical frame the archive will occupy (-b) */

static void p16(uint8_t *p, unsigned v) { p[0] = v & 0xFF; p[1] = v >> 8; }
static unsigned g16(const uint8_t *p) { return p[0] | (p[1] << 8); }

int main(int argc, char **argv)
{
    ysd_version_check(argc, argv, "ysd-mkromfs");
    const char *out = "rom.bin";
    typedef struct { char *name; uint8_t *d; size_t n; } img_t;
    img_t imgs[32]; int ni = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) { out = argv[++i]; continue; }
        if (!strcmp(argv[i], "-b") && i + 1 < argc) { rom_page0 = strtoul(argv[++i], NULL, 0); continue; }
        char *eq = strchr(argv[i], '=');
        if (!eq || ni >= 31) die("usage: ysd-mkromfs [-b PPN] -o rom.bin name=prog.yxe ...");
        *eq = 0;
        size_t n;
        char *b = read_file(eq + 1, &n);
        if (!b) die("cannot read %s", eq + 1);
        if (n < 16 || b[0] != 'Y' || b[1] != 'X') die("%s: not a YXE image", eq + 1);
        imgs[ni].name = argv[i]; imgs[ni].d = (uint8_t *)b; imgs[ni].n = n; ni++;
    }
    buf_t rom = {0};
    buf_put(&rom, NULL, PAGE);                                  /* directory page */
    uint8_t *dir = rom.p;
    dir[0] = 'R'; dir[1] = 'F'; p16(dir + 2, ni);
    for (int i = 0; i < ni; i++) {
        uint8_t *h = imgs[i].d;
        unsigned t_size = g16(h + 6), d_filesz = g16(h + 10);
        if (16 + t_size + d_filesz > imgs[i].n) die("%s: truncated image", imgs[i].name);
        while (rom.len % PAGE) buf_put8(&rom, 0);
        unsigned ppn = rom_page0 + rom.len / PAGE;
        size_t start = rom.len;
        buf_put(&rom, h, 16);                                   /* header */
        while (rom.len % PAGE) buf_put8(&rom, 0);
        buf_put(&rom, h + 16, t_size);                          /* text (page aligned) */
        if (t_size & 1) buf_put8(&rom, 0);
        buf_put(&rom, h + 16 + t_size, d_filesz);               /* initialised data */
        while (rom.len % PAGE) buf_put8(&rom, 0);
        dir = rom.p;                                            /* buffer may have moved */
        uint8_t *e = dir + 4 + 16 * i;
        memset(e, 0, 16);
        strncpy((char *)e, imgs[i].name, 8);
        p16(e + 8, ppn); p16(e + 10, (unsigned)(rom.len - start));
        fprintf(stderr, "romfs: %-8s ppn=0x%02X text=%u data=%u memsz=%u entry=%04X\n", imgs[i].name, ppn, t_size, d_filesz, g16(h + 12), g16(h + 2));
    }
    unsigned base = rom_page0 * PAGE, limit = base < ROM_BASE ? ROM_BASE : ROM_END;
    if (rom_page0 >= ROM_END / PAGE || rom.len > limit - base)
        die("archive too large: %lu bytes at 0x%X, only %u bytes up to 0x%X", (unsigned long)rom.len, base, base < limit ? limit - base : 0, limit - 1);
    FILE *f = fopen(out, "wb");
    if (!f) die("cannot write %s", out);
    fwrite(rom.p, 1, rom.len, f);
    fclose(f);
    return 0;
}
