/*
 * z80recomp.c — Static Z80 basic-block recompiler for Neo Geo M1 sound ROMs.
 * Reads <rom_dir>/201-m1.m1 (first 32 KiB) at build time and emits an
 * includable C implementation (z80_recomp_mslug.inc) with FNV-1a verification
 * and seamless z80_step fallback for uncovered/BIOS/post-EI/HALT states.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define Z80_ROM_WIN 0x8000u

typedef enum {
    FLOW_NEXT = 0,
    FLOW_JP,
    FLOW_JCC,
    FLOW_JR,
    FLOW_JRCC,
    FLOW_DJNZ,
    FLOW_CALL,
    FLOW_CCC,
    FLOW_RET,
    FLOW_RCC,
    FLOW_RETI,
    FLOW_RST,
    FLOW_JP_HL,
    FLOW_HALT,
    FLOW_EI,
    FLOW_PREFIX_CB,
    FLOW_PREFIX_ED,
    FLOW_PREFIX_XY,
} FlowKind;

typedef struct {
    uint8_t len;
    FlowKind flow;
    uint16_t target;
    uint8_t op;
    uint8_t op2;
    int8_t disp;
    uint8_t imm8;
    uint16_t imm16;
} InsnInfo;

static uint8_t s_rom[Z80_ROM_WIN];
static uint8_t s_visited[Z80_ROM_WIN];
static uint8_t s_is_entry[Z80_ROM_WIN];
static uint16_t s_blk_id[Z80_ROM_WIN];
static InsnInfo s_insns[Z80_ROM_WIN];
static uint16_t s_queue[Z80_ROM_WIN * 2];
static size_t s_q_head = 0, s_q_tail = 0;

static void enqueue_pc(uint16_t pc, bool mark_entry) {
    if (pc >= Z80_ROM_WIN) return;
    if (mark_entry) s_is_entry[pc] = 1;
    if (!s_visited[pc] && s_q_tail < sizeof(s_queue) / sizeof(s_queue[0])) {
        s_queue[s_q_tail++] = pc;
    }
}

static inline uint16_t rd16(uint16_t pc) {
    return (uint16_t)(s_rom[pc & 0x7FFFu] | ((uint16_t)s_rom[(pc + 1u) & 0x7FFFu] << 8));
}

static void decode_insn(uint16_t pc, InsnInfo *out) {
    memset(out, 0, sizeof(*out));
    uint8_t op = s_rom[pc];
    out->op = op;

    if (op == 0xDDu || op == 0xFDu) {
        uint8_t op2 = s_rom[(pc + 1u) & 0x7FFFu];
        out->op2 = op2;
        out->flow = (op2 == 0xE9u) ? FLOW_JP_HL : FLOW_PREFIX_XY;
        if (op2 == 0xCBu) {
            out->len = 4;
            out->disp = (int8_t)s_rom[(pc + 2u) & 0x7FFFu];
            out->imm8 = s_rom[(pc + 3u) & 0x7FFFu];
        } else if (op2 == 0x21u || op2 == 0x22u || op2 == 0x2Au) {
            out->len = 4;
            out->imm16 = rd16((uint16_t)(pc + 2u));
        } else if (op2 == 0x36u) {
            out->len = 4;
            out->disp = (int8_t)s_rom[(pc + 2u) & 0x7FFFu];
            out->imm8 = s_rom[(pc + 3u) & 0x7FFFu];
        } else if (op2 == 0x34u || op2 == 0x35u ||
                   ((op2 & 0xC0u) == 0x40u && op2 != 0x76u &&
                    ((op2 & 7u) == 6u || ((op2 >> 3) & 7u) == 6u)) ||
                   ((op2 & 0xC0u) == 0x80u && (op2 & 7u) == 6u)) {
            out->len = 3;
            out->disp = (int8_t)s_rom[(pc + 2u) & 0x7FFFu];
        } else if (op2 == 0x26u || op2 == 0x2Eu) {
            out->len = 3;
            out->imm8 = s_rom[(pc + 2u) & 0x7FFFu];
        } else {
            out->len = 2;
        }
        return;
    }

    if (op == 0xCBu) {
        out->len = 2;
        out->op2 = s_rom[(pc + 1u) & 0x7FFFu];
        out->flow = FLOW_PREFIX_CB;
        return;
    }

    if (op == 0xEDu) {
        uint8_t op2 = s_rom[(pc + 1u) & 0x7FFFu];
        out->op2 = op2;
        if (op2 == 0x43u || op2 == 0x4Bu || op2 == 0x53u || op2 == 0x5Bu ||
            op2 == 0x63u || op2 == 0x6Bu || op2 == 0x73u || op2 == 0x7Bu) {
            out->len = 4;
            out->imm16 = rd16((uint16_t)(pc + 2u));
            out->flow = FLOW_PREFIX_ED;
        } else if (op2 == 0x45u || op2 == 0x4Du || op2 == 0x55u || op2 == 0x5Du ||
                   op2 == 0x65u || op2 == 0x6Du || op2 == 0x75u || op2 == 0x7Du) {
            out->len = 2;
            out->flow = FLOW_RETI;
        } else {
            out->len = 2;
            out->flow = FLOW_PREFIX_ED;
        }
        return;
    }

    switch (op) {
    case 0x01u: case 0x11u: case 0x21u: case 0x31u:
    case 0x22u: case 0x2Au: case 0x32u: case 0x3Au:
        out->len = 3;
        out->imm16 = rd16((uint16_t)(pc + 1u));
        out->flow = FLOW_NEXT;
        return;
    case 0xC3u:
        out->len = 3;
        out->target = rd16((uint16_t)(pc + 1u));
        out->flow = FLOW_JP;
        return;
    case 0xC2u: case 0xCAu: case 0xD2u: case 0xDAu:
    case 0xE2u: case 0xEAu: case 0xF2u: case 0xFAu:
        out->len = 3;
        out->target = rd16((uint16_t)(pc + 1u));
        out->flow = FLOW_JCC;
        return;
    case 0xCDu:
        out->len = 3;
        out->target = rd16((uint16_t)(pc + 1u));
        out->flow = FLOW_CALL;
        return;
    case 0xC4u: case 0xCCu: case 0xD4u: case 0xDCu:
    case 0xE4u: case 0xECu: case 0xF4u: case 0xFCu:
        out->len = 3;
        out->target = rd16((uint16_t)(pc + 1u));
        out->flow = FLOW_CCC;
        return;
    case 0x06u: case 0x0Eu: case 0x16u: case 0x1Eu:
    case 0x26u: case 0x2Eu: case 0x36u: case 0x3Eu:
    case 0xC6u: case 0xCEu: case 0xD6u: case 0xDEu:
    case 0xE6u: case 0xEEu: case 0xF6u: case 0xFEu:
    case 0xD3u: case 0xDBu:
        out->len = 2;
        out->imm8 = s_rom[(pc + 1u) & 0x7FFFu];
        out->flow = FLOW_NEXT;
        return;
    case 0x18u:
        out->len = 2;
        out->disp = (int8_t)s_rom[(pc + 1u) & 0x7FFFu];
        out->target = (uint16_t)(pc + 2u + out->disp);
        out->flow = FLOW_JR;
        return;
    case 0x10u:
        out->len = 2;
        out->disp = (int8_t)s_rom[(pc + 1u) & 0x7FFFu];
        out->target = (uint16_t)(pc + 2u + out->disp);
        out->flow = FLOW_DJNZ;
        return;
    case 0x20u: case 0x28u: case 0x30u: case 0x38u:
        out->len = 2;
        out->disp = (int8_t)s_rom[(pc + 1u) & 0x7FFFu];
        out->target = (uint16_t)(pc + 2u + out->disp);
        out->flow = FLOW_JRCC;
        return;
    case 0xE9u: out->len = 1; out->flow = FLOW_JP_HL; return;
    case 0xC9u: out->len = 1; out->flow = FLOW_RET; return;
    case 0xC0u: case 0xC8u: case 0xD0u: case 0xD8u:
    case 0xE0u: case 0xE8u: case 0xF0u: case 0xF8u:
        out->len = 1; out->flow = FLOW_RCC; return;
    case 0xC7u: case 0xCFu: case 0xD7u: case 0xDFu:
    case 0xE7u: case 0xEFu: case 0xF7u: case 0xFFu:
        out->len = 1; out->target = (uint16_t)(op & 0x38u); out->flow = FLOW_RST; return;
    case 0x76u: out->len = 1; out->flow = FLOW_HALT; return;
    case 0xFBu: out->len = 1; out->flow = FLOW_EI; return;
    default: out->len = 1; out->flow = FLOW_NEXT; return;
    }
}

static void scan_jump_tables(void) {
    for (uint32_t pc = 0; pc + 9u < Z80_ROM_WIN; pc++) {
        /* Idiom A: LD HL,tbl; ADD HL,DE; LD A,(HL); INC HL; LD H,(HL); LD L,A; JP (HL) */
        if (s_rom[pc] == 0x21u && s_rom[pc + 3u] == 0x19u && s_rom[pc + 4u] == 0x7Eu &&
            s_rom[pc + 5u] == 0x23u && s_rom[pc + 6u] == 0x66u &&
            s_rom[pc + 7u] == 0x6Fu && s_rom[pc + 8u] == 0xE9u) {
            uint16_t tbl = rd16((uint16_t)(pc + 1u));
            uint16_t count = 32u;
            for (uint32_t look = (pc >= 16u ? pc - 16u : 0u); look + 1u < pc; look++) {
                if (s_rom[look] == 0xFEu && s_rom[look + 1u] > 0u && s_rom[look + 1u] <= 64u) {
                    count = s_rom[look + 1u];
                }
            }
            for (uint16_t i = 0; i < count && (uint32_t)tbl + i * 2u + 1u < Z80_ROM_WIN; i++) {
                uint16_t tgt = rd16((uint16_t)(tbl + i * 2u));
                if (tgt >= Z80_ROM_WIN) break;
                enqueue_pc(tgt, true);
            }
        }
        /* Idiom B: LD DE,tbl; ADD HL,DE; LD E,(HL); INC HL; LD D,(HL); EX DE,HL; JP (HL) */
        if (s_rom[pc] == 0x11u && s_rom[pc + 3u] == 0x19u && s_rom[pc + 4u] == 0x5Eu &&
            s_rom[pc + 5u] == 0x23u && s_rom[pc + 6u] == 0x56u &&
            s_rom[pc + 7u] == 0xEBu && s_rom[pc + 8u] == 0xE9u) {
            uint16_t tbl = rd16((uint16_t)(pc + 1u));
            for (uint16_t i = 0; i < 16u && (uint32_t)tbl + i * 2u + 1u < Z80_ROM_WIN; i++) {
                uint16_t tgt = rd16((uint16_t)(tbl + i * 2u));
                if (tgt >= Z80_ROM_WIN) break;
                enqueue_pc(tgt, true);
            }
        }
        /* Idiom C: LD BC,tbl; ADD HL,BC; JP (HL) -> table of JP nn trampolines */
        if (s_rom[pc] == 0x01u && s_rom[pc + 3u] == 0x09u && s_rom[pc + 4u] == 0xE9u) {
            uint16_t tbl = rd16((uint16_t)(pc + 1u));
            for (uint16_t i = 0; i < 64u && (uint32_t)tbl + i * 3u + 2u < Z80_ROM_WIN; i++) {
                uint16_t entry = (uint16_t)(tbl + i * 3u);
                if (s_rom[entry] != 0xC3u) break;
                enqueue_pc(entry, true);
            }
        }
    }
}

