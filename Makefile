# ============================================================
# YSD9000_poc  Makefile
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
#   0.1.0  2026-10-03  sdrv, fs, fstest, sdhello, sdnop, sdpriv; card images with a YFS volume.
#   0.1.0  2026-10-03  ysd-mkdisk, sdboot.o, disk.img, run-dos.
#   0.1.0  2026-10-03  build/gen/version.fs from version.h.
#   0.1.0  2026-10-04  pm, pmtest, libos os_pm, DOS_PPN 0x40.
#   0.1.0  2026-10-04  mm, mmtest, memuse/memhog/memwild, libos os_mm.
#   0.1.0  2026-10-04  shmtest, shmchild, shmro.
#   0.1.0  2026-10-04  memtrim.
#   0.1.0  2026-10-09  include fuzix/fuzix.mk (FUZIX port).
#   0.1.0  2026-12-26  Pascal programs for SORA, compiled on the PC (build/pas).
# ============================================================
# YSD9000_poc toolchain / libraries / OS
CC      ?= gcc
CFLAGS  ?= -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -Wno-sign-compare -std=gnu11
BIN     = bin
BUILD   = build
COMMON  = src/common/util.c src/common/yof.c src/common/disasm.c
CCSRC   = src/cc/main.c src/cc/lex.c src/cc/types.c src/cc/parse.c src/cc/ir.c src/cc/irgen.c src/cc/opt.c src/cc/opt2.c src/cc/inline.c src/cc/cg.c

YCC = $(BIN)/ysd-cc
YAS = $(BIN)/ysd-as
YLD = $(BIN)/ysd-ld
YAR = $(BIN)/ysd-ar
YSIM = $(BIN)/ysd-sim
OPT ?= -O2
CINC = -I lib/include

YFORTH = $(BIN)/ysd-forth
YMKROM = $(BIN)/ysd-mkromfs
YMKDISK = $(BIN)/ysd-mkdisk
TOOLS = $(YMKDISK) $(YMKROM) $(YFORTH) $(YAS) $(YLD) $(YSIM) $(YCC) $(BIN)/ysd-objdump $(YAR)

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
$(YMKDISK): src/tools/mkdisk.c src/common/util.c src/common/util.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/tools/mkdisk.c src/common/util.c
$(BIN)/ysd-objdump: src/tools/objdump.c $(COMMON) src/common/*.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/tools/objdump.c $(COMMON)
$(YAR): src/tools/ar.c $(COMMON) src/common/*.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -o $@ src/tools/ar.c $(COMMON)

# ---- libraries ------------------------------------------------------------
LIBC_OBJ = $(addprefix $(BUILD)/lib/,string.o strasm.o stdio.o stdlib.o ctype.o rt.o rts.o)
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
$(BUILD)/lib/libos.a: $(BUILD)/lib/os_sys.o $(BUILD)/lib/os_priv.o $(BUILD)/lib/os_ipc.o $(BUILD)/lib/os_fs.o $(BUILD)/lib/os_fs2.o $(BUILD)/lib/os_pm.o $(BUILD)/lib/os_mm.o $(YAR)
	$(YAR) rc $@ $(BUILD)/lib/os_sys.o $(BUILD)/lib/os_priv.o $(BUILD)/lib/os_ipc.o $(BUILD)/lib/os_fs.o $(BUILD)/lib/os_fs2.o $(BUILD)/lib/os_pm.o $(BUILD)/lib/os_mm.o
$(BUILD)/lib/libbare.a: $(LIBBARE_OBJ) $(YAR)
	$(YAR) rc $@ $(LIBBARE_OBJ)

# ---- bare-metal C programs:  make build/<name>.hex from tests/c/<name>.c or bench/<name>.c -------------
$(BUILD)/%.o: tests/c/%.c $(YCC) $(YAS) lib/include/*.h
	@mkdir -p $(BUILD)
	$(YCC) -c $(OPT) $(CINC) $< -o $@
$(BUILD)/%.o: tests/periph/%.c tests/periph/pcheck.h $(YCC) $(YAS) lib/include/*.h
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

.PHONY: all libs clean run-os run-dos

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
KERNEL_OBJ = $(BUILD)/os/kernel.o $(BUILD)/os/boot.o $(BUILD)/os/sdboot.o $(BUILD)/forth/docol.o
$(BUILD)/gen/version.fs: src/common/version.h
	@mkdir -p $(BUILD)/gen
	sed -n 's/.*YSD_VERSION  *"\(.*\)".*/: .ver ." \1" ;/p' $< | head -1 > $@
