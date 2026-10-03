# ============================================================
# YSD9000_poc  Makefile
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
# ============================================================
# YSD9000_poc toolchain / libraries / OS
CC      ?= gcc
CFLAGS  ?= -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-sign-compare -std=gnu11
BIN     = bin
BUILD   = build
COMMON  = src/common/util.c src/common/yof.c src/common/disasm.c
CCSRC   = src/cc/main.c src/cc/lex.c src/cc/types.c src/cc/parse.c src/cc/ir.c src/cc/irgen.c src/cc/opt.c src/cc/cg.c

YCC = $(BIN)/ysd-cc
YAS = $(BIN)/ysd-as
YLD = $(BIN)/ysd-ld
YAR = $(BIN)/ysd-ar
YSIM = $(BIN)/ysd-sim
OPT ?= -O1
CINC = -I lib/include

YFORTH = $(BIN)/ysd-forth
YMKROM = $(BIN)/ysd-mkromfs
TOOLS = $(YMKROM) $(YFORTH) $(YAS) $(YLD) $(YSIM) $(YCC) $(BIN)/ysd-objdump $(YAR)

all: $(TOOLS) libs

$(YAS): src/as/as.c $(COMMON) src/common/*.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/as/as.c $(COMMON)
$(YLD): src/ld/ld.c $(COMMON) src/common/*.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/ld/ld.c $(COMMON)
$(YSIM): src/sim/sim.c $(COMMON) src/common/*.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/sim/sim.c $(COMMON)
$(YCC): $(CCSRC) src/cc/*.h src/common/util.c src/common/util.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ $(CCSRC) src/common/util.c
$(YFORTH): src/forth/forth.c src/common/util.c src/common/util.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -o $@ src/forth/forth.c src/common/util.c
$(YMKROM): src/tools/mkromfs.c src/common/util.c src/common/util.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/tools/mkromfs.c src/common/util.c
$(BIN)/ysd-objdump: src/tools/objdump.c $(COMMON) src/common/*.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/tools/objdump.c $(COMMON)
$(YAR): src/tools/ar.c $(COMMON) src/common/*.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/tools/ar.c $(COMMON)

# ---- libraries ------------------------------------------------------------
LIBC_OBJ = $(addprefix $(BUILD)/lib/,string.o stdio.o stdlib.o ctype.o rt.o rts.o)
LIBBARE_OBJ = $(BUILD)/lib/plat_bare.o

libs: $(BUILD)/lib/libc.a $(BUILD)/lib/libbare.a $(BUILD)/lib/crt0_bare.o $(BUILD)/lib/libos.a $(BUILD)/lib/crt0_os.o

$(BUILD)/lib/%.o: lib/%.c $(YCC) $(YAS) lib/include/*.h
	@mkdir -p $(BUILD)/lib
	$(YCC) -c $(OPT) $(CINC) $< -o $@
$(BUILD)/lib/%.o: lib/%.s $(YAS)
	@mkdir -p $(BUILD)/lib
	$(YAS) -o $@ $<
$(BUILD)/lib/rts.o: lib/rt.s $(YAS)
	@mkdir -p $(BUILD)/lib
	$(YAS) -o $@ $<
$(BUILD)/lib/libc.a: $(LIBC_OBJ) $(YAR)
	$(YAR) rc $@ $(LIBC_OBJ)
$(BUILD)/lib/os_ipc.o: lib/os_ipc.s $(YAS)
	@mkdir -p $(BUILD)/lib
	$(YAS) -o $@ $<
$(BUILD)/lib/libos.a: $(BUILD)/lib/os_sys.o $(BUILD)/lib/os_ipc.o $(YAR)
	$(YAR) rc $@ $(BUILD)/lib/os_sys.o $(BUILD)/lib/os_ipc.o
$(BUILD)/lib/libbare.a: $(LIBBARE_OBJ) $(YAR)
	$(YAR) rc $@ $(LIBBARE_OBJ)

# ---- bare-metal C programs:  make build/<name>.hex from tests/c/<name>.c or bench/<name>.c -------------
$(BUILD)/%.o: tests/c/%.c $(YCC) $(YAS) lib/include/*.h
	@mkdir -p $(BUILD)
	$(YCC) -c $(OPT) $(CINC) $< -o $@
$(BUILD)/%.o: bench/%.c $(YCC) $(YAS) lib/include/*.h
	@mkdir -p $(BUILD)
	$(YCC) -c $(OPT) $(CINC) $< -o $@
$(BUILD)/%.hex: $(BUILD)/%.o libs $(YLD) os/ld/bare.ld
	$(YLD) -T os/ld/bare.ld -o $(BUILD)/$* -m $(BUILD)/$*.map $(BUILD)/lib/crt0_bare.o $< $(BUILD)/lib/libbare.a $(BUILD)/lib/libc.a

test: all
	sh tests/run_tests.sh

clean:
	rm -rf $(BIN)/* $(BUILD)/*

.PHONY: all libs clean

# ---- Forth programs on bare metal: tests/forth/<name>.fs ----------------------------------
FORTH_RT = $(BUILD)/forth/boot_bare.o $(BUILD)/forth/docol.o
$(BUILD)/forth/%.o: forth/%.s $(YAS)
	@mkdir -p $(BUILD)/forth
	$(YAS) -I forth -o $@ $<
$(BUILD)/forth/%.o: tests/forth/%.fs $(YFORTH) $(YAS) forth/*.fs forth/forth.inc
	@mkdir -p $(BUILD)/forth
	$(YFORTH) -c -I forth -o $@ $<
$(BUILD)/f_%.hex: $(BUILD)/forth/%.o $(FORTH_RT) $(YLD) os/ld/bare.ld
	$(YLD) -T os/ld/bare.ld -o $(BUILD)/f_$* -m $(BUILD)/f_$*.map $(FORTH_RT) $<

# ---- OS kernel image -----------------------------------------------------------------------
KERNEL_OBJ = $(BUILD)/os/kernel.o $(BUILD)/os/boot.o $(BUILD)/forth/docol.o
$(BUILD)/os/kernel.o: os/kernel/*.fs os/hal/hal.fs forth/*.fs $(YFORTH) $(YAS)
	@mkdir -p $(BUILD)/os
	$(YFORTH) -c -I forth -I os/kernel -I os/hal -o $@ os/kernel/kernel.fs
$(BUILD)/os/boot.o: os/hal/boot.s $(YAS)
	@mkdir -p $(BUILD)/os
	$(YAS) -I forth -o $@ $<
$(BUILD)/os/kernel.hex: $(KERNEL_OBJ) os/ld/kernel.ld $(YLD)
	$(YLD) -T os/ld/kernel.ld -o $(BUILD)/os/kernel -m $(BUILD)/os/kernel.map $(KERNEL_OBJ)

# ---- user programs: Forth (os/user/<name>.fs -> build/u/<name>.yxe) and C (os/user/<name>.c) -------
UFORTH_RT = $(BUILD)/forth/user_start.o $(BUILD)/forth/docol.o
$(BUILD)/forth/user_start.o: forth/user_start.s $(YAS)
	@mkdir -p $(BUILD)/forth
	$(YAS) -I forth -o $@ $<
$(BUILD)/u/%.o: os/user/%.fs $(YFORTH) $(YAS) forth/*.fs os/user/*.fs os/kernel/defs.fs
	@mkdir -p $(BUILD)/u
	$(YFORTH) -c -I forth -I os/user -I os/kernel -o $@ $<
$(BUILD)/u/%.yxe: $(BUILD)/u/%.o $(UFORTH_RT) os/ld/user.ld $(YLD)
	$(YLD) -T os/ld/user.ld -f yxe -o $@ -m $(BUILD)/u/$*.map $(UFORTH_RT) $<

# ---- complete system image: kernel + program ROM ------------------------------------------
# program ids: 0 init, 1 console, 2 shell, then user programs (C or Forth)
C_PROGS    = hello dhrystone sieve ipcsrv ipccli ipcdrv
ROMPROGS  ?= init=$(BUILD)/u/init.yxe console=$(BUILD)/u/console.yxe shell=$(BUILD)/u/shell.yxe \
             $(foreach p,$(C_PROGS),$(patsubst dhrystone,dhry,$(p))=$(BUILD)/uc/$(p).yxe)
ROMDEPS    = $(BUILD)/u/init.yxe $(BUILD)/u/console.yxe $(BUILD)/u/shell.yxe $(foreach p,$(C_PROGS),$(BUILD)/uc/$(p).yxe)
$(BUILD)/rom.bin: $(YMKROM) $(ROMDEPS)
	$(YMKROM) -o $@ $(ROMPROGS)
run-os: $(BUILD)/os/kernel.hex $(BUILD)/rom.bin $(YSIM)
	$(YSIM) -L 0x80000:$(BUILD)/rom.bin $(BUILD)/os/kernel.hex

# C programs for YMK user mode: os/user/<name>.c (or bench/<name>.c with -DOS_USER) -> build/uc/<name>.yxe
$(BUILD)/uc/%.o: os/user/%.c $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include $< -o $@
$(BUILD)/uc/%.o: bench/%.c $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include -DOS_USER $< -o $@
$(BUILD)/uc/%.yxe: $(BUILD)/uc/%.o libs os/ld/user.ld $(YLD)
	$(YLD) -T os/ld/user.ld -f yxe -o $@ -m $(BUILD)/uc/$*.map $(BUILD)/lib/crt0_os.o $< $(BUILD)/lib/libos.a $(BUILD)/lib/libc.a
