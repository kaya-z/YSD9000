/* ============================================================
 * YSD9000_poc  src/sim/sim.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  UART RX overrun (late character dropped), -F testbench flow control, -I power-on fill, V bits reset.
 *   0.1.0  2026-10-03  YSD8003 storage controller model (-S SD card image), INTC bit1.
 *   0.1.0  2026-10-03  Longest kernel-mode stretch statistic.
 *   0.1.0  2026-10-04  YSD8001 16-stage RX/TX FIFOs (-fifo), level RX interrupt, TX serializer at 10*(BAUD+1).
 *   0.1.0  2026-10-20  -mem FILE: memory-cycle timing parameters (clocks of every bus cycle by region and kind, the non-memory clocks E by class): docs/MEMTIMING.md.
 *   0.1.0  2026-10-19  YSD8005 kanji: character decoder (UTF-8, EUC-JP, Shift_JIS, raw), wide characters (-kanji FILE).
 *   0.1.0  2026-10-24  TSTZ (UNARY 11; its E is e.cmp: it writes no register).
 *   0.1.0  2026-10-22  -mem: e.memop (extra clocks for an instruction that reads a memory operand).
 *   0.1.0  2026-12-25  -mem: prefetch = 2, the prefetch of the RTL (what it hides depends on the kind of the instruction); sdram = 1, open rows and refresh of the SDRAM; sd.read, the access time of the card (Tang Nano 20K: fpga/timing/tn20k.tim).
 *   0.1.0  2026-11-28  YSD8007 NPU model (FFD00..FFD2B, docs/YSD8007.md 0.2): GEMV / ARGMAX / RELU on a 32 KB local memory; rows padded to 8 bytes, the clock counts of the RTL.
 * ============================================================ */
/* ysd-sim : YSD9000_poc cycle-counting instruction-set simulator.
 *
 * Models: CPU (docs/ISA.md), MMU, RAM/ROM map, and the peripherals YSD8001 (UART),
 * YSD8002 (timer, incl. the Dhrystone SW_START/SW_STOP/SCORE/SW_RUNS registers) and
 * YSD8004 (interrupt controller) following the reference RTL in ref/.
 *
 * Dhrystone: the simulator counts clocks exactly as defined in ISA.md section 9; the
 * program brackets the measured loop with the YSD8002 SW_START/SW_STOP strobes (or reads
 * CYCLO), and at exit the simulator reports Dhrystones/s and DMIPS from SCORE and SW_RUNS.
 */
#include "../common/yof.h"
#include "../common/ysd_isa.h"
#include <setjmp.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <ctype.h>
#include <time.h>

#define CPU_HZ 4000000u

/* ------------------------------------------------------------ machine state */
static uint8_t mem[0x100000];
static uint16_t r[16];
static uint16_t sp_bank[2];            /* [0]=kernel [1]=user : value of the *inactive* bank */
static uint16_t pc, psw, vbr, mmuctl, irqmask = 3;
static uint16_t kmap[16], umap[16];
static uint16_t faddr, fcause;
static uint16_t cychi_lat;
static uint64_t cycles, insns, kcycles, kinsns;   /* kernel-mode share */
static uint16_t insn_pc;
static int halted, waiting, exit_code;
static int in_exc;
static uint64_t cyc_ofs;                 /* CYCLO/CYCHI and the timer count from the last reset: cycles - cyc_ofs */
static int reset_req;                    /* YSD8F00 RESET was written: the reset comes when the UART has sent what it holds */
static uint16_t uart_baud_rst = 416;     /* UART_BAUD after a reset (-B) */

/* options */
static int opt_uart_trace;
static int opt_watch = -1;
static int opt_pwatch = -1;              /* -X PA : report writes to a physical address (any mode) */               /* -W LA : report writes to a logical address (user mode) */
static int opt_prof_user;               /* -pu : profile user-mode instructions only, -pk : kernel mode only */
static int opt_trace, opt_regs, opt_quiet, opt_prof, opt_nomem;
static uint64_t opt_maxcycles;
static uint64_t opt_trace_from;
static int opt_break = -1;
static uint32_t dumpaddr, dumplen;
static uint64_t opt_dhry_runs;
static uint64_t opt_rx_pace;             /* clocks between received characters (-P); default one character time (4167, FIFO: 10*(BAUD+1)=4170) */

static jmp_buf jb;
static int exc_vec;

static inline int user_mode(void) { return (psw & PSW_U) != 0; }

/* ------------------------------------------------------------------ devices */
/* YSD8001 UART */
static struct {
    uint8_t stat, rx_buf;
    uint16_t baud;
    uint64_t tx_done;
    int tx_busy;
    uint64_t next_rx;
    /* 16-stage FIFOs (ref/ysd8001_uart_design_v1_4_1.md section 15): RX_FIFO_EN / TX_FIFO_EN */
    uint8_t rxf[16], txf[16];
    unsigned rx_n, rx_rd, rx_wr, tx_n, tx_rd, tx_wr;
} uart = { .stat = 1, .baud = 416 };
#define TX_CYCLES 4167                 /* one character, legacy single-byte UART (emu23 value) */
#define FIFO_DEPTH 16
static int opt_rx_fifo = 1, opt_tx_fifo = 1;   /* -fifo none|rx|tx|both: both stages on by default */
static uint64_t rx_fifo_ovr, tx_fifo_ovf;      /* debug-port events: a late byte dropped because the RX FIFO was full / a write dropped because the TX FIFO was full */
static unsigned rx_fifo_max;                   /* deepest RX FIFO fill (rx_lvl_o) */
static int rx_pulse;
static uint64_t k_stretch, k_stretch_max, k_stretch_at;   /* longest run of consecutive kernel-mode clocks (= interrupt latency bound) */
static uint64_t rx_overruns;            /* characters dropped because RX_READY was still set (YSD8001 overrun rule) */
static int opt_rx_flow;                /* -F : testbench holds the next character until RX_READY=0 (no overrun) */
static int opt_fill = -1;              /* -I B : fill RAM, registers and page maps with byte B at power-on */

/* YSD8002 timer */
static struct {
    int timer_en, irq_en, armed, irq_req, sw_busy;
    uint32_t period, cnt, score, sw_start;
    uint16_t sw_runs, cyc_hi_lat, score_hi_lat;
} tmr = { 1, 1, 1, 0, 0, 40000, 40000, 0, 0, 0, 0, 0 };

/* YSD8005 HDMI text display (docs/YSD8005.md): an 80x25 terminal for the bytes that the UART transmits (MIRROR) or that are written to DATA.
 * The picture itself (640x480 DVI) is not simulated; the screen contents are (-screen FILE writes them at exit).  The terminal is the
 * one of fpga/rtl/ysd8005_term.v: CR LF BS TAB FF, ESC [ A B C D H f J K L M r m s u, ESC 7 8 D E M c, 16 colours.  Registers (8 bit):
 *   +0 DATA (W)  +2 STATUS (R: bit0 BUSY, bit1 LOCKED, bit2 KANJI)  +4 CTRL (R/W: bit0 MIRROR, bit1 ENABLE; reset 03)  +6 COLS (R)  +7 ROWS (R) */
#define HDMI_BASE 0xFFCC0
#define H_COLS 80
#define H_ROWS 25
static struct {
    uint16_t ch[H_ROWS * H_COLS];                       /* a narrow character (the byte), or 0x1000 | glyph (left half) / 0x2000 | glyph (right half) of a kanji */
    uint8_t at[H_ROWS * H_COLS];
    int row, col, wrap, top, bot, fg, bg, bold, rev, srow, scol, ps, pi, priv;
    uint8_t pr[4], cmd, ctrl;
    int mode, desc, ms, big, ku, ten;                   /* the character decoder: set (0 raw, 1 UTF-8, 2 EUC-JP, 3 Shift_JIS), ESC state, bytes to come */
    unsigned cp; uint8_t l1;
} hd;
static uint8_t *kanji_img;                              /* the kanji image (fpga/data/kanji.bin, -kanji): Unicode to glyph tables for UTF-8 */
static size_t kanji_len;
#define KJ_DIR 0x100u
#define KJ_PAGES 0x300u
#define KJ_GETA 107
static const char *screen_file;

static uint8_t hd_attr(void)
{
    int fge = (hd.bold && !(hd.fg & 8)) ? (hd.fg & 7) | 8 : hd.fg;
    return hd.rev ? (uint8_t)((fge << 4) | hd.bg) : (uint8_t)((hd.bg << 4) | fge);
}
static void hd_fill(int fa, int fn, uint8_t at)
{
    while (fn-- > 0 && fa < H_ROWS * H_COLS) { hd.ch[fa] = 0x20; hd.at[fa] = at; fa++; }
}
static void hd_scroll(int r0, int r1, int up)           /* up: rows r0+1..r1 -> r0..r1-1, row r1 cleared;  else rows r0..r1-1 -> r0+1..r1, row r0 cleared */
{
    uint8_t at = hd_attr();
    int n = (r1 - r0) * H_COLS;
    if (up) {
        memmove(&hd.ch[r0 * H_COLS], &hd.ch[(r0 + 1) * H_COLS], 2 * n); memmove(&hd.at[r0 * H_COLS], &hd.at[(r0 + 1) * H_COLS], n);
        hd_fill(r1 * H_COLS, H_COLS, at);
    } else {
        memmove(&hd.ch[(r0 + 1) * H_COLS], &hd.ch[r0 * H_COLS], 2 * n); memmove(&hd.at[(r0 + 1) * H_COLS], &hd.at[r0 * H_COLS], n);
        hd_fill(r0 * H_COLS, H_COLS, at);
    }
}
static void hd_lf(void)
{
    hd.wrap = 0;
    if (hd.row == hd.bot) hd_scroll(hd.top, hd.bot, 1);
    else if (hd.row != H_ROWS - 1) hd.row++;
}
static void hd_reset_screen(uint8_t at) { hd_fill(0, H_ROWS * H_COLS, at); }
static void hd_init(void)
{
    memset(&hd, 0, sizeof hd);
    hd.ctrl = 3; hd.bot = H_ROWS - 1; hd.fg = 7; hd.mode = 1;
    hd_reset_screen(0x07);
}
static void hd_csi(void)
{
    int n1 = hd.pr[0] ? hd.pr[0] : 1, i;
    uint8_t at = hd_attr();
    int ca = hd.row * H_COLS + hd.col;
    if (hd.priv) return;
    switch (hd.cmd) {
    case 'A': hd.row = (hd.row >= n1 && n1 < 32) ? hd.row - n1 : 0; hd.wrap = 0; break;
    case 'B': hd.row = (n1 < 32 && hd.row + n1 < H_ROWS) ? hd.row + n1 : H_ROWS - 1; hd.wrap = 0; break;
    case 'C': hd.col = (n1 < 128 && hd.col + n1 < H_COLS) ? hd.col + n1 : H_COLS - 1; hd.wrap = 0; break;
    case 'D': hd.col = (hd.col >= n1 && n1 < 128) ? hd.col - n1 : 0; hd.wrap = 0; break;
    case 'H': case 'f':
        hd.row = hd.pr[0] == 0 ? 0 : (hd.pr[0] > H_ROWS ? H_ROWS - 1 : hd.pr[0] - 1);
        hd.col = hd.pr[1] == 0 ? 0 : (hd.pr[1] > H_COLS ? H_COLS - 1 : hd.pr[1] - 1);
        hd.wrap = 0; break;
    case 'J':
        if (hd.pr[0] == 0) hd_fill(ca, H_ROWS * H_COLS - ca, at);
        else if (hd.pr[0] == 1) hd_fill(0, ca + 1, at);
        else hd_fill(0, H_ROWS * H_COLS, at);
        break;
    case 'K':
        if (hd.pr[0] == 0) hd_fill(ca, H_COLS - hd.col, at);
        else if (hd.pr[0] == 1) hd_fill(hd.row * H_COLS, hd.col + 1, at);
        else hd_fill(hd.row * H_COLS, H_COLS, at);
        break;
    case 'L': case 'M':
        if (hd.row >= hd.top && hd.row <= hd.bot) {
            int rep = (n1 > hd.bot - hd.row + 1) ? hd.bot - hd.row + 1 : n1;
            while (rep-- > 0) hd_scroll(hd.row, hd.bot, hd.cmd == 'M');
            hd.col = 0; hd.wrap = 0;
        }
        break;
    case 'm':
        for (i = 0; i <= hd.pi; i++) {
            int g = hd.pr[i];
            if (g == 0) { hd.fg = 7; hd.bg = 0; hd.bold = 0; hd.rev = 0; }
            else if (g == 1) hd.bold = 1;
            else if (g == 22) hd.bold = 0;
            else if (g == 7) hd.rev = 1;
            else if (g == 27) hd.rev = 0;
            else if (g >= 30 && g <= 37) hd.fg = g - 30;
            else if (g == 39) hd.fg = 7;
            else if (g >= 40 && g <= 47) hd.bg = g - 40;
            else if (g == 49) hd.bg = 0;
            else if (g >= 90 && g <= 97) { hd.fg = g - 90; hd.bold = 1; }
        }
        break;
    case 'r': {
        int a = hd.pr[0], b = hd.pr[1];
        if (a == 0 && b == 0) { hd.top = 0; hd.bot = H_ROWS - 1; }
        else if ((a == 0 ? 1 : a) < (b == 0 ? H_ROWS : b) && (b == 0 ? H_ROWS : b) <= H_ROWS) { hd.top = a == 0 ? 0 : a - 1; hd.bot = b == 0 ? H_ROWS - 1 : b - 1; }
        hd.row = 0; hd.col = 0; hd.wrap = 0;
        break;
    }
    case 's': hd.srow = hd.row; hd.scol = hd.col; break;
    case 'u': hd.row = hd.srow; hd.col = hd.scol; hd.wrap = 0; break;
    default: break;
    }
}
static void hd_wide(unsigned g)                          /* a kanji: two cells (the terminal of ysd8005_term.v: ST_PUT .. ST_PUT3) */
{
    uint8_t at = hd_attr();
    int ca;
    hd.ps = 0;
    if (hd.wrap || hd.col == H_COLS - 1) { hd.col = 0; hd.wrap = 0; hd_lf(); }
    ca = hd.row * H_COLS + hd.col;
    if ((hd.ch[ca] & 0xF000) == 0x2000 && hd.col != 0) { hd.ch[ca - 1] = 0x20; hd.at[ca - 1] = at; }                     /* a right half under the new one: its left half goes */
    if ((hd.ch[ca + 1] & 0xF000) == 0x1000 && hd.col + 2 <= H_COLS - 1) { hd.ch[ca + 2] = 0x20; hd.at[ca + 2] = at; }    /* a left half at col+1: its right half goes */
    hd.ch[ca] = (uint16_t)(0x1000 | g); hd.at[ca] = at;
    hd.ch[ca + 1] = (uint16_t)(0x2000 | g); hd.at[ca + 1] = at;
    if (hd.col + 1 == H_COLS - 1) { hd.col = H_COLS - 1; hd.wrap = 1; } else hd.col += 2;
}
static void hd_term(uint8_t b)
{
    uint8_t at;
    switch (hd.ps) {
    case 1:                                                  /* after ESC */
        hd.ps = 0;
        switch (b) {
        case '[': hd.ps = 2; memset(hd.pr, 0, 4); hd.pi = 0; hd.priv = 0; break;
        case '7': hd.srow = hd.row; hd.scol = hd.col; break;
        case '8': hd.row = hd.srow; hd.col = hd.scol; hd.wrap = 0; break;
        case 'D': hd_lf(); break;
        case 'E': hd.col = 0; hd.wrap = 0; hd_lf(); break;
        case 'M':
            hd.wrap = 0;
            if (hd.row == hd.top) hd_scroll(hd.top, hd.bot, 0);
            else if (hd.row != 0) hd.row--;
            break;
        case 'c':
            hd.row = 0; hd.col = 0; hd.wrap = 0; hd.top = 0; hd.bot = H_ROWS - 1; hd.fg = 7; hd.bg = 0; hd.bold = 0; hd.rev = 0;
            hd_reset_screen(0x07); break;
        case '%': hd.ps = 3; break;
        case 0x1b: hd.ps = 1; break;
        default: break;
        }
        return;
    case 2:                                                  /* inside ESC [ */
        if (b >= '0' && b <= '9') { int v = hd.pr[hd.pi] * 10 + (b & 15); hd.pr[hd.pi] = v > 255 ? 255 : v; }
        else if (b == ';') { if (hd.pi != 3) hd.pi++; }
        else if (b == '?' || b == '<' || b == '=' || b == '>') hd.priv = 1;
        else if (b >= 0x40 && b <= 0x7e) { hd.ps = 0; hd.cmd = b; hd_csi(); }
        else if (b == 0x1b) hd.ps = 1;
        else if (b == 0x18 || b == 0x1a) hd.ps = 0;
        return;
    case 3: hd.ps = 0; return;                               /* after ESC %: the next byte is taken */
    default: break;
    }
    if (b == 0x1b) hd.ps = 1;
    else if (b == 0x0a || b == 0x0b) hd_lf();
    else if (b == 0x0d) { hd.col = 0; hd.wrap = 0; }
    else if (b == 0x08) { if (hd.col) hd.col--; hd.wrap = 0; }
    else if (b == 0x09) { hd.col = ((hd.col >> 3) == ((H_COLS - 1) >> 3)) ? H_COLS - 1 : ((hd.col >> 3) + 1) << 3; hd.wrap = 0; }
    else if (b == 0x0c) { hd.row = 0; hd.col = 0; hd.wrap = 0; hd_reset_screen(hd_attr()); }
    else if (b >= 0x20 && b != 0x7f) {
        if (hd.wrap) { hd.col = 0; hd.wrap = 0; hd_lf(); }
        at = hd_attr();
        {
            int ca = hd.row * H_COLS + hd.col;
            if ((hd.ch[ca] & 0xF000) == 0x2000 && hd.col != 0) { hd.ch[ca - 1] = 0x20; hd.at[ca - 1] = at; }              /* over a right half: its left half goes */
            else if ((hd.ch[ca] & 0xF000) == 0x1000 && hd.col != H_COLS - 1) { hd.ch[ca + 1] = 0x20; hd.at[ca + 1] = at; }   /* over a left half: its right half goes */
            hd.ch[ca] = b; hd.at[ca] = at;
        }
        if (hd.col == H_COLS - 1) hd.wrap = 1; else hd.col++;
    }
}

/* The character decoder in front of the terminal (ysd8005_decode.v): the console bytes are UTF-8 (mode 1, the reset value), EUC-JP (2), Shift_JIS (3) or raw (0);
 * ESC % G / E / S / @ select the set.  A kanji becomes a glyph number of the kanji image (JIS X 0208 rows 1-8 and 16-47), anything else without a glyph a box (KJ_GETA),
 * a broken sequence a "?" and the byte that broke it is read again. */
