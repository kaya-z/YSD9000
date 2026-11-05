/* ============================================================
 * YSD9000_poc  src/common/ysd_isa.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-24  UNARY 11 = TSTZ (docs/ISA.md 0.3.0).
 * ============================================================ */
/* YSD9000_poc ISA definitions — shared by assembler, simulator, disassembler.
 * Authoritative description: docs/ISA.md */
#ifndef YSD_ISA_H
#define YSD_ISA_H

#include <stdint.h>

/* ---- instruction word fields: OP5[15:11] A[10:7] B[6:3] X[2:0] ---- */
#define I_OP5(w)  (((w) >> 11) & 0x1F)
#define I_A(w)    (((w) >> 7) & 0xF)
#define I_B(w)    (((w) >> 3) & 0xF)
#define I_X(w)    ((w) & 7)
#define I_ENC(op, a, b, x) ((uint16_t)(((op) << 11) | ((a) << 7) | ((b) << 3) | (x)))
/* short branch: [15:13]=111 cond[12:9] disp9[8:0] */
#define I_ISBCC(w)   (((w) >> 13) == 7)
#define I_BCOND(w)   (((w) >> 9) & 0xF)
#define I_BDISP(w)   ((int)((((w) & 0x1FF) ^ 0x100) - 0x100))
#define I_ENC_BCC(cc, d) ((uint16_t)(0xE000 | ((cc) << 9) | ((d) & 0x1FF)))

enum {
    OP_SYS = 0, OP_MOV, OP_ADD, OP_ADC, OP_SUB, OP_SBC, OP_AND, OP_OR, OP_XOR,
    OP_CMP, OP_TST, OP_SHL, OP_SHR, OP_SAR, OP_MULDIV, OP_UNARY,
    OP_LDB, OP_LDBS, OP_ST, OP_STB, OP_JMP, OP_CALL, OP_LEA, OP_XCHG,
    OP_SCC, OP_PUSHM, OP_POPM, OP_STR   /* STUDY: OP5=27 is the string instruction (docs/STRINSN.md) */
};

/* operand modes X */
enum { M_REG = 0, M_IMM16, M_IND, M_IDX, M_POSTINC, M_PREDEC, M_IMM4, M_ABS };
/* jump target modes */
#define M_PCREL 6

/* SYS X values */
enum { SYS_CTL = 0, SYS_TRAP, SYS_MFSR, SYS_MTSR, SYS_MAPW, SYS_MAPR, SYS_LDU, SYS_STU };
/* SYS_CTL A values */
enum { CTL_NOP = 0, CTL_HALT, CTL_RET, CTL_RETI, CTL_EI, CTL_DI, CTL_BRK, CTL_WAIT,
       CTL_CLC, CTL_SEC, CTL_CLV };

/* MULDIV X */
enum { MD_MUL = 0, MD_MULH, MD_MULHU, MD_DIV, MD_DIVU, MD_MOD, MD_MODU };
/* UNARY B */
enum { U_NOT = 0, U_NEG, U_SXT, U_ZXT, U_SWAB, U_ROL, U_ROR, U_RCL, U_RCR, U_INC, U_DEC, U_TSTZ };

/* condition codes */
enum { CC_AL = 0, CC_EQ, CC_NE, CC_CS, CC_CC, CC_MI, CC_PL, CC_VS, CC_VC,
       CC_HI, CC_LS, CC_GE, CC_LT, CC_GT, CC_LE, CC_NV };

/* PSW */
#define PSW_C  0x0001
#define PSW_V  0x0002
#define PSW_Z  0x0004
#define PSW_N  0x0008
#define PSW_IE 0x0010
#define PSW_U  0x0100

/* special registers */
enum { SR_PSW = 0, SR_USP, SR_KSP, SR_VBR, SR_MMUCTL, SR_CYCLO, SR_CYCHI, SR_CPUID,
       SR_FADDR, SR_FCAUSE, SR_IRQMASK, SR_IRQSTAT };
#define YSD_CPUID 0x9001

/* exception vectors */
enum { VEC_RESET = 0, VEC_ILLEGAL = 1, VEC_PRIV = 2, VEC_ADDR = 3, VEC_PFAULT = 4,
       VEC_PROT = 5, VEC_DIV0 = 6, VEC_BUS = 7, VEC_BRK = 8,
       VEC_TRAP0 = 16, VEC_IRQ0 = 32, VEC_IRQ1 = 33, VEC_COUNT = 64 };

/* page entry */
#define PE_V   0x8000
#define PE_W   0x4000
#define PE_X   0x2000
#define PE_PPN 0x00FF
#define FC_WRITE 1
#define FC_FETCH 2
#define FC_USER  4

/* physical memory map */
#define PHYS_MASK   0xFFFFFu
#define RAM_BASE    0x00000u
#define RAM_SIZE    0x80000u
#define PROM_BASE   0x80000u
#define PROM_END    0xF0000u
#define BROM_BASE   0xF0000u
#define BROM_SIZE   0x08000u
#define BRAM_BASE   0xF8000u
#define BRAM_SIZE   0x04000u
#define UART_BASE   0xFFC80u   /* YSD8001 */
#define TIMER_BASE  0xFFC90u   /* YSD8002 */
#define INTC_BASE   0xFFCB2u   /* YSD8004 */
#define SIMCTL_BASE 0xFFF00u   /* simulator only */

/* mnemonic tables (index = enum value) */
static const char *const ysd_cc_names[16] = {
    "al", "eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le", "nv" };
static const char *const ysd_alu_names[16] = {
    "sys", "mov", "add", "adc", "sub", "sbc", "and", "or", "xor", "cmp", "tst",
    "shl", "shr", "sar", "muldiv", "unary" };
static const char *const ysd_md_names[8] = { "mul", "mulh", "mulhu", "div", "divu", "mod", "modu", "md7" };
static const char *const ysd_un_names[16] = {
    "not", "neg", "sxt", "zxt", "swab", "rol", "ror", "rcl", "rcr", "inc", "dec", "tstz",
    "un12", "un13", "un14", "un15" };
static const char *const ysd_ctl_names[16] = {
    "nop", "halt", "ret", "reti", "ei", "di", "brk", "wait", "clc", "sec", "clv",
    "ctl11", "ctl12", "ctl13", "ctl14", "ctl15" };
static const char *const ysd_sr_names[16] = {
    "psw", "usp", "ksp", "vbr", "mmuctl", "cyclo", "cychi", "cpuid", "faddr", "fcause",
    "irqmask", "irqstat", "sr12", "sr13", "sr14", "sr15" };

/* does this mode carry an extension word? */
static inline int ysd_mode_has_ext(int x) { return x == M_IMM16 || x == M_IDX || x == M_ABS; }

/* number of words (1 or 2) of an instruction given its first word */
static inline int ysd_insn_words(uint16_t w)
{
    if (I_ISBCC(w)) return 1;
    int op = I_OP5(w), x = I_X(w);
    switch (op) {
    case OP_MOV: case OP_ADD: case OP_ADC: case OP_SUB: case OP_SBC: case OP_AND:
    case OP_OR: case OP_XOR: case OP_CMP: case OP_TST: case OP_SHL: case OP_SHR:
    case OP_SAR: case OP_LDB: case OP_LDBS: case OP_ST: case OP_STB: case OP_XCHG:
        return ysd_mode_has_ext(x) ? 2 : 1;
    case OP_JMP: case OP_CALL: case OP_LEA:
        return (ysd_mode_has_ext(x) || x == M_PCREL) ? 2 : 1;
    case OP_PUSHM: case OP_POPM:
        return 2;
    default:
        return 1;
    }
}

#endif
