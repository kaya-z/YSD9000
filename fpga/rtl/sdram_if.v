// ============================================================
// YSD9000_poc  fpga/rtl/sdram_if.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release (Tang Nano 20K: the 64 Mbit SDR SDRAM in the package of the GW2AR-18).
// ============================================================
// The SoC's RAM port (word read / word write / byte write; the same as psram_if.v) on the 32 bit SDR SDRAM of the Tang Nano 20K.
// The SoC runs on clk_c (33.75 MHz), the controller on clk (67.5 MHz, the same PLL: an integer ratio of 2).  The request is a level held until the
// acknowledge, as with psram_if: req / addr / wdata / we / isbyte are stable while req is high; `ack` falls after req fell.
// Every access is one RAS-CAS cycle with auto precharge (burst length 1, CAS latency 2): ACTIVATE, 2 clocks, READ / WRITE, ... 7 clocks in all.
//   RAM address (byte): ram_addr[19:0] (the RAM is 704 KB: 00000-AFFFF).  One 32 bit SDRAM word holds two RAM words:  a = addr[19:2] (18 bits): column a[7:0], bank a[9:8], row a[17:10];
//   the half is addr[1], the byte of a byte access is addr[0] (the data of a byte write is wdata[7:0]).
// All outputs to the SDRAM come from flip-flops.  The data of a read is taken 3 clocks after the READ command (CAS latency 2 plus one clock for the input path).
module sdram_if #(
    parameter INIT_CLKS = 13500,        // 200 us at 67.5 MHz after the clock runs
    parameter REF_CLKS  = 440           // one auto refresh every 6.5 us at 67.5 MHz (4096 rows in 64 ms need 15.6 us; the margin is generous)
) (
    input  wire        clk,
    input  wire        rst_n,           // in the clk domain
    input  wire        clk_c,
    input  wire        req,
    input  wire        we,
    input  wire        isbyte,
    input  wire [19:0] addr,
    input  wire [15:0] wdata,
    output wire        ack,
    output reg  [15:0] rdata,
    output reg         ready,           // the initialisation is over (clk domain)
    // the SDRAM
    output wire        sd_cke,
    output wire        sd_cs_n,
    output wire        sd_ras_n,
    output wire        sd_cas_n,
    output wire        sd_we_n,
    output reg  [3:0]  sd_dqm,
    output reg  [10:0] sd_a,
    output reg  [1:0]  sd_ba,
    output reg  [31:0] dq_o,
    output reg         dq_oe,
    input  wire [31:0] dq_i
);
    localparam [3:0] C_NOP = 4'b0111, C_ACT = 4'b0011, C_READ = 4'b0101, C_WRITE = 4'b0100, C_PRE = 4'b0010, C_REF = 4'b0001, C_MRS = 4'b0000;
    localparam [3:0] S_INIT = 4'd0, S_WAIT = 4'd1, S_IDLE = 4'd2, S_RCD = 4'd3, S_RW = 4'd4, S_W1 = 4'd5, S_W2 = 4'd6, S_W3 = 4'd7, S_FIN = 4'd8, S_DONE = 4'd9;
    reg [3:0]  cmd = 4'b0111;               // (NOP from the power-up on: the flip-flops start with this value)
    assign {sd_cs_n, sd_ras_n, sd_cas_n, sd_we_n} = cmd;
    assign sd_cke = 1'b1;
    reg [3:0]  st, nxt;
    reg [13:0] w;
    reg [1:0]  req_s;
    reg [2:0]  step;                    // the initialisation sequence
    reg        done, refdue;
    reg [8:0]  rcnt;
    reg [19:0] a_r;
    reg        we_r, by_r;
    reg [15:0] wd_r;
    wire [17:0] wa  = a_r[19:2];
    always @(posedge clk) begin
        req_s <= {req_s[0], req};
        cmd <= C_NOP; sd_dqm <= 4'b0000; dq_oe <= 1'b0;
        if (!rst_n) begin
            st <= S_INIT; w <= INIT_CLKS; step <= 3'd0; done <= 1'b0; refdue <= 1'b0; rcnt <= 9'd0; ready <= 1'b0;
            sd_a <= 11'd0; sd_ba <= 2'd0; dq_o <= 32'd0;
        end else begin
            if (rcnt == REF_CLKS - 1) begin rcnt <= 9'd0; refdue <= 1'b1; end else rcnt <= rcnt + 9'd1;
            case (st)
                S_INIT: begin                                   // 200 us, then PRECHARGE ALL, 2 x AUTO REFRESH, MODE REGISTER SET
                    if (w != 14'd0) w <= w - 14'd1;
                    else case (step)
                        3'd0: begin cmd <= C_PRE; sd_a <= 11'h400; sd_ba <= 2'd0; step <= 3'd1; st <= S_WAIT; w <= 14'd2; nxt <= S_INIT; end
                        3'd1: begin cmd <= C_REF; step <= 3'd2; st <= S_WAIT; w <= 14'd6; nxt <= S_INIT; end
                        3'd2: begin cmd <= C_REF; step <= 3'd3; st <= S_WAIT; w <= 14'd6; nxt <= S_INIT; end
                        3'd3: begin cmd <= C_MRS; sd_a <= 11'h020; sd_ba <= 2'd0; step <= 3'd4; st <= S_WAIT; w <= 14'd3; nxt <= S_INIT; end   // BL 1, sequential, CL 2
                        default: begin ready <= 1'b1; refdue <= 1'b0; st <= S_IDLE; end
                    endcase
                end
                S_WAIT: if (w == 14'd0) st <= nxt; else w <= w - 14'd1;
                S_IDLE: begin
                    if (refdue) begin cmd <= C_REF; refdue <= 1'b0; st <= S_WAIT; w <= 14'd6; nxt <= S_IDLE; end
                    else if (req_s[1] && !done) begin
                        a_r <= addr; we_r <= we; by_r <= isbyte; wd_r <= wdata;
                        cmd <= C_ACT; sd_ba <= addr[11:10]; sd_a <= {3'd0, addr[19:12]};
                        st <= S_RCD;
                    end
                end
                S_RCD: st <= S_RW;
                S_RW: begin                                     // READ / WRITE with auto precharge (A10 = 1), the column in A[7:0]
                    sd_ba <= wa[9:8]; sd_a <= {1'b1, 2'b00, wa[7:0]};
                    if (we_r) begin
                        cmd <= C_WRITE; dq_oe <= 1'b1;
                        dq_o <= by_r ? {4{wd_r[7:0]}} : {2{wd_r}};
                        sd_dqm <= by_r ? ~(4'b0001 << a_r[1:0]) : (a_r[1] ? 4'b0011 : 4'b1100);
                    end else cmd <= C_READ;
                    st <= S_W1;
                end
                S_W1: st <= S_W2;
                S_W2: st <= S_W3;
                S_W3: st <= S_FIN;
                S_FIN: begin
                    rdata <= a_r[1] ? dq_i[31:16] : dq_i[15:0];
                    done <= 1'b1; st <= S_DONE;
                end
                S_DONE: if (!req_s[1]) begin done <= 1'b0; st <= S_IDLE; end
                default: st <= S_IDLE;
            endcase
        end
    end
    // (the row of the ACTIVATE is addr[19:12]: a[17:10] with a = addr[19:2]; the bank is addr[11:10] = a[9:8])
    reg [1:0] ack_s;
    always @(posedge clk_c) ack_s <= {ack_s[0], done};
    assign ack = ack_s[1];
endmodule