static unsigned hd_compact(unsigned k, unsigned t) { unsigned r = (k <= 8) ? k - 1 : k - 8; return r * 94 + t - 1; }
static unsigned kj_word(unsigned off) { return off + 1 < kanji_len ? kanji_img[off] | (kanji_img[off + 1] << 8) : 0xFFFF; }
static void hd_wide_jis(unsigned ku, unsigned ten)
{
    if (ku >= 1 && ten >= 1 && ten <= 94 && (ku <= 8 || (ku >= 16 && ku <= 47))) hd_wide(hd_compact(ku, ten)); else hd_wide(KJ_GETA);
}
static void hd_put(uint8_t cur)
{
    for (;;) {                                           /* (a second turn: the byte that broke a sequence) */
        int f_lt80 = cur < 0x80, bad = 0;
        if (cur == 0x1b) {
            if (hd.ms) bad = 1; else { hd.desc = 1; hd_term(cur); return; }
        } else if (hd.desc && !hd.ms && f_lt80) {
            if (hd.desc == 1) hd.desc = (cur == 0x25) ? 2 : 0;
            else {
                hd.desc = 0;
                switch (cur) { case 'G': hd.mode = 1; break; case 'E': hd.mode = 2; break; case 'S': hd.mode = 3; break; case '@': hd.mode = 0; break; default: break; }
            }
            hd_term(cur); return;
        } else if (f_lt80 && !(hd.mode == 3 && hd.ms == 1 && cur >= 0x40)) {
            if (hd.ms) bad = 1; else { hd_term(cur); return; }
        } else switch (hd.mode) {
        case 0: hd_term(cur); return;
        case 1:
            hd.desc = 0;
            if (hd.ms == 0) {
                if (cur >= 0xc2 && cur <= 0xdf) { hd.ms = 1; hd.big = 0; hd.cp = cur & 0x1f; return; }
                if (cur >= 0xe0 && cur <= 0xef) { hd.ms = 2; hd.big = 0; hd.cp = cur & 0x0f; return; }
                if (cur >= 0xf0 && cur <= 0xf7) { hd.ms = 3; hd.big = 1; hd.cp = 0; return; }
                hd_term('?'); return;
            } else if ((cur & 0xc0) == 0x80) {
                unsigned cp;
                hd.cp = ((hd.cp << 6) | (cur & 0x3f)) & 0xffff;
                if (--hd.ms) return;
                cp = hd.cp;                              /* complete */
                if (hd.big) hd_wide(KJ_GETA);
                else if (cp < 0x80) hd_term((uint8_t)cp);
                else if (cp < 0xa0) ;
                else if (cp < 0x100) hd_term((uint8_t)cp);
                else if (cp >= 0xff61 && cp <= 0xff9f) hd_term((uint8_t)(cp - 0x61 + 0xa1));
                else if (!kanji_img) hd_wide(KJ_GETA);
                else {
                    unsigned pg = kj_word(KJ_DIR + 2 * (cp >> 8)), g;
                    if (pg == 0xFFFF) hd_wide(KJ_GETA);
                    else {
                        g = kj_word(KJ_PAGES + ((pg & 0x7f) << 9) + 2 * (cp & 255));
                        hd_wide(g == 0xFFFF ? KJ_GETA : (g & 0xfff));
                    }
                }
                return;
            } else bad = 1;
            break;
        case 2:
            hd.desc = 0;
            if (hd.ms == 0) {
                if (cur >= 0xa1 && cur <= 0xfe) { hd.l1 = cur; hd.ms = 1; return; }
                if (cur == 0x8e) { hd.ms = 2; return; }
                if (cur == 0x8f) { hd.ms = 3; return; }
                hd_term(cur); return;
            } else if (hd.ms == 1) {
                if (cur >= 0xa1 && cur <= 0xfe) { hd.ms = 0; hd_wide_jis(((hd.l1 & 0x7f) - 32) & 0x7f, ((cur & 0x7f) - 32) & 0x7f); return; }
                bad = 1;
            } else if (hd.ms == 2) {
                if (cur >= 0xa1 && cur <= 0xdf) { hd.ms = 0; hd_term(cur); return; }
                bad = 1;
            } else if (hd.ms == 3) { hd.ms = 4; return; }
            else { hd.ms = 0; hd_wide(KJ_GETA); return; }
            break;
        default:
            hd.desc = 0;
            if (hd.ms == 0) {
                if ((cur >= 0x81 && cur <= 0x9f) || (cur >= 0xe0 && cur <= 0xfc)) { hd.l1 = cur; hd.ms = 1; return; }
                hd_term(cur); return;
            } else if ((cur >= 0x40 && cur <= 0x7e) || (cur >= 0x80 && cur <= 0xfc)) {
                unsigned a = (uint8_t)(hd.l1 >= 0xe0 ? hd.l1 - 0xc1 : hd.l1 - 0x81), b = (uint8_t)(cur >= 0x80 ? cur - 0x41 : cur - 0x40), ku, ten;
                if (b >= 94) { ku = ((a & 0x3f) << 1) + 2; ten = (b & 0x7f) - 93; }
                else         { ku = ((a & 0x3f) << 1) + 1; ten = (b & 0x7f) + 1; }
                hd.ms = 0; hd_wide_jis(ku & 0x7f, ten & 0x7f); return;
            }
            bad = 1;
            break;
        }
        if (!bad) return;
        hd.ms = 0; hd_term('?');                         /* an invalid sequence: "?" now, the byte that broke it again */
    }
}
static void hd_dump(void)
{
    FILE *f;
    int r, c;
    if (!screen_file) return;
    f = fopen(screen_file, "w");
    if (!f) { fprintf(stderr, "ysd-sim: cannot write %s\n", screen_file); return; }
    for (r = 0; r < H_ROWS; r++) { for (c = 0; c < H_COLS; c++) fprintf(f, "%04X", hd.ch[r * H_COLS + c]); fputc('\n', f); }
    for (r = 0; r < H_ROWS; r++) { for (c = 0; c < H_COLS; c++) fprintf(f, "%02X", hd.at[r * H_COLS + c]); fputc('\n', f); }
    fprintf(f, "cursor %d %d\n", hd.row, hd.col);
    fclose(f);
}

/* YSD8004 INTC */
static struct { uint8_t stat, mask; } intc = { 0, 0x04 };

enum { MT_ROM, MT_BRAM, MT_IO, MT_RAM };               /* the boot ROM (and the program ROM), the boot RAM, the I/O page, the RAM */
enum { MK_READ, MK_WRITE, MK_WRITE8 };                 /* a read (also a fetch and a byte read), a word write, a byte write */
static struct {
    int on;
    char name[80];
    int bus[4][3];
    int prefetch;                                       /* 1: a fetch overlaps the other clocks E of the instruction before it (an estimate of a prefetch queue) */
    int e_alu, e_bcc_t, e_bcc_n, e_jmp, e_jmp_n, e_call, e_ret, e_mul, e_div, e_push, e_push_n, e_pop, e_pop_n, e_trap, e_update, e_wait, e_cmp, e_lea, e_xchg, e_scc, e_memop;
    int sdram;                                          /* 1: the open rows and the refresh of the SDRAM of the Tang Nano 20K (sdram_extra) */
    int sd_read;                                        /* the clocks a card needs before it sends the data of a block (added to every block read) */
} mt = { 0, "", { {2,2,2}, {2,2,2}, {2,2,2}, {2,2,2} }, 0, 1, 3, 1, 3, 1, 3, 3, 9, 18, 1, 1, 1, 1, 20, 0, 1, 1, 1, 1, 1, 0, 0, 0 };

/* YSD8003 storage controller (SD card, SPI mode) -- behaviour of ref/ysd8003_storage_design_v0_3.md (RTL v0.7):
 * 8-bit MMIO at FFCA0..FFCB1, automatic card initialisation after reset (EXEC during it is pended),
 * single-block read (CMD17) for every EXEC (WRITE_SETUP is NOT implemented in the RTL, design doc D-1),
 * BUSY latch on STAT, STAT read wait-state only on the pended-EXEC path (U-13), 1-clock IRQ pulse -> INTC bit1.
 * The card itself is the host file given with -S (an external SD-card model for the testbench).  Timing is an
 * ESTIMATE (ISA.md 9.0): init 6872 clocks with a card (RTL measurement), 4100 without; a 512-byte block read =
 * 16 clocks per byte (SCK 2 MHz) x (6 cmd + 2 R1 + 2 token + 512 data + 2 CRC) + 20; a failed transfer (R1 != 0,
 * no/uninitialised card, LBA beyond the end) = 16 x (6 + 10) + 20 clocks.
 *
 * YSD8003A (-sd 8003a, docs/YSD8003A.md): the same registers plus a working WRITE_SETUP (single-block write, CMD24),
 * SD_ERRCODE at FFCA1 (why the last transfer failed) and SD_ID at FFCAD (bit0 = writes supported, bit1 = card write
 * protected).  WRITE_SETUP is consumed by the next EXEC (the default is a read).  A 512-byte block write = 16 clocks per
 * byte x (6 cmd + 2 R1 + 1 gap + 1 token + 512 data + 2 CRC + 1 response) + 12000 clocks of card programming (an estimate)
 * + 20; a rejected write = the same without the programming time.  Writes change the card image in memory; -sdw also
 * writes the sector to the image file. */
#define STOR_BASE      0xFFCA0
#define SD_INIT_OK_CLK 6872
#define SD_INIT_OK_CLK_A (SD_INIT_OK_CLK + 224 + 970)       /* YSD8003A: + CMD58 (the OCR must have CCS = 1) + CMD9 (the CSD gives the card size; scaled from the RTL: CMD9 adds 2661 of the 18869 clocks the first EXEC takes) */
#define SD_INIT_NO_CLK 4100
#define SD_READ_CLK    (16 * (6 + 2 + 2 + 512 + 2) + 20)
#define SD_ERR_CLK     (16 * (6 + 10) + 20)
#define SD_WRITE_CLK   (16 * (6 + 2 + 1 + 1 + 512 + 2 + 1) + 20)   /* + SD_PROG_CLK for an accepted write */
#define SD_PROG_CLK    12000
#define SD_WR_TMO_CLK  (CPU_HZ / 4)                         /* host timeout for the programming time: 250 ms */
enum { SE_NONE, SE_INIT, SE_RANGE, SE_CMD, SE_TOKEN, SE_WCRC, SE_WFAULT, SE_WBUSY, SE_WPROT };   /* SD_ERRCODE */
static struct {
    uint8_t cmd, stat, irqctrl;               /* stat: bit1 ERROR, bit2 READY (reset: READY) */
    uint32_t lba;
    uint16_t bufptr;                          /* 9 bit */
    int busy_latch, init_active, init_ok, exec_pending, exec_active, in_flight, exec_err;
    int exec_wr;                              /* 8003A: the accepted EXEC is a write (WRITE_SETUP is taken at the EXEC) */
    int wr_pend, op_write, errcode;           /* 8003A: WRITE_SETUP given / the transfer in flight is a write / SD_ERRCODE */
    uint64_t init_end, exec_end;
    uint8_t buf[512];
} sd = { .stat = 4, .init_active = 1 };
static uint8_t *disk_img; static size_t disk_len; static uint32_t disk_sectors;
static int stor_pulse;
static uint64_t sd_reads, sd_errors, sd_writes;
static int opt_sd_sc;                                       /* -sdsc: a byte addressed SDSC card (OCR CCS = 0): the initialisation fails (INIT error) */
static int opt_sd_a, opt_sd_wr, opt_sd_ro;                  /* -sd 8003a, -sdw (persist writes), -sdro (write protected) */
static int opt_sd_nowp;                                     /* -nowp: the YSD8003A without the word port (the Tang Nano 9K build): SD_ID bit2 = 0, FCB6 / FCB7 read 0 */
static const char *sd_path;
static int sd_bad_lba = -1, sd_bad_code;                    /* -sdbad LBA:CODE: a write to that block fails with CODE (5, 6 or 7) */

static void sd_start_exec(void)
{
    int ok = disk_img && sd.init_ok && sd.lba < disk_sectors;
    sd.op_write = sd.exec_wr;
    sd.errcode = SE_NONE;
    if (!ok) sd.errcode = (disk_img && sd.init_ok) ? SE_RANGE : SE_INIT;
    else if (sd.op_write && opt_sd_ro) { ok = 0; sd.errcode = SE_WPROT; }
    sd.exec_err = !ok; sd.in_flight = 1;
    sd.exec_end = cycles + (ok ? (sd.op_write ? SD_WRITE_CLK + SD_PROG_CLK : SD_READ_CLK + mt.sd_read) : SD_ERR_CLK);
    if (ok && sd.op_write && (int64_t)sd.lba == sd_bad_lba) {         /* injected card fault */
        sd.exec_err = 1; sd.errcode = sd_bad_code;
        sd.exec_end = cycles + SD_WRITE_CLK + (sd_bad_code == SE_WBUSY ? SD_WR_TMO_CLK : 0);    /* a card that stays busy runs into the 250 ms timeout */
    }
}
static void sd_persist(void)
{
    FILE *f = sd_path ? fopen(sd_path, "r+b") : NULL;
    if (!f) { fprintf(stderr, "ysd-sim: cannot write %s\n", sd_path ? sd_path : "(no card file)"); return; }
    fseek(f, (long)sd.lba * 512, SEEK_SET);
    if (fwrite(disk_img + (size_t)sd.lba * 512, 1, 512, f) != 512) fprintf(stderr, "ysd-sim: write error on %s\n", sd_path);
    fclose(f);
}
static void sd_complete(void)
{
    sd.in_flight = 0; sd.exec_active = 0;
    if (sd.exec_err) { sd.stat = 2; sd_errors++; }
    else if (sd.op_write) {
        memcpy(disk_img + (size_t)sd.lba * 512, sd.buf, 512);
        if (opt_sd_wr) sd_persist();
        sd.stat = 4; sd_writes++;
    }
    else { memcpy(sd.buf, disk_img + (size_t)sd.lba * 512, 512); sd.stat = 4; sd_reads++; }
    if (sd.irqctrl & 1) stor_pulse = 1;
    if (opt_uart_trace) fprintf(stderr, "[sd %llu: %s done lba=%u stat=%u err=%d]\n", (unsigned long long)cycles, sd.op_write ? "write" : "transfer", sd.lba, sd.stat, sd.errcode);
}
static void sd_init_done(void)
{
    sd.init_active = 0;
    if (!sd.init_ok) {                                       /* S_ERROR: ERROR, pended EXEC discarded (v0.7 U-15) */
        sd.stat = 2; sd.exec_pending = 0; sd.exec_active = 0; sd.errcode = SE_INIT; sd.wr_pend = 0;
        if (sd.irqctrl & 1) stor_pulse = 1;
    } else if (sd.exec_pending) { sd.exec_pending = 0; sd_start_exec(); }
}
static void sd_tick(void)
{
    if (sd.init_active && cycles >= sd.init_end) sd_init_done();
    if (sd.in_flight && cycles >= sd.exec_end) sd_complete();
}
static void sd_stall(void)                                   /* ready_o = 0 on a STAT read while a transfer is in flight */
{
    while (sd.exec_active && !(sd.stat & 6)) {
        uint64_t t = sd.init_active ? sd.init_end : sd.exec_end;
        if (t > cycles) cycles = t;
        sd_tick();
    }
}
static void sd_exec(void)
{
    if (sd.in_flight || sd.exec_pending) return;
    sd.busy_latch = 1; sd.stat = 0; sd.bufptr = 0; sd.errcode = SE_NONE;
    sd.exec_wr = opt_sd_a && sd.wr_pend; sd.wr_pend = 0;     /* WRITE_SETUP is used up by this EXEC (taken now: SD_CMD written while the EXEC is pended changes nothing) */
    if (sd.init_active) { sd.exec_pending = 1; sd.exec_active = 1; }
    else { sd.exec_active = 0; sd_start_exec(); }           /* U-13: no wait-state on a direct EXEC */
}
static uint8_t sd_read8(unsigned off)
{
    switch (off) {
    case 0x00: return sd.cmd;
    case 0x01: return opt_sd_a ? (uint8_t)sd.errcode : 0;                // SD_ERRCODE (8003A)
    case 0x02: {
        if (sd.exec_active && !(sd.stat & 6)) { sd.busy_latch = 0; sd_stall(); }   /* D-10 */
        uint8_t v = sd.busy_latch ? 1 : sd.stat;
        sd.busy_latch = 0;
        return v;
    }
    case 0x04: return sd.lba & 0xFF;
    case 0x05: return (sd.lba >> 8) & 0xFF;
    case 0x06: return (sd.lba >> 16) & 0xFF;
    case 0x07: return (sd.lba >> 24) & 0xFF;
    case 0x08: return sd.bufptr & 0xFF;
    case 0x09: return sd.bufptr >> 8;
    case 0x0A: { uint8_t v = sd.buf[sd.bufptr]; if (!(opt_sd_a && sd.in_flight && sd.op_write)) sd.bufptr = (sd.bufptr + 1) & 511; return v; }   // (8003A: BUF_PTR is the card's address during a write)
    case 0x0C: return sd.irqctrl;
    case 0x0D: return opt_sd_a ? (uint8_t)(1 | (opt_sd_ro ? 2 : 0) | (opt_sd_nowp ? 0 : 4)) : 0;   // SD_ID (8003A): bit0 writes, bit1 write protected, bit2 the word port
    case 0x16: return (opt_sd_a && !opt_sd_nowp) ? sd.buf[sd.bufptr & 0x1FE] : 0;                // SD_DATAW low byte (8003A): the even byte of the pair at BUF_PTR, no side effect
    case 0x17: if (!opt_sd_a || opt_sd_nowp) return 0;                                         // SD_DATAW high byte: the odd byte; BUF_PTR += 2 (not while a write sends the buffer)
               { uint8_t v = sd.buf[(sd.bufptr & 0x1FE) + 1]; if (!(sd.in_flight && sd.op_write)) sd.bufptr = (sd.bufptr + 2) & 511; return v; }
    case 0x0E: return disk_sectors & 0xFF;
    case 0x0F: return (disk_sectors >> 8) & 0xFF;
    case 0x10: return (disk_sectors >> 16) & 0xFF;
    case 0x11: return disk_sectors >> 24;
    default: return 0;                                       /* upper bytes of 16-bit registers read as 0 */
    }
}
static void sd_write8(unsigned off, uint8_t v)
{
    switch (off) {
    case 0x00: sd.cmd = v;
        if (v == 0) sd.wr_pend = 0;
        else if (v == 1) sd.wr_pend = opt_sd_a;             // 8003: WRITE_SETUP is only held (design doc D-1)
        else if (v == 2) sd_exec();
        break;
    case 0x04: sd.lba = (sd.lba & ~0xFFu) | v; break;
    case 0x05: sd.lba = (sd.lba & ~0xFF00u) | ((uint32_t)v << 8); break;
    case 0x06: sd.lba = (sd.lba & ~0xFF0000u) | ((uint32_t)v << 16); break;
    case 0x07: sd.lba = (sd.lba & 0x00FFFFFFu) | ((uint32_t)v << 24); break;
    case 0x08: if (!(opt_sd_a && sd.in_flight && sd.op_write)) sd.bufptr = (sd.bufptr & 0x100) | v; break;
    case 0x09: if (!(opt_sd_a && sd.in_flight && sd.op_write)) sd.bufptr = (sd.bufptr & 0xFF) | ((v & 1) << 8); break;
    case 0x0A:
        if (opt_sd_a && (sd.in_flight || sd.exec_pending)) break;      // 8003A: no buffer writes during a transfer
        sd.buf[sd.bufptr] = v; sd.bufptr = (sd.bufptr + 1) & 511; break;
    case 0x16: if (opt_sd_a && !opt_sd_nowp && !(sd.in_flight || sd.exec_pending)) sd.buf[sd.bufptr & 0x1FE] = v; break;         // SD_DATAW low byte (8003A)
    case 0x17: if (opt_sd_a && !opt_sd_nowp && !(sd.in_flight || sd.exec_pending)) { sd.buf[(sd.bufptr & 0x1FE) + 1] = v; sd.bufptr = (sd.bufptr + 2) & 511; } break;   // high byte: BUF_PTR += 2
    case 0x0C: sd.irqctrl = v & 3; break;
    default: break;                                          /* STAT, DISK_*: read only */
    }
}