$(BUILD)/os/kernel.o: os/kernel/*.fs os/hal/hal.fs forth/*.fs $(BUILD)/gen/version.fs $(YFORTH) $(YAS)
	@mkdir -p $(BUILD)/os
	$(YFORTH) -c -I forth -I os/kernel -I os/hal -I $(BUILD)/gen -o $@ os/kernel/kernel.fs
$(BUILD)/os/boot.o: os/hal/boot.s $(YAS)
	@mkdir -p $(BUILD)/os
	$(YAS) -I forth -o $@ $<
$(BUILD)/os/sdboot.o: os/hal/sdboot.s $(YAS)
	@mkdir -p $(BUILD)/os
	$(YAS) -o $@ $<
$(BUILD)/os/kernel.hex: $(KERNEL_OBJ) os/ld/kernel.ld $(YLD)
	$(YLD) -T os/ld/kernel.ld -o $(BUILD)/os/kernel -m $(BUILD)/os/kernel.map $(KERNEL_OBJ)
$(BUILD)/os/kernel.bin: $(KERNEL_OBJ) os/ld/kernel.ld $(YLD)
	$(YLD) -T os/ld/kernel.ld -f bin -o $(BUILD)/os/kernel $(KERNEL_OBJ)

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
# program ids: 0 init, 1 console, 2 shell, then user programs (C or Forth); init starts the servers by these ids: new programs go to the end
C_PROGS    = hello dhrystone sieve ipcsrv ipccli ipcdrv sdrv fs fstest pm pmtest mm mmtest shmtest
ROMPROGS  ?= init=$(BUILD)/u/init.yxe console=$(BUILD)/u/console.yxe shell=$(BUILD)/u/shell.yxe \
             $(foreach p,$(C_PROGS),$(patsubst dhrystone,dhry,$(p))=$(BUILD)/uc/$(p).yxe)
ROMDEPS    = $(BUILD)/u/init.yxe $(BUILD)/u/console.yxe $(BUILD)/u/shell.yxe $(foreach p,$(C_PROGS),$(BUILD)/uc/$(p).yxe)
$(BUILD)/rom.bin: $(YMKROM) $(ROMDEPS)
	$(YMKROM) -o $@ $(ROMPROGS)
# DOS mode: the SD card image carries the kernel and the program archive (ROMFS format, loaded to RAM frame 0x50)
DOS_PPN ?= 0x30
$(BUILD)/rom_dos.bin: $(YMKROM) $(ROMDEPS)
	$(YMKROM) -b $(DOS_PPN) -o $@ $(ROMPROGS)
# jwp, the Japanese word processor: the MK09 sources (mk09/apps/jwp) built for SORA (-DYMK, os/user/jwp_ymk.h); on the SD card as /bin/jwp, with the SKK dictionary
# /skk/skk.dic (tools/mkskkdic.py from the Debian package skkdic; without it jwp runs without the kana-kanji conversion)
JWP_BUF  ?= 16000
SKKJISYO ?= /usr/share/skk/SKK-JISYO.L
HAVE_SKK := $(wildcard $(SKKJISYO))
$(BUILD)/jwp/msgs.h: mk09/apps/jwp/genmsgs.py
	@mkdir -p $(BUILD)/jwp
	python3 -X utf8 mk09/apps/jwp/genmsgs.py utf8 > $@
$(BUILD)/uc/jwp.o: mk09/apps/jwp/jwp.c mk09/apps/jwp/skk.c os/user/jwp_ymk.h $(BUILD)/jwp/msgs.h $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include -I os/user -I $(BUILD)/jwp -I mk09/apps/jwp -DYMK -DBUFSZ=$(JWP_BUF) $< -o $@
$(BUILD)/jwp/skk_utf8.dic: mk09/tools/mkskkdic.py $(SKKJISYO)
	@mkdir -p $(BUILD)/jwp
	python3 -X utf8 mk09/tools/mkskkdic.py -e utf8 -b 0 -o $@ $(SKKJISYO)
JWPFILES = -a /bin/jwp=$(BUILD)/uc/jwp.yxe $(if $(HAVE_SKK),-d /skk -a /skk/skk.dic=$(BUILD)/jwp/skk_utf8.dic)
JWPDEPS  = $(BUILD)/uc/jwp.yxe $(if $(HAVE_SKK),$(BUILD)/jwp/skk_utf8.dic)
# basic, the BASIC interpreter of MK09 (mk09/apps/basic) built for SORA (-DYMK, os/user/basic_ymk.h, os/user/ymk/types.h): /bin/basic and the programs /bas/*.bas on the SD card
# (33 KB: the process server reads a program of up to 36 KB from the card; the file system server only 24 KB)
$(BUILD)/uc/basic.o: mk09/apps/basic/basic.c mk09/apps/basic/sfp.h mk09/apps/basic/sfpm.h os/user/basic_ymk.h os/user/ymk/types.h $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include -I os/user -I os/user/ymk -I mk09/apps/basic -DYMK $< -o $@
$(BUILD)/uc/sfpa.o: mk09/apps/basic/sfpa.s $(YAS)
	@mkdir -p $(BUILD)/uc
	$(YAS) -o $@ $<
$(BUILD)/uc/basic.yxe: $(BUILD)/uc/basic.o $(BUILD)/uc/sfpa.o libs os/ld/user.ld $(YLD)
	$(YLD) -T os/ld/user.ld -f yxe -s 0x1000 -o $@ -m $(BUILD)/uc/basic.map $(BUILD)/lib/crt0_os.o $(BUILD)/uc/basic.o $(BUILD)/uc/sfpa.o $(BUILD)/lib/libos.a $(BUILD)/lib/libc.a
BASICFILES = -a /bin/basic=$(BUILD)/uc/basic.yxe -d /bas $(foreach f,$(notdir $(wildcard mk09/disk/bas/*.bas)),-a /bas/$(f)=mk09/disk/bas/$(f))
BASICDEPS  = $(BUILD)/uc/basic.yxe $(wildcard mk09/disk/bas/*.bas)
# Pascal, compiled on the PC (docs/PASCAL.md section 8): the compiler of MK09 (mk09/dev: pas1, inl, cg) built for the PC, its run time (mk09/lib/mk_pasrt.c, mk_pasnew.c)
# and os/user/pas_main.c (main and the line input).  os/user/<name>.pas (or tests/pas/<name>.pas) -> build/pas/<name>.yxe; every os/user/*.pas goes to /bin/<name> on the SD card
PASTOOLS = $(addprefix $(BUILD)/pas/host/,pas1 inl cg)
PASRT    = $(BUILD)/pas/pas_main.o $(BUILD)/pas/libpas.a
$(BUILD)/pas/host/pas1: mk09/dev/pas1.c
$(BUILD)/pas/host/inl: mk09/dev/inl9.c
$(BUILD)/pas/host/cg: mk09/dev/cg9.c
$(PASTOOLS): $(wildcard mk09/dev/*.h src/common/*.h)
	@mkdir -p $(BUILD)/pas/host
	$(CC) -O1 -std=gnu99 -w -I src/common -I mk09/dev -o $@ $(filter %.c,$^)
$(BUILD)/pas/pas_main.o: os/user/pas_main.c $(YCC) $(YAS) lib/include/*.h
	@mkdir -p $(BUILD)/pas
	$(YCC) -c $(OPT) $(CINC) $< -o $@
$(BUILD)/pas/mk_%.o: mk09/lib/mk_%.c $(YCC) $(YAS) lib/include/*.h
	@mkdir -p $(BUILD)/pas
	$(YCC) -c $(OPT) $(CINC) -Dgetchar=pas_getchar $< -o $@
$(BUILD)/pas/libpas.a: $(BUILD)/pas/mk_pasrt.o $(BUILD)/pas/mk_pasnew.o $(YAR)
	$(YAR) rc $@ $(BUILD)/pas/mk_pasrt.o $(BUILD)/pas/mk_pasnew.o
define PASCOMPILE
	@mkdir -p $(BUILD)/pas
	$(BUILD)/pas/host/pas1 -o $(BUILD)/pas/$*.ir $<
	$(BUILD)/pas/host/inl -o $(BUILD)/pas/$*.iro $(BUILD)/pas/$*.ir
	$(BUILD)/pas/host/cg -o $(BUILD)/pas/$*.s $(BUILD)/pas/$*.iro
	$(YAS) -o $@ $(BUILD)/pas/$*.s
endef
$(BUILD)/pas/%.o: os/user/%.pas $(PASTOOLS) $(YAS)
	$(PASCOMPILE)
$(BUILD)/pas/%.o: tests/pas/%.pas $(PASTOOLS) $(YAS)
	$(PASCOMPILE)
$(BUILD)/pas/%.yxe: $(BUILD)/pas/%.o $(PASRT) libs os/ld/user.ld $(YLD)
	$(YLD) -T os/ld/user.ld -f yxe -o $@ -m $(BUILD)/pas/$*.map $(BUILD)/lib/crt0_os.o $< $(PASRT) $(BUILD)/lib/libos.a $(BUILD)/lib/libc.a
# pc, the Pascal compiler on SORA (os/user/pc.c, docs/PASC.md), and its run time /lib/pasrt.bin; build/pas/host/pc: the same source for the PC (tests)
$(BUILD)/pas/pasrt_tab.o: os/user/pasrt_tab.s $(YAS)
	@mkdir -p $(BUILD)/pas
	$(YAS) -o $@ $<
$(BUILD)/pas/pasrt.yxe: $(BUILD)/pas/pasrt_tab.o $(PASRT) libs os/ld/pasrt.ld $(YLD)
	$(YLD) -T os/ld/pasrt.ld -f yxe -s 0x1000 -o $@ -m $(BUILD)/pas/pasrt.map $(BUILD)/lib/crt0_os.o $(BUILD)/pas/pasrt_tab.o $(PASRT) $(BUILD)/lib/libos.a $(BUILD)/lib/libc.a
$(BUILD)/pas/pasrt.bin: $(BUILD)/pas/pasrt.yxe tools/mkpasrt.py
	python3 tools/mkpasrt.py $(BUILD)/pas/pasrt.yxe $(BUILD)/pas/pasrt.map $@
$(BUILD)/pas/host/pc: os/user/pc.c src/common/ysd_isa.h
	@mkdir -p $(BUILD)/pas/host
	$(CC) $(CFLAGS) -DPC_HOST -I src/common -o $@ $<
$(BUILD)/uc/pc.o: os/user/pc.c src/common/ysd_isa.h $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include -I src/common $< -o $@
# as, the assembler on SORA (os/user/as.c, docs/ASM.md); build/pas/host/as: the same source for the PC (tests)
$(BUILD)/pas/host/as: os/user/as.c src/common/ysd_isa.h
	@mkdir -p $(BUILD)/pas/host
	$(CC) $(CFLAGS) -DPC_HOST -I src/common -o $@ $<
$(BUILD)/uc/as.o: os/user/as.c src/common/ysd_isa.h $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include -I src/common $< -o $@
PCFILES = -a /bin/as=$(BUILD)/uc/as.yxe -a /bin/pc=$(BUILD)/uc/pc.yxe -d /lib -a /lib/pasrt.bin=$(BUILD)/pas/pasrt.bin
PCDEPS  = $(BUILD)/uc/as.yxe $(BUILD)/uc/pc.yxe $(BUILD)/pas/pasrt.bin
PASPROGS = $(basename $(notdir $(wildcard os/user/*.pas)))
PASFILES = $(foreach p,$(PASPROGS),-a /bin/$(p)=$(BUILD)/pas/$(p).yxe)
PASDEPS  = $(foreach p,$(PASPROGS),$(BUILD)/pas/$(p).yxe)
# files on the SD card (YFS volume): applications that start from the card, a text file, a data file with a known pattern
$(BUILD)/pat3k.bin: $(YMKDISK)
	@mkdir -p $(BUILD)
	$(YMKDISK) -o $@ -p 6
SDFILES = -a /bin/sdhello=$(BUILD)/uc/sdhello.yxe -a /bin/sdnop=$(BUILD)/uc/sdnop.yxe -a /bin/sdexit=$(BUILD)/uc/sdexit.yxe -a /bin/memuse=$(BUILD)/uc/memuse.yxe -a /bin/memhog=$(BUILD)/uc/memhog.yxe -a /bin/memwild=$(BUILD)/uc/memwild.yxe -a /bin/memtrim=$(BUILD)/uc/memtrim.yxe -a /bin/shmchild=$(BUILD)/uc/shmchild.yxe -a /bin/shmro=$(BUILD)/uc/shmro.yxe -a /bin/sdspin=$(BUILD)/uc/sdspin.yxe -a /bin/sdpriv=$(BUILD)/uc/sdpriv.yxe -a /bin/bad=tests/sd/motd.txt -a /bin/sieve=$(BUILD)/uc/sieve.yxe -a /bin/hello=$(BUILD)/uc/hello.yxe -a /bin/fswtest=$(BUILD)/uc/fswtest.yxe -a /bin/ipcbench=$(BUILD)/uc/ipcbench.yxe $(JWPFILES) $(BASICFILES) $(PASFILES) $(PCFILES) \
          -a /bin/digits=$(BUILD)/uc/digits.yxe -a /data/digits.bin=$(BUILD)/demo/digits.bin -a /bin/lm=$(BUILD)/uc/lm.yxe -a /data/lm.bin=$(BUILD)/demo/lm.bin -a /bin/ask=$(BUILD)/uc/ask.yxe -a /data/ask.bin=$(BUILD)/demo/ask.bin -a /bin/seiyuu=$(BUILD)/uc/seiyuu.yxe -a /data/seiyuu.bin=$(BUILD)/demo/seiyuu.bin -a /bin/cube=$(BUILD)/uc/cube.yxe -a /bin/fsbench=$(BUILD)/uc/fsbench.yxe -a /bin/osbench=$(BUILD)/uc/osbench.yxe -a /bin/osbsrv=$(BUILD)/uc/osbsrv.yxe -a /bin/osbnop=$(BUILD)/uc/osbnop.yxe -a /bin/xcptest=$(BUILD)/uc/xcptest.yxe -a /bin/xcpsrv=$(BUILD)/uc/xcpsrv.yxe \
          -a /etc/motd=tests/sd/motd.txt -a /data/pat.bin=$(BUILD)/pat3k.bin -d /empty
SDDEPS  = $(BUILD)/uc/xcptest.yxe $(BUILD)/uc/xcpsrv.yxe $(BUILD)/uc/osbench.yxe $(BUILD)/uc/osbsrv.yxe $(BUILD)/uc/osbnop.yxe $(BUILD)/uc/digits.yxe $(BUILD)/demo/digits.bin $(BUILD)/uc/lm.yxe $(BUILD)/demo/lm.bin $(BUILD)/uc/ask.yxe $(BUILD)/demo/ask.bin $(BUILD)/uc/seiyuu.yxe $(BUILD)/demo/seiyuu.bin $(BUILD)/uc/cube.yxe $(BUILD)/uc/fsbench.yxe $(BUILD)/uc/fswtest.yxe $(BUILD)/uc/ipcbench.yxe $(JWPDEPS) $(BASICDEPS) $(PASDEPS) $(PCDEPS) $(BUILD)/uc/sdhello.yxe $(BUILD)/uc/memtrim.yxe $(BUILD)/uc/shmchild.yxe $(BUILD)/uc/shmro.yxe $(BUILD)/uc/memuse.yxe $(BUILD)/uc/memhog.yxe $(BUILD)/uc/memwild.yxe $(BUILD)/uc/sdexit.yxe $(BUILD)/uc/sdspin.yxe $(BUILD)/uc/sdnop.yxe $(BUILD)/uc/sdpriv.yxe $(BUILD)/uc/sieve.yxe $(BUILD)/uc/hello.yxe tests/sd/motd.txt $(BUILD)/pat3k.bin
# the NPU digit demo (os/user/digits.c): the weights are trained on the PC (numpy; about 40 s)
$(BUILD)/demo/digits.bin: tools/npu_digits.py
	@mkdir -p $(BUILD)/demo
	python3 tools/npu_digits.py -o $@ --epochs 24 --per 40 > $(BUILD)/demo/digits.log
# the question answering demo (os/user/ask.c): the classifier is trained on the PC (numpy; about 1 min) on the question and answer pairs
$(BUILD)/demo/ask.bin: tools/npu_ask.py tools/npu_intent.py tools/npu_chat.py tools/npu_tfm_study.py tools/chat_corpus.txt tools/chat_variants.txt tools/chat_negative.txt $(wildcard tools/chat/*.txt tools/chat_extra/*.txt tools/chat_extra2/*.txt)
	@mkdir -p $(BUILD)/demo
	PYTHONIOENCODING=utf-8 python3 tools/npu_ask.py --flat --exclude seiyuu --F 1024 --H 96 --export $@ > $(BUILD)/demo/ask.log
# the voice actors (/bin/seiyuu, tools/chat/seiyuu.txt): a small network, the other topics are "out of scope" examples
$(BUILD)/demo/seiyuu.bin: tools/npu_ask.py tools/npu_intent.py tools/npu_chat.py tools/npu_tfm_study.py tools/chat_corpus.txt tools/chat_variants.txt tools/chat_negative.txt $(wildcard tools/chat/*.txt tools/chat_extra/*.txt tools/chat_extra2/*.txt)
	@mkdir -p $(BUILD)/demo
	PYTHONIOENCODING=utf-8 python3 tools/npu_ask.py --flat --only seiyuu --F 480 --H 48 --export $@ > $(BUILD)/demo/seiyuu.log
$(BUILD)/uc/seiyuu.o: os/user/ask.c $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include '-DASK_FILE="/data/seiyuu.bin"' '-DASK_LOGFILE="/data/seiyuuq.log"' '-DASK_BANNER=" ソラ  声優の話題   NPU が質問を分類して答えます "' '-DASK_REJECT="わかりません。声優(雨宮天、井澤詩織、大原さやか)のことなら答えられます。"' $< -o $@
$(BUILD)/demo/lm.bin: tools/npu_lm.py tools/lm_corpus.txt
	@mkdir -p $(BUILD)/demo
	python3 tools/npu_lm.py -o $@ > $(BUILD)/demo/lm.log
$(BUILD)/data.img: $(YMKDISK) $(SDDEPS)
	$(YMKDISK) -o $@ $(SDFILES)
# (kernel.hex: its rule also writes kernel.map, which holds the entry address that ysd-mkdisk puts on the card)
$(BUILD)/disk.img: $(YMKDISK) $(BUILD)/os/kernel.bin $(BUILD)/os/kernel.hex $(BUILD)/rom_dos.bin $(SDDEPS)
	$(YMKDISK) -o $@ -k $(BUILD)/os/kernel.bin -m $(BUILD)/os/kernel.map -r $(BUILD)/rom_dos.bin -b $(DOS_PPN) $(SDFILES) -n "SORA $(shell sed -n 's/.*YSD_VERSION  *"\(.*\)".*/\1/p' src/common/version.h | head -1)"
