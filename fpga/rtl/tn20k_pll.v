// ============================================================
// YSD9000_poc  fpga/rtl/tn20k_pll.v
// Version : 0.2.0
// Date    : 2026-11-28
// History :
//   0.2.0  2026-11-28  Parameter FAST: 0 = the 4 MHz CPU clock of the specification (72 MHz / 18, as the Tang Nano 9K: the default), 1 = 33.75 MHz (67.5 MHz / 2).
//   0.1.1  2026-11-28  Any PSDA (22.5 degrees per step), not only 0 / 90 / 180 / 270.
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// Tang Nano 20K: 27 MHz -> 67.5 MHz (the SDRAM controller: 27 x 5 / 2, VCO 540 MHz), 33.75 MHz (the CPU and the SoC: CLKOUT / 2, synchronous to it) and a copy of the
// 67.5 MHz clock for the clock pin of the SDRAM (CLKOUTP; its phase is PSDA, 22.5 degrees per step).  Measured on a board with fpga/rtl/tn20k_memtest.v: the SDRAM is error free from 112.5 to 337.5 degrees (0101 .. 1111), marginal at 67.5 / 90 degrees and wrong at 0 / 45 degrees or less: the default is the middle, 225 degrees (1010).  The same settings as the PLL of the Tang Nano 9K (tn9k_pll.v, FAST).
// FAST = 0: 27 x 8 / 3 = 72 MHz (VCO 576 MHz) for the SDRAM controller and the CLKOUTD = CLKOUT / 18 = 4 MHz.  The phase window of the SDRAM pin at 72 MHz is to be measured (the 225 degrees below is that of 67.5 MHz).
module tn20k_pll #(parameter [3:0] PSDA = 4'b1010, parameter FAST = 1'b0) (
    input  wire clkin,
    output wire clkout,             // 72 MHz (FAST = 0) or 67.5 MHz
    output wire clkoutp,            // the same, shifted by PSDA: the SDRAM clock pin
    output wire clkoutd,            // 4 MHz (FAST = 0) or 33.75 MHz: the CPU and the SoC
    output wire lock
);
    localparam PSDA_STR = (PSDA == 4'b0000) ? "0000" : (PSDA == 4'b0001) ? "0001" : (PSDA == 4'b0010) ? "0010" : (PSDA == 4'b0011) ? "0011" :
                          (PSDA == 4'b0100) ? "0100" : (PSDA == 4'b0101) ? "0101" : (PSDA == 4'b0110) ? "0110" : (PSDA == 4'b0111) ? "0111" :
                          (PSDA == 4'b1000) ? "1000" : (PSDA == 4'b1001) ? "1001" : (PSDA == 4'b1010) ? "1010" : (PSDA == 4'b1011) ? "1011" :
                          (PSDA == 4'b1100) ? "1100" : (PSDA == 4'b1101) ? "1101" : (PSDA == 4'b1110) ? "1110" : "1111";   // (literal strings: a vector built from the bits was not taken as a string by the tool: every build had phase 0)
    wire gnd = 1'b0;
    wire vcc = 1'b1;
    wire clkoutd3;
    rPLL #(
        .FCLKIN("27"),
        .DYN_IDIV_SEL("false"), .IDIV_SEL(FAST ? 1 : 2),
        .DYN_FBDIV_SEL("false"), .FBDIV_SEL(FAST ? 4 : 7),
        .DYN_ODIV_SEL("false"), .ODIV_SEL(8),
        .PSDA_SEL(PSDA_STR), .DYN_DA_EN("false"), .DUTYDA_SEL("1000"),
        .CLKOUT_FT_DIR(1'b1), .CLKOUTP_FT_DIR(1'b1), .CLKOUT_DLY_STEP(0), .CLKOUTP_DLY_STEP(0),
        .CLKFB_SEL("internal"), .DYN_SDIV_SEL(FAST ? 2 : 18), .DEVICE("GW2AR-18C")
    ) rpll_inst (
        .CLKOUT(clkout), .LOCK(lock), .CLKOUTP(clkoutp), .CLKOUTD(clkoutd), .CLKOUTD3(clkoutd3),
        .RESET(gnd), .RESET_P(gnd), .CLKIN(clkin), .CLKFB(gnd),
        .FBDSEL({6{gnd}}), .IDSEL({6{gnd}}), .ODSEL({6{gnd}}),
        .PSDA({4{gnd}}), .DUTYDA({4{gnd}}), .FDLY({4{vcc}})
    );
endmodule
