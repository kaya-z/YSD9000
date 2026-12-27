; ============================================================
; YSD9000_poc  os/hal/sdboot.s
; Version : 0.1.0
; Date    : 2026-12-27
; History :
;   0.1.0  2026-12-27  Boot ROM 1.2.0: the title line of the FPGA build names the display of the bitstream: (HDMI), (LCD) or (no screen), read from YSD8F00 FFF08.
;   0.1.0  2026-10-03  Initial release.
;   0.1.0  2026-10-03  Boot ROM title and SD card status lines.
;   0.1.0  2026-10-12  UARTBOOT (FPGA build): an image can be loaded over the UART when the card has no OS.
;   0.1.0  2026-10-09  Kernels up to 120 sectors (only frames 0-6 are mapped here; for the FUZIX port).
; Boot ROM 1.1.0 (2026-10-19): MEMTEST (FPGA build): the RAM is tested after the title ("MEMORY CHECK >>>>... OK 704K"; the > are green on the HDMI screen only).
;   0.1.0  2026-10-19  MEMTEST: "MEMORY CHECK", green > on the HDMI screen (the test writes the screen itself with MIRROR off), a blank line after OK.
;   0.1.0  2026-10-19  MEMTEST: the memory map is set up by a subroutine (setup_map); memtest tests the RAM (FPGA build, fboot.s).
;   0.1.0  2026-10-18  The title line shows the boot ROM version: "YSD9000_poc boot ROM 1.0.0" (the first release of the ROM).
; ============================================================
; SORA boot loader (runs from the boot ROM, page 7 = logical 7000, reset vector 0).
;
;   1. read LBA 0 of the SD card (YSD8003) and look for a valid "YOS1" boot block
;      (magic, header checksum, version, sane sizes);
;   2. valid  -> "DOS mode": turn the MMU on, load the kernel image and the program archive into RAM frames
;                through window page D, verify the 16-bit word checksums, map the kernel at logical 0 and
;                start it (kernel entry __kstart);
;      absent / invalid / corrupt -> "ROMFS mode": MMU off, start the kernel that is in this boot ROM,
;                programs from the ROMFS in the program ROM at physical B0000.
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
        .ifdef UARTBOOT                 ; the FPGA build: which bitstream is this (FFF08: 0 none, 1 HDMI, 2 LCD)
        ldb   r0,[0xFF08]
        mov   r6,#msg_noscr
        cmp   r0,#1
        jne   3f
        mov   r6,#msg_hdmi
3:      cmp   r0,#2
        jne   4f
        mov   r6,#msg_lcd
4:      call  puts
        .endif
        mov   r6,#msg_nl
        call  puts
        .ifdef MEMTEST
        call  setup_map                 ; the RAM is above the 64 KB that are visible without the MMU
        call  memtest
        .endif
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
        cmp   r1,#0xB0
        jhi   badhdr                    ; beyond RAM
        mov   r6,#msg_sd
        call  puts

        call  setup_map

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
        mov   r3,#0xB0                  ; program ROM: frames B0-EF
        mov   r4,#0x40
        mov   r5,#__kstart
        jmp   r5
        .endif

; ---- setup_map: the loader's memory map (kernel map): pages 0-7 boot ROM (RX), 8-B boot RAM (RW), F I/O; the MMU on
setup_map:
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
        ret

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
        ldb   r3,[0xFCAD]               ; SD_ID bit2: the word port SD_DATAW (YSD8003A): two bytes in one access, half the instructions
        and   r3,#4
        jeq   4f
        mov   r3,#64                    ; 64 x 4 words
5:      mov   r0,[0xFCB6]
        st    r0,[r2]+
        mov   r0,[0xFCB6]
        st    r0,[r2]+
        mov   r0,[0xFCB6]
        st    r0,[r2]+
        mov   r0,[0xFCB6]
        st    r0,[r2]+
        dec   r3
        jne   5b
        clr   r0
        ret
4:      mov   r3,#512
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

        .ifdef MEMTEST
