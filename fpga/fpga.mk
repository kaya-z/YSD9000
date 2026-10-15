# ============================================================
# YSD9000_poc  fpga/fpga.mk
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.1.0  2026-10-12  Initial release.
# ============================================================
# Tang Nano 9K build.  `make fpga-bit` builds build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs (boot ROM = the YMK kernel image with the
# UART-boot loader); `make fpga-load` writes it to the FPGA's SRAM; `make fpga-sim` builds the Verilator models (fpga/sim).
FPGA_KOBJ = $(patsubst $(BUILD)/os/sdboot.o,$(BUILD)/fpga/fboot.o,$(KERNEL_OBJ))
$(BUILD)/fpga/fboot.o: fpga/boot/fboot.s os/hal/sdboot.s $(YAS)
	@mkdir -p $(BUILD)/fpga
	$(YAS) -I os/hal -o $@ $<
$(BUILD)/fpga/kernel_fpga.hex: $(FPGA_KOBJ) os/ld/kernel.ld $(YLD)
	$(YLD) -T os/ld/kernel.ld -o $(BUILD)/fpga/kernel_fpga -m $(BUILD)/fpga/kernel_fpga.map $(FPGA_KOBJ)
fpga-bit: $(BUILD)/fpga/kernel_fpga.hex
	sh fpga/scripts/build.sh
fpga-load:
	openFPGALoader -b tangnano9k $(BUILD)/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs
fpga-sim:
	$(MAKE) -C fpga/sim all soc
.PHONY: fpga-bit fpga-load fpga-sim