/* host input */
static uint8_t *in_buf; static size_t in_len, in_pos;
static int in_from_stdin = 1, stdin_eof;

static int host_getc(void)
{
    if (in_buf) { if (in_pos < in_len) return in_buf[in_pos++]; return -1; }
    if (!in_from_stdin || stdin_eof) return -1;
    struct pollfd p = { 0, POLLIN, 0 };
    if (poll(&p, 1, 0) <= 0) return -1;
    uint8_t c;
    ssize_t n = read(0, &c, 1);
    if (n == 0) { stdin_eof = 1; return -1; }
    if (n < 0) return -1;
    return c;
}

static void dev_tick(void)
{
    uint32_t cyc32 = (uint32_t)(cycles - cyc_ofs);
    if (uart.tx_busy && cycles >= uart.tx_done) { uart.tx_busy = 0; if (!opt_tx_fifo) uart.stat |= 1; }
    if (opt_tx_fifo && !uart.tx_busy && uart.tx_n) {            /* the serializer takes the head of the TX FIFO (baud latched per character) */
        uint8_t c = uart.txf[uart.tx_rd];
        uart.tx_rd = (uart.tx_rd + 1) & (FIFO_DEPTH - 1); uart.tx_n--;
        putchar(c);
        if (hd.ctrl & 1) hd_put(c);
        if (c == '\n') fflush(stdout);
        uart.tx_busy = 1; uart.tx_done = cycles + 10ull * ((unsigned)uart.baud + 1);
        if (opt_uart_trace) fprintf(stderr, "[uart %llu: TX FIFO -> serializer %02X, %u left]\n", (unsigned long long)cycles, c, uart.tx_n);
    }
    if (opt_tx_fifo) uart.stat = (uart.stat & ~1) | (uart.tx_n < FIFO_DEPTH ? 1 : 0);          /* TX_READY = the FIFO is not full */
    /* RX arrival: the testbench drives one frame every opt_rx_pace clocks (rx_valid_i pulse).
     * Legacy UART (YSD8001 v0.4, rx_accept = rx_valid & ~RX_READY): a character arriving while RX_READY is still set is
     * DROPPED (first one wins).  16-stage FIFO: it is pushed unless the FIFO is full (decided on the current fill, a
     * simultaneous POP does not count) and dropped otherwise.  With -F the testbench itself waits (RX_READY=0 / FIFO not
     * full) before driving the next frame (lossless scripted input). */
    static unsigned poll_div;
    if (cycles >= uart.next_rx && (++poll_div & 0x3F) == 0 && !(opt_rx_flow && (opt_rx_fifo ? uart.rx_n >= FIFO_DEPTH : (uart.stat & 2)))) {
        int c = host_getc();
        if (c >= 0) {
            uart.next_rx = cycles + opt_rx_pace;
            if (opt_rx_fifo) {
                if (uart.rx_n < FIFO_DEPTH) {
                    uart.rxf[uart.rx_wr] = (uint8_t)c; uart.rx_wr = (uart.rx_wr + 1) & (FIFO_DEPTH - 1); uart.rx_n++;
                    uart.rx_buf = (uint8_t)c;                                                  /* last value stored */
                    if (uart.rx_n > rx_fifo_max) rx_fifo_max = uart.rx_n;
                    if (opt_uart_trace) fprintf(stderr, "[uart %llu: rx accept %02X, FIFO %u]\n", (unsigned long long)cycles, c, uart.rx_n);
                } else {
                    rx_overruns++; rx_fifo_ovr++;
                    if (opt_uart_trace) fprintf(stderr, "[uart %llu: RX FIFO FULL, dropped %02X]\n", (unsigned long long)cycles, c);
                }
            } else if (uart.stat & 2) {
                rx_overruns++;
                if (opt_uart_trace) fprintf(stderr, "[uart %llu: RX OVERRUN, dropped %02X]\n", (unsigned long long)cycles, c);
            } else {
                uart.rx_buf = c; uart.stat |= 2; rx_pulse = 1;
                if (opt_uart_trace) fprintf(stderr, "[uart %llu: rx accept %02X]\n", (unsigned long long)cycles, c);
            }
        }
    }
    if (opt_rx_fifo) uart.stat = (uart.stat & ~2) | (uart.rx_n ? 2 : 0);                       /* RX_READY = the FIFO is not empty */
    if (tmr.armed && tmr.timer_en && tmr.irq_en && cyc32 >= tmr.cnt) { tmr.armed = 0; tmr.irq_req = 1; }
    /* YSD8004: latch allowed sources */
    sd_tick();
    /* YSD8004 sources: RX = a level while the RX FIFO is not empty (FIFO) or a 1-clock pulse (legacy; design 15.3.1 case I-1),
     * TX = the TX_READY level, STOR = a 1-clock pulse */
    uint8_t src = ((opt_rx_fifo ? uart.rx_n != 0 : rx_pulse) ? 1 : 0) | (stor_pulse ? 2 : 0) | ((uart.stat & 1) ? 4 : 0);
    rx_pulse = 0; stor_pulse = 0;
    intc.stat |= src & ~intc.mask;
}

static inline int irq1_line(void) { return intc.stat != 0; }

/* YSD8007 NPU (docs/YSD8007.md): INT8 GEMV / ARGMAX / RELU on a 32 KB local memory.  The result is computed when the command is written; BUSY
 * lasts for the clocks of the timing formula (section 5), and while it lasts the memory window and the parameters are closed (writes ignored,
 * ADDR / DATA read 0), so the program cannot see the result early. */
#define NPU_BASE   0xFFD00
#define NPU_END    0xFFD38
#define NPU2_BASE  0xFED00                    /* the same registers at FED00-FED37: the page that SORA maps for a program with F_NPU (it must not see the rest of the I/O page) */
#define NPU2_END   0xFED38
#define NPU_MEMSZ  0x8000
#define NPU_MACS   8
static uint8_t npu_mem[NPU_MEMSZ];
static struct {
    uint8_t  cmd, done, err, running, wlat;
    uint16_t addr, p[8];             /* p: A_BASE X_BASE Y_BASE ROWS COLS B_BASE SHIFT FLAGS (FD10..FD1E) */
    uint16_t result, resmax, cyc;
    uint16_t dma[4];                 /* DMA: RAM address low 16 bits, bits 18:16, the local address, the length in bytes (FD2C..FD32) */
    uint64_t busy_until;
} npu;
enum { NP_A, NP_X, NP_Y, NP_ROWS, NP_COLS, NP_B, NP_SHIFT, NP_FLAGS };

static void npu_upd(void)
{
    if (npu.running && cycles >= npu.busy_until) { npu.running = 0; npu.done = 1; }
}

static void npu_start(uint8_t cmd)
{
    npu_upd();
    npu.cmd = cmd;
    if (npu.running) { npu.err = 1; npu.done = 1; return; }                    /* a command while BUSY: the running one goes on */
    uint32_t A = npu.p[NP_A], X = npu.p[NP_X], Y = npu.p[NP_Y], M = npu.p[NP_ROWS], N = npu.p[NP_COLS], B = npu.p[NP_B];
    unsigned sh = npu.p[NP_SHIFT] & 31, fl = npu.p[NP_FLAGS];
    uint64_t clk = 0;
    int bad = 0;
    uint32_t G = (N + 7) / 8, CP = 8 * G;                                      /* words per row; the row stride in bytes (rows are padded to 8 bytes) */
    uint32_t G16 = (N + 3) / 4;                                                /* GEMV16: words (4 INT16 each) per row; the row stride is 8 * G16 bytes too */
    if (cmd == 1) {
        bad = M == 0 || N == 0 || (A & 7) || (X & 7) || A + M * CP > NPU_MEMSZ || X + CP > NPU_MEMSZ || Y + ((fl & 4) ? 4 : 1) * M > NPU_MEMSZ
              || ((fl & 2) && ((B & 3) || B + 4 * M > NPU_MEMSZ));
    } else if (cmd == 6) {                                                      /* GEMV16 (docs/YSD8007.md 0.5) */
        bad = M == 0 || N == 0 || (A & 7) || (X & 7) || A + M * 8 * G16 > NPU_MEMSZ || X + 8 * G16 > NPU_MEMSZ || Y + ((fl & 4) ? 4 : 2) * M > NPU_MEMSZ
              || ((fl & 2) && ((B & 3) || B + 4 * M > NPU_MEMSZ));
    } else if (cmd == 2 || cmd == 3) {
        bad = N == 0 || (X & 7) || X + CP > NPU_MEMSZ || (cmd == 3 && ((Y & 7) || Y + CP > NPU_MEMSZ));
    } else if (cmd == 4 || cmd == 5) {                                          /* DMA_IN: RAM -> local, DMA_OUT: local -> RAM (words; the RAM address is physical) */
        uint32_t ra = npu.dma[0] | ((uint32_t)npu.dma[1] << 16), la = npu.dma[2], len = npu.dma[3];
        bad = len == 0 || (len & 1) || (ra & 1) || (la & 1) || npu.dma[1] > 15 || la + len > NPU_MEMSZ || ra + len > RAM_SIZE;
        if (!bad) {
            for (uint32_t i = 0; i < len; i++) { if (cmd == 4) npu_mem[la + i] = mem[ra + i]; else mem[ra + i] = npu_mem[la + i]; }
            clk = 3 + 2 * (len / 2);                                           /* (the RTL needs the clocks of the RAM: about 12 per word on the 20K) */
        }
    } else bad = 1;
    if (bad) { npu.err = 1; npu.done = 1; npu.cyc = 0; return; }
    if (cmd == 1) {
        for (uint32_t i = 0; i < M; i++) {
            uint32_t acc = 0;
            for (uint32_t j = 0; j < N; j++) acc += (uint32_t)((int)(int8_t)npu_mem[A + i * CP + j] * (int)(int8_t)npu_mem[X + j]);
            if (fl & 2) acc += npu_mem[B + 4 * i] | (npu_mem[B + 4 * i + 1] << 8) | (npu_mem[B + 4 * i + 2] << 16) | ((uint32_t)npu_mem[B + 4 * i + 3] << 24);
            if (fl & 4) {
                for (int k = 0; k < 4; k++) npu_mem[Y + 4 * i + k] = (acc >> (8 * k)) & 0xFF;
            } else {
                int32_t v = (int32_t)acc;
                if (sh) v = (int32_t)(acc + (1u << (sh - 1))) >> sh;
                if (fl & 1) v = v < 0 ? 0 : v;
                npu_mem[Y + i] = (uint8_t)(v > 127 ? 127 : v < -128 ? -128 : v);
            }
        }
        clk = 3 + (uint64_t)M * (G + 8 + ((fl & 4) ? 4 : 1));
    } else if (cmd == 6) {
        for (uint32_t i = 0; i < M; i++) {
            int64_t acc = 0;                                                   /* 48 bits: wraps */
            for (uint32_t j = 0; j < N; j++) {
                int16_t a16 = (int16_t)(npu_mem[A + i * 8 * G16 + 2 * j] | (npu_mem[A + i * 8 * G16 + 2 * j + 1] << 8));
                int16_t x16 = (int16_t)(npu_mem[X + 2 * j] | (npu_mem[X + 2 * j + 1] << 8));
                acc += (int64_t)a16 * x16;
            }
            if (fl & 2) acc += (int32_t)(npu_mem[B + 4 * i] | (npu_mem[B + 4 * i + 1] << 8) | (npu_mem[B + 4 * i + 2] << 16) | ((uint32_t)npu_mem[B + 4 * i + 3] << 24));
            acc = (int64_t)((uint64_t)acc << 16) >> 16;                       /* 48 bit two's complement */
            if (fl & 4) {
                for (int k = 0; k < 4; k++) npu_mem[Y + 4 * i + k] = ((uint64_t)acc >> (8 * k)) & 0xFF;
            } else {
                int64_t v = acc;
                if (sh) { v += (int64_t)1 << (sh - 1); v = (int64_t)((uint64_t)v << 16) >> 16; v >>= sh; }
                if (fl & 1) v = v < 0 ? 0 : v;
                v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
                npu_mem[Y + 2 * i] = (uint8_t)(v & 0xFF); npu_mem[Y + 2 * i + 1] = (uint8_t)((v >> 8) & 0xFF);
            }
        }
        clk = 3 + (uint64_t)M * (G16 + 8 + ((fl & 4) ? 4 : 2));
    } else if (cmd == 2) {
        int best = (int8_t)npu_mem[X]; uint32_t at = 0;
        for (uint32_t j = 1; j < N; j++) if ((int8_t)npu_mem[X + j] > best) { best = (int8_t)npu_mem[X + j]; at = j; }
        npu.result = at; npu.resmax = (uint16_t)(int16_t)best;
        clk = G + 7;
    } else if (cmd == 3) {
        for (uint32_t j = 0; j < N; j++) { int8_t v = (int8_t)npu_mem[X + j]; npu_mem[Y + j] = (uint8_t)(v < 0 ? 0 : v); }
        clk = G + 5;
    }                                                                          /* (DMA_IN / DMA_OUT: the data moved and clk is set above) */
    npu.cyc = clk > 0xFFFF ? 0xFFFF : (uint16_t)clk;
    npu.running = 1; npu.busy_until = cycles + clk;
}

static uint8_t npu_read8(uint32_t off)
{
    npu_upd();
    uint16_t w = 0;
    int hi = off & 1;
    switch (off & ~1u) {
    case 0x00: w = npu.cmd; break;
    case 0x02: w = (npu.running ? 1 : 0) | (npu.done << 1) | (npu.err << 2); break;
    case 0x06: w = npu.running ? 0 : npu.addr; break;
    case 0x08: if (hi || npu.running) return 0; { uint8_t v = npu_mem[npu.addr]; npu.addr = (npu.addr + 1) & (NPU_MEMSZ - 1); return v; }
    case 0x0A:
        if (npu.running) return 0;
        if (!hi) return npu_mem[npu.addr];
        { uint8_t v = npu_mem[(npu.addr + 1) & (NPU_MEMSZ - 1)]; npu.addr = (npu.addr + 2) & (NPU_MEMSZ - 1); return v; }
    case 0x10: case 0x12: case 0x14: case 0x16: case 0x18: case 0x1A: case 0x1C: case 0x1E: w = npu.p[(off - 0x10) >> 1]; break;
    case 0x20: w = npu.result; break;
    case 0x22: w = npu.resmax; break;
    case 0x24: w = npu.cyc; break;
    case 0x26: w = 0x8007; break;
    case 0x28: w = NPU_MACS; break;
    case 0x2A: w = NPU_MEMSZ >> 8; break;
    case 0x2C: case 0x2E: case 0x30: case 0x32: w = npu.dma[(off - 0x2C) >> 1]; break;
    case 0x34: w = 3; break;                                                   /* FEATURES: bit0 DMA, bit1 INT16 (GEMV16) */
    default: break;
    }
    return hi ? w >> 8 : w & 0xFF;
}

static void npu_write8(uint32_t off, uint8_t v)
{
    npu_upd();
    int hi = off & 1;
    switch (off & ~1u) {
    case 0x00: if (!hi) npu_start(v); break;
    case 0x02: if (!hi) { if (v & 2) npu.done = 0; if (v & 4) npu.err = 0; } break;
    case 0x04: if (!hi && (v & 1)) npu.running = 0; break;                       /* ABORT */
    case 0x06: if (!npu.running) npu.addr = hi ? (npu.addr & 0xFF) | ((v & 0x7F) << 8) : (npu.addr & 0x7F00) | v; break;
    case 0x08:
        if (hi || npu.running) break;
        npu_mem[npu.addr] = v; npu.addr = (npu.addr + 1) & (NPU_MEMSZ - 1);
        break;
    case 0x0A:
        if (npu.running) break;
        if (!hi) { npu_mem[npu.addr] = v; break; }                                /* each byte is written when it comes; the upper byte advances ADDR by 2 */
        npu_mem[(npu.addr + 1) & (NPU_MEMSZ - 1)] = v;
        npu.addr = (npu.addr + 2) & (NPU_MEMSZ - 1);
        break;
    case 0x10: case 0x12: case 0x14: case 0x16: case 0x18: case 0x1A: case 0x1C: case 0x1E: {
        if (npu.running) break;
        unsigned r = (off - 0x10) >> 1;
        uint16_t w = hi ? (npu.p[r] & 0xFF) | (v << 8) : (npu.p[r] & 0xFF00) | v;
        npu.p[r] = r == NP_SHIFT ? (w & 31) : r == NP_FLAGS ? (w & 7) : w;
        break;
    }
    case 0x2C: case 0x2E: case 0x30: case 0x32: {
        if (npu.running) break;
        unsigned r = (off - 0x2C) >> 1;
        npu.dma[r] = hi ? (npu.dma[r] & 0xFF) | (v << 8) : (npu.dma[r] & 0xFF00) | v;
        break;
    }
    default: break;
    }
}

