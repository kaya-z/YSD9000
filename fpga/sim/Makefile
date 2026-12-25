# ============================================================
# YSD9000_poc  fpga/sim/Makefile
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.2.1  2026-12-25  soc_sdh4, soc_sdh40 (the Tang Nano 20K at 4 MHz, with and without the prefetch).
#   0.2.0  2026-12-08  lcd (unit test of ysd8009_lcd.v), soc_lcd (the SoC with the SPI panel).
#   0.1.0  2026-10-25  soc_psf (the folded boot ROM of the board).
#   0.1.0  2026-10-12  Initial release.
#   0.1.0  2026-10-24  soc_nh, soc_baud_nh: the same models without the HDMI screen (ysd_soc.v HDMI = 0).
# ============================================================
RTL = ../rtl
BUILD = ../../build/fpga
VFLAGS = --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -CFLAGS -O2 -Mdir
all: $(BUILD)/cpu/Vysd9000_cpu
$(BUILD)/cpu/Vysd9000_cpu: $(RTL)/ysd9000_cpu.v tb_cpu.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME \
	  -CFLAGS -O2 --top-module ysd9000_cpu -Mdir $(BUILD)/cpu $(abspath $(RTL))/ysd9000_cpu.v $(CURDIR)/tb_cpu.cpp -o Vysd9000_cpu

# the whole SoC (UART at 60 clocks per bit to keep the simulation short)
SOC_SRC = $(addprefix $(abspath $(RTL))/,ysd_soc.v ysd9000_cpu.v ysd8001.v ysd8002.v ysd8004.v ysd8007.v ysd8008.v ysd8008_scan.v ysd8003.v ysd8003_spi.v ysd8005.v ysd8005_term.v ysd8005_video.v ysd8005_tmds.v ysd8005_decode.v ysd8005_glyph.v ysd8005_xfer.v)
soc: $(BUILD)/soc/Vysd_soc
# the same without the HDMI screen (parameter HDMI = 0): about twice as fast; for the tests that do not look at the screen
soc_nh: $(BUILD)/soc_nh/Vysd_soc
soc_baud_nh: $(BUILD)/soc_baud_nh/Vysd_soc
soc_full: $(BUILD)/soc_full/Vysd_soc
$(BUILD)/soc/Vysd_soc: $(SOC_SRC) tb_soc.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME \
	  -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT -CFLAGS -O2 -I$(abspath $(RTL)) --top-module ysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -Mdir $(BUILD)/soc $(SOC_SRC) $(CURDIR)/tb_soc.cpp -o Vysd_soc
$(BUILD)/soc_nh/Vysd_soc: $(SOC_SRC) tb_soc.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME \
	  -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT -CFLAGS -O2 -I$(abspath $(RTL)) --top-module ysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -GHDMI=1\'b0 -CFLAGS -DNOHDMI -Mdir $(BUILD)/soc_nh $(SOC_SRC) $(CURDIR)/tb_soc.cpp -o Vysd_soc

