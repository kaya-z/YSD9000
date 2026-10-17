// ============================================================
// YSD9000_poc  fpga/rtl/tn9k_pll.v
// Version : 0.2.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
//   0.2.0  2026-10-17  FAST parameter: 4 MHz CPU clock (72 MHz / 18) as in the specification, or 33.75 MHz.
// ============================================================
// Tang Nano 9K: 27 MHz -> the PSRAM clock and the CPU / SoC clock (CLKOUT / SDIV, synchronous to it)
//   FAST = 0 (the normal build, the clock of the specification):  72 MHz (27 x 8 / 3, VCO 576 MHz) / 18 = 4 MHz
//   FAST = 1:  67.5 MHz (27 x 5 / 2, VCO 540 MHz) / 2 = 33.75 MHz
// and the same PSRAM clock shifted by 90 degrees for the PSRAM clock pin.
// (The PSRAM of the board does not work at 81 MHz; 54 / 67.5 / 74.25 MHz were measured good by the author of the controller test.)
module tn9k_pll #(parameter FAST = 0) (
    input  wire clkin,
    output wire clkout,
    output wire clkoutp,
    output wire clkoutd,            // CLKOUT / SDIV: 4 MHz (FAST = 0) or 33.75 MHz (FAST = 1): the CPU and the SoC
    output wire lock
);
    wire gnd = 1'b0;
    wire vcc = 1'b1;
    wire clkoutd3;
    rPLL #(
        .FCLKIN("27"),
        .DYN_IDIV_SEL("false"), .IDIV_SEL(FAST ? 1 : 2),
        .DYN_FBDIV_SEL("false"), .FBDIV_SEL(FAST ? 4 : 7),
        .DYN_ODIV_SEL("false"), .ODIV_SEL(8),
        .PSDA_SEL("0100"), .DYN_DA_EN("false"), .DUTYDA_SEL("1000"),
        .CLKOUT_FT_DIR(1'b1), .CLKOUTP_FT_DIR(1'b1), .CLKOUT_DLY_STEP(0), .CLKOUTP_DLY_STEP(0),
        .CLKFB_SEL("internal"), .DYN_SDIV_SEL(FAST ? 2 : 18)
    ) rpll_inst (
        .CLKOUT(clkout), .LOCK(lock), .CLKOUTP(clkoutp), .CLKOUTD(clkoutd), .CLKOUTD3(clkoutd3),
        .RESET(gnd), .RESET_P(gnd), .CLKIN(clkin), .CLKFB(gnd),
        .FBDSEL({6{gnd}}), .IDSEL({6{gnd}}), .ODSEL({6{gnd}}),
        .PSDA({4{gnd}}), .DUTYDA({4{gnd}}), .FDLY({4{vcc}})
    );
endmodule
