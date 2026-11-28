// ============================================================
// YSD9000_poc  fpga/sim/tb_memtest.cpp
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// Verilator testbench of memtest_sim (the board test of the Tang Nano 20K on the SDRAM model): prints the UART lines, the LEDs at the end and the number of SDRAM protocol errors.
//   -c N: clocks to run (default 4000000)   -F: a wrong DQ line (the test must find errors)   -b N: clocks per UART bit (default 20)
#include "Vmemtest_sim.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);
    uint64_t maxclk = 4000000; unsigned bit = 20; bool fault = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) maxclk = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) bit = (unsigned)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-F")) fault = true;
    }
    Vmemtest_sim *t = new Vmemtest_sim;
    t->clk = 0; t->rst_n = 0; t->fault = fault;
    auto tick = [&]() { t->clk = 1; t->eval(); t->clk = 0; t->eval(); };
    for (int i = 0; i < 10; i++) tick();
    t->rst_n = 1;
    int st = 0; unsigned cnt = 0; uint8_t sh = 0; int n = 0; bool prev = true;
    unsigned leds_seen = 0;
    for (uint64_t c = 0; c < maxclk; c++) {
        tick();
        leds_seen |= t->led;
        bool l = t->tx;
        if (st == 0) { if (!l && prev) { st = 1; cnt = bit + bit / 2; n = 0; sh = 0; } }
        else if (--cnt == 0) {
            cnt = bit;
            if (n < 8) { sh |= (l ? 1 : 0) << n; n++; }
            else { putchar(sh); st = 0; }
        }
        prev = l;
    }
    fflush(stdout);
    fprintf(stderr, "tb_memtest: %llu clocks, leds now %02X (seen %02X), SDRAM protocol errors %u\n", (unsigned long long)maxclk, (unsigned)t->led, leds_seen, (unsigned)t->sdram_errors);
    return 0;
}
