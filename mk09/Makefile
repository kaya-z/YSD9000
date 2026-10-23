# SPDX-License-Identifier: MIT
# MK09 on the YSD9000_poc.  Needs the toolchain of the parent directory (make -C .. tools libs).
#
#   make            kernel, servers, programs, boot image, disk image (build/)
#   make run        boot the disk image in the simulator (console on stdin/stdout, ^] ... see ysd-sim)
#   make test       run the tests (tests/mk09_test.py)

TOP    := ..
BIN    := $(TOP)/bin
YCC    := $(BIN)/ysd-cc
YAS    := $(BIN)/ysd-as
YLD    := $(BIN)/ysd-ld
YAR    := $(BIN)/ysd-ar
YSIM   := $(BIN)/ysd-sim
PYTHON ?= python3 -X utf8
B      ?= build
OPT    ?= -O2
RT     := $(TOP)/build/lib/rt.o $(TOP)/build/lib/rts.o

INCS    := -Iinclude -Iarch/ysd9000 -Ibsp/ysd9000 -I$(B) -Iapps/basic
CFLAGS  := $(OPT) -Dmain=mk_main $(INCS)
ASFLAGS := -I $(B) -I include

vpath %.c kernel arch/ysd9000 bsp/ysd9000 servers lib apps apps/jwp apps/basic
vpath %.s arch/ysd9000 lib