# the SoC with the RAM path of the board (psram_if, arbiter, model of the PSRAM controller; the PSRAM clock is 18 x the CPU clock): the memory timing of the board (docs/MEMTIMING.md)
PS_SRC = $(addprefix $(abspath $(RTL))/,ysd_soc.v ysd9000_cpu.v ysd8001.v ysd8002.v ysd8004.v ysd8007.v ysd8008.v ysd8008_scan.v ysd8003.v ysd8003_spi.v ysd8005.v ysd8005_term.v ysd8005_video.v ysd8005_tmds.v ysd8005_decode.v ysd8005_glyph.v ysd8005_xfer.v psram_if.v ysd_psram_arb.v) $(CURDIR)/psram_model.v $(CURDIR)/soc_ps.v
soc_ps: $(BUILD)/soc_ps/Vysd_soc
soc_ps0: $(BUILD)/soc_ps0/Vysd_soc
$(BUILD)/soc_ps/Vysd_soc: $(PS_SRC) tb_ps.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT \
	  -I$(abspath $(RTL)) --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b0 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -Mdir $(BUILD)/soc_ps $(PS_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc
# the same with the folded boot ROM of the board (8 KB: pages 0 and 7; +rom=build/fpga/bootrom_fpga.mem is the ROM of the FPGA build, with the memory check)
soc_psf: $(BUILD)/soc_psf/Vysd_soc
$(BUILD)/soc_psf/Vysd_soc: $(PS_SRC) tb_ps.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT \
	  -I$(abspath $(RTL)) --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b1 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -Mdir $(BUILD)/soc_psf $(PS_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc
# the same without the prefetch of the CPU: the numbers that fpga/timing/tn9k.tim describes exactly
$(BUILD)/soc_ps0/Vysd_soc: $(PS_SRC) tb_ps.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT \
	  -I$(abspath $(RTL)) --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b0 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -GCPU_PREFETCH=1\'b0 -GRAM_SEQ=1\'b0 -Mdir $(BUILD)/soc_ps0 $(PS_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc

# the same SoC with the UART of the board (BAUD_RST 416 = 9600 baud at 4 MHz; tb_soc -b 417 -g 0): the receive tests at the real character rate
soc_baud: $(BUILD)/soc_baud/Vysd_soc
$(BUILD)/soc_baud/Vysd_soc: $(SOC_SRC) tb_soc.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME \
	  -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT -CFLAGS -O2 -I$(abspath $(RTL)) --top-module ysd_soc -GBAUD_RST=16\'d416 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -Mdir $(BUILD)/soc_baud $(SOC_SRC) $(CURDIR)/tb_soc.cpp -o Vysd_soc
$(BUILD)/soc_baud_nh/Vysd_soc: $(SOC_SRC) tb_soc.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME \
	  -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT -CFLAGS -O2 -I$(abspath $(RTL)) --top-module ysd_soc -GBAUD_RST=16\'d416 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -GHDMI=1\'b0 -CFLAGS -DNOHDMI -Mdir $(BUILD)/soc_baud_nh $(SOC_SRC) $(CURDIR)/tb_soc.cpp -o Vysd_soc

# the same SoC with the full 32 KB boot ROM (the bare-metal conformance tests are linked into the whole ROM; the board and `soc` have the 8 KB folded ROM)
$(BUILD)/soc_full/Vysd_soc: $(SOC_SRC) tb_soc.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME \
	  -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT -I$(abspath $(RTL)) --top-module ysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b0 -GNPU=1\'b1 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -Mdir $(BUILD)/soc_full $(SOC_SRC) $(CURDIR)/tb_soc.cpp -o Vysd_soc

# the SoC with the RAM path of the Tang Nano 20K (docs/FPGA20K.md): sdram_if.v, a model of the SDRAM (sdram_model.v), 2 x the CPU clock for the SDRAM (tb_ps -R 2), the NPU, no HDMI screen
SD_SRC = $(addprefix $(abspath $(RTL))/,ysd_soc.v ysd9000_cpu.v ysd8001.v ysd8002.v ysd8004.v ysd8007.v ysd8008.v ysd8008_scan.v ysd8003.v ysd8003_spi.v ysd8005.v ysd8005_term.v ysd8005_video.v ysd8005_tmds.v ysd8005_decode.v ysd8005_glyph.v ysd8005_xfer.v sdram_if.v) $(CURDIR)/sdram_model.v $(CURDIR)/soc_sd.v
soc_sd: $(BUILD)/soc_sd/Vysd_soc
$(BUILD)/soc_sd/Vysd_soc: $(SD_SRC) tb_ps.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT \
	  -I$(abspath $(RTL)) --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b0 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -Mdir $(BUILD)/soc_sd $(SD_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc
# the same with the folded 8 KB boot ROM of the board: the OS boots from the SD card image (the RAM of the machine is in the SDRAM model)
soc_sdf: $(BUILD)/soc_sdf/Vysd_soc
$(BUILD)/soc_sdf/Vysd_soc: $(SD_SRC) tb_ps.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT \
	  -I$(abspath $(RTL)) --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b1 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -Mdir $(BUILD)/soc_sdf $(SD_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc

# the RAM path of the Tang Nano 20K with the HDMI screen (soc_sdh.v): psram_if, the arbiter, sdram_ctl, the SDRAM model, the kanji loader with a model of the SPI flash (build/fpga/kanji.hex);
# `tb_ps -R 2 -screen FILE` writes the screen.  ROM_FOLD = 0 for the conformance tests
SDH_SRC = $(addprefix $(abspath $(RTL))/,ysd_soc.v ysd9000_cpu.v ysd8001.v ysd8002.v ysd8004.v ysd8007.v ysd8003.v ysd8003_spi.v ysd8005.v ysd8005_term.v ysd8005_video.v ysd8005_tmds.v ysd8005_decode.v ysd8005_glyph.v ysd8005_xfer.v ysd8005_loader.v ysd8008.v ysd8008_scan.v psram_if.v ysd_sdram_arb.v sdram_ctl.v) $(CURDIR)/sdram_model.v $(CURDIR)/spiflash_model.v $(CURDIR)/soc_sdh.v
soc_sdh: $(BUILD)/soc_sdh/Vysd_soc
$(BUILD)/soc_sdh/Vysd_soc: $(SDH_SRC) tb_ps.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT \
	  -I$(abspath $(RTL)) --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b0 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -CFLAGS -DHAS_SCREEN -Mdir $(BUILD)/soc_sdh $(SDH_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc

# the Tang Nano 20K as the board runs it at 4 MHz (soc_sdh with the CPU of the 4 MHz build; `tb_ps -R 18`): soc_sdh4; soc_sdh40 = the same without the prefetch
# (the numbers that fpga/timing/tn20k.tim describes, docs/MEMTIMING.md)
SDH4_FLAGS = --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT \
	  -I$(abspath $(RTL)) --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b0 -GCPU_MERGE=1\'b1 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -CFLAGS -DHAS_SCREEN
soc_sdh4: $(BUILD)/soc_sdh4/Vysd_soc
soc_sdh40: $(BUILD)/soc_sdh40/Vysd_soc
$(BUILD)/soc_sdh4/Vysd_soc: $(SDH_SRC) tb_ps.cpp
	verilator $(SDH4_FLAGS) -GCPU_PREFETCH=1\'b1 -Mdir $(BUILD)/soc_sdh4 $(SDH_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc
$(BUILD)/soc_sdh40/Vysd_soc: $(SDH_SRC) tb_ps.cpp
	verilator $(SDH4_FLAGS) -GCPU_PREFETCH=1\'b0 -Mdir $(BUILD)/soc_sdh40 $(SDH_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc

# the SPI panel (ILI9341, docs/YSD8009.md): `make -C fpga/sim lcd` = the unit test of ysd8009_lcd.v (build/fpga/lcd/Vtb_lcd prints tb_lcd PASS);
# soc_lcd = the SoC with the panel in place of the HDMI screen (the 20K RAM path without the kanji loader; the model of the panel writes the frames: +lcdfile=NAME.ppm)
lcd: $(BUILD)/lcd/Vtb_lcd
$(BUILD)/lcd/Vtb_lcd: $(RTL)/ysd8009_lcd.v tb_lcd.v
	verilator --binary --timing -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-INITIALDLY -Wno-STMTDLY -Wno-TIMESCALEMOD \
	  --top-module tb_lcd -Mdir $(BUILD)/lcd $(abspath $(RTL))/ysd8009_lcd.v $(CURDIR)/tb_lcd.v -o Vtb_lcd
LCD_SRC = $(addprefix $(abspath $(RTL))/,ysd_soc.v ysd9000_cpu.v ysd8001.v ysd8002.v ysd8004.v ysd8007.v ysd8003.v ysd8003_spi.v ysd8005.v ysd8005_term.v ysd8005_video.v ysd8005_tmds.v ysd8005_decode.v ysd8005_glyph.v ysd8005_xfer.v ysd8005_loader.v ysd8008.v ysd8008_scan.v ysd8009_lcd.v ysd8009_txt.v psram_if.v ysd_sdram_arb.v sdram_ctl.v) $(CURDIR)/sdram_model.v $(CURDIR)/spiflash_model.v $(CURDIR)/soc_lcd.v
soc_lcd: $(BUILD)/soc_lcd/Vysd_soc
$(BUILD)/soc_lcd/Vysd_soc: $(LCD_SRC) tb_ps.cpp
	verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT -Wno-TIMESCALEMOD \
	  -I$(abspath $(RTL)) --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b0 \
	  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" -Mdir $(BUILD)/soc_lcd $(LCD_SRC) $(CURDIR)/tb_ps.cpp -o Vysd_soc

# the board test of the Tang Nano 20K (tn20k_memtest.v: LEDs, UART, SDRAM) on the SDRAM model: build/fpga/memtest/Vmemtest_sim [-F] (-F: a wrong DQ line)
MT_SRC = $(addprefix $(abspath $(RTL))/,tn20k_memtest.v sdram_ctl.v) $(CURDIR)/sdram_model.v $(CURDIR)/memtest_sim.v
memtest: $(BUILD)/memtest/Vmemtest_sim
$(BUILD)/memtest/Vmemtest_sim: $(MT_SRC) tb_memtest.cpp
	verilator --cc --exe --build -O2 -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-CASEINCOMPLETE \
	  -I$(abspath $(RTL)) --top-module memtest_sim -Mdir $(BUILD)/memtest $(MT_SRC) $(CURDIR)/tb_memtest.cpp -o Vmemtest_sim