; ---- memtest: the RAM (physical 00000-AFFFF, 176 frames of 4 KB) is written and read back three times: 5555, AAAA and a counter that starts at a
;      value of the frame (so that two addresses that are one cell are found).  Each pass writes all frames, then reads all frames.  The frames are seen
;      through window page D (D000-DFFF, kernel map index 1D).  "MEMORY CHECK " is printed, then one ">" for every 64 KB that is read (33 in all: 11 per pass),
;      then " OK 704K" or " NG @xxxxx" (the first address that read back wrong: 5 hex digits) -- the boot goes on in either case.  About 4 s at 4 MHz.
;      r7 pass, r8 frame, r9 start of the counter, r10 pattern / value, r11 failed (0/1), r12 and r13 the first failing frame and offset.
memtest:
        call  mt_drain                  ; the title is still in the UART's FIFO: the screen takes it from the UART as it goes out
        mov   r0,#2                     ; the HDMI screen is written directly (the > are green there): the UART's characters are not copied to it
        stb   r0,[0xFCC4]               ; YSD8005 CTRL: MIRROR off, ENABLE on
        mov   r6,#msg_mem
        call  mputs
        clr   r11
        clr   r7
mt_pass:
        clr   r8                        ; ---- write all frames
mt_w:   call  mt_map
        mov   r2,#0xD000
        mov   r3,#256                   ; 256 x 8 words
        cmp   r7,#2
        jeq   mt_wa
        mov   r10,#0x5555
        tst   r7,r7
        jeq   1f
        mov   r10,#0xAAAA
1:      st    r10,[r2]+
        st    r10,[r2]+
        st    r10,[r2]+
        st    r10,[r2]+
        st    r10,[r2]+
        st    r10,[r2]+
        st    r10,[r2]+
        st    r10,[r2]+
        dec   r3
        jne   1b
        bra   mt_wn
mt_wa:  mov   r10,r9                    ; a counter that starts at a value of the frame
1:      st    r10,[r2]+
        inc   r10
        st    r10,[r2]+
        inc   r10
        st    r10,[r2]+
        inc   r10
        st    r10,[r2]+
        inc   r10
        st    r10,[r2]+
        inc   r10
        st    r10,[r2]+
        inc   r10
        st    r10,[r2]+
        inc   r10
        st    r10,[r2]+
        inc   r10
        dec   r3
        jne   1b
mt_wn:  inc   r8
        cmp   r8,#176
        jne   mt_w
        clr   r8                        ; ---- read all frames (a wrong word ends the check of its frame in this pass: only the first one is reported)
mt_r:   call  mt_map
        mov   r2,#0xD000
        mov   r3,#256
        cmp   r7,#2
        jeq   mt_ra
        mov   r10,#0x5555
        tst   r7,r7
        jeq   1f
        mov   r10,#0xAAAA
1:      cmp   r10,[r2]+
        jne   mt_bad
        cmp   r10,[r2]+
        jne   mt_bad
        cmp   r10,[r2]+
        jne   mt_bad
        cmp   r10,[r2]+
        jne   mt_bad
        cmp   r10,[r2]+
        jne   mt_bad
        cmp   r10,[r2]+
        jne   mt_bad
        cmp   r10,[r2]+
        jne   mt_bad
        cmp   r10,[r2]+
        jne   mt_bad
        dec   r3
        jne   1b
        bra   mt_rn
mt_ra:  mov   r10,r9
1:      cmp   r10,[r2]+
        jne   mt_bad
        inc   r10
        cmp   r10,[r2]+
        jne   mt_bad
        inc   r10
        cmp   r10,[r2]+
        jne   mt_bad
        inc   r10
        cmp   r10,[r2]+
        jne   mt_bad
        inc   r10
        dec   r3
        jne   1b
        bra   mt_rn
mt_bad: tst   r11,r11                   ; the first wrong word (r2 points behind it)
        jne   mt_rn
        mov   r11,#1
        mov   r12,r8
        mov   r13,r2
        sub   r13,#0xD002
        and   r13,#0x0FFF
mt_rn:  inc   r8
        mov   r0,r8
        and   r0,#15
        jne   1f
        call  putg                      ; ">": 64 KB read
1:      cmp   r8,#176
        jne   mt_r
        inc   r7
        cmp   r7,#3
        jne   mt_pass
        tst   r11,r11
        jne   mt_ng
        mov   r6,#msg_memok
        call  mputs
        jmp   mt_end
