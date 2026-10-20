// ============================================================
// YSD9000_poc  fpga/sim/tb_ps.cpp
// Version : 0.1.0
// Date    : 2026-10-20
// History :
//   0.1.0  2026-10-20  Initial release.
// ============================================================
// Verilator testbench of ysd_soc_ps (the SoC with the RAM path of the board: PSRAM clock 18 x CPU clock, model of the PSRAM controller): runs a program that is in
// the boot ROM (+rom=FILE) and writes what it sends to the UART (8N1, -b = clocks per bit) to stdout.  -c N: stop after N CPU clocks.
// -M: at the end, the table of the bus accesses: for the regions ROM, boot RAM, I/O and RAM (PSRAM) and read / write / byte write: how many, and
// the clocks from the CPU's request to the acknowledge (min / max / mean).  The numbers of docs/MEMTIMING.md are made with this.
#include "Vysd_soc.h"
#include "Vysd_soc___024root.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

struct Stat { uint64_t n = 0, sum = 0, mn = ~0ull, mx = 0; };
static Stat st[4][3];
static uint64_t pagecnt[256];                // accesses per 4 KB page of the physical address space (the 8 high bits)                    // region (ROM, boot RAM, I/O, RAM) x (read, write, byte write)
static const char *rname[4] = { "ROM  F0000-F7FFF", "BRAM F8000-FBFFF", "I/O   FFC80-FFFFF", "RAM  00000-7FFFF" };
static const char *kname[3] = { "read", "write", "byte write" };

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);
    uint64_t maxclk = 100000000ull;
    unsigned bit = 60;
    bool stats = false;
    uint64_t logfrom = ~0ull, nacc = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) maxclk = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) bit = (unsigned)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-M")) stats = true;
        else if (!strcmp(argv[i], "-L") && i + 1 < argc) logfrom = strtoull(argv[++i], NULL, 0);     // print the bus accesses from the n-th one (30 of them)
    }
    Vysd_soc *t = new Vysd_soc;
    auto *r = t->rootp;
    t->rst_n = 0; t->uart_rxd = 1; t->sd_miso = 1; t->clk_pix = 0; t->rst_pix = 1; t->pix_locked = 1; t->clk = 0; t->clk_ps = 0;
    double pphase = 0;
    auto step = [&](int i) {                           // one clk_ps period (clk_ps rises, clk rises with the first one and falls in the middle)
        t->clk = (i < 9);
        t->clk_ps = 1; pphase += 25.2 / 72.0 * 2; if (pphase >= 1.0) { pphase -= 1.0; t->clk_pix = !t->clk_pix; } t->eval();
        t->clk_ps = 0; pphase += 25.2 / 72.0 * 2; if (pphase >= 1.0) { pphase -= 1.0; t->clk_pix = !t->clk_pix; } t->eval();
    };
    auto cycle = [&]() { for (int i = 0; i < 18; i++) step(i); };
    for (int i = 0; i < 4; i++) cycle();
    t->rst_n = 1;
    for (int i = 0; i < 16; i++) cycle();
    t->rst_pix = 0;
    int tx_state = 0; unsigned tx_cnt = 0; uint8_t tx_sh = 0; int tx_n = 0; bool tx_prev = true;
    uint64_t clk = 0;
    bool pend = false; uint64_t t0 = 0; int reg_ = 0, kind = 0;
    while (clk < maxclk && !t->done && !t->halted) {
        cycle(); clk++;
        // ---- the bus: from the request to the acknowledge
        bool req = r->ysd_soc_ps__DOT__soc__DOT__b_req, ack = r->ysd_soc_ps__DOT__soc__DOT__b_ack;
        if (req && !pend && !ack) {
            uint32_t a = r->ysd_soc_ps__DOT__soc__DOT__b_addr;
            reg_ = (a & 0x80000) == 0 ? 3 : (a >> 15) == 0x1E ? 0 : (a >> 14) == 0x3E ? 1 : 2;
            kind = r->ysd_soc_ps__DOT__soc__DOT__b_we ? (r->ysd_soc_ps__DOT__soc__DOT__b_byte ? 2 : 1) : 0;
            pagecnt[a >> 12]++;
            if (nacc >= logfrom && nacc < logfrom + 30) fprintf(stderr, "[%llu] clk %llu %s %05X\n", (unsigned long long)nacc, (unsigned long long)clk, r->ysd_soc_ps__DOT__soc__DOT__b_we ? "W" : "R", a);
            if (logfrom == 1) { static int shown = 0; static uint32_t ring[16]; static int rp = 0; ring[rp++ & 15] = a | (r->ysd_soc_ps__DOT__soc__DOT__b_we ? 0x1000000 : 0);
                if ((a >> 12) == 0x20 && !r->ysd_soc_ps__DOT__soc__DOT__b_we && shown == 0) { shown = 1; for (int q = 0; q < 16; q++) { uint32_t v = ring[(rp + q) & 15]; fprintf(stderr, " %c%05X", v & 0x1000000 ? 'W' : 'R', v & 0xFFFFF); } fprintf(stderr, "\n"); } }
            nacc++;
            pend = true; t0 = clk;
        } else if (pend && ack) {
            Stat &s = st[reg_][kind]; uint64_t d = clk - t0;
            s.n++; s.sum += d; if (d < s.mn) s.mn = d; if (d > s.mx) s.mx = d;
            pend = false;
        }
        // ---- the UART line (8N1)
        bool l = t->uart_txd;
        if (tx_state == 0) { if (!l && tx_prev) { tx_state = 1; tx_cnt = bit + bit / 2; tx_n = 0; tx_sh = 0; } }
        else if (--tx_cnt == 0) {
            tx_cnt = bit;
            if (tx_n < 8) { tx_sh |= (l ? 1 : 0) << tx_n; tx_n++; }
            else { putchar(tx_sh); if (tx_sh == '\n') fflush(stdout); tx_state = 0; }
        }
        tx_prev = l;
    }
    fflush(stdout);
    fprintf(stderr, "tb_ps: %llu CPU clocks%s%s, exit code %u\n", (unsigned long long)clk, t->done ? ", exit port" : "", t->halted ? ", halted" : "", (unsigned)t->exit_code);
    if (stats) {
        fprintf(stderr, "bus accesses (clocks from the request to the acknowledge):\n");
        for (int a = 0; a < 4; a++) for (int k = 0; k < 3; k++) {
            Stat &s = st[a][k];
            if (s.n) fprintf(stderr, "  %-18s %-10s %9llu  min %llu  max %llu  mean %.2f\n", rname[a], kname[k], (unsigned long long)s.n, (unsigned long long)s.mn, (unsigned long long)s.mx, (double)s.sum / s.n);
        }
    }
    if (stats) { fprintf(stderr, "accesses per 4 KB page:"); for (int p = 0; p < 256; p++) if (pagecnt[p]) fprintf(stderr, " %02X:%llu", p, (unsigned long long)pagecnt[p]); fprintf(stderr, "\n"); }
    return t->done ? t->exit_code : 0;
}