# the same card with the Pascal programs of tests/pas in /bin (the regression suite and the check on the board)
PASTESTS = t_basic t_nest t_proc t_read t_more
PASSRC = os/user/hip.pas $(foreach p,$(PASTESTS) t_err1,tests/pas/$(p).pas) tests/asm/hello_sora.s tests/asm/all.s tests/asm/err.s
$(BUILD)/pas/disk.img: $(YMKDISK) $(BUILD)/os/kernel.bin $(BUILD)/os/kernel.hex $(BUILD)/rom_dos.bin $(SDDEPS) $(foreach p,$(PASTESTS),$(BUILD)/pas/$(p).yxe) $(PASSRC)
	$(YMKDISK) -o $@ -k $(BUILD)/os/kernel.bin -m $(BUILD)/os/kernel.map -r $(BUILD)/rom_dos.bin -b $(DOS_PPN) $(SDFILES) $(foreach p,$(PASTESTS),-a /bin/$(p)=$(BUILD)/pas/$(p).yxe) -d /c $(foreach f,$(PASSRC),-a /c/$(notdir $(f))=$(f)) -n "SORA $(shell sed -n 's/.*YSD_VERSION  *"\(.*\)".*/\1/p' src/common/version.h | head -1)"
run-dos: $(BUILD)/os/kernel.hex $(BUILD)/disk.img $(YSIM)
	$(YSIM) -sd 8003a -S $(BUILD)/disk.img $(BUILD)/os/kernel.hex      # (-sd 8003a: the card can be written; add -sdw to keep the changes in the image file)
