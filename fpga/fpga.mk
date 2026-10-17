# ============================================================
# YSD9000_poc  fpga/fpga.mk
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.1.0  2026-10-12  Initial release.
# ============================================================
# Tang Nano 9K build.  `make fpga-bit` builds build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs (the YSD8003A: it writes to the SD card; `make fpga-bit-ro` the read-only YSD8003) (boot ROM = the YMK kernel image with the
# UART-boot loader); `make fpga-load` writes it to the FPGA's SRAM; `make fpga-sim` builds the Verilator models (fpga/sim).
FPGA_KOBJ = $(BUILD)/fpga/fboot.o                 # the boot ROM of the board holds the loader only (the kernels come from the card or the UART)
$(BUILD)/fpga/fboot.o: fpga/boot/fboot.s os/hal/sdboot.s $(YAS)
	@mkdir -p $(BUILD)/fpga
	$(YAS) -I os/hal -o $@ $<
$(BUILD)/fpga/kernel_fpga.hex: $(FPGA_KOBJ) os/ld/kernel.ld $(YLD)
	$(YLD) -T os/ld/kernel.ld -o $(BUILD)/fpga/kernel_fpga -m $(BUILD)/fpga/kernel_fpga.map $(FPGA_KOBJ)
$(BUILD)/fpga/bootrom.mem: $(BUILD)/fpga/kernel_fpga.hex fpga/scripts/hex2mem.py
	python3 fpga/scripts/hex2mem.py $< $@ --fold
fpga-bit: $(BUILD)/fpga/kernel_fpga.hex
	sh fpga/scripts/build.sh
# the read-only YSD8003 (it cannot change the card in the slot): build/fpga/tn9k_ro/impl/pnr/ysd9000_tn9k_ro.fs
fpga-bit-ro: $(BUILD)/fpga/kernel_fpga.hex
	SD_WRITE_EN=0 sh fpga/scripts/build.sh
fpga-load:
	openFPGALoader -b tangnano9k $(BUILD)/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs
fpga-sim: $(BUILD)/fpga/bootrom.mem
	$(MAKE) -C fpga/sim all soc soc_full
.PHONY: fpga-bit fpga-bit-ro fpga-load fpga-sim