/* YSD8008 GPU (docs/YSD8008.md): a 320 x 240 picture of 8 bit pixels in two surfaces, a palette, PIXEL / LINE / FILL / CLS.  A command is carried out when
 * it is written; BUSY lasts for a nominal time (the RTL depends on the SDRAM: the programs wait for BUSY).  While BUSY the parameters and the window are closed.
 * The video is not simulated: -gfx FILE writes the shown surface at exit (the header, the 256 palette entries as rrggbb, then the palette indexes: one line of 320 hex bytes per picture line). */
#define GPU_BASE   0xFFD40
#define GPU_END    0xFFD80
#define GPU2_BASE  0xFED40                    /* the same registers at FED40-FED7F: the page that SORA maps for a program with F_GPU (or F_NPU: the NPU alias FED00-FED37 is in the same page) */
#define GPU2_END   0xFED80
#define GPU_W      320
#define GPU_H      240
#define GPU_SURF   (GPU_W * GPU_H)
#define GPU_WSIZE  0x12C00
#define GPU_FRAME  66667                     /* clocks of a frame (4 MHz / 60) */
#define GPU_VBL    5715                      /* clocks of the vertical blanking at the start of a frame (45 of 525 lines) */
static uint8_t gpu_fb[2][GPU_SURF];
static struct {
    uint8_t  cmd, done, err, running, draw, show, show_next, flip, mode, palcnt, palr, palg, pidx, pdata;
    uint16_t p[5];                           /* X0 Y0 X1 Y1 COLOR (FD4C..FD54) */
    uint16_t q[11];                          /* SRC SX SY W H SADDR_L SADDR_H SPITCH (FD64..FD72), X2 Y2 (FD74, FD76), RAMP (FD78) */
    uint32_t waddr, flip_frame;
    uint64_t busy_until;
    uint8_t  pal[256][3];
    uint8_t  qen;                            /* the command queue is on (FD7A bit0) */
    int      qh, qn;                         /* the queue: the first entry and the number of entries (8 at most) */
    struct { uint8_t cmd, draw; uint16_t p[5], q[11]; } fifo[4];
} gpu;
static const char *gfx_file;

static void gpu_pal_reset(void)
{
    for (int i = 0; i < 256; i++) {
        int r = i >> 5, g = (i >> 2) & 7, b = i & 3;
        gpu.pal[i][0] = (uint8_t)((r << 5) | (r << 2) | (r >> 1));
        gpu.pal[i][1] = (uint8_t)((g << 5) | (g << 2) | (g >> 1));
        gpu.pal[i][2] = (uint8_t)((b << 6) | (b << 4) | (b << 2) | b);
    }
}
static void gpu_exec(uint8_t cmd, uint64_t t0);
static void gpu_upd(void)
{
    while (gpu.running && cycles >= gpu.busy_until) {                              /* a command ends: the next one of the queue starts at that moment */
        uint64_t t = gpu.busy_until;
        gpu.running = 0; gpu.done = 1;
        if (gpu.qn > 0) {
            uint8_t sd = gpu.draw; uint16_t sp[5], sq[11];
            memcpy(sp, gpu.p, sizeof sp); memcpy(sq, gpu.q, sizeof sq);
            uint8_t cmd = gpu.fifo[gpu.qh].cmd;
            gpu.draw = gpu.fifo[gpu.qh].draw; memcpy(gpu.p, gpu.fifo[gpu.qh].p, sizeof sp); memcpy(gpu.q, gpu.fifo[gpu.qh].q, sizeof sq);
            gpu.qh = (gpu.qh + 1) & 3; gpu.qn--;
            gpu_exec(cmd, t);
            gpu.draw = sd; memcpy(gpu.p, sp, sizeof sp); memcpy(gpu.q, sq, sizeof sq);
        }
    }
    if (gpu.flip && (uint32_t)(cycles / GPU_FRAME) != gpu.flip_frame) { gpu.flip = 0; gpu.show = gpu.show_next; }
}
static void gpu_plot(int x, int y, uint8_t c)
{
    if (x >= 0 && x < GPU_W && y >= 0 && y < GPU_H) gpu_fb[gpu.draw][y * GPU_W + x] = c;
}
static uint8_t gpu_px_read(uint32_t a) { return a < GPU_WSIZE ? (a < GPU_SURF ? gpu_fb[gpu.draw][a] : 0) : 0; }
static void gpu_px_write(uint32_t a, uint8_t v) { if (a < GPU_SURF) gpu_fb[gpu.draw][a] = v; }
static int64_t gpu_floordiv(int64_t a, int64_t b) { int64_t q = a / b; if ((a % b != 0) && (a < 0)) q--; return q; }          /* b > 0 */
static uint32_t gpu_body(uint8_t cmd)
{
    int x0 = (int16_t)gpu.p[0], y0 = (int16_t)gpu.p[1], x1 = (int16_t)gpu.p[2], y1 = (int16_t)gpu.p[3];
    uint8_t c = gpu.p[4] & 0xFF;
    uint32_t clk = 8;
    switch (cmd) {
    case 1: gpu_plot(x0, y0, c); clk += 8; break;
    case 2: {
        int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
        int32_t dy = -(y1 > y0 ? y1 - y0 : y0 - y1), sy = y0 < y1 ? 1 : -1;
        int32_t err = dx + dy, x = x0, y = y0;
        for (;;) {
            gpu_plot(x, y, c); clk += 8;
            if (x == x1 && y == y1) break;
            int32_t e2 = 2 * err;
            if (e2 >= dy) { err += dy; x += sx; }
            if (e2 <= dx) { err += dx; y += sy; }
        }
        break;
    }
    case 10: {                                                                 /* TRI: the pixels whose centre is inside (docs/YSD8008.md 4.7), exact integer arithmetic */
        int x2 = (int16_t)gpu.q[8], y2 = (int16_t)gpu.q[9];
        int64_t vx[3] = { x0, x1, x2 }, vy[3] = { y0, y1, y2 };
        int64_t ea_x[3], ea_y[3], eb_y[3], edx[3], edy[3];                 /* the edges, from the upper end to the lower one; a flat edge is never used */
        int64_t ymin = vy[0], ymax = vy[0];
        for (int e = 0; e < 3; e++) {
            int64_t ax = vx[e], ay = vy[e], bx = vx[(e + 1) % 3], by = vy[(e + 1) % 3];
            if (ay > by) { int64_t t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; }
            ea_x[e] = ax; ea_y[e] = ay; eb_y[e] = by; edx[e] = bx - ax; edy[e] = by - ay;
            if (vy[e] < ymin) ymin = vy[e];
            if (vy[e] > ymax) ymax = vy[e];
        }
        uint32_t words = 0, rows = 0;
        for (int64_t y = ymin < 0 ? 0 : ymin; y <= ymax - 1 && y < GPU_H; y++) {
            int64_t cmin = 0, cmax = 0; int n = 0;
            for (int e = 0; e < 3; e++) {
                if (edy[e] == 0 || y < ea_y[e] || y >= eb_y[e]) continue;
                int64_t k = y - ea_y[e], d = 2 * edy[e], t = edx[e] * (2 * k + 1) - edy[e];         /* ceil(t / d), d > 0 */
                int64_t q = t / d; if (t % d != 0 && t > 0) q++;
                int64_t c = ea_x[e] + q;
                if (n == 0 || c < cmin) cmin = c;
                if (n == 0 || c > cmax) cmax = c;
                n++;
            }
            if (n < 2) continue;
            int64_t xa = cmin, xb = cmax - 1;
            if (xa < 0) xa = 0;
            if (xb > GPU_W - 1) xb = GPU_W - 1;
            rows++;
            if (xa > xb) continue;
            for (int64_t x = xa; x <= xb; x++) gpu_fb[gpu.draw][y * GPU_W + x] = c;
            words += 2 + (uint32_t)(xb - xa + 1) / 4;
        }
        clk += rows * 4 + words;
        break;
    }
    case 11: {                                                                 /* TRIA: TRI with anti-aliased edges (docs/YSD8008.md 4.8) */
        int x2 = (int16_t)gpu.q[8], y2 = (int16_t)gpu.q[9];
        uint8_t ramp = gpu.q[10] & 0xFF;
        int64_t vx[3] = { x0, x1, x2 }, vy[3] = { y0, y1, y2 };
        int64_t ea_x[3], ea_y[3], eb_y[3], edx[3], edy[3];
        int64_t ymin = vy[0], ymax = vy[0];
        for (int e = 0; e < 3; e++) {
            int64_t ax = vx[e], ay = vy[e], bx = vx[(e + 1) % 3], by = vy[(e + 1) % 3];
            if (ay > by) { int64_t t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; }
            ea_x[e] = ax; ea_y[e] = ay; eb_y[e] = by; edx[e] = bx - ax; edy[e] = by - ay;
            if (vy[e] < ymin) ymin = vy[e];
            if (vy[e] > ymax) ymax = vy[e];
        }
        uint32_t pixels = 0, rows = 0;
        for (int64_t y = ymin < 0 ? 0 : ymin; y <= ymax - 1 && y < GPU_H; y++) {
            int64_t L[4], R[4]; int ok = 1;
            for (int i = 0; i < 4; i++) {
                int n = 0; int64_t lo = 0, hi = 0;
                for (int e = 0; e < 3; e++) {
                    if (edy[e] == 0 || y < ea_y[e] || y >= eb_y[e]) continue;
                    int64_t ss = 4 * (y - ea_y[e]) + i;
                    int64_t xq = 16 * ea_x[e] + gpu_floordiv(2 * edx[e] * (2 * ss + 1), edy[e]);
                    if (n == 0 || xq < lo) lo = xq;
                    if (n == 0 || xq > hi) hi = xq;
                    n++;
                }
                if (n < 2) { ok = 0; break; }
                L[i] = lo; R[i] = hi;
            }
            if (!ok) continue;
            rows++;
            int64_t minL = L[0], maxR = R[0];
            for (int i = 1; i < 4; i++) { if (L[i] < minL) minL = L[i]; if (R[i] > maxR) maxR = R[i]; }
            int64_t xs = minL >> 4, xe = (maxR - 1) >> 4;                      /* arithmetic shifts: floor */
            if (xs < 0) xs = 0;
            if (xe > GPU_W - 1) xe = GPU_W - 1;
            for (int64_t x = xs; x <= xe; x++) {
                int64_t S = 0;
                for (int i = 0; i < 4; i++) {
                    int64_t hi = R[i] < 16 * x + 16 ? R[i] : 16 * x + 16, lo = L[i] > 16 * x ? L[i] : 16 * x, w = hi - lo;
                    if (w > 0) S += w;
                }
                int lv = (int)((S + 2) >> 2);
                if (lv == 0) continue;
                gpu_fb[gpu.draw][y * GPU_W + x] = lv >= 16 ? c : (uint8_t)(ramp + lv);
                pixels++;
            }
        }
        clk += rows * 40 + pixels / 4 * 2 + pixels;
        break;
    }
    case 7:                                                                    /* HSPAN: FILL with Y1 = Y0 */
        y1 = y0;
        /* fall through */
    case 3: {
        int xa = x0 < x1 ? x0 : x1, xb = x0 < x1 ? x1 : x0, ya = y0 < y1 ? y0 : y1, yb = y0 < y1 ? y1 : y0;
        if (xa < 0) xa = 0;
        if (ya < 0) ya = 0;
        if (xb > GPU_W - 1) xb = GPU_W - 1;
        if (yb > GPU_H - 1) yb = GPU_H - 1;
        for (int y = ya; y <= yb; y++) { for (int x = xa; x <= xb; x++) gpu_fb[gpu.draw][y * GPU_W + x] = c; clk += 8 + ((xb - xa + 1) / 4) * 2; }
        break;
    }
    case 4: memset(gpu_fb[gpu.draw], c, GPU_SURF); clk += (GPU_SURF / 4) * 2; break;
    case 5: gpu.pdata = gpu_px_read(gpu.waddr); gpu.waddr = (gpu.waddr + 1) & 0x1FFFF; clk += 8; break;     /* PEEK */
    case 6: gpu_px_write(gpu.waddr, gpu.pdata); gpu.waddr = (gpu.waddr + 1) & 0x1FFFF; clk += 8; break;   /* POKE */
    case 8: case 9: {                                                          /* BLIT / BLITK: a rectangle from a surface or from the RAM, as if all of it were read first */
        unsigned src = gpu.q[0] & 3, w = gpu.q[3], h = gpu.q[4];
        int sx = (int16_t)gpu.q[1], sy = (int16_t)gpu.q[2];
        uint32_t sa = gpu.q[5] | ((uint32_t)(gpu.q[6] & 15) << 16), pitch = gpu.q[7];
        if (src == 3) { gpu.err = 1; gpu.done = 1; return 0; }
        static int16_t tmp[GPU_SURF];                                           /* the pixels read (-1: not copied) */
        int ilo = x0 < 0 ? -x0 : 0, ihi = (int)w - 1 < GPU_W - 1 - x0 ? (int)w - 1 : GPU_W - 1 - x0;
        int jlo = y0 < 0 ? -y0 : 0, jhi = (int)h - 1 < GPU_H - 1 - y0 ? (int)h - 1 : GPU_H - 1 - y0;
        uint32_t n = 0;
        for (int j = jlo; j <= jhi; j++) for (int i = ilo; i <= ihi; i++) {
            int v = -1;
            if (src < 2) { int px = sx + i, py = sy + j; if (px >= 0 && px < GPU_W && py >= 0 && py < GPU_H) v = gpu_fb[src][py * GPU_W + px]; }
            else { uint32_t a = sa + (uint32_t)j * pitch + i; if (a < RAM_SIZE) v = mem[a]; }
            if (cmd == 9 && v == (int)c) v = -1;
            tmp[j * GPU_W + i] = (int16_t)v; n++;
        }
        for (int j = jlo; j <= jhi; j++) for (int i = ilo; i <= ihi; i++) if (tmp[j * GPU_W + i] >= 0) gpu_fb[gpu.draw][(y0 + j) * GPU_W + x0 + i] = (uint8_t)tmp[j * GPU_W + i];
        clk += n / 2 + (jhi >= jlo ? (uint32_t)(jhi - jlo + 1) * 2 : 0);                      /* by words: measured on the board, 1000 full-screen BLITs take 600 frames (0.52 clocks of the 4 MHz CPU a pixel) */
        break;
    }
    case 13: {                                                                 /* LINEA: a line with anti-aliased edges (Wu), exact integers (docs/YSD8008.md 4.11) */
        uint8_t ramp = gpu.q[10] & 0xFF;
        int64_t ax = x0, ay = y0, bx = x1, by = y1;
        uint32_t pixels = 0;
        int64_t dxa = bx > ax ? bx - ax : ax - bx, dya = by > ay ? by - ay : ay - by;
        if (dxa == 0 && dya == 0) { gpu_plot((int)ax, (int)ay, c); clk += 8; break; }
        int xmaj = dxa >= dya;
        int64_t m0 = xmaj ? ax : ay, m1 = xmaj ? bx : by, o0 = xmaj ? ay : ax, o1 = xmaj ? by : bx;
        if (m0 > m1) { int64_t t = m0; m0 = m1; m1 = t; t = o0; o0 = o1; o1 = t; }       /* the major coordinate grows */
        int64_t D = m1 - m0, dm = o1 - o0;
        for (int64_t k = 0; k <= D; k++) {
            int64_t n = dm * k, fl = gpu_floordiv(n, D), m = n - fl * D, p = o0 + fl;
            int lt = (int)((16 * m + D / 2) / D), lv[2] = { 16 - lt, lt };
            for (int i = 0; i < 2; i++) {
                if (lv[i] <= 0) continue;
                int64_t X = xmaj ? m0 + k : p + i, Y = xmaj ? p + i : m0 + k;
                if (X >= 0 && X < GPU_W && Y >= 0 && Y < GPU_H) gpu_fb[gpu.draw][Y * GPU_W + X] = lv[i] >= 16 ? c : (uint8_t)(ramp + lv[i]);
                pixels++;
            }
        }
        clk += (uint32_t)(D + 1) * 3 + pixels;
        break;
    }
    case 12: {                                                                 /* LIST: the commands of a list in the RAM, 16 bytes each (docs/YSD8008.md 4.10) */
        uint32_t count = gpu.q[3], a = (gpu.q[5] | ((uint32_t)(gpu.q[6] & 15) << 16)) & ~3u;
        uint16_t sp[5], sq[11]; uint8_t sd = gpu.draw;
        memcpy(sp, gpu.p, sizeof sp); memcpy(sq, gpu.q, sizeof sq);
        for (uint32_t i = 0; i < count; i++, a += 16) {
            if (a + 16 > RAM_SIZE) break;                                       /* the list runs out of the RAM: it ends */
            uint16_t f[8];
            for (int k = 0; k < 8; k++) f[k] = (uint16_t)(mem[a + 2 * k] | (mem[a + 2 * k + 1] << 8));
            uint8_t rc = f[0] & 0xFF;
            clk += 8;                                                           /* the record is read */
            if (rc == 0) break;                                                 /* the end of the list */
            if (rc > 13 || rc == 12 || rc == 5 || rc == 6 || rc == 8 || rc == 9) continue;   /* not a command of a list: skipped */
            gpu.draw = (f[0] >> 8) & 1;
            gpu.p[0] = f[1]; gpu.p[1] = f[2]; gpu.p[2] = f[3]; gpu.p[3] = f[4]; gpu.p[4] = f[7] & 0xFF; gpu.q[8] = f[5]; gpu.q[9] = f[6]; gpu.q[10] = f[7] >> 8;
            uint32_t c = gpu_body(rc);
            if (c) clk += c;
        }
        gpu.draw = sd; memcpy(gpu.p, sp, sizeof sp); memcpy(gpu.q, sq, sizeof sq);
        break;
    }
    default: gpu.err = 1; gpu.done = 1; return 0;
    }
    return clk;
}
static void gpu_exec(uint8_t cmd, uint64_t t0)
{
    gpu.cmd = cmd;
    uint32_t clk = gpu_body(cmd);
    if (clk == 0) return;
    gpu.running = 1; gpu.busy_until = t0 + clk;
}
static void gpu_start(uint8_t cmd)
{
    gpu_upd();
    gpu.cmd = cmd;
    int valid = cmd >= 1 && cmd <= 13 && !((cmd == 8 || cmd == 9) && (gpu.q[0] & 3) == 3);
    if (!gpu.qen) {
        if (gpu.running || !valid) { gpu.err = 1; gpu.done = 1; return; }
        gpu_exec(cmd, cycles);
        return;
    }
    if (!valid) { gpu.err = 1; gpu.done = 1; return; }
    if (cmd == 5 || cmd == 6 || cmd == 8 || cmd == 9 || cmd == 12) {            /* PEEK, POKE, BLIT, BLITK and LIST only when the GPU is idle */
        if (gpu.running || gpu.qn > 0) { gpu.err = 1; gpu.done = 1; return; }
        gpu_exec(cmd, cycles);
        return;
    }
    if (!gpu.running && gpu.qn == 0) { gpu_exec(cmd, cycles); return; }
    if (gpu.qn >= 4) { gpu.err = 1; gpu.done = 1; return; }                    /* full: the command is dropped */
    int t = (gpu.qh + gpu.qn) & 3;
    gpu.fifo[t].cmd = cmd; gpu.fifo[t].draw = gpu.draw; memcpy(gpu.fifo[t].p, gpu.p, sizeof gpu.p); memcpy(gpu.fifo[t].q, gpu.q, sizeof gpu.q);
    gpu.qn++;
}
static uint8_t gpu_read8(uint32_t off)
{
    gpu_upd();
    int hi = off & 1;
    uint16_t w = 0;
    switch (off & ~1u) {
    case 0x00: w = gpu.cmd; break;
    case 0x02: {
        uint32_t fc = (uint32_t)(cycles % GPU_FRAME);
        w = (gpu.running ? 1 : 0) | (gpu.done << 1) | (gpu.err << 2) | ((fc < GPU_VBL ? 1 : 0) << 3) | (gpu.flip << 4);
        break;
    }
    case 0x06: w = gpu.mode; break;
    case 0x08: w = gpu.draw; break;
    case 0x0A: w = gpu.flip ? gpu.show_next : gpu.show; break;
    case 0x0C: case 0x0E: case 0x10: case 0x12: case 0x14: w = gpu.p[(off - 0x0C) >> 1]; break;
    case 0x16: w = gpu.pidx; break;
    case 0x1A: w = gpu.running ? 0 : (gpu.waddr & 0xFFFF); break;
    case 0x1C: w = gpu.running ? 0 : (gpu.waddr >> 16); break;
    case 0x1E: w = gpu.running ? 0 : gpu.pdata; break;
    case 0x22: w = (uint16_t)(cycles / GPU_FRAME); break;
    case 0x24: case 0x26: case 0x28: case 0x2A: case 0x2C: case 0x2E: case 0x30: case 0x32: case 0x34: case 0x36: case 0x38: w = gpu.q[(off - 0x24) >> 1]; break;
    case 0x3A: w = gpu.qen | (gpu.qn << 8) | ((gpu.qn >= 4) << 12); break;       /* QUEUE: bit0 on, bits 11:8 the number of commands waiting, bit 12 full */
    case 0x3C: w = 511; break;                                                   /* FEATURES: bit0 PIXEL / LINE / FILL / CLS, bit1 two surfaces, bit2 PEEK / POKE, bit3 HSPAN / BLIT, bit4 TRI, bit5 TRIA, bit6 queue, bit7 LIST, bit8 LINEA */
    case 0x3E: w = 0x8008; break;
    default: break;
    }
    return hi ? w >> 8 : w & 0xFF;
}
static void gpu_write8(uint32_t off, uint8_t v)
{
    gpu_upd();
    int hi = off & 1;
    switch (off & ~1u) {
    case 0x00: if (!hi) gpu_start(v); break;
    case 0x02: if (!hi) { if (v & 2) gpu.done = 0; if (v & 4) gpu.err = 0; } break;
    case 0x3A: if (!hi && !gpu.running) gpu.qen = v & 1; break;                  /* only while the GPU is idle */
    case 0x04: if (!hi && (v & 1)) { gpu.running = 0; gpu.qn = 0; } break;       /* ABORT (the queue is emptied) */
    case 0x06: if (!hi) gpu.mode = v & 3; break;
    case 0x08: if (!hi && (!gpu.running || gpu.qen)) gpu.draw = v & 1; break;
    case 0x0A: if (!hi) { gpu.show_next = v & 1; gpu.flip = 1; gpu.flip_frame = (uint32_t)(cycles / GPU_FRAME); } break;
    case 0x0C: case 0x0E: case 0x10: case 0x12: case 0x14: {
        if (gpu.running && !gpu.qen) break;
        unsigned r = (off - 0x0C) >> 1;
        gpu.p[r] = hi ? (gpu.p[r] & 0xFF) | (v << 8) : (gpu.p[r] & 0xFF00) | v;
        if (r == 4) gpu.p[r] &= 0xFF;
        break;
    }
    case 0x16: if (!hi) { gpu.pidx = v; gpu.palcnt = 0; } break;
    case 0x18:
        if (hi) break;
        if (gpu.palcnt == 0) { gpu.palr = v; gpu.palcnt = 1; }
        else if (gpu.palcnt == 1) { gpu.palg = v; gpu.palcnt = 2; }
        else { gpu.pal[gpu.pidx][0] = gpu.palr; gpu.pal[gpu.pidx][1] = gpu.palg; gpu.pal[gpu.pidx][2] = v; gpu.pidx++; gpu.palcnt = 0; }
        break;
    case 0x1A: if (!gpu.running) gpu.waddr = (gpu.waddr & ~(hi ? 0xFF00u : 0xFFu)) | ((uint32_t)v << (hi ? 8 : 0)); break;
    case 0x1C: if (!gpu.running && !hi) gpu.waddr = (gpu.waddr & 0xFFFF) | ((uint32_t)(v & 1) << 16); break;
    case 0x1E: if (!gpu.running && !hi) gpu.pdata = v; break;
    case 0x24: case 0x26: case 0x28: case 0x2A: case 0x2C: case 0x2E: case 0x30: case 0x32: case 0x34: case 0x36: case 0x38: {
        unsigned r = (off - 0x24) >> 1;
        if (gpu.running && (!gpu.qen || r < 8)) break;
        uint16_t w = hi ? (gpu.q[r] & 0xFF) | (v << 8) : (gpu.q[r] & 0xFF00) | v;
        gpu.q[r] = r == 0 ? (w & 3) : r == 6 ? (w & 15) : r == 10 ? (w & 0xFF) : w;     /* SRC: 2 bits, SADDR_H: 4 bits, RAMP: 8 bits */
        break;
    }
    default: break;
    }
}
static void gpu_dump(void)
{
    if (!gfx_file) return;
    gpu_upd();
    FILE *f = fopen(gfx_file, "w");
    if (!f) { fprintf(stderr, "ysd-sim: cannot write %s\n", gfx_file); return; }
    fprintf(f, "mode %d show %d\n", gpu.mode, gpu.show);
    for (int i = 0; i < 256; i++) fprintf(f, "%02x%02x%02x\n", gpu.pal[i][0], gpu.pal[i][1], gpu.pal[i][2]);
    for (int y = 0; y < GPU_H; y++) { for (int x = 0; x < GPU_W; x++) fprintf(f, "%02x", gpu_fb[gpu.show][y * GPU_W + x]); fputc('\n', f); }
    fclose(f);
}