mt_ng:  mov   r6,#msg_memng
        call  mputs
        mov   r0,r12                    ; frame (7 bits) and offset (12 bits) = 19 bits: 5 hex digits
        shr   r0,#4
        call  putnib
        mov   r0,r12
        call  putnib
        mov   r0,r13
        shr   r0,#8
        call  putnib
        mov   r0,r13
        shr   r0,#4
        call  putnib
        mov   r0,r13
        call  putnib
        mov   r0,#13
        call  putc
        mov   r0,#10
        call  putc
mt_end: call  mt_drain                  ; the UART sends the last characters; then the screen copies the UART again
        mov   r0,#3
        stb   r0,[0xFCC4]               ; MIRROR on again
        ret

; wait until the UART has sent what is in its FIFO (16 characters at most: 17 ms at 9600 baud; UART_WAIT is 4 at 4 MHz, 33 at 33.75 MHz)
mt_drain:
        mov   r4,#UART_WAIT
2:      mov   r3,#6000
1:      dec   r3
        jne   1b
        dec   r4
        jne   2b
        ret

; window page D -> frame r8 (read/write); r9 = the start value of the counter of the frame (differs between frames: two addresses that are one cell are found)
mt_map: mov   r3,#0x1D
        mov   r4,r8
        or    r4,#0xC000
        mapw  r3,r4
        mov   r9,r8
        shl   r9,#11
        add   r9,r8
        add   r9,#0x1234
        ret

; putnib: the low 4 bits of r0 as a hex digit;  putc: r0 -> the UART (polled)
putnib: and   r0,#15
        cmp   r0,#10
        jlo   1f
        add   r0,#7
1:      add   r0,#0x30
putc:   ldb   r1,[0xFC84]               ; the UART ...
        and   r1,#1
        jeq   putc
        stb   r0,[0xFC80]
hputc:  ldb   r1,[0xFCC2]               ; ... and the HDMI screen (DATA; BUSY = bit 0)
        and   r1,#1
        jne   hputc
        stb   r0,[0xFCC0]
        ret
; putg: a green ">" on the HDMI screen (ESC [ 32 m > ESC [ 0 m), a plain one on the UART
putg:   mov   r0,#0x3E
        call  ugetc
        mov   r6,#msg_green
1:      ldb   r0,[r6]+
        tst   r0,r0
        jeq   2f
        call  hputc
        bra   1b
2:      ret
ugetc:  ldb   r1,[0xFC84]
        and   r1,#1
        jeq   ugetc
        stb   r0,[0xFC80]
        ret
; mputs: r6 = NUL-terminated string -> UART and screen (LF -> CR LF)
mputs:  ldb   r0,[r6]+
        tst   r0,r0
        jeq   2f
        cmp   r0,#10
        jne   1f
        mov   r0,#13
        call  putc
        mov   r0,#10
1:      call  putc
        bra   mputs
2:      ret
msg_mem:    .asciz "MEMORY CHECK "
msg_memok:  .asciz " OK 704K\n\n"
msg_memng:  .asciz " NG @"
msg_green:  .byte 0x1B, 0x5B, 0x33, 0x32, 0x6D, 0x3E, 0x1B, 0x5B, 0x30, 0x6D, 0
        .align 2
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

msg_title:  .asciz "\nYSD9000_poc boot ROM 1.2.0"   ; the boot ROM version (not the version of this file)
msg_nl:     .asciz "\n"
        .ifdef UARTBOOT
msg_noscr:  .asciz " (no screen)"
msg_hdmi:   .asciz " (HDMI)"
msg_lcd:    .asciz " (LCD)"
        .endif
msg_sd:     .asciz "  SD card : OS found, loading (DOS mode)\n"
msg_nocard: .asciz "  SD card : not present, ROMFS mode\n"
msg_noos:   .asciz "  SD card : no OS found, ROMFS mode\n"
msg_badhdr: .asciz "  SD card : invalid OS header, ROMFS mode\n"
msg_corrupt:.asciz "  SD card : OS image corrupt, ROMFS mode\n"
