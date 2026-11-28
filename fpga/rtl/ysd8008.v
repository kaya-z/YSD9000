// ============================================================
// YSD9000_poc  fpga/rtl/ysd8008.v
// Version : 0.3.0
// Date    : 2026-11-29
// History :
//   0.3.0  2026-11-29  BLIT and BLITK by words (docs/YSD8008.md 0.4): a row at a time, 4 destination pixels in one write (byte enables for the ends and the colour key), the source
//                      words are read once (the lower word is the previous upper one).  About 9 clocks a pixel instead of about 40; the same result.
//   0.2.0  2026-11-28  HSPAN, BLIT, BLITK (docs/YSD8008.md 0.3): a rectangle from a surface or from the RAM, as if it were all read first (the order of the rows and columns is chosen).
//   0.1.0  2026-11-28  Initial release (docs/YSD8008.md 0.1): PIXEL / LINE / FILL / CLS / PEEK / POKE, two surfaces, the palette, SHOW at the start of a frame.
// ============================================================
// YSD8008 GPU: registers FFD40-FFD7F (the CPU clock), the drawing engine and the picture read (the SDRAM clock, docs/YSD8008.md), the picture on the HDMI screen
// (ysd8008_scan.v).  A command is passed to the engine with a toggle; the parameters are written while the engine is idle and are not changed while BUSY, so the engine
// reads them a few clocks after the toggle (a multicycle path).  The result of PEEK and the end of a command come back with a toggle.
module ysd8008 (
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
    output wire [23:0] o_rgb
);
    localparam [7:0] C_PIXEL = 8'd1, C_LINE = 8'd2, C_FILL = 8'd3, C_CLS = 8'd4, C_PEEK = 8'd5, C_POKE = 8'd6, C_HSPAN = 8'd7, C_BLIT = 8'd8, C_BLITK = 8'd9;
    // ================================================================ registers (the CPU clock)
    reg        running, done, err, aborting, flip, draw, show, show_next;
    reg [1:0]  mode;
    reg [7:0]  cmd_l, cmd_x, color, pidx, palr, palg, pdata;
    reg [1:0]  palcnt;
    reg [15:0] x0, y0, x1, y1, fcnt;
    reg [1:0]  src;
    reg [15:0] bsx, bsy, bw, bh, spitch;
    reg [18:0] sad;
    reg [16:0] waddr;
    reg        go_tog, abort_tog;
    wire       pal_we = wr && a[5:1] == 5'h0C && !a[0] && palcnt == 2'd2;      // the third write to PDAT (FD58)
    // from the engine and the screen
    reg [2:0]  dn_s, ab_s;
    reg [2:0]  fr_s;
    reg [1:0]  vb_s;
    wire       done_tog_e, abort_ack_e, frame_tog_p, vbl_p;
    wire [7:0] pdata_e;
    always @(posedge clk) begin dn_s <= {dn_s[1:0], done_tog_e}; ab_s <= {ab_s[1:0], abort_ack_e}; fr_s <= {fr_s[1:0], frame_tog_p}; vb_s <= {vb_s[0], vbl_p}; end
    wire dn_ev = dn_s[2] ^ dn_s[1], ab_ev = ab_s[2] ^ ab_s[1], fr_ev = fr_s[2] ^ fr_s[1];
    wire cmd_ok = wdata >= C_PIXEL && wdata <= C_BLITK && !(wdata >= C_BLIT && src == 2'd3);
    wire hi = a[0];
    always @(posedge clk) begin
        if (!rst_n) begin
            running <= 1'b0; done <= 1'b0; err <= 1'b0; aborting <= 1'b0; flip <= 1'b0; draw <= 1'b0; show <= 1'b0; show_next <= 1'b0; mode <= 2'd0;
            cmd_l <= 8'd0; cmd_x <= 8'd0; color <= 8'd0; pidx <= 8'd0; palcnt <= 2'd0; pdata <= 8'd0;
            x0 <= 16'd0; y0 <= 16'd0; x1 <= 16'd0; y1 <= 16'd0; waddr <= 17'd0; src <= 2'd0; bsx <= 16'd0; bsy <= 16'd0; bw <= 16'd0; bh <= 16'd0; sad <= 19'd0; spitch <= 16'd0; fcnt <= 16'd0; go_tog <= 1'b0; abort_tog <= 1'b0;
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
                if (running) begin err <= 1'b1; done <= 1'b1; end
                else if (cmd_ok) begin running <= 1'b1; cmd_x <= wdata; go_tog <= ~go_tog; end
                else begin err <= 1'b1; done <= 1'b1; end
            end
            6'h02: if (!hi) begin if (wdata[1]) done <= 1'b0; if (wdata[2]) err <= 1'b0; end
            6'h04: if (!hi && wdata[0] && running && !aborting) begin aborting <= 1'b1; abort_tog <= ~abort_tog; end
            6'h06: if (!hi) mode <= wdata[1:0];
            6'h08: if (!hi && !running) draw <= wdata[0];
            6'h0A: if (!hi) begin show_next <= wdata[0]; flip <= 1'b1; end
            6'h0C: if (!running) x0 <= hi ? {wdata, x0[7:0]} : {x0[15:8], wdata};
            6'h0E: if (!running) y0 <= hi ? {wdata, y0[7:0]} : {y0[15:8], wdata};
            6'h10: if (!running) x1 <= hi ? {wdata, x1[7:0]} : {x1[15:8], wdata};
            6'h12: if (!running) y1 <= hi ? {wdata, y1[7:0]} : {y1[15:8], wdata};
            6'h14: if (!running && !hi) color <= wdata;
            6'h16: if (!hi) begin pidx <= wdata; palcnt <= 2'd0; end
            6'h18: if (!hi) begin
                if (palcnt == 2'd0) begin palr <= wdata; palcnt <= 2'd1; end
                else if (palcnt == 2'd1) begin palg <= wdata; palcnt <= 2'd2; end
                else begin pidx <= pidx + 8'd1; palcnt <= 2'd0; end
            end
            6'h1A: if (!running) waddr[15:0] <= hi ? {wdata, waddr[7:0]} : {waddr[15:8], wdata};
            6'h1C: if (!running && !hi) waddr[16] <= wdata[0];
            6'h1E: if (!running && !hi) pdata <= wdata;
            6'h24: if (!running && !hi) src <= wdata[1:0];
            6'h26: if (!running) bsx <= hi ? {wdata, bsx[7:0]} : {bsx[15:8], wdata};
            6'h28: if (!running) bsy <= hi ? {wdata, bsy[7:0]} : {bsy[15:8], wdata};
            6'h2A: if (!running) bw <= hi ? {wdata, bw[7:0]} : {bw[15:8], wdata};
            6'h2C: if (!running) bh <= hi ? {wdata, bh[7:0]} : {bh[15:8], wdata};
            6'h2E: if (!running) sad[15:0] <= hi ? {wdata, sad[7:0]} : {sad[15:8], wdata};
            6'h30: if (!running && !hi) sad[18:16] <= wdata[2:0];
            6'h32: if (!running) spitch <= hi ? {wdata, spitch[7:0]} : {spitch[15:8], wdata};
            default: ;
            endcase
        end
    end
    // the read side: the strobe does nothing here (no register has a side effect on read)
    reg [15:0] w;
    always @* begin
        case ({a[5:1], 1'b0})
        6'h00: w = {8'd0, cmd_l};
        6'h02: w = {11'd0, flip, vb_s[1], err, done, running};
        6'h06: w = {14'd0, mode};
        6'h08: w = {15'd0, draw};
        6'h0A: w = {15'd0, flip ? show_next : show};
        6'h0C: w = x0;
        6'h0E: w = y0;
        6'h10: w = x1;
        6'h12: w = y1;
        6'h14: w = {8'd0, color};
        6'h16: w = {8'd0, pidx};
        6'h1A: w = running ? 16'd0 : waddr[15:0];
        6'h1C: w = running ? 16'd0 : {15'd0, waddr[16]};
        6'h1E: w = running ? 16'd0 : {8'd0, pdata};
        6'h22: w = fcnt;
        6'h24: w = {14'd0, src};
        6'h26: w = bsx;
        6'h28: w = bsy;
        6'h2A: w = bw;
        6'h2C: w = bh;
        6'h2E: w = sad[15:0];
        6'h30: w = {13'd0, sad[18:16]};
        6'h32: w = spitch;
        6'h3C: w = 16'd15;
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
    localparam [4:0] E_IDLE = 5'd0, E_LINIT = 5'd1, E_PLOT = 5'd2, E_ADDR = 5'd3, E_ADDR2 = 5'd4, E_WAIT = 5'd5, E_STEP = 5'd6, E_FINIT = 5'd7, E_FWORD = 5'd8,
                     E_CADDR = 5'd9, E_WIN = 5'd10, E_DONE = 5'd11, E_ABORT = 5'd12, E_FINIT2 = 5'd13,
                     B_INIT = 5'd14, B_INIT2 = 5'd15, B_SKIP = 5'd16, W_ROW = 5'd17, W_ROW2 = 5'd18, W_ROW3 = 5'd19, W_ROW4 = 5'd20, W_RD1 = 5'd21, W_RDB = 5'd22, W_CMP = 5'd23,
                     W_WR = 5'd24, W_NEXT = 5'd25;
    reg [4:0]  st;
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
    reg [18:0] sad_e;
    reg [31:0] rowa;
    reg [15:0] skipc;
    reg        same, revx, revy, rowv, wfirst;
    reg [1:0]  wph, kr;                                  // wph: 0 = the read of the lower source word, 1 = the upper one, 2 = the write
    reg [21:0] yys, yyd, kk, drow;
    reg [7:0]  mcur, mlast;                              // the word of the row (x >> 2)
    reg [31:0] wlo, whi;                                 // the two source words that cover the destination word
    wire signed [19:0] ihi_a = $signed({4'd0, bw_e}) - 20'sd1, ihi_b = 20'sd319 - x;
    wire signed [19:0] jhi_a = $signed({4'd0, bh_e}) - 20'sd1, jhi_b = 20'sd239 - y;
    wire signed [31:0] ram_hi = 32'sh0007FFFF - $signed(rowa);          // the last pixel of the row below 0x80000 (negative: none)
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
                    cmd_e <= cmd_x; c_e <= color; draw_e <= draw;
                    src_e <= src; sx_e <= {{4{bsx[15]}}, bsx}; sy_e <= {{4{bsy[15]}}, bsy}; bw_e <= bw; bh_e <= bh; sad_e <= sad; pit_e <= spitch;
                    x <= {{4{x0[15]}}, x0}; y <= {{4{y0[15]}}, y0}; xe <= {{4{x1[15]}}, x1}; ye <= {{4{y1[15]}}, y1}; wa_e <= waddr; cnt <= 15'd0;
                    case (cmd_x)
                    C_PIXEL: st <= E_PLOT;
                    C_LINE:  st <= E_LINIT;
                    C_FILL:  st <= E_FINIT;
                    C_HSPAN: begin cmd_e <= C_FILL; ye <= {{4{y0[15]}}, y0}; st <= E_FINIT; end
                    C_BLIT, C_BLITK: st <= B_INIT;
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
                if (inr) st <= E_ADDR; else st <= (cmd_e == C_LINE) ? E_STEP : E_DONE;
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
                C_FILL: begin
                    if (xend >= xb) begin
                        if (y >= yb) st <= E_DONE;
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
                if (x == xe && y == ye) st <= E_DONE;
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
                else begin xend <= (xor3 < xb) ? xor3 : xb; st <= E_ADDR; end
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
                ilo <= (x < 0) ? -x : 20'sd0;  ihi <= (ihi_a < ihi_b) ? ihi_a : ihi_b;
                jlo <= (y < 0) ? -y : 20'sd0;  jhi <= (jhi_a < jhi_b) ? jhi_a : jhi_b;
                same <= (src_e < 2'd2) && (src_e[0] == draw_e);
                st <= B_INIT2;
            end
            B_INIT2: begin
                if (ilo > ihi || jlo > jhi) st <= E_DONE;
                else begin
                    revx <= rx_n; revy <= ry_n; cj <= ry_n ? jhi : jlo;
                    rowa <= {13'd0, sad_e}; skipc <= jlo[15:0];
                    st <= (src_e == 2'd2 && jlo > 0) ? B_SKIP : W_ROW;
                end
            end
            B_SKIP: begin                                  // the RAM source: the address of the first row on the picture
                rowa <= rowa + {16'd0, pit_e}; skipc <= skipc - 16'd1;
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
                    else begin cj <= revy ? cj - 20'sd1 : cj + 20'sd1; rowa <= rowa + {16'd0, pit_e}; st <= W_ROW; end
                end
            end
            E_DONE: begin done_tog <= ~done_tog; st <= E_IDLE; end
            E_ABORT: begin abort_ack <= ~abort_ack; abort_pend <= 1'b0; st <= E_IDLE; end
            default: st <= E_IDLE;
            endcase
        end
    end

    // ================================================================ the picture
    ysd8008_scan scan (
        .clk(clk), .clk_ps(clk_ps), .rst_ps(rst_ps), .on(mode[0]), .ov(mode[1]), .show(show),
        .pal_we(pal_we), .pal_idx(pidx), .pal_rgb({palr, palg, wdata}),
        .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata),
        .clk_pix(clk_pix), .rst_pix(rst_pix), .t_de(t_de), .t_hs(t_hs), .t_vs(t_vs), .t_rgb(t_rgb),
        .o_de(o_de), .o_hs(o_hs), .o_vs(o_vs), .o_rgb(o_rgb), .frame_tog(frame_tog_p), .vbl(vbl_p));
endmodule
