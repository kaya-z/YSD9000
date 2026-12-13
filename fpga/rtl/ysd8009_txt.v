// ============================================================
// YSD9000_poc  fpga/rtl/ysd8009_txt.v
// Version : 0.1.0
// Date    : 2026-12-13
// History :
//   0.1.0  2026-12-13  Initial release: a text screen for the SPI panel (YSD8009), 40 columns x 15 rows of 8 x 16 characters on 320 x 240.
// ============================================================
// The text screen of the LCD build.  It follows the bytes that the UART transmits (like the HDMI screen YSD8005: SORA, FUZIX and the boot ROM need no change) through the same
// character decoder and terminal (ysd8005_decode.v, ysd8005_term.v with COLS = 40, ROWS = 15), keeps the cells in a video RAM and gives the colour (RGB565) of any pixel of the
// panel on request: ysd8009_lcd.v puts the coordinates (cx, cy) and takes `tq` 6 clocks later, while it sends the pixel before.  The glyphs are the 8 x 16 font of the HDMI
// screen (ysd8005_font.hex).  The kanji image is not on the LCD build (kanji_ok = 0): a wide character is a box (the "geta" of the decoder) for now.
// Everything but the UART tap runs in one clock (clk = the SDRAM clock of the LCD module); the UART bytes cross from the CPU clock (clk_c) with a toggle, as in ysd8005.v.
//   hold  (CPU clock) the screen is busy: the UART waits for the next byte, as ysd8005's `hold`.
//   blink the cursor is a block that is shown inverted while blink = 1.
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
    input  wire [8:0]  cx,                   // the pixel that is wanted: 0 .. 319
    input  wire [7:0]  cy,                   //                            0 .. 239
    output reg  [15:0] tq                    // its colour (RGB565), valid 6 clocks after cx / cy have been steady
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
    // ---------------------------------------------------------------- the decoder (no kanji image) and the terminal
    wire        dec_busy, sym_stb, sym_wide, busy_t;
    wire [11:0] sym;
    ysd8005_decode #(.CHARSET(CHARSET)) decode (
        .clk(clk), .rst(rst), .kanji_ok(1'b0), .stb(stb_p), .din(din_p), .busy(dec_busy),
        .sym_stb(sym_stb), .sym_wide(sym_wide), .sym(sym),
        .x_req(), .x_addr(), .x_ack(1'b0), .x_rdata(16'd0)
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
    // ---------------------------------------------------------------- the pixel (5 clocks: cell address, RAM, font address, ROM, colour)
    reg [7:0]   font [0:4095];
    initial $readmemh(FONT_FILE, font);
    reg  [7:0]  fq;
    reg  [11:0] fa;
    reg         geta;
    reg  [7:0]  at;
    reg  [2:0]  px;
    reg         here;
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
    wire [7:0] gl    = geta ? ((cy[3:0] == 4'd0 || cy[3:0] == 4'd15) ? 8'hff : 8'h81) : fq;     // (a wide character: a box)
    wire       pixon = gl[~px] ^ here;                                   // the cursor: the colours turn round
    always @(posedge clk) begin
        va   <= rb + {4'd0, col};                                        // edge 1: the cell address; edge 2: the cell is in vq
        fa   <= {vq[7:0], cy[3:0]};                                      // edge 3: the font address and the cell's other fields; edge 4: the font line is in fq
        geta <= (vq[15:12] != 4'd0);
        at   <= vq[23:16];
        px   <= cx[2:0];
        here <= (col == cur_col[5:0]) && (row == cur_row[3:0]) && blink;
        tq   <= pixon ? pal565(at[3:0]) : pal565(at[7:4]);               // edge 5: the colour (fg = at[3:0], bg = at[7:4])
    end
    always @(posedge clk) fq <= font[fa];
endmodule
