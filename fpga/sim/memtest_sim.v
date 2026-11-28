// ============================================================
// YSD9000_poc  fpga/sim/memtest_sim.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// tn20k_memtest.v on the SDRAM model (sdram_model.v) for tb_memtest.cpp.  `fault` flips DQ10 of every read (a wrong wire on the board): the test must report errors.
module memtest_sim #(
    parameter AW = 11, BW = 8, BAUD_DIV = 20, TICK_CLKS = 300000, CHASE_CLKS = 2000
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        fault,
    output wire        tx,
    output wire [5:0]  led,
    output wire [31:0] sdram_errors
);
    wire sd_cke, sd_cs_n, sd_ras_n, sd_cas_n, sd_we_n, dq_oe, m_oe;
    wire [3:0] sd_dqm;
    wire [10:0] sd_a;
    wire [1:0] sd_ba;
    wire [31:0] dq_o, m_o;
    wire [31:0] dq_bus = dq_oe ? dq_o : (m_oe ? m_o : 32'hFFFFFFFF);
    wire [31:0] dq_seen = dq_bus ^ (fault ? 32'h00000400 : 32'h0);
    tn20k_memtest #(.AW(AW), .BW(BW), .INIT_CLKS(2000), .BAUD_DIV(BAUD_DIV), .TICK_CLKS(TICK_CLKS), .CHASE_CLKS(CHASE_CLKS)) mt (
        .clk(clk), .rst_n(rst_n), .locked(1'b1), .sd_cke(sd_cke), .sd_cs_n(sd_cs_n), .sd_ras_n(sd_ras_n), .sd_cas_n(sd_cas_n), .sd_we_n(sd_we_n),
        .sd_dqm(sd_dqm), .sd_a(sd_a), .sd_ba(sd_ba), .dq_o(dq_o), .dq_oe(dq_oe), .dq_i(dq_seen), .led(led), .tx(tx));
    sdram_model mdl (.clk(clk), .cs_n(sd_cs_n), .ras_n(sd_ras_n), .cas_n(sd_cas_n), .we_n(sd_we_n), .dqm(sd_dqm), .a(sd_a), .ba(sd_ba),
                     .dq_i(dq_bus), .dq_o(m_o), .dq_oe(m_oe), .errors(sdram_errors));
endmodule
