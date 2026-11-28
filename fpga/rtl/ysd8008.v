// ============================================================
// YSD9000_poc  fpga/rtl/ysd8008.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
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
    localparam [7:0] C_PIXEL = 8'd1, C_LINE = 8'd2, C_FILL = 8'd3, C_CLS = 8'd4, C_PEEK = 8'd5, C_POKE = 8'd6;
    // ================================================================ registers (the CPU clock)
    reg        running, done, err, aborting, flip, draw, show, show_next;
    reg [1:0]  mode;
    reg [7:0]  cmd_l, cmd_x, color, pidx, palr, palg, pdata;
    reg [1:0]  palcnt;
    reg [15:0] x0, y0, x1, y1, fcnt;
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
    wire cmd_ok = wdata >= C_PIXEL && wdata <= C_POKE;
    wire hi = a[0];
    always @(posedge clk) begin
        if (!rst_n) begin
            running <= 1'b0; done <= 1'b0; err <= 1'b0; aborting <= 1'b0; flip <= 1'b0; draw <= 1'b0; show <= 1'b0; show_next <= 1'b0; mode <= 2'd0;
            cmd_l <= 8'd0; cmd_x <= 8'd0; color <= 8'd0; pidx <= 8'd0; palcnt <= 2'd0; pdata <= 8'd0;
            x0 <= 16'd0; y0 <= 16'd0; x1 <= 16'd0; y1 <= 16'd0; waddr <= 17'd0; fcnt <= 16'd0; go_tog <= 1'b0; abort_tog <= 1'b0;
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
        6'h3C: w = 16'd7;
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
                     E_CADDR = 5'd9, E_WIN = 5'd10, E_DONE = 5'd11, E_ABORT = 5'd12, E_FINIT2 = 5'd13;
    reg [4:0]  st;
    reg [7:0]  cmd_e, c_e;
    reg        draw_e;
    reg signed [19:0] x, y, xe, ye, err_e, dx, dy, xa, xb, ya, yb;
    reg        sx, sy;                                   // the step is +1 when 1
    reg [14:0] cnt;
    reg [16:0] wa_e;
    reg [21:0] yy;
    reg [3:0]  be_w;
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
                    x <= {{4{x0[15]}}, x0}; y <= {{4{y0[15]}}, y0}; xe <= {{4{x1[15]}}, x1}; ye <= {{4{y1[15]}}, y1}; wa_e <= waddr; cnt <= 15'd0;
                    case (cmd_x)
                    C_PIXEL: st <= E_PLOT;
                    C_LINE:  st <= E_LINIT;
                    C_FILL:  st <= E_FINIT;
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
