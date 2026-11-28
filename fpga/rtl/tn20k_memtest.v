// ============================================================
// YSD9000_poc  fpga/rtl/tn20k_memtest.v
// Version : 0.1.1
// Date    : 2026-11-28
// History :
//   0.1.1  2026-11-28  The 1 s counter of the UART line is 27 bits (26 bits cannot reach 67,500,000: the board printed nothing; the simulator ran with a short TICK_CLKS).
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// A board test of the Tang Nano 20K without the CPU: the LEDs, the UART (BL616) and the SDRAM (sdram_ctl.v) -- the first thing to run on a new board (docs/FPGA20K.md, "実機での確認").
//   1. The six LEDs light one after the other (0.3 s each): this shows the pin order of the LED lines of tn20k.cst.
//   2. The SDRAM is tested forever: 4 passes of word writes and word reads of the whole 4 MB with different patterns (they depend on the address and its upper bits), then a pass with
//      byte writes (the first 2^BW words) against the data of the first pass.  Every 1 s the UART (9600 8N1) prints one line:
//        SDRAM TEST cyc=XXXX err=XXXX first=XXXXXX exp=XXXX got=XXXX     (cyc = complete cycles, err = read errors, first = the byte address, the expected and the read word of the first error)
//   LEDs (1 = on): 0 alive (blinks), 1 PLL locked, 2 SDRAM initialised, 3 testing (blinks), 4 PASS (a cycle is complete and there is no error), 5 FAIL (an error was seen).
module tn20k_memtest #(
    parameter AW = 21,                  // words of the SDRAM that are tested: 2^AW (21 = 4 MB)
    parameter BW = 16,                  // the byte write pass covers the first 2^BW words
    parameter INIT_CLKS = 13500,
    parameter BAUD_DIV = 7031,          // 67.5 MHz / 9600
    parameter TICK_CLKS = 67500000,     // one line per second
    parameter CHASE_CLKS = 20000000     // 0.3 s per LED
) (
    input  wire        clk,             // 67.5 MHz
    input  wire        rst_n,
    input  wire        locked,
    output wire        sd_cke,
    output wire        sd_cs_n,
    output wire        sd_ras_n,
    output wire        sd_cas_n,
    output wire        sd_we_n,
    output wire [3:0]  sd_dqm,
    output wire [10:0] sd_a,
    output wire [1:0]  sd_ba,
    output wire [31:0] dq_o,
    output wire        dq_oe,
    input  wire [31:0] dq_i,
    output wire [5:0]  led,             // 1 = on
    output reg         tx
);
    // ---------------------------------------------------------------- the SDRAM and the access engine
    reg         rd = 1'b0, wr = 1'b0, bw = 1'b0;
    reg  [21:0] a_r = 22'd0;
    reg  [15:0] d_r = 16'd0;
    wire [15:0] dout;
    wire        busy;
    sdram_ctl #(.INIT_CLKS(INIT_CLKS)) ctl (.clk(clk), .rst_n(rst_n), .rd(rd), .wr(wr), .addr(a_r), .din(d_r), .bw(bw), .wide(1'b0), .din32(32'd0), .be(4'd0), .dout(dout), .dout32(), .busy(busy),
        .sd_cke(sd_cke), .sd_cs_n(sd_cs_n), .sd_ras_n(sd_ras_n), .sd_cas_n(sd_cas_n), .sd_we_n(sd_we_n), .sd_dqm(sd_dqm), .sd_a(sd_a), .sd_ba(sd_ba),
        .dq_o(dq_o), .dq_oe(dq_oe), .dq_i(dq_i));
    localparam [1:0] E_IDLE = 2'd0, E_P1 = 2'd1, E_W = 2'd2;
    reg [1:0]  es = E_IDLE;
    reg        go = 1'b0, go_we = 1'b0, go_bw = 1'b0, done = 1'b0;
    reg [21:0] go_a = 22'd0;
    reg [15:0] go_d = 16'd0, rdata = 16'd0;
    always @(posedge clk) begin
        rd <= 1'b0; wr <= 1'b0; done <= 1'b0;
        if (!rst_n) es <= E_IDLE;
        else case (es)
            E_IDLE: if (go) begin a_r <= go_a; d_r <= go_d; bw <= go_bw; if (go_we) wr <= 1'b1; else rd <= 1'b1; es <= E_P1; end
            E_P1: es <= E_W;                                        // rd / wr are seen by the controller; busy rises at the end of this clock
            E_W: if (!busy) begin rdata <= dout; done <= 1'b1; es <= E_IDLE; end
            default: es <= E_IDLE;
        endcase
    end
    // ---------------------------------------------------------------- the test
    function [15:0] pat(input [20:0] i, input [2:0] p);
        reg [15:0] b;
        begin
            b = i[15:0] ^ {3'b000, i[20:8]};
            case (p)
                3'd0: pat = b ^ 16'hA55A;
                3'd1: pat = ~(b ^ 16'hA55A);
                3'd2: pat = b;
                3'd3: pat = ~b;
                default: pat = b ^ 16'hA55A;                          // the byte pass compares with the data of pass 0
            endcase
        end
    endfunction
    localparam [3:0] M_INIT = 4'd0, M_CHASE = 4'd1, M_W = 4'd2, M_WW = 4'd3, M_R = 4'd4, M_RW = 4'd5, M_NEXT = 4'd6;
    reg [3:0]  ms = M_INIT;
    reg        ready = 1'b0;
    reg [2:0]  chase = 3'd0;
    reg [24:0] ccnt = 25'd0;
    reg [2:0]  pass = 3'd0;
    reg [AW:0] idx = 0;
    reg        sub = 1'b0;                                           // byte pass: 0 low byte, 1 high byte
    reg [15:0] cyc = 16'd0, err = 16'd0;
    reg [21:0] f_a = 22'd0;
    reg [15:0] f_e = 16'd0, f_g = 16'd0;
    wire [AW:0] last = (pass == 3'd4) ? ((1 << BW) - 1) : ((1 << AW) - 1);
    wire [15:0] exp_w = pat(idx[20:0], pass);
    wire [21:0] w_addr = {idx[20:0], (pass == 3'd4) ? sub : 1'b0};
    always @(posedge clk) begin
        go <= 1'b0;
        if (!rst_n) begin ms <= M_INIT; ready <= 1'b0; chase <= 3'd0; ccnt <= 25'd0; pass <= 3'd0; idx <= 0; cyc <= 16'd0; err <= 16'd0; sub <= 1'b0; end
        else case (ms)
            M_INIT: if (!busy) begin ready <= 1'b1; ms <= M_CHASE; end        // (the controller is busy until the SDRAM is initialised)
            M_CHASE: begin
                if (ccnt == CHASE_CLKS - 1) begin ccnt <= 25'd0; if (chase == 3'd5) begin ms <= M_W; pass <= 3'd0; idx <= 0; sub <= 1'b0; end else chase <= chase + 3'd1; end
                else ccnt <= ccnt + 25'd1;
            end
            M_W: begin                                                         // write word idx (passes 0-3) or one byte of it (pass 4)
                go <= 1'b1; go_we <= 1'b1; go_a <= w_addr;
                if (pass == 3'd4) begin go_bw <= 1'b1; go_d <= {2{sub ? exp_w[15:8] : exp_w[7:0]}}; end
                else begin go_bw <= 1'b0; go_d <= exp_w; end
                ms <= M_WW;
            end
            M_WW: if (done) begin
                if (pass == 3'd4 && !sub) begin sub <= 1'b1; ms <= M_W; end
                else begin
                    sub <= 1'b0;
                    if (idx == last) begin idx <= 0; ms <= M_R; end else begin idx <= idx + 1; ms <= M_W; end
                end
            end
            M_R: begin go <= 1'b1; go_we <= 1'b0; go_bw <= 1'b0; go_a <= {idx[20:0], 1'b0}; ms <= M_RW; end
            M_RW: if (done) begin
                if (rdata != exp_w) begin
                    if (err == 16'd0) begin f_a <= {idx[20:0], 1'b0}; f_e <= exp_w; f_g <= rdata; end
                    if (err != 16'hFFFF) err <= err + 16'd1;
                end
                if (idx == last) ms <= M_NEXT; else begin idx <= idx + 1; ms <= M_R; end
            end
            M_NEXT: begin
                idx <= 0;
                if (pass == 3'd4) begin pass <= 3'd0; if (cyc != 16'hFFFF) cyc <= cyc + 16'd1; end else pass <= pass + 3'd1;
                ms <= M_W;
            end
            default: ms <= M_INIT;
        endcase
    end
    // ---------------------------------------------------------------- the UART line, once a second
    function [7:0] hx(input [3:0] n); hx = (n < 4'd10) ? (8'h30 + {4'd0, n}) : (8'h37 + {4'd0, n}); endfunction
    function [31:0] hex4(input [15:0] v); hex4 = {hx(v[15:12]), hx(v[11:8]), hx(v[7:4]), hx(v[3:0])}; endfunction
    reg [15:0] s_cyc, s_err, s_e, s_g;
    reg [21:0] s_a;
    wire [8*61-1:0] msg = {"SDRAM TEST cyc=", hex4(s_cyc), " err=", hex4(s_err), " first=", hx({2'b00, s_a[21:20]}), hex4(s_a[19:4]), hx(s_a[3:0]), " exp=", hex4(s_e), " got=", hex4(s_g), "\r\n"};
    reg [26:0] tcnt = 27'd0;       // (27 bits: 67,500,000 does not fit in 26)
    reg [6:0]  ci = 7'd0;
    reg        sending = 1'b0;
    reg [13:0] bcnt = 14'd0;
    reg [3:0]  bi = 4'd0;
    reg [9:0]  sh = 10'h3FF;
    initial tx = 1'b1;
    always @(posedge clk) begin
        if (!rst_n) begin tcnt <= 27'd0; sending <= 1'b0; ci <= 7'd0; bcnt <= 14'd0; bi <= 4'd0; sh <= 10'h3FF; tx <= 1'b1; end
        else begin
            if (!sending) begin
                if (tcnt == TICK_CLKS - 1) begin
                    tcnt <= 27'd0; sending <= 1'b1; ci <= 7'd0; bi <= 4'd0; bcnt <= 14'd0;
                    s_cyc <= cyc; s_err <= err; s_a <= f_a; s_e <= f_e; s_g <= f_g;
                    sh <= {1'b1, msg[8*61-1 -: 8], 1'b0};
                end else tcnt <= tcnt + 27'd1;
            end else begin
                tx <= sh[0];
                if (bcnt == BAUD_DIV - 1) begin
                    bcnt <= 14'd0;
                    sh <= {1'b1, sh[9:1]};
                    if (bi == 4'd9) begin
                        bi <= 4'd0;
                        if (ci == 7'd60) begin sending <= 1'b0; tx <= 1'b1; end
                        else begin ci <= ci + 7'd1; sh <= {1'b1, msg[8*61-1 - 8*(ci + 7'd1) -: 8], 1'b0}; end
                    end else bi <= bi + 4'd1;
                end else bcnt <= bcnt + 14'd1;
            end
        end
    end
    // ---------------------------------------------------------------- the LEDs
    reg [26:0] hb = 27'd0;
    always @(posedge clk) hb <= hb + 27'd1;
    wire testing = (ms != M_INIT) && (ms != M_CHASE);
    wire [5:0] chase_led = (ms == M_CHASE) ? (6'd1 << chase) : 6'd0;
    assign led = (ms == M_CHASE) ? chase_led : {err != 16'd0, cyc != 16'd0 && err == 16'd0, testing & hb[23], ready, locked, hb[26]};
endmodule
