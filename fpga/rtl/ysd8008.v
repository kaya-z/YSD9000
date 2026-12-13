// ============================================================
// YSD9000_poc  fpga/rtl/ysd8008.v
// Version : 0.9.0
// Date    : 2026-12-08
// History :
//   0.9.0  2026-12-08  Parameter LCD (docs/YSD8009.md): 1 = the picture goes to the SPI panel (ysd8009_lcd.v, outside this module) instead of the HDMI screen (ysd8008_scan.v is not built): the module gives
//                      the panel its controls (lcd_on, lcd_show, the palette write) and takes frame_tog / vbl from it.  LCD = 0 (the default): unchanged.
//   0.8.1  2026-12-01  Smaller (the logic of the module 7,415 -> 7,066): the coverage of a TRIA pixel is added up over the four sub-rows by one calculator, four times (eight 24 bit
//                      compares and 212 registers less), the address of a row of the RAM source is 24 bits (was 32).  The same results.
//   0.8.0  2026-11-30  LINEA (docs/YSD8008.md 1.3): a line with anti-aliased edges (Wu, 16 levels): the minor coordinate by the quotient and the remainder of TRI, the level by five compares,
//                      two pixels for every step of the major axis; usable in the queue and in a list.  FEATURES = 511.  The state register is 7 bits.
//   0.7.0  2026-11-29  LIST (docs/YSD8008.md 1.1): the engine reads the commands of a list in the RAM (16 bytes each, four 32 bit reads) and runs them one after the other; FEATURES = 255.
//                      Shorter paths: the last pixel of a LINE (at_end) and the ends of the BLIT area (ihb, jhb) are registered a clock earlier (SDRAM clock Fmax 73.1 -> 80.2 MHz).
//   0.6.0  2026-11-29  The command queue (docs/YSD8008.md 1.0, QUEUE FD7A): the registers X0 .. are now shadow registers (s_*); a command writes their values into the registers the engine reads
//                      or, while the engine is busy (the queue on), into a queue of 4 (117 bits each); the engine starts the next one when it ends.  FEATURES = 127.
//   0.5.1  2026-11-29  Shorter paths (the SDRAM clock Fmax of the Tang Nano 20K 72.3 -> 83.1 MHz): the edge ends, the cmin / cmax update, the floor of the divisions, the first and last row, the
//                      flags of the TRIA pixel loop and the last word of a FILL row are registered a clock earlier.  The same results (p8008d hash 58972, p8008e hash 13098).
//   0.5.0  2026-11-29  TRIA (docs/YSD8008.md 0.6): a triangle with anti-aliased edges (4 sub-rows a row, 1/16 pixel, 16 levels: the pixels of the edges one by one as RAMP + level,
//                      the inside by words); the edge walk of TRI is shared (scaled by 16 and a division by dy).  Register RAMP (FD78); FEATURES = 63.
//   0.4.0  2026-11-29  TRI (docs/YSD8008.md 0.5): a filled triangle, the pixels whose centre is inside; exact integer edge walk (two divisions an edge, then a step a row), the rows
//                      filled by words.  Registers X2, Y2 (FD74, FD76); FEATURES = 31.
//   0.3.0  2026-11-29  BLIT and BLITK by words (docs/YSD8008.md 0.4): a row at a time, 4 destination pixels in one write (byte enables for the ends and the colour key), the source
//                      words are read once (the lower word is the previous upper one).  About 9 clocks a pixel instead of about 40; the same result.
//   0.2.0  2026-11-28  HSPAN, BLIT, BLITK (docs/YSD8008.md 0.3): a rectangle from a surface or from the RAM, as if it were all read first (the order of the rows and columns is chosen).
//   0.1.0  2026-11-28  Initial release (docs/YSD8008.md 0.1): PIXEL / LINE / FILL / CLS / PEEK / POKE, two surfaces, the palette, SHOW at the start of a frame.
// ============================================================
// YSD8008 GPU: registers FFD40-FFD7F (the CPU clock), the drawing engine and the picture read (the SDRAM clock, docs/YSD8008.md), the picture on the HDMI screen
// (ysd8008_scan.v).  A command is passed to the engine with a toggle; the parameters are written while the engine is idle and are not changed while BUSY, so the engine
// reads them a few clocks after the toggle (a multicycle path).  The result of PEEK and the end of a command come back with a toggle.
module ysd8008 #(
    parameter LCD = 1'b0                // 1: the picture is sent to the SPI panel (ysd8009_lcd.v): the picture read of ysd8008_scan.v is not built
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        rd,
    input  wire        wr,
    input  wire [5:0]  a,
    input  wire [7:0]  wdata,
    output reg  [7:0]  rdata,
    // the SDRAM side
    input  wire        clk_ps,
    input  wire        rst_ps,              // active high
    output reg         g_req,
    output reg         g_we,
    output reg  [21:0] g_addr,
    output reg  [31:0] g_din,
    output reg  [3:0]  g_be,
    input  wire        g_ack,
    input  wire [31:0] g_rdata,
    output wire        s_req,
    output wire [21:0] s_addr,
    input  wire        s_ack,
    input  wire [31:0] s_rdata,
    // the screen
    input  wire        clk_pix,
    input  wire        rst_pix,
    input  wire        t_de, t_hs, t_vs,
    input  wire [23:0] t_rgb,
    output wire        o_de, o_hs, o_vs,
    output wire [23:0] o_rgb,
    // the SPI panel (LCD = 1): the controls to ysd8009_lcd.v (CPU clock) and its frame timing
    output wire        lcd_on,
    output wire        lcd_show,
    output wire        lcd_pal_we,
    output wire [7:0]  lcd_pal_idx,
    output wire [23:0] lcd_pal_rgb,
    input  wire        lcd_frame_tog,
    input  wire        lcd_vbl
);
    localparam [7:0] C_PIXEL = 8'd1, C_LINE = 8'd2, C_FILL = 8'd3, C_CLS = 8'd4, C_PEEK = 8'd5, C_POKE = 8'd6, C_HSPAN = 8'd7, C_BLIT = 8'd8, C_BLITK = 8'd9, C_TRI = 8'd10, C_TRIA = 8'd11, C_LIST = 8'd12, C_LINEA = 8'd13;
    // ================================================================ registers (the CPU clock)
    reg        running, done, err, aborting, flip, s_draw, show, show_next;
    reg [1:0]  mode;
    reg [7:0]  cmd_l, cmd_x, s_color, pidx, palr, palg, pdata;
    reg [1:0]  palcnt;
    reg [15:0] s_x0, s_y0, s_x1, s_y1, s_x2, s_y2, fcnt;
    reg [7:0]  s_ramp;
    reg [1:0]  s_src;
    reg [15:0] s_bsx, s_bsy, s_bw, s_bh, s_spitch;
    reg [19:0] s_sad;
    reg [16:0] waddr;
    reg        go_tog, abort_tog;
    // the registers the engine reads (they change only when a command is launched, so they are stable while it runs): the values of the registers X0 .. at the command
    reg [15:0] x0, y0, x1, y1, x2, y2;
    reg [7:0]  color, ramp;
    reg        draw;
    // BLIT and BLITK need an idle GPU (their parameters are not queued): the engine reads the registers themselves, which are not written while it runs
    wire [1:0]  src = s_src;
    wire [15:0] bsx = s_bsx, bsy = s_bsy, bw = s_bw, bh = s_bh, spitch = s_spitch;
    wire [19:0] sad = s_sad;
    // the command queue (QUEUE, FD7A): the commands that wait while the engine is busy, with the values of the registers
    localparam QW = 117;
    reg        qen;
    reg [1:0]  q_wp, q_rp;
    reg [2:0]  q_cnt;
    reg [QW-1:0] q_mem [0:3];
    wire [QW-1:0] q_in   = {cmd_in, s_draw, s_color, s_ramp, s_x0, s_y0, s_x1, s_y1, s_x2, s_y2};
    wire [QW-1:0] q_head = q_mem[q_rp];
    wire        busy_o = running || q_cnt != 3'd0;
    wire       pal_we = wr && a[5:1] == 5'h0C && !a[0] && palcnt == 2'd2;      // the third write to PDAT (FD58)
    // from the engine and the screen
    reg [2:0]  dn_s, ab_s;
    reg [2:0]  fr_s;
    reg [1:0]  vb_s;
    wire       done_tog_e, abort_ack_e, frame_tog_p, vbl_p;
    wire [7:0] pdata_e;
    always @(posedge clk) begin dn_s <= {dn_s[1:0], done_tog_e}; ab_s <= {ab_s[1:0], abort_ack_e}; fr_s <= {fr_s[1:0], frame_tog_p}; vb_s <= {vb_s[0], vbl_p}; end
    wire dn_ev = dn_s[2] ^ dn_s[1], ab_ev = ab_s[2] ^ ab_s[1], fr_ev = fr_s[2] ^ fr_s[1];
    wire cmd_ok = wdata >= C_PIXEL && wdata <= C_LINEA && !((wdata == C_BLIT || wdata == C_BLITK) && s_src == 2'd3);
    wire [3:0] cmd_in = wdata[3:0];
    wire       cmd_wr  = wr && a[5:1] == 5'h00 && !a[0];
    wire       cmd_pq  = wdata == C_PEEK || wdata == C_POKE || wdata == C_BLIT || wdata == C_BLITK || wdata == C_LIST;     // these need an idle GPU: they are not queued
    wire       can_go  = !running && q_cnt == 3'd0;                                // the engine is idle and nothing waits: the command starts at once
    wire       do_push = cmd_wr && cmd_ok && !can_go && qen && !cmd_pq && q_cnt != 3'd4;
    wire       do_pop  = !running && q_cnt != 3'd0;                                // a queued command starts
    wire       par_ok  = !running || qen;                                          // the registers can be written (for the next command) while the engine runs
    wire hi = a[0];
    always @(posedge clk) begin
        if (!rst_n) begin
            x0 <= 16'd0; y0 <= 16'd0; x1 <= 16'd0; y1 <= 16'd0; x2 <= 16'd0; y2 <= 16'd0; color <= 8'd0; ramp <= 8'd0; draw <= 1'b0;
            running <= 1'b0; qen <= 1'b0; q_wp <= 2'd0; q_rp <= 2'd0; q_cnt <= 3'd0; go_tog <= 1'b0; done <= 1'b0; err <= 1'b0; aborting <= 1'b0; flip <= 1'b0; s_draw <= 1'b0; show <= 1'b0; show_next <= 1'b0; mode <= 2'd0;
            cmd_l <= 8'd0; cmd_x <= 8'd0; s_color <= 8'd0; pidx <= 8'd0; palcnt <= 2'd0; pdata <= 8'd0;
            s_x0 <= 16'd0; s_y0 <= 16'd0; s_x1 <= 16'd0; s_y1 <= 16'd0; s_x2 <= 16'd0; s_y2 <= 16'd0; s_ramp <= 8'd0; waddr <= 17'd0; s_src <= 2'd0; s_bsx <= 16'd0; s_bsy <= 16'd0; s_bw <= 16'd0; s_bh <= 16'd0; s_sad <= 20'd0; s_spitch <= 16'd0; fcnt <= 16'd0; go_tog <= 1'b0; abort_tog <= 1'b0;
        end else begin
            if (fr_ev) begin
                fcnt <= fcnt + 16'd1;
                if (flip) begin show <= show_next; flip <= 1'b0; end
            end
            if (dn_ev && running && !aborting) begin             // the engine has finished
                running <= 1'b0; done <= 1'b1;
                if (cmd_x == C_PEEK) pdata <= pdata_e;
                if (cmd_x == C_PEEK || cmd_x == C_POKE) waddr <= waddr + 17'd1;
            end
            if (ab_ev && aborting) begin running <= 1'b0; aborting <= 1'b0; end
            if (wr) case ({a[5:1], 1'b0})
            6'h00: if (!hi) begin
                cmd_l <= wdata;
                if (can_go && cmd_ok) begin                                  // the engine is idle: the command starts with the values of the registers
                    x0 <= s_x0; y0 <= s_y0; x1 <= s_x1; y1 <= s_y1; x2 <= s_x2; y2 <= s_y2; color <= s_color; ramp <= s_ramp; draw <= s_draw;
                    running <= 1'b1; cmd_x <= wdata; go_tog <= ~go_tog;
                end else if (do_push) begin q_mem[q_wp] <= q_in; q_wp <= q_wp + 2'd1; end     // the engine is busy (the queue is on): the command waits
                else begin err <= 1'b1; done <= 1'b1; end                                      // busy without the queue, the queue is full, PEEK / POKE while busy, not a command
            end
            6'h02: if (!hi) begin if (wdata[1]) done <= 1'b0; if (wdata[2]) err <= 1'b0; end
            6'h04: if (!hi && wdata[0] && running && !aborting) begin aborting <= 1'b1; abort_tog <= ~abort_tog; q_wp <= 2'd0; q_rp <= 2'd0; q_cnt <= 3'd0; end      // (the queue is emptied)
            6'h06: if (!hi) mode <= wdata[1:0];
            6'h08: if (!hi && par_ok) s_draw <= wdata[0];
            6'h0A: if (!hi) begin show_next <= wdata[0]; flip <= 1'b1; end
            6'h0C: if (par_ok) s_x0 <= hi ? {wdata, s_x0[7:0]} : {s_x0[15:8], wdata};
            6'h0E: if (par_ok) s_y0 <= hi ? {wdata, s_y0[7:0]} : {s_y0[15:8], wdata};
            6'h10: if (par_ok) s_x1 <= hi ? {wdata, s_x1[7:0]} : {s_x1[15:8], wdata};
            6'h12: if (par_ok) s_y1 <= hi ? {wdata, s_y1[7:0]} : {s_y1[15:8], wdata};
            6'h14: if (par_ok && !hi) s_color <= wdata;
            6'h16: if (!hi) begin pidx <= wdata; palcnt <= 2'd0; end
            6'h18: if (!hi) begin
                if (palcnt == 2'd0) begin palr <= wdata; palcnt <= 2'd1; end
                else if (palcnt == 2'd1) begin palg <= wdata; palcnt <= 2'd2; end
                else begin pidx <= pidx + 8'd1; palcnt <= 2'd0; end
            end
            6'h1A: if (!running) waddr[15:0] <= hi ? {wdata, waddr[7:0]} : {waddr[15:8], wdata};
            6'h1C: if (!running && !hi) waddr[16] <= wdata[0];
            6'h1E: if (!running && !hi) pdata <= wdata;
            6'h24: if (!running && !hi) s_src <= wdata[1:0];
            6'h26: if (!running) s_bsx <= hi ? {wdata, s_bsx[7:0]} : {s_bsx[15:8], wdata};
            6'h28: if (!running) s_bsy <= hi ? {wdata, s_bsy[7:0]} : {s_bsy[15:8], wdata};
            6'h2A: if (!running) s_bw <= hi ? {wdata, s_bw[7:0]} : {s_bw[15:8], wdata};
            6'h2C: if (!running) s_bh <= hi ? {wdata, s_bh[7:0]} : {s_bh[15:8], wdata};
            6'h2E: if (!running) s_sad[15:0] <= hi ? {wdata, s_sad[7:0]} : {s_sad[15:8], wdata};
            6'h30: if (!running && !hi) s_sad[19:16] <= wdata[3:0];
            6'h32: if (!running) s_spitch <= hi ? {wdata, s_spitch[7:0]} : {s_spitch[15:8], wdata};
            6'h34: if (par_ok) s_x2 <= hi ? {wdata, s_x2[7:0]} : {s_x2[15:8], wdata};
            6'h36: if (par_ok) s_y2 <= hi ? {wdata, s_y2[7:0]} : {s_y2[15:8], wdata};
            6'h38: if (par_ok && !hi) s_ramp <= wdata;
            6'h3A: if (!hi && can_go) qen <= wdata[0];                                   // the queue can be switched only while the GPU is idle
            default: ;
            endcase
            // a queued command starts when the engine is idle: the first entry goes into the registers the engine reads
            if (do_pop) begin
                {cmd_x[3:0], draw, color, ramp, x0, y0, x1, y1, x2, y2} <= q_head;
                cmd_x[7:4] <= 4'd0; running <= 1'b1; go_tog <= ~go_tog; q_rp <= q_rp + 2'd1;
            end
            if (do_push != do_pop) q_cnt <= do_push ? q_cnt + 3'd1 : q_cnt - 3'd1;
        end
    end
    // the read side: the strobe does nothing here (no register has a side effect on read)
    reg [15:0] w;
    always @* begin
        case ({a[5:1], 1'b0})
        6'h00: w = {8'd0, cmd_l};
        6'h02: w = {11'd0, flip, vb_s[1], err, done, busy_o};
        6'h06: w = {14'd0, mode};
        6'h08: w = {15'd0, s_draw};
        6'h0A: w = {15'd0, flip ? show_next : show};
        6'h0C: w = s_x0;
        6'h0E: w = s_y0;
        6'h10: w = s_x1;
        6'h12: w = s_y1;
        6'h14: w = {8'd0, s_color};
        6'h16: w = {8'd0, pidx};
        6'h1A: w = running ? 16'd0 : waddr[15:0];
        6'h1C: w = running ? 16'd0 : {15'd0, waddr[16]};
        6'h1E: w = running ? 16'd0 : {8'd0, pdata};
        6'h22: w = fcnt;
        6'h24: w = {14'd0, s_src};
        6'h26: w = s_bsx;
        6'h28: w = s_bsy;
        6'h2A: w = s_bw;
        6'h2C: w = s_bh;
        6'h2E: w = s_sad[15:0];
        6'h30: w = {12'd0, s_sad[19:16]};
        6'h32: w = s_spitch;
        6'h34: w = s_x2;
        6'h36: w = s_y2;
        6'h38: w = {8'd0, s_ramp};
        6'h3A: w = {3'd0, q_cnt == 3'd4, 1'b0, q_cnt, 7'd0, qen};
        6'h3C: w = 16'd511;
        6'h3E: w = 16'h8008;
        default: w = 16'd0;
        endcase
        rdata = hi ? w[15:8] : w[7:0];
    end

    // ================================================================ the engine (the SDRAM clock)
    reg [2:0] go_s, ab_e;
    always @(posedge clk_ps) begin go_s <= {go_s[1:0], go_tog}; ab_e <= {ab_e[1:0], abort_tog}; end
    wire go_ev = go_s[2] ^ go_s[1], ab_ev_e = ab_e[2] ^ ab_e[1];
    reg        done_tog, abort_ack, abort_pend;
    assign done_tog_e = done_tog;
    assign abort_ack_e = abort_ack;
    reg [7:0]  pdata_r;
    assign pdata_e = pdata_r;
    localparam [6:0] E_IDLE = 5'd0, E_LINIT = 5'd1, E_PLOT = 5'd2, E_ADDR = 5'd3, E_ADDR2 = 5'd4, E_WAIT = 5'd5, E_STEP = 5'd6, E_FINIT = 5'd7, E_FWORD = 5'd8,
                     E_CADDR = 5'd9, E_WIN = 5'd10, E_DONE = 5'd11, E_ABORT = 5'd12, E_FINIT2 = 5'd13,
                     B_INIT = 5'd14, B_INIT2 = 5'd15, B_SKIP = 5'd16, W_ROW = 5'd17, W_ROW2 = 5'd18, W_ROW3 = 5'd19, W_ROW4 = 5'd20, W_RD1 = 5'd21, W_RDB = 5'd22, W_CMP = 5'd23,
                     W_WR = 5'd24, W_NEXT = 5'd25,
                     T_I0 = 6'd26, T_S0 = 6'd27, T_S1 = 6'd28, T_S1B = 6'd29, T_DIV = 6'd30, T_DIVF = 6'd31, T_SNEXT = 6'd32, T_R0 = 6'd33, T_R1 = 6'd34, T_R2 = 6'd35, T_NROW = 6'd36, T_I1 = 6'd37, T_R1B = 6'd38, T_R1C = 6'd39, T_A2 = 6'd40, T_A3 = 6'd41, T_A4 = 6'd42, T_A5 = 6'd43, T_P0 = 6'd44, T_P1 = 6'd45, T_P2 = 6'd46, T_P3 = 6'd47,
                     T_P4 = 6'd48, T_PNEXT = 6'd49, T_PFILLED = 6'd50,
                     T_S0B = 6'd51, T_DIVF2 = 6'd52, T_I0B = 6'd53, T_P0B = 6'd54, T_P1A = 6'd55, L_RD = 6'd56, L_GO = 6'd57, B_INITA = 6'd58,
                     LA_I0 = 7'd59, LA_I1 = 7'd60, LA_I2 = 7'd61, LA_I3 = 7'd62, LA_I4 = 7'd63, LA_L0 = 7'd64, LA_L1 = 7'd65, LA_PA = 7'd66, LA_PB = 7'd67, LA_PX = 7'd68,
                     LA_S1 = 7'd69, LA_S2 = 7'd70, LA_PT = 7'd71, T_P1X = 7'd72;
    reg [6:0]  st;
    reg [7:0]  cmd_e, c_e;
    reg        draw_e;
    reg signed [19:0] x, y, xe, ye, err_e, dx, dy, xa, xb, ya, yb;
    reg        sx, sy;                                   // the step is +1 when 1
    reg [14:0] cnt;
    reg [16:0] wa_e;
    reg [21:0] yy;
    // BLIT: a row at a time, a word (4 pixels) of the destination at a time (docs/YSD8008.md, section 4.6)
    reg [1:0]  src_e;
    reg signed [19:0] sx_e, sy_e, ilo, ihi, jlo, jhi, cj, py, dyy, rlo, rhi, xa_r, xb_r;
    reg [15:0] bw_e, bh_e, pit_e;
    reg [19:0] sad_e;
    reg [23:0] rowa;                                     // the address of a row of the RAM source (below 16 M)
    reg [15:0] skipc;
    reg        same, revx, revy, rowv, wfirst;
    reg [1:0]  wph, kr;                                  // wph: 0 = the read of the lower source word, 1 = the upper one, 2 = the write
    reg [21:0] yys, yyd, kk, drow;
    reg [7:0]  mcur, mlast;                              // the word of the row (x >> 2)
    reg [31:0] wlo, whi;                                 // the two source words that cover the destination word
    // TRI (docs/YSD8008.md, section 4.7): the pixels whose centre is inside.  Each edge (from its upper end to the lower one) crosses the row y at
    // c = xa + ceil((dx (2k + 1) - dy) / (2 dy)), k = y - ya; q = c is stepped from row to row by (sq, sr) with the remainder r (exact integers; two divisions a edge at the start)
    reg        tri_f, aa_f;
    reg [7:0]  tri_c, ramp_e;
    reg signed [23:0] al0, al1, al2, al3, ar0, ar1, ar2, ar3, minL, maxL, minR, maxR;
    reg signed [19:0] xcur, pxend, xs_r, xe_r, xil, xih;
    reg        subok, inter, f_end, f_in, fend_w;
    // LIST: the commands of a list in the RAM (16 bytes each), read by the engine one after the other
    reg        list_f, at_end;
    // LINEA: a line with anti-aliased edges (Wu): the major axis is walked from the smaller end; the minor coordinate is stepped by a quotient and a remainder (the division of TRI)
    reg        la_f, la_ph, la_xmaj, la_pt;
    reg signed [19:0] la_dx, la_dy, la_m0, la_m1, la_o0, la_o1, la_dm;
    reg [17:0] la_D, la_r, la_sr;
    reg [16:0] la_k;
    reg signed [23:0] la_q, la_sq;
    reg [18:0] la_rn;
    reg [21:0] la_s;
    reg [2:0]  la_b;
    reg [4:0]  la_lt;
    wire [21:0] la_dsh = {4'd0, la_D} << la_b;
    wire [4:0]  la_a  = 5'd16 - la_lt;
    wire        la_wrap = la_rn >= {1'b0, la_D};
    reg signed [19:0] ihb, jhb;
    reg [15:0] lcnt;
    reg [21:0] lad;
    reg [1:0]  lidx;
    reg [31:0] rw0, rw1, rw2, rw3;
    reg signed [19:0] pxb;
    reg signed [23:0] xp0, xp1;
    reg [1:0]  si;
    reg signed [23:0] pq_lo, pq_hi;                      // the part of the pixel that one sub-row covers
    reg [6:0]  ps;                                       // the sum over the four sub-rows (0 .. 64)
    reg [4:0]  lvl;
    reg [1:0]  ei;
    reg signed [19:0] vxs0, vxs1, vxs2, vys0, vys1, vys2;
    reg signed [19:0] e_ya0, e_ya1, e_ya2, e_yb0, e_yb1, e_yb2;
    reg signed [23:0] e_q0, e_q1, e_q2, e_sq0, e_sq1, e_sq2;
    reg [17:0] e_r0, e_r1, e_r2, e_sr0, e_sr1, e_sr2, e_d0, e_d1, e_d2;
    reg signed [19:0] ta_x, ta_y, tb_x, tb_y, dxv, dyv, yrow, yend;
    reg signed [23:0] cmin, cmax;
    reg [1:0]  cnt_a;
    reg        dvph, dv_neg;
    reg [17:0] dv_n, dv_d, dv_q, dv_rem;
    reg [4:0]  dv_cnt;
    reg signed [19:0] va_x, va_y, vb_x, vb_y, ymx_r;
    reg signed [23:0] dq_r, lcq;
    reg [17:0] dr_r;
    // the vertices and the edge (ei)
    reg signed [19:0] ax_w, ay_w, bx_w, by_w;
    always @* begin
        case (ei)
        2'd0: begin ax_w = vxs0; ay_w = vys0; bx_w = vxs1; by_w = vys1; end
        2'd1: begin ax_w = vxs1; ay_w = vys1; bx_w = vxs2; by_w = vys2; end
        default: begin ax_w = vxs2; ay_w = vys2; bx_w = vxs0; by_w = vys0; end
        endcase
    end
    wire signed [19:0] ymin_w = (vys0 < vys1) ? ((vys0 < vys2) ? vys0 : vys2) : ((vys1 < vys2) ? vys1 : vys2);
    wire signed [19:0] ymax_w = (vys0 > vys1) ? ((vys0 > vys2) ? vys0 : vys2) : ((vys1 > vys2) ? vys1 : vys2);
    wire signed [19:0] yend_w = (ymax_w - 20'sd1 > 20'sd239) ? 20'sd239 : ymax_w - 20'sd1;
    // the division (restoring, 18 bits) and its floor result for a signed numerator
    wire [18:0] dv_t = {dv_rem, dv_n[17]};
    wire signed [21:0] dxe = {{2{dxv[19]}}, dxv}, dye = {{2{dyv[19]}}, dyv};
    wire signed [21:0] n1w = aa_f ? (dxe <<< 1) : (dxe + dye - 22'sd1);          // the numerators of the two divisions of an edge (TRI: dx + dy - 1 and 2 dx, TRIA: 2 dx and 4 dx)
    wire signed [21:0] n2w = aa_f ? (dxe <<< 2) : (dxe <<< 1);
    wire signed [23:0] dq_s = dv_neg ? ((dv_rem != 18'd0) ? ~{6'b000000, dv_q} : -{6'b000000, dv_q}) : {6'b000000, dv_q};
    wire signed [23:0] qbase = aa_f ? $signed({ta_x, 4'b0000}) : $signed({{4{ta_x[19]}}, ta_x});
    wire [17:0]        dr_s = (dv_neg && dv_rem != 18'd0) ? dv_d - dv_rem : dv_rem;
    // the edge (ei) in the row loop
    reg signed [19:0] cya, cyb;
    reg signed [23:0] cq, csq;
    reg [17:0] cr, csr, cd;
    always @* begin
        case (ei)
        2'd0: begin cya = e_ya0; cyb = e_yb0; cq = e_q0; csq = e_sq0; cr = e_r0; csr = e_sr0; cd = e_d0; end
        2'd1: begin cya = e_ya1; cyb = e_yb1; cq = e_q1; csq = e_sq1; cr = e_r1; csr = e_sr1; cd = e_d1; end
        default: begin cya = e_ya2; cyb = e_yb2; cq = e_q2; csq = e_sq2; cr = e_r2; csr = e_sr2; cd = e_d2; end
        endcase
    end
    wire        c_act  = (cya <= yrow) && (yrow < cyb);
    // the step of an edge in three clocks (the adders, then the compare, then the write): the long path of one clock is cut
    reg signed [23:0] lq2;
    reg [18:0] lrn;
    reg [17:0] ld, lrs;
    reg        lact, lwrap;
    // TRIA
    reg signed [23:0] sl_w, sr_w;
    always @* begin
        case (si) 2'd0: begin sl_w = al0; sr_w = ar0; end 2'd1: begin sl_w = al1; sr_w = ar1; end 2'd2: begin sl_w = al2; sr_w = ar2; end default: begin sl_w = al3; sr_w = ar3; end endcase
    end
    wire signed [23:0] xpix = {xcur, 4'b0000};
    wire signed [23:0] c_l  = (cmin < 0) ? 24'sd0 : cmin;
    wire signed [23:0] c_r  = (cmax - 24'sd1 > 24'sd319) ? 24'sd319 : cmax - 24'sd1;
    wire signed [19:0] ihi_a = $signed({4'd0, bw_e}) - 20'sd1, ihi_b = 20'sd319 - x;
    wire signed [19:0] jhi_a = $signed({4'd0, bh_e}) - 20'sd1, jhi_b = 20'sd239 - y;
    wire signed [24:0] ram_hi = 25'sh00AFFFF - $signed({1'b0, rowa});          // the last pixel of the row below 0xB0000 (negative: none)
    wire        rx_n   = same && (y == sy_e) && (x > sx_e);
    wire        ry_n   = same && (y > sy_e);
    reg [3:0]  be_w;
    wire [21:0] sbase = src_e[0] ? 22'h350000 : 22'h300000;
    wire [21:0] kc    = {kk[21:2], 2'b00};
    wire [21:0] a_adr = kc + {12'd0, mcur, 2'b00};
    wire [63:0] funnel = {whi, wlo} >> {kr, 3'b000};
    wire [31:0] outw   = (kr == 2'd0) ? wlo : funnel[31:0];
    wire signed [19:0] pos0 = {10'd0, mcur, 2'b00};
    reg [1:0]  xend_lo;
    reg signed [19:0] xend;
    wire [21:0] base = draw_e ? 22'h350000 : 22'h300000;
    wire inr = (x >= 0) && (x <= 319) && (y >= 0) && (y <= 239);
    wire signed [19:0] e2 = err_e <<< 1;
    wire signed [19:0] xor3 = {x[19:2], 2'b11};          // the last pixel of the word of x
    always @(posedge clk_ps) begin
        if (rst_ps) begin
            st <= E_IDLE; g_req <= 1'b0; g_we <= 1'b0; done_tog <= 1'b0; abort_ack <= 1'b0; abort_pend <= 1'b0; pdata_r <= 8'd0;
            g_addr <= 22'd0; g_din <= 32'd0; g_be <= 4'd0;
        end else begin
            if (ab_ev_e) abort_pend <= 1'b1;
            case (st)
            E_IDLE: begin
                if (abort_pend || ab_ev_e) st <= E_ABORT;
                else if (go_ev) begin
                    cmd_e <= cmd_x; la_f <= (cmd_x == C_LINEA); list_f <= (cmd_x == C_LIST); lcnt <= bw; lad <= {sad[19:2], 2'b00}; lidx <= 2'd0; tri_f <= (cmd_x == C_TRI || cmd_x == C_TRIA); aa_f <= (cmd_x == C_TRIA); tri_c <= color; ramp_e <= ramp; c_e <= color; draw_e <= draw;
                    vxs0 <= {{4{x0[15]}}, x0}; vys0 <= {{4{y0[15]}}, y0}; vxs1 <= {{4{x1[15]}}, x1}; vys1 <= {{4{y1[15]}}, y1}; vxs2 <= {{4{x2[15]}}, x2}; vys2 <= {{4{y2[15]}}, y2};
                    src_e <= src; sx_e <= {{4{bsx[15]}}, bsx}; sy_e <= {{4{bsy[15]}}, bsy}; bw_e <= bw; bh_e <= bh; sad_e <= sad; pit_e <= spitch;
                    x <= {{4{x0[15]}}, x0}; y <= {{4{y0[15]}}, y0}; xe <= {{4{x1[15]}}, x1}; ye <= {{4{y1[15]}}, y1}; wa_e <= waddr; cnt <= 15'd0;
                    case (cmd_x)
                    C_PIXEL: st <= E_PLOT;
                    C_LINE:  st <= E_LINIT;
                    C_FILL:  st <= E_FINIT;
                    C_HSPAN: begin cmd_e <= C_FILL; ye <= {{4{y0[15]}}, y0}; st <= E_FINIT; end
                    C_BLIT, C_BLITK: st <= B_INIT;
                    C_TRI, C_TRIA: st <= T_I0;
                    C_LIST:  st <= (bw == 16'd0) ? E_DONE : L_RD;
                    C_LINEA: st <= LA_I0;
                    C_CLS:   st <= E_CADDR;
                    default: st <= E_WIN;
                    endcase
                end
            end
            E_LINIT: begin
                dx <= (xe > x) ? xe - x : x - xe; sx <= x < xe;
                dy <= (ye > y) ? y - ye : ye - y; sy <= y < ye;          // dy = -|ye - y|
                err_e <= ((xe > x) ? xe - x : x - xe) + ((ye > y) ? y - ye : ye - y);
                st <= E_PLOT;
            end
            E_PLOT: begin                                  // plot the pixel (x, y) if it is on the picture
                at_end <= (x == xe && y == ye);                  // (the last pixel of the line: used by E_STEP one clock later)
                if (inr) st <= E_ADDR; else st <= la_f ? LA_PX : ((cmd_e == C_LINE) ? E_STEP : E_DONE);
            end
            E_ADDR: begin                                  // yy = y * 320 (= y * 256 + y * 64)
                yy <= {y[13:0], 8'd0} + {y[15:0], 6'd0};
                be_w <= (cmd_e == C_FILL) ? (4'hF << x[1:0]) & (4'hF >> (3 - xend[1:0])) : (4'h1 << x[1:0]);
                st <= E_ADDR2;
            end
            E_ADDR2: begin
                g_addr <= base + yy + {13'd0, x[8:2], 2'b00};
                g_din <= {4{c_e}}; g_be <= be_w; g_we <= 1'b1; g_req <= 1'b1; st <= E_WAIT;
            end
            E_WAIT: if (g_ack) begin
                g_req <= 1'b0; g_we <= 1'b0;
                if (cmd_e == C_PEEK) begin
                    pdata_r <= g_rdata >> {wa_e[1:0], 3'b000};
                    st <= abort_pend ? E_ABORT : E_DONE;
                end else if (abort_pend) st <= E_ABORT;
                else case (cmd_e)
                C_LINE: st <= E_STEP;
                C_LIST: begin                                      // a word of a record of the list
                    case (lidx) 2'd0: rw0 <= g_rdata; 2'd1: rw1 <= g_rdata; 2'd2: rw2 <= g_rdata; default: rw3 <= g_rdata; endcase
                    if (lidx == 2'd3) st <= L_GO; else begin lidx <= lidx + 2'd1; st <= L_RD; end
                end
                C_PIXEL: st <= tri_f ? T_PNEXT : (la_f ? LA_PX : E_DONE);
                C_FILL: begin
                    if (fend_w) begin
                        if (y >= yb) st <= tri_f ? (aa_f ? T_PFILLED : T_NROW) : E_DONE;
                        else begin y <= y + 20'sd1; x <= xa; st <= E_FWORD; end
                    end else begin x <= xend + 20'sd1; st <= E_FWORD; end
                end
                C_CLS: begin
                    if (cnt == 15'd19199) st <= E_DONE;
                    else begin cnt <= cnt + 15'd1; st <= E_CADDR; end
                end
                C_BLIT, C_BLITK: begin
                    case (wph)
                    2'd0: begin wlo <= g_rdata; st <= (wfirst && kr != 2'd0) ? W_RDB : W_CMP; end
                    2'd1: begin whi <= g_rdata; st <= W_CMP; end
                    default: st <= W_NEXT;
                    endcase
                end
                default: st <= E_DONE;
                endcase
            end
            E_STEP: begin                                  // the next pixel of the line
                if (at_end) st <= E_DONE;
                else begin
                    if (e2 >= dy && e2 <= dx) err_e <= err_e + dy + dx;
                    else if (e2 >= dy) err_e <= err_e + dy;
                    else if (e2 <= dx) err_e <= err_e + dx;
                    if (e2 >= dy) x <= sx ? x + 20'sd1 : x - 20'sd1;
                    if (e2 <= dx) y <= sy ? y + 20'sd1 : y - 20'sd1;
                    st <= abort_pend ? E_ABORT : E_PLOT;
                end
            end
            E_FINIT: begin                                 // the corners in order, clipped to the picture
                xa <= (x < xe) ? x : xe; xb <= (x < xe) ? xe : x; ya <= (y < ye) ? y : ye; yb <= (y < ye) ? ye : y;
                st <= E_FINIT2;
            end
            E_FINIT2: begin
                xa <= (xa < 0) ? 20'sd0 : xa; ya <= (ya < 0) ? 20'sd0 : ya;
                xb <= (xb > 319) ? 20'sd319 : xb; yb <= (yb > 239) ? 20'sd239 : yb;
                x <= (xa < 0) ? 20'sd0 : xa; y <= (ya < 0) ? 20'sd0 : ya;
                st <= E_FWORD;
            end
            E_FWORD: begin                                 // (the first of FINIT2 and the next ones: the empty rectangle ends here)
                if (xa > xb || ya > yb) st <= E_DONE;
                else begin xend <= (xor3 < xb) ? xor3 : xb; fend_w <= !(xor3 < xb); st <= E_ADDR; end
            end
            E_CADDR: begin
                g_addr <= base + {cnt, 2'b00}; g_din <= {4{c_e}}; g_be <= 4'hF; g_we <= 1'b1; g_req <= 1'b1; st <= E_WAIT;
            end
            E_WIN: begin                                   // PEEK / POKE at waddr (a byte of the surface)
                if (wa_e >= 17'd76800) begin pdata_r <= 8'd0; st <= E_DONE; end
                else begin
                    g_addr <= base + {5'd0, wa_e}; g_we <= (cmd_e == C_POKE); g_req <= 1'b1;
                    g_din <= {4{pdata}}; g_be <= 4'h1 << wa_e[1:0];
                    st <= E_WAIT;
                end
            end
            // ---- BLIT: the rows and columns that are on the picture, in the order that keeps the source whole when it overlaps the destination
            B_INIT: begin
                ilo <= (x < 0) ? -x : 20'sd0;  ihb <= ihi_b;
                jlo <= (y < 0) ? -y : 20'sd0;  jhb <= jhi_b;
                same <= (src_e < 2'd2) && (src_e[0] == draw_e);
                st <= B_INITA;
            end
            B_INITA: begin
                ihi <= (ihi_a < ihb) ? ihi_a : ihb;
                jhi <= (jhi_a < jhb) ? jhi_a : jhb;
                st <= B_INIT2;
            end
            B_INIT2: begin
                if (ilo > ihi || jlo > jhi) st <= E_DONE;
                else begin
                    revx <= rx_n; revy <= ry_n; cj <= ry_n ? jhi : jlo;
                    rowa <= {4'd0, sad_e}; skipc <= jlo[15:0];
                    st <= (src_e == 2'd2 && jlo > 0) ? B_SKIP : W_ROW;
                end
            end
            B_SKIP: begin                                  // the RAM source: the address of the first row on the picture
                rowa <= rowa + {8'd0, pit_e}; skipc <= skipc - 16'd1;
                if (skipc == 16'd1) st <= W_ROW;
            end
            // a row: the source row and the part of it that is on both pictures (rlo .. rhi, in the pixels of the row), then the words
            W_ROW: begin
                py <= sy_e + cj; dyy <= y + cj; st <= W_ROW2;
            end
            W_ROW2: begin
                yys <= {py[13:0], 8'd0} + {py[15:0], 6'd0}; yyd <= {dyy[13:0], 8'd0} + {dyy[15:0], 6'd0};
                rowv <= (src_e == 2'd2) ? 1'b1 : (py >= 0 && py <= 239);
                if (src_e == 2'd2) begin
                    rlo <= ilo;
                    rhi <= (ram_hi < 0) ? -20'sd1 : ((ram_hi[19:0] < ihi) ? ram_hi[19:0] : ihi);
                end else begin
                    rlo <= (ilo > -sx_e) ? ilo : -sx_e;
                    rhi <= (ihi < 20'sd319 - sx_e) ? ihi : 20'sd319 - sx_e;
                end
                st <= W_ROW3;
            end
            W_ROW3: begin
                if (!rowv || rlo > rhi) st <= W_NEXT;       // nothing of this row is copied
                else begin
                    xa_r <= x + rlo; xb_r <= x + rhi;
                    kk   <= ((src_e == 2'd2) ? rowa[21:0] : (sbase + yys + {{2{sx_e[19]}}, sx_e})) - {{2{x[19]}}, x};
                    drow <= base + yyd;
                    st <= W_ROW4;
                end
            end
            W_ROW4: begin
                kr <= kk[1:0]; wfirst <= 1'b1;
                mcur <= revx ? xb_r[9:2] : xa_r[9:2]; mlast <= revx ? xa_r[9:2] : xb_r[9:2];
                st <= W_RD1;
            end
            // the source words of the destination word: the lower one is the previous upper one (forward) or the next lower one (backward): one read for each word
            W_RD1: begin
                if (!wfirst && kr != 2'd0) begin if (revx) whi <= wlo; else wlo <= whi; end
                if (wfirst || kr == 2'd0 || revx) begin g_addr <= a_adr; wph <= 2'd0; end
                else begin g_addr <= a_adr + 22'd4; wph <= 2'd1; end
                g_we <= 1'b0; g_req <= 1'b1; st <= E_WAIT;
            end
            W_RDB: begin g_addr <= a_adr + 22'd4; wph <= 2'd1; g_we <= 1'b0; g_req <= 1'b1; st <= E_WAIT; end
            W_CMP: begin
                g_din <= outw;
                g_be  <= {(pos0 + 20'sd3 >= xa_r) && (pos0 + 20'sd3 <= xb_r) && !(cmd_e == C_BLITK && outw[31:24] == c_e),
                          (pos0 + 20'sd2 >= xa_r) && (pos0 + 20'sd2 <= xb_r) && !(cmd_e == C_BLITK && outw[23:16] == c_e),
                          (pos0 + 20'sd1 >= xa_r) && (pos0 + 20'sd1 <= xb_r) && !(cmd_e == C_BLITK && outw[15:8]  == c_e),
                          (pos0          >= xa_r) && (pos0          <= xb_r) && !(cmd_e == C_BLITK && outw[7:0]   == c_e)};
                st <= W_WR;
            end
            W_WR: begin
                if (g_be == 4'h0) st <= W_NEXT;
                else begin g_addr <= drow + {12'd0, mcur, 2'b00}; g_we <= 1'b1; g_req <= 1'b1; wph <= 2'd2; st <= E_WAIT; end
            end
            W_NEXT: begin
                wfirst <= 1'b0;
                if (abort_pend) st <= E_ABORT;
                else if (rowv && rlo <= rhi && mcur != mlast) begin
                    mcur <= revx ? mcur - 8'd1 : mcur + 8'd1; st <= W_RD1;
                end else begin                             // the row is over (or was empty)
                    if (revy ? (cj <= jlo) : (cj >= jhi)) st <= E_DONE;
                    else begin cj <= revy ? cj - 20'sd1 : cj + 20'sd1; rowa <= rowa + {8'd0, pit_e}; st <= W_ROW; end
                end
            end
            // ---- LIST: a record (16 bytes: cmd | draw << 8, X0, Y0, X1, Y1, X2, Y2, COLOR | RAMP << 8) is read in four words, then it runs as the command it names
            L_RD: begin
                if (lad > 22'h0AFFF0 && lidx == 2'd0) begin lcnt <= 16'd1; st <= E_DONE; end            // the record does not fit in the RAM: the list ends
                else begin g_addr <= lad + {18'd0, lidx, 2'b00}; g_we <= 1'b0; g_req <= 1'b1; st <= E_WAIT; end
            end
            L_GO: begin
                if (rw0[7:0] == 8'd0) begin lcnt <= 16'd1; st <= E_DONE; end                              // the end mark
                else if (rw0[7:0] > C_LINEA || rw0[7:0] == C_LIST || rw0[7:0] == C_PEEK || rw0[7:0] == C_POKE || rw0[7:0] == C_BLIT || rw0[7:0] == C_BLITK) st <= E_DONE;   // not for a list: skipped
                else begin
                    draw_e <= rw0[8];
                    x <= {{4{rw0[31]}}, rw0[31:16]}; y <= {{4{rw1[15]}}, rw1[15:0]};
                    xe <= {{4{rw1[31]}}, rw1[31:16]}; ye <= (rw0[7:0] == C_HSPAN) ? {{4{rw1[15]}}, rw1[15:0]} : {{4{rw2[15]}}, rw2[15:0]};
                    vxs0 <= {{4{rw0[31]}}, rw0[31:16]}; vys0 <= {{4{rw1[15]}}, rw1[15:0]}; vxs1 <= {{4{rw1[31]}}, rw1[31:16]}; vys1 <= {{4{rw2[15]}}, rw2[15:0]};
                    vxs2 <= {{4{rw2[31]}}, rw2[31:16]}; vys2 <= {{4{rw3[15]}}, rw3[15:0]};
                    c_e <= rw3[23:16]; tri_c <= rw3[23:16]; ramp_e <= rw3[31:24]; cnt <= 15'd0;
                    tri_f <= (rw0[7:0] == C_TRI || rw0[7:0] == C_TRIA); aa_f <= (rw0[7:0] == C_TRIA); la_f <= (rw0[7:0] == C_LINEA);
                    cmd_e <= (rw0[7:0] == C_HSPAN) ? C_FILL : rw0[7:0];
                    case (rw0[7:0])
                    C_PIXEL: st <= E_PLOT;
                    C_LINE: st <= E_LINIT;
                    C_FILL, C_HSPAN: st <= E_FINIT;
                    C_CLS: st <= E_CADDR;
                    C_LINEA: st <= LA_I0;
                    default: st <= T_I0;
                    endcase
                end
            end
            // ---- LINEA
            LA_I0: begin la_dx <= xe - x; la_dy <= ye - y; st <= LA_I1; end
            LA_I1: begin
                la_xmaj <= (la_dx[19] ? -la_dx : la_dx) >= (la_dy[19] ? -la_dy : la_dy);
                la_pt <= (la_dx == 20'sd0 && la_dy == 20'sd0);
                st <= LA_I2;
            end
            LA_I2: begin                                   // the major coordinate grows from m0 to m1, the minor one goes from o0 to o1
                if (la_xmaj ? (x > xe) : (y > ye)) begin
                    la_m0 <= la_xmaj ? xe : ye; la_m1 <= la_xmaj ? x : y; la_o0 <= la_xmaj ? ye : xe; la_o1 <= la_xmaj ? y : x;
                end else begin
                    la_m0 <= la_xmaj ? x : y; la_m1 <= la_xmaj ? xe : ye; la_o0 <= la_xmaj ? y : x; la_o1 <= la_xmaj ? ye : xe;
                end
                st <= LA_I3;
            end
            LA_I3: begin la_D <= (la_m1 - la_m0); la_dm <= la_o1 - la_o0; st <= la_pt ? LA_PT : LA_I4; end
            LA_I4: begin                                   // dm / D (floor), by the divider of TRI
                dv_neg <= la_dm < 20'sd0; dv_n <= la_dm[19] ? -la_dm[17:0] : la_dm[17:0]; dv_d <= la_D; dv_rem <= 18'd0; dv_q <= 18'd0; dv_cnt <= 5'd0; dvph <= 1'b0;
                st <= T_DIV;
            end
            LA_L0: begin la_s <= {la_r, 4'b0000} + {5'd0, la_D[17:1]}; la_b <= 3'd4; la_lt <= 5'd0; st <= LA_L1; end         // 16 r + D / 2
            LA_L1: begin                                   // lt = floor((16 r + D / 2) / D): five compares
                if (la_s >= la_dsh) begin la_s <= la_s - la_dsh; la_lt[la_b] <= 1'b1; end
                if (la_b == 3'd0) st <= LA_PA; else la_b <= la_b - 3'd1;
            end
            LA_PA: begin                                   // the first pixel: covered by 16 - lt
                la_ph <= 1'b0;
                if (la_a == 5'd0) st <= LA_PX;
                else begin
                    if (la_xmaj) begin x <= la_m0 + {3'd0, la_k}; y <= la_q[19:0]; end else begin x <= la_q[19:0]; y <= la_m0 + {3'd0, la_k}; end
                    c_e <= (la_a == 5'd16) ? tri_c : ramp_e + {4'd0, la_a[3:0]}; cmd_e <= C_PIXEL; st <= E_PLOT;
                end
            end
            LA_PX: begin if (!la_ph) begin la_ph <= 1'b1; st <= LA_PB; end else st <= LA_S1; end
            LA_PB: begin                                   // the second pixel: covered by lt
                if (la_lt == 5'd0) st <= LA_S1;
                else begin
                    if (la_xmaj) begin x <= la_m0 + {3'd0, la_k}; y <= la_q[19:0] + 20'sd1; end else begin x <= la_q[19:0] + 20'sd1; y <= la_m0 + {3'd0, la_k}; end
                    c_e <= (la_lt == 5'd16) ? tri_c : ramp_e + {4'd0, la_lt[3:0]}; cmd_e <= C_PIXEL; st <= E_PLOT;
                end
            end
            LA_S1: begin
                if (abort_pend) st <= E_ABORT;
                else if ({1'b0, la_k} == {2'b00, la_D[17:0]} || la_pt) st <= E_DONE;
                else begin la_rn <= {1'b0, la_r} + {1'b0, la_sr}; st <= LA_S2; end
            end
            LA_S2: begin
                la_r <= la_wrap ? la_rn[17:0] - la_D : la_rn[17:0]; la_q <= la_q + la_sq + (la_wrap ? 24'sd1 : 24'sd0); la_k <= la_k + 17'd1;
                st <= LA_L0;
            end
            LA_PT: begin c_e <= tri_c; cmd_e <= C_PIXEL; la_ph <= 1'b1; st <= E_PLOT; end                  // a point: one pixel
            // ---- TRI
            T_I0: begin                                    // the rows: from the top vertex to the bottom one or the row 239 (the rows above the picture are only stepped)
                yrow <= ymin_w; ymx_r <= ymax_w; ei <= 2'd0;
                st <= T_I0B;
            end
            T_I0B: begin yend <= (ymx_r - 20'sd1 > 20'sd239) ? 20'sd239 : ymx_r - 20'sd1; st <= T_I1; end
            T_I1: st <= (yend < 20'sd0 || yrow > yend) ? E_DONE : T_S0;
            T_S0: begin                                    // the two ends of the edge ei
                va_x <= ax_w; va_y <= ay_w; vb_x <= bx_w; vb_y <= by_w;
                st <= T_S0B;
            end
            T_S0B: begin                                   // from the upper end to the lower one
                if (va_y > vb_y) begin ta_x <= vb_x; ta_y <= vb_y; tb_x <= va_x; tb_y <= va_y; end
                else begin ta_x <= va_x; ta_y <= va_y; tb_x <= vb_x; tb_y <= vb_y; end
                st <= T_S1;
            end
            T_S1: begin
                dxv <= tb_x - ta_x; dyv <= tb_y - ta_y;
                case (ei) 2'd0: begin e_ya0 <= ta_y; e_yb0 <= tb_y; end 2'd1: begin e_ya1 <= ta_y; e_yb1 <= tb_y; end default: begin e_ya2 <= ta_y; e_yb2 <= tb_y; end endcase
                st <= T_S1B;
            end
            T_S1B: begin                                   // a flat edge is never used; the first division: floor((dx + dy - 1) / (2 dy)) and its remainder
                if (dyv == 20'sd0) st <= T_SNEXT;
                else begin
                    dv_neg <= n1w < 22'sd0;
                    dv_n   <= (n1w < 22'sd0) ? -n1w : n1w;
                    dv_d   <= aa_f ? dyv[17:0] : {dyv[16:0], 1'b0}; dv_rem <= 18'd0; dv_q <= 18'd0; dv_cnt <= 5'd0; dvph <= 1'b0;
                    st <= T_DIV;
                end
            end
            T_DIV: begin
                if (dv_cnt == 5'd18) st <= T_DIVF;
                else begin
                    if (dv_t >= {1'b0, dv_d}) begin dv_rem <= dv_t[17:0] - dv_d; dv_q <= {dv_q[16:0], 1'b1}; end
                    else begin dv_rem <= dv_t[17:0]; dv_q <= {dv_q[16:0], 1'b0}; end
                    dv_n <= {dv_n[16:0], 1'b0}; dv_cnt <= dv_cnt + 5'd1;
                end
            end
            T_DIVF: begin dq_r <= dq_s; dr_r <= dr_s; st <= T_DIVF2; end          // (the floor of the signed quotient, then the stores: two clocks)
            T_DIVF2: begin
                if (la_f) begin la_sq <= dq_r; la_sr <= dr_r; la_q <= {{4{la_o0[19]}}, la_o0}; la_r <= 18'd0; la_k <= 17'd0; st <= LA_L0; end
                else if (!dvph) begin                           // c at the first row: xa + floor(...), the remainder; then the second division: 2 dx / (2 dy) (the step)
                    case (ei)
                    2'd0: begin e_q0 <= qbase + dq_r; e_r0 <= dr_r; end
                    2'd1: begin e_q1 <= qbase + dq_r; e_r1 <= dr_r; end
                    default: begin e_q2 <= qbase + dq_r; e_r2 <= dr_r; end
                    endcase
                    dv_neg <= dxv < 20'sd0; dv_n <= (n2w < 22'sd0) ? -n2w : n2w;
                    dv_rem <= 18'd0; dv_q <= 18'd0; dv_cnt <= 5'd0; dvph <= 1'b1;
                    st <= T_DIV;
                end else begin
                    case (ei)
                    2'd0: begin e_sq0 <= dq_r; e_sr0 <= dr_r; e_d0 <= dv_d; end
                    2'd1: begin e_sq1 <= dq_r; e_sr1 <= dr_r; e_d1 <= dv_d; end
                    default: begin e_sq2 <= dq_r; e_sr2 <= dr_r; e_d2 <= dv_d; end
                    endcase
                    st <= T_SNEXT;
                end
            end
            T_SNEXT: begin
                if (ei == 2'd2) st <= T_R0;
                else begin ei <= ei + 2'd1; st <= T_S0; end
            end
            T_R0: begin ei <= 2'd0; cnt_a <= 2'd0; si <= 2'd0; subok <= 1'b1; st <= T_R1; end
            T_R1: begin                                    // the edge ei in the row yrow: its c (and the sums of the step)
                lact <= c_act; lcq <= cq; lq2 <= cq + csq; lrn <= {1'b0, cr} + {1'b0, csr}; ld <= cd;
                st <= T_R1B;
            end
            T_R1B: begin                                   // the remainder wraps?
                lwrap <= lrn >= {1'b0, ld}; lrs <= lrn[17:0] - ld;
                if (lact) begin
                    cmin <= (cnt_a == 2'd0 || lcq < cmin) ? lcq : cmin;
                    cmax <= (cnt_a == 2'd0 || lcq > cmax) ? lcq : cmax;
                    cnt_a <= cnt_a + 2'd1;
                end
                st <= T_R1C;
            end
            T_R1C: begin                                   // the edge one row on
                if (lact) begin
                    case (ei)
                    2'd0: begin e_q0 <= lq2 + (lwrap ? 24'sd1 : 24'sd0); e_r0 <= lwrap ? lrs : lrn[17:0]; end
                    2'd1: begin e_q1 <= lq2 + (lwrap ? 24'sd1 : 24'sd0); e_r1 <= lwrap ? lrs : lrn[17:0]; end
                    default: begin e_q2 <= lq2 + (lwrap ? 24'sd1 : 24'sd0); e_r2 <= lwrap ? lrs : lrn[17:0]; end
                    endcase
                end
                if (ei == 2'd2) st <= aa_f ? T_A2 : T_R2; else begin ei <= ei + 2'd1; st <= T_R1; end
            end
            T_R2: begin                                    // the row: from c_min to c_max - 1, clipped
                if (abort_pend) st <= E_ABORT;
                else if (cnt_a == 2'd2 && yrow >= 20'sd0 && c_l <= c_r) begin
                    cmd_e <= C_FILL; xa <= c_l; xb <= c_r; ya <= yrow; yb <= yrow; x <= c_l; y <= yrow;
                    st <= E_FWORD;
                end else st <= T_NROW;
            end
            T_NROW: begin
                if (yrow >= yend) st <= E_DONE;
                else begin yrow <= yrow + 20'sd1; st <= T_R0; end
            end
            // ---- TRIA: the four sub-rows of a row (L, R of each), then the pixels of the row: the inside by words, the pixels near the edges one by one
            T_A2: begin                                    // the sub-row si: the smaller and the larger crossing
                case (si) 2'd0: begin al0 <= cmin; ar0 <= cmax; end 2'd1: begin al1 <= cmin; ar1 <= cmax; end 2'd2: begin al2 <= cmin; ar2 <= cmax; end default: begin al3 <= cmin; ar3 <= cmax; end endcase
                if (cnt_a != 2'd2) subok <= 1'b0;
                if (si == 2'd3) begin si <= 2'd0; st <= T_A3; end
                else begin si <= si + 2'd1; ei <= 2'd0; cnt_a <= 2'd0; st <= T_R1; end
            end
            T_A3: begin                                    // the smallest and the largest L and R of the four sub-rows
                if (si == 2'd0) begin minL <= al0; maxL <= al0; minR <= ar0; maxR <= ar0; end
                else begin
                    minL <= (sl_w < minL) ? sl_w : minL; maxL <= (sl_w > maxL) ? sl_w : maxL;
                    minR <= (sr_w < minR) ? sr_w : minR; maxR <= (sr_w > maxR) ? sr_w : maxR;
                end
                if (si == 2'd3) begin si <= 2'd0; st <= T_A4; end else si <= si + 2'd1;
            end
            T_A4: begin
                xs_r <= minL >>> 4; xe_r <= (maxR - 24'sd1) >>> 4; xil <= (maxL + 24'sd15) >>> 4; xih <= (minR >>> 4) - 24'sd1;
                st <= T_A5;
            end
            T_A5: begin
                xcur <= (xs_r < 0) ? 20'sd0 : xs_r; pxend <= (xe_r > 20'sd319) ? 20'sd319 : xe_r; inter <= (xil <= xih);
                st <= (!subok || yrow < 20'sd0) ? T_NROW : T_P0;
            end
            T_P0: begin                                    // the flags of the pixel xcur (the compares of one clock apart from the decision)
                f_end <= xcur > pxend; f_in <= inter && xcur >= xil && xcur <= xih; pxb <= (xih < pxend) ? xih : pxend;
                st <= T_P0B;
            end
            T_P0B: begin
                if (abort_pend) st <= E_ABORT;
                else if (f_end) st <= T_NROW;
                else if (f_in) begin                       // inside: all four sub-rows cover the whole pixel, up to xih
                    cmd_e <= C_FILL; xa <= xcur; xb <= pxb; ya <= yrow; yb <= yrow; x <= xcur; y <= yrow; c_e <= tri_c;
                    st <= E_FWORD;
                end else st <= T_P1A;
            end
            T_P1A: begin xp0 <= {xcur, 4'b0000}; xp1 <= {xcur, 4'b0000} + 24'sd16; st <= T_P1; end
            T_P1: begin ps <= 7'd0; si <= 2'd0; st <= T_P1X; end                  // the part of the pixel (16 x .. 16 x + 16) that each sub-row covers, one after the other
            T_P1X: begin
                pq_lo <= (sl_w > xp0) ? sl_w : xp0; pq_hi <= (sr_w < xp1) ? sr_w : xp1;                 // the sub-row si: from the larger of L and 16 x to the smaller of R and 16 x + 16
                st <= T_P2;
            end
            T_P2: begin
                ps <= ps + ((pq_hi > pq_lo) ? {2'b00, pq_hi[4:0] - pq_lo[4:0]} : 7'd0);
                if (si == 2'd3) st <= T_P3; else begin si <= si + 2'd1; st <= T_P1X; end
            end
            T_P3: begin lvl <= (ps + 7'd2) >> 2; st <= T_P4; end
            T_P4: begin                                    // level 0: nothing; 16: COLOR; 1 .. 15: RAMP + level
                if (lvl == 5'd0) st <= T_PNEXT;
                else begin
                    x <= xcur; y <= yrow; c_e <= (lvl >= 5'd16) ? tri_c : ramp_e + {4'd0, lvl[3:0]}; cmd_e <= C_PIXEL;
                    st <= E_ADDR;
                end
            end
            T_PNEXT: begin xcur <= xcur + 20'sd1; st <= T_P0; end
            T_PFILLED: begin xcur <= xb + 20'sd1; st <= T_P0; end
            E_DONE: begin
                if (list_f && lcnt > 16'd1) begin lcnt <= lcnt - 16'd1; lad <= lad + 22'd16; lidx <= 2'd0; cmd_e <= C_LIST; tri_f <= 1'b0; aa_f <= 1'b0; la_f <= 1'b0; st <= L_RD; end       // the next record of the list
                else begin list_f <= 1'b0; la_f <= 1'b0; done_tog <= ~done_tog; st <= E_IDLE; end
            end
            E_ABORT: begin abort_ack <= ~abort_ack; abort_pend <= 1'b0; list_f <= 1'b0; la_f <= 1'b0; st <= E_IDLE; end
            default: st <= E_IDLE;
            endcase
        end
    end

    // ================================================================ the picture
    assign lcd_on      = mode[0];
    assign lcd_show    = show;
    assign lcd_pal_we  = pal_we;
    assign lcd_pal_idx = pidx;
    assign lcd_pal_rgb = {palr, palg, wdata};
    generate if (LCD) begin : glcd
        assign frame_tog_p = lcd_frame_tog;
        assign vbl_p       = lcd_vbl;
        assign s_req = 1'b0; assign s_addr = 22'd0;                // (the panel has its own SDRAM master)
        assign o_de = 1'b0; assign o_hs = 1'b0; assign o_vs = 1'b0; assign o_rgb = 24'd0;
    end else begin : gscan
        ysd8008_scan scan (
            .clk(clk), .clk_ps(clk_ps), .rst_ps(rst_ps), .on(mode[0]), .ov(mode[1]), .show(show),
            .pal_we(pal_we), .pal_idx(pidx), .pal_rgb({palr, palg, wdata}),
            .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata),
            .clk_pix(clk_pix), .rst_pix(rst_pix), .t_de(t_de), .t_hs(t_hs), .t_vs(t_vs), .t_rgb(t_rgb),
            .o_de(o_de), .o_hs(o_hs), .o_vs(o_vs), .o_rgb(o_rgb), .frame_tog(frame_tog_p), .vbl(vbl_p));
    end endgenerate
endmodule