static void discover_cfg(void) {
    static const uint16_t k_vectors[] = {
        0x0000u, 0x0008u, 0x0010u, 0x0018u, 0x0020u, 0x0028u, 0x0030u, 0x0038u, 0x0066u
    };
    for (size_t i = 0; i < sizeof(k_vectors) / sizeof(k_vectors[0]); i++) {
        enqueue_pc(k_vectors[i], true);
    }
    scan_jump_tables();

    while (s_q_head < s_q_tail) {
        uint16_t pc = s_queue[s_q_head++];
        if (pc >= Z80_ROM_WIN || s_visited[pc]) continue;
        s_visited[pc] = 1;
        decode_insn(pc, &s_insns[pc]);
        uint16_t nxt = (uint16_t)(pc + s_insns[pc].len);
        switch (s_insns[pc].flow) {
        case FLOW_JP:
        case FLOW_JR:
            enqueue_pc(s_insns[pc].target, true);
            break;
        case FLOW_JCC:
        case FLOW_JRCC:
        case FLOW_DJNZ:
        case FLOW_CALL:
        case FLOW_CCC:
        case FLOW_RST:
            enqueue_pc(s_insns[pc].target, true);
            enqueue_pc(nxt, true);
            break;
        case FLOW_RCC:
        case FLOW_EI:
            enqueue_pc(nxt, true);
            break;
        case FLOW_RET:
        case FLOW_RETI:
        case FLOW_HALT:
        case FLOW_JP_HL:
            break;
        default:
            enqueue_pc(nxt, false);
            break;
        }
    }
}

static const char *reg8_expr(int r) {
    switch (r) {
    case 0: return "z->b";
    case 1: return "z->c";
    case 2: return "z->d";
    case 3: return "z->e";
    case 4: return "z->h";
    case 5: return "z->l";
    case 7: return "z->a";
    default: return "0";
    }
}

static const uint8_t k_cyc_ddfd[256] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 15, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 15, 4, 4, 4, 4, 4, 4,
    4, 14, 20, 10, 8, 8, 11, 4, 4, 15, 20, 10, 8, 8, 11, 4,
    4, 4, 4, 4, 23, 23, 19, 4, 4, 15, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 8, 8, 19, 4, 4, 4, 4, 4, 8, 8, 19, 4,
    4, 4, 4, 4, 8, 8, 19, 4, 4, 4, 4, 4, 8, 8, 19, 4,
    8, 8, 8, 8, 8, 8, 19, 8, 8, 8, 8, 8, 8, 8, 19, 8,
    19, 19, 19, 19, 19, 19, 4, 19, 4, 4, 4, 4, 8, 8, 19, 4,
    4, 4, 4, 4, 8, 8, 19, 4, 4, 4, 4, 4, 8, 8, 19, 4,
    4, 4, 4, 4, 8, 8, 19, 4, 4, 4, 4, 4, 8, 8, 19, 4,
    4, 4, 4, 4, 8, 8, 19, 4, 4, 4, 4, 4, 8, 8, 19, 4,
    4, 4, 4, 4, 8, 8, 19, 4, 4, 4, 4, 4, 8, 8, 19, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 0, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 14, 4, 23, 4, 15, 4, 4, 4, 8, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 10, 4, 4, 4, 4, 4, 4
};

static const char *cond_expr(int cc) {
    switch (cc) {
    case 0: return "!(z->f & Z80_ZF)";
    case 1: return "(z->f & Z80_ZF)";
    case 2: return "!(z->f & Z80_CF)";
    case 3: return "(z->f & Z80_CF)";
    case 4: return "!(z->f & Z80_PF)";
    case 5: return "(z->f & Z80_PF)";
    case 6: return "!(z->f & Z80_SF)";
    case 7: return "(z->f & Z80_SF)";
    default: return "0";
    }
}

static void emit_flush_state(FILE *f, int *pcyc, int *pr) {
    if (*pcyc > 0) {
        fprintf(f, "    z->cyc += %dul;\n", (unsigned)*pcyc);
        *pcyc = 0;
    }
    if (*pr > 0) {
        fprintf(f, "    z->r = (uint8_t)((z->r & 0x80u) | ((z->r + %du) & 0x7Fu));\n", (unsigned)(*pr & 0x7Fu));
        *pr = 0;
    }
}

static void emit_flow_jump(FILE *f, uint16_t tgt, bool check_budget) {
    if (tgt < Z80_ROM_WIN && s_blk_id[tgt] != 0u) {
        if (check_budget) {
            fprintf(f,
                    "    if ((long)(stop_cyc - z->cyc) <= 0) { z->pc = 0x%04Xu; return; }\n",
                    tgt);
        }
        fprintf(f, "    goto blk_%04X;\n", tgt);
    } else {
        fprintf(f, "    z->pc = 0x%04Xu; return;\n", tgt);
    }
}

