// ============================================================
// YSD9000_poc  fpga/rtl/tn20k_pll.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// Tang Nano 20K: 27 MHz -> 67.5 MHz (the SDRAM controller: 27 x 5 / 2, VCO 540 MHz), 33.75 MHz (the CPU and the SoC: CLKOUT / 2, synchronous to it) and a copy of the
// 67.5 MHz clock for the clock pin of the SDRAM (CLKOUTP; its phase is PSDA, 22.5 degrees per step: "0000" = in phase with the controller, which is the right
// choice when the SDRAM samples the commands at the next edge; tune it on the board if the SDRAM does not work).  The same settings as the PLL of the Tang Nano 9K (tn9k_pll.v, FAST).
module tn20k_pll #(parameter [3:0] PSDA = 4'b0000) (
    input  wire clkin,
    output wire clkout,             // 67.5 MHz
    output wire clkoutp,            // 67.5 MHz, shifted by PSDA: the SDRAM clock pin
    output wire clkoutd,            // 33.75 MHz
    output wire lock
);
    wire gnd = 1'b0;
    wire vcc = 1'b1;
    wire clkoutd3;
    rPLL #(
        .FCLKIN("27"),
        .DYN_IDIV_SEL("false"), .IDIV_SEL(1),
        .DYN_FBDIV_SEL("false"), .FBDIV_SEL(4),
        .DYN_ODIV_SEL("false"), .ODIV_SEL(8),
        .PSDA_SEL(PSDA == 4'b0000 ? "0000" : PSDA == 4'b0100 ? "0100" : PSDA == 4'b1000 ? "1000" : "1100"), .DYN_DA_EN("false"), .DUTYDA_SEL("1000"),
        .CLKOUT_FT_DIR(1'b1), .CLKOUTP_FT_DIR(1'b1), .CLKOUT_DLY_STEP(0), .CLKOUTP_DLY_STEP(0),
        .CLKFB_SEL("internal"), .DYN_SDIV_SEL(2)
    ) rpll_inst (
        .CLKOUT(clkout), .LOCK(lock), .CLKOUTP(clkoutp), .CLKOUTD(clkoutd), .CLKOUTD3(clkoutd3),
        .RESET(gnd), .RESET_P(gnd), .CLKIN(clkin), .CLKFB(gnd),
        .FBDSEL({6{gnd}}), .IDSEL({6{gnd}}), .ODSEL({6{gnd}}),
        .PSDA({4{gnd}}), .DUTYDA({4{gnd}}), .FDLY({4{vcc}})
    );
endmodule
