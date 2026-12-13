// ============================================================
// YSD9000_poc  fpga/rtl/ysd8009_txt.v
// Version : 0.2.0
// Date    : 2026-12-13
// History :
//   0.2.0  2026-12-13  Kanji: the character decoder looks Unicode up in the kanji image (SDRAM master 1, through ysd8005_xfer.v), and the glyph line of a wide character is read from the image (master 2) when the pixel needs it;
//                      `busy` says that the colour of the pixel is not ready yet (a glyph is being read, or the pipeline has not settled).  A wide character is 2 cells of 8 dots, as on the HDMI screen.
//   0.1.0  2026-12-13  Initial release: a text screen for the SPI panel (YSD8009), 40 columns x 15 rows of 8 x 16 characters on 320 x 240.
// ============================================================
// The text screen of the LCD build.  It follows the bytes that the UART transmits (like the HDMI screen YSD8005: SORA, FUZIX and the boot ROM need no change) through the same
// character decoder and terminal (ysd8005_decode.v, ysd8005_term.v with COLS = 40, ROWS = 15), keeps the cells in a video RAM and gives the colour (RGB565) of any pixel of the
// panel on request: ysd8009_lcd.v puts the coordinates (cx, cy) and takes `tq` when `busy` is low (at least 6 clocks later), while it sends the pixel before.  The glyphs are the 8 x 16 font of the HDMI
// screen (ysd8005_font.hex) and, for a wide character (kanji, kana, full width: 2 cells, 20 per row), the 16 x 16 glyphs of the kanji image (docs/YSD8005.md: SPI flash 0x100000 -> SDRAM 0x200000 by the loader,
// ysd8005_loader.v, which the top module has in the LCD build too).  Without the image (kanji_ok = 0) a wide character is a box (the "geta" of the decoder).
// Everything but the UART tap runs in one clock (clk = the SDRAM clock of the LCD module); the UART bytes cross from the CPU clock (clk_c) with a toggle, as in ysd8005.v.
//   hold  (CPU clock) the screen is busy: the UART waits for the next byte, as ysd8005's `hold`.
//   blink the cursor is a block that is shown inverted while blink = 1.
//   x1_*  SDRAM master 1 (the decoder's look-ups of the image, one 16 bit word), x2_*  master 2 (the glyph lines, one 16 bit word = the two bytes of a glyph line).
//   The glyph line of the last wide character is kept (the key is the glyph number and the line): the right half of a character, and the pixels of a cell, need no read.
`include "ysd8005_kanji.vh"
module ysd8009_txt #(
    parameter FONT_FILE = "ysd8005_font.hex",
    parameter CHARSET   = 1                  // the character set after the reset: 0 raw, 1 UTF-8, 2 EUC-JP, 3 Shift_JIS
) (
    input  wire        clk,                  // SDRAM clock
    input  wire        rst,                  // active high
    input  wire        clk_c,                // CPU clock
    input  wire        tap_stb,              // (CPU clock) the UART starts to transmit this byte
    input  wire [7:0]  tap_data,
    output wire        hold,                 // (CPU clock) the screen is busy
    input  wire        blink,
    input  wire        kanji_ok,             // the kanji image is in the SDRAM (clk domain)
    input  wire [8:0]  cx,                   // the pixel that is wanted: 0 .. 319
    input  wire [7:0]  cy,                   //                            0 .. 239
    output reg  [15:0] tq,                   // its colour (RGB565), valid when busy = 0
    output wire        busy,                 // the colour is not ready (a glyph is being read, or cx / cy have changed less than 4 clocks ago)
    output wire        x1_req,               // SDRAM master 1 (the arbiter of the top module)
    output wire [21:0] x1_addr,
    input  wire        x1_ack,
    input  wire [15:0] x1_rdata,
    output reg         x2_req,               // SDRAM master 2
    output reg  [21:0] x2_addr,
    input  wire        x2_ack,
    input  wire [15:0] x2_rdata
);
    localparam COLS = 40, ROWS = 15;

    // ---------------------------------------------------------------- the bytes, from the CPU clock
    reg        tog = 1'b0;
    reg [7:0]  dreg;
    always @(posedge clk_c) if (tap_stb) begin tog <= ~tog; dreg <= tap_data; end
    reg [2:0]  ts;
    reg        stb_p;
    reg [7:0]  din_p;
    always @(posedge clk) begin
        ts    <= {ts[1:0], tog};
        stb_p <= (ts[2] != ts[1]);
        din_p <= dreg;
    end
    // ---------------------------------------------------------------- the decoder (its look-ups of the kanji image go to master 1 through the same hand shake as on the HDMI screen) and the terminal
    wire        dec_busy, sym_stb, sym_wide, busy_t;
    wire [11:0] sym;
    wire        xp_req, xp_ack;
    wire [21:0] xp_addr;
    wire [15:0] xp_rdata;
    ysd8005_decode #(.CHARSET(CHARSET)) decode (
        .clk(clk), .rst(rst), .kanji_ok(kanji_ok), .stb(stb_p), .din(din_p), .busy(dec_busy),
        .sym_stb(sym_stb), .sym_wide(sym_wide), .sym(sym),
        .x_req(xp_req), .x_addr(xp_addr), .x_ack(xp_ack), .x_rdata(xp_rdata)
    );
    ysd8005_xfer xfer (
        .clk_a(clk), .req_a(xp_req), .addr_a(xp_addr), .ack_a(xp_ack), .rdata_a(xp_rdata),
        .clk_b(clk), .req_b(x1_req), .addr_b(x1_addr), .ack_b(x1_ack), .rdata_b(x1_rdata)
    );
    wire        vw_en;
    wire [10:0] vw_addr, vr_addr;
    wire [23:0] vw_data;
    reg  [23:0] vr_data, vq;
    wire [6:0]  cur_col;
    wire [4:0]  cur_row;
    ysd8005_term #(.COLS(COLS), .ROWS(ROWS)) term (
        .clk(clk), .rst(rst), .stb(sym_stb), .din(sym), .wide(sym_wide),
        .vw_en(vw_en), .vw_addr(vw_addr), .vw_data(vw_data), .vr_addr(vr_addr), .vr_data(vr_data),
        .cur_col(cur_col), .cur_row(cur_row), .busy(busy_t)
    );
    // the busy flag to the CPU clock (the UART waits while it is set; the first clocks after a byte are covered by the counter, as in ysd8005.v)
    reg [1:0] bs;
    always @(posedge clk_c) bs <= {bs[0], busy_t | dec_busy};
    reg [4:0] holdc = 5'd0;
    always @(posedge clk_c) holdc <= tap_stb ? 5'd31 : (holdc != 5'd0) ? holdc - 1'b1 : 5'd0;
    assign hold = bs[1] | (holdc != 5'd0);

    // ---------------------------------------------------------------- video RAM (a copy for the picture, a copy for the scrolling of the terminal): 600 cells of {colours, kind, code}
    reg  [23:0] vram_a [0:1023];
    reg  [23:0] vram_b [0:1023];
    reg  [9:0]  va;
    always @(posedge clk) begin
        if (vw_en) begin vram_a[vw_addr[9:0]] <= vw_data; vram_b[vw_addr[9:0]] <= vw_data; end
        vr_data <= vram_b[vr_addr[9:0]];
        vq      <= vram_a[va];
    end
    // ---------------------------------------------------------------- the pixel (edge 1: cell address; 2: the cell; 3: font address, the cell's fields; 4: the font line; 5: the colour)
    reg [7:0]   font [0:4095];
    initial $readmemh(FONT_FILE, font);
    reg  [7:0]  fq;
    reg  [11:0] fa;
    reg  [3:0]  kd;                          // the kind of the cell: 0 narrow, 1 the left half of a wide character, 2 the right half
    reg  [7:0]  at;
    reg  [2:0]  px;
    reg         here;
    reg  [15:0] gw;                          // the glyph line that was read last (2 bytes: left half, right half)
    reg  [15:0] gkey;                        // {glyph number[11:0], line[3:0]} of gw
    reg         gvalid = 1'b0;
    wire [5:0]  col = cx[8:3];
    wire [3:0]  row = cy[7:4];
    wire [9:0]  rb  = ({6'd0, row} << 5) + ({6'd0, row} << 3);          // row * 40
    function [15:0] pal565(input [3:0] k);                               // the 16 ANSI colours as in ysd8005_video.v, RGB565
        reg [7:0] on, off, r, g, b;
        begin
            on  = k[3] ? 8'hff : 8'haa;
            off = k[3] ? 8'h55 : 8'h00;
            r = k[0] ? on : off; g = k[1] ? on : off; b = k[2] ? on : off;
            pal565 = {r[7:3], g[7:2], b[7:3]};
        end
    endfunction
    wire [7:0] kb    = (kd == 4'd2) ? gw[15:8] : gw[7:0];                // the byte of the glyph line for this cell
    wire [7:0] geta  = (cy[3:0] == 4'd0 || cy[3:0] == 4'd15) ? 8'hff : 8'h81;       // (a wide character without the image: a box)
    wire [7:0] gl    = (kd == 4'd0) ? fq : (kanji_ok ? kb : geta);
    wire       pixon = gl[~px] ^ here;                                   // the cursor: the colours turn round
    always @(posedge clk) begin
        va   <= rb + {4'd0, col};                                        // edge 1: the cell address; edge 2: the cell is in vq
        fa   <= {vq[7:0], cy[3:0]};                                      // edge 3: the font address and the cell's other fields; edge 4: the font line is in fq
        kd   <= vq[15:12];
        at   <= vq[23:16];
        px   <= cx[2:0];
        here <= (col == cur_col[5:0]) && (row == cur_row[3:0]) && blink;
        tq   <= pixon ? pal565(at[3:0]) : pal565(at[7:4]);               // edge 5: the colour (fg = at[3:0], bg = at[7:4])
    end
    always @(posedge clk) fq <= font[fa];

    // ---------------------------------------------------------------- the glyph line of a wide character: read once when the pixel's coordinates have been steady for 3 clocks (the cell is in vq by then)
    reg [16:0] cxy_q = 17'd0;
    reg [2:0]  stab  = 3'd0;                 // clocks since cx / cy changed, up to 7
    reg [1:0]  fst   = 2'd0;
    reg [2:0]  fw    = 3'd0;
    reg        fbusy = 1'b0;
    wire [15:0] want = {vq[11:0], cy[3:0]};
    always @(posedge clk) begin
        cxy_q <= {cx, cy};
        if ({cx, cy} != cxy_q) stab <= 3'd0; else if (stab != 3'd7) stab <= stab + 3'd1;
        if (rst) begin fst <= 2'd0; x2_req <= 1'b0; fbusy <= 1'b0; gvalid <= 1'b0; end
        else case (fst)
        2'd0: if (stab == 3'd3 && kanji_ok && vq[15:12] != 4'd0 && !(gvalid && gkey == want)) begin
            x2_addr <= `KJ_PSRAM + `KJ_GLYPH + {5'd0, vq[11:0], 5'd0} + {17'd0, cy[3:0], 1'b0};
            x2_req  <= 1'b1; fbusy <= 1'b1; fst <= 2'd1;
        end
        2'd1: if (x2_ack) begin
            x2_req <= 1'b0; gw <= x2_rdata; gkey <= want; gvalid <= 1'b1; fw <= 3'd0; fst <= 2'd2;
        end
        2'd2: begin                          // (gw is in the pixel pipeline in 2 clocks)
            fw <= fw + 3'd1;
            if (fw == 3'd2) begin fbusy <= 1'b0; fst <= 2'd0; end
        end
        default: fst <= 2'd0;
        endcase
    end
    assign busy = fbusy | (stab < 3'd4);
endmodule
