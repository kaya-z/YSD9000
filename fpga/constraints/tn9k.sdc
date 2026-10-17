// 27 MHz crystal; the PLL makes 72 MHz (the PSRAM, and its 90 degree shifted copy for the clock pin) and 4 MHz (CPU / SoC: 72 / 18)
create_clock -name sys_clk -period 37.037 -waveform {0 18.518} [get_ports {sys_clk}]
create_generated_clock -name clk_ram -source [get_ports {sys_clk}] -master_clock sys_clk -multiply_by 8 -divide_by 3 [get_pins {pll/rpll_inst/CLKOUT}]
create_generated_clock -name clk_cpu -source [get_ports {sys_clk}] -master_clock sys_clk -multiply_by 4 -divide_by 27 [get_pins {pll/rpll_inst/CLKOUTD}]
create_generated_clock -name clk_ramp -source [get_ports {sys_clk}] -master_clock sys_clk -multiply_by 8 -divide_by 3 -phase 90 [get_pins {pll/rpll_inst/CLKOUTP}]
