// ============================================================
// YSD9000_poc  fpga/rtl/ysd8005.v
// Version : 0.1.0
// Date    : 2026-10-17
// History :
//   0.1.0  2026-10-17  Initial release.
// ============================================================
// YSD8005 HDMI text display (docs/YSD8005.md): an 80 x 25 text screen (8 x 16 characters, 16 colours) on a 640 x 480 @ 60 Hz DVI (TMDS)
// output.  It shows the bytes that the UART transmits (MIRROR) and the bytes written to DATA, through the terminal of ysd8005_term.v.
//   +0 DATA (W)  +2 STATUS (R: bit0 BUSY, bit1 LOCKED)  +4 CTRL (R/W: bit0 MIRROR, bit1 ENABLE; reset 03)  +6 COLS (R = 80)  +7 ROWS (R = 25)
// The terminal and the display run on the pixel clock (25.2 MHz); a byte crosses from the system clock with a toggle.  While the
// terminal queue is nearly full the screen is BUSY: the UART does not start the next character (`hold`), and software that writes
// DATA waits for BUSY = 0.  Adapted from the HDMI text screen of the sbc09 / sim09 project (MIT, see ysd8005_term.v).
module ysd8005 #(
    parameter ROWS = 25,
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
    output wire [9:0]  tmds_b,
    output wire [9:0]  tmds_g,
    output wire [9:0]  tmds_r
);
    // ---------------------------------------------------------------- registers
    reg [1:0] ctrl;                         // {ENABLE, MIRROR}
    wire      busy;
    reg [1:0] lk;
    always @(posedge clk) lk <= {lk[0], locked};
    always @(posedge clk) begin
        if (!rst_n) ctrl <= 2'b11;
        else if (wr && a == 3'd4) ctrl <= wdata[1:0];
    end
    always @* begin
        case (a)
            3'd2: rdata = {6'b0, lk[1], busy};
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
    wire busy_p;
    reg [1:0] bs;
    always @(posedge clk) bs <= {bs[0], busy_p};
    reg [4:0] holdc = 5'd0;                 // a byte has just gone in: busy until the pixel clock domain has taken it and says so itself
    always @(posedge clk) holdc <= stb ? 5'd31 : (holdc != 5'd0) ? holdc - 1'b1 : 5'd0;
    assign busy = bs[1] | (holdc != 5'd0);
    assign hold = busy;

    // ---------------------------------------------------------------- video RAM (a copy for the display, a copy for the terminal's scrolling) and font ROM
    wire        vw_en;
    wire [10:0] vw_addr, vr_addr, va;
    wire [23:0] vw_data;
    reg  [23:0] vr_data, vq;
    reg  [23:0] vram_a [0:2047];
    reg  [23:0] vram_b [0:2047];
    always @(posedge clk_pix) begin
        if (vw_en) begin vram_a[vw_addr] <= vw_data; vram_b[vw_addr] <= vw_data; end
        vr_data <= vram_b[vr_addr];
        vq      <= vram_a[va];
    end
    reg [7:0]   font [0:4095];
    reg [7:0]   fq;
    wire [11:0] fa;
    initial $readmemh(FONT_FILE, font);
    always @(posedge clk_pix) fq <= font[fa];

    // ---------------------------------------------------------------- terminal, display, TMDS
    wire [6:0] cur_col;
    wire [4:0] cur_row;
    ysd8005_term #(.ROWS(ROWS)) term (
        .clk(clk_pix), .rst(rst_pix), .stb(stb_p), .din({4'd0, din_p}), .wide(1'b0),
        .vw_en(vw_en), .vw_addr(vw_addr), .vw_data(vw_data), .vr_addr(vr_addr), .vr_data(vr_data),
        .cur_col(cur_col), .cur_row(cur_row), .busy(busy_p)
    );
    wire [23:0] rgb;
    wire        de, hs, vs;
    ysd8005_video #(.ROWS(ROWS)) video (
        .clk(clk_pix), .rst(rst_pix), .va(va), .vq(vq), .fa(fa), .fq(fq),
        .cur_col(cur_col), .cur_row(cur_row), .rgb(rgb), .de(de), .hs(hs), .vs(vs),
        .lbq(8'd0), .lb_raddr(), .ls_tog(), .nl_base(), .nl_fl(), .nl_valid()
    );
    reg [1:0] en_s;                         // ENABLE into the pixel clock domain
    always @(posedge clk_pix) en_s <= {en_s[0], ctrl[1]};
    wire [23:0] rgb_o = en_s[1] ? rgb : 24'd0;
    ysd8005_tmds enc_b (.clk(clk_pix), .rst(rst_pix), .de(de), .c({vs, hs}), .d(rgb_o[7:0]),   .q(tmds_b));
    ysd8005_tmds enc_g (.clk(clk_pix), .rst(rst_pix), .de(de), .c(2'b00),    .d(rgb_o[15:8]),  .q(tmds_g));
    ysd8005_tmds enc_r (.clk(clk_pix), .rst(rst_pix), .de(de), .c(2'b00),    .d(rgb_o[23:16]), .q(tmds_r));
endmodule
