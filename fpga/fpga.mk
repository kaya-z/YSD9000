# ============================================================
# YSD9000_poc  fpga/fpga.mk
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.1.0  2026-10-12  Initial release.
#   0.1.0  2026-11-28  fpga20-bit / fpga20-load / fpga20-test / fpga20-npu-img: the Tang Nano 20K (the board test of the LEDs, UART and SDRAM without a CPU: one bitstream per phase of the SDRAM clock pin, build/fpga/tn20k_test_PPPP/impl/pnr/ysd9000_tn20k_test_PPPP.fs; the NPU tests as kernel images).
#   0.1.0  2026-10-21  UART_WAIT 4 -> 5 and 33 -> 41: a turn of the wait loop takes about 62 clocks since the bus handshake is faster (it was 78).
#   0.1.0  2026-10-22  UART_WAIT 5 -> 7 and 41 -> 59: a turn of the wait loop takes 48 clocks since the CPU states are merged (it was 62): the wait is 5.5 s.
#   0.1.0  2026-10-22  UART_WAIT 7 -> 8 and 59 -> 50: a turn of the wait loop takes 42 clocks at 4 MHz since the CPU prefetches (it was 48); the 33.75 MHz build has no merged fetch and no prefetch (about 57).
#   0.1.0  2026-10-19  bootrom_sim.mem: the boot ROM of the Verilator models, without the memory test.
# ============================================================
# Tang Nano 9K build.  `make fpga-bit` builds build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs (the YSD8003A: it writes to the SD card; `make fpga-bit-ro` the read-only YSD8003) (boot ROM = the SORA kernel image with the
# UART-boot loader); `make fpga-load` writes it to the FPGA's SRAM; `make fpga-sim` builds the Verilator models (fpga/sim).
# The boot ROM of the board holds the loader only (the kernels come from the card or the UART).  Two clocks: build/fpga = 4 MHz (the clock of the specification, the normal build),
# build/fpga33 = 33.75 MHz (CPU_FAST=1).  They differ in the length of the wait for a UART image (UART_WAIT, in fclk.s: 65535 x UART_WAIT loops of about 42 clocks (4 MHz; about 57 at 33.75 MHz) = 5.5 s).
FPGA_WAIT_4 = 8
FPGA_WAIT_33 = 50
define FBOOT_RULES
$$(BUILD)/$(1)/fclk.s: fpga/fpga.mk
	@mkdir -p $$(BUILD)/$(1)
	echo "        .equ  UART_WAIT, $(2)" > $$@
$$(BUILD)/$(1)/fboot.o: fpga/boot/fboot.s os/hal/sdboot.s $$(BUILD)/$(1)/fclk.s $$(YAS)
	$$(YAS) -I os/hal -I $$(BUILD)/$(1) -o $$@ $$<
$$(BUILD)/$(1)/kernel_fpga.hex: $$(BUILD)/$(1)/fboot.o os/ld/kernel.ld $$(YLD)
	$$(YLD) -T os/ld/kernel.ld -o $$(BUILD)/$(1)/kernel_fpga -m $$(BUILD)/$(1)/kernel_fpga.map $$(BUILD)/$(1)/fboot.o
$$(BUILD)/$(1)/bootrom.mem: $$(BUILD)/$(1)/kernel_fpga.hex fpga/scripts/hex2mem.py
	python3 fpga/scripts/hex2mem.py $$< $$@ --fold
$$(BUILD)/$(1)/fboot_sim.o: fpga/boot/fboot_sim.s fpga/boot/fboot.s os/hal/sdboot.s $$(BUILD)/$(1)/fclk.s $$(YAS)
	$$(YAS) -I fpga/boot -I os/hal -I $$(BUILD)/$(1) -o $$@ $$<
$$(BUILD)/$(1)/kernel_fpga_sim.hex: $$(BUILD)/$(1)/fboot_sim.o os/ld/kernel.ld $$(YLD)
	$$(YLD) -T os/ld/kernel.ld -o $$(BUILD)/$(1)/kernel_fpga_sim -m $$(BUILD)/$(1)/kernel_fpga_sim.map $$(BUILD)/$(1)/fboot_sim.o
$$(BUILD)/$(1)/bootrom_sim.mem: $$(BUILD)/$(1)/kernel_fpga_sim.hex fpga/scripts/hex2mem.py
	python3 fpga/scripts/hex2mem.py $$< $$@ --fold
endef
$(eval $(call FBOOT_RULES,fpga,$(FPGA_WAIT_4)))
$(eval $(call FBOOT_RULES,fpga33,$(FPGA_WAIT_33)))
fpga-bit: $(BUILD)/fpga/kernel_fpga.hex
	sh fpga/scripts/build.sh
# the read-only YSD8003 (it cannot change the card in the slot): build/fpga/tn9k_ro/impl/pnr/ysd9000_tn9k_ro.fs
fpga-bit-ro: $(BUILD)/fpga/kernel_fpga.hex
	SD_WRITE_EN=0 sh fpga/scripts/build.sh
# the 33.75 MHz builds (CPU_FAST=1): build/fpga/tn9k_fast/..., build/fpga/tn9k_ro_fast/...
fpga-bit-fast: $(BUILD)/fpga33/kernel_fpga.hex
	CPU_FAST=1 sh fpga/scripts/build.sh
fpga-bit-ro-fast: $(BUILD)/fpga33/kernel_fpga.hex
	CPU_FAST=1 SD_WRITE_EN=0 sh fpga/scripts/build.sh
fpga-load:
	openFPGALoader -b tangnano9k $(BUILD)/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs
# Tang Nano 20K (docs/FPGA20K.md): the 33.75 MHz machine with the YSD8007 NPU, the RAM in the SDRAM of the package: build/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs
fpga20-bit: $(BUILD)/fpga33/kernel_fpga.hex
	sh fpga/scripts/build20k.sh
# (openFPGALoader v0.10.0 has no board tangnano20k: OFL20 selects the cable; newer versions: make fpga20-load OFL20='-b tangnano20k')
OFL20 ?= -c ft2232
fpga20-load:
	openFPGALoader $(OFL20) $(BUILD)/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs
fpga20-test:
	sh fpga/scripts/build20k_test.sh
# the NPU tests (p8007, p8007r) as "kernels" for the UART boot / SD card: build/hwtest/p8007.img, p8007r.img  (sh fpga/hwtest/npu.sh runs them over the UART)
fpga20-npu-img:
	sh fpga/hwtest/npu.sh --build-only
fpga-sim: $(BUILD)/fpga/bootrom_sim.mem
	$(MAKE) -C fpga/sim all soc soc_full
.PHONY: fpga-bit fpga-bit-ro fpga-bit-fast fpga-bit-ro-fast fpga-load fpga-sim fpga20-bit fpga20-load fpga20-test fpga20-npu-img