static void emit_rb_const(FILE *f, uint16_t addr) {
    if (addr >= 0xF800u) {
        fprintf(f, "z->ram_2k[0x%03Xu]", (unsigned)(addr & 0x7FFu));
    } else {
        fprintf(f, "z->read_page[%uu][0x%03Xu]", (unsigned)(addr >> 11), (unsigned)(addr & 0x7FFu));
    }
}

static void emit_wb_const(FILE *f, uint16_t addr, const char *val) {
    if (addr >= 0xF800u) {
        fprintf(f, "    z->ram_2k[0x%03Xu] = %s;\n", (unsigned)(addr & 0x7FFu), val);
    } else {
        fprintf(f, "    wb(z, 0x%04Xu, %s);\n", addr, val);
    }
}

static void emit_rw_const(FILE *f, uint16_t addr) {
    if (addr >= 0xF800u && (addr & 0x7FFu) < 0x7FFu) {
        fprintf(f, "(uint16_t)(z->ram_2k[0x%03Xu] | ((uint16_t)z->ram_2k[0x%03Xu] << 8))",
                (unsigned)(addr & 0x7FFu), (unsigned)((addr & 0x7FFu) + 1u));
    } else {
        fprintf(f, "zr_rw(z, 0x%04Xu)", addr);
    }
}

static void emit_ww_const(FILE *f, uint16_t addr, const char *val_lo, const char *val_hi) {
    if (addr >= 0xF800u && (addr & 0x7FFu) < 0x7FFu) {
        fprintf(f, "    z->ram_2k[0x%03Xu] = %s; z->ram_2k[0x%03Xu] = %s;\n",
                (unsigned)(addr & 0x7FFu), val_lo,
                (unsigned)((addr & 0x7FFu) + 1u), val_hi);
    } else {
        fprintf(f, "    zr_ww(z, 0x%04Xu, (uint16_t)((%s) | ((uint16_t)(%s) << 8)));\n",
                addr, val_lo, val_hi);
    }
}

static const char *k_cb_rot_fn[8] = {
    "cb_rlc", "cb_rrc", "cb_rl", "cb_rr", "cb_sla", "cb_sra", "cb_sll", "cb_srl"
};

static void emit_cb_inline(FILE *f, uint8_t op2, int *pcyc, int *pr) {
    uint8_t x = (uint8_t)((op2 >> 6) & 3u);
    uint8_t y = (uint8_t)((op2 >> 3) & 7u);
    uint8_t zreg = (uint8_t)(op2 & 7u);
    *pcyc += (zreg == 6u) ? ((x == 1u) ? 12 : 15) : 8;
    *pr += 2;
    if (x == 1u) {
        if (zreg == 6u) {
            fprintf(f,
                    "    { cb_bit(z, rb(z, get_hl(z)), %uu); "
                    "z->f = (uint8_t)((z->f & ~(Z80_XF | Z80_YF)) | ((z->mem_ptr >> 8) & (Z80_XF | Z80_YF))); }\n",
                    y);
        } else {
            fprintf(f, "    cb_bit(z, %s, %uu);\n", reg8_expr(zreg), y);
        }
    } else if (x == 2u) {
        if (zreg == 6u) {
            fprintf(f, "    { uint16_t hl = get_hl(z); wb(z, hl, (uint8_t)(rb(z, hl) & ~0x%02Xu)); }\n", 1u << y);
        } else {
            fprintf(f, "    %s &= (uint8_t)~0x%02Xu;\n", reg8_expr(zreg), 1u << y);
        }
    } else if (x == 3u) {
        if (zreg == 6u) {
            fprintf(f, "    { uint16_t hl = get_hl(z); wb(z, hl, (uint8_t)(rb(z, hl) | 0x%02Xu)); }\n", 1u << y);
        } else {
            fprintf(f, "    %s |= 0x%02Xu;\n", reg8_expr(zreg), 1u << y);
        }
    } else {
        const char *fn = k_cb_rot_fn[y];
        if (zreg == 6u) {
            fprintf(f, "    { uint16_t hl = get_hl(z); wb(z, hl, %s(z, rb(z, hl))); }\n", fn);
        } else {
            fprintf(f, "    %s = %s(z, %s);\n", reg8_expr(zreg), fn, reg8_expr(zreg));
        }
    }
}

static void emit_primary_alu(FILE *f, uint8_t grp, const char *rhs) {
    switch (grp) {
    case 0: fprintf(f, "    z->a = zr_addb(z, z->a, %s, 0);\n", rhs); break;
    case 1: fprintf(f, "    z->a = zr_addb(z, z->a, %s, (z->f & Z80_CF) != 0);\n", rhs); break;
    case 2: fprintf(f, "    z->a = zr_subb(z, z->a, %s, 0);\n", rhs); break;
    case 3: fprintf(f, "    z->a = zr_subb(z, z->a, %s, (z->f & Z80_CF) != 0);\n", rhs); break;
    case 4: fprintf(f, "    zr_land(z, %s);\n", rhs); break;
    case 5: fprintf(f, "    zr_lxor(z, %s);\n", rhs); break;
    case 6: fprintf(f, "    zr_lor(z, %s);\n", rhs); break;
    case 7: fprintf(f, "    zr_cp(z, %s);\n", rhs); break;
    }
}

