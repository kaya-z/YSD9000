// ============================================================
// YSD9000_poc  fpga/rtl/ysd8008_scan.v
// Version : 0.1.2
// Date    : 2026-11-30
// History :
//   0.1.2  2026-11-30  The surface of a frame (SHOW) is taken 5.5 us after the start of the frame, not at once: the register SHOW is changed in the CPU clock a little after the start of the
//                      frame (up to 1 us at 4 MHz), so the old surface was still shown in the frame in which FLIP went to 0 and a program that began to draw on the old surface at that moment
//                      (a clear is faster than the screen) destroyed the upper part of the picture that was being shown.
//   0.1.0  2026-11-28  Initial release: the picture of the YSD8008 GPU on the HDMI screen.  After hdmi_fb.v of the matenro system (MIT), with one 32 bit read for each word
//                      (the arbiter ysd_sdram_arb.v, master s) in place of its bursts.
//   0.1.1  2026-11-29  The line number y (pixel clock) is used in the SDRAM clock only when two samples in a row are equal (a bus sampled while it changes gave wrong
//                      lines on the board: black lines, noise at the edges).
// ============================================================
// The picture of the YSD8008 (docs/YSD8008.md): 320 x 240 pixels of 8 bits (an index into a palette of 256 colours) from the SDRAM, shown doubled on the 640 x 480 screen.
// The line of the next pair of screen lines is read (80 words of 4 pixels) while the pair before it is shown, into a line buffer of two halves.  The text screen (t_*, from
// ysd8005_video) goes through here, delayed by four clocks; with `on` the picture replaces the text; with `ov` too, the text is over it (where it is not black).
module ysd8008_scan (
    input  wire        clk,                 // the CPU clock: the palette is written in this domain
    input  wire        clk_ps,              // the SDRAM clock: the picture is read in this domain
    input  wire        rst_ps,
    input  wire        on,                  // (the CPU clock domain: synchronised here)
    input  wire        ov,
    input  wire        show,                // the surface that is shown (it changes only at the start of a frame: GPU_SHOW)
    input  wire        pal_we,
    input  wire [7:0]  pal_idx,
    input  wire [23:0] pal_rgb,
    // the SDRAM, master s of the arbiter
    output reg         s_req,
    output reg  [21:0] s_addr,
    input  wire        s_ack,
    input  wire [31:0] s_rdata,
    // the display (pixel clock)
    input  wire        clk_pix,
    input  wire        rst_pix,
    input  wire        t_de, t_hs, t_vs,
    input  wire [23:0] t_rgb,
    output reg         o_de, o_hs, o_vs,
    output reg  [23:0] o_rgb,
    output reg         frame_tog,           // toggles at the start of every frame (pixel clock domain)
    output reg         vbl                  // the vertical blanking (pixel clock domain)
);
    // ---------------------------------------------------------------- the position on the screen (pixel clock)
    reg [9:0] x;
    reg [8:0] y;
    reg       de_q, vs_q;
    always @(posedge clk_pix) begin
        de_q <= t_de; vs_q <= t_vs;
        x <= t_de ? x + 1'b1 : 10'd0;                    // the pixel of this clock (x of the first pixel is 0)
        if (vs_q && !t_vs) begin y <= 9'd0; frame_tog <= ~frame_tog; end   // vsync (active low) begins: the first line follows the vertical blanking
        else if (de_q && !t_de) y <= y + 1'b1;           // end of a line
        if (de_q && !t_de && y == 9'd479) vbl <= 1'b1;   // the last line is over
        else if (!de_q && t_de) vbl <= 1'b0;             // a line starts
        if (rst_pix) begin y <= 9'd0; frame_tog <= 1'b0; vbl <= 1'b0; end
    end

    // ---------------------------------------------------------------- palette (written in the CPU clock, read in the pixel clock)
    reg [23:0] pal [0:255];
    integer pi;
    initial for (pi = 0; pi < 256; pi = pi + 1)           // after the configuration: the byte is rrrgggbb (3-3-2)
        pal[pi] = {pi[7:5], pi[7:5], pi[7:6], pi[4:2], pi[4:2], pi[4:3], pi[1:0], pi[1:0], pi[1:0], pi[1:0]};
    always @(posedge clk) if (pal_we) pal[pal_idx] <= pal_rgb;
    reg [23:0] pq;
    reg [7:0]  pxa;

    // ---------------------------------------------------------------- the line buffer: 2 halves of 80 words
    reg [31:0] lbuf [0:255];
    reg        lb_we;
    reg [7:0]  lb_wa;
    reg [31:0] lb_wd;
    always @(posedge clk_ps) if (lb_we) lbuf[lb_wa] <= lb_wd;
    reg [31:0] lw;
    reg [1:0]  lane1;
    wire [7:0] ra = {y[1], x[9:3]};                      // the half (the parity of the picture line y >> 1) and the word 0 .. 79 (the second half starts at 128)
    always @(posedge clk_pix) begin
        lw    <= lbuf[ra];                               // stage 1
        lane1 <= x[2:1];
        pxa   <= lane1[1] ? (lane1[0] ? lw[31:24] : lw[23:16]) : (lane1[0] ? lw[15:8] : lw[7:0]);        // stage 2: the byte
        pq    <= pal[pxa];                               // stage 3: the palette
    end

    // the text pixels, delayed to the same stage (four clocks in all)
    reg        de1, hs1, vs1, de2, hs2, vs2, de3, hs3, vs3;
    reg [23:0] t1, t2, t3;
    reg [2:0]  gs;
    reg [1:0]  ovs;
    always @(posedge clk_pix) begin gs <= {gs[1:0], on}; ovs <= {ovs[0], ov}; end
    always @(posedge clk_pix) begin
        de1 <= t_de; hs1 <= t_hs; vs1 <= t_vs; t1 <= t_rgb;
        de2 <= de1;  hs2 <= hs1;  vs2 <= vs1;  t2 <= t1;
        de3 <= de2;  hs3 <= hs2;  vs3 <= vs2;  t3 <= t2;
        o_de <= de3; o_hs <= hs3; o_vs <= vs3;
        o_rgb <= gs[2] ? ((ovs[1] && t3 != 24'd0) ? t3 : pq) : t3;
    end

    // ---------------------------------------------------------------- the fetch of the lines (SDRAM clock)
    reg [2:0] on_s;
    reg [1:0] show_s;
    always @(posedge clk_ps) begin on_s <= {on_s[1:0], on}; show_s <= {show_s[0], show}; end
    // y comes from the pixel clock domain as a 9 bit bus: sampled while it changes, the bits may be seen at different times (0x0FF -> 0x100 can look like 0x1FF or 0x000),
    // which started a "new frame" and fetched the wrong lines (black lines, noise at the edges on the board).  A value is taken only when two samples in a row are equal
    // (y changes once per line, the settling time is much shorter than a clock of the SDRAM).
    reg [8:0] y1, y1d, y2, y3;                           // y2 is the stable value, y3 the one before
    always @(posedge clk_ps) begin
        y1 <= y; y1d <= y1;
        if (y1 == y1d) y2 <= y1d;
        y3 <= y2;
    end
    wire [8:0] yh   = {1'b0, y2[8:1]};                   // the picture line that is shown (0 .. 239; 240 in the blanking)
    wire [8:0] need = (yh + 9'd2 > 9'd240) ? 9'd240 : yh + 9'd2;
    reg [8:0]  got;                                      // the lines fetched in this frame
    reg [6:0]  wi;                                       // the word of the line
    reg [1:0]  st;
    reg [8:0]  fdly;                                     // the clocks until the surface of the frame is taken
    reg [21:0] base;
    localparam [1:0] F_IDLE = 2'd0, F_REQ = 2'd1, F_WAIT = 2'd2;
    wire [21:0] line_base = base + {5'd0, got, 8'd0} + {7'd0, got, 6'd0};         // got * 320 (= got * 256 + got * 64)
    always @(posedge clk_ps) begin
        lb_we <= 1'b0;
        if (rst_ps) begin st <= F_IDLE; s_req <= 1'b0; got <= 9'd240; fdly <= 9'd0; end
        else begin
            if (y2 < y3) begin got <= 9'd0; fdly <= 9'd400; end                                    // a new frame: the surface is taken 400 clocks later
            else if (fdly != 9'd0) begin
                fdly <= fdly - 9'd1;
                if (fdly == 9'd1) base <= show_s[1] ? 22'h350000 : 22'h300000;                       // (SHOW has been changed in the CPU clock by now)
            end
            case (st)
            F_IDLE: if (on_s[2] && fdly == 9'd0 && got < need && got < 9'd240) begin wi <= 7'd0; s_addr <= line_base; s_req <= 1'b1; st <= F_WAIT; end
            F_WAIT: if (s_ack) begin                     // a word of the line: into the line buffer
                lb_we <= 1'b1; lb_wa <= {got[0], wi}; lb_wd <= s_rdata; wi <= wi + 1'b1; s_req <= 1'b0;
                if (wi == 7'd79) begin got <= got + 1'b1; st <= F_IDLE; end
                else st <= F_REQ;
            end
            F_REQ: begin s_addr <= s_addr + 22'd4; s_req <= 1'b1; st <= F_WAIT; end    // (one clock with the request down: the other masters can come in)
            default: st <= F_IDLE;
            endcase
        end
    end
endmodule
