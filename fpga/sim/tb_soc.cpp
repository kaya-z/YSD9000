// ============================================================
// YSD9000_poc  fpga/sim/tb_soc.cpp
// Version : 0.1.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
// ============================================================
// Verilator testbench of the whole SoC (ysd_soc): RAM model with wait states, the UART line (decoded / driven at the
// real bit rate), an SD card in SPI mode (read only, from an image file) and the exit port.
//   usage: tb_soc [-c MAXCLK] [-l RAMWAIT] [-S sdimage] [-i inputfile] [-R CLK] [-t] [-q]
#include "Vysd_soc.h"
#include "Vysd_soc___024root.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <vector>
#include <deque>

static uint16_t ram[1 << 19];                    // 1 MB as words (the RAM is 704 KB)
static std::vector<uint8_t> sdimg;

// ---- SD card (SPI mode 0) ----
struct Sd {
    bool prev_clk = false, prev_cs = true;
    int bits = 0; uint8_t rx_sh = 0, tx_cur = 0xFF; int tx_bit = 0;
    std::deque<uint8_t> txq;
    uint8_t frame[6]; int fl = 0;
    bool app = false; int acmd_tries = 0; bool ready = false; bool sdsc = false; int csd_mode = 0;   // sdsc: a byte addressed SDSC card (OCR CCS = 0, -sdsc)
    int miso = 1;
    // block write (CMD24): 0 idle, 1 waiting for the token, 2 receiving 512 data + 2 CRC bytes
    int wst = 0; uint32_t wlba = 0; std::vector<uint8_t> wbuf; int bad_lba = -1, bad_resp = 0x0B, busy_bytes = 40; bool persist = false; const char *path = NULL;
    uint64_t writes = 0;
    void commit() {
        memcpy(&sdimg[(size_t)wlba * 512], wbuf.data(), 512);
        writes++;
        if (persist && path) { FILE *f = fopen(path, "r+b"); if (f) { fseek(f, (long)wlba * 512, SEEK_SET); fwrite(wbuf.data(), 1, 512, f); fclose(f); } }
    }
    void byte_in(uint8_t b) {
        if (wst == 1) { if (b == 0xFE) { wst = 2; wbuf.clear(); } return; }
        if (wst == 2) {
            wbuf.push_back(b);
            if (wbuf.size() == 514) {
                wst = 0;
                if ((int64_t)wlba == bad_lba) { txq.push_back((uint8_t)bad_resp); for (int i = 0; i < 2; i++) txq.push_back(0xFF); }       // rejected: no programming
                else { txq.push_back(0x05); for (int i = 0; i < busy_bytes; i++) txq.push_back(0x00); txq.push_back(0xFF); commit(); }
            }
            return;
        }
        if (fl == 0 && (b & 0xC0) != 0x40) return;            // idle bytes
        frame[fl++] = b;
        if (fl < 6) return;
        fl = 0;
        int cmd = frame[0] & 0x3F;
        uint32_t arg = (frame[1] << 24) | (frame[2] << 16) | (frame[3] << 8) | frame[4];
        txq.push_back(0xFF);                                    // one idle byte before the response
        bool was_app = app; app = false;
        if (cmd == 0) { ready = false; acmd_tries = 0; txq.push_back(0x01); }
        else if (cmd == 8) { txq.push_back(0x01); txq.push_back(0); txq.push_back(0); txq.push_back(1); txq.push_back(0xAA); }
        else if (cmd == 55) { app = true; txq.push_back(ready ? 0x00 : 0x01); }
        else if (cmd == 41 && was_app) {
            if (++acmd_tries >= 3) ready = true;
            txq.push_back(ready ? 0x00 : 0x01);
        }
        else if (cmd == 58) { txq.push_back(ready ? 0x00 : 0x01); txq.push_back(sdsc ? 0x80 : 0xC0); txq.push_back(0); txq.push_back(0); txq.push_back(0); }   // OCR: powered up, CCS = 1 (SDHC) or 0 (-sdsc)
        else if (cmd == 9) {                                    // CSD (version 2.0): C_SIZE from the image size (rounded up to 1024 blocks); csd_mode: 1 reserved bits set, 2 CSD_STRUCTURE 0, 3 R1 error, 4 no token
            if (csd_mode == 3 || !ready) txq.push_back(0x04);
            else {
                txq.push_back(0x00);
                for (int i = 0; i < 3; i++) txq.push_back(0xFF);
                if (csd_mode != 4) {
                    uint32_t csize = (uint32_t)((sdimg.size() / 512 + 1023) / 1024) - 1;
                    uint8_t csd[16] = {0};
                    csd[0] = csd_mode == 2 ? 0x00 : 0x40;
                    csd[7] = (csize >> 16) & 0x3F; if (csd_mode == 1) csd[7] |= 0xC0;
                    csd[8] = (csize >> 8) & 0xFF; csd[9] = csize & 0xFF;
                    txq.push_back(0xFE);
                    for (int i = 0; i < 16; i++) txq.push_back(csd[i]);
                    txq.push_back(0x12); txq.push_back(0x34);
                }
            }
        }
        else if (cmd == 17) {
            if ((uint64_t)(arg + 1) * 512 > sdimg.size() || !ready) txq.push_back(0x40);
            else {
                txq.push_back(0x00);
                for (int i = 0; i < 3; i++) txq.push_back(0xFF);
                txq.push_back(0xFE);
                for (int i = 0; i < 512; i++) txq.push_back(sdimg[(size_t)arg * 512 + i]);
                txq.push_back(0x12); txq.push_back(0x34);
            }
        } else if (cmd == 24) {
            if ((uint64_t)(arg + 1) * 512 > sdimg.size() || !ready) txq.push_back(0x40);
            else { txq.push_back(0x00); wst = 1; wlba = arg; }
        } else txq.push_back(0x04);                              // illegal command
    }
    void eval(bool clk, bool cs, bool mosi) {
        if (cs) { wst = 0; fl = 0; bits = 0; txq.clear(); tx_cur = 0xFF; tx_bit = 0; miso = 1; prev_cs = true; prev_clk = clk; return; }
        if (prev_cs) { bits = 0; tx_cur = 0xFF; tx_bit = 0; miso = 1; }          // selected: first byte is FF
        if (clk && !prev_clk) {                                  // rising edge: sample
            rx_sh = (rx_sh << 1) | (mosi ? 1 : 0);
            if (++bits == 8) { bits = 0; byte_in(rx_sh); }
        }
        if (!clk && prev_clk) {                                  // falling edge: next bit out
            if (bits == 0) { tx_cur = txq.empty() ? 0xFF : txq.front(); if (!txq.empty()) txq.pop_front(); tx_bit = 7; }
            miso = (tx_cur >> tx_bit) & 1;
            if (tx_bit > 0) tx_bit--;
        }
        prev_clk = clk; prev_cs = false;
    }
};

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);
    uint64_t maxclk = 400000000ull, rx_delay = 0, rx_pace = 0;
    unsigned bit_arg = 60, gap_bits = 2;                // -b: bit time of the UART (BAUD_RST+1 of the build), -g: idle bits between received characters
    int lat = 12; bool trace = false, quiet = false, dbgsd = false, ackmode = false, showdots = false; int acks = 0;
    bool sdsc_opt = false; int csd_opt = 0;
    long stuck_addr = -1; const char *kanji_file = NULL, *sdf = NULL, *inf = NULL, *screen_file = NULL, *tmds_file = NULL; bool wr_persist = false; int bad_arg = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) maxclk = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-l") && i + 1 < argc) lat = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-S") && i + 1 < argc) sdf = argv[++i];
        else if (!strcmp(argv[i], "-i") && i + 1 < argc) inf = argv[++i];
        else if (!strcmp(argv[i], "-P") && i + 1 < argc) rx_pace = strtoull(argv[++i], NULL, 0);   // extra clocks between received characters
        else if (!strcmp(argv[i], "-screen") && i + 1 < argc) screen_file = argv[++i];
        else if (!strcmp(argv[i], "-X") && i + 1 < argc) stuck_addr = strtol(argv[++i], NULL, 0);     // a RAM cell with bit 0 of the byte stuck at 1 (tests the memory test of the boot ROM)
        else if (!strcmp(argv[i], "-K") && i + 1 < argc) kanji_file = argv[++i];      // the kanji image (fpga/data/kanji.bin): served to the HDMI screen as the PSRAM above the RAM is on the board
        else if (!strcmp(argv[i], "-tmds") && i + 1 < argc) tmds_file = argv[++i];       // with -screen: record the TMDS symbols of two frames   // write the YSD8005 screen at exit
        else if (!strcmp(argv[i], "-csd") && i + 1 < argc) csd_opt = atoi(argv[++i]);     // CMD9 answer: 1 reserved bits set, 2 CSD_STRUCTURE 0, 3 R1 error, 4 no token
        else if (!strcmp(argv[i], "-sdsc")) sdsc_opt = true;     // the card answers CMD58 with CCS = 0
        else if (!strcmp(argv[i], "-W")) wr_persist = true;      // write the changed sectors to the -S file
        else if (!strcmp(argv[i], "-bad") && i + 1 < argc) bad_arg = atoi(argv[++i]);    // a write to this block gets the data response CRC error
        else if (!strcmp(argv[i], "-R") && i + 1 < argc) rx_delay = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) bit_arg = (unsigned)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-g") && i + 1 < argc) gap_bits = (unsigned)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-t")) trace = true;
        else if (!strcmp(argv[i], "-q")) quiet = true;
        else if (!strcmp(argv[i], "-d")) dbgsd = true;
        else if (!strcmp(argv[i], "-v")) showdots = true;
        else if (!strcmp(argv[i], "-A")) ackmode = true;      // UART boot: after A5 each 512-byte sector waits for the DUT's "."
    }
    if (sdf) { FILE *f = fopen(sdf, "rb"); if (!f) { perror(sdf); return 2; } fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); sdimg.resize(n); if (fread(sdimg.data(), 1, n, f) != (size_t)n) return 2; fclose(f); }
    std::vector<uint8_t> input;
    if (inf) { FILE *f = fopen(inf, "rb"); if (!f) { perror(inf); return 2; } int c; while ((c = fgetc(f)) != EOF) input.push_back(c); fclose(f); }

    Vysd_soc *t = new Vysd_soc;
    Sd sd;
    sd.sdsc = sdsc_opt; sd.csd_mode = csd_opt; sd.persist = wr_persist; sd.path = sdf; sd.bad_lba = bad_arg;
    t->rst_n = 0; t->ram_ack = 0; t->ram_rdata = 0; t->uart_rxd = 1; t->sd_miso = 1;
    t->clk_pix = 0; t->rst_pix = 1; t->pix_locked = 1;
    std::vector<uint8_t> kanji;                          // the kanji image, read by the decoder (x1) and the glyph engine (x2) of the YSD8005 as words of the PSRAM
    if (kanji_file) { FILE *f = fopen(kanji_file, "rb"); if (!f) { perror(kanji_file); return 2; } int c; while ((c = fgetc(f)) != EOF) kanji.push_back(c); fclose(f); }
    t->kanji_ok = !kanji.empty(); t->x1_ack = 0; t->x2_ack = 0; t->x1_rdata = 0; t->x2_rdata = 0;
    t->rst_ps = 1;
    double pphase = 0;                                  // the pixel clock (25.2 MHz) against the system clock (33.75 MHz): two edges per pixel clock
    auto pixhalf = [&]() { pphase += 2.0 * 25.2 / 33.75 / 2.0; if (pphase >= 1.0) { pphase -= 1.0; t->clk_pix = !t->clk_pix; } };
    // PSRAM word read masters of the HDMI screen: the answer comes 3 clocks after the request, as a one clock pulse; the request stays until then
    struct Xm { bool armed = true; int cnt = -1; } xm1, xm2;
    auto xserve = [&](Xm &m, uint8_t req, uint32_t addr, uint8_t &ack, uint16_t &rdata) {
        ack = 0;
        if (!req) { m.armed = true; m.cnt = -1; return; }
        if (!m.armed) return;
        if (m.cnt < 0) m.cnt = 3;
        if (m.cnt == 0) {
            uint32_t o = addr - 0x200000u;
            rdata = (o + 1 < kanji.size()) ? (uint16_t)(kanji[o] | (kanji[o + 1] << 8)) : 0xFFFF;
            ack = 1; m.armed = false; m.cnt = -1;
        } else m.cnt--;
    };

    auto xs = [&]() {                                   // (every clock, also while the screen is written out: the glyph engine keeps reading)
        uint8_t a1 = 0, a2 = 0; uint16_t d1 = t->x1_rdata, d2 = t->x2_rdata;
        xserve(xm1, t->x1_req, t->x1_addr, a1, d1); xserve(xm2, t->x2_req, t->x2_addr, a2, d2);
        t->x1_ack = a1; t->x2_ack = a2; t->x1_rdata = d1; t->x2_rdata = d2;
    };
    auto tick = [&]() { xs(); t->clk = 0; t->clk_ps = 0; pixhalf(); t->eval(); t->clk = 1; t->clk_ps = 1; pixhalf(); t->eval(); };

    for (int i = 0; i < 8; i++) tick();
    t->rst_n = 1;
    for (int i = 0; i < 16; i++) tick();
    t->rst_pix = 0; t->rst_ps = 0;

    const unsigned BIT = bit_arg;                       // UART bit time in clocks (BAUD_RST+1 of the simulation build; -b)
    int rwait = -1;
    uint64_t clk = 0;
    // UART TX decoder
    int tx_state = 0; unsigned tx_cnt = 0; uint8_t tx_sh = 0; int tx_n = 0; bool tx_prev = true;
    // UART RX driver
    size_t in_pos = 0; int rx_phase = -1; unsigned rx_cnt = 0; uint8_t rx_byte = 0; uint64_t rx_next = rx_delay;
    bool prev_b = false;
    while (clk < maxclk && !t->done && !t->halted) {
        // ---- RAM slave
        t->ram_ack = 0;
        if (t->ram_req) {
            if (rwait < 0) rwait = lat;
            if (rwait == 0) {
                uint32_t a = t->ram_addr, w = a >> 1;
                if (t->ram_we) {
                    if (t->ram_byte) { uint16_t v = ram[w]; if (a & 1) v = (v & 0x00FF) | (t->ram_wdata & 0xFF) << 8; else v = (v & 0xFF00) | (t->ram_wdata & 0xFF); ram[w] = v; }
                    else ram[w] = t->ram_wdata;
                } else { t->ram_rdata = ram[w]; if (stuck_addr >= 0 && (long)(a & ~1u) == (stuck_addr & ~1L)) t->ram_rdata |= (stuck_addr & 1) ? 0x100 : 0x001; }
                t->ram_ack = 1; rwait = -1;
            } else rwait--;
        } else rwait = -1;
        // ---- SD
        sd.eval(t->sd_clk, t->sd_cs, t->sd_mosi);
        t->sd_miso = sd.miso;
        // ---- UART RX line
        if (rx_phase < 0) {
            bool hold = ackmode && in_pos >= 1 && ((in_pos - 1) % 512) == 0 && acks < (int)((in_pos - 1) / 512) + 1;
            if (in_pos < input.size() && clk >= rx_next && !hold) { rx_byte = input[in_pos++]; rx_phase = 0; rx_cnt = BIT; t->uart_rxd = 0; }
        } else {
            if (rx_cnt == 0) {
                rx_phase++;
                rx_cnt = BIT;
                if (rx_phase >= 1 && rx_phase <= 8) t->uart_rxd = (rx_byte >> (rx_phase - 1)) & 1;
                else if (rx_phase == 9) t->uart_rxd = 1;
                else if (rx_phase == 10) { rx_phase = -1; rx_next = clk + BIT * gap_bits + rx_pace; }
            } else rx_cnt--;
        }
        tick(); clk++;
        // ---- UART TX line decoder (8N1)
        bool l = t->uart_txd;
        if (tx_state == 0) { if (!l && tx_prev) { tx_state = 1; tx_cnt = BIT + BIT / 2; tx_n = 0; tx_sh = 0; } }
        else if (--tx_cnt == 0) {
            tx_cnt = BIT;
            if (tx_n < 8) { tx_sh |= (l ? 1 : 0) << tx_n; tx_n++; }
            else { if (tx_sh == '.' && ackmode && in_pos >= 1) { acks++; if (showdots) putchar('.'); } else putchar(tx_sh); if (tx_sh == '\n') fflush(stdout); tx_state = 0; }
        }
        tx_prev = l;
        bool b = t->dbg_boundary;
        if (trace && b && !prev_b) {
            auto *r = t->rootp;
            uint16_t sp = r->ysd_soc__DOT__cpu__DOT__f_u ? r->ysd_soc__DOT__cpu__DOT__sp_u : r->ysd_soc__DOT__cpu__DOT__sp_k;
            printf("%04X", (unsigned)t->dbg_pc);
            for (int i = 0; i < 15; i++) printf(" %04X", (unsigned)r->ysd_soc__DOT__cpu__DOT__rf[i]);
            printf(" %04X %c%c%c%c\n", sp, r->ysd_soc__DOT__cpu__DOT__f_n ? 'N' : '-', r->ysd_soc__DOT__cpu__DOT__f_z ? 'Z' : '-',
                   r->ysd_soc__DOT__cpu__DOT__f_v ? 'V' : '-', r->ysd_soc__DOT__cpu__DOT__f_c ? 'C' : '-');
        }
        prev_b = b;
        if (dbgsd && (clk % 200000) == 0) { auto *r = t->rootp; fprintf(stderr, "[sd clk %llu ms=%d cst=%d tries=%d init_ok=%d stat=%d]\n", (unsigned long long)clk, (int)r->ysd_soc__DOT__sd__DOT__ms, (int)r->ysd_soc__DOT__sd__DOT__cst, (int)r->ysd_soc__DOT__sd__DOT__tries, (int)r->ysd_soc__DOT__sd__DOT__init_ok, (int)r->ysd_soc__DOT__sd__DOT__stat_bits); }
    }
    if (screen_file) {                                  // let the terminal finish what it has queued, then write the YSD8005 screen (the format of ysd-sim -screen)
        for (int i = 0; i < 600000; i++) tick();
        auto *r = t->rootp;
        if (tmds_file) {                                // two frames of the TMDS symbols (blue, green, red: 3 x 16 bit per pixel clock) for tests/periph/hdmi_check.py
            FILE *g = fopen(tmds_file, "wb");
            bool pp = t->clk_pix;
            long n = 0;
            auto sample = [&]() { if (t->clk_pix && !pp) { uint16_t v[3] = { (uint16_t)t->tmds_b, (uint16_t)t->tmds_g, (uint16_t)t->tmds_r }; fwrite(v, 2, 3, g); n++; } pp = t->clk_pix; };
            while (g && n < 2 * 800 * 525 + 100) {      // (the pixel clock can rise in either half of a system clock)
                xs();
                t->clk = 0; t->clk_ps = 0; pixhalf(); t->eval(); sample();
                t->clk = 1; t->clk_ps = 1; pixhalf(); t->eval(); sample();
            }
            if (g) fclose(g);
        }
#ifndef NOHDMI                                  // (the models without the screen, soc_nh: no dump)
        FILE *f = fopen(screen_file, "w");
        if (f) {
            for (int row = 0; row < 25; row++) { for (int c = 0; c < 80; c++) fprintf(f, "%04X", (unsigned)(r->ysd_soc__DOT__gh__DOT__hdmi__DOT__vram_a[row * 80 + c] & 0xFFFF)); fputc('\n', f); }
            for (int row = 0; row < 25; row++) { for (int c = 0; c < 80; c++) fprintf(f, "%02X", (unsigned)((r->ysd_soc__DOT__gh__DOT__hdmi__DOT__vram_a[row * 80 + c] >> 16) & 0xFF)); fputc('\n', f); }
            fprintf(f, "cursor %d %d\n", (int)r->ysd_soc__DOT__gh__DOT__hdmi__DOT__term__DOT__row, (int)r->ysd_soc__DOT__gh__DOT__hdmi__DOT__term__DOT__col);
            fclose(f);
        }
#endif
    }
    fflush(stdout);
    if (!quiet) fprintf(stderr, "tb_soc: %llu clocks%s%s, exit code %u, %llu block writes, os_run %d, sd_fail %d, sd_ok %d\n", (unsigned long long)clk, t->done ? ", exit port" : "", t->halted ? ", halted" : "", (unsigned)t->exit_code, (unsigned long long)sd.writes, (int)t->os_run, (int)((t->dbg_state >> 4) & 1), (int)((t->dbg_state >> 3) & 1));
    return t->done ? t->exit_code : 0;
}
