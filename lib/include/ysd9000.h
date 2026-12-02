/* ============================================================
 * YSD9000_poc  lib/include/ysd9000.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  YSD8003 register macros.
 * ============================================================ */
/* YSD9000_poc hardware access from C */
#ifndef _YSD9000_H
#define _YSD9000_H
#define UART_TX    (*(volatile unsigned char *)0xFC80)
#define UART_RX    (*(volatile unsigned char *)0xFC82)
#define UART_STAT  (*(volatile unsigned char *)0xFC84)
#define UART_BAUD  (*(volatile unsigned int *)0xFC86)
#define TMR_TCR    (*(volatile unsigned char *)0xFC90)
#define TMR_PERIOD_HI (*(volatile unsigned int *)0xFC92)
#define TMR_PERIOD_LO (*(volatile unsigned int *)0xFC94)
#define TMR_CYCLE_LO  (*(volatile unsigned int *)0xFC96)
#define TMR_CYCLE_HI  (*(volatile unsigned int *)0xFC98)
#define TMR_SW_RUNS   (*(volatile unsigned int *)0xFC9A)
#define TMR_SCORE_LO  (*(volatile unsigned int *)0xFC9C)
#define TMR_SCORE_HI  (*(volatile unsigned int *)0xFC9E)
#define IRQ_STAT   (*(volatile unsigned char *)0xFCB2)
#define IRQ_MASK   (*(volatile unsigned char *)0xFCB4)
/* YSD8003 storage controller (SD card, SPI mode; 8-bit bus) */
#define SD_CMD      (*(volatile unsigned char *)0xFCA0)   /* 0 READ_SETUP, 1 WRITE_SETUP (YSD8003A only), 2 EXEC */
#define SD_ERRCODE  (*(volatile unsigned char *)0xFCA1)   /* YSD8003A: why the last transfer failed (0 none), read only */
#define SD_STAT     (*(volatile unsigned char *)0xFCA2)   /* bit0 BUSY (first read after EXEC), bit1 ERROR, bit2 READY */
#define SD_LBA_LO   (*(volatile unsigned int *)0xFCA4)
#define SD_LBA_HI   (*(volatile unsigned int *)0xFCA6)
#define SD_BUF_PTR  (*(volatile unsigned int *)0xFCA8)    /* 0..511 */
#define SD_DATA     (*(volatile unsigned char *)0xFCAA)   /* read/write sector buffer byte, BUF_PTR++ */
#define SD_DATAW    (*(volatile unsigned int *)0xFCB6)    /* YSD8003A, SD_ID bit2: 16 bit access = two buffer bytes (the pair at BUF_PTR, low byte first), BUF_PTR += 2 */
#define SD_IRQ_CTRL (*(volatile unsigned char *)0xFCAC)   /* bit0 IRQ_EN (completion and error) */
#define SD_ID       (*(volatile unsigned char *)0xFCAD)   /* YSD8003A: bit0 writes supported, bit1 card write protected (0 on the YSD8003) */
#define SD_DISK_LO  (*(volatile unsigned int *)0xFCAE)    /* total sectors */
#define SD_DISK_HI  (*(volatile unsigned int *)0xFCB0)
#define SD_ERROR 2
#define SD_READY 4
/* YSD8007 NPU (docs/YSD8007.md): INT8 GEMV / ARGMAX / RELU on a 32 KB local memory */
#define NPU_CMD     (*(volatile unsigned char *)0xFD00)
#define NPU_STATUS  (*(volatile unsigned char *)0xFD02)   /* bit0 BUSY, bit1 DONE, bit2 ERR (write 1 to clear DONE / ERR) */
#define NPU_CTRL    (*(volatile unsigned char *)0xFD04)   /* bit0 ABORT */
#define NPU_ADDR    (*(volatile unsigned int *)0xFD06)    /* local memory pointer */
#define NPU_DATAB   (*(volatile unsigned char *)0xFD08)   /* byte at ADDR, ADDR++ */
#define NPU_DATAW   (*(volatile unsigned int *)0xFD0A)    /* word at ADDR (16 bit access), ADDR += 2 */
#define NPU_A_BASE  (*(volatile unsigned int *)0xFD10)
#define NPU_X_BASE  (*(volatile unsigned int *)0xFD12)
#define NPU_Y_BASE  (*(volatile unsigned int *)0xFD14)
#define NPU_ROWS    (*(volatile unsigned int *)0xFD16)
#define NPU_COLS    (*(volatile unsigned int *)0xFD18)
#define NPU_B_BASE  (*(volatile unsigned int *)0xFD1A)
#define NPU_SHIFT   (*(volatile unsigned int *)0xFD1C)
#define NPU_FLAGS   (*(volatile unsigned int *)0xFD1E)
#define NPU_RESULT  (*(volatile unsigned int *)0xFD20)
#define NPU_RESMAX  (*(volatile int *)0xFD22)
#define NPU_CYCLES  (*(volatile unsigned int *)0xFD24)
#define NPU_ID      (*(volatile unsigned int *)0xFD26)    /* 0x8007 */
#define NPU_MACS    (*(volatile unsigned int *)0xFD28)
#define NPU_MEMSZ   (*(volatile unsigned int *)0xFD2A)    /* in units of 256 bytes */
#define NPU_DMA_RAM_L (*(volatile unsigned int *)0xFD2C)  /* DMA: RAM byte address (physical), bits 15:0 */
#define NPU_DMA_RAM_H (*(volatile unsigned int *)0xFD2E)  /* DMA: RAM byte address bits 18:16 */
#define NPU_DMA_LOC   (*(volatile unsigned int *)0xFD30)  /* DMA: local memory byte address */
#define NPU_DMA_LEN   (*(volatile unsigned int *)0xFD32)  /* DMA: length in bytes (even, 2..32768) */
#define NPU_FEATURES  (*(volatile unsigned int *)0xFD34)  /* bit0 DMA, bit1 INT16 */
#define NPU_DMA_IN  4                                     /* RAM -> local memory */
#define NPU_DMA_OUT 5                                     /* local memory -> RAM */
#define NPU_GEMV16 6                                      /* INT16 GEMV (FEATURES bit1): 4 elements per local word */
#define NPU_GEMV 1
#define NPU_ARGMAX 2
#define NPU_RELU_CMD 3
#define NPU_BUSY 1
#define NPU_DONE 2
#define NPU_ERR 4
#define NPU_F_RELU 1
#define NPU_F_BIAS 2
#define NPU_F_OUT32 4
/* YSD8008 GPU (docs/YSD8008.md): FD40-FD7F */
#define GPU_CMD     (*(volatile unsigned char *)0xFD40)
#define GPU_STATUS  (*(volatile unsigned char *)0xFD42)   /* bit0 BUSY, bit1 DONE, bit2 ERR (write 1 to clear DONE / ERR), bit3 VBLANK, bit4 FLIP */
#define GPU_CTRL    (*(volatile unsigned char *)0xFD44)   /* bit0 ABORT */
#define GPU_MODE    (*(volatile unsigned char *)0xFD46)   /* bit0 ON (picture), bit1 OVER (text over the picture) */
#define GPU_DRAW    (*(volatile unsigned char *)0xFD48)   /* surface drawn to */
#define GPU_SHOW    (*(volatile unsigned char *)0xFD4A)   /* surface shown (takes effect at the next frame) */
#define GPU_X0      (*(volatile int *)0xFD4C)
#define GPU_Y0      (*(volatile int *)0xFD4E)
#define GPU_X1      (*(volatile int *)0xFD50)
#define GPU_Y1      (*(volatile int *)0xFD52)
#define GPU_COLOR   (*(volatile unsigned int *)0xFD54)
#define GPU_PIDX    (*(volatile unsigned char *)0xFD56)
#define GPU_PDAT    (*(volatile unsigned char *)0xFD58)   /* write R, G, B: the third write sets the entry PIDX and advances it */
#define GPU_WADDR_L (*(volatile unsigned int *)0xFD5A)
#define GPU_WADDR_H (*(volatile unsigned char *)0xFD5C)
#define GPU_PDATA   (*(volatile unsigned char *)0xFD5E)   /* the pixel of PEEK / POKE */
#define GPU_FRAME   (*(volatile unsigned int *)0xFD62)
#define GPU_SRC     (*(volatile unsigned int *)0xFD64)    /* BLIT source: 0 / 1 = a surface, 2 = the RAM */
#define GPU_SX      (*(volatile int *)0xFD66)
#define GPU_SY      (*(volatile int *)0xFD68)
#define GPU_W       (*(volatile unsigned int *)0xFD6A)
#define GPU_H       (*(volatile unsigned int *)0xFD6C)
#define GPU_SADDR_L (*(volatile unsigned int *)0xFD6E)    /* SRC = 2: the physical RAM address of the top left pixel */
#define GPU_SADDR_H (*(volatile unsigned int *)0xFD70)
#define GPU_SPITCH  (*(volatile unsigned int *)0xFD72)    /* SRC = 2: bytes from a row to the next */
#define GPU_X2      (*(volatile unsigned int *)0xFD74)    /* TRI: the third vertex (signed 16 bits) */
#define GPU_Y2      (*(volatile unsigned int *)0xFD76)
#define GPU_RAMP    (*(volatile unsigned int *)0xFD78)    /* TRIA: the first index of the 16 colours of the edges (RAMP + 1 .. RAMP + 15: from the background to COLOR) */
#define GPU_QUEUE   (*(volatile unsigned int *)0xFD7A)    /* bit0 on (while the GPU is idle); read: bits 11:8 the commands waiting, bit 12 full */
#define GPU_QEN     1
#define GPU_QFULL   0x1000
#define GPU_FEATURES (*(volatile unsigned int *)0xFD7C)
#define GPU_ID      (*(volatile unsigned int *)0xFD7E)    /* 0x8008 */
#define GPU_PIXEL 1
#define GPU_LINE  2
#define GPU_FILL  3
#define GPU_CLS   4
#define GPU_PEEK  5                                       /* PDATA = the pixel at WADDR, WADDR++ */
#define GPU_POKE  6                                       /* the pixel at WADDR = PDATA, WADDR++ */
#define GPU_HSPAN 7                                       /* X0..X1 on the row Y0 */
#define GPU_BLIT  8                                       /* W x H from SRC to (X0, Y0) */
#define GPU_BLITK 9                                       /* the same, the pixels equal to COLOR are not copied */
#define GPU_LINEA 13                                      /* a line with anti-aliased edges: the pixels are RAMP + 1 .. RAMP + 15 (the part of the pixel that is covered), COLOR when all of it is */
#define GPU_LIST  12                                      /* the commands of a list in the RAM: SADDR = the first, W = the number (16 bytes each: cmd | draw << 8, X0, Y0, X1, Y1, X2, Y2, COLOR | RAMP << 8; cmd 0 ends) */
#define GPU_TRIA  11                                      /* TRI with anti-aliased edges: the edge pixels are RAMP + 1 .. RAMP + 15 (the part of the pixel that is inside) */
#define GPU_TRI   10                                      /* a filled triangle (X0,Y0) (X1,Y1) (X2,Y2): the edges as LINE draws them, every row between its edge pixels */
#define GPU_BUSY  1
#define GPU_DONE  2
#define GPU_ERR   4
#define GPU_VBLANK 8
#define GPU_FLIP  16
#define SIM_EXIT   (*(volatile unsigned char *)0xFF00)
#define SIM_PUTC   (*(volatile unsigned char *)0xFF02)
#define SIM_OSRUN  (*(volatile unsigned char *)0xFF04)     /* A4: the boot loader has started the OS (LED4 of the FPGA board) */
#define SIM_RESET  (*(volatile unsigned char *)0xFF06)     /* A5: reset the system (CPU and peripherals; RAM stays), when the UART has sent what it holds */
/* TCR bits */
#define TCR_TIMER_EN 0x01
#define TCR_IRQ_EN   0x02
#define TCR_SW_START 0x04
#define TCR_SW_STOP  0x08
#define TCR_SW_BUSY  0x10
#define TCR_IRQ_ACK  0x20
/* CPU special registers via inline asm */
static inline unsigned int __cyclo(void)
{
    unsigned int v;
    __asm__ volatile ("mfsr %0, cyclo" : "=r"(v));
    return v;
}
#endif