-include $(B)/memmap.gen.mk
HDRS := $(wildcard include/*.h arch/ysd9000/*.h bsp/ysd9000/*.h) $(B)/memmap.h $(B)/memmap.inc $(B)/sysnum.inc

all: $(B)/boot.img $(B)/mk09.img

$(B):
	mkdir -p $(B) $(B)/sys

$(B)/memmap.h $(B)/memmap.inc $(B)/memmap.gen.mk $(B)/mod.ld $(B)/kernel.ld: memmap.mk tools/genmap.py | $(B)
	$(PYTHON) tools/genmap.py memmap.mk $(B)

$(B)/sysnum.inc: include/sysnum.h | $(B)
	sed -n 's/^\#define \(SYS_[A-Z]*\)[ \t]*\([0-9]*\).*/        .equ    \1, \2/p' $< > $@

$(B)/%.o: %.c $(HDRS)
	$(YCC) -c $(CFLAGS) $< -o $@
$(B)/%.o: %.s $(HDRS)
	$(YAS) $(ASFLAGS) -o $@ $<

# ---- the library for the servers and programs ----
$(B)/sys/stamp: tools/gensys.py | $(B)
	$(PYTHON) tools/gensys.py $(B)/sys
	touch $@
SYSSTUBS := mk_send mk_recv mk_call mk_reply mk_notify mk_tinfo mk_tkill mk_callg mk_copyfrom mk_copyto mk_tload \
	mk_sleep mk_ticks mk_yield mk_exit mk_self mk_hook mk_xblk mk_rxget mk_tstart mk_tcreate mk_treap mk_power mk_reboot
LIBMK_OBJS := $(patsubst %,$(B)/sys_%.o,$(SYSSTUBS)) $(patsubst lib/%.c,$(B)/%.o,$(wildcard lib/mk_*.c)) $(B)/strasm.o
# memcpy memset strlen strcpy strcat strcmp in assembler (the parent directory's lib/strasm.s, also used by the C library of the toolchain)
$(B)/strasm.o: $(TOP)/lib/strasm.s | $(B)
	$(YAS) -o $@ $<
$(B)/sys_%.o: $(B)/sys/stamp $(HDRS)
	$(YAS) $(ASFLAGS) -o $@ $(B)/sys/$*.s
$(B)/libmk.a: $(LIBMK_OBJS)
	rm -f $@; $(YAR) rc $@ $^

# ---- system modules ----
KERNEL_OBJS := $(B)/entry.o $(B)/arch.o $(B)/kernel.o $(B)/bsp.o
TTY_OBJS    := $(B)/crt0.o $(B)/tty.o
DISK_OBJS   := $(B)/crt0.o $(B)/disk.o
FS_OBJS     := $(B)/crt0.o $(B)/fs.o $(B)/fs_core.o $(B)/rtc.o
PM_OBJS     := $(B)/crt0.o $(B)/pm.o
MM_OBJS     := $(B)/crt0.o $(B)/mm.o
MINSTACK_tty = 180
MINSTACK_disk = 130
MINSTACK_fs = 320
MINSTACK_pm = 200
MINSTACK_mm = 150

define SYSMOD
$(B)/$(1).bin: $$($(2)_OBJS) $(B)/libmk.a $(B)/mod.ld $(YLD) tools/chkmap.py
	$(YLD) -T $(B)/mod.ld -f bin -o $(B)/$(1) -m $(B)/$(1).map $$($(2)_OBJS) $(B)/libmk.a $(RT)
	$(YLD) -T $(B)/mod.ld -o $(B)/$(1) -m $(B)/$(1).map $$($(2)_OBJS) $(B)/libmk.a $(RT) >/dev/null
	$(PYTHON) tools/chkmap.py $(1) $(B)/$(1).map $$($(2)_IMGN) $$($(2)_REGN) $$(MINSTACK_$(1))
endef
$(foreach m,TTY DISK FS PM MM,$(eval $(call SYSMOD,$(shell echo $(m) | tr A-Z a-z),$(m))))

$(B)/kernel.bin: $(KERNEL_OBJS) $(B)/kernel.ld $(B)/libmk.a $(YLD) tools/chkmap.py
	$(YLD) -T $(B)/kernel.ld -f bin -o $(B)/kernel -m $(B)/kernel.map $(KERNEL_OBJS) $(B)/libmk.a $(RT)
	$(YLD) -T $(B)/kernel.ld -o $(B)/kernel -m $(B)/kernel.map $(KERNEL_OBJS) $(B)/libmk.a $(RT) >/dev/null
	$(PYTHON) tools/chkmap.py kernel $(B)/kernel.map $(K_PAGES) $(K_PAGES) 600

SYSMODS := kernel tty disk fs pm mm
$(B)/boot.img: $(foreach m,$(SYSMODS),$(B)/$(m).bin) $(B)/memmap.gen.mk tools/mkimage.py
	$(PYTHON) tools/mkimage.py -o $@ --map $(B)/memmap.gen.mk $(foreach m,$(SYSMODS),$(B)/$(m).bin)

# ---- programs (MX executables): apps/NAME.c -> build/NAME.mx ----
APPS      := sh ls cat echo stty cp mv rm mkdir date df ps hd wc spin stk fstest faults ipcbench dhry more grep life kill mem jwp basic sfptest
STACK_sh  := 640
STACK_jwp := 1200
STACK_basic := 2300
OBJS_basic := $(B)/sfpa.o
OBJS_sfptest := $(B)/sfpa.o

# jwp: the character set of the console and of the dictionary (utf8, euc or sjis) and the size of the text buffer (a program has up to 56 KB)
CHARSET   ?= utf8
JWP_BUF   ?= 25000
APPSTACK   = $(or $(STACK_$(1)),512)
define APP
$(B)/$(1).mx: $(B)/crt0app.o $(B)/$(1).o $(OBJS_$(1)) $(B)/libmk.a $(B)/mod.ld tools/mkmx.py
	$(YLD) -T $(B)/mod.ld -f bin -o $(B)/$(1) -m $(B)/$(1).map $(B)/crt0app.o $(B)/$(1).o $(OBJS_$(1)) $(B)/libmk.a $(RT)
	$(YLD) -T $(B)/mod.ld -o $(B)/$(1) -m $(B)/$(1).map $(B)/crt0app.o $(B)/$(1).o $(OBJS_$(1)) $(B)/libmk.a $(RT) >/dev/null
	$(PYTHON) tools/mkmx.py $(B)/$(1).bin $(B)/$(1).map $$@ --stack $(call APPSTACK,$(1))
endef
$(foreach a,$(APPS),$(eval $(call APP,$(a))))

$(B)/sfpa.o: apps/basic/sfpa.s | $(B)
	$(YAS) -o $@ $<

$(B)/msgs_$(CHARSET).h: apps/jwp/genmsgs.py | $(B)
	$(PYTHON) apps/jwp/genmsgs.py $(CHARSET) > $@
$(B)/msgs.h: $(B)/msgs_$(CHARSET).h
	cp $< $@
$(B)/jwp.o: jwp.c skk.c $(B)/msgs.h $(HDRS) Makefile
	$(YCC) -c $(CFLAGS) -DBUFSZ=$(JWP_BUF) -Iapps/jwp $< -o $@

# ---- the file tree of the disk ----
# SKK dictionary for jwp (tools/mkskkdic.py, from the Debian package skkdic: SKK-JISYO.L, GPL v2 or later); SKK_KB limits its size (0 = everything, about 4.5MB)
SKKJISYO ?= /usr/share/skk/SKK-JISYO.L
SKK_KB   ?= 0
HAVE_SKK := $(wildcard $(SKKJISYO))
$(B)/skk_$(CHARSET).dic: tools/mkskkdic.py $(SKKJISYO)
	$(PYTHON) tools/mkskkdic.py -e $(CHARSET) -b $(SKK_KB) -o $@ $(SKKJISYO)
TREE := $(B)/tree
$(B)/tree.stamp: $(foreach a,$(APPS),$(B)/$(a).mx) $(wildcard disk/etc/* disk/doc/* disk/bas/*) $(if $(HAVE_SKK),$(B)/skk_$(CHARSET).dic) Makefile
	rm -rf $(TREE); mkdir -p $(TREE)/bin $(TREE)/etc $(TREE)/doc $(TREE)/bas $(TREE)/skk
	for a in $(APPS); do cp $(B)/$$a.mx $(TREE)/bin/$$a.mx; done
	for d in etc doc bas; do if [ -d disk/$$d ] && [ -n "$$(ls disk/$$d)" ]; then cp disk/$$d/* $(TREE)/$$d/; fi; done
	printf '# /ETC/RC.SH - run by the shell when the system starts\nstty $(CHARSET)\n' > $(TREE)/etc/rc.sh
	if [ -n "$(HAVE_SKK)" ]; then cp $(B)/skk_$(CHARSET).dic $(TREE)/skk/skk.dic; fi
	touch $@

DISK_MB ?= 16
$(B)/mk09.img: $(B)/boot.img $(B)/tree.stamp $(B)/kernel.bin tools/mkdisk.py
	$(PYTHON) tools/mkdisk.py -o $@ --boot $(B)/boot.img --map $(B)/kernel.map --size-mb $(DISK_MB) $(TREE)

run: all
	$(YSIM) -S $(B)/mk09.img $(TOP)/build/os/kernel.hex

clean:
	rm -rf $(B)

.PHONY: all run clean