static uint8_t io_read8(uint32_t pa)
{
    if (pa >= UART_BASE && pa < UART_BASE + 8) {
        switch (pa - UART_BASE) {
        case 2: {
            uint8_t v = (opt_rx_fifo && uart.rx_n) ? uart.rxf[uart.rx_rd] : uart.rx_buf;       /* the head, or the last value stored when empty */
            if (opt_uart_trace) fprintf(stderr, "[uart %llu: read RX %02X]\n", (unsigned long long)cycles, v);
            return v;
        }
        case 4: return uart.stat;
        case 6: return uart.baud & 0xFF;
        case 7: return uart.baud >> 8;
        default: return 0;
        }
    }
    if (pa >= TIMER_BASE && pa < TIMER_BASE + 16) {
        uint32_t cyc = (uint32_t)(cycles - cyc_ofs);
        switch (pa - TIMER_BASE) {
        case 0: return (tmr.sw_busy << 4) | (tmr.irq_en << 1) | tmr.timer_en;
        case 2: return (tmr.period >> 16) & 0xFF;
        case 3: return (tmr.period >> 24) & 0xFF;
        case 4: return tmr.period & 0xFF;
        case 5: return (tmr.period >> 8) & 0xFF;
        case 6: tmr.cyc_hi_lat = cyc >> 16; return cyc & 0xFF;
        case 7: return (cyc >> 8) & 0xFF;
        case 8: return tmr.cyc_hi_lat & 0xFF;
        case 9: return tmr.cyc_hi_lat >> 8;
        case 10: return tmr.sw_runs & 0xFF;
        case 11: return tmr.sw_runs >> 8;
        case 12: tmr.score_hi_lat = tmr.score >> 16; return tmr.score & 0xFF;
        case 13: return (tmr.score >> 8) & 0xFF;
        case 14: return tmr.score_hi_lat & 0xFF;
        case 15: return tmr.score_hi_lat >> 8;
        default: return 0;
        }
    }
    if ((pa >= STOR_BASE && pa < STOR_BASE + 0x12) || (pa >= STOR_BASE + 0x16 && pa < STOR_BASE + 0x18)) return sd_read8(pa - STOR_BASE);
    if (pa >= HDMI_BASE && pa < HDMI_BASE + 8) {
        switch (pa - HDMI_BASE) {
        case 2: return kanji_img ? 6 : 2;                        /* LOCKED, KANJI (-kanji: the kanji image is there); never BUSY (the model takes a byte at once) */
        case 4: return hd.ctrl;
        case 6: return H_COLS;
        case 7: return H_ROWS;
        default: return 0;
        }
    }
    if (pa >= INTC_BASE && pa < INTC_BASE + 4) {
        switch (pa - INTC_BASE) {
        case 0: return intc.stat;
        case 2: return intc.mask;
        default: return 0;
        }
    }
    if (pa >= NPU_BASE && pa < NPU_END) return npu_read8(pa - NPU_BASE);
    if (pa >= GPU_BASE && pa < GPU_END) return gpu_read8(pa - GPU_BASE);
    if (pa >= NPU2_BASE && pa < NPU2_END) return npu_read8(pa - NPU2_BASE);
    if (pa >= GPU2_BASE && pa < GPU2_END) return gpu_read8(pa - GPU2_BASE);
    if (pa >= SIMCTL_BASE && pa < SIMCTL_BASE + 16) return 0;
    exc_vec = VEC_BUS;
    longjmp(jb, 1);
}

static void io_write8(uint32_t pa, uint8_t v)
{
    if (pa >= UART_BASE && pa < UART_BASE + 8) {
        switch (pa - UART_BASE) {
        case 0:
            if (opt_uart_trace) fprintf(stderr, "[uart %llu: TX %02X stat=%02X]\n", (unsigned long long)cycles, v, uart.stat);
            if (opt_tx_fifo) {                                   /* enqueue; a write to a full FIFO is dropped */
                if (uart.tx_n < FIFO_DEPTH) { uart.txf[uart.tx_wr] = v; uart.tx_wr = (uart.tx_wr + 1) & (FIFO_DEPTH - 1); uart.tx_n++; }
                else tx_fifo_ovf++;
                uart.stat = (uart.stat & ~1) | (uart.tx_n < FIFO_DEPTH ? 1 : 0);
                break;
            }
            putchar(v);
            if (hd.ctrl & 1) hd_put(v);
            if (v == '\n') fflush(stdout);
            uart.stat &= ~1; uart.tx_busy = 1; uart.tx_done = cycles + TX_CYCLES;
            break;
        case 4:
            if (v & 2) {
                if (opt_rx_fifo) { if (uart.rx_n) { uart.rx_rd = (uart.rx_rd + 1) & (FIFO_DEPTH - 1); uart.rx_n--; uart.stat = (uart.stat & ~2) | (uart.rx_n ? 2 : 0); } }   /* POP the head; empty: nothing */
                else uart.stat &= ~2;
                if (opt_uart_trace) fprintf(stderr, "[uart %llu: W2C RX_READY%s]\n", (unsigned long long)cycles, opt_rx_fifo ? " (POP)" : "");
            }
            break;
        case 6: uart.baud = (uart.baud & 0xFF00) | v; break;
        case 7: uart.baud = (uart.baud & 0x00FF) | (v << 8); break;
        }
        return;
    }
    if (pa >= TIMER_BASE && pa < TIMER_BASE + 16) {
        uint32_t cyc = (uint32_t)(cycles - cyc_ofs);
        switch (pa - TIMER_BASE) {
        case 0:
            tmr.timer_en = v & 1; tmr.irq_en = (v >> 1) & 1;
            if (v & 0x20) { tmr.cnt = cyc + tmr.period; tmr.armed = 1; tmr.irq_req = 0; }
            if (v & 0x04) { tmr.sw_start = cyc; tmr.sw_busy = 1; }
            if ((v & 0x08) && tmr.sw_busy) { tmr.score = cyc - tmr.sw_start; tmr.sw_busy = 0; }
            break;
        case 2: tmr.period = (tmr.period & ~0x00FF0000u) | ((uint32_t)v << 16); break;
        case 3: tmr.period = (tmr.period & ~0xFF000000u) | ((uint32_t)v << 24); break;
        case 4: tmr.period = (tmr.period & ~0x000000FFu) | v; break;
        case 5: tmr.period = (tmr.period & ~0x0000FF00u) | ((uint32_t)v << 8); break;
        case 10: tmr.sw_runs = (tmr.sw_runs & 0xFF00) | v; break;
        case 11: tmr.sw_runs = (tmr.sw_runs & 0x00FF) | (v << 8); break;
        }
        return;
    }
    if ((pa >= STOR_BASE && pa < STOR_BASE + 0x12) || (pa >= STOR_BASE + 0x16 && pa < STOR_BASE + 0x18)) { sd_write8(pa - STOR_BASE, v); return; }
    if (pa >= HDMI_BASE && pa < HDMI_BASE + 8) {
        switch (pa - HDMI_BASE) {
        case 0: hd_put(v); break;
        case 4: hd.ctrl = v & 3; break;
        }
        return;
    }
    if (pa >= INTC_BASE && pa < INTC_BASE + 4) {
        switch (pa - INTC_BASE) {
        case 0: if (opt_uart_trace) fprintf(stderr, "[intc %llu: W2C %02X (stat was %02X)]\n", (unsigned long long)cycles, v, intc.stat); intc.stat &= ~v; break;
        case 2: intc.mask = v; break;
        }
        return;
    }
    if (pa >= NPU_BASE && pa < NPU_END) { npu_write8(pa - NPU_BASE, v); return; }
    if (pa >= GPU_BASE && pa < GPU_END) { gpu_write8(pa - GPU_BASE, v); return; }
    if (pa >= NPU2_BASE && pa < NPU2_END) { npu_write8(pa - NPU2_BASE, v); return; }
    if (pa >= GPU2_BASE && pa < GPU2_END) { gpu_write8(pa - GPU2_BASE, v); return; }
    if (pa >= SIMCTL_BASE && pa < SIMCTL_BASE + 16) {
        switch (pa - SIMCTL_BASE) {
        case 0: exit_code = v; halted = 1; break;          /* exit(code) */
        case 2: fputc(v, stderr); break;   /* debug console (stderr) */
        case 4: break;                     /* A4: the boot loader has started the OS (the LED of the FPGA board); no effect here */
        case 6: if (v == 0xA5) reset_req = 1; break;        /* RESET: the system is reset when the UART has sent everything (soft_reset) */
        }
        return;
    }
    exc_vec = VEC_BUS;
    longjmp(jb, 1);
}

/* ------------------------------------------------------------ memory timing */
/* The clocks of a bus cycle and the non-memory clocks E of an instruction.  Without -mem they are the estimate of docs/ISA.md section 9 (a bus cycle is 2 clocks
 * wherever it goes, E = 1 / 3 / 9 / 18 ...).  With -mem FILE (docs/MEMTIMING.md) every bus cycle costs the clocks of its region and kind, and E is per class: the
 * simulation is then at the level of the memory cycles of an implementation (e.g. the Tang Nano 9K: fpga/timing/tn9k.tim). */
static inline int mt_class(uint32_t pa)
{
    if (pa < RAM_SIZE) return MT_RAM;
    if (pa >= 0xFC000) return MT_IO;
    if (pa >= 0xF8000) return MT_BRAM;
    return MT_ROM;
}
static int atrace_sw;                                   /* -atracesw: only between the YSD8002 SW_START and SW_STOP strobes (the measured loop of Dhrystone) */
static FILE *atrace;                                    /* -atrace FILE: every bus cycle (physical address, kind) for cache studies (docs/CACHE.md) */
static int pf_slack;                                    /* clocks of the last instruction in which the bus was idle: a prefetch can use them */
/* prefetch = 2: the clocks of the next fetch that the CPU of the RTL hides (measured, docs/MEMTIMING.md): at most 2, after an instruction that leaves the bus free at its end */
static int pf_of(int op, int b, int x)
{
    switch (op) {
    case OP_CMP: case OP_TST: return (x == M_REG || x == M_IMM4 || x == M_IMM16) ? 1 : 2;
    case OP_MOV: case OP_ADD: case OP_ADC: case OP_SUB: case OP_SBC: case OP_AND: case OP_OR: case OP_XOR:
    case OP_SHL: case OP_SHR: case OP_SAR: case OP_LDB: case OP_LDBS: return 2;
    case OP_UNARY: return b == U_TSTZ ? 1 : 2;
    case OP_ST: case OP_STB: return (x == M_POSTINC || x == M_PREDEC) ? 1 : 0;
    default: return 0;                                  /* multiply, divide, branches, lea, scc, xchg, pushm, popm, system */
    }
}
/* sdram = 1: the open rows and the refresh of fpga/rtl/sdram_ctl.v behind psram_if and the arbiter (SDRAM clock = 18 x the CPU clock).  Returns the CPU clocks that an access
 * takes more than one that finds its row open.  Times in SDRAM clocks: the request reaches the controller SD_REQ clocks after the CPU's bus request, and an access with an open
 * row is back at psram_if at SD_HIT; the CPU's clock samples it at 18, so SD_SLACK clocks more cost nothing. */
