// ============================================================
// YSD9000_poc  fpga/sim/psram_model.v
// Version : 0.1.0
// Date    : 2026-10-20
// History :
//   0.1.0  2026-10-25  +jit=N: N percent of the accesses take 3 clocks longer.
//   0.1.0  2026-10-20  Initial release.
// ============================================================
// A behavioural model of vendor/psram/psram_controller.v for Verilator (same module name and ports; the pins are not driven): the timing of the user side
// is that of the real controller at 1x latency (psram_controller.v header: read 12 cycles, write 7 cycles; the 2x latency that happens in about 0.05% of
// the accesses is not modelled).  `busy` rises one clock after the request and falls when the access is done; a read has its data in `dout` then.
// The memory is the RAM of the board's address range 00000-7FFFF (512 KB); anything above reads FFFF (the kanji image is not there in the model).
module PsramController #(
    parameter FREQ = 72_000_000,
    parameter LATENCY = 3
) (
    input  wire        clk,
    input  wire        clk_p,
    input  wire        resetn,
    input  wire        read,
    input  wire        write,
    input  wire [21:0] addr,
    input  wire [15:0] din,
    input  wire        byte_write,
    output reg  [15:0] dout,
    output wire        busy,
    output wire [1:0]  O_psram_ck,
    inout  wire [1:0]  IO_psram_rwds,
    inout  wire [15:0] IO_psram_dq,
    output wire [1:0]  O_psram_cs_n
);
    reg [15:0] mem [0:262143];
    reg        bsy;
    reg [4:0]  cnt;
    reg        op_w, op_b;
    reg [21:0] op_a;
    reg [15:0] op_d;
    integer    initc;
    integer    jit = 0;                 // +jit=N: N percent of the accesses take 3 clocks longer (the 2x latency of the real controller, much more often)
    integer    seed = 1;
    initial if (!$value$plusargs("jit=%d", jit)) jit = 0;
    assign busy = bsy;
    assign O_psram_ck = 2'b00;
    assign O_psram_cs_n = 2'b11;
    always @(posedge clk) begin
        if (!resetn) begin bsy <= 1'b1; cnt <= 5'd0; initc <= 64; end
        else if (initc != 0) begin initc <= initc - 1; if (initc == 1) bsy <= 1'b0; end       // (the real controller initialises for 150 us)
        else if (!bsy) begin
            if (read || write) begin
                bsy <= 1'b1; op_w <= write; op_b <= byte_write; op_a <= addr; op_d <= din;
                cnt <= (write ? 5'd7 : 5'd12) + ((jit != 0 && ($urandom % 100) < jit) ? 5'd3 : 5'd0);
            end
        end else begin
            cnt <= cnt - 1'b1;
            if (cnt == 5'd1) begin
                bsy <= 1'b0;
                if (op_a[21:19] == 3'b000) begin
                    if (op_w) begin
                        if (op_b) begin
                            if (op_a[0]) mem[op_a[18:1]][15:8] <= op_d[15:8]; else mem[op_a[18:1]][7:0] <= op_d[7:0];
                        end else mem[op_a[18:1]] <= op_d;
                    end else dout <= mem[op_a[18:1]];
                end else if (!op_w) dout <= 16'hFFFF;
            end
        end
    end
endmodule
