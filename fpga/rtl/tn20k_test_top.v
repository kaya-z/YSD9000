// ============================================================
// YSD9000_poc  fpga/rtl/tn20k_test_top.v
// Version : 0.1.1
// Date    : 2026-11-28
// History :
//   0.1.1  2026-11-28  No SD pins in this design (pins not yet checked against the schematic).
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// Tang Nano 20K board test (tn20k_memtest.v): the LEDs, the UART and the SDRAM without the CPU.  Built by `TEST=1 sh fpga/scripts/build20k.sh` (make fpga20-test).
// The SD card pins are not used (their numbers are not checked against the schematic: nothing is driven on them); uart_rx is not used.
`include "tn20k_cfg.vh"
module tn20k_test_top (
    input  wire        sys_clk,
    input  wire        uart_rx,
    output wire        uart_tx,
    output wire [5:0]  led,
    output wire        O_sdram_clk,
    output wire        O_sdram_cke,
    output wire        O_sdram_cs_n,
    output wire        O_sdram_cas_n,
    output wire        O_sdram_ras_n,
    output wire        O_sdram_wen_n,
    output wire [3:0]  O_sdram_dqm,
    output wire [10:0] O_sdram_addr,
    output wire [1:0]  O_sdram_ba,
    inout  wire [31:0] IO_sdram_dq
);
`ifdef CPU_FAST
    localparam FAST = 1'b1;                  // SDRAM 67.5 MHz
`else
    localparam FAST = 1'b0;                  // SDRAM 72 MHz (the 4 MHz CPU clock of the specification)
`endif
    wire clk67, clk_p, clk33, locked;
    tn20k_pll #(.PSDA(`SDRAM_PSDA), .FAST(FAST)) pll (.clkin(sys_clk), .clkout(clk67), .clkoutp(clk_p), .clkoutd(clk33), .lock(locked));
    reg [1:0] rst67 = 2'b00;
    always @(posedge clk67) rst67 <= {rst67[0], locked};
    wire rst_n = rst67[1];
    wire dq_oe;
    wire [31:0] dq_o;
    wire [5:0] led_on;
    tn20k_memtest #(.INIT_CLKS(FAST ? 13500 : 14400), .BAUD_DIV(FAST ? 7031 : 7500), .TICK_CLKS(FAST ? 67500000 : 72000000)) mt (.clk(clk67), .rst_n(rst_n), .locked(locked), .sd_cke(O_sdram_cke), .sd_cs_n(O_sdram_cs_n), .sd_ras_n(O_sdram_ras_n), .sd_cas_n(O_sdram_cas_n),
        .sd_we_n(O_sdram_wen_n), .sd_dqm(O_sdram_dqm), .sd_a(O_sdram_addr), .sd_ba(O_sdram_ba), .dq_o(dq_o), .dq_oe(dq_oe), .dq_i(IO_sdram_dq), .led(led_on), .tx(uart_tx));
    assign IO_sdram_dq = dq_oe ? dq_o : 32'bz;
    assign O_sdram_clk = clk_p;
    assign led = ~led_on;
endmodule
