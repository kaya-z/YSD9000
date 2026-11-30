// ============================================================
// YSD9000_poc  fpga/rtl/ysd8007.v
// Version : 0.3.2
// Date    : 2026-12-01
// History :
//   0.3.2  2026-12-01  DMA_IN as a stream (s_ok = 1, psram_if STREAM): the SDRAM side reads the words one after the other and the NPU takes one word per clock without a request / acknowledge
//                      round trip per word (docs/NPU_LLM.md 5.3).  DMA_OUT and the RAMs without a stream (s_ok = 0) use the word by word port as before.
//   0.3.1  2026-12-01  DMA without idle states: the word is written to the local memory in the clock of the acknowledge, the next request goes out in the clock the acknowledge falls, the
//                      next local word is read while the RAM answers (DMA_OUT).  The data moved and the other commands are unchanged; only the clock counts of DMA_IN / DMA_OUT change.
//   0.3.0  2026-11-28  GEMV16 (command 6, docs/YSD8007.md 0.5): INT16 elements, 4 to a word, 48 bit accumulation; FEATURES bit1.  The commands 1-5 and their clock counts are unchanged.
//   0.1.0  2026-11-28  Initial release (docs/YSD8007.md 0.2).
//   0.2.0  2026-11-28  DMA (docs/YSD8007.md 0.4): the commands DMA_IN / DMA_OUT move words between the RAM (a master port: m_*) and the local memory.
// ============================================================
// YSD8007 NPU: INT8 GEMV / ARGMAX / RELU on a 32 KB local memory (docs/YSD8007.md).
// The memory is 8 byte lanes of 4096 words (64 bit words, 16 block RAMs): port A (the CPU window, the bias read, the result writes, the RELU writes,
// the A stream of the GEMV) and port B (the x stream).  A GEMV reads one word (8 bytes) of A and of x per clock into 8 multipliers.
//   a      byte offset in FD00.. (0..2B)
//   rd/wr  one-clock strobes, wdata is valid with wr, rdata is combinational from a (the read side effect happens with rd)
module ysd8007 (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       rd,
    input  wire       wr,
    input  wire [5:0] a,
    input  wire [7:0] wdata,
    output reg  [7:0] rdata,
    // the RAM port of the DMA (the SoC's RAM port: a level request held until the acknowledge; the same protocol as sdram_if / psram_if; word accesses)
    output reg        m_req,
    output reg        m_we,
    output reg [19:0] m_addr,
    output reg [15:0] m_wdata,
    input  wire       m_ack,
    input  wire [15:0] m_rdata,
    // the stream port of DMA_IN (psram_if STREAM; s_ok = 0: not there): s_go / s_addr / s_len start it; a word is there when s_seq != s_take; taking it = s_take <= s_seq
    output reg        s_go,
    output reg [19:0] s_addr,
    output reg [15:0] s_len,
    output reg        s_take,
    input  wire       s_ok,
    input  wire       s_seq,
    input  wire [15:0] s_data,
    input  wire       s_idle
);
    localparam IDLE = 5'd0, CHK0 = 5'd1, CHK1 = 5'd2, CHK2 = 5'd3, ISSUE = 5'd4, DRAIN = 5'd5, ROWI = 5'd6, EB0 = 5'd7, EB1 = 5'd8, EQ0 = 5'd9, EQ1 = 5'd10, EW = 5'd11, FIN = 5'd12,
               DCHK = 5'd13, DR0 = 5'd14, DR1 = 5'd15, DRQ = 5'd16, DWT = 5'd17, DWR = 5'd18, DGP = 5'd19,
               DSI = 5'd20, DSW = 5'd21;                                                                                     // the DMA states (DSI, DSW: the stream)
    reg [4:0]  st;
    wire       busy = (st != IDLE);

    // ---------------------------------------------------------------- registers
    reg [7:0]  cmd_r;
    reg        done_r, err_r;
    reg [14:0] addr;
    reg [15:0] p_a, p_x, p_y, p_m, p_n, p_b;
    reg [4:0]  p_sh;
    reg [2:0]  p_fl;
    reg [15:0] r_res, r_max, cyc;

    // ---------------------------------------------------------------- the engine
    reg [2:0]  cmd_e;                       // 1 GEMV, 2 ARGMAX, 3 RELU, 4 DMA_IN, 5 DMA_OUT
    wire       dma = (cmd_e == 3'd4) || (cmd_e == 3'd5);
    reg [15:0] p_rl, p_rh, p_loc, p_len;    // DMA parameters: RAM address (low 16 bits, bits 18:16), the local address, the length in bytes
    reg [19:0] d_ra;                        // the RAM address of the word
    reg [14:0] d_loc;                       // the local address of the word
    reg [15:0] d_wl;                        // words still to move
    reg [15:0] dw;                          // the word in flight
    reg        d_last;                      // the request in flight is the last word of the command
    reg [14:0] gw;                          // words per row = ceil(COLS / 8) (GEMV16: ceil(COLS / 4))
    reg [2:0]  rem;                         // COLS mod 8 (GEMV16: mod 4) (0: the last word is full)
    reg [30:0] prod;                        // ROWS * gw
    reg [14:0] gcnt;                        // words still to issue in this row
    reg [2:0]  dcnt;
    reg [11:0] aw, xw;                      // word addresses of the A stream and of the x stream
    reg [15:0] rows;
    reg [14:0] yp, bp;
    reg [31:0] acc, acc2, sum;
    reg [47:0] acc48, acc48b, sum48;        // GEMV16
    reg [15:0] res16;
    reg [7:0]  res8;
    reg [31:0] res32;
    reg [1:0]  wcnt;
    reg        v1, v2, v3, l1;
    reg        first;
    reg [12:0] widx;
    reg [11:0] yw1, yw2;

    // ---------------------------------------------------------------- the memory
    wire [11:0] addr_a, addr_b;
    wire [7:0]  we_a;
    wire [63:0] wd_a, q_a, q_b;
    genvar l;
    generate for (l = 0; l < 8; l = l + 1) begin : lane
        reg [7:0] m [0:4095];
        reg [7:0] qa, qb;
        always @(posedge clk) begin
            if (we_a[l]) m[addr_a] <= wd_a[8*l +: 8];       // (no read in a clock that writes: the block RAM is not read at the address it writes)
            else qa <= m[addr_a];
        end
        always @(posedge clk) qb <= m[addr_b];
        assign q_a[8*l +: 8] = qa;
        assign q_b[8*l +: 8] = qb;
    end endgenerate

    // the CPU window: the byte address of the access (the upper byte of DATAW is the next byte)
    wire [14:0] ea = (a == 6'h0B) ? addr + 15'd1 : addr;
    wire        win = (a == 6'h08) || (a == 6'h0A) || (a == 6'h0B);
    wire [7:0]  cpu_byte = q_a[8*ea[2:0] +: 8];

    // the engine's use of the ports
    wire        e_relu_w = (cmd_e == 2'd3) && v2;
    wire [7:0]  e_lane = 8'd1 << yp[2:0];
    wire [7:0]  e_wbyte = (wcnt == 2'd0) ? res32[7:0] : (wcnt == 2'd1) ? res32[15:8] : (wcnt == 2'd2) ? res32[23:16] : res32[31:24];
    wire [7:0]  e_byte = p_fl[2] ? e_wbyte : (cmd_e == 3'd6) ? ((wcnt[0]) ? res16[15:8] : res16[7:0]) : res8;
    reg  [63:0] relu_d;
    reg  [7:0]  relu_we;
    assign addr_a = busy ? (dma ? d_loc[14:3] : (cmd_e == 3'd3) ? yw2 : (st == EW) ? yp[14:3] : (st == EB0) ? bp[14:3] : aw) : ea[14:3];
    assign addr_b = xw;
    assign we_a   = busy ? (dma ? (((st == DWT && m_ack && cmd_e == 3'd4) || (st == DSW && s_seq != s_take)) ? (8'h03 << d_loc[2:0]) : 8'd0) : e_relu_w ? relu_we : (st == EW) ? e_lane : 8'd0) : ((wr && win) ? (8'd1 << ea[2:0]) : 8'd0);
    assign wd_a   = busy ? (dma ? {4{(st == DSW) ? s_data : m_rdata}} : e_relu_w ? relu_d : {8{e_byte}}) : {8{wdata}};

    // ---------------------------------------------------------------- pipeline of the compute
    // stage 1 (q valid): the lane values of x (masked in the last word), 8 products
    reg signed [15:0] pr [0:7];
    reg signed [18:0] s8;
    reg signed [31:0] pq [0:3];            // GEMV16: 4 products of 16 x 16 bits
    reg signed [33:0] s16;
    reg signed [7:0]  xl, al;
    integer k;
    wire [7:0] xmask = (l1 && rem != 3'd0) ? ((8'd1 << rem) - 8'd1) : 8'hFF;
    wire [3:0] xm16  = (l1 && rem[1:0] != 2'd0) ? ((4'd1 << rem[1:0]) - 4'd1) : 4'hF;
    // argmax stages
    reg signed [7:0] a1v [0:3];
    reg [2:0]        a1i [0:3];
    reg signed [7:0] a2v;
    reg [2:0]        a2i;
    reg signed [7:0] bestv;
    reg [15:0]       besti;
    reg signed [7:0] lv [0:7];
    reg signed [7:0] c0v, c1v;
    reg [2:0]        c0i, c1i;

    always @* begin                                              // lane values for ARGMAX: the lanes beyond COLS are -128 (they lose ties: higher index)
        for (k = 0; k < 8; k = k + 1) lv[k] = xmask[k] ? q_b[8*k +: 8] : 8'h80;
    end

    // GEMV requantisation (EQ1): rounded arithmetic shift, ReLU, saturation
    wire signed [31:0] shv = $signed(sum) >>> p_sh;
    wire signed [31:0] rv  = (p_fl[0] && shv < 0) ? 32'sd0 : shv;
    wire [7:0] q8 = (rv > 32'sd127) ? 8'd127 : (rv < -32'sd128) ? 8'h80 : rv[7:0];
    wire signed [47:0] shv48 = $signed(sum48) >>> p_sh;             // GEMV16: the same in 48 bits, saturated to INT16
    wire signed [47:0] rv48  = (p_fl[0] && shv48 < 0) ? 48'sd0 : shv48;
    wire [15:0] q16 = (rv48 > 48'sd32767) ? 16'h7FFF : (rv48 < -48'sd32768) ? 16'h8000 : rv48[15:0];

    // ---------------------------------------------------------------- the checks (CHK2)
    wire [31:0] y_end   = {16'd0, p_y} + (p_fl[2] ? {14'd0, p_m, 2'b00} : (cmd_e == 3'd6) ? {15'd0, p_m, 1'b0} : {16'd0, p_m});
    wire [31:0] b_end   = {16'd0, p_b} + {14'd0, p_m, 2'b00};
    wire        bad_x   = (p_x[2:0] != 3'd0) || ({2'b00, p_x[15:3]} + {1'b0, gw} > 16'd4096);
    wire        bad_gemv = (p_m == 16'd0) || (p_n == 16'd0) || (p_a[2:0] != 3'd0) || bad_x || ({16'd0, p_a[15:3]} + prod > 32'd4096) || (y_end > 32'd32768)
                           || (p_fl[1] && ((p_b[1:0] != 2'b00) || (b_end > 32'd32768)));
    wire        bad_arg = (p_n == 16'd0) || bad_x;
    wire        bad_rel = (p_n == 16'd0) || bad_x || (p_y[2:0] != 3'd0) || ({2'b00, p_y[15:3]} + {1'b0, gw} > 16'd4096);
    wire [31:0] ld_end  = {17'd0, p_loc[14:0]} + {16'd0, p_len};
    wire [31:0] ra_end  = {12'd0, p_rh[3:0], p_rl} + {16'd0, p_len};
    wire        bad_dma = (p_len == 16'd0) || p_len[0] || p_rl[0] || p_loc[0] || p_loc[15] || (p_rh[15:4] != 12'd0) || (ld_end > 32'd32768) || (ra_end > 32'd720896);
    wire        bad     = (cmd_e == 2'd1 || cmd_e == 3'd6) ? bad_gemv : (cmd_e == 2'd2) ? bad_arg : bad_rel;

    task finish;                                                  // the command is over: DONE
        begin st <= IDLE; done_r <= 1'b1; end
    endtask

    always @(posedge clk) begin
        if (!rst_n) begin
            st <= IDLE; cmd_r <= 8'd0; done_r <= 1'b0; err_r <= 1'b0; addr <= 15'd0;
            p_a <= 16'd0; p_x <= 16'd0; p_y <= 16'd0; p_m <= 16'd0; p_n <= 16'd0; p_b <= 16'd0; p_sh <= 5'd0; p_fl <= 3'd0;
            r_res <= 16'd0; r_max <= 16'd0; cyc <= 16'd0; cmd_e <= 3'd0;
            p_rl <= 16'd0; p_rh <= 16'd0; p_loc <= 16'd0; p_len <= 16'd0; m_req <= 1'b0; m_we <= 1'b0; m_addr <= 20'd0; m_wdata <= 16'd0;
            d_ra <= 20'd0; d_loc <= 15'd0; d_wl <= 16'd0; dw <= 16'd0; d_last <= 1'b0; s_go <= 1'b0; s_take <= 1'b0; s_addr <= 20'd0; s_len <= 16'd0;
            v1 <= 1'b0; v2 <= 1'b0; v3 <= 1'b0; l1 <= 1'b0;
        end else begin
            // ---- the CPU side
            if (wr && a == 6'h00) begin
                cmd_r <= wdata;
                if (busy) begin err_r <= 1'b1; done_r <= 1'b1; end
                else begin cmd_e <= (wdata >= 8'd1 && wdata <= 8'd6) ? wdata[2:0] : 3'd0; st <= CHK0; cyc <= 16'd0; end
            end
            if (wr && a == 6'h02) begin
                if (wdata[1]) done_r <= 1'b0;
                if (wdata[2]) err_r <= 1'b0;
            end
            if (!busy) begin
                if (wr && a == 6'h06) addr[7:0] <= wdata;
                if (wr && a == 6'h07) addr[14:8] <= wdata[6:0];
                if ((rd || wr) && a == 6'h08) addr <= addr + 15'd1;
                if ((rd || wr) && a == 6'h0B) addr <= addr + 15'd2;
                if (wr) case (a)
                    6'h10: p_a[7:0] <= wdata;  6'h11: p_a[15:8] <= wdata;
                    6'h12: p_x[7:0] <= wdata;  6'h13: p_x[15:8] <= wdata;
                    6'h14: p_y[7:0] <= wdata;  6'h15: p_y[15:8] <= wdata;
                    6'h16: p_m[7:0] <= wdata;  6'h17: p_m[15:8] <= wdata;
                    6'h18: p_n[7:0] <= wdata;  6'h19: p_n[15:8] <= wdata;
                    6'h1A: p_b[7:0] <= wdata;  6'h1B: p_b[15:8] <= wdata;
                    6'h1C: p_sh <= wdata[4:0];
                    6'h1E: p_fl <= wdata[2:0];
                    6'h2C: p_rl[7:0] <= wdata;  6'h2D: p_rl[15:8] <= wdata;
                    6'h2E: p_rh[7:0] <= wdata;  6'h2F: p_rh[15:8] <= wdata;
                    6'h30: p_loc[7:0] <= wdata; 6'h31: p_loc[15:8] <= wdata;
                    6'h32: p_len[7:0] <= wdata; 6'h33: p_len[15:8] <= wdata;
                    default: ;
                endcase
            end
            // ---- the clocks of a command
            if (busy && !(wr && a == 6'h04 && wdata[0])) cyc <= (cyc == 16'hFFFF) ? cyc : cyc + 16'd1;
            v1 <= 1'b0; l1 <= 1'b0;
            case (st)
                CHK0: begin
                    if (cmd_e == 3'd6) begin gw <= (p_n + 16'd3) >> 2; rem <= {1'b0, p_n[1:0]}; end
                    else begin gw <= (p_n + 16'd7) >> 3; rem <= p_n[2:0]; end
                    st <= dma ? DCHK : CHK1;
                end
                CHK1: begin prod <= p_m * gw; st <= CHK2; end
                CHK2: begin
                    if (cmd_e == 2'd0 || bad) begin err_r <= 1'b1; done_r <= 1'b1; cyc <= 16'd0; st <= IDLE; end
                    else begin
                        aw <= p_a[14:3]; xw <= p_x[14:3]; rows <= p_m; yp <= p_y[14:0]; bp <= p_b[14:0]; yw1 <= p_y[14:3];
                        gcnt <= gw; first <= 1'b1; widx <= 13'd0;
                        st <= (cmd_e == 2'd1 || cmd_e == 3'd6) ? ROWI : ISSUE;
                    end
                end
                ROWI: begin acc <= 32'd0; acc48 <= 48'd0; gcnt <= gw; xw <= p_x[14:3]; st <= ISSUE; end
                ISSUE: begin
                    aw <= aw + 12'd1; xw <= xw + 12'd1; gcnt <= gcnt - 15'd1; yw1 <= yw1 + 12'd1;
                    v1 <= 1'b1; l1 <= (gcnt == 15'd1);
                    if (gcnt == 15'd1) begin st <= DRAIN; dcnt <= (cmd_e == 2'd3) ? 3'd2 : 3'd3; end
                end
                DRAIN: begin
                    dcnt <= dcnt - 3'd1;
                    if (dcnt == 3'd1) begin
                        if (cmd_e == 2'd1 || cmd_e == 3'd6) st <= EB0;
                        else if (cmd_e == 2'd2) st <= FIN;
                        else finish;
                    end
                end
                EB0: st <= EB1;
                EB1: begin
                    acc2 <= acc + (p_fl[1] ? (bp[2] ? q_a[63:32] : q_a[31:0]) : 32'd0);
                    acc48b <= acc48 + (p_fl[1] ? {{16{(bp[2] ? q_a[63] : q_a[31])}}, (bp[2] ? q_a[63:32] : q_a[31:0])} : 48'd0);
                    bp <= bp + 15'd4; st <= EQ0;
                end
                EQ0: begin sum <= acc2 + ((p_sh == 5'd0) ? 32'd0 : (32'd1 << (p_sh - 5'd1))); sum48 <= acc48b + ((p_sh == 5'd0) ? 48'd0 : (48'd1 << (p_sh - 5'd1))); st <= EQ1; end
                EQ1: begin res8 <= q8; res16 <= q16; res32 <= (cmd_e == 3'd6) ? acc48b[31:0] : acc2; wcnt <= 2'd0; st <= EW; end
                EW: begin
                    yp <= yp + 15'd1; wcnt <= wcnt + 2'd1;
                    if (p_fl[2] ? (wcnt == 2'd3) : (cmd_e == 3'd6) ? (wcnt == 2'd1) : 1'b1) begin
                        rows <= rows - 16'd1;
                        if (rows == 16'd1) finish; else st <= ROWI;
                    end
                end
                // ---- DMA: one word at a time.  DMA_IN (4): RAM -> local (request, wait, write the lanes).  DMA_OUT (5): local -> RAM (read the lanes, request, wait).
                DCHK: begin
                    if (bad_dma) begin err_r <= 1'b1; done_r <= 1'b1; cyc <= 16'd0; st <= IDLE; end
                    else begin d_ra <= {p_rh[3:0], p_rl}; d_loc <= p_loc[14:0]; d_wl <= {1'b0, p_len[15:1]}; st <= (cmd_e == 3'd4) ? (s_ok ? DSI : DRQ) : DR0; end
                end
                DSI: if (s_idle) begin                                    // the stream: the SDRAM side is quiet; start it (the word counters of the two sides begin equal)
                    s_addr <= d_ra; s_len <= d_wl; s_take <= s_seq; s_go <= 1'b1; st <= DSW;
                end
                DSW: if (s_seq != s_take) begin                           // a word is there: written to the lanes in this clock (we_a, wd_a)
                    s_take <= s_seq; d_loc <= d_loc + 15'd2; d_wl <= d_wl - 16'd1;
                    if (d_wl == 16'd1) begin s_go <= 1'b0; finish; end
                end
                DR0: st <= DR1;                                           // the address is on the memory: the word is there in the next clock
                DR1: begin dw <= q_a[16*d_loc[2:1] +: 16]; st <= DRQ; end
                DRQ: begin                                                // the first request (the later ones go out in DGP)
                    m_req <= 1'b1; m_we <= (cmd_e == 3'd5); m_addr <= d_ra; m_wdata <= dw;
                    d_ra <= d_ra + 20'd2; d_last <= (d_wl == 16'd1); d_wl <= d_wl - 16'd1;
                    if (cmd_e == 3'd5) d_loc <= d_loc + 15'd2;            // (DMA_OUT: the next local word is read while the RAM answers)
                    st <= DWT;
                end
                DWT: if (m_ack) begin                                     // the RAM has answered: DMA_IN writes the lanes in this clock (we_a, wd_a)
                    m_req <= 1'b0;
                    if (cmd_e == 3'd4) d_loc <= d_loc + 15'd2;
                    st <= DGP;
                end
                DGP: if (!m_ack) begin                                    // the access is over (the acknowledge fell): the next word, or the end
                    if (d_last) finish;
                    else begin
                        m_req <= 1'b1; m_we <= (cmd_e == 3'd5); m_addr <= d_ra;
                        m_wdata <= q_a[16*d_loc[2:1] +: 16];              // (DMA_OUT: the word read while waiting; unused by DMA_IN)
                        d_ra <= d_ra + 20'd2; d_last <= (d_wl == 16'd1); d_wl <= d_wl - 16'd1;
                        if (cmd_e == 3'd5) d_loc <= d_loc + 15'd2;
                        st <= DWT;
                    end
                end
                FIN: begin r_res <= besti; r_max <= {{8{bestv[7]}}, bestv}; finish; end
                default: ;
            endcase
            // ---- the pipeline (stage 1: q valid; stage 2: products; stage 3: the sum)
            v2 <= v1; v3 <= v2;
            if (cmd_e == 2'd1) begin
                for (k = 0; k < 8; k = k + 1) pr[k] <= $signed(q_a[8*k +: 8]) * $signed(xmask[k] ? q_b[8*k +: 8] : 8'd0);
                s8 <= pr[0] + pr[1] + pr[2] + pr[3] + pr[4] + pr[5] + pr[6] + pr[7];
                if (v3) acc <= acc + {{13{s8[18]}}, s8};
            end
            if (cmd_e == 3'd6) begin                              // GEMV16: 4 products of 16 x 16 bits, their sum, the 48 bit accumulator
                for (k = 0; k < 4; k = k + 1) pq[k] <= $signed(q_a[16*k +: 16]) * $signed(xm16[k] ? q_b[16*k +: 16] : 16'd0);
                s16 <= pq[0] + pq[1] + pq[2] + pq[3];
                if (v3) acc48 <= acc48 + {{14{s16[33]}}, s16};
            end
            if (cmd_e == 2'd2) begin
                for (k = 0; k < 4; k = k + 1) begin
                    if (lv[2*k] >= lv[2*k+1]) begin a1v[k] <= lv[2*k]; a1i[k] <= 3'd2 * k; end
                    else begin a1v[k] <= lv[2*k+1]; a1i[k] <= 3'd2 * k + 3'd1; end
                end
                if (c0v >= c1v) begin a2v <= c0v; a2i <= c0i; end else begin a2v <= c1v; a2i <= c1i; end
                if (v3) begin
                    widx <= widx + 13'd1; first <= 1'b0;
                    if (first || a2v > bestv) begin bestv <= a2v; besti <= {widx, a2i}; end
                end
            end
            if (cmd_e == 2'd3) begin
                relu_d <= 64'd0;
                for (k = 0; k < 8; k = k + 1) relu_d[8*k +: 8] <= q_b[8*k+7] ? 8'd0 : q_b[8*k +: 8];
                relu_we <= xmask;
                yw2 <= yw1 - 12'd1;                               // (yw1 has run one word ahead of the word that is in stage 1)
            end
            if (wr && a == 6'h04 && wdata[0]) begin st <= IDLE; m_req <= 1'b0; s_go <= 1'b0; v1 <= 1'b0; v2 <= 1'b0; v3 <= 1'b0; end      // ABORT (last: it wins over the state machine)
        end
    end
    // ARGMAX stage 2 input (the four candidates of stage 1, reduced in pairs)
    always @* begin
        if (a1v[0] >= a1v[1]) begin c0v = a1v[0]; c0i = a1i[0]; end else begin c0v = a1v[1]; c0i = a1i[1]; end
        if (a1v[2] >= a1v[3]) begin c1v = a1v[2]; c1i = a1i[2]; end else begin c1v = a1v[3]; c1i = a1i[3]; end
    end

    // ---------------------------------------------------------------- the register read
    always @* begin
        rdata = 8'd0;
        case (a)
            6'h00: rdata = cmd_r;
            6'h02: rdata = {5'd0, err_r, done_r, busy};
            6'h06: rdata = busy ? 8'd0 : addr[7:0];
            6'h07: rdata = busy ? 8'd0 : {1'b0, addr[14:8]};
            6'h08, 6'h0A, 6'h0B: rdata = busy ? 8'd0 : cpu_byte;
            6'h10: rdata = p_a[7:0];  6'h11: rdata = p_a[15:8];
            6'h12: rdata = p_x[7:0];  6'h13: rdata = p_x[15:8];
            6'h14: rdata = p_y[7:0];  6'h15: rdata = p_y[15:8];
            6'h16: rdata = p_m[7:0];  6'h17: rdata = p_m[15:8];
            6'h18: rdata = p_n[7:0];  6'h19: rdata = p_n[15:8];
            6'h1A: rdata = p_b[7:0];  6'h1B: rdata = p_b[15:8];
            6'h1C: rdata = {3'd0, p_sh};
            6'h1E: rdata = {5'd0, p_fl};
            6'h20: rdata = r_res[7:0];  6'h21: rdata = r_res[15:8];
            6'h22: rdata = r_max[7:0];  6'h23: rdata = r_max[15:8];
            6'h24: rdata = cyc[7:0];    6'h25: rdata = cyc[15:8];
            6'h26: rdata = 8'h07;       6'h27: rdata = 8'h80;
            6'h28: rdata = 8'd8;
            6'h2A: rdata = 8'h80;
            6'h2C: rdata = p_rl[7:0];  6'h2D: rdata = p_rl[15:8];
            6'h2E: rdata = p_rh[7:0];  6'h2F: rdata = p_rh[15:8];
            6'h30: rdata = p_loc[7:0]; 6'h31: rdata = p_loc[15:8];
            6'h32: rdata = p_len[7:0]; 6'h33: rdata = p_len[15:8];
            6'h34: rdata = 8'h03;                                   // FEATURES: bit0 DMA, bit1 INT16 (GEMV16)
            default: rdata = 8'd0;
        endcase
    end
endmodule
