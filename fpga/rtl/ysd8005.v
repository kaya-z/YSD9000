// ============================================================
// YSD9000_poc  fpga/rtl/ysd8005.v
// Version : 0.2.0
// Date    : 2026-10-19
// History :
//   0.1.0  2026-10-17  Initial release.
//   0.2.0  2026-10-19  Kanji: the character decoder (UTF-8, EUC-JP, Shift_JIS, raw), the glyph engine and the kanji image in the PSRAM.
// ============================================================
// YSD8005 HDMI text display (docs/YSD8005.md): an 80 x 25 text screen (8 x 16 characters, 16 colours) on a 640 x 480 @ 60 Hz DVI (TMDS)
// output.  It shows the bytes that the UART transmits (MIRROR) and the bytes written to DATA, through the terminal of ysd8005_term.v.
//   +0 DATA (W)  +2 STATUS (R: bit0 BUSY, bit1 LOCKED, bit2 KANJI = the kanji image is in the PSRAM)  +4 CTRL (R/W: bit0 MIRROR, bit1 ENABLE; reset 03)  +6 COLS (R = 80)  +7 ROWS (R = 25)
// The terminal and the display run on the pixel clock (25.2 MHz); a byte crosses from the system clock with a toggle.  While the
// terminal queue is nearly full the screen is BUSY: the UART does not start the next character (`hold`), and software that writes
// DATA waits for BUSY = 0.  Adapted from the HDMI text screen of the sbc09 / sim09 project (MIT, see ysd8005_term.v).
// Kanji: the bytes go through the character decoder (ysd8005_decode.v: UTF-8 by default, ESC % G / E / S / @ select UTF-8, EUC-JP, Shift_JIS, raw) before they reach
// the terminal; a kanji (16 x 16 dots, JIS X 0208 symbols, kana and level 1 kanji) takes two cells.  The glyphs are in the kanji image (fpga/data/kanji.bin), which
// is copied from the SPI flash to the PSRAM after every reset (ysd8005_loader.v, in the top module); the decoder looks Unicode up in it (master 1 of the PSRAM
// arbiter), and the glyph engine (ysd8005_glyph.v, on the PSRAM clock) reads the glyph lines of the next scan line into a line buffer (master 2).
module ysd8005 #(
    parameter ROWS = 25,
    parameter CHARSET = 1,                  // the character set after the reset: 0 raw, 1 UTF-8, 2 EUC-JP, 3 Shift_JIS
    parameter FONT_FILE = "ysd8005_font.hex"
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        rd,
    input  wire        wr,
    input  wire [2:0]  a,
    input  wire [7:0]  wdata,
    output reg  [7:0]  rdata,
    input  wire        tap_stb,             // the UART starts to transmit this byte
    input  wire [7:0]  tap_data,
    output wire        hold,                // the screen is busy: the UART waits
    input  wire        clk_pix,             // pixel clock 25.2 MHz
    input  wire        rst_pix,
    input  wire        locked,              // the pixel PLL is locked
    input  wire        clk_ps,              // the PSRAM clock (72 MHz; the glyph engine and the PSRAM look-ups run on it)
    input  wire        rst_ps,              // its reset (active high)
    input  wire        kanji_ok,            // the kanji image is in the PSRAM
    output wire        x1_req,              // PSRAM word reads (clk_ps domain; the byte address of an even byte)
    output wire [21:0] x1_addr,
    input  wire        x1_ack,
    input  wire [15:0] x1_rdata,
    output wire        x2_req,
    output wire [21:0] x2_addr,
    input  wire        x2_ack,
    input  wire [15:0] x2_rdata,
    output wire [23:0] t_rgb,               // the text pixel (pixel clock domain) and its syncs: to the picture of the GPU (YSD8008), which gives back m_*
    output wire        t_de, t_hs, t_vs,
    input  wire [23:0] m_rgb,
    input  wire        m_de, m_hs, m_vs,
    output wire [9:0]  tmds_b,
    output wire [9:0]  tmds_g,
    output wire [9:0]  tmds_r
);
    // ---------------------------------------------------------------- registers
    reg [1:0] ctrl;                         // {ENABLE, MIRROR}
    wire      busy;
    reg [1:0] lk, ks;
    always @(posedge clk) begin lk <= {lk[0], locked}; ks <= {ks[0], kanji_ok}; end
    always @(posedge clk) begin
        if (!rst_n) ctrl <= 2'b11;
        else if (wr && a == 3'd4) ctrl <= wdata[1:0];
    end
    always @* begin
        case (a)
            3'd2: rdata = {5'b0, ks[1], lk[1], busy};
            3'd4: rdata = {6'b0, ctrl};
            3'd6: rdata = 8'd80;
            3'd7: rdata = ROWS;
            default: rdata = 8'd0;
        endcase
    end

    // ---------------------------------------------------------------- the bytes, across the clock domains (a CPU write to DATA wins over the UART in the same clock)
    wire       cpu_w = wr && a == 3'd0;
    wire       stb   = cpu_w || (tap_stb && ctrl[0]);
    wire [7:0] din   = cpu_w ? wdata : tap_data;
    reg        tog = 1'b0;
    reg [7:0]  dreg;
    always @(posedge clk) if (stb) begin tog <= ~tog; dreg <= din; end
    reg [2:0]  ts;
    reg        stb_p;
    reg [7:0]  din_p;
    always @(posedge clk_pix) begin
        ts    <= {ts[1:0], tog};
        stb_p <= (ts[2] != ts[1]);
        din_p <= dreg;
    end
    // ---------------------------------------------------------------- the character decoder (pixel clock), PSRAM look-ups through ysd8005_xfer
    wire        dec_busy, sym_stb, sym_wide;
    wire [11:0] sym;
    wire        xp_req, xp_ack;
    wire [21:0] xp_addr;
    wire [15:0] xp_rdata;
    reg [1:0] kq;
    always @(posedge clk_pix) kq <= {kq[0], kanji_ok};
    wire kanji_ok_p = kq[1];
    ysd8005_decode #(.CHARSET(CHARSET)) decode (
        .clk(clk_pix), .rst(rst_pix), .kanji_ok(kanji_ok_p), .stb(stb_p), .din(din_p), .busy(dec_busy),
        .sym_stb(sym_stb), .sym_wide(sym_wide), .sym(sym),
        .x_req(xp_req), .x_addr(xp_addr), .x_ack(xp_ack), .x_rdata(xp_rdata)
    );
    ysd8005_xfer xfer (
        .clk_a(clk_pix), .req_a(xp_req), .addr_a(xp_addr), .ack_a(xp_ack), .rdata_a(xp_rdata),
        .clk_b(clk_ps), .req_b(x1_req), .addr_b(x1_addr), .ack_b(x1_ack), .rdata_b(x1_rdata)
    );
    wire busy_p;
    reg [1:0] bs;
    always @(posedge clk) bs <= {bs[0], busy_p | dec_busy};
    reg [4:0] holdc = 5'd0;                 // a byte has just gone in: busy until the pixel clock domain has taken it and says so itself
    always @(posedge clk) holdc <= stb ? 5'd31 : (holdc != 5'd0) ? holdc - 1'b1 : 5'd0;
    assign busy = bs[1] | (holdc != 5'd0);
    assign hold = busy;

    // ---------------------------------------------------------------- video RAM (a copy for the display, a copy for the terminal's scrolling, a copy for the glyph engine), line buffer, font ROM
    wire        vw_en;
    wire [10:0] vw_addr, vr_addr, va, vc_addr;
    wire [23:0] vw_data;
    reg  [23:0] vr_data, vq;
    reg  [15:0] vc_data;                    // (the glyph engine needs the cell kind and the glyph number only)
    reg  [23:0] vram_a [0:2047];
    reg  [23:0] vram_b [0:2047];
    reg  [15:0] vram_c [0:2047];
    always @(posedge clk_pix) begin
        if (vw_en) begin vram_a[vw_addr] <= vw_data; vram_b[vw_addr] <= vw_data; vram_c[vw_addr] <= vw_data[15:0]; end
        vr_data <= vram_b[vr_addr];
        vq      <= vram_a[va];
    end
    always @(posedge clk_ps) vc_data <= vram_c[vc_addr];
    wire        lb_we;
    wire [7:0]  lb_addr, lb_data, lb_raddr;
    reg  [7:0]  lbram [0:255];
    reg  [7:0]  lbq;
    always @(posedge clk_ps)  if (lb_we) lbram[lb_addr] <= lb_data;
    always @(posedge clk_pix) lbq <= lbram[lb_raddr];
    reg [7:0]   font [0:4095];
    reg [7:0]   fq;
    wire [11:0] fa;
    initial $readmemh(FONT_FILE, font);
    always @(posedge clk_pix) fq <= font[fa];

    // ---------------------------------------------------------------- terminal, display, TMDS
    wire [6:0] cur_col;
    wire [4:0] cur_row;
    ysd8005_term #(.ROWS(ROWS)) term (
        .clk(clk_pix), .rst(rst_pix), .stb(sym_stb), .din(sym), .wide(sym_wide),
        .vw_en(vw_en), .vw_addr(vw_addr), .vw_data(vw_data), .vr_addr(vr_addr), .vr_data(vr_data),
        .cur_col(cur_col), .cur_row(cur_row), .busy(busy_p)
    );
    wire [23:0] rgb;
    wire        de, hs, vs, ls_tog, nl_valid;
    wire [10:0] nl_base;
    wire [3:0]  nl_fl;
    ysd8005_video #(.ROWS(ROWS)) video (
        .clk(clk_pix), .rst(rst_pix), .va(va), .vq(vq), .fa(fa), .fq(fq),
        .cur_col(cur_col), .cur_row(cur_row), .rgb(rgb), .de(de), .hs(hs), .vs(vs),
        .lbq(lbq), .lb_raddr(lb_raddr), .ls_tog(ls_tog), .nl_base(nl_base), .nl_fl(nl_fl), .nl_valid(nl_valid)
    );
    ysd8005_glyph glyph (
        .clk(clk_ps), .rst(rst_ps), .ls_tog(ls_tog), .nl_base(nl_base), .nl_fl(nl_fl), .nl_valid(nl_valid),
        .vc_addr(vc_addr), .vc_data({8'd0, vc_data}), .lb_we(lb_we), .lb_addr(lb_addr), .lb_data(lb_data),
        .x_req(x2_req), .x_addr(x2_addr), .x_ack(x2_ack), .x_rdata(x2_rdata)
    );
    reg [1:0] en_s;                         // ENABLE into the pixel clock domain
    always @(posedge clk_pix) en_s <= {en_s[0], ctrl[1]};
    assign t_rgb = rgb; assign t_de = de; assign t_hs = hs; assign t_vs = vs;
    wire [23:0] rgb_o = en_s[1] ? m_rgb : 24'd0;
    ysd8005_tmds enc_b (.clk(clk_pix), .rst(rst_pix), .de(m_de), .c({m_vs, m_hs}), .d(rgb_o[7:0]),   .q(tmds_b));
    ysd8005_tmds enc_g (.clk(clk_pix), .rst(rst_pix), .de(m_de), .c(2'b00),        .d(rgb_o[15:8]),  .q(tmds_g));
    ysd8005_tmds enc_r (.clk(clk_pix), .rst(rst_pix), .de(m_de), .c(2'b00),        .d(rgb_o[23:16]), .q(tmds_r));
endmodule
