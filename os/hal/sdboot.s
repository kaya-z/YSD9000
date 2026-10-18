; ============================================================
; YSD9000_poc  os/hal/sdboot.s
; Version : 0.1.0
; Date    : 2026-10-18
; History :
;   0.1.0  2026-10-03  Initial release.
;   0.1.0  2026-10-03  Boot ROM title and SD card status lines.
;   0.1.0  2026-10-12  UARTBOOT (FPGA build): an image can be loaded over the UART when the card has no OS.
;   0.1.0  2026-10-09  Kernels up to 120 sectors (only frames 0-6 are mapped here; for the FUZIX port).
;   0.1.0  2026-10-18  The title line shows the boot ROM version: "YSD9000_poc boot ROM 1.0.0" (the first release of the ROM).
; ============================================================
; YMK boot loader (runs from the boot ROM, page 7 = logical 7000, reset vector 0).
;
;   1. read LBA 0 of the SD card (YSD8003) and look for a valid "YOS1" boot block
;      (magic, header checksum, version, sane sizes);
;   2. valid  -> "DOS mode": turn the MMU on, load the kernel image and the program archive into RAM frames
;                through window page D, verify the 16-bit word checksums, map the kernel at logical 0 and
;                start it (kernel entry __kstart);
;      absent / invalid / corrupt -> "ROMFS mode": MMU off, start the kernel that is in this boot ROM,
;                programs from the ROMFS in the program ROM at physical 80000.
;
; Hand-over to the kernel (__kstart):  r0 = boot mode (0 ROMFS, 1 DOS)   r1 = first kernel frame (PPN)
;   r2 = number of kernel frames   r3 = first program-archive frame (PPN)   r4 = number of program frames
;
; Boot block (little-endian words, 512 bytes, see src/tools/mkdisk.c):
;   +0 "YOS1"  +4 version(1)  +8 kernel LBA(32)  +12 kernel sectors  +14 kernel word-sum  +16 kernel PPN
;   +18 kernel entry  +20 program LBA(32)  +24 program sectors  +26 program word-sum  +28 program PPN
;   +32 name  +510 header checksum (all 256 header words sum to 0)
; Scratch: boot RAM B7F0.. (variables) and B800.. (boot block copy); stack BFFE (before the kernel starts).

        .equ  HDR,    0xB800
        .equ  V_KFR,  0xB7F0            ; kernel frames
        .equ  V_PFR,  0xB7F2            ; program frames
        .equ  V_UMODE, 0xB7F4           ; 0x5AA5 = the image comes from the UART (FPGA build, UARTBOOT)

        .section .boot, "x"
        .align 2
        .global __reset
__reset:
        mov   sp,#0xBFFE
        mov   r6,#msg_title
        call  puts
read_hdr:
        clr   r0                        ; LBA 0
        clr   r1
        mov   r2,#HDR
        call  sd_read
        tst   r0,r0
        jne   nocard
        mov   r0,[HDR]                  ; magic "YOS1"
        cmp   r0,#0x4F59
        jne   noos
        mov   r0,[HDR+2]
        cmp   r0,#0x3153
        jne   noos
        mov   r2,#HDR                   ; header checksum
        mov   r3,#256
        clr   r4
        call  sumwords
        tst   r4,r4
        jne   badhdr
        mov   r0,[HDR+4]                ; version
        cmp   r0,#1
        jne   badhdr
        mov   r0,[HDR+12]               ; kernel sectors: 1..120 (15 frames; only frames 0-6 are mapped here, page 7 is the boot loader)
        tst   r0,r0
        jeq   badhdr
        cmp   r0,#120
        jhi   badhdr
        add   r0,#7
        shr   r0,#3                     ; kernel frames
        st    r0,[V_KFR]
        mov   r1,[HDR+24]               ; program sectors
        tst   r1,r1
        jeq   badhdr
        add   r1,#7
        shr   r1,#3                     ; program frames
        st    r1,[V_PFR]
        mov   r2,[HDR+16]               ; kernel PPN
        add   r0,r2
        mov   r3,[HDR+28]               ; program PPN
        cmp   r0,r3
        jhi   badhdr                    ; kernel frames overlap the program frames
        add   r1,r3
        cmp   r1,#0x80
        jhi   badhdr                    ; beyond RAM
        mov   r6,#msg_sd
        call  puts

        ; ---- loader memory map (kernel map): pages 0-7 boot ROM (RX), 8-B boot RAM (RW), F I/O
        clr   r2
