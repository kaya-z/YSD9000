// ============================================================
// YSD9000_poc  fpga/rtl/tn20k_clktest_top.v
// Version : 0.2.0
// Date    : 2026-11-28
// History :
//   0.2.0  2026-11-28  A text line instead of a stream of "U" (the same kind of UART output as tn20k_memtest.v, which the board's UART bridge receives).
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// Clock test of the Tang Nano 20K: the UART line (9600 8N1) prints "CLK33 OK" or "CLK67 OK" (one line per 0.1 s) timed by one of the PLL outputs: CLKSEL = 0: the CPU clock
// (CLKOUTD, 33.75 MHz: divisor 3516), 1: CLKOUT (67.5 MHz: 7031).  LEDs: 0 blinks (about 1 s), 1 PLL locked.
`include "tn20k_cfg.vh"
module tn20k_clktest_top #(parameter CLKSEL = `CLKSEL) (
    input  wire sys_clk,
    input  wire uart_rx,
    output reg  uart_tx,
    output wire [5:0] led
);
    wire clk67, clk_p, clk33, locked;
    tn20k_pll #(.PSDA(`SDRAM_PSDA)) pll (.clkin(sys_clk), .clkout(clk67), .clkoutp(clk_p), .clkoutd(clk33), .lock(locked));
    wire clk = CLKSEL ? clk67 : clk33;
    localparam [15:0] DIV = CLKSEL ? 16'd7031 : 16'd3516;
    wire [8*10-1:0] msg = CLKSEL ? "CLK67 OK\r\n" : "CLK33 OK\r\n";
    reg [15:0] c = 16'd0;
    reg [3:0]  bi = 4'd0;
    reg [3:0]  ci = 4'd0;
    reg [9:0]  sh = 10'h3FF;
    reg [26:0] hb = 27'd0;
    reg [23:0] gap = 24'd0;
    initial uart_tx = 1'b1;
    always @(posedge clk) begin
        hb <= hb + 27'd1;
        uart_tx <= sh[0];
        if (c == DIV - 16'd1) begin
            c <= 16'd0;
            sh <= {1'b1, sh[9:1]};
            if (bi == 4'd9) begin
                bi <= 4'd0;
                if (ci == 4'd9) begin ci <= 4'd0; sh <= 10'h3FF; end                          // the line is over: idle for a while
                else begin ci <= ci + 4'd1; sh <= {1'b1, msg[8*10-1 - 8*(ci + 4'd1) -: 8], 1'b0}; end
            end else bi <= bi + 4'd1;
        end else c <= c + 16'd1;
    end
    assign led = ~{4'd0, locked, hb[CLKSEL ? 26 : 25]};
endmodule
