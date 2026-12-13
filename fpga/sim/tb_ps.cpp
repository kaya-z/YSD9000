// ============================================================
// YSD9000_poc  fpga/sim/tb_ps.cpp
// Version : 0.1.0
// Date    : 2026-10-20
// History :
//   0.1.0  2026-10-25  -S image: an SD card (the model of tb_soc.cpp).
//   0.1.0  2026-10-20  Initial release.
//   0.1.0  2026-11-28  -screen FILE (the model with the HDMI screen: soc_sdh, built with -DHAS_SCREEN).
//   0.1.1  2026-12-13  -X n: run n more CPU clocks after the program has ended (the LCD model needs whole frames to show what the program sent: soc_lcd).
//   0.1.0  2026-11-28  -R n: the ratio of clk_ps to clk (18 for the PSRAM path, 2 for the SDRAM path of the Tang Nano 20K).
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
#include <vector>
#include <deque>

static std::vector<uint8_t> sdimg;

// ---- SD card (SPI mode 0) ----
struct Sd {
    bool prev_clk = false, prev_cs = true;
    int bits = 0; uint8_t rx_sh = 0, tx_cur = 0xFF; int tx_bit = 0;
    std::deque<uint8_t> txq;
    uint8_t frame[6]; int fl = 0;
    bool app = false; int acmd_tries = 0; bool ready = false; bool sdsc = false; int csd_mode = 0;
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


struct Stat { uint64_t n = 0, sum = 0, mn = ~0ull, mx = 0; };
static Stat st[4][3];
static uint64_t pagecnt[256];                // accesses per 4 KB page of the physical address space (the 8 high bits)                    // region (ROM, boot RAM, I/O, RAM) x (read, write, byte write)
static const char *rname[4] = { "ROM  F0000-F7FFF", "BRAM F8000-FBFFF", "I/O   FFC80-FFFFF", "RAM  00000-AFFFF" };
static const char *kname[3] = { "read", "write", "byte write" };

int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);
    uint64_t maxclk = 100000000ull;
    unsigned bit = 60;
    bool stats = false;
    int ratio = 18;                                    // clk_ps periods per CPU clock (-R n: 2 for the SDRAM path of the Tang Nano 20K)
    uint64_t logfrom = ~0ull, nacc = 0, extra = 0;
    const char *sdf = NULL, *screen_file = NULL, *tmds_file = NULL, *tmds_all = NULL; long tmds_all_n = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) maxclk = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) bit = (unsigned)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "-M")) stats = true;
        else if (!strcmp(argv[i], "-X") && i + 1 < argc) extra = strtoull(argv[++i], NULL, 0);     // n more CPU clocks after the end of the program
        else if (!strcmp(argv[i], "-R") && i + 1 < argc) ratio = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-tmds") && i + 1 < argc) tmds_file = argv[++i];       // with -screen: record the TMDS symbols of two frames (tests/periph/hdmi_check.py, gfx_check.py)
        else if (!strcmp(argv[i], "-tmdsall") && i + 2 < argc) { tmds_all = argv[i + 1]; tmds_all_n = atol(argv[i + 2]) * 800L * 525L; i += 2; }     // record the TMDS symbols of the first N frames from the start (tests/periph/switch_check.py)
        else if (!strcmp(argv[i], "-screen") && i + 1 < argc) screen_file = argv[++i];       // at the end: write the YSD8005 screen (the format of ysd-sim -screen; the model must have the screen: soc_sdh)
        else if (!strcmp(argv[i], "-S") && i + 1 < argc) sdf = argv[++i];
        else if (!strcmp(argv[i], "-L") && i + 1 < argc) logfrom = strtoull(argv[++i], NULL, 0);     // print the bus accesses from the n-th one (30 of them)
    }
    if (sdf) { FILE *f = fopen(sdf, "rb"); if (!f) { perror(sdf); return 2; } fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); sdimg.resize(n); if (fread(sdimg.data(), 1, n, f) != (size_t)n) return 2; fclose(f); }
    Vysd_soc *t = new Vysd_soc;
    Sd sd;
    auto *r = t->rootp;
    t->rst_n = 0; t->uart_rxd = 1; t->sd_miso = 1; t->clk_pix = 0; t->rst_pix = 1; t->pix_locked = 1; t->clk = 0; t->clk_ps = 0;
    double pphase = 0;
    FILE *tg = NULL; long tn = 0; bool tpp = false;      // the TMDS recorder
    FILE *tga = tmds_all ? fopen(tmds_all, "wb") : NULL; long tna = 0;      // the recorder from the start: N frames
    auto rec = [&]() {
#ifdef HAS_SCREEN
        if (tg && t->clk_pix && !tpp) { uint16_t v[3] = { (uint16_t)t->tmds_b, (uint16_t)t->tmds_g, (uint16_t)t->tmds_r }; fwrite(v, 2, 3, tg); tn++; }
        if (tga && t->clk_pix && !tpp) {
            uint16_t v[3] = { (uint16_t)t->tmds_b, (uint16_t)t->tmds_g, (uint16_t)t->tmds_r }; fwrite(v, 2, 3, tga);
            if (++tna >= tmds_all_n) { fclose(tga); tga = NULL; }
        }
        tpp = t->clk_pix;
#endif
    };
    auto step = [&](int i) {                           // one clk_ps period (clk_ps rises, clk rises with the first one and falls in the middle)
        t->clk = (i < ratio / 2);
        t->clk_ps = 1; pphase += 25.2 / 72.0 * 2; if (pphase >= 1.0) { pphase -= 1.0; t->clk_pix = !t->clk_pix; } t->eval(); rec();
        t->clk_ps = 0; pphase += 25.2 / 72.0 * 2; if (pphase >= 1.0) { pphase -= 1.0; t->clk_pix = !t->clk_pix; } t->eval(); rec();
    };
    auto cycle = [&]() { for (int i = 0; i < ratio; i++) step(i); };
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
            reg_ = a < 0xB0000 ? 3 : (a >> 15) == 0x1E ? 0 : (a >> 14) == 0x3E ? 1 : 2;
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
        sd.eval(t->sd_clk, t->sd_cs, t->sd_mosi); t->sd_miso = sd.miso;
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
    for (uint64_t i = 0; i < extra; i++) cycle();