1:      mov   r3,r2
        or    r3,#16
        mov   r4,r2
        add   r4,#0xF0                  ; page n -> frame F0+n (ROM F0-F7, boot RAM F8-FB)
        cmp   r2,#8
        jhs   2f
        or    r4,#0xA000
        bra   3f
2:      or    r4,#0xC000
3:      mapw  r3,r4
        inc   r2
        cmp   r2,#12
        jne   1b
        mov   r3,#0x1F
        mov   r4,#0xC0FF
        mapw  r3,r4
        mov   r0,#1
        mtsr  mmuctl,r0

        ; ---- load and verify the kernel image, then the program archive
        mov   r8,[HDR+8]
        mov   r9,[HDR+10]
        mov   r10,[HDR+12]
        mov   r11,[HDR+16]
        call  load_image
        tst   r0,r0
        jne   corrupt
        mov   r0,[HDR+14]
        cmp   r13,r0
        jne   corrupt
        mov   r8,[HDR+20]
        mov   r9,[HDR+22]
        mov   r10,[HDR+24]
        mov   r11,[HDR+28]
        call  load_image
        tst   r0,r0
        jne   corrupt
        mov   r0,[HDR+26]
        cmp   r13,r0
        jne   corrupt

        ; ---- map the kernel image at logical 0 and start it
        clr   r2
        mov   r5,[HDR+16]
        mov   r6,[V_KFR]                ; map at most frames 0-6: a larger kernel maps the rest itself
        cmp   r6,#7
        jls   5f
        mov   r6,#7
5:
4:      mov   r3,r2
        or    r3,#16
        mov   r4,r5
        or    r4,#0xA000
        mapw  r3,r4
        inc   r2
        inc   r5
        cmp   r2,r6
        jne   4b
        mov   r7,#0xA4                  ; tell the hardware that the OS is started (YSD8F00 FFF04: the LED "OS run" of the FPGA board)
        stb   r7,[0xFF04]
        mov   r0,#1
        mov   r1,[HDR+16]
        mov   r2,[V_KFR]
        mov   r3,[HDR+28]
        mov   r4,[V_PFR]
        mov   r5,[HDR+18]
        jmp   r5

nocard: mov   r6,#msg_nocard
        bra   fallback
noos:   mov   r6,#msg_noos
        bra   fallback
badhdr: mov   r6,#msg_badhdr
        bra   fallback
corrupt:mov   r6,#msg_corrupt
fallback:
        call  puts
        .ifdef UARTBOOT
        call  uart_try                  ; no OS on the card: wait a few seconds for an image on the UART (FPGA board)
        mov   r6,#msg_stop              ; the FPGA boot ROM holds the loader only (no kernel, no program ROM)
        call  puts
        halt
        .else
        clr   r0                        ; MMU off (a no-op if it was never turned on)
        mtsr  mmuctl,r0
        mov   r1,#0xF0                  ; kernel in the boot ROM: frames F0-F7
        mov   r2,#8
        mov   r3,#0x80                  ; program ROM: frames 80-EF
        mov   r4,#0x70
        mov   r5,#__kstart
        jmp   r5
        .endif

; ---- sd_read: r0 = LBA low, r1 = LBA high, r2 = destination (advanced by 512).  r0 = 0 ok / 1 error
sd_read:
        .ifdef UARTBOOT
        mov   r3,[V_UMODE]
        cmp   r3,#0x5AA5
        jeq   uart_read
        .endif
        st    r0,[0xFCA4]
        st    r1,[0xFCA6]
        clr   r0
        stb   r0,[0xFCA0]               ; READ_SETUP
        mov   r0,#2
        stb   r0,[0xFCA0]               ; EXEC
1:      ldb   r0,[0xFCA2]               ; STAT: BUSY (first read) / 0 (in flight) / ERROR / READY
        mov   r3,r0
        and   r3,#6
        jeq   1b                        ; the controller's timeouts guarantee that one of them comes
        and   r0,#2
        jne   2f
        mov   r3,#512
3:      ldb   r0,[0xFCAA]
        stb   r0,[r2]+
        dec   r3
        jne   3b
        clr   r0
        ret
2:      mov   r0,#1
        ret

        .ifdef UARTBOOT
