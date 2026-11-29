// ============================================================
// YSD9000_poc  fpga/sim/tb_cpu.cpp
// Version : 0.1.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
// ============================================================
// Verilator testbench of the CPU core alone: a flat 1 MB memory with the YSD9000 memory map, a minimal I/O
// (UART TX at FC80, exit/debug at FFF00/FFF02) and an instruction trace in the format of `ysd-sim -t`
// (reduced to  PC r0..r15 NZVC) so the two can be compared line by line.
//   usage: tb_cpu [-c MAXCLK] [-l WAITSTATES] [-t] image.hex
#include "Vysd9000_cpu.h"
#include "Vysd9000_cpu___024root.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

static uint8_t mem[1 << 20];

static int hexv(const char *p, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        int c = p[i];
        if (c >= '0' && c <= '9') c -= '0'; else if (c >= 'A' && c <= 'F') c = c - 'A' + 10; else if (c >= 'a' && c <= 'f') c = c - 'a' + 10; else return -1;
        v = v * 16 + c;
    }
    return v;
}
static void load_hex(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); exit(2); }
    char l[600];
    uint32_t upper = 0;
    while (fgets(l, sizeof l, f)) {
        if (l[0] != ':') continue;
        int len = hexv(l + 1, 2), addr = hexv(l + 3, 4), type = hexv(l + 7, 2);
        if (type == 0) for (int i = 0; i < len; i++) mem[(upper + addr + i) & 0xFFFFF] = hexv(l + 9 + 2 * i, 2);
        else if (type == 4) upper = (uint32_t)hexv(l + 9, 4) << 16;
        else if (type == 2) upper = (uint32_t)hexv(l + 9, 4) << 4;
        else if (type == 1) break;
    }
    fclose(f);
}

enum { RG_NONE, RG_RAM, RG_ROM, RG_IO };
static int region(uint32_t pa)
{
    if (pa < 0xB0000) return RG_RAM;
    if (pa < 0xF0000) return RG_ROM;
    if (pa < 0xF8000) return RG_ROM;
    if (pa >= 0xF8000 && pa < 0xFC000) return RG_RAM;
    if (pa >= 0xFFC80 && pa < 0xFFD00) return RG_IO;
    if (pa >= 0xFFF00 && pa < 0xFFF10) return RG_IO;
    return RG_NONE;
}