#ifdef HAS_SCREEN                                       // (only the model with the screen, soc_sdh: the others have no such signals)
    if (screen_file) {                                   // let the terminal finish what it has queued, then write the screen
        for (int i = 0; i < 600000; i++) cycle();
        if (tmds_file) {                                 // two frames of the TMDS symbols (blue, green, red: 3 x 16 bit per pixel clock)
            tg = fopen(tmds_file, "wb"); tn = 0;
            while (tg && tn < 2 * 800 * 525 + 100) cycle();
            if (tg) { fclose(tg); tg = NULL; }
        }
        auto *r = t->rootp;
        FILE *f = fopen(screen_file, "w");
        if (f) {
            for (int row = 0; row < 25; row++) { for (int c = 0; c < 80; c++) fprintf(f, "%04X", (unsigned)(r->ysd_soc_ps__DOT__soc__DOT__gh__DOT__hdmi__DOT__vram_a[row * 80 + c] & 0xFFFF)); fputc('\n', f); }
            for (int row = 0; row < 25; row++) { for (int c = 0; c < 80; c++) fprintf(f, "%02X", (unsigned)((r->ysd_soc_ps__DOT__soc__DOT__gh__DOT__hdmi__DOT__vram_a[row * 80 + c] >> 16) & 0xFF)); fputc('\n', f); }
            fprintf(f, "cursor %d %d\n", (int)r->ysd_soc_ps__DOT__soc__DOT__gh__DOT__hdmi__DOT__term__DOT__row, (int)r->ysd_soc_ps__DOT__soc__DOT__gh__DOT__hdmi__DOT__term__DOT__col);
            fclose(f);
        }
    }
#endif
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