#define SD_RATIO 18
#define SD_REQ   7
#define SD_HIT   14
#define SD_REF   440
#define SD_SLACK (SD_RATIO - 1 - SD_HIT)
static int sdram_extra(uint32_t pa)
{
    static int row[4] = { -1, -1, -1, -1 };             /* the open row of every bank */
    static uint64_t due = SD_REF, idle;                 /* the next refresh; the controller is free from here on */
    uint64_t t0 = cycles * SD_RATIO + SD_REQ, t = t0;
    int late, rw = (int)(pa >> 12), b = (int)((pa >> 10 ^ pa >> 12 ^ pa >> 14 ^ pa >> 16 ^ pa >> 18) & 3);
    if (due + 2 * SD_REF < t0) { due += (t0 - due) / SD_REF * SD_REF - SD_REF; row[0] = row[1] = row[2] = row[3] = -1; }      /* (a long time without an access) */
    while (due < t0) {
        uint64_t s = due + 1 > idle ? due + 1 : idle;
        int open = row[0] >= 0 || row[1] >= 0 || row[2] >= 0 || row[3] >= 0;
        if (s > t0) break;                              /* (the access goes first) */
        idle = s + (open ? 12 : 8);                     /* PRECHARGE ALL, REFRESH */
        row[0] = row[1] = row[2] = row[3] = -1;
        due += SD_REF;
    }
    if (idle > t) t = idle;
    if (row[b] != rw) t += row[b] >= 0 ? 6 : 2;         /* (PRECHARGE,) ACTIVATE */
    row[b] = rw;
    idle = t + 5;
    late = (int)(t - t0) - SD_SLACK;
    return late > 0 ? (late + SD_RATIO - 1) / SD_RATIO : 0;
}
static inline int bus_clk(uint32_t pa, int kind, int fetch)
{
    if (atrace && (!atrace_sw || tmr.sw_busy)) { uint32_t rec = (pa << 3) | (uint32_t)(fetch ? 3 : kind); fwrite(&rec, 4, 1, atrace); }
    if (!mt.on) return 2;
    {
        int c = mt.bus[mt_class(pa)][kind];
        if (mt.sdram && mt_class(pa) == MT_RAM) c += sdram_extra(pa);
        if (fetch && mt.prefetch && pf_slack > 0) { int h = c < pf_slack ? c : pf_slack; c -= h; pf_slack -= h; }
        return c;
    }
}
#define BUSCLK(pa, kind) bus_clk(pa, kind, 0)
static void mt_load(const char *path)
{
    static const struct { const char *key; int *p; } keys[] = {
        { "rom.read", &mt.bus[MT_ROM][MK_READ] }, { "rom.write", &mt.bus[MT_ROM][MK_WRITE] }, { "rom.write8", &mt.bus[MT_ROM][MK_WRITE8] },
        { "bram.read", &mt.bus[MT_BRAM][MK_READ] }, { "bram.write", &mt.bus[MT_BRAM][MK_WRITE] }, { "bram.write8", &mt.bus[MT_BRAM][MK_WRITE8] },
        { "io.read", &mt.bus[MT_IO][MK_READ] }, { "io.write", &mt.bus[MT_IO][MK_WRITE] }, { "io.write8", &mt.bus[MT_IO][MK_WRITE8] },
        { "ram.read", &mt.bus[MT_RAM][MK_READ] }, { "ram.write", &mt.bus[MT_RAM][MK_WRITE] }, { "ram.write8", &mt.bus[MT_RAM][MK_WRITE8] },
        { "e.alu", &mt.e_alu }, { "e.bcc_taken", &mt.e_bcc_t }, { "e.bcc_nottaken", &mt.e_bcc_n }, { "e.jmp_taken", &mt.e_jmp }, { "e.jmp_nottaken", &mt.e_jmp_n },
        { "e.call", &mt.e_call }, { "e.ret", &mt.e_ret }, { "e.mul", &mt.e_mul }, { "e.div", &mt.e_div }, { "e.pushm", &mt.e_push }, { "e.pushm_each", &mt.e_push_n }, { "e.popm", &mt.e_pop }, { "e.popm_each", &mt.e_pop_n },
        { "e.cmp", &mt.e_cmp }, { "e.lea", &mt.e_lea }, { "e.xchg", &mt.e_xchg }, { "e.scc", &mt.e_scc },
        { "e.trap", &mt.e_trap }, { "e.update", &mt.e_update }, { "e.memop", &mt.e_memop }, { "e.wait", &mt.e_wait }, { "prefetch", &mt.prefetch }, { "sdram", &mt.sdram }, { "sd.read", &mt.sd_read },
    };
    FILE *f = fopen(path, "r");
    char line[256];
    int ln = 0;
    if (!f) { fprintf(stderr, "ysd-sim: cannot read %s\n", path); exit(2); }
    mt.e_cmp = mt.e_lea = mt.e_xchg = mt.e_scc = -1;          /* (not given: the same as e.alu) */
    while (fgets(line, sizeof line, f)) {
        char *p = line, *eq, *key, *val;
        size_t k;
        ln++;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#' || *p == '\n' || *p == '\r') continue;
        eq = strchr(p, '=');
        if (!eq) { fprintf(stderr, "%s:%d: key = value expected\n", path, ln); exit(2); }
        *eq = 0; key = p; val = eq + 1;
        for (p = key + strlen(key); p > key && (p[-1] == ' ' || p[-1] == '\t'); ) *--p = 0;
        while (*val == ' ' || *val == '\t') val++;
        for (p = val + strlen(val); p > val && (p[-1] == '\n' || p[-1] == '\r' || p[-1] == ' ' || p[-1] == '\t'); ) *--p = 0;
        if (!strcmp(key, "name")) { snprintf(mt.name, sizeof mt.name, "%s", val); continue; }
        for (k = 0; k < sizeof keys / sizeof keys[0]; k++)
            if (!strcmp(key, keys[k].key)) {
                char *end;
                long v = strtol(val, &end, 0);
                if (*end || v < 0 || v > (keys[k].p == &mt.sd_read ? 100000 : 1000)) { fprintf(stderr, "%s:%d: bad value '%s' for %s\n", path, ln, val, key); exit(2); }
                *keys[k].p = (int)v;
                break;
            }
        if (k == sizeof keys / sizeof keys[0]) { fprintf(stderr, "%s:%d: unknown parameter '%s'\n", path, ln, key); exit(2); }
    }
    fclose(f);
    if (mt.e_cmp < 0) mt.e_cmp = mt.e_alu;
    if (mt.e_lea < 0) mt.e_lea = mt.e_alu;
    if (mt.e_xchg < 0) mt.e_xchg = mt.e_alu;
    if (mt.e_scc < 0) mt.e_scc = mt.e_alu;
    mt.on = 1;
}

/* ------------------------------------------------------------------- memory */
enum { RG_NONE, RG_RAM, RG_ROM, RG_IO };
static inline int region(uint32_t pa)
{
    if (pa < RAM_BASE + RAM_SIZE) return RG_RAM;
    if (pa < PROM_END) return RG_ROM;
    if (pa < BROM_BASE + BROM_SIZE) return RG_ROM;
    if (pa >= BRAM_BASE && pa < BRAM_BASE + BRAM_SIZE) return RG_RAM;
    if (pa >= 0xFFC80 && pa < 0xFFD00) return RG_IO;
    if (pa >= NPU_BASE && pa < NPU_END) return RG_IO;
    if (pa >= GPU_BASE && pa < GPU_END) return RG_IO;
    if (pa >= NPU2_BASE && pa < NPU2_END) return RG_IO;
    if (pa >= GPU2_BASE && pa < GPU2_END) return RG_IO;
    if (pa >= SIMCTL_BASE && pa < SIMCTL_BASE + 16) return RG_IO;
    return RG_NONE;
}

static void throw_fault(int vec, uint16_t la, int acc)
{
    faddr = la;
    fcause = (acc == 1 ? FC_WRITE : 0) | (acc == 2 ? FC_FETCH : 0) | (user_mode() ? FC_USER : 0);
    exc_vec = vec;
    longjmp(jb, 1);
}

/* acc: 0 read, 1 write, 2 fetch.  forceuser: LDU/STU */
static uint32_t xlate(uint16_t la, int acc, int forceuser)
{
    if (!mmuctl) return 0xF0000u | la;
    uint16_t e = (forceuser || user_mode() ? umap : kmap)[la >> 12];
    if (!(e & PE_V)) throw_fault(VEC_PFAULT, la, acc);
    if (acc == 1 && !(e & PE_W)) throw_fault(VEC_PROT, la, acc);
    if (acc == 2 && !(e & PE_X)) throw_fault(VEC_PROT, la, acc);
    return ((uint32_t)(e & PE_PPN) << 12) | (la & 0xFFF);
}

static uint16_t rd16(uint16_t la, int acc, int fu)
{
    if (la & 1) throw_fault(VEC_ADDR, la, acc);
    uint32_t pa = xlate(la, acc, fu);
    cycles += bus_clk(pa, MK_READ, acc == 2);
    switch (region(pa)) {
    case RG_RAM: case RG_ROM: return mem[pa] | (mem[pa + 1] << 8);
    case RG_IO: { uint16_t lo = io_read8(pa), hi = io_read8(pa + 1); return lo | (hi << 8); }
    }
    throw_fault(VEC_BUS, la, acc);
    return 0;
}
static uint8_t rd8(uint16_t la, int fu)
{
    uint32_t pa = xlate(la, 0, fu);
    cycles += BUSCLK(pa, MK_READ);
    switch (region(pa)) {
    case RG_RAM: case RG_ROM: return mem[pa];
    case RG_IO: return io_read8(pa);
    }
    throw_fault(VEC_BUS, la, 0);
    return 0;
}
static void wr16(uint16_t la, uint16_t v, int fu)
{
    if (opt_watch >= 0 && user_mode() && ((la & ~1) == (opt_watch & ~1))) fprintf(stderr, "[watch %llu: pc=%04X write16 %04X -> %04X (umap=%04X)]\n", (unsigned long long)cycles, insn_pc, v, la, umap[la >> 12]);
    if (la & 1) throw_fault(VEC_ADDR, la, 1);
    uint32_t pa = xlate(la, 1, fu);
    cycles += BUSCLK(pa, MK_WRITE);
    switch (region(pa)) {
    case RG_RAM:
        if (opt_pwatch >= 0 && (pa & ~1u) == ((unsigned)opt_pwatch & ~1u)) fprintf(stderr, "[pwatch %llu: pc=%04X %c write16 %04X -> %05X]\n", (unsigned long long)cycles, insn_pc, user_mode() ? 'U' : 'K', v, pa);
        mem[pa] = v & 0xFF; mem[pa + 1] = v >> 8; return;
    case RG_IO: io_write8(pa, v & 0xFF); io_write8(pa + 1, v >> 8); return;
    }
    throw_fault(VEC_BUS, la, 1);
}
static void wr8(uint16_t la, uint8_t v, int fu)
{
    if (opt_watch >= 0 && user_mode() && ((la & ~1) == (opt_watch & ~1))) fprintf(stderr, "[watch %llu: pc=%04X write8 %02X -> %04X]\n", (unsigned long long)cycles, insn_pc, v, la);
    uint32_t pa = xlate(la, 1, fu);
    cycles += BUSCLK(pa, MK_WRITE8);
    switch (region(pa)) {
    case RG_RAM:
        if (opt_pwatch >= 0 && (pa & ~1u) == ((unsigned)opt_pwatch & ~1u)) fprintf(stderr, "[pwatch %llu: pc=%04X %c write8 %02X -> %05X]\n", (unsigned long long)cycles, insn_pc, user_mode() ? 'U' : 'K', v, pa);
        mem[pa] = v; return;
    case RG_IO: io_write8(pa, v); return;
    }
    throw_fault(VEC_BUS, la, 1);
}
static uint16_t fetch16(uint16_t la) { return rd16(la, 2, 0); }

/* side-effect free read for tracing */
static int peek16(uint16_t la, uint16_t *out)
{
    uint32_t pa;
    if (!mmuctl) pa = 0xF0000u | la;
    else {
        uint16_t e = (user_mode() ? umap : kmap)[la >> 12];
        if (!(e & PE_V)) return -1;
        pa = ((uint32_t)(e & PE_PPN) << 12) | (la & 0xFFF);
    }
    int rg = region(pa);
    if (rg != RG_RAM && rg != RG_ROM) return -1;
    *out = mem[pa] | (mem[pa + 1] << 8);
    return 0;
}

/* ---------------------------------------------------------- exception entry */
static void set_mode(int user)
{
    int cur = user_mode();
    if (cur == user) return;
    sp_bank[cur] = r[15];
    r[15] = sp_bank[user];
    if (user) psw |= PSW_U; else psw &= ~PSW_U;
}

static void enter_exception(int vec, uint16_t push_pc)
{
    uint64_t c0 = cycles;
    uint16_t oldpsw = psw;
    in_exc = 1;
    set_mode(0);
    uint16_t sp = r[15];
    sp -= 2; wr16(sp, oldpsw, 0);
    sp -= 2; wr16(sp, push_pc, 0);
    r[15] = sp;
    psw &= ~PSW_IE;
    pc = rd16(vbr + 2 * vec, 0, 0);
    in_exc = 0;
    cycles = c0 + mt.e_trap; pf_slack = 0;
    waiting = 0;
}

/* ------------------------------------------------------------------- ALU */
static inline void setnz(uint16_t v)
{
    psw &= ~(PSW_N | PSW_Z);
    if (v & 0x8000) psw |= PSW_N;
    if (!v) psw |= PSW_Z;
}
static uint16_t addc(uint16_t a, uint16_t b, int cin)
{
    uint32_t s = (uint32_t)a + b + cin;
    uint16_t res = s & 0xFFFF;
    psw &= ~(PSW_C | PSW_V);
    if (s > 0xFFFF) psw |= PSW_C;
    if (~(a ^ b) & (a ^ res) & 0x8000) psw |= PSW_V;
    setnz(res);
    return res;
}
static inline uint16_t subc(uint16_t a, uint16_t b, int cin) { return addc(a, (uint16_t)~b, cin); }

static int cond_true(int cc)
{
    int C = !!(psw & PSW_C), V = !!(psw & PSW_V), Z = !!(psw & PSW_Z), N = !!(psw & PSW_N);
    switch (cc) {
    case CC_AL: return 1; case CC_EQ: return Z; case CC_NE: return !Z; case CC_CS: return C; case CC_CC: return !C;
    case CC_MI: return N; case CC_PL: return !N; case CC_VS: return V; case CC_VC: return !V;
    case CC_HI: return C && !Z; case CC_LS: return !C || Z;
    case CC_GE: return N == V; case CC_LT: return N != V; case CC_GT: return !Z && N == V; case CC_LE: return Z || N != V;
    }
    return 0;
}

static uint16_t do_shift(int op, uint16_t v, unsigned c)
{
    uint16_t res = v;
    if (c == 0) { setnz(v); return v; }
    int cflag = 0;
    if (op == OP_SHL) {
        if (c > 16) { res = 0; cflag = 0; } else { cflag = (v >> (16 - c)) & 1; res = c == 16 ? 0 : (uint16_t)(v << c); }
    } else if (op == OP_SHR) {
        if (c > 16) { res = 0; cflag = 0; } else { cflag = (v >> (c - 1)) & 1; res = c == 16 ? 0 : (uint16_t)(v >> c); }
    } else {
        if (c >= 16) { res = (v & 0x8000) ? 0xFFFF : 0; cflag = (v >> 15) & 1; }
        else { cflag = (v >> (c - 1)) & 1; res = (uint16_t)((int16_t)v >> c); }
    }
    psw = (psw & ~PSW_C) | (cflag ? PSW_C : 0);
    setnz(res);
    return res;
}

/* --------------------------------------------------------------- operands */
typedef struct { int kind; /*0 reg-value 1 imm 2 mem*/ uint16_t val, addr; int upd, ureg; uint16_t unew; } ea_t;

static inline int needs_ext(int x) { return ysd_mode_has_ext(x); }

static void priv(void) { if (user_mode()) { exc_vec = VEC_PRIV; longjmp(jb, 1); } }
static void illegal(void) { exc_vec = VEC_ILLEGAL; longjmp(jb, 1); }

/* build an effective-address descriptor; size = 1 or 2 */
static void make_ea(ea_t *e, int x, int b, uint16_t ext, int size)
{
    e->upd = 0; e->kind = 2;
    switch (x) {
    case M_REG:  e->kind = 0; e->val = r[b]; break;
    case M_IMM16: e->kind = 1; e->val = ext; break;
    case M_IMM4: e->kind = 1; e->val = (uint16_t)(int16_t)((b ^ 8) - 8); break;
    case M_IND:  e->addr = r[b]; break;
    case M_IDX:  e->addr = r[b] + ext; break;
    case M_POSTINC: e->addr = r[b]; e->upd = 1; e->ureg = b; e->unew = r[b] + size; break;
    case M_PREDEC:  e->addr = r[b] - size; e->upd = 1; e->ureg = b; e->unew = e->addr; break;
    case M_ABS:  e->addr = ext; break;
    }
}
static uint16_t ea_read(ea_t *e, int size, int sgn)
{
    if (e->kind != 2) {
        if (size == 1) return sgn ? (uint16_t)(int16_t)(int8_t)(e->val & 0xFF) : (e->val & 0xFF);
        return e->val;
    }
    cycles += mt.e_memop;                                 /* (-mem: the clocks that the CPU needs to take a memory operand over) */
    if (size == 1) { uint8_t v = rd8(e->addr, 0); return sgn ? (uint16_t)(int16_t)(int8_t)v : v; }
    return rd16(e->addr, 0, 0);
}
static inline void ea_commit(ea_t *e) { if (e->upd) { r[e->ureg] = e->unew; cycles += mt.e_update; } }


static void sys_ctl(int a, uint16_t pcn);

