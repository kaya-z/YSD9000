// ============================================================
// YSD9000_poc  fpga/rtl/sdram_ctl.v
// Version : 0.3.1
// Date    : 2026-11-29
// History :
//   0.3.1  2026-11-29  The bank (ab_r) and the byte mask of a write (dqm_r) are made when the request is taken, not from a_r at every use (shorter paths; the same result).
//   0.3.0  2026-11-28  Wide access (input wide): a whole 32 bit word, written with the byte enables be (din32) or read into dout32 (the GPU YSD8008 and the picture read).  wide = 0: unchanged.
//   0.1.0  2026-11-28  Initial release (Tang Nano 20K, with the HDMI screen).
//   0.2.0  2026-11-28  Parameter OPEN: the row of a bank stays open after an access (a hit needs no ACTIVATE: 5 clocks instead of 7; another row of the bank: PRECHARGE + ACTIVATE: 10); the refresh precharges all banks first.
// ============================================================
// The 32 bit SDR SDRAM of the Tang Nano 20K as the "controller" of the PSRAM arbiter (ysd_psram_arb.v): the interface of the PSRAM controller of the Tang Nano 9K
// (vendor/psram): rd / wr are one-clock pulses with addr (a byte address, 22 bits = 4 MB of the 8 MB), din and bw (byte write: the byte is din[7:0] for an even
// address, din[15:8] for an odd one), busy is high from the clock after the pulse until the access is done (and during the initialisation), dout is the 16 bit word at the
// address (the even byte in the low half) when busy falls.  One access = one RAS-CAS cycle with auto precharge (burst length 1, CAS latency 2): 7 clocks;
// a pulse that comes while a refresh runs is kept.  OPEN = 1: the rows stay open (no auto precharge): a hit is 5 clocks, a miss with another row open 10.  Address: a = addr[21:2] (20 bits): column a[7:0], bank a[9:8] ^ the folded row bits, row a[19:10]; the half is addr[1].
module sdram_ctl #(
    parameter INIT_CLKS = 13500,        // 200 us at 67.5 MHz
    parameter REF_CLKS  = 440,          // one auto refresh every 6.5 us at 67.5 MHz
    parameter OPEN      = 1             // 1: open rows (the refresh closes them); 0: every access is ACTIVATE, READ / WRITE with auto precharge
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        rd,
    input  wire        wr,
    input  wire [21:0] addr,
    input  wire [15:0] din,
    input  wire        bw,
    input  wire        wide,            // 1: the access is a whole 32 bit word (addr[1:0] ignored): written from din32 with the byte enables be, read into dout32 (dout is not changed)
    input  wire [31:0] din32,
    input  wire [3:0]  be,
    output reg  [15:0] dout,
    output reg  [31:0] dout32,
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
    reg        refdue, req_p, we_r, by_r, wd_r;
    reg [31:0] d32_r;
    reg [3:0]  be_r;
    reg [8:0]  rcnt;
    reg [21:0] a_r;
    reg [15:0] d_r;
    wire [19:0] wa = a_r[21:2];
    reg [3:0]  open_b;                      // bank b has an open row
    reg [9:0]  orow [0:3];
    reg  [1:0] ab_r;
    reg  [3:0] dqm_r;
    wire [1:0] ab_n = addr[11:10] ^ addr[13:12] ^ addr[15:14] ^ addr[17:16] ^ addr[19:18] ^ addr[21:20];
    wire [3:0] dqm_n = wide ? ~be : bw ? ~(4'b0001 << addr[1:0]) : (addr[1] ? 4'b0011 : 4'b1100);
    wire [1:0] ab = ab_r;                                                       // = a_r[11:10] ^ a_r[13:12] ^ ...   // the bank: bits 11:10 (a row of 1 KB per bank: the banks interleave) XOR the pairs of row bits (code and data in different frames fall into different banks)
    wire       hit = OPEN && open_b[ab] && (orow[ab] == a_r[21:12]);
    wire       anyopen = |open_b;
    // READ / WRITE of the request in a_r (the row is open): the column in A[7:0], A10 = 1 (auto precharge) only without OPEN
    task rw_cmd;
        begin
            sd_ba <= ab; sd_a <= {OPEN ? 1'b0 : 1'b1, 2'b00, wa[7:0]};
            if (we_r) begin
                cmd <= C_WRITE; dq_oe <= 1'b1;
                dq_o <= wd_r ? d32_r : by_r ? {4{a_r[0] ? d_r[15:8] : d_r[7:0]}} : {2{d_r}};
                sd_dqm <= dqm_r;
            end else cmd <= C_READ;
        end
    endtask
    always @(posedge clk) begin
        cmd <= C_NOP; sd_dqm <= 4'b0000; dq_oe <= 1'b0;
        if (!rst_n) begin
            open_b <= 4'b0000; st <= S_INIT; w <= INIT_CLKS; step <= 3'd0; refdue <= 1'b0; rcnt <= 9'd0; busy <= 1'b1; req_p <= 1'b0;
            sd_a <= 11'd0; sd_ba <= 2'd0; dq_o <= 32'd0;
        end else begin
            if (rcnt == REF_CLKS - 1) begin rcnt <= 9'd0; refdue <= 1'b1; end else rcnt <= rcnt + 9'd1;
            if (rd || wr) begin a_r <= addr; d_r <= din; by_r <= bw; we_r <= wr; wd_r <= wide; d32_r <= din32; be_r <= be; ab_r <= ab_n; dqm_r <= dqm_n; req_p <= 1'b1; busy <= 1'b1; end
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
                    if (refdue && anyopen) begin cmd <= C_PRE; sd_a <= 11'h400; sd_ba <= 2'd0; open_b <= 4'b0000; st <= S_WAIT; w <= 14'd2; nxt <= S_IDLE; end   // PRECHARGE ALL, then the refresh
                    else if (refdue) begin cmd <= C_REF; refdue <= 1'b0; st <= S_WAIT; w <= 14'd6; nxt <= S_IDLE; end
                    else if (req_p) begin
                        if (hit) begin rw_cmd; st <= S_W1; end                                   // the row is open: READ / WRITE at once
                        else if (OPEN && open_b[ab]) begin cmd <= C_PRE; sd_ba <= ab; sd_a <= 11'd0; open_b[ab] <= 1'b0; st <= S_WAIT; w <= 14'd2; nxt <= S_IDLE; end   // another row: close it first
                        else begin
                            cmd <= C_ACT; sd_ba <= ab; sd_a <= a_r[21:12];
                            if (OPEN) begin open_b[ab] <= 1'b1; orow[ab] <= a_r[21:12]; end
                            st <= S_RCD;
                        end
                    end
                end
                S_RCD: st <= S_RW;
                S_RW: begin rw_cmd; st <= S_W1; end
                S_W1: st <= S_W2;
                S_W2: st <= S_W3;
                S_W3: st <= S_FIN;
                S_FIN: begin
                    if (wd_r) dout32 <= dq_i; else dout <= a_r[1] ? dq_i[31:16] : dq_i[15:0];
                    req_p <= 1'b0; busy <= 1'b0; st <= S_IDLE;
                end
                default: st <= S_IDLE;
            endcase
        end
    end
endmodule
