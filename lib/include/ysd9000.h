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
#define NPU_FEATURES  (*(volatile unsigned int *)0xFD34)  /* bit0 DMA */
#define NPU_DMA_IN  4                                     /* RAM -> local memory */
#define NPU_DMA_OUT 5                                     /* local memory -> RAM */
#define NPU_GEMV 1
#define NPU_ARGMAX 2
#define NPU_RELU_CMD 3
#define NPU_BUSY 1
#define NPU_DONE 2
#define NPU_ERR 4
#define NPU_F_RELU 1
#define NPU_F_BIAS 2
#define NPU_F_OUT32 4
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