static void step(void)
{
    /* interrupts */
    if (waiting) {
        if (((irqmask & 1) && tmr.irq_req) || ((irqmask & 2) && irq1_line())) waiting = 0;
        else { cycles += mt.e_wait; pf_slack = 0; return; }
    }
    if (psw & PSW_IE) {
        if ((irqmask & 1) && tmr.irq_req) {
            tmr.irq_req = 0;                    /* irq0_ack */
            insn_pc = pc;
            enter_exception(VEC_IRQ0, pc);
            return;
        }
        if ((irqmask & 2) && irq1_line()) {
            insn_pc = pc;
            enter_exception(VEC_IRQ1, pc);
            return;
        }
    }
    insn_pc = pc;
    uint16_t w = fetch16(pc);
    uint16_t pcn = pc + 2;
    int E = mt.e_alu;
    insns++;

    if (I_ISBCC(w)) {
        if (cond_true(I_BCOND(w))) { pc = pcn + 2 * I_BDISP(w); E = mt.e_bcc_t; } else { pc = pcn; E = mt.e_bcc_n; }
        cycles += E; pf_slack = (mt.prefetch != 2 && pc == pcn) ? E : 0;  /* (a taken branch empties the prefetch) */
        return;
    }
    int op = I_OP5(w), a = I_A(w), b = I_B(w), x = I_X(w);
    int nw = ysd_insn_words(w);
    uint16_t ext = 0;
    if (nw == 2) { ext = fetch16(pcn); pcn += 2; }
    ea_t e;
    uint16_t v, t;

    switch (op) {
    case OP_SYS:
        switch (x) {
        case SYS_CTL: sys_ctl(a, pcn); return;
        case SYS_TRAP: enter_exception(VEC_TRAP0 + a, pcn); return;
        case SYS_MFSR: {
            switch (b) {
            case SR_CYCLO: v = (uint16_t)(cycles - cyc_ofs); cychi_lat = (uint16_t)((cycles - cyc_ofs) >> 16); break;
            case SR_CYCHI: v = cychi_lat; break;
            case SR_CPUID: v = YSD_CPUID; break;
            default:
                priv();
                switch (b) {
                case SR_PSW: v = psw; break;
                case SR_USP: v = user_mode() ? r[15] : sp_bank[1]; break;
                case SR_KSP: v = user_mode() ? sp_bank[0] : r[15]; break;
                case SR_VBR: v = vbr; break;
                case SR_MMUCTL: v = mmuctl; break;
                case SR_FADDR: v = faddr; break;
                case SR_FCAUSE: v = fcause; break;
                case SR_IRQMASK: v = irqmask; break;
                case SR_IRQSTAT: v = (tmr.irq_req ? 1 : 0) | (irq1_line() ? 2 : 0); break;
                default: v = 0;
                }
            }
            r[a] = v;
            break;
        }
        case SYS_MTSR:
            priv();
            v = r[a];
            switch (b) {
            case SR_PSW: psw = (psw & ~(PSW_C | PSW_V | PSW_Z | PSW_N | PSW_IE)) | (v & (PSW_C | PSW_V | PSW_Z | PSW_N | PSW_IE)); break;
            case SR_USP: if (user_mode()) r[15] = v; else sp_bank[1] = v; break;
            case SR_KSP: if (user_mode()) sp_bank[0] = v; else r[15] = v; break;
            case SR_VBR: vbr = v & ~1; break;
            case SR_MMUCTL: mmuctl = v & 1; break;
            case SR_IRQMASK: irqmask = v & 3; break;
            default: break;
            }
            break;
        case SYS_MAPW: {
            priv();
            uint16_t sel = r[a], ent = r[b] & (PE_V | PE_W | PE_X | PE_PPN);
            ((sel & 16) ? kmap : umap)[sel & 15] = ent;
            break;
        }
        case SYS_MAPR: {
            priv();
            uint16_t sel = r[b];
            r[a] = ((sel & 16) ? kmap : umap)[sel & 15];
            break;
        }
        case SYS_LDU: priv(); r[a] = rd16(r[b], 0, 1); break;
        case SYS_STU: priv(); wr16(r[b], r[a], 1); break;
        }
        break;

    case OP_MOV: case OP_ADD: case OP_ADC: case OP_SUB: case OP_SBC: case OP_AND:
    case OP_OR: case OP_XOR: case OP_CMP: case OP_TST:
        make_ea(&e, x, b, ext, 2);
        t = ea_read(&e, 2, 0);
        v = r[a];
        switch (op) {
        case OP_MOV: v = t; break;
        case OP_ADD: v = addc(v, t, 0); break;
        case OP_ADC: v = addc(v, t, !!(psw & PSW_C)); break;
        case OP_SUB: v = subc(v, t, 1); break;
        case OP_SBC: v = subc(v, t, !!(psw & PSW_C)); break;
        case OP_AND: v &= t; psw &= ~PSW_V; setnz(v); break;
        case OP_OR:  v |= t; psw &= ~PSW_V; setnz(v); break;
        case OP_XOR: v ^= t; psw &= ~PSW_V; setnz(v); break;
        case OP_CMP: subc(v, t, 1); break;
        case OP_TST: setnz(v & t); psw &= ~PSW_V; break;
        }
        ea_commit(&e);
        if (op != OP_CMP && op != OP_TST) r[a] = v; else E = mt.e_cmp;
        break;

    case OP_SHL: case OP_SHR: case OP_SAR:
        make_ea(&e, x, b, ext, 2);
        if (x == M_IMM4) e.val = b;
        t = ea_read(&e, 2, 0);
        v = do_shift(op, r[a], t & 31);
        ea_commit(&e);
        r[a] = v;
        break;

    case OP_MULDIV: {
        uint16_t p = r[a], q = r[b];
        if (x > MD_MODU) illegal();
        if (x >= MD_DIV && q == 0) { exc_vec = VEC_DIV0; longjmp(jb, 1); }
        switch (x) {
        case MD_MUL: v = (uint16_t)((uint32_t)p * q); break;
        case MD_MULH: v = (uint16_t)(((int32_t)(int16_t)p * (int16_t)q) >> 16); break;
        case MD_MULHU: v = (uint16_t)(((uint32_t)p * q) >> 16); break;
        case MD_DIV: v = (uint16_t)((int32_t)(int16_t)p / (int32_t)(int16_t)q); break;
        case MD_DIVU: v = p / q; break;
        case MD_MOD: v = (uint16_t)((int32_t)(int16_t)p % (int32_t)(int16_t)q); break;
        default: v = p % q; break;
        }
        setnz(v);
        r[a] = v;
        E = x < 3 ? mt.e_mul : mt.e_div;
        break;
    }

    case OP_UNARY:
        v = r[a];
        switch (b) {
        case U_NOT: v = ~v; setnz(v); break;
        case U_NEG: v = subc(0, v, 1); break;
        case U_SXT: v = (uint16_t)(int16_t)(int8_t)(v & 0xFF); setnz(v); break;
        case U_ZXT: v &= 0xFF; setnz(v); break;
        case U_SWAB: v = (v >> 8) | (v << 8); setnz(v); break;
        case U_ROL: t = v >> 15; v = (v << 1) | t; psw = (psw & ~PSW_C) | (t ? PSW_C : 0); setnz(v); break;
        case U_ROR: t = v & 1; v = (v >> 1) | (t << 15); psw = (psw & ~PSW_C) | (t ? PSW_C : 0); setnz(v); break;
        case U_RCL: t = v >> 15; v = (v << 1) | !!(psw & PSW_C); psw = (psw & ~PSW_C) | (t ? PSW_C : 0); setnz(v); break;
        case U_RCR: t = v & 1; v = (v >> 1) | ((psw & PSW_C) ? 0x8000 : 0); psw = (psw & ~PSW_C) | (t ? PSW_C : 0); setnz(v); break;
        case U_INC: v = addc(v, 1, 0); break;
        case U_DEC: v = subc(v, 1, 1); break;
        case U_TSTZ: psw = (psw & ~PSW_Z) | ((!(v & 0xFF) || !(v >> 8)) ? PSW_Z : 0); E = mt.e_cmp; break;     /* Z = a byte of the register is zero; nothing else changes */
        default: illegal();
        }
        r[a] = v;
        break;

    case OP_LDB: case OP_LDBS:
        make_ea(&e, x, b, ext, 1);
        if (x == M_IMM4) illegal();
        t = ea_read(&e, 1, op == OP_LDBS);
        ea_commit(&e);
        r[a] = t;
        break;

    case OP_ST: case OP_STB: {
        int sz = op == OP_ST ? 2 : 1;
        if (x == M_REG || x == M_IMM16 || x == M_IMM4) illegal();
        make_ea(&e, x, b, ext, sz);
        v = r[a];
        if (sz == 2) wr16(e.addr, v, 0); else wr8(e.addr, v & 0xFF, 0);
        ea_commit(&e);
        break;
    }

    case OP_JMP: case OP_CALL: {
        uint16_t tgt = 0;
        int take = cond_true(a);
        if (take) {
            switch (x) {
            case M_REG: tgt = r[b]; break;
            case M_IMM16: tgt = ext; break;
            case M_IND: tgt = rd16(r[b], 0, 0); break;
            case M_IDX: tgt = rd16(r[b] + ext, 0, 0); break;
            case M_POSTINC: tgt = rd16(r[b], 0, 0); break;
            case M_PREDEC: tgt = rd16(r[b] - 2, 0, 0); break;
            case M_PCREL: tgt = pcn + ext; break;
            case M_ABS: tgt = rd16(ext, 0, 0); break;
            }
            if (tgt & 1) throw_fault(VEC_ADDR, tgt, 2);
            if (op == OP_CALL) wr16(r[15] - 2, pcn, 0);
            /* commit register effects */
            if (x == M_POSTINC) r[b] += 2;
            else if (x == M_PREDEC) r[b] -= 2;
            if (op == OP_CALL) r[15] -= 2;
            pc = tgt;
            E = op == OP_CALL ? mt.e_call : mt.e_jmp;
            cycles += E; pf_slack = 0;
            return;
        }
        E = mt.e_jmp_n;
        break;
    }

    case OP_LEA:
        switch (x) {
        case M_IND: v = r[b]; break;
        case M_IDX: v = r[b] + ext; break;
        case M_PCREL: v = pcn + ext; break;
        case M_ABS: case M_IMM16: v = ext; break;
        default: illegal(); v = 0;
        }
        r[a] = v;
        E = mt.e_lea;
        break;

    case OP_XCHG:
        if (x == M_REG) { v = r[a]; r[a] = r[b]; r[b] = v; break; }
        if (x == M_IMM16 || x == M_IMM4) illegal();
        make_ea(&e, x, b, ext, 2);
        t = rd16(e.addr, 0, 0);
        wr16(e.addr, r[a], 0);
        ea_commit(&e);
        r[a] = t;
        E = mt.e_xchg;
        break;

    case OP_SCC:
        r[a] = cond_true(b) ? 1 : 0;
        E = mt.e_scc;
        break;

    case OP_PUSHM: {
        uint16_t sp = r[15];
        int n = 0;
        for (int i = 14; i >= 0; i--) if (ext & (1 << i)) { sp -= 2; wr16(sp, r[i], 0); n++; }
        r[15] = sp;
        E = mt.e_push + n * mt.e_push_n;
        break;
    }
    case OP_POPM: {
        uint16_t sp = r[15], tmp[15];
        int n = 0;
        for (int i = 0; i < 15; i++) if (ext & (1 << i)) { tmp[i] = rd16(sp, 0, 0); sp += 2; n++; }
        for (int i = 0; i < 15; i++) if (ext & (1 << i)) r[i] = tmp[i];
        r[15] = sp;
        E = mt.e_pop + n * mt.e_pop_n;
        break;
    }
    default:
        illegal();
    }
    pc = pcn;
    cycles += E; pf_slack = mt.prefetch == 2 ? pf_of(op, b, x) : E;
}

static void sys_ctl(int a, uint16_t pcn)
{
    int E = mt.e_alu;
    switch (a) {
    case CTL_NOP: break;
    case CTL_HALT: priv(); halted = 1; exit_code = 0; break;
    case CTL_RET: {
        uint16_t t = rd16(r[15], 0, 0);
        r[15] += 2;
        pc = t; cycles += mt.e_ret; pf_slack = 0;
        return;
    }
    case CTL_RETI: {
        priv();
        uint16_t sp = r[15];
        uint16_t npc = rd16(sp, 0, 0), npsw = rd16(sp + 2, 0, 0);
        r[15] = sp + 4;
        pc = npc;
        npsw &= (PSW_C | PSW_V | PSW_Z | PSW_N | PSW_IE | PSW_U);
        int nu = (npsw & PSW_U) != 0;
        psw = npsw & ~PSW_U;                      /* replace the whole PSW (flags, IE) ... */
        if (nu) set_mode(1);                      /* ... and switch the SP bank / mode bit last */
        cycles += mt.e_ret; pf_slack = 0;
        return;
    }
    case CTL_EI: priv(); psw |= PSW_IE; break;
    case CTL_DI: priv(); psw &= ~PSW_IE; break;
    case CTL_BRK: enter_exception(VEC_BRK, pcn); return;
    case CTL_WAIT: waiting = 1; fflush(stdout); break;   /* idle: show what was written so far (a prompt has no newline) */
    case CTL_CLC: psw &= ~PSW_C; break;
    case CTL_SEC: psw |= PSW_C; break;
    case CTL_CLV: psw &= ~PSW_V; break;
    default: illegal();
    }
    pc = pcn;
    cycles += E; pf_slack = mt.prefetch == 2 ? 0 : E;
}

/* ----------------------------------------------------------- symbols/profile */
typedef struct { uint16_t addr; char *name; uint64_t cyc, cnt; } msym_t;
static msym_t *msyms; static int nmsyms;
static int cmp_msym(const void *a, const void *b) { return (int)((const msym_t *)a)->addr - (int)((const msym_t *)b)->addr; }

static void load_map(const char *path)
{
    size_t n;
    char *t = read_file(path, &n);
    if (!t) die("cannot read map %s", path);
    for (char *l = strtok(t, "\n"); l; l = strtok(NULL, "\n")) {
        unsigned a; char nm[128], ty = 'T';
        if (sscanf(l, "%x %c %127s", &a, &ty, nm) == 3 || sscanf(l, "%x %127s", &a, nm) == 2) {
            if (ty == 'D' || ty == 'B' || ty == 'd' || ty == 'b') continue;   /* only code symbols for profile */
            if (nm[0] == '.' || (nm[0] == '_' && nm[1] == '_')) continue;
            msyms = xrealloc(msyms, sizeof(msym_t) * (nmsyms + 1));
            msyms[nmsyms].addr = a; msyms[nmsyms].name = xstrdup(nm); msyms[nmsyms].cyc = msyms[nmsyms].cnt = 0;
            nmsyms++;
        }
    }
    qsort(msyms, nmsyms, sizeof(msym_t), cmp_msym);
}
static msym_t *sym_for(uint16_t a)
{
    int lo = 0, hi = nmsyms - 1, best = -1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (msyms[m].addr <= a) { best = m; lo = m + 1; } else hi = m - 1; }
    return best >= 0 ? &msyms[best] : NULL;
}

/* --------------------------------------------------------------------- load */
static int hexv(const char *p, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        int c = p[i];
        if (!isxdigit(c)) return -1;
        v = v * 16 + (isdigit(c) ? c - '0' : tolower(c) - 'a' + 10);
    }
    return v;
}
static void load_hex(const char *path)
{
    size_t n;
    char *t = read_file(path, &n);
    if (!t) die("cannot read %s", path);
    uint32_t upper = 0;
    int lineno = 0;
    for (char *l = strtok(t, "\r\n"); l; l = strtok(NULL, "\r\n")) {
        lineno++;
        if (l[0] != ':') continue;
        int len = hexv(l + 1, 2), addr = hexv(l + 3, 4), type = hexv(l + 7, 2);
        if (len < 0 || addr < 0 || type < 0) die("%s:%d: bad hex record", path, lineno);
        if (type == 0) {
            for (int i = 0; i < len; i++) {
                uint32_t pa = (upper + addr + i) & PHYS_MASK;
                mem[pa] = hexv(l + 9 + 2 * i, 2);
            }
        } else if (type == 4) upper = (uint32_t)hexv(l + 9, 4) << 16;
        else if (type == 2) upper = (uint32_t)hexv(l + 9, 4) << 4;
        else if (type == 1) break;
    }
}

/* ---------------------------------------------------------------- reporting */
static void report(void)
{
    if (opt_regs) {
        fprintf(stderr, "PC=%04X PSW=%04X [%c%c%c%c %s IE=%d] SP=%04X\n", pc, psw,
                psw & PSW_N ? 'N' : '-', psw & PSW_Z ? 'Z' : '-', psw & PSW_V ? 'V' : '-', psw & PSW_C ? 'C' : '-',
                user_mode() ? "U" : "K", !!(psw & PSW_IE), r[15]);
        for (int i = 0; i < 16; i++) fprintf(stderr, "r%-2d=%04X%s", i, r[i], i % 8 == 7 ? "\n" : " ");
        fprintf(stderr, "UART stat=%02X rx=%02X | INTC stat=%02X mask=%02X irq1=%d | TIMER en=%d ien=%d armed=%d req=%d | cpu irqmask=%d vbr=%04X mmu=%d\n",
                uart.stat, uart.rx_buf, intc.stat, intc.mask, irq1_line(), tmr.timer_en, tmr.irq_en, tmr.armed, tmr.irq_req, irqmask, vbr, mmuctl);
    }
    if (dumplen) {
        for (uint32_t a = dumpaddr; a < dumpaddr + dumplen; a += 16) {
            fprintf(stderr, "%05X:", a);
            for (uint32_t k = a; k < a + 16 && k < dumpaddr + dumplen; k++) fprintf(stderr, " %02X", mem[k & PHYS_MASK]);
            fprintf(stderr, "\n");
        }
    }
    hd_dump();
    gpu_dump();
    if (opt_quiet) return;
    double secs = (double)cycles / CPU_HZ;
    if (mt.on) fprintf(stderr, "\n--- memory timing: %s", mt.name[0] ? mt.name : "(a parameter file)");
    fprintf(stderr, "\n--- ysd-sim: %llu instructions, %llu clocks (%.6f s @ 4 MHz), CPI %.2f, %.3f MIPS\n",
            (unsigned long long)insns, (unsigned long long)cycles, secs, insns ? (double)cycles / insns : 0.0,
            secs > 0 ? insns / secs / 1e6 : 0.0);
    if (sd_reads || sd_errors || sd_writes) {
        fprintf(stderr, "--- YSD8003%s: %llu sector reads, ", opt_sd_a ? "A" : "", (unsigned long long)sd_reads);
        if (opt_sd_a) fprintf(stderr, "%llu sector writes, ", (unsigned long long)sd_writes);
        fprintf(stderr, "%llu errors\n", (unsigned long long)sd_errors);
    }
    if (rx_overruns) fprintf(stderr, "--- UART RX overruns (%s): %llu\n", opt_rx_fifo ? "characters dropped while the 16-stage FIFO was full" : "characters dropped while RX_READY was set", (unsigned long long)rx_overruns);
    if (opt_rx_fifo && rx_fifo_max > 1) fprintf(stderr, "--- UART RX FIFO: deepest fill %u of %d\n", rx_fifo_max, FIFO_DEPTH);
    if (tx_fifo_ovf) fprintf(stderr, "--- UART TX FIFO overflows (writes dropped while full): %llu\n", (unsigned long long)tx_fifo_ovf);
    if (kcycles && !opt_quiet) fprintf(stderr, "--- longest uninterrupted kernel-mode stretch (after boot): %llu clocks (ending at clock %llu)\n", (unsigned long long)k_stretch_max, (unsigned long long)k_stretch_at);
    if (kcycles) fprintf(stderr, "--- kernel mode: %llu clocks (%.1f%%), %llu instructions\n", (unsigned long long)kcycles, 100.0 * kcycles / cycles, (unsigned long long)kinsns);
    if (tmr.score && (tmr.sw_runs || opt_dhry_runs)) {
        double runs = opt_dhry_runs ? (double)opt_dhry_runs : (double)tmr.sw_runs;
        double t = (double)tmr.score / CPU_HZ;
        double dps = runs / t;
        fprintf(stderr, "--- Dhrystone (YSD8002 SW_START..SW_STOP): runs=%.0f clocks=%u time=%.6f s\n", runs, tmr.score, t);
        fprintf(stderr, "---   Dhrystones/second = %.2f   DMIPS = %.4f   DMIPS/MHz = %.4f   (1 DMIPS = 1757 Dhrystones/s)\n",
                dps, dps / 1757.0, dps / 1757.0 / (CPU_HZ / 1e6));
    }
    if (opt_prof && nmsyms) {
        fprintf(stderr, "--- profile (by symbol, clocks):\n");
        for (int k = 0; k < 25; k++) {
            int best = -1;
            for (int i = 0; i < nmsyms; i++) if (msyms[i].cyc && (best < 0 || msyms[i].cyc > msyms[best].cyc)) best = i;
            if (best < 0) break;
            fprintf(stderr, "  %-28s %10llu clk  %5.1f%%  %llu insns\n", msyms[best].name, (unsigned long long)msyms[best].cyc,
                    100.0 * msyms[best].cyc / cycles, (unsigned long long)msyms[best].cnt);
            msyms[best].cyc = 0;
        }
    }
}