run-os: $(BUILD)/os/kernel.hex $(BUILD)/rom.bin $(YSIM)
	$(YSIM) -L 0xB0000:$(BUILD)/rom.bin $(BUILD)/os/kernel.hex

# C programs for SORA user mode: os/user/<name>.c (or bench/<name>.c with -DOS_USER) -> build/uc/<name>.yxe
$(BUILD)/uc/%.o: os/user/%.c $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include $< -o $@
# (osbench: the benchmark that SORA and MK09 share, docs/OSBENCH.md)
$(BUILD)/uc/osbench.o $(BUILD)/uc/osbsrv.o $(BUILD)/uc/osbnop.o: bench/osbhal.h
$(BUILD)/uc/%.o: bench/%.c $(YCC) $(YAS) lib/include/*.h os/include/*.h
	@mkdir -p $(BUILD)/uc
	$(YCC) -c $(OPT) $(CINC) -I os/include -DOS_USER $< -o $@
$(BUILD)/uc/%.yxe: $(BUILD)/uc/%.o libs os/ld/user.ld $(YLD)
	$(YLD) -T os/ld/user.ld -f yxe -o $@ -m $(BUILD)/uc/$*.map $(BUILD)/lib/crt0_os.o $< $(BUILD)/lib/libos.a $(BUILD)/lib/libc.a

# ---- FUZIX port (fuzix/fuzix.mk) ----------------------------------------------------------------
include fuzix/fuzix.mk

include fpga/fpga.mk

# ---- MK09 microkernel port (mk09/, docs/MK09.md) -------------------------------------------------
mk09: $(TOOLS) libs
	$(MAKE) -C mk09
run-mk09: mk09 $(BUILD)/os/kernel.hex
	$(YSIM) -S mk09/build/mk09.img $(BUILD)/os/kernel.hex
.PHONY: mk09 run-mk09