; ---- UART boot (FPGA): the sender transmits the SD card image (header sector, kernel, program archive) after the sync byte A5;
;      the loader sends '.' when it is ready for the next 512-byte sector, so the sender never outruns the 16-byte receive FIFO.
uart_try:
        mov   r0,[V_UMODE]
        cmp   r0,#0x5AA5
        jeq   9f                        ; the UART image failed once: do not ask again
        mov   r6,#msg_uart
        call  puts
        mov   r8,#UART_WAIT             ; outer loop count: about 5 s (set for the clock by fpga/fpga.mk: fclk.s)
1:      mov   r9,#0xFFFF
2:      ldb   r0,[0xFC84]
        and   r0,#2
        jne   3f
        dec   r9
        jne   2b
        dec   r8
        jne   1b
9:      ret                             ; timeout: continue with the ROMFS fallback
3:      ldb   r0,[0xFC82]
        mov   r1,#2
        stb   r1,[0xFC84]
        cmp   r0,#0xA5
        jne   2b
        mov   r0,#0x5AA5
        st    r0,[V_UMODE]
        clr   r0
        mtsr  mmuctl,r0
        mov   sp,#0xBFFE
        bra   read_hdr
; uart_read: r2 = destination (advanced by 512) -> r0 = 0.  '.' = ready for the next sector; the sender waits for it
uart_read:
1:      ldb   r0,[0xFC84]
        and   r0,#1
        jeq   1b
        mov   r0,#0x2E
        stb   r0,[0xFC80]               ; '.'
        mov   r3,#512
2:      ldb   r0,[0xFC84]
        and   r0,#2
        jeq   2b
        ldb   r0,[0xFC82]
        mov   r1,#2
        stb   r1,[0xFC84]
        stb   r0,[r2]+
        dec   r3
        jne   2b
        clr   r0
        ret
msg_stop:   .asciz "  no OS on the card and no image on the UART: stopped\n"
msg_uart:   .asciz "  UART boot : send the image now (A5 + SD card image), 5 s\n"
        .align 2                        ; (the code behind the strings starts on an even address)
        .endif

; ---- sumwords: r2 = address, r3 = word count, r4 = accumulator (16-bit sum)
sumwords:
1:      mov   r0,[r2]+
        add   r4,r0
        dec   r3
        jne   1b
        ret

; ---- load_image: r8 = LBA low, r9 = LBA high, r10 = sectors, r11 = first frame.  r13 = word sum, r0 = 0 ok / 1 error
;      sector k goes to frame r11 + k/8 offset (k%8)*512, written through window page D (kernel-map page 13)
load_image:
        clr   r13
        clr   r12
1:      tst   r10,r10
        jeq   9f
        tst   r12,r12
        jne   2f
        mov   r3,#0x1D
        mov   r4,r11
        or    r4,#0xC000
        mapw  r3,r4
2:      mov   r2,r12
        shl   r2,#9
        add   r2,#0xD000
        mov   r7,r2
        mov   r0,r8
        mov   r1,r9
        call  sd_read
        tst   r0,r0
        jne   8f
        mov   r2,r7
        mov   r3,#256
        mov   r4,r13
        call  sumwords
        mov   r13,r4
        add   r8,#1
        adc   r9,#0
        dec   r10
        inc   r12
        cmp   r12,#8
        jne   1b
        clr   r12
        inc   r11
        bra   1b
9:      clr   r0
        ret
8:      mov   r0,#1
        ret

; ---- puts: r6 = NUL-terminated string -> UART (polled)
puts:   ldb   r0,[r6]+
        tst   r0,r0
        jeq   2f
        cmp   r0,#10                    ; LF -> CR LF (terminals do not return to column 0 on LF)
        jne   1f
3:      ldb   r1,[0xFC84]
        and   r1,#1
        jeq   3b
        mov   r1,#13
        stb   r1,[0xFC80]
1:      ldb   r1,[0xFC84]
        and   r1,#1
        jeq   1b
        stb   r0,[0xFC80]
        bra   puts
2:      ret

msg_title:  .asciz "\nYSD9000_poc boot ROM 1.0.0\n"   ; the boot ROM version (not the version of this file)
msg_sd:     .asciz "  SD card : OS found, loading (DOS mode)\n"
msg_nocard: .asciz "  SD card : not present, ROMFS mode\n"
msg_noos:   .asciz "  SD card : no OS found, ROMFS mode\n"
msg_badhdr: .asciz "  SD card : invalid OS header, ROMFS mode\n"
msg_corrupt:.asciz "  SD card : OS image corrupt, ROMFS mode\n"