static void trace_insn(void)
{
    uint16_t w, e2 = 0;
    char dis[96];
    uint8_t code[4];
    if (peek16(pc, &w)) { fprintf(stderr, "%9llu %c %04X: <unmapped>\n", (unsigned long long)cycles, user_mode() ? 'U' : 'K', pc); return; }
    peek16(pc + 2, &e2);
    code[0] = w & 0xFF; code[1] = w >> 8; code[2] = e2 & 0xFF; code[3] = e2 >> 8;
    int n = ysd_disasm(code, pc, dis, sizeof dis);
    fprintf(stderr, "%9llu %c %04X: %04X ", (unsigned long long)cycles, user_mode() ? 'U' : 'K', pc, w);
    if (n == 4) fprintf(stderr, "%04X ", e2); else fprintf(stderr, "     ");
    msym_t *sy = nmsyms ? sym_for(pc) : NULL;
    fprintf(stderr, "%-26s", dis);
    fprintf(stderr, " |");
    for (int i = 0; i < 16; i++) fprintf(stderr, " %04X", r[i]);
    fprintf(stderr, " %c%c%c%c", psw & PSW_N ? 'N' : '-', psw & PSW_Z ? 'Z' : '-', psw & PSW_V ? 'V' : '-', psw & PSW_C ? 'C' : '-');
    if (sy) fprintf(stderr, "  <%s+%u>", sy->name, pc - sy->addr);
    fprintf(stderr, "\n");
}

static void usage(void)
{
    fprintf(stderr,
        "usage: ysd-sim [options] image.hex       (-V: print version)\n"
        "  -c N        stop after N clocks\n"
        "  -t          trace every instruction (stderr)\n"
        "  -T N        trace only from clock N\n"
        "  -b ADDR     stop when PC reaches ADDR (hex)\n"
        "  -r          print registers at exit\n"
        "  -U          trace UART RX / INTC events\n"
        "  -W LA       report user-mode writes to the word at logical address LA (hex)\n"
        "  -d ADDR,LEN dump physical memory at exit\n"
        "  -i FILE     feed FILE to the UART receiver instead of stdin\n"
        "  -R CLK      do not deliver the first received character before clock CLK\n"
        "  -P CLK      clocks between received characters (default 4167 = 9600 baud)\n"
        "  -B N        UART_BAUD reset value (default 416 = 9600 baud at 4 MHz; the board: 34 = 115200 baud); sets the default -P\n"
        "  -m FILE     symbol map (from ysd-ld -m) for profile\n"
        "  -L ADDR:FILE load a raw binary at physical ADDR (e.g. 0xB0000:rom.bin)\n"
        "  -p          profile by symbol\n"
        "  -D RUNS     Dhrystone: number of runs (overrides YSD8002 SW_RUNS)\n"
        "  -S FILE     SD card image for the YSD8003 storage controller (512-byte sectors, SDHC)\n"
        "  -nowp        with -sd 8003a: no word port (SD_DATAW, SD_ID bit2 = 0), as the Tang Nano 9K build\n"
        "  -gfx FILE    write the shown surface of the YSD8008 GPU (palette indexes, hex) to FILE at exit\n"
        "  -screen FILE write the contents of the YSD8005 text screen (80x25: characters, attributes, cursor) to FILE at exit\n"
        "  -mem FILE   memory-cycle timing parameters (docs/MEMTIMING.md, e.g. fpga/timing/tn9k.tim): the clocks of every bus cycle by region and kind, and the other clocks of the instructions\n"
        "  -atrace FILE write every bus cycle to FILE (4 bytes: physical address << 3 | kind: 0 read, 1 write, 2 byte write, 3 fetch) for cache studies; -atracesw FILE: only between SW_START and SW_STOP\n"
        "  -kanji FILE  the kanji image of the YSD8005 (fpga/data/kanji.bin): without it UTF-8 kanji are shown as a box (EUC-JP and Shift_JIS need no image)\n"
        "  -sd MODEL   storage controller: 8003 (default; read only, as the RTL v0.7) or 8003a (with block write, docs/YSD8003A.md)\n"
        "  -sdw        8003a: also write the changed sectors to the -S file (default: the changes are lost at exit)\n"
        "  -sdro       8003a: the card is write protected (writes end in ERROR, SD_ERRCODE 8)\n"
        "  -sdsc       8003a: the card is a byte addressed SDSC card (OCR CCS = 0): the initialisation ends in ERROR (SD_ERRCODE 1), as the RTL does after CMD58\n"
        "  -sdbad L:C  8003a: a write to block L fails with SD_ERRCODE C (5 CRC rejected, 6 write error, 7 card stays busy)\n"
        "  -fifo MODE  UART FIFOs: both (default, 16 stages RX and TX), rx, tx, none (single-byte UART of YSD8001 v0.4)\n"
        "  -F          lossless UART input: wait for RX_READY=0 before each frame (default: overrun drops the character, as the RTL)\n"
        "  -I BYTE     power-on fill (hex byte) for RAM, registers and page maps instead of zero (finds reliance on reset state)\n"
        "  -q          no statistics\n");
}

/* the system reset that YSD8F00 RESET (FFF06, value A5) asks for: what rst_n does in the hardware (ISA.md 6.1) -- the CPU, the page maps' V bits,
 * the cycle counter, the UART (the FIFOs), the timer, the interrupt controller, the storage controller (the card is initialised again) and
 * the display (cleared).  RAM, the SD card image and the input that the testbench is still sending are not touched.  It comes when the UART
 * has sent everything it held, so that the last message of the system is not cut. */
static int uart_idle(void) { return !uart.tx_busy && (!opt_tx_fifo || uart.tx_n == 0); }

static void soft_reset(void)
{
    uint8_t keep[512];
    reset_req = 0;
    psw = 0; vbr = 0; mmuctl = 0; irqmask = 3;
    for (int k = 0; k < 16; k++) { kmap[k] &= ~PE_V; umap[k] &= ~PE_V; }
    waiting = 0; in_exc = 0;
    cyc_ofs = cycles; cychi_lat = 0;
    uint64_t next_rx = uart.next_rx;
    memset(&uart, 0, sizeof uart);
    uart.stat = 1; uart.baud = uart_baud_rst; uart.next_rx = next_rx;
    rx_pulse = 0;
    tmr = (typeof(tmr)){ 1, 1, 1, 0, 0, 40000, 40000, 0, 0, 0, 0, 0 };
    intc.stat = 0; intc.mask = 0x04;
    memset(&npu, 0, sizeof npu);                                /* YSD8007: the registers are reset, the local memory is kept */
    memcpy(keep, sd.buf, sizeof keep);
    memset(&sd, 0, sizeof sd);
    sd.stat = 4; sd.init_active = 1;
    memcpy(sd.buf, keep, sizeof keep);
    if (disk_img) { sd.init_ok = !(opt_sd_sc && opt_sd_a); sd.init_end = cycles + (opt_sd_a ? SD_INIT_OK_CLK_A : SD_INIT_OK_CLK); } else sd.init_end = cycles + SD_INIT_NO_CLK;
    stor_pulse = 0;
    hd_init();
    pc = rd16(0, 0, 0);
}

int main(int argc, char **argv)
{
    gpu_pal_reset();
    ysd_version_check(argc, argv, "ysd-sim");
    const char *hex = NULL;
    const char *infile = NULL, *mapf = NULL, *sdfile = NULL;
    const char *bins[8]; int nbins = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "-c") && i + 1 < argc) opt_maxcycles = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(a, "-t")) opt_trace = 1;
        else if (!strcmp(a, "-T") && i + 1 < argc) { opt_trace = 1; opt_trace_from = strtoull(argv[++i], NULL, 0); }
        else if (!strcmp(a, "-b") && i + 1 < argc) opt_break = (int)strtol(argv[++i], NULL, 16);
        else if (!strcmp(a, "-r")) opt_regs = 1;
        else if (!strcmp(a, "-U")) opt_uart_trace = 1;
        else if (!strcmp(a, "-X") && i + 1 < argc) opt_pwatch = (int)strtol(argv[++i], NULL, 16);
        else if (!strcmp(a, "-W") && i + 1 < argc) opt_watch = (int)strtol(argv[++i], NULL, 16);
        else if (!strcmp(a, "-q")) opt_quiet = 1;
        else if (!strcmp(a, "-F")) opt_rx_flow = 1;
        else if (!strcmp(a, "-fifo") && i + 1 < argc) {
            const char *m = argv[++i];
            if (!strcmp(m, "both")) { opt_rx_fifo = opt_tx_fifo = 1; }
            else if (!strcmp(m, "rx")) { opt_rx_fifo = 1; opt_tx_fifo = 0; }
            else if (!strcmp(m, "tx")) { opt_rx_fifo = 0; opt_tx_fifo = 1; }
            else if (!strcmp(m, "none")) { opt_rx_fifo = opt_tx_fifo = 0; }
            else die("-fifo expects both|rx|tx|none");
        }
        else if (!strcmp(a, "-S") && i + 1 < argc) sdfile = argv[++i];
        else if (!strcmp(a, "-sd") && i + 1 < argc) {
            const char *m = argv[++i];
            if (!strcmp(m, "8003")) opt_sd_a = 0;
            else if (!strcmp(m, "8003a")) opt_sd_a = 1;
            else die("-sd expects 8003|8003a");
        }
        else if (!strcmp(a, "-screen") && i + 1 < argc) screen_file = argv[++i];
        else if (!strcmp(a, "-gfx") && i + 1 < argc) gfx_file = argv[++i];
        else if (!strcmp(a, "-mem") && i + 1 < argc) mt_load(argv[++i]);
        else if ((!strcmp(a, "-atrace") || !strcmp(a, "-atracesw")) && i + 1 < argc) { atrace_sw = a[7] == 's'; atrace = fopen(argv[++i], "wb"); if (!atrace) { fprintf(stderr, "ysd-sim: cannot write %s\n", argv[i]); return 2; } }
        else if (!strcmp(a, "-kanji") && i + 1 < argc) {
            FILE *kf = fopen(argv[++i], "rb");
            if (!kf) { fprintf(stderr, "ysd-sim: cannot read %s\n", argv[i]); return 2; }
            fseek(kf, 0, SEEK_END); kanji_len = (size_t)ftell(kf); fseek(kf, 0, SEEK_SET);
            kanji_img = malloc(kanji_len);
            if (!kanji_img || fread(kanji_img, 1, kanji_len, kf) != kanji_len) { fprintf(stderr, "ysd-sim: cannot read the kanji image\n"); return 2; }
            fclose(kf);
        }
        else if (!strcmp(a, "-sdw")) opt_sd_wr = 1;
        else if (!strcmp(a, "-sdro")) opt_sd_ro = 1;
        else if (!strcmp(a, "-nowp")) opt_sd_nowp = 1;
        else if (!strcmp(a, "-sdsc")) opt_sd_sc = 1;
        else if (!strcmp(a, "-sdbad") && i + 1 < argc) {
            unsigned l, c;
            if (sscanf(argv[++i], "%u:%u", &l, &c) != 2 || c < SE_WCRC || c > SE_WBUSY) die("-sdbad expects LBA:CODE (CODE 5, 6 or 7)");
            sd_bad_lba = (int)l; sd_bad_code = (int)c;
        }
        else if (!strcmp(a, "-I") && i + 1 < argc) opt_fill = (int)strtol(argv[++i], NULL, 16) & 0xFF;
        else if (!strcmp(a, "-p")) opt_prof = 1;
        else if (!strcmp(a, "-pk")) { opt_prof = 1; opt_prof_user = 2; }
        else if (!strcmp(a, "-pu")) { opt_prof = 1; opt_prof_user = 1; }
        else if (!strcmp(a, "-i") && i + 1 < argc) infile = argv[++i];
        else if (!strcmp(a, "-P") && i + 1 < argc) opt_rx_pace = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(a, "-B") && i + 1 < argc) uart.baud = uart_baud_rst = (uint16_t)strtoul(argv[++i], NULL, 0);   /* UART_BAUD reset value (the board at 4 MHz: 34 = 115200 baud) */
        else if (!strcmp(a, "-R") && i + 1 < argc) uart.next_rx = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(a, "-m") && i + 1 < argc) mapf = argv[++i];
        else if (!strcmp(a, "-L") && i + 1 < argc) { if (nbins < 8) bins[nbins++] = argv[++i]; else die("too many -L"); }
        else if (!strcmp(a, "-D") && i + 1 < argc) opt_dhry_runs = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(a, "-d") && i + 1 < argc) { sscanf(argv[++i], "%x,%x", &dumpaddr, &dumplen); }
        else if (a[0] == '-') { usage(); return 2; }
        else hex = a;
    }
    if (!hex) { usage(); return 2; }
    if (!opt_rx_pace) opt_rx_pace = (opt_rx_fifo || opt_tx_fifo) ? 10u * ((unsigned)uart.baud + 1) : 10u * ((unsigned)uart.baud + 1) - 3;     /* one character: 10*(BAUD+1) with the FIFO configurations (C-4/C-5) */
    memset(mem, opt_fill < 0 ? 0 : opt_fill, sizeof mem);
    if (opt_fill >= 0) {                                   /* power-on state is undefined in hardware (ISA.md section 6.1) */
        uint16_t pat = (uint16_t)(opt_fill * 0x0101);
        for (int i = 0; i < 16; i++) { r[i] = pat; kmap[i] = umap[i] = pat & (PE_W | PE_X | PE_PPN); }   /* reset clears only the V bits of the page maps */
        sp_bank[0] = sp_bank[1] = pat; faddr = fcause = pat; cychi_lat = pat;
    }
    load_hex(hex);
    for (int k = 0; k < nbins; k++) {                       /* -L 0xADDR:file : raw binary into physical memory */
        char *colon = strchr(bins[k], ':');
        if (!colon) die("-L expects ADDR:FILE");
        uint32_t addr = strtoul(bins[k], NULL, 0);
        size_t n;
        char *d = read_file(colon + 1, &n);
        if (!d) die("cannot read %s", colon + 1);
        for (size_t j = 0; j < n; j++) mem[(addr + j) & PHYS_MASK] = (uint8_t)d[j];
    }
    if (sdfile) {
        size_t n;
        disk_img = (uint8_t *)read_file(sdfile, &n);
        if (!disk_img) die("cannot read SD image %s", sdfile);
        disk_len = n; disk_sectors = (uint32_t)(n / 512); sd_path = sdfile;
        sd.init_ok = !(opt_sd_sc && opt_sd_a); sd.init_end = opt_sd_a ? SD_INIT_OK_CLK_A : SD_INIT_OK_CLK;
    } else sd.init_end = SD_INIT_NO_CLK;                    /* no card: initialisation ends in ERROR */
    memset(sd.buf, opt_fill < 0 ? 0 : opt_fill, sizeof sd.buf);
    if (infile) { size_t n; in_buf = (uint8_t *)read_file(infile, &n); if (!in_buf) die("cannot read %s", infile); in_len = n; }
    if (mapf) load_map(mapf);

    /* reset */
    psw = 0; vbr = 0; mmuctl = 0; irqmask = 3;
    pc = rd16(0, 0, 0);
    cycles = 0;
    uint16_t last_sym_pc = 0;
    if (opt_maxcycles == 0) opt_maxcycles = ~0ull;
    setvbuf(stdout, NULL, _IOFBF, 4096);
    hd_init();
    if (setjmp(jb)) {
        /* fault: deliver exception (a fault while entering an exception is fatal) */
        if (in_exc) {
            fprintf(stderr, "ysd-sim: double fault (vector %d) at pc=%04X cycles=%llu\n", exc_vec, insn_pc, (unsigned long long)cycles);
            halted = 1; exit_code = 255;
        } else enter_exception(exc_vec, insn_pc);
    }
    while (!halted && cycles < opt_maxcycles) {
        if (opt_break >= 0 && pc == opt_break) { fprintf(stderr, "break at %04X\n", pc); break; }
        if (opt_trace && cycles >= opt_trace_from && !waiting) trace_insn();
        uint64_t c0 = cycles;
        uint16_t ipc = pc;
        int kmode = !user_mode();
        step();
        if (kmode) {
            kcycles += cycles - c0; kinsns++;
            k_stretch += cycles - c0;
            if (cycles > 2000000 && k_stretch > k_stretch_max) { k_stretch_max = k_stretch; k_stretch_at = cycles; }   /* after the boot sequence */
        } else k_stretch = 0;
        if (opt_prof && nmsyms && (opt_prof_user == 0 || (opt_prof_user == 1) == !kmode)) { msym_t *s = sym_for(ipc); if (s) { s->cyc += cycles - c0; s->cnt++; } }
        dev_tick();
        if (reset_req && uart_idle()) soft_reset();
        (void)last_sym_pc;
    }
    while (opt_tx_fifo && uart.tx_n) { putchar(uart.txf[uart.tx_rd]); if (hd.ctrl & 1) hd_put(uart.txf[uart.tx_rd]); uart.tx_rd = (uart.tx_rd + 1) & (FIFO_DEPTH - 1); uart.tx_n--; }   /* the testbench waits for the TX FIFO to drain */
    fflush(stdout);
    report();
    return exit_code;
}