static int emit_ddfd_inline(FILE *f, uint16_t pc, const InsnInfo *in, int *pcyc, int *pr) {
    const char *iz = (in->op == 0xDDu) ? "z->ix" : "z->iy";
    uint8_t op2 = in->op2;
    int disp = (int)in->disp;

    if (op2 == 0xCBu) {
        uint8_t op3 = in->imm8;
        uint8_t x = (uint8_t)((op3 >> 6) & 3u);
        uint8_t y = (uint8_t)((op3 >> 3) & 7u);
        uint8_t zreg = (uint8_t)(op3 & 7u);
        if (x == 1u) {
            *pcyc += 20;
            *pr += 2;
            fprintf(f,
                    "    { uint16_t a = displace(z, %s, %d); cb_bit(z, rb(z, a), %uu); "
                    "z->f = (uint8_t)((z->f & ~(Z80_XF | Z80_YF)) | ((a >> 8) & (Z80_XF | Z80_YF))); }\n",
                    iz, disp, y);
        } else {
            *pcyc += 23;
            *pr += 2;
            if (x == 2u) {
                fprintf(f, "    { uint16_t a = displace(z, %s, %d); uint8_t r = (uint8_t)(rb(z, a) & ~0x%02Xu); wb(z, a, r);",
                        iz, disp, 1u << y);
            } else if (x == 3u) {
                fprintf(f, "    { uint16_t a = displace(z, %s, %d); uint8_t r = (uint8_t)(rb(z, a) | 0x%02Xu); wb(z, a, r);",
                        iz, disp, 1u << y);
            } else {
                fprintf(f, "    { uint16_t a = displace(z, %s, %d); uint8_t r = %s(z, rb(z, a)); wb(z, a, r);",
                        iz, disp, k_cb_rot_fn[y]);
            }
            if (zreg != 6u) fprintf(f, " %s = r;", reg8_expr(zreg));
            fprintf(f, " }\n");
        }
        return 0;
    }

    if (op2 == 0x21u) {
        fprintf(f, "    %s = 0x%04Xu;\n", iz, in->imm16);
    } else if (op2 == 0x2Au) {
        fprintf(f, "    %s = ", iz);
        emit_rw_const(f, in->imm16);
        fprintf(f, ";\n");
    } else if (op2 == 0x22u) {
        emit_ww_const(f, in->imm16,
                      (in->op == 0xDDu) ? "(uint8_t)(z->ix)" : "(uint8_t)(z->iy)",
                      (in->op == 0xDDu) ? "(uint8_t)(z->ix >> 8)" : "(uint8_t)(z->iy >> 8)");
    } else if (op2 == 0x23u) {
        fprintf(f, "    %s += 1u;\n", iz);
    } else if (op2 == 0x2Bu) {
        fprintf(f, "    %s -= 1u;\n", iz);
    } else if (op2 == 0xE1u) {
        fprintf(f, "    %s = zr_popw(z);\n", iz);
    } else if (op2 == 0xE5u) {
        fprintf(f, "    zr_pushw(z, %s);\n", iz);
    } else if (op2 == 0xE3u) {
        fprintf(f, "    { const uint16_t v = zr_rw(z, z->sp); zr_ww(z, z->sp, %s); %s = v; z->mem_ptr = v; }\n", iz, iz);
    } else if (op2 == 0x09u || op2 == 0x19u || op2 == 0x29u || op2 == 0x39u) {
        const char *rhs = (op2 == 0x09u) ? "get_bc(z)" :
                          (op2 == 0x19u) ? "get_de(z)" :
                          (op2 == 0x29u) ? iz : "z->sp";
        fprintf(f, "    zr_addiz(z, &%s, %s);\n", iz, rhs);
    } else if (op2 == 0x36u) {
        fprintf(f, "    wb(z, displace(z, %s, %d), 0x%02Xu);\n", iz, disp, in->imm8);
    } else if (op2 == 0x34u) {
        fprintf(f, "    { uint16_t a = displace(z, %s, %d); wb(z, a, zr_inc(z, rb(z, a))); }\n", iz, disp);
    } else if (op2 == 0x35u) {
        fprintf(f, "    { uint16_t a = displace(z, %s, %d); wb(z, a, zr_dec(z, rb(z, a))); }\n", iz, disp);
    } else if (op2 >= 0x70u && op2 <= 0x77u && op2 != 0x76u) {
        fprintf(f, "    wb(z, displace(z, %s, %d), %s);\n", iz, disp, reg8_expr(op2 & 7));
    } else if ((op2 & 0xC7u) == 0x46u && op2 != 0x76u) {
        fprintf(f, "    %s = rb(z, displace(z, %s, %d));\n", reg8_expr((op2 >> 3) & 7), iz, disp);
    } else if ((op2 & 0xC7u) == 0x86u) {
        char buf[64];
        snprintf(buf, sizeof(buf), "rb(z, displace(z, %s, %d))", iz, disp);
        emit_primary_alu(f, (uint8_t)((op2 >> 3) & 7u), buf);
    } else if (op2 == 0x44u || op2 == 0x4Cu || op2 == 0x54u || op2 == 0x5Cu || op2 == 0x7Cu) {
        fprintf(f, "    %s = (uint8_t)(%s >> 8);\n", reg8_expr((op2 >> 3) & 7), iz);
    } else if (op2 == 0x45u || op2 == 0x4Du || op2 == 0x55u || op2 == 0x5Du || op2 == 0x7Du) {
        fprintf(f, "    %s = (uint8_t)(%s & 0xFFu);\n", reg8_expr((op2 >> 3) & 7), iz);
    } else if (op2 >= 0x60u && op2 <= 0x67u && op2 != 0x64u && op2 != 0x66u) {
        if (op2 == 0x65u) {
            fprintf(f, "    %s = (uint16_t)(((%s & 0xFFu) << 8) | (%s & 0xFFu));\n", iz, iz, iz);
        } else {
            fprintf(f, "    %s = (uint16_t)((%s & 0xFFu) | ((uint16_t)%s << 8));\n", iz, iz, reg8_expr(op2 & 7));
        }
    } else if (op2 >= 0x68u && op2 <= 0x6Fu && op2 != 0x6Cu && op2 != 0x6Eu) {
        if (op2 != 0x6Du) {
            fprintf(f, "    %s = (uint16_t)((%s & 0xFF00u) | %s);\n", iz, iz, reg8_expr(op2 & 7));
        }
    } else {
        emit_flush_state(f, pcyc, pr);
        fprintf(f, "    z->pc = 0x%04Xu;\n    exec_opcode(z, 0x%02Xu);\n", (uint16_t)(pc + 1u), in->op);
        return 1;
    }

    *pcyc += (int)k_cyc_ddfd[op2];
    *pr += 2;
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <rom_dir> <out_inc>\n", argv[0]);
        return 2;
    }
    char m1_path[1024];
    snprintf(m1_path, sizeof(m1_path), "%s/201-m1.m1", argv[1]);
    FILE *rf = fopen(m1_path, "rb");
    if (!rf) {
        fprintf(stderr, "z80recomp: cannot open %s\n", m1_path);
        return 1;
    }
    size_t nr = fread(s_rom, 1, Z80_ROM_WIN, rf);
    fclose(rf);
    if (nr != Z80_ROM_WIN) {
        fprintf(stderr, "z80recomp: short read on %s (%zu)\n", m1_path, nr);
        return 1;
    }

    uint64_t hash = 14695981039346656037ULL;
    for (size_t i = 0; i < Z80_ROM_WIN; i++) {
        hash ^= s_rom[i];
        hash *= 1099511628211ULL;
    }

    discover_cfg();

    uint16_t max_entry_pc = 0;
    uint16_t n_blocks = 0;
    for (uint32_t pc = 0; pc < Z80_ROM_WIN; pc++) {
        if (s_is_entry[pc] && s_visited[pc]) {
            s_blk_id[pc] = ++n_blocks;
            max_entry_pc = (uint16_t)pc;
        }
    }
    uint32_t lut_len = (uint32_t)max_entry_pc + 1u;

    FILE *f = fopen(argv[2], "wb");
    if (!f) {
        fprintf(stderr, "z80recomp: cannot write %s\n", argv[2]);
        return 1;
    }

    fprintf(f, "/* Generated by mslug_z80recomp (%u blocks, M1 FNV64=0x%016llX). */\n\n",
            n_blocks, (unsigned long long)hash);
    fprintf(f, "#define Z80_RECOMP_M1_HASH 0x%016llXULL\n", (unsigned long long)hash);
    fprintf(f, "#define Z80_RECOMP_LUT_LEN 0x%04Xu\n\n", lut_len);

    fprintf(f,
            "#if defined(__GNUC__)\n#define ZR_NOINLINE __attribute__((noinline))\n#else\n#define ZR_NOINLINE\n#endif\n"
            "static inline uint8_t zr_addb(z80* const z, uint8_t a, uint8_t b, bool cy) { return addb(z, a, b, cy); }\n"
            "static inline uint8_t zr_subb(z80* const z, uint8_t a, uint8_t b, bool cy) { return subb(z, a, b, cy); }\n"
            "static inline uint8_t zr_inc(z80* const z, uint8_t a) { return inc(z, a); }\n"
            "static inline uint8_t zr_dec(z80* const z, uint8_t a) { return dec(z, a); }\n"
            "static inline void zr_land(z80* const z, uint8_t v) { land(z, v); }\n"
            "static inline void zr_lor(z80* const z, uint8_t v) { lor(z, v); }\n"
            "static inline void zr_lxor(z80* const z, uint8_t v) { lxor(z, v); }\n"
            "static inline void zr_cp(z80* const z, uint8_t v) { cp(z, v); }\n"
            "static inline void zr_addhl(z80* const z, uint16_t v) { addhl(z, v); }\n"
            "static inline void zr_addiz(z80* const z, uint16_t* iz, uint16_t v) { addiz(z, iz, v); }\n"
            "static inline void zr_pushw(z80* const z, uint16_t v) { pushw(z, v); }\n"
            "static inline uint16_t zr_popw(z80* const z) { return popw(z); }\n"
            "static inline uint16_t zr_rw(z80* const z, uint16_t a) { return rw(z, a); }\n"
            "static inline void zr_ww(z80* const z, uint16_t a, uint16_t v) { ww(z, a, v); }\n\n");

    fprintf(f, "static const uint16_t k_z80_blk_lut[Z80_RECOMP_LUT_LEN] = {\n");
    for (uint32_t pc = 0; pc < lut_len; pc++) {
        if ((pc & 15u) == 0u) fprintf(f, "    ");
        fprintf(f, "%u,", s_blk_id[pc]);
        if ((pc & 15u) == 15u || pc + 1u == lut_len) fprintf(f, "\n");
    }
    fprintf(f, "};\n\n");

    fprintf(f,
            "static ZR_NOINLINE bool mslug_z80_verify_rom(z80* const z) {\n"
            "    static const uint8_t *s_cached_p0 = NULL;\n"
            "    static bool s_cached_ok = false;\n"
            "    if (!z->read_page || !z->read_page[0]) return false;\n"
            "    if (z->read_page[0] == s_cached_p0) return s_cached_ok;\n"
            "    uint64_t h = 14695981039346656037ULL;\n"
            "    for (int p = 0; p < 16; p++) {\n"
            "        const uint8_t *pg = z->read_page[p];\n"
            "        if (!pg) { s_cached_p0 = z->read_page[0]; s_cached_ok = false; return false; }\n"
            "        for (int i = 0; i < 2048; i++) {\n"
            "            h ^= pg[i];\n"
            "            h *= 1099511628211ULL;\n"
            "        }\n"
            "    }\n"
            "    s_cached_p0 = z->read_page[0];\n"
            "    s_cached_ok = (h == Z80_RECOMP_M1_HASH);\n"
            "    return s_cached_ok;\n"
            "}\n\n");

    fprintf(f,
            "void mslug_z80_recomp_run(z80* const z) {\n"
            "    if (ng_z80_interp_mode || !z->ram_2k || z->halted || z->iff_delay ||\n"
            "        z->nmi_pending || (z->iff1 && z->int_pending)) {\n"
            "        return;\n"
            "    }\n"
            "    if (!mslug_z80_verify_rom(z)) return;\n"
            "    unsigned long stop_cyc = z->run_stop_cyc;\n"
            "    if ((long)(stop_cyc - z->cyc) <= 0) return;\n");

    fprintf(f, "#if defined(__GNUC__) && !defined(__STRICT_ANSI__)\n");
    fprintf(f, "    static const void * const k_lbl[%u] = {\n        &&blk_fallback,\n", (unsigned)(n_blocks + 1u));
    for (uint32_t pc = 0; pc < Z80_ROM_WIN; pc++) {
        if (s_is_entry[pc] && s_visited[pc]) {
            fprintf(f, "        &&blk_%04X,\n", pc);
        }
    }
    fprintf(f, "    };\n");
    fprintf(f,
            "dispatch:\n"
            "    if (z->pc >= Z80_RECOMP_LUT_LEN) return;\n"
            "    goto *k_lbl[k_z80_blk_lut[z->pc]];\n"
            "#else\n"
            "dispatch:\n"
            "    if (z->pc >= Z80_RECOMP_LUT_LEN) return;\n"
            "    switch (k_z80_blk_lut[z->pc]) {\n"
            "    case 0: default: goto blk_fallback;\n");
    for (uint32_t pc = 0; pc < Z80_ROM_WIN; pc++) {
        if (s_is_entry[pc] && s_visited[pc]) {
            fprintf(f, "    case %u: goto blk_%04X;\n", s_blk_id[pc], pc);
        }
    }
    fprintf(f, "    }\n#endif\n\nblk_fallback:\n    return;\n\n");

    for (uint32_t start = 0; start < Z80_ROM_WIN; start++) {
        if (!s_is_entry[start] || !s_visited[start]) continue;
        fprintf(f, "blk_%04X:\n", start);

        if (start == 0x1E5Bu && s_rom[0x1E5B] == 0x7Eu && s_rom[0x1E5C] == 0xA7u &&
            s_rom[0x1E5D] == 0xCAu && s_rom[0x1E5E] == 0x5Bu && s_rom[0x1E5F] == 0x1Eu) {
            fprintf(f,
                    "    if ((long)(stop_cyc - z->cyc) <= 21L) { z->pc = 0x1E5Bu; return; }\n"
                    "    if ((z->h & 0xF8u) == 0xF8u && z->ram_2k[((uint16_t)(z->h & 0x07u) << 8) | z->l] == 0u) {\n"
                    "        unsigned long iters = (unsigned long)((long)(stop_cyc - z->cyc) - 1L) / 21ul;\n"
                    "        if (iters > 0ul) {\n"
                    "            z->cyc += iters * 21ul;\n"
                    "            z->r = (uint8_t)((z->r & 0x80u) | ((z->r + (uint8_t)(iters * 3ul)) & 0x7Fu));\n"
                    "        }\n"
                    "    }\n");
        }

        uint16_t pc = (uint16_t)start;
        int pcyc = 0;
        int pr = 0;
        bool block_done = false;

        while (!block_done) {
            if (pc >= Z80_ROM_WIN || !s_visited[pc]) {
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    z->pc = 0x%04Xu; return;\n", pc);
                break;
            }
            if (pc != start && s_is_entry[pc]) {
                emit_flush_state(f, &pcyc, &pr);
                emit_flow_jump(f, pc, false);
                break;
            }

            const InsnInfo *in = &s_insns[pc];
            uint8_t op = in->op;
            uint16_t nxt = (uint16_t)(pc + in->len);

            if (in->flow == FLOW_PREFIX_XY) {
                emit_ddfd_inline(f, pc, in, &pcyc, &pr);
                pc = nxt;
                continue;
            }
            if (in->flow == FLOW_PREFIX_CB) {
                emit_cb_inline(f, in->op2, &pcyc, &pr);
                pc = nxt;
                continue;
            }
            if (in->flow == FLOW_PREFIX_ED || in->flow == FLOW_RETI) {
                uint8_t op2 = in->op2;
                if (op2 == 0x4Du) {
                    pcyc += 14; pr += 2;
                    emit_flush_state(f, &pcyc, &pr);
                    fprintf(f,
                            "    z->pc = zr_popw(z); z->mem_ptr = z->pc;\n"
                            "    if ((long)(stop_cyc - z->cyc) <= 0) return;\n"
                            "    goto dispatch;\n");
                    block_done = true;
                    break;
                }
                if (in->flow == FLOW_RETI) {
                    pcyc += 14; pr += 2;
                    emit_flush_state(f, &pcyc, &pr);
                    fprintf(f,
                            "    z->iff1 = z->iff2; z->pc = zr_popw(z); z->mem_ptr = z->pc;\n"
                            "    if ((long)(stop_cyc - z->cyc) <= 0 || z->nmi_pending || (z->iff1 && z->int_pending)) return;\n"
                            "    goto dispatch;\n");
                    block_done = true;
                    break;
                }
                if (op2 == 0x42u || op2 == 0x52u || op2 == 0x62u || op2 == 0x72u) {
                    const char *rr = (op2 == 0x42u) ? "get_bc(z)" : (op2 == 0x52u) ? "get_de(z)" :
                                     (op2 == 0x62u) ? "get_hl(z)" : "z->sp";
                    pcyc += 15; pr += 2;
                    fprintf(f, "    sbchl(z, %s);\n", rr);
                    pc = nxt; continue;
                }
                if (op2 == 0x4Au || op2 == 0x5Au || op2 == 0x6Au || op2 == 0x7Au) {
                    const char *rr = (op2 == 0x4Au) ? "get_bc(z)" : (op2 == 0x5Au) ? "get_de(z)" :
                                     (op2 == 0x6Au) ? "get_hl(z)" : "z->sp";
                    pcyc += 15; pr += 2;
                    fprintf(f, "    adchl(z, %s);\n", rr);
                    pc = nxt; continue;
                }
                if (op2 == 0x44u || op2 == 0x4Cu || op2 == 0x54u || op2 == 0x5Cu ||
                    op2 == 0x64u || op2 == 0x6Cu || op2 == 0x74u || op2 == 0x7Cu) {
                    pcyc += 8; pr += 2;
                    fprintf(f, "    z->a = zr_subb(z, 0u, z->a, 0);\n");
                    pc = nxt; continue;
                }
                if (op2 == 0x43u || op2 == 0x53u || op2 == 0x63u || op2 == 0x73u) {
                    pcyc += 20; pr += 2;
                    if (op2 == 0x43u) emit_ww_const(f, in->imm16, "z->c", "z->b");
                    else if (op2 == 0x53u) emit_ww_const(f, in->imm16, "z->e", "z->d");
                    else if (op2 == 0x63u) emit_ww_const(f, in->imm16, "z->l", "z->h");
                    else emit_ww_const(f, in->imm16, "(uint8_t)(z->sp)", "(uint8_t)(z->sp >> 8)");
                    fprintf(f, "    z->mem_ptr = 0x%04Xu;\n", (uint16_t)(in->imm16 + 1u));
                    pc = nxt; continue;
                }
                if (op2 == 0x4Bu || op2 == 0x5Bu || op2 == 0x6Bu || op2 == 0x7Bu) {
                    pcyc += 20; pr += 2;
                    if (op2 == 0x4Bu) { fprintf(f, "    set_bc(z, "); emit_rw_const(f, in->imm16); fprintf(f, ");\n"); }
                    else if (op2 == 0x5Bu) { fprintf(f, "    set_de(z, "); emit_rw_const(f, in->imm16); fprintf(f, ");\n"); }
                    else if (op2 == 0x6Bu) { fprintf(f, "    set_hl(z, "); emit_rw_const(f, in->imm16); fprintf(f, ");\n"); }
                    else { fprintf(f, "    z->sp = "); emit_rw_const(f, in->imm16); fprintf(f, ";\n"); }
                    fprintf(f, "    z->mem_ptr = 0x%04Xu;\n", (uint16_t)(in->imm16 + 1u));
                    pc = nxt; continue;
                }
                if (op2 == 0x47u || op2 == 0x4Fu || op2 == 0x57u || op2 == 0x5Fu ||
                    op2 == 0x46u || op2 == 0x66u || op2 == 0x56u || op2 == 0x76u || op2 == 0x5Eu || op2 == 0x7Eu) {
                    pcyc += (op2 == 0x47u || op2 == 0x4Fu || op2 == 0x57u || op2 == 0x5Fu) ? 9 : 8;
                    pr += 2;
                    if (op2 == 0x4Fu || op2 == 0x5Fu) emit_flush_state(f, &pcyc, &pr);
                    if (op2 == 0x47u) fprintf(f, "    z->i = z->a;\n");
                    else if (op2 == 0x4Fu) fprintf(f, "    z->r = z->a;\n");
                    else if (op2 == 0x57u || op2 == 0x5Fu) {
                        fprintf(f,
                                "    z->a = %s; z->f = (uint8_t)((z->f & (Z80_CF | Z80_XF | Z80_YF)) | "
                                "(k_sz53[z->a] & ~(Z80_XF | Z80_YF)) | (z->iff2 ? Z80_PF : 0u));\n",
                                (op2 == 0x57u) ? "z->i" : "z->r");
                    } else {
                        int im = (op2 == 0x46u || op2 == 0x66u) ? 0 : (op2 == 0x56u || op2 == 0x76u) ? 1 : 2;
                        fprintf(f, "    z->interrupt_mode = %du;\n", im);
                    }
                    pc = nxt; continue;
                }
                if (op2 == 0xA0u || op2 == 0xA8u) {
                    pcyc += 16; pr += 2;
                    fprintf(f, "    %s(z);\n", (op2 == 0xA0u) ? "ldi" : "ldd");
                    pc = nxt; continue;
                }
                if (op2 == 0xB0u || op2 == 0xB8u) {
                    const char *fn = (op2 == 0xB0u) ? "ldi" : "ldd";
                    pcyc += 16; pr += 2;
                    emit_flush_state(f, &pcyc, &pr);
                    fprintf(f,
                            "    for (;;) {\n"
                            "        %s(z);\n"
                            "        if (get_bc(z) == 0u) break;\n"
                            "        z->cyc += 5ul; z->mem_ptr = 0x%04Xu;\n"
                            "        if ((long)(stop_cyc - z->cyc) <= 0) { z->pc = 0x%04Xu; return; }\n"
                            "        z->cyc += 16ul; z->r = (uint8_t)((z->r & 0x80u) | ((z->r + 2u) & 0x7Fu));\n"
                            "    }\n",
                            fn, (uint16_t)(pc + 1u), pc);
                    pc = nxt; continue;
                }
                if (op2 == 0x40u || op2 == 0x48u || op2 == 0x50u || op2 == 0x58u ||
                    op2 == 0x60u || op2 == 0x68u || op2 == 0x70u || op2 == 0x78u) {
                    pcyc += 12; pr += 2;
                    emit_flush_state(f, &pcyc, &pr);
                    fprintf(f, "    z->pc = 0x%04Xu;\n", nxt);
                    if (op2 == 0x70u) {
                        fprintf(f, "    { uint8_t dummy_in; in_r_c(z, &dummy_in); }\n");
                    } else {
                        int reg = (op2 >> 3) & 7;
                        fprintf(f, "    in_r_c(z, &%s);\n", reg8_expr(reg));
                        if (op2 == 0x78u) fprintf(f, "    z->mem_ptr = get_bc(z) + 1u;\n");
                    }
                    fprintf(f,
                            "    stop_cyc = z->run_stop_cyc;\n"
                            "    if ((long)(stop_cyc - z->cyc) <= 0 || z->nmi_pending || (z->iff1 && z->int_pending)) { z->pc = 0x%04Xu; return; }\n",
                            nxt);
                    pc = nxt; continue;
                }
                if (op2 == 0x41u || op2 == 0x49u || op2 == 0x51u || op2 == 0x59u ||
                    op2 == 0x61u || op2 == 0x69u || op2 == 0x71u || op2 == 0x79u) {
                    pcyc += 12; pr += 2;
                    emit_flush_state(f, &pcyc, &pr);
                    int reg = (op2 >> 3) & 7;
                    fprintf(f, "    z->pc = 0x%04Xu; z->port_out(z, z->c, %s);\n",
                            nxt, (op2 == 0x71u) ? "0u" : reg8_expr(reg));
                    if (op2 == 0x79u) fprintf(f, "    z->mem_ptr = get_bc(z) + 1u;\n");
                    fprintf(f,
                            "    stop_cyc = z->run_stop_cyc;\n"
                            "    if ((long)(stop_cyc - z->cyc) <= 0 || z->nmi_pending || (z->iff1 && z->int_pending)) { z->pc = 0x%04Xu; return; }\n",
                            nxt);
                    pc = nxt; continue;
                }
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    z->pc = 0x%04Xu;\n    exec_opcode_ed(z, 0x%02Xu);\n", nxt, op2);
                if ((op2 & 0xC6u) == 0x40u || (op2 >= 0xA2u && (op2 & 2u))) {
                    fprintf(f,
                            "    stop_cyc = z->run_stop_cyc;\n"
                            "    if ((long)(stop_cyc - z->cyc) <= 0 || z->nmi_pending || (z->iff1 && z->int_pending)) { z->pc = 0x%04Xu; return; }\n",
                            nxt);
                } else if (op2 == 0xB1u || op2 == 0xB9u) {
                    fprintf(f,
                            "    if (z->pc != 0x%04Xu) { if ((long)(stop_cyc - z->cyc) <= 0) return; goto dispatch; }\n",
                            nxt);
                }
                pc = nxt;
                continue;
            }

            if (in->flow == FLOW_JP_HL) {
                pcyc += 4; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                if (op == 0xDDu) fprintf(f, "    z->pc = z->ix; z->mem_ptr = z->pc;\n");
                else if (op == 0xFDu) fprintf(f, "    z->pc = z->iy; z->mem_ptr = z->pc;\n");
                else fprintf(f, "    z->pc = get_hl(z);\n");
                fprintf(f,
                        "    if ((long)(stop_cyc - z->cyc) <= 0) return;\n"
                        "    goto dispatch;\n");
                block_done = true;
                break;
            }

            if (in->flow == FLOW_HALT) {
                pcyc += 4; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    z->halted = 1; z->pc = 0x%04Xu; return;\n", nxt);
                block_done = true;
                break;
            }

            if (in->flow == FLOW_EI) {
                pcyc += 4; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                if (nxt < Z80_ROM_WIN && s_rom[nxt] == 0xC9u) {
                    fprintf(f,
                            "    if ((long)(stop_cyc - z->cyc) <= 0) { z->iff1 = 1; z->iff2 = 1; z->iff_delay = 1; z->pc = 0x%04Xu; return; }\n"
                            "    z->cyc += 10ul; z->r = (uint8_t)((z->r & 0x80u) | ((z->r + 1u) & 0x7Fu));\n"
                            "    z->iff1 = 1; z->iff2 = 1; z->iff_delay = 0;\n"
                            "    z->pc = zr_popw(z); z->mem_ptr = z->pc;\n"
                            "    if ((long)(stop_cyc - z->cyc) <= 0 || z->nmi_pending || z->int_pending) return;\n"
                            "    goto dispatch;\n",
                            nxt);
                } else if ((uint32_t)nxt + 1u < Z80_ROM_WIN && s_rom[nxt] == 0xEDu && s_rom[nxt + 1u] == 0x4Du) {
                    fprintf(f,
                            "    if ((long)(stop_cyc - z->cyc) <= 0) { z->iff1 = 1; z->iff2 = 1; z->iff_delay = 1; z->pc = 0x%04Xu; return; }\n"
                            "    z->cyc += 14ul; z->r = (uint8_t)((z->r & 0x80u) | ((z->r + 2u) & 0x7Fu));\n"
                            "    z->iff1 = 1; z->iff2 = 1; z->iff_delay = 0;\n"
                            "    z->pc = zr_popw(z); z->mem_ptr = z->pc;\n"
                            "    if ((long)(stop_cyc - z->cyc) <= 0 || z->nmi_pending || z->int_pending) return;\n"
                            "    goto dispatch;\n",
                            nxt);
                } else {
                    fprintf(f, "    z->iff1 = 1; z->iff2 = 1; z->iff_delay = 1; z->pc = 0x%04Xu; return;\n", nxt);
                }
                block_done = true;
                break;
            }

            if (op == 0x00u) {
                pcyc += 4; pr += 1;
            } else if (op == 0xF3u) {
                pcyc += 4; pr += 1;
                fprintf(f, "    z->iff1 = 0; z->iff2 = 0;\n");
            } else if (op >= 0x40u && op <= 0x7Fu) {
                int dst = (op >> 3) & 7;
                int src = op & 7;
                pcyc += (dst == 6 || src == 6) ? 7 : 4;
                pr += 1;
                if (dst == 6) {
                    fprintf(f, "    wb(z, get_hl(z), %s);\n", reg8_expr(src));
                } else if (src == 6) {
                    fprintf(f, "    %s = rb(z, get_hl(z));\n", reg8_expr(dst));
                } else if (dst != src) {
                    fprintf(f, "    %s = %s;\n", reg8_expr(dst), reg8_expr(src));
                }
            } else if ((op & 0xC7u) == 0x06u) {
                int dst = (op >> 3) & 7;
                pcyc += (dst == 6) ? 10 : 7;
                pr += 1;
                if (dst == 6) {
                    fprintf(f, "    wb(z, get_hl(z), 0x%02Xu);\n", in->imm8);
                } else {
                    fprintf(f, "    %s = 0x%02Xu;\n", reg8_expr(dst), in->imm8);
                }
            } else if ((op & 0xC7u) == 0x04u || (op & 0xC7u) == 0x05u) {
                int r = (op >> 3) & 7;
                bool is_dec = (op & 1u) != 0;
                const char *fn = is_dec ? "zr_dec" : "zr_inc";
                pcyc += (r == 6) ? 11 : 4;
                pr += 1;
                if (r == 6) {
                    fprintf(f, "    { uint16_t hl = get_hl(z); wb(z, hl, %s(z, rb(z, hl))); }\n", fn);
                } else {
                    fprintf(f, "    %s = %s(z, %s);\n", reg8_expr(r), fn, reg8_expr(r));
                }
            } else if (op >= 0x80u && op <= 0xBFu) {
                int src = op & 7;
                uint8_t grp = (uint8_t)((op >> 3) & 7u);
                pcyc += (src == 6) ? 7 : 4;
                pr += 1;
                emit_primary_alu(f, grp, (src == 6) ? "rb(z, get_hl(z))" : reg8_expr(src));
            } else if ((op & 0xC7u) == 0xC6u) {
                char imm_buf[16];
                snprintf(imm_buf, sizeof(imm_buf), "0x%02Xu", in->imm8);
                pcyc += 7; pr += 1;
                emit_primary_alu(f, (uint8_t)((op >> 3) & 7u), imm_buf);
            } else if (op == 0x0Au) {
                pcyc += 7; pr += 1;
                fprintf(f, "    z->a = rb(z, get_bc(z)); z->mem_ptr = get_bc(z) + 1u;\n");
            } else if (op == 0x1Au) {
                pcyc += 7; pr += 1;
                fprintf(f, "    z->a = rb(z, get_de(z)); z->mem_ptr = get_de(z) + 1u;\n");
            } else if (op == 0x3Au) {
                pcyc += 13; pr += 1;
                fprintf(f, "    z->a = ");
                emit_rb_const(f, in->imm16);
                fprintf(f, "; z->mem_ptr = 0x%04Xu;\n", (uint16_t)(in->imm16 + 1u));
            } else if (op == 0x02u) {
                pcyc += 7; pr += 1;
                fprintf(f, "    wb(z, get_bc(z), z->a); z->mem_ptr = (uint16_t)((z->a << 8) | ((get_bc(z) + 1u) & 0xFFu));\n");
            } else if (op == 0x12u) {
                pcyc += 7; pr += 1;
                fprintf(f, "    wb(z, get_de(z), z->a); z->mem_ptr = (uint16_t)((z->a << 8) | ((get_de(z) + 1u) & 0xFFu));\n");
            } else if (op == 0x32u) {
                pcyc += 13; pr += 1;
                emit_wb_const(f, in->imm16, "z->a");
                fprintf(f, "    z->mem_ptr = (uint16_t)((z->a << 8) | 0x%02Xu);\n", (unsigned)((in->imm16 + 1u) & 0xFFu));
            } else if (op == 0x01u) { pcyc += 10; pr += 1; fprintf(f, "    set_bc(z, 0x%04Xu);\n", in->imm16);
            } else if (op == 0x11u) { pcyc += 10; pr += 1; fprintf(f, "    set_de(z, 0x%04Xu);\n", in->imm16);
            } else if (op == 0x21u) { pcyc += 10; pr += 1; fprintf(f, "    set_hl(z, 0x%04Xu);\n", in->imm16);
            } else if (op == 0x31u) { pcyc += 10; pr += 1; fprintf(f, "    z->sp = 0x%04Xu;\n", in->imm16);
            } else if (op == 0x2Au) {
                pcyc += 16; pr += 1;
                fprintf(f, "    set_hl(z, ");
                emit_rw_const(f, in->imm16);
                fprintf(f, "); z->mem_ptr = 0x%04Xu;\n", (uint16_t)(in->imm16 + 1u));
            } else if (op == 0x22u) {
                pcyc += 16; pr += 1;
                emit_ww_const(f, in->imm16, "z->l", "z->h");
                fprintf(f, "    z->mem_ptr = 0x%04Xu;\n", (uint16_t)(in->imm16 + 1u));
            } else if (op == 0xF9u) { pcyc += 6; pr += 1; fprintf(f, "    z->sp = get_hl(z);\n");
            } else if (op == 0x03u) { pcyc += 6; pr += 1; fprintf(f, "    set_bc(z, get_bc(z) + 1u);\n");
            } else if (op == 0x13u) { pcyc += 6; pr += 1; fprintf(f, "    set_de(z, get_de(z) + 1u);\n");
            } else if (op == 0x23u) { pcyc += 6; pr += 1; fprintf(f, "    set_hl(z, get_hl(z) + 1u);\n");
            } else if (op == 0x33u) { pcyc += 6; pr += 1; fprintf(f, "    z->sp += 1u;\n");
            } else if (op == 0x0Bu) { pcyc += 6; pr += 1; fprintf(f, "    set_bc(z, get_bc(z) - 1u);\n");
            } else if (op == 0x1Bu) { pcyc += 6; pr += 1; fprintf(f, "    set_de(z, get_de(z) - 1u);\n");
            } else if (op == 0x2Bu) { pcyc += 6; pr += 1; fprintf(f, "    set_hl(z, get_hl(z) - 1u);\n");
            } else if (op == 0x3Bu) { pcyc += 6; pr += 1; fprintf(f, "    z->sp -= 1u;\n");
            } else if (op == 0x09u) { pcyc += 11; pr += 1; fprintf(f, "    zr_addhl(z, get_bc(z));\n");
            } else if (op == 0x19u) { pcyc += 11; pr += 1; fprintf(f, "    zr_addhl(z, get_de(z));\n");
            } else if (op == 0x29u) { pcyc += 11; pr += 1; fprintf(f, "    zr_addhl(z, get_hl(z));\n");
            } else if (op == 0x39u) { pcyc += 11; pr += 1; fprintf(f, "    zr_addhl(z, z->sp);\n");
            } else if (op == 0xC5u) { pcyc += 11; pr += 1; fprintf(f, "    zr_pushw(z, get_bc(z));\n");
            } else if (op == 0xD5u) { pcyc += 11; pr += 1; fprintf(f, "    zr_pushw(z, get_de(z));\n");
            } else if (op == 0xE5u) { pcyc += 11; pr += 1; fprintf(f, "    zr_pushw(z, get_hl(z));\n");
            } else if (op == 0x07u) { pcyc += 4; pr += 1; fprintf(f, "    rlca_op(z);\n");
            } else if (op == 0x0Fu) { pcyc += 4; pr += 1; fprintf(f, "    rrca_op(z);\n");
            } else if (op == 0x17u) { pcyc += 4; pr += 1; fprintf(f, "    rla_op(z);\n");
            } else if (op == 0x1Fu) { pcyc += 4; pr += 1; fprintf(f, "    rra_op(z);\n");
            } else if (op == 0x27u) { pcyc += 4; pr += 1; fprintf(f, "    daa(z);\n");
            } else if (op == 0x2Fu) { pcyc += 4; pr += 1; fprintf(f, "    cpl_op(z);\n");
            } else if (op == 0x37u) { pcyc += 4; pr += 1; fprintf(f, "    scf_op(z);\n");
            } else if (op == 0x3Fu) { pcyc += 4; pr += 1; fprintf(f, "    ccf_op(z);\n");
            } else if (op == 0xF5u) { pcyc += 11; pr += 1; fprintf(f, "    zr_pushw(z, (uint16_t)((z->a << 8) | z->f));\n");
            } else if (op == 0xC1u) { pcyc += 10; pr += 1; fprintf(f, "    set_bc(z, zr_popw(z));\n");
            } else if (op == 0xD1u) { pcyc += 10; pr += 1; fprintf(f, "    set_de(z, zr_popw(z));\n");
            } else if (op == 0xE1u) { pcyc += 10; pr += 1; fprintf(f, "    set_hl(z, zr_popw(z));\n");
            } else if (op == 0xF1u) { pcyc += 10; pr += 1; fprintf(f, "    { uint16_t v = zr_popw(z); z->a = (uint8_t)(v >> 8); z->f = (uint8_t)(v & 0xFFu); }\n");
            } else if (op == 0xEBu) {
                pcyc += 4; pr += 1;
                fprintf(f, "    { const uint16_t de = get_de(z); set_de(z, get_hl(z)); set_hl(z, de); }\n");
            } else if (op == 0xE3u) {
                pcyc += 19; pr += 1;
                fprintf(f, "    { const uint16_t v = zr_rw(z, z->sp); zr_ww(z, z->sp, get_hl(z)); set_hl(z, v); z->mem_ptr = v; }\n");
            } else if (op == 0x08u) {
                pcyc += 4; pr += 1;
                fprintf(f, "    { uint8_t a = z->a, fv = z->f; z->a = z->a_; z->f = z->f_; z->a_ = a; z->f_ = fv; }\n");
            } else if (op == 0xD9u) {
                pcyc += 4; pr += 1;
                fprintf(f,
                        "    { uint8_t t; t=z->b;z->b=z->b_;z->b_=t; t=z->c;z->c=z->c_;z->c_=t; "
                        "t=z->d;z->d=z->d_;z->d_=t; t=z->e;z->e=z->e_;z->e_=t; "
                        "t=z->h;z->h=z->h_;z->h_=t; t=z->l;z->l=z->l_;z->l_=t; }\n");
            } else if (op == 0xDBu) {
                pcyc += 11; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f,
                        "    { const uint8_t oa = z->a; z->pc = 0x%04Xu; z->a = z->port_in(z, 0x%02Xu); "
                        "z->mem_ptr = (uint16_t)((oa << 8) | ((z->a + 1u) & 0xFFu)); }\n"
                        "    stop_cyc = z->run_stop_cyc;\n"
                        "    if ((long)(stop_cyc - z->cyc) <= 0 || z->nmi_pending || (z->iff1 && z->int_pending)) { z->pc = 0x%04Xu; return; }\n",
                        nxt, in->imm8, nxt);
            } else if (op == 0xD3u) {
                pcyc += 11; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f,
                        "    z->pc = 0x%04Xu; z->port_out(z, 0x%02Xu, z->a); z->mem_ptr = (uint16_t)(((0x%02Xu + 1u) & 0xFFu) | (z->a << 8));\n"
                        "    stop_cyc = z->run_stop_cyc;\n"
                        "    if ((long)(stop_cyc - z->cyc) <= 0 || z->nmi_pending || (z->iff1 && z->int_pending)) { z->pc = 0x%04Xu; return; }\n",
                        nxt, in->imm8, in->imm8, nxt);
            } else if (op == 0xC3u) {
                pcyc += 10; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    z->mem_ptr = 0x%04Xu;\n", in->target);
                emit_flow_jump(f, in->target, true);
                block_done = true; break;
            } else if (in->flow == FLOW_JCC) {
                pcyc += 10; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    z->mem_ptr = 0x%04Xu;\n    if (%s) {\n", in->target, cond_expr((op >> 3) & 7));
                emit_flow_jump(f, in->target, true);
                fprintf(f, "    }\n");
                emit_flow_jump(f, nxt, false);
                block_done = true; break;
            } else if (op == 0x18u) {
                pcyc += 12; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                emit_flow_jump(f, in->target, true);
                block_done = true; break;
            } else if (in->flow == FLOW_JRCC) {
                pcyc += 7; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    if (%s) {\n        z->cyc += 5ul; z->mem_ptr = 0x%04Xu;\n", cond_expr((op >> 3) & 3), in->target);
                emit_flow_jump(f, in->target, true);
                fprintf(f, "    }\n");
                emit_flow_jump(f, nxt, false);
                block_done = true; break;
            } else if (in->flow == FLOW_DJNZ) {
                pcyc += 8; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    if (--z->b != 0u) {\n        z->cyc += 5ul; z->mem_ptr = 0x%04Xu;\n", in->target);
                emit_flow_jump(f, in->target, true);
                fprintf(f, "    }\n");
                emit_flow_jump(f, nxt, false);
                block_done = true; break;
            } else if (op == 0xCDu || in->flow == FLOW_RST) {
                pcyc += (op == 0xCDu) ? 17 : 11; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    zr_pushw(z, 0x%04Xu); z->mem_ptr = 0x%04Xu;\n", nxt, in->target);
                emit_flow_jump(f, in->target, true);
                block_done = true; break;
            } else if (in->flow == FLOW_CCC) {
                pcyc += 10; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    z->mem_ptr = 0x%04Xu;\n    if (%s) {\n        z->cyc += 7ul; zr_pushw(z, 0x%04Xu);\n",
                        in->target, cond_expr((op >> 3) & 7), nxt);
                emit_flow_jump(f, in->target, true);
                fprintf(f, "    }\n");
                emit_flow_jump(f, nxt, false);
                block_done = true; break;
            } else if (op == 0xC9u) {
                pcyc += 10; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f,
                        "    z->pc = zr_popw(z); z->mem_ptr = z->pc;\n"
                        "    if ((long)(stop_cyc - z->cyc) <= 0) return;\n"
                        "    goto dispatch;\n");
                block_done = true; break;
            } else if (in->flow == FLOW_RCC) {
                pcyc += 5; pr += 1;
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f,
                        "    if (%s) {\n"
                        "        z->cyc += 6ul; z->pc = zr_popw(z); z->mem_ptr = z->pc;\n"
                        "        if ((long)(stop_cyc - z->cyc) <= 0) return;\n"
                        "        goto dispatch;\n"
                        "    }\n",
                        cond_expr((op >> 3) & 7));
                emit_flow_jump(f, nxt, false);
                block_done = true; break;
            } else {
                emit_flush_state(f, &pcyc, &pr);
                fprintf(f, "    z->pc = 0x%04Xu;\n    exec_opcode(z, 0x%02Xu);\n", nxt, op);
            }
            pc = nxt;
        }
        fprintf(f, "\n");
    }

    fprintf(f, "}\n");
    fclose(f);
    printf("[z80recomp] generated %s (%u basic blocks, lut=0x%04X, hash=0x%016llX)\n",
           argv[2], n_blocks, lut_len, (unsigned long long)hash);
    return 0;
}
