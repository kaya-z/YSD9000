// 27 MHz crystal; the PLL makes 67.5 MHz and the same clock shifted by 90 degrees (the PSRAM clock pin)
create_clock -name sys_clk -period 37.037 -waveform {0 18.518} [get_ports {sys_clk}]
create_generated_clock -name clk67 -source [get_ports {sys_clk}] -master_clock sys_clk -multiply_by 5 -divide_by 2 [get_pins {pll/rpll_inst/CLKOUT}]
create_generated_clock -name clk34 -source [get_ports {sys_clk}] -master_clock sys_clk -multiply_by 5 -divide_by 4 [get_pins {pll/rpll_inst/CLKOUTD}]
create_generated_clock -name clk67p -source [get_ports {sys_clk}] -master_clock sys_clk -multiply_by 5 -divide_by 2 -phase 90 [get_pins {pll/rpll_inst/CLKOUTP}]