static int exit_code = -1;
static int io_read8(uint32_t pa, uint8_t *v, bool *err)
{
    *v = 0;
    if (pa == 0xFFC84) { *v = 1; return 0; }                    // UART STAT: TX_READY
    if (pa >= 0xFFC80 && pa < 0xFFC88) return 0;
    if (pa >= 0xFFF00 && pa < 0xFFF10) return 0;
    *err = true; return 0;
}
static void io_write8(uint32_t pa, uint8_t v, bool *err)
{
    if (pa == 0xFFC80) { fputc(v, stderr); return; }          // program output goes to stderr (stdout carries the trace)
    if (pa >= 0xFFC80 && pa < 0xFFC88) return;
    if (pa == 0xFFF00) { exit_code = v; return; }
    if (pa == 0xFFF02) { fputc(v, stderr); return; }
    if (pa >= 0xFFF00 && pa < 0xFFF10) return;
    *err = true;
}

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);
    uint64_t maxclk = 200000000ull;
    int lat = 1;
    bool trace = false; int ib_from = -1, ib_to = -1, nb = 0;
    const char *img = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) maxclk = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-l") && i + 1 < argc) lat = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-t")) trace = true;
        else if (!strcmp(argv[i], "-s") && i + 2 < argc) { ib_from = atoi(argv[++i]); ib_to = atoi(argv[++i]); }
        else if (argv[i][0] != '+') img = argv[i];
    }
    if (!img) { fprintf(stderr, "usage: tb_cpu [-c N] [-l N] [-t] image.hex\n"); return 2; }
    load_hex(img);

    Vysd9000_cpu *t = new Vysd9000_cpu;
    t->rst_n = 0; t->irq0 = 0; t->irq1 = 0; t->bus_ack = 0; t->bus_rdata = 0; t->bus_err = 0; t->cyc = 0;
    auto tick = [&]() { t->clk = 0; t->eval(); t->clk = 1; t->eval(); };
    for (int i = 0; i < 4; i++) tick();
    t->rst_n = 1;

    int wait = -1;
    uint64_t clk = 0;
    bool prev_boundary = false;
    while (clk < maxclk && !t->halted && exit_code < 0) {
        t->cyc = (uint32_t)clk;
        // bus slave: answer a request after `lat` clocks
        t->bus_ack = 0; t->bus_err = 0;
        if (t->bus_req) {
            if (wait < 0) wait = lat;
            if (wait == 0) {
                uint32_t pa = t->bus_addr; bool err = false; uint16_t rd = 0;
                bool byte = t->bus_byte, we = t->bus_we;
                int rg = region(pa);
                if (we) {
                    uint16_t wd = t->bus_wdata;
                    if (rg == RG_RAM) { if (byte) mem[pa] = wd & 0xFF; else { mem[pa] = wd & 0xFF; mem[pa + 1] = wd >> 8; } }
                    else if (rg == RG_IO) { if (byte) io_write8(pa, wd & 0xFF, &err); else { io_write8(pa, wd & 0xFF, &err); io_write8(pa + 1, wd >> 8, &err); } }
                    else err = true;
                } else {
                    if (rg == RG_RAM || rg == RG_ROM) rd = mem[pa & ~1u] | (mem[(pa & ~1u) + 1] << 8);
                    else if (rg == RG_IO) { uint8_t lo, hi; io_read8(pa & ~1u, &lo, &err); io_read8((pa & ~1u) + 1, &hi, &err); rd = lo | (hi << 8); }
                    else err = true;
                }
                t->bus_ack = 1; t->bus_err = err; t->bus_rdata = rd;
                wait = -1;
            } else wait--;
        } else wait = -1;
        tick();
        clk++;
        // instruction boundary (state S_BOUND with no WAIT): print like `ysd-sim -t`
        bool b = t->dbg_boundary;
        if (trace && b && !prev_boundary) {
            auto *r = t->rootp;
            uint16_t sp = r->ysd9000_cpu__DOT__f_u ? r->ysd9000_cpu__DOT__sp_u : r->ysd9000_cpu__DOT__sp_k;
            printf("%04X", (unsigned)t->dbg_pc);
            for (int i = 0; i < 15; i++) printf(" %04X", (unsigned)r->ysd9000_cpu__DOT__rf[i]);
            printf(" %04X %c%c%c%c\n", sp, r->ysd9000_cpu__DOT__f_n ? 'N' : '-', r->ysd9000_cpu__DOT__f_z ? 'Z' : '-',
                   r->ysd9000_cpu__DOT__f_v ? 'V' : '-', r->ysd9000_cpu__DOT__f_c ? 'C' : '-');
        }
        if (b && !prev_boundary) nb++;
        if (ib_from >= 0 && nb >= ib_from && nb <= ib_to) fprintf(stderr, "clk %llu nb %d state %d pc %04X b %d req %d ack %d\n", (unsigned long long)clk, nb, (int)t->rootp->ysd9000_cpu__DOT__state, (unsigned)t->dbg_pc, (int)b, (int)t->bus_req, (int)t->bus_ack);
        prev_boundary = b;
    }
    fprintf(stderr, "tb_cpu: %llu clocks, %s%s\n", (unsigned long long)clk, t->halted ? (t->dfault ? "double fault" : "halted") : "",
            exit_code >= 0 ? "exit" : "");
    return exit_code >= 0 ? exit_code : (t->dfault ? 255 : 0);
}
