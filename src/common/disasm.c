/* ============================================================
 * YSD9000_poc  src/common/disasm.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* YSD9000 disassembler (shared by ysd-sim trace and ysd-objdump) */
#include "yof.h"
#include "ysd_isa.h"

static const char *rn(int r)
{
    static char t[16][4];
    if (r == 15) return "sp";
    if (!t[r][0]) snprintf(t[r], 4, "r%d", r);
    return t[r];
}

/* source operand text; ext is the extension word if any */
static void src_text(char *o, size_t n, int x, int b, uint16_t ext, int byteop)
{
    (void)byteop;
    switch (x) {
    case M_REG:     snprintf(o, n, "%s", rn(b)); break;
    case M_IMM16:   snprintf(o, n, "#0x%04X", ext); break;
    case M_IND:     snprintf(o, n, "[%s]", rn(b)); break;
    case M_IDX:     snprintf(o, n, "[%s%+d]", rn(b), (int16_t)ext); break;
    case M_POSTINC: snprintf(o, n, "[%s]+", rn(b)); break;
    case M_PREDEC:  snprintf(o, n, "-[%s]", rn(b)); break;
    case M_IMM4:    snprintf(o, n, "#%d", (b ^ 8) - 8); break;
    default:        snprintf(o, n, "[0x%04X]", ext); break;
    }
}

int ysd_disasm(const uint8_t *code, uint16_t pc, char *out, size_t outsz)
{
    uint16_t w = code[0] | (code[1] << 8);
    int nw = ysd_insn_words(w);
    uint16_t ext = nw == 2 ? (code[2] | (code[3] << 8)) : 0;
    char s[48];
    int op = I_OP5(w), a = I_A(w), b = I_B(w), x = I_X(w);

    if (I_ISBCC(w)) {
        uint16_t t = pc + 2 + 2 * I_BDISP(w);
        snprintf(out, outsz, "b%s 0x%04X", I_BCOND(w) == CC_AL ? "ra" : ysd_cc_names[I_BCOND(w)], t);
        return 2;
    }
    switch (op) {
    case OP_SYS:
        switch (x) {
        case SYS_CTL:  snprintf(out, outsz, "%s", ysd_ctl_names[a]); break;
        case SYS_TRAP: snprintf(out, outsz, "trap #%d", a); break;
        case SYS_MFSR: snprintf(out, outsz, "mfsr %s,%s", rn(a), ysd_sr_names[b]); break;
        case SYS_MTSR: snprintf(out, outsz, "mtsr %s,%s", ysd_sr_names[b], rn(a)); break;
        case SYS_MAPW: snprintf(out, outsz, "mapw %s,%s", rn(a), rn(b)); break;
        case SYS_MAPR: snprintf(out, outsz, "mapr %s,%s", rn(a), rn(b)); break;
        case SYS_LDU:  snprintf(out, outsz, "ldu %s,[%s]", rn(a), rn(b)); break;
        default:       snprintf(out, outsz, "stu %s,[%s]", rn(a), rn(b)); break;
        }
        return 2;
    case OP_MOV: case OP_ADD: case OP_ADC: case OP_SUB: case OP_SBC: case OP_AND:
    case OP_OR: case OP_XOR: case OP_CMP: case OP_TST: case OP_SHL: case OP_SHR:
    case OP_SAR: case OP_LDB: case OP_LDBS:
        src_text(s, sizeof s, x, b, ext, op == OP_LDB || op == OP_LDBS);
        if ((op == OP_SHL || op == OP_SHR || op == OP_SAR) && x == M_IMM4) snprintf(s, sizeof s, "#%d", b);
        snprintf(out, outsz, "%s %s,%s", op == OP_LDB ? "ldb" : op == OP_LDBS ? "ldbs" : ysd_alu_names[op], rn(a), s);
        break;
    case OP_MULDIV:
        snprintf(out, outsz, "%s %s,%s", ysd_md_names[x], rn(a), rn(b));
        break;
    case OP_UNARY:
        snprintf(out, outsz, "%s %s", ysd_un_names[b], rn(a));
        break;
    case OP_ST: case OP_STB:
        src_text(s, sizeof s, x, b, ext, op == OP_STB);
        snprintf(out, outsz, "%s %s,%s", op == OP_ST ? "st" : "stb", rn(a), s);
        break;
    case OP_JMP: case OP_CALL: {
        const char *m = op == OP_JMP ? "j" : "call";
        char cc[8] = "";
        if (a != CC_AL) snprintf(cc, sizeof cc, "%s", ysd_cc_names[a]);
        if (x == M_PCREL) snprintf(s, sizeof s, "pc%+d (0x%04X)", (int16_t)ext, (uint16_t)(pc + 4 + (int16_t)ext));
        else if (x == M_IMM16) snprintf(s, sizeof s, "0x%04X", ext);
        else src_text(s, sizeof s, x, b, ext, 0);
        if (op == OP_JMP && a == CC_AL) snprintf(out, outsz, "jmp %s", s);
        else if (op == OP_JMP) snprintf(out, outsz, "j%s %s", cc, s);
        else snprintf(out, outsz, "%s%s %s", m, cc, s);
        break;
    }
    case OP_LEA:
        if (x == M_PCREL) snprintf(s, sizeof s, "[pc%+d] (0x%04X)", (int16_t)ext, (uint16_t)(pc + 4 + (int16_t)ext));
        else src_text(s, sizeof s, x, b, ext, 0);
        snprintf(out, outsz, "lea %s,%s", rn(a), s);
        break;
    case OP_XCHG:
        src_text(s, sizeof s, x, b, ext, 0);
        snprintf(out, outsz, "xchg %s,%s", rn(a), s);
        break;
    case OP_SCC:
        snprintf(out, outsz, "set%s %s", ysd_cc_names[b], rn(a));
        break;
    case OP_PUSHM: case OP_POPM:
        snprintf(out, outsz, "%s #0x%04X", op == OP_PUSHM ? "pushm" : "popm", ext);
        break;
    default:
        snprintf(out, outsz, ".word 0x%04X", w);
        return 2;
    }
    return nw * 2;
}
