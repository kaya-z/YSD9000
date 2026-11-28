// ============================================================
// YSD9000_poc  fpga/rtl/sdram_ctl.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release (Tang Nano 20K, with the HDMI screen).
// ============================================================
// The 32 bit SDR SDRAM of the Tang Nano 20K as the "controller" of the PSRAM arbiter (ysd_psram_arb.v): the interface of the PSRAM controller of the Tang Nano 9K
// (vendor/psram): rd / wr are one-clock pulses with addr (a byte address, 22 bits = 4 MB of the 8 MB), din and bw (byte write: the byte is din[7:0] for an even
// address, din[15:8] for an odd one), busy is high from the clock after the pulse until the access is done (and during the initialisation), dout is the 16 bit word at the
// address (the even byte in the low half) when busy falls.  One access = one RAS-CAS cycle with auto precharge (burst length 1, CAS latency 2): 7 clocks;
// a pulse that comes while a refresh runs is kept.  Address: a = addr[21:2] (20 bits): column a[7:0], bank a[9:8], row a[19:10]; the half is addr[1].
module sdram_ctl #(
    parameter INIT_CLKS = 13500,        // 200 us at 67.5 MHz
    parameter REF_CLKS  = 440           // one auto refresh every 6.5 us at 67.5 MHz
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        rd,
    input  wire        wr,
    input  wire [21:0] addr,
    input  wire [15:0] din,
    input  wire        bw,
    output reg  [15:0] dout,
    output reg         busy,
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
    localparam [3:0] S_INIT = 4'd0, S_WAIT = 4'd1, S_IDLE = 4'd2, S_RCD = 4'd3, S_RW = 4'd4, S_W1 = 4'd5, S_W2 = 4'd6, S_W3 = 4'd7, S_FIN = 4'd8;
    reg [3:0]  cmd = 4'b0111;               // (NOP from the power-up on)
    assign {sd_cs_n, sd_ras_n, sd_cas_n, sd_we_n} = cmd;
    assign sd_cke = 1'b1;
    reg [3:0]  st, nxt;
    reg [13:0] w;
    reg [2:0]  step;
    reg        refdue, req_p, we_r, by_r;
    reg [8:0]  rcnt;
    reg [21:0] a_r;
    reg [15:0] d_r;
    wire [19:0] wa = a_r[21:2];
    always @(posedge clk) begin
        cmd <= C_NOP; sd_dqm <= 4'b0000; dq_oe <= 1'b0;
        if (!rst_n) begin
            st <= S_INIT; w <= INIT_CLKS; step <= 3'd0; refdue <= 1'b0; rcnt <= 9'd0; busy <= 1'b1; req_p <= 1'b0;
            sd_a <= 11'd0; sd_ba <= 2'd0; dq_o <= 32'd0;
        end else begin
            if (rcnt == REF_CLKS - 1) begin rcnt <= 9'd0; refdue <= 1'b1; end else rcnt <= rcnt + 9'd1;
            if (rd || wr) begin a_r <= addr; d_r <= din; by_r <= bw; we_r <= wr; req_p <= 1'b1; busy <= 1'b1; end
            case (st)
                S_INIT: begin
                    if (w != 14'd0) w <= w - 14'd1;
                    else case (step)
                        3'd0: begin cmd <= C_PRE; sd_a <= 11'h400; sd_ba <= 2'd0; step <= 3'd1; st <= S_WAIT; w <= 14'd2; nxt <= S_INIT; end
                        3'd1: begin cmd <= C_REF; step <= 3'd2; st <= S_WAIT; w <= 14'd6; nxt <= S_INIT; end
                        3'd2: begin cmd <= C_REF; step <= 3'd3; st <= S_WAIT; w <= 14'd6; nxt <= S_INIT; end
                        3'd3: begin cmd <= C_MRS; sd_a <= 11'h020; sd_ba <= 2'd0; step <= 3'd4; st <= S_WAIT; w <= 14'd3; nxt <= S_INIT; end
                        default: begin busy <= req_p; refdue <= 1'b0; st <= S_IDLE; end
                    endcase
                end
                S_WAIT: if (w == 14'd0) st <= nxt; else w <= w - 14'd1;
                S_IDLE: begin
                    if (refdue) begin cmd <= C_REF; refdue <= 1'b0; st <= S_WAIT; w <= 14'd6; nxt <= S_IDLE; end
                    else if (req_p) begin
                        cmd <= C_ACT; sd_ba <= a_r[11:10]; sd_a <= a_r[21:12];
                        st <= S_RCD;
                    end
                end
                S_RCD: st <= S_RW;
                S_RW: begin
                    sd_ba <= wa[9:8]; sd_a <= {1'b1, 2'b00, wa[7:0]};
                    if (we_r) begin
                        cmd <= C_WRITE; dq_oe <= 1'b1;
                        dq_o <= by_r ? {4{a_r[0] ? d_r[15:8] : d_r[7:0]}} : {2{d_r}};
                        sd_dqm <= by_r ? ~(4'b0001 << a_r[1:0]) : (a_r[1] ? 4'b0011 : 4'b1100);
                    end else cmd <= C_READ;
                    st <= S_W1;
                end
                S_W1: st <= S_W2;
                S_W2: st <= S_W3;
                S_W3: st <= S_FIN;
                S_FIN: begin
                    dout <= a_r[1] ? dq_i[31:16] : dq_i[15:0];
                    req_p <= 1'b0; busy <= 1'b0; st <= S_IDLE;
                end
                default: st <= S_IDLE;
            endcase
        end
    end
endmodule
