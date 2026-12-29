/*****************************************************************************
 *
 *   arm7exec.c
 *   Portable ARM7TDMI Core Emulator
 *
 *   Copyright Steve Ellenoff, all rights reserved.
 *
 *   - This source code is released as freeware for non-commercial purposes.
 *   - You are free to use and redistribute this code in modified or
 *     unmodified form, provided you list me in the credits.
 *   - If you modify this source code, you must add a notice to each modified
 *     source file that it has been changed.  If you're a nice person, you
 *     will clearly mark each change too.  :)
 *   - If you wish to use this for commercial purposes, please contact me at
 *     sellenoff@hotmail.com
 *   - The author of this copywritten work reserves the right to change the
 *     terms of its usage and license at any time, including retroactively
 *   - This entire notice must remain in the source code.
 *
 *  This work is based on:
 *  #1) 'Atmel Corporation ARM7TDMI (Thumb) Datasheet - January 1999'
 *  #2) Arm 2/3/6 emulator By Bryan McPhail (bmcphail@tendril.co.uk) and Phil Stroffolino (MAME CORE 0.76)
 *
 *****************************************************************************/

/******************************************************************************
 *  Notes:
 *         This file contains the code to run during the CPU EXECUTE METHOD.
 *         It has been split into it's own file (from the arm7core.c) so it can be
 *         directly compiled into any cpu core that wishes to use it.
 *
 *         It should be included as follows in your cpu core:
 *
 *         int arm7_execute(int cycles)
 *         {
 *         #include "arm7exec.c"
 *         }
 *
*****************************************************************************/

/* This implementation uses an improved switch() for hopefully faster opcode fetches compared to my last version
.. though there's still room for improvement. */
{
    UINT32 pc;
    UINT32 insn;
    /* ARM9_MODE is defined by the including file (arm9.cpp sets it to 1, arm7.cpp to 0) */
#ifndef ARM9_MODE
#define ARM9_MODE 0
#endif

	if (burn_until_irq) {
		total_cycles += cycles;
		return cycles;
	}

    ARM7_ICOUNT = cycles;
    curr_cycles = cycles;
	end_run = 0;

#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
    const UINT8 *f_page = NULL;
    UINT32 f_tag = 0xffffffffu;
#endif
#if defined(ARM9_MODE) && ARM9_MODE
    UINT32 spin_pc[4]   = { 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu };
    UINT32 spin_cpsr[4] = { 0u, 0u, 0u, 0u };
    UINT32 spin_gen[4]  = { 0u, 0u, 0u, 0u };
    INT32  spin_hits[4] = { 0, 0, 0, 0 };
    UINT32 spin_r[4][15];
    UINT32 spin_rr = 0u;
    arm9_spin_gen++;
#define ARM9_CHECK_IDLE_SPIN_EX(tgt_pc, cur_cpsr, on_burn) do { \
    UINT32 _c = (cur_cpsr); \
    if (!(_c & I_MASK)) { \
        UINT32 _tgt = (tgt_pc); \
        UINT32 _g = arm9_spin_gen; \
        INT32 _si = -1; \
        for (INT32 _j = 0; _j < 4; _j++) { \
            if (spin_pc[_j] == _tgt) { _si = _j; break; } \
        } \
        if (_si >= 0 && spin_gen[_si] == _g && spin_cpsr[_si] == _c) { \
            UINT32 _diff = 0u; \
            for (INT32 _k = 0; _k < 8; _k++) _diff |= (ARM7REG(_k) ^ spin_r[_si][_k]); \
            for (INT32 _k = 8; _k < 15; _k++) _diff |= (GET_REGISTER(_k) ^ spin_r[_si][_k]); \
            if (_diff == 0u) { \
                if (++spin_hits[_si] >= 2) { \
                    g_arm9_spin_burns++; \
                    arm7_burn_until_irq(1); \
                    on_burn; \
                } \
            } else { \
                spin_hits[_si] = 0; \
                for (INT32 _k = 0; _k < 8; _k++) spin_r[_si][_k] = ARM7REG(_k); \
                for (INT32 _k = 8; _k < 15; _k++) spin_r[_si][_k] = GET_REGISTER(_k); \
            } \
        } else { \
            if (_si < 0) _si = (INT32)(spin_rr++ & 3u); \
            spin_pc[_si] = _tgt; \
            spin_cpsr[_si] = _c; \
            spin_gen[_si] = _g; \
            spin_hits[_si] = 0; \
            for (INT32 _k = 0; _k < 8; _k++) spin_r[_si][_k] = ARM7REG(_k); \
            for (INT32 _k = 8; _k < 15; _k++) spin_r[_si][_k] = GET_REGISTER(_k); \
        } \
    } \
} while (0)
#define ARM9_CHECK_IDLE_SPIN(tgt_pc) ARM9_CHECK_IDLE_SPIN_EX((tgt_pc), GET_CPSR, (void)0)
#endif

    static const UINT16 arm_cond_lut[16] = {
        0xF0F0u, /* EQ: Z==1 */
        0x0F0Fu, /* NE: Z==0 */
        0xCCCCu, /* CS: C==1 */
        0x3333u, /* CC: C==0 */
        0xFF00u, /* MI: N==1 */
        0x00FFu, /* PL: N==0 */
        0xAAAAu, /* VS: V==1 */
        0x5555u, /* VC: V==0 */
        0x0C0Cu, /* HI: C==1 && Z==0 */
        0xF3F3u, /* LS: C==0 || Z==1 */
        0xAA55u, /* GE: N==V */
        0x55AAu, /* LT: N!=V */
        0x0A05u, /* GT: Z==0 && N==V */
        0xF5FAu, /* LE: Z==1 || N!=V */
        0xFFFFu, /* AL: always */
        0x0000u  /* NV: never */
    };

    do
    {
        /* handle Thumb instructions if active */
        if (T_IS_SET(GET_CPSR))
        {
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
            UINT32 t_pc = R15;
            UINT32 t_cpsr = GET_CPSR;
            INT32  t_ic = ARM7_ICOUNT;
            UINT32 * const t_r = &ARM7REG(0);
            const int * const t_rmap = sRegisterTable[t_cpsr & MODE_FLAG];
            UINT32 * const t_sp_p = &ARM7REG(t_rmap[13]);
            UINT32 * const t_lr_p = &ARM7REG(t_rmap[14]);
            INT32  t_force_exit = (((ARM7.pendingIrq & (UINT8)(~(t_cpsr >> 7) & 1u)) |
                                    (ARM7.pendingFiq & (UINT8)(~(t_cpsr >> 6) & 1u)) |
                                    ARM7.pendingAbtD | ARM7.pendingAbtP | ARM7.pendingUnd | ARM7.pendingSwi) != 0) ? 1 : 0;

#define T_ADD_FLAGS(res_, rn_, op2_) do { \
    UINT32 _res = (res_), _rn = (rn_), _op2 = (op2_); \
    t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | V_MASK | C_MASK)) \
           | (((!THUMB_SIGN_BITS_DIFFER(_rn, _op2)) && THUMB_SIGN_BITS_DIFFER(_rn, _res)) << V_BIT) \
           | (((~_rn) < _op2) << C_BIT) \
           | HandleALUNZFlags(_res); \
} while (0)

#define T_SUB_FLAGS(res_, rn_, op2_) do { \
    UINT32 _res = (res_), _rn = (rn_), _op2 = (op2_); \
    t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | V_MASK | C_MASK)) \
           | ((THUMB_SIGN_BITS_DIFFER(_rn, _op2) && THUMB_SIGN_BITS_DIFFER(_rn, _res)) << V_BIT) \
           | (((IsNeg(_rn) & IsPos(_op2)) | (IsNeg(_rn) & IsPos(_res)) | (IsPos(_op2) & IsPos(_res))) ? C_MASK : 0u) \
           | HandleALUNZFlags(_res); \
} while (0)

#define T_POST_SLOW() do { \
    t_ic = ARM7_ICOUNT; \
    if (ARM7_UNLIKELY(((ARM7.pendingIrq & (UINT8)(~(t_cpsr >> 7) & 1u)) | \
                          (ARM7.pendingFiq & (UINT8)(~(t_cpsr >> 6) & 1u)) | \
                          ARM7.pendingAbtD | ARM7.pendingAbtP | ARM7.pendingUnd | ARM7.pendingSwi) != 0)) \
        t_force_exit = 1; \
} while (0)

#define T_READ32(addr_, out_) do { \
    UINT32 _ra = (addr_); \
    UINT32 _a = _ra & 0x7FFFFFFCu; \
    UINT32 _pg = _a >> 12; \
    UINT32 _idx = _pg & ARM9_TLB_MASK; \
    UINT8 *_tp = g_arm9_tlb_ptr[0][_idx]; \
    UINT32 _v; \
    if (ARM7_LIKELY(g_arm9_tlb_tag[0][_idx] == _pg && _tp != NULL)) { \
        _v = arm9_ppc_ld32(_tp, _a & 0x0FFCu); \
    } else { \
        if (!ARM9_IS_PURE_MEM_READ(_a)) arm9_spin_gen++; \
        R15 = t_pc; SET_CPSR(t_cpsr); ARM7_ICOUNT = t_ic; \
        _v = Arm7ReadLong(_ra & ~3u); \
        T_POST_SLOW(); \
    } \
    if (ARM7_UNLIKELY(_ra & 3u)) { \
        UINT32 _sh = (_ra & 3u) << 3; \
        _v = (_v >> _sh) | (_v << (32u - _sh)); \
    } \
    (out_) = _v; \
} while (0)

#define T_READ16(addr_, out_) do { \
    UINT32 _ra = (addr_); \
    UINT32 _a = _ra & 0x7FFFFFFEu; \
    UINT32 _pg = _a >> 12; \
    UINT32 _idx = _pg & ARM9_TLB_MASK; \
    UINT8 *_tp = g_arm9_tlb_ptr[0][_idx]; \
    if (ARM7_LIKELY(g_arm9_tlb_tag[0][_idx] == _pg && _tp != NULL)) { \
        (out_) = arm9_ppc_ld16(_tp, _a & 0x0FFEu); \
    } else { \
        if (!ARM9_IS_PURE_MEM_READ(_a)) arm9_spin_gen++; \
        R15 = t_pc; SET_CPSR(t_cpsr); ARM7_ICOUNT = t_ic; \
        (out_) = Arm7ReadWord(_ra & ~1u); \
        T_POST_SLOW(); \
    } \
} while (0)

#define T_READ8(addr_, out_) do { \
    UINT32 _ra = (addr_); \
    UINT32 _a = _ra & 0x7FFFFFFFu; \
    UINT32 _pg = _a >> 12; \
    UINT32 _idx = _pg & ARM9_TLB_MASK; \
    UINT8 *_tp = g_arm9_tlb_ptr[0][_idx]; \
    if (ARM7_LIKELY(g_arm9_tlb_tag[0][_idx] == _pg && _tp != NULL)) { \
        (out_) = _tp[_a & 0x0FFFu]; \
    } else { \
        if (!ARM9_IS_PURE_MEM_READ(_a)) arm9_spin_gen++; \
        R15 = t_pc; SET_CPSR(t_cpsr); ARM7_ICOUNT = t_ic; \
        (out_) = Arm7ReadByte(_ra); \
        T_POST_SLOW(); \
    } \
} while (0)

#define T_WRITE32(addr_, val_) do { \
    UINT32 _wa = (addr_) & ~3u; \
    UINT32 _wv = (val_); \
    arm9_spin_gen++; \
    UINT32 _a = _wa & 0x7FFFFFFFu; \
    UINT32 _pg = _a >> 12; \
    UINT32 _idx = _pg & ARM9_TLB_MASK; \
    UINT8 *_tp = g_arm9_tlb_ptr[1][_idx]; \
    if (ARM7_LIKELY(g_arm9_tlb_tag[1][_idx] == _pg && _tp != NULL)) { \
        arm9_ppc_st32(_tp, _a & 0x0FFCu, _wv); \
    } else { \
        R15 = t_pc; SET_CPSR(t_cpsr); ARM7_ICOUNT = t_ic; \
        Arm7WriteLong(_wa, _wv); \
        T_POST_SLOW(); \
    } \
} while (0)

#define T_WRITE16(addr_, val_) do { \
    UINT32 _wa = (addr_) & ~1u; \
    UINT16 _wv = (UINT16)(val_); \
    arm9_spin_gen++; \
    UINT32 _a = _wa & 0x7FFFFFFFu; \
    UINT32 _pg = _a >> 12; \
    UINT32 _idx = _pg & ARM9_TLB_MASK; \
    UINT8 *_tp = g_arm9_tlb_ptr[1][_idx]; \
    if (ARM7_LIKELY(g_arm9_tlb_tag[1][_idx] == _pg && _tp != NULL)) { \
        arm9_ppc_st16(_tp, _a & 0x0FFEu, _wv); \
    } else { \
        R15 = t_pc; SET_CPSR(t_cpsr); ARM7_ICOUNT = t_ic; \
        Arm7WriteWord(_wa, _wv); \
        T_POST_SLOW(); \
    } \
} while (0)

#define T_WRITE8(addr_, val_) do { \
    UINT32 _wa = (addr_); \
    UINT8 _wv = (UINT8)(val_); \
    arm9_spin_gen++; \
    UINT32 _a = _wa & 0x7FFFFFFFu; \
    UINT32 _pg = _a >> 12; \
    UINT32 _idx = _pg & ARM9_TLB_MASK; \
    UINT8 *_tp = g_arm9_tlb_ptr[1][_idx]; \
    if (ARM7_LIKELY(g_arm9_tlb_tag[1][_idx] == _pg && _tp != NULL)) { \
        _tp[_a & 0x0FFFu] = _wv; \
    } else { \
        R15 = t_pc; SET_CPSR(t_cpsr); ARM7_ICOUNT = t_ic; \
        Arm7WriteByte(_wa, _wv); \
        T_POST_SLOW(); \
    } \
} while (0)

            do
            {
                UINT32 t_insn;
                {
                    UINT32 fa = t_pc & 0x7FFFFFFEu;
                    UINT32 fpg = fa >> 12;
                    if (ARM7_LIKELY(fpg == f_tag && f_page != NULL)) {
                        t_insn = arm9_ppc_ld16(f_page, fa & 0x0FFEu);
                    } else {
                        UINT32 fidx = fpg & ARM9_TLB_MASK;
                        UINT8 *ftp = g_arm9_tlb_ptr[2][fidx];
                        if (ARM7_LIKELY(g_arm9_tlb_tag[2][fidx] == fpg && ftp != NULL)) {
                            f_page = ftp; f_tag = fpg;
                            t_insn = arm9_ppc_ld16(ftp, fa & 0x0FFEu);
                        } else {
                            t_insn = Arm9FetchWord(fa);
                            ftp = g_arm9_tlb_ptr[2][fidx];
                            if (g_arm9_tlb_tag[2][fidx] == fpg && ftp != NULL) { f_page = ftp; f_tag = fpg; }
                        }
                    }
                }

                UINT32 t_hi = t_insn >> 8;
                switch (t_hi)
                {
                    case 0x00: /* LSL Rd, Rs, #0..3 (0 = MOV) */
                    {
                        UINT32 t_rs = (t_insn >> 3) & 7u;
                        UINT32 t_rd = t_insn & 7u;
                        UINT32 t_sh = (t_insn >> 6) & 3u;
                        UINT32 t_v = t_r[t_rs];
                        UINT32 t_res;
                        if (t_sh != 0u) {
                            t_res = t_v << t_sh;
                            t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) |
                                     (((t_v >> (32u - t_sh)) & 1u) << C_BIT) | HandleALUNZFlags(t_res);
                        } else {
                            t_res = t_v;
                            t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK)) | HandleALUNZFlags(t_res);
                        }
                        t_r[t_rd] = t_res;
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: /* LSL Rd, Rs, #4..31 */
                    {
                        UINT32 t_v = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_sh = (t_insn >> 6) & 31u;
                        UINT32 t_res = t_v << t_sh;
                        t_r[t_insn & 7u] = t_res;
                        t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) |
                                 (((t_v >> (32u - t_sh)) & 1u) << C_BIT) | HandleALUNZFlags(t_res);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x08: /* LSR Rd, Rs, #0..3 */
                    {
                        UINT32 t_v = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_sh = (t_insn >> 6) & 3u;
                        UINT32 t_res, t_c;
                        if (t_sh != 0u) { t_res = t_v >> t_sh; t_c = (t_v >> (t_sh - 1u)) & 1u; }
                        else { t_res = 0u; t_c = t_v >> 31; }
                        t_r[t_insn & 7u] = t_res;
                        t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) | (t_c << C_BIT) | HandleALUNZFlags(t_res);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x0e: case 0x0f: /* LSR Rd, Rs, #4..31 */
                    {
                        UINT32 t_v = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_sh = (t_insn >> 6) & 31u;
                        UINT32 t_res = t_v >> t_sh;
                        t_r[t_insn & 7u] = t_res;
                        t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) |
                                 (((t_v >> (t_sh - 1u)) & 1u) << C_BIT) | HandleALUNZFlags(t_res);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x10: /* ASR Rd, Rs, #0..3 */
                    {
                        UINT32 t_v = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_sh = (t_insn >> 6) & 3u;
                        UINT32 t_res, t_c;
                        if (t_sh != 0u) { t_res = (UINT32)((INT32)t_v >> t_sh); t_c = (t_v >> (t_sh - 1u)) & 1u; }
                        else { t_c = t_v >> 31; t_res = t_c ? 0xFFFFFFFFu : 0u; }
                        t_r[t_insn & 7u] = t_res;
                        t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) | (t_c << C_BIT) | HandleALUNZFlags(t_res);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17: /* ASR Rd, Rs, #4..31 */
                    {
                        UINT32 t_v = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_sh = (t_insn >> 6) & 31u;
                        UINT32 t_res = (UINT32)((INT32)t_v >> t_sh);
                        t_r[t_insn & 7u] = t_res;
                        t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) |
                                 (((t_v >> (t_sh - 1u)) & 1u) << C_BIT) | HandleALUNZFlags(t_res);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x18: case 0x19: /* ADD Rd, Rs, Rn */
                    {
                        UINT32 t_s = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_n = t_r[(t_insn >> 6) & 7u];
                        UINT32 t_res = t_s + t_n;
                        t_r[t_insn & 7u] = t_res;
                        T_ADD_FLAGS(t_res, t_s, t_n);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x1a: case 0x1b: /* SUB Rd, Rs, Rn */
                    {
                        UINT32 t_s = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_n = t_r[(t_insn >> 6) & 7u];
                        UINT32 t_res = t_s - t_n;
                        t_r[t_insn & 7u] = t_res;
                        T_SUB_FLAGS(t_res, t_s, t_n);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x1c: case 0x1d: /* ADD Rd, Rs, #imm3 */
                    {
                        UINT32 t_s = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_im = (t_insn >> 6) & 7u;
                        UINT32 t_res = t_s + t_im;
                        t_r[t_insn & 7u] = t_res;
                        T_ADD_FLAGS(t_res, t_s, t_im);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x1e: case 0x1f: /* SUB Rd, Rs, #imm3 */
                    {
                        UINT32 t_s = t_r[(t_insn >> 3) & 7u];
                        UINT32 t_im = (t_insn >> 6) & 7u;
                        UINT32 t_res = t_s - t_im;
                        t_r[t_insn & 7u] = t_res;
                        T_SUB_FLAGS(t_res, t_s, t_im);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: /* MOV Rd, #imm8 */
                    {
                        UINT32 t_im = t_insn & 0xFFu;
                        t_r[t_hi & 7u] = t_im;
                        t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK)) | ((t_im == 0u) ? Z_MASK : 0u);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e: case 0x2f: /* CMP Rn, #imm8 */
                    {
                        UINT32 t_n = t_r[t_hi & 7u];
                        UINT32 t_im = t_insn & 0xFFu;
                        T_SUB_FLAGS(t_n - t_im, t_n, t_im);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: /* ADD Rd, #imm8 */
                    {
                        UINT32 t_rd = t_hi & 7u;
                        UINT32 t_n = t_r[t_rd];
                        UINT32 t_im = t_insn & 0xFFu;
                        UINT32 t_res = t_n + t_im;
                        t_r[t_rd] = t_res;
                        T_ADD_FLAGS(t_res, t_n, t_im);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x38: case 0x39: case 0x3a: case 0x3b: case 0x3c: case 0x3d: case 0x3e: case 0x3f: /* SUB Rd, #imm8 */
                    {
                        UINT32 t_rd = t_hi & 7u;
                        UINT32 t_n = t_r[t_rd];
                        UINT32 t_im = t_insn & 0xFFu;
                        UINT32 t_res = t_n - t_im;
                        t_r[t_rd] = t_res;
                        T_SUB_FLAGS(t_res, t_n, t_im);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x40: /* AND / EOR / LSL / LSR */
                    {
                        UINT32 t_rd = t_insn & 7u;
                        UINT32 t_rs = (t_insn >> 3) & 7u;
                        UINT32 t_res;
                        switch ((t_insn >> 6) & 3u) {
                            case 0:
                                t_res = t_r[t_rd] & t_r[t_rs];
                                t_r[t_rd] = t_res;
                                t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK)) | HandleALUNZFlags(t_res);
                                break;
                            case 1:
                                t_res = t_r[t_rd] ^ t_r[t_rs];
                                t_r[t_rd] = t_res;
                                t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK)) | HandleALUNZFlags(t_res);
                                break;
                            case 2: /* LSL */
                            {
                                UINT32 t_v = t_r[t_rd];
                                UINT32 t_sh = t_r[t_rs] & 0xFFu;
                                UINT32 t_c = t_cpsr & C_MASK;
                                if (t_sh > 0u) {
                                    if (t_sh < 32u) {
                                        t_res = t_v << t_sh;
                                        t_c = ((t_v >> (32u - t_sh)) & 1u) ? C_MASK : 0u;
                                    } else if (t_sh == 32u) {
                                        t_res = 0u;
                                        t_c = (t_v & 1u) ? C_MASK : 0u;
                                    } else {
                                        t_res = 0u; t_c = 0u;
                                    }
                                    t_r[t_rd] = t_res;
                                } else { t_res = t_v; }
                                t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) | t_c | HandleALUNZFlags(t_res);
                                break;
                            }
                            default: /* LSR */
                            {
                                UINT32 t_v = t_r[t_rd];
                                UINT32 t_sh = t_r[t_rs] & 0xFFu;
                                UINT32 t_c = t_cpsr & C_MASK;
                                if (t_sh > 0u) {
                                    if (t_sh < 32u) {
                                        t_res = t_v >> t_sh;
                                        t_c = ((t_v >> (t_sh - 1u)) & 1u) ? C_MASK : 0u;
                                    } else if (t_sh == 32u) {
                                        t_res = 0u;
                                        t_c = (t_v >> 31) ? C_MASK : 0u;
                                    } else {
                                        t_res = 0u; t_c = 0u;
                                    }
                                    t_r[t_rd] = t_res;
                                } else { t_res = t_v; }
                                t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) | t_c | HandleALUNZFlags(t_res);
                                break;
                            }
                        }
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x41: /* ASR / ADC / SBC / ROR */
                    {
                        UINT32 t_rd = t_insn & 7u;
                        UINT32 t_rs = (t_insn >> 3) & 7u;
                        UINT32 t_res;
                        switch ((t_insn >> 6) & 3u) {
                            case 0: /* ASR */
                            {
                                UINT32 t_v = t_r[t_rd];
                                UINT32 t_sh = t_r[t_rs] & 0xFFu;
                                UINT32 t_c = t_cpsr & C_MASK;
                                if (t_sh != 0u) {
                                    if (t_sh >= 32u) {
                                        t_c = (t_v >> 31) ? C_MASK : 0u;
                                        t_res = t_c ? 0xFFFFFFFFu : 0u;
                                    } else {
                                        t_c = ((t_v >> (t_sh - 1u)) & 1u) ? C_MASK : 0u;
                                        t_res = (UINT32)((INT32)t_v >> t_sh);
                                    }
                                    t_r[t_rd] = t_res;
                                } else { t_res = t_v; }
                                t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) | t_c | HandleALUNZFlags(t_res);
                                break;
                            }
                            case 1: /* ADC */
                            {
                                UINT32 t_d = t_r[t_rd], t_s = t_r[t_rs];
                                t_res = t_d + t_s + ((t_cpsr & C_MASK) ? 1u : 0u);
                                t_r[t_rd] = t_res;
                                T_ADD_FLAGS(t_res, t_d, t_s);
                                break;
                            }
                            case 2: /* SBC */
                            {
                                UINT32 t_d = t_r[t_rd], t_s = t_r[t_rs];
                                t_res = t_d - t_s - ((t_cpsr & C_MASK) ? 0u : 1u);
                                t_r[t_rd] = t_res;
                                T_SUB_FLAGS(t_res, t_d, t_s);
                                break;
                            }
                            default: /* ROR */
                            {
                                UINT32 t_v = t_r[t_rd];
                                UINT32 t_sh8 = t_r[t_rs] & 0xFFu;
                                UINT32 t_c = t_cpsr & C_MASK;
                                if (t_sh8 != 0u) {
                                    UINT32 t_sh = t_sh8 & 31u;
                                    if (t_sh != 0u) {
                                        t_res = (t_v >> t_sh) | (t_v << (32u - t_sh));
                                        t_c = ((t_v >> (t_sh - 1u)) & 1u) ? C_MASK : 0u;
                                    } else {
                                        t_res = t_v;
                                        t_c = (t_v >> 31) ? C_MASK : 0u;
                                    }
                                    t_r[t_rd] = t_res;
                                } else { t_res = t_v; }
                                t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK | C_MASK)) | t_c | HandleALUNZFlags(t_res);
                                break;
                            }
                        }
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x42: /* TST / NEG / CMP / CMN */
                    {
                        UINT32 t_rd = t_insn & 7u;
                        UINT32 t_rs = (t_insn >> 3) & 7u;
                        switch ((t_insn >> 6) & 3u) {
                            case 0: /* TST */
                            {
                                UINT32 t_res = t_r[t_rd] & t_r[t_rs];
                                t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK)) | HandleALUNZFlags(t_res);
                                break;
                            }
                            case 1: /* NEG */
                            {
                                UINT32 t_s = t_r[t_rs];
                                UINT32 t_res = 0u - t_s;
                                t_r[t_rd] = t_res;
                                T_SUB_FLAGS(t_res, 0u, t_s);
                                break;
                            }
                            case 2: /* CMP */
                            {
                                UINT32 t_d = t_r[t_rd], t_s = t_r[t_rs];
                                T_SUB_FLAGS(t_d - t_s, t_d, t_s);
                                break;
                            }
                            default: /* CMN */
                            {
                                UINT32 t_d = t_r[t_rd], t_s = t_r[t_rs];
                                T_ADD_FLAGS(t_d + t_s, t_d, t_s);
                                break;
                            }
                        }
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x43: /* ORR / MUL / BIC / MVN */
                    {
                        UINT32 t_rd = t_insn & 7u;
                        UINT32 t_rs = (t_insn >> 3) & 7u;
                        UINT32 t_res;
                        switch ((t_insn >> 6) & 3u) {
                            case 0: t_res = t_r[t_rd] | t_r[t_rs]; break;
                            case 1: t_res = t_r[t_rd] * t_r[t_rs]; break;
                            case 2: t_res = t_r[t_rd] & (~t_r[t_rs]); break;
                            default: t_res = ~t_r[t_rs]; break;
                        }
                        t_r[t_rd] = t_res;
                        t_cpsr = (t_cpsr & ~(N_MASK | Z_MASK)) | HandleALUNZFlags(t_res);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x44: /* Hi-reg ADD */
                    {
                        UINT32 t_rs = (t_insn >> 3) & 7u;
                        UINT32 t_rd = t_insn & 7u;
                        switch ((t_insn >> 6) & 3u) {
                            case 1:
                                t_r[t_rd] += (t_rs == 7u) ? (t_pc + 4u) : ARM7REG(t_rmap[t_rs + 8u]);
                                t_pc += 2u;
                                break;
                            case 2:
                                if (t_rd == 7u) t_pc += t_r[t_rs] + 4u;
                                else { ARM7REG(t_rmap[t_rd + 8u]) += t_r[t_rs]; t_pc += 2u; }
                                break;
                            case 3:
                            {
                                UINT32 t_sv = (t_rs == 7u) ? (t_pc + 4u) : ARM7REG(t_rmap[t_rs + 8u]);
                                if (t_rd == 7u) t_pc += t_sv + 4u;
                                else { ARM7REG(t_rmap[t_rd + 8u]) += t_sv; t_pc += 2u; }
                                break;
                            }
                            default:
                                t_pc += 2u;
                                break;
                        }
                        t_ic -= 5;
                        break;
                    }
                    case 0x45: /* Hi-reg CMP */
                    {
                        UINT32 t_rs = (t_insn >> 3) & 7u;
                        UINT32 t_rd = t_insn & 7u;
                        UINT32 t_h = (t_insn >> 6) & 3u;
                        UINT32 t_dv = (t_h & 2u) ? ((t_rd == 7u) ? t_pc : ARM7REG(t_rmap[t_rd + 8u])) : t_r[t_rd];
                        UINT32 t_sv = (t_h & 1u) ? ((t_rs == 7u) ? t_pc : ARM7REG(t_rmap[t_rs + 8u])) : t_r[t_rs];
                        T_SUB_FLAGS(t_dv - t_sv, t_dv, t_sv);
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0x46: /* Hi-reg MOV */
                    {
                        UINT32 t_rs = (t_insn >> 3) & 7u;
                        UINT32 t_rd = t_insn & 7u;
                        switch ((t_insn >> 6) & 3u) {
                            case 1:
                                t_r[t_rd] = (t_rs == 7u) ? (t_pc + 4u) : ARM7REG(t_rmap[t_rs + 8u]);
                                t_pc += 2u;
                                break;
                            case 2:
                                if (t_rd == 7u) t_pc = t_r[t_rs] & ~1u;
                                else { ARM7REG(t_rmap[t_rd + 8u]) = t_r[t_rs]; t_pc += 2u; }
                                break;
                            case 3:
                            {
                                UINT32 t_sv = (t_rs == 7u) ? (t_pc + 4u) : ARM7REG(t_rmap[t_rs + 8u]);
                                if (t_rd == 7u) t_pc = t_sv & ~1u;
                                else { ARM7REG(t_rmap[t_rd + 8u]) = t_sv; t_pc += 2u; }
                                break;
                            }
                            default:
                                t_pc += 2u;
                                break;
                        }
                        t_ic -= 5;
                        break;
                    }
                    case 0x47: /* BX / BLX */
                    {
                        UINT32 t_a;
                        if (ARM7_LIKELY(t_insn == 0x4770u)) {
                            t_a = *t_lr_p;
                        } else {
                            UINT32 t_rs = (t_insn >> 3) & 7u;
                            UINT32 t_h = (t_insn >> 6) & 3u;
                            t_a = (t_h & 1u) ? ((t_rs == 7u) ? (t_pc + 2u) : ARM7REG(t_rmap[t_rs + 8u])) : t_r[t_rs];
                            if (t_h & 2u) *t_lr_p = (t_pc + 2u) | 1u;
                        }
                        t_ic -= 3;
                        if (t_a & 1u) {
                            t_pc = t_a & ~1u;
                        } else {
                            t_cpsr &= ~T_MASK;
                            if (t_a & 2u) t_a += 2u;
                            t_pc = t_a;
                            t_force_exit = 1;
                        }
                        break;
                    }
                    case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f: /* LDR Rd, [PC, #imm8*4] */
                    {
                        UINT32 t_ea = ((t_pc & ~2u) + 4u) + ((t_insn & 0xFFu) << 2);
                        T_READ32(t_ea, t_r[t_hi & 7u]);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    }
                    case 0x50: case 0x51: /* STR Rd, [Rn, Rm] */
                        T_WRITE32(t_r[(t_insn >> 3) & 7u] + t_r[(t_insn >> 6) & 7u], t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 4;
                        break;
                    case 0x52: case 0x53: /* STRH Rd, [Rn, Rm] */
                        T_WRITE16(t_r[(t_insn >> 3) & 7u] + t_r[(t_insn >> 6) & 7u], t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 4;
                        break;
                    case 0x54: case 0x55: /* STRB Rd, [Rn, Rm] */
                        T_WRITE8(t_r[(t_insn >> 3) & 7u] + t_r[(t_insn >> 6) & 7u], t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 4;
                        break;
                    case 0x56: case 0x57: /* LDSB Rd, [Rn, Rm] */
                    {
                        UINT32 t_v;
                        T_READ8(t_r[(t_insn >> 3) & 7u] + t_r[(t_insn >> 6) & 7u], t_v);
                        t_r[t_insn & 7u] = (UINT32)(INT32)(INT8)(UINT8)t_v;
                        t_pc += 2u; t_ic -= 3;
                        break;
                    }
                    case 0x58: case 0x59: /* LDR Rd, [Rn, Rm] */
                        T_READ32(t_r[(t_insn >> 3) & 7u] + t_r[(t_insn >> 6) & 7u], t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0x5a: case 0x5b: /* LDRH Rd, [Rn, Rm] */
                        T_READ16(t_r[(t_insn >> 3) & 7u] + t_r[(t_insn >> 6) & 7u], t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0x5c: case 0x5d: /* LDRB Rd, [Rn, Rm] */
                        T_READ8(t_r[(t_insn >> 3) & 7u] + t_r[(t_insn >> 6) & 7u], t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0x5e: case 0x5f: /* LDSH Rd, [Rn, Rm] */
                    {
                        UINT32 t_v;
                        T_READ16((t_r[(t_insn >> 3) & 7u] + t_r[(t_insn >> 6) & 7u]) & ~1u, t_v);
                        t_r[t_insn & 7u] = (UINT32)(INT32)(INT16)(UINT16)t_v;
                        t_pc += 2u; t_ic -= 3;
                        break;
                    }
                    case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67: /* STR Rd, [Rn, #imm5*4] */
                        T_WRITE32(t_r[(t_insn >> 3) & 7u] + (((t_insn >> 6) & 31u) << 2), t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 4;
                        break;
                    case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: case 0x6d: case 0x6e: case 0x6f: /* LDR Rd, [Rn, #imm5*4] */
                        T_READ32(t_r[(t_insn >> 3) & 7u] + (((t_insn >> 6) & 31u) << 2), t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77: /* STRB Rd, [Rn, #imm5] */
                        T_WRITE8(t_r[(t_insn >> 3) & 7u] + ((t_insn >> 6) & 31u), t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 4;
                        break;
                    case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f: /* LDRB Rd, [Rn, #imm5] */
                        T_READ8(t_r[(t_insn >> 3) & 7u] + ((t_insn >> 6) & 31u), t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87: /* STRH Rd, [Rn, #imm5*2] */
                        T_WRITE16(t_r[(t_insn >> 3) & 7u] + (((t_insn >> 6) & 31u) << 1), t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 4;
                        break;
                    case 0x88: case 0x89: case 0x8a: case 0x8b: case 0x8c: case 0x8d: case 0x8e: case 0x8f: /* LDRH Rd, [Rn, #imm5*2] */
                        T_READ16(t_r[(t_insn >> 3) & 7u] + (((t_insn >> 6) & 31u) << 1), t_r[t_insn & 7u]);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: /* STR Rd, [SP, #imm8*4] */
                        T_WRITE32(*t_sp_p + ((t_insn & 0xFFu) << 2), t_r[t_hi & 7u]);
                        t_pc += 2u; t_ic -= 4;
                        break;
                    case 0x98: case 0x99: case 0x9a: case 0x9b: case 0x9c: case 0x9d: case 0x9e: case 0x9f: /* LDR Rd, [SP, #imm8*4] */
                        T_READ32(*t_sp_p + ((t_insn & 0xFFu) << 2), t_r[t_hi & 7u]);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0xa0: case 0xa1: case 0xa2: case 0xa3: case 0xa4: case 0xa5: case 0xa6: case 0xa7: /* ADD Rd, PC, #imm8*4 */
                        t_r[t_hi & 7u] = ((t_pc + 4u) & ~2u) + ((t_insn & 0xFFu) << 2);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0xa8: case 0xa9: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf: /* ADD Rd, SP, #imm8*4 */
                        t_r[t_hi & 7u] = *t_sp_p + ((t_insn & 0xFFu) << 2);
                        t_pc += 2u; t_ic -= 3;
                        break;
                    case 0xb0: /* ADD/SUB SP, #imm7*4 */
                    {
                        UINT32 t_im = (t_insn & 0x7Fu) << 2;
                        *t_sp_p += (t_insn & 0x80u) ? (0u - t_im) : t_im;
                        t_pc += 2u; t_ic -= 5;
                        break;
                    }
                    case 0xb4: /* PUSH {Rlist} */
                    {
                        UINT32 t_sp = *t_sp_p;
                        for (INT32 t_k = 7; t_k >= 0; t_k--) {
                            if (t_insn & (1u << t_k)) { t_sp -= 4u; T_WRITE32(t_sp, t_r[t_k]); }
                        }
                        *t_sp_p = t_sp;
                        t_pc += 2u; t_ic -= 4;
                        break;
                    }
                    case 0xb5: /* PUSH {Rlist, LR} */
                    {
                        UINT32 t_sp = *t_sp_p - 4u;
                        T_WRITE32(t_sp, *t_lr_p);
                        for (INT32 t_k = 7; t_k >= 0; t_k--) {
                            if (t_insn & (1u << t_k)) { t_sp -= 4u; T_WRITE32(t_sp, t_r[t_k]); }
                        }
                        *t_sp_p = t_sp;
                        t_pc += 2u; t_ic -= 4;
                        break;
                    }
                    case 0xbc: /* POP {Rlist} */
                    {
                        UINT32 t_sp = *t_sp_p;
                        for (INT32 t_k = 0; t_k < 8; t_k++) {
                            if (t_insn & (1u << t_k)) { T_READ32(t_sp, t_r[t_k]); t_sp += 4u; }
                        }
                        *t_sp_p = t_sp;
                        t_pc += 2u; t_ic -= 4;
                        break;
                    }
                    case 0xbd: /* POP {Rlist, PC} */
                    {
                        UINT32 t_sp = *t_sp_p;
                        for (INT32 t_k = 0; t_k < 8; t_k++) {
                            if (t_insn & (1u << t_k)) { T_READ32(t_sp, t_r[t_k]); t_sp += 4u; }
                        }
                        UINT32 t_v;
                        T_READ32(t_sp, t_v);
                        *t_sp_p = t_sp + 4u;
                        t_pc = t_v & ~1u;
                        t_ic -= 2;
                        if (!(t_v & 1u)) {
                            t_cpsr &= ~T_MASK;
                            t_force_exit = 1;
                        }
                        break;
                    }
                    case 0xc0: case 0xc1: case 0xc2: case 0xc3: case 0xc4: case 0xc5: case 0xc6: case 0xc7: /* STMIA Rn!, {Rlist} */
                    {
                        UINT32 t_rd = t_hi & 7u;
                        UINT32 t_ea = t_r[t_rd] & 0xFFFFFFFCu;
                        for (INT32 t_k = 0; t_k < 8; t_k++) {
                            if (t_insn & (1u << t_k)) { T_WRITE32(t_ea, t_r[t_k]); t_ea += 4u; }
                        }
                        t_r[t_rd] = t_ea;
                        t_pc += 2u; t_ic -= 4;
                        break;
                    }
                    case 0xc8: case 0xc9: case 0xca: case 0xcb: case 0xcc: case 0xcd: case 0xce: case 0xcf: /* LDMIA Rn!, {Rlist} */
                    {
                        UINT32 t_rd = t_hi & 7u;
                        UINT32 t_ea = t_r[t_rd] & 0xFFFFFFFCu;
                        UINT32 t_in = t_insn & (1u << t_rd);
                        for (INT32 t_k = 0; t_k < 8; t_k++) {
                            if (t_insn & (1u << t_k)) { T_READ32(t_ea, t_r[t_k]); t_ea += 4u; }
                        }
                        if (!t_in) t_r[t_rd] = t_ea;
                        t_pc += 2u; t_ic -= 4;
                        break;
                    }
                    case 0xd0: case 0xd1: case 0xd2: case 0xd3: case 0xd4: case 0xd5: case 0xd6:
                    case 0xd7: case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: /* B<cond> */
                    {
                        t_ic -= 5;
                        if ((arm_cond_lut[t_hi & 15u] >> (t_cpsr >> 28)) & 1u) {
                            INT32 t_offs = (INT8)(t_insn & 0xFFu);
                            UINT32 t_br = t_pc;
                            t_pc += 4u + (UINT32)(t_offs << 1);
                            if (ARM7_UNLIKELY(t_offs < 0)) {
                                if (ARM7_UNLIKELY(t_insn == 0xdbe8u && (t_pc >> 12) == f_tag) &&
                                    arm9_try_coalesce_thumb_slot_scan(t_br, t_pc, t_insn, f_page, &t_ic)) {
                                    /* Coalesced 112-slot scan */
                                } else if (t_offs >= -32) {
                                    ARM9_CHECK_IDLE_SPIN_EX(t_pc, t_cpsr, t_ic = 0; t_force_exit = 1);
                                }
                            }
                        } else {
                            t_pc += 2u;
                        }
                        break;
                    }
                    case 0xdf: /* SWI */
                        t_ic -= 3;
                        ARM7.pendingSwi = 1;
                        arm9_spin_gen++;
                        t_force_exit = 1;
                        break;
                    case 0xe0: case 0xe1: case 0xe2: case 0xe3: case 0xe4: case 0xe5: case 0xe6: case 0xe7: /* B #offs */
                    {
                        UINT32 t_br = t_pc;
                        INT32 t_offs = ((INT32)(t_insn & 0x7FFu) << 21) >> 20;
                        t_pc += 4u + (UINT32)t_offs;
                        t_ic -= 3;
                        if (ARM7_UNLIKELY(t_offs < 0)) {
                            if (ARM7_UNLIKELY(t_insn == 0xe5e1u && (t_pc >> 12) == f_tag) &&
                                arm9_try_coalesce_thumb_slot_scan(t_br, t_pc, t_insn, f_page, &t_ic)) {
                                /* Coalesced 112-slot scan */
                            } else if (t_offs >= -64) {
                                ARM9_CHECK_IDLE_SPIN_EX(t_pc, t_cpsr, t_ic = 0; t_force_exit = 1);
                            }
                        }
                        break;
                    }
                    case 0xe8: case 0xe9: case 0xea: case 0xeb: case 0xec: case 0xed: case 0xee: case 0xef: /* BLX low half */
                    {
                        UINT32 t_a = (*t_lr_p + ((t_insn & 0x7FFu) << 1)) & 0xFFFFFFFCu;
                        *t_lr_p = (t_pc + 2u) | 1u;
                        t_pc = t_a;
                        t_cpsr &= ~T_MASK;
                        t_ic -= 3;
                        t_force_exit = 1;
                        break;
                    }
                    case 0xf0: case 0xf1: case 0xf2: case 0xf3: case 0xf4: case 0xf5: case 0xf6: case 0xf7: /* BL/BLX high half */
                    {
                        INT32 t_hi_off = ((INT32)(t_insn & 0x7FFu) << 21) >> 9;
                        UINT32 t_nx = t_pc + 2u;
                        if (ARM7_LIKELY(t_ic > 4 && (t_nx >> 12) == f_tag && f_page != NULL)) {
                            UINT32 t_i2 = arm9_ppc_ld16(f_page, t_nx & 0x0FFEu);
                            if (ARM7_LIKELY((t_i2 & 0xF800u) == 0xF800u)) {
                                /* Fused 32-bit Thumb BL */
                                UINT32 t_tgt = t_pc + 4u + (UINT32)t_hi_off + ((t_i2 & 0x7FFu) << 1);
                                *t_lr_p = (t_pc + 4u) | 1u;
                                t_pc = t_tgt;
                                t_ic -= 8;
                                break;
                            } else if ((t_i2 & 0xF800u) == 0xE800u) {
                                /* Fused 32-bit Thumb->ARM BLX */
                                UINT32 t_tgt = (t_pc + 4u + (UINT32)t_hi_off + ((t_i2 & 0x7FFu) << 1)) & 0xFFFFFFFCu;
                                *t_lr_p = (t_pc + 4u) | 1u;
                                t_pc = t_tgt;
                                t_cpsr &= ~T_MASK;
                                t_ic -= 7;
                                t_force_exit = 1;
                                break;
                            }
                        }
                        *t_lr_p = t_pc + 4u + (UINT32)t_hi_off;
                        t_pc = t_nx;
                        t_ic -= 4;
                        break;
                    }
                    case 0xf8: case 0xf9: case 0xfa: case 0xfb: case 0xfc: case 0xfd: case 0xfe: case 0xff: /* BL low half */
                    {
                        UINT32 t_a = *t_lr_p + ((t_insn & 0x7FFu) << 1);
                        *t_lr_p = (t_pc + 2u) | 1u;
                        t_pc = t_a;
                        t_ic -= 4;
                        break;
                    }
                    default:
                        t_pc += 2u; t_ic -= 5;
                        break;
                }
            } while (t_ic > 0 && !end_run && !t_force_exit);

#undef T_ADD_FLAGS
#undef T_SUB_FLAGS
#undef T_POST_SLOW
#undef T_READ32
#undef T_READ16
#undef T_READ8
#undef T_WRITE32
#undef T_WRITE16
#undef T_WRITE8

            R15 = t_pc;
            SET_CPSR(t_cpsr);
            ARM7_ICOUNT = t_ic;
            ARM7_CHECKIRQ;
            continue;
#else
            UINT32 readword;
            UINT32 addr;
            UINT32 rm, rn, rs, rd, op2, imm, rrs, rrd;
            INT32 offs;

            pc = R15;
            insn = cpu_readop16(pc & (~1));
            ARM7_ICOUNT -= (3 - thumbCycles[insn >> 8]);
            switch ((insn & THUMB_INSN_TYPE) >> THUMB_INSN_TYPE_SHIFT)
            {
                case 0x0: /* Logical shifting */
                    if (insn & THUMB_SHIFT_R) /* Shift right */
                    {
                        rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                        rrs = GET_REGISTER(rs);
                        offs = (insn & THUMB_SHIFT_AMT) >> THUMB_SHIFT_AMT_SHIFT;
                        UINT32 cpsr = GET_CPSR & ~(N_MASK | Z_MASK | C_MASK);
                        UINT32 res;
                        if (offs != 0)
                        {
                            res = rrs >> offs;
                            if (rrs & (1u << (offs - 1))) cpsr |= C_MASK;
                        }
                        else
                        {
                            res = 0u;
                            if (rrs & 0x80000000u) cpsr |= C_MASK;
                        }
                        SET_REGISTER(rd, res);
                        SET_CPSR(cpsr | HandleALUNZFlags(res));
                        R15 += 2;
                    }
                    else /* Shift left */
                    {
                        rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                        rrs = GET_REGISTER(rs);
                        offs = (insn & THUMB_SHIFT_AMT) >> THUMB_SHIFT_AMT_SHIFT;
                        UINT32 cpsr = GET_CPSR & ~(N_MASK | Z_MASK);
                        UINT32 res;
                        if (offs != 0)
                        {
                            res = rrs << offs;
                            cpsr = (cpsr & ~C_MASK) | ((rrs & (1u << (32 - offs))) ? C_MASK : 0u);
                        }
                        else
                        {
                            res = rrs;
                        }
                        SET_REGISTER(rd, res);
                        SET_CPSR(cpsr | HandleALUNZFlags(res));
                        R15 += 2;
                    }
                    break;
                case 0x1: /* Arithmetic */
                    if (insn & THUMB_INSN_ADDSUB)
                    {
                        switch ((insn & THUMB_ADDSUB_TYPE) >> THUMB_ADDSUB_TYPE_SHIFT)
                        {
                            case 0x0: /* ADD Rd, Rs, Rn */
                                rn = GET_REGISTER((insn & THUMB_ADDSUB_RNIMM) >> THUMB_ADDSUB_RNIMM_SHIFT);
                                rs = GET_REGISTER((insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT);
                                rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                { UINT32 res = rs + rn; SET_REGISTER(rd, res); HandleThumbALUAddFlags(res, rs, rn); }
                                break;
                            case 0x1: /* SUB Rd, Rs, Rn */
                                rn = GET_REGISTER((insn & THUMB_ADDSUB_RNIMM) >> THUMB_ADDSUB_RNIMM_SHIFT);
                                rs = GET_REGISTER((insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT);
                                rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                { UINT32 res = rs - rn; SET_REGISTER(rd, res); HandleThumbALUSubFlags(res, rs, rn); }
                                break;
                            case 0x2: /* ADD Rd, Rs, #imm */
                                imm = (insn & THUMB_ADDSUB_RNIMM) >> THUMB_ADDSUB_RNIMM_SHIFT;
                                rs = GET_REGISTER((insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT);
                                rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                { UINT32 res = rs + imm; SET_REGISTER(rd, res); HandleThumbALUAddFlags(res, rs, imm); }
                                break;
                            case 0x3: /* SUB Rd, Rs, #imm */
                                imm = (insn & THUMB_ADDSUB_RNIMM) >> THUMB_ADDSUB_RNIMM_SHIFT;
                                rs = GET_REGISTER((insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT);
                                rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                { UINT32 res = rs - imm; SET_REGISTER(rd, res); HandleThumbALUSubFlags(res, rs, imm); }
                                break;
                            default:
                                fatalerror("%08x: G1 Undefined Thumb instruction: %04x\n", pc, insn);
                                R15 += 2;
                                break;
                        }
                    }
                    else
                    {
                        /* ASR.. */
                        rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                        rrs = GET_REGISTER(rs);
                        offs = (insn & THUMB_SHIFT_AMT) >> THUMB_SHIFT_AMT_SHIFT;
                        UINT32 cpsr = GET_CPSR & ~(N_MASK | Z_MASK | C_MASK);
                        UINT32 res;
                        if (offs == 0)
                        {
                            if (rrs >> 31) { cpsr |= C_MASK; res = 0xFFFFFFFFu; }
                            else { res = 0u; }
                        }
                        else
                        {
                            if ((rrs >> (offs - 1)) & 1u) cpsr |= C_MASK;
                            res = (UINT32)((INT32)rrs >> offs);
                        }
                        SET_REGISTER(rd, res);
                        SET_CPSR(cpsr | HandleALUNZFlags(res));
                        R15 += 2;
                    }
                    break;
                case 0x2: /* CMP / MOV */
                    if (insn & THUMB_INSN_CMP)
                    {
                        rn = GET_REGISTER((insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT);
                        op2 = insn & THUMB_INSN_IMM;
                        rd = rn - op2;
                        HandleThumbALUSubFlags(rd, rn, op2);
                    }
                    else
                    {
                        rd = (insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT;
                        op2 = (insn & THUMB_INSN_IMM);
                        SET_REGISTER(rd, op2);
                        SET_CPSR((GET_CPSR & ~(Z_MASK | N_MASK)) | HandleALUNZFlags(op2));
                        R15 += 2;
                    }
                    break;
                case 0x3: /* ADD/SUB immediate */
                    if (insn & THUMB_INSN_SUB) /* SUB Rd, #Offset8 */
                    {
                        rn = GET_REGISTER((insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT);
                        op2 = insn & THUMB_INSN_IMM;
                        //mame_printf_debug("%08x:  Thumb instruction: SUB R%d, %02x\n", pc, (insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT, op2);
                        rd = rn - op2;
                        SET_REGISTER((insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT, rd);
                        HandleThumbALUSubFlags(rd, rn, op2);
                    }
                    else /* ADD Rd, #Offset8 */
                    {
                        rn = GET_REGISTER((insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT);
                        op2 = insn & THUMB_INSN_IMM;
                        rd = rn + op2;
                        //mame_printf_debug("%08x:  Thumb instruction: ADD R%d, %02x\n", pc, (insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT, op2);
                        SET_REGISTER((insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT, rd);
                        HandleThumbALUAddFlags(rd, rn, op2);
                    }
                    break;
                case 0x4: /* Rd & Rm instructions */
                    switch ((insn & THUMB_GROUP4_TYPE) >> THUMB_GROUP4_TYPE_SHIFT)
                    {
                        case 0x0:
                            switch ((insn & THUMB_ALUOP_TYPE) >> THUMB_ALUOP_TYPE_SHIFT)
                            {
                                case 0x0: /* AND Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    op2 = GET_REGISTER(rd) & GET_REGISTER(rs);
                                    SET_REGISTER(rd, op2);
                                    SET_CPSR((GET_CPSR & ~(Z_MASK | N_MASK)) | HandleALUNZFlags(op2));
                                    R15 += 2;
                                    break;
                                case 0x1: /* EOR Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    op2 = GET_REGISTER(rd) ^ GET_REGISTER(rs);
                                    SET_REGISTER(rd, op2);
                                    SET_CPSR((GET_CPSR & ~(Z_MASK | N_MASK)) | HandleALUNZFlags(op2));
                                    R15 += 2;
                                    break;
                                case 0x2: /* LSL Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    rrd = GET_REGISTER(rd);
                                    offs = GET_REGISTER(rs) & 0x000000ff;
                                    if (offs > 0)
                                    {
                                        if (offs < 32)
                                        {
                                            SET_REGISTER(rd, rrd << offs);
                                            if (rrd & (1 << (31 - (offs - 1))))
                                            {
                                                SET_CPSR(GET_CPSR | C_MASK);
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~C_MASK);
                                            }
                                        }
                                        else if (offs == 32)
                                        {
                                            SET_REGISTER(rd, 0);
                                            if (rrd & 1)
                                            {
                                                SET_CPSR(GET_CPSR | C_MASK);
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~C_MASK);
                                            }
                                        }
                                        else
                                        {
                                            SET_REGISTER(rd, 0);
                                            SET_CPSR(GET_CPSR & ~C_MASK);
                                        }
                                    }
                                    SET_CPSR(GET_CPSR & ~(Z_MASK | N_MASK));
                                    SET_CPSR(GET_CPSR | HandleALUNZFlags(GET_REGISTER(rd)));
                                    R15 += 2;
                                    break;
                                case 0x3: /* LSR Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    rrd = GET_REGISTER(rd);
                                    offs = GET_REGISTER(rs) & 0x000000ff;
                                    if (offs >  0)
                                    {
                                        if (offs < 32)
                                        {
                                            SET_REGISTER(rd, rrd >> offs);
                                            if (rrd & (1 << (offs - 1)))
                                            {
                                                SET_CPSR(GET_CPSR | C_MASK);
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~C_MASK);
                                            }
                                        }
                                        else if (offs == 32)
                                        {
                                            SET_REGISTER(rd, 0);
                                            if (rrd & 0x80000000)
                                            {
                                                SET_CPSR(GET_CPSR | C_MASK);
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~C_MASK);
                                            }
                                        }
                                        else
                                        {
                                            SET_REGISTER(rd, 0);
                                            SET_CPSR(GET_CPSR & ~C_MASK);
                                        }
                                    }
                                    SET_CPSR(GET_CPSR & ~(Z_MASK | N_MASK));
                                    SET_CPSR(GET_CPSR | HandleALUNZFlags(GET_REGISTER(rd)));
                                    R15 += 2;
                                    break;
                                case 0x4: /* ASR Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    rrs = GET_REGISTER(rs)&0xff;
                                    rrd = GET_REGISTER(rd);
                                    if (rrs != 0)
                                    {
                                        if (rrs >= 32)
                                        {
                                            if (rrd >> 31)
                                            {
                                                SET_CPSR(GET_CPSR | C_MASK);
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~C_MASK);
                                            }
                                            SET_REGISTER(rd, (GET_REGISTER(rd) & 0x80000000) ? 0xFFFFFFFF : 0x00000000);
                                        }
                                        else
                                        {
                                            if ((rrd >> (rrs-1)) & 1)
                                            {
                                                SET_CPSR(GET_CPSR | C_MASK);
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~C_MASK);
                                            }
                                            SET_REGISTER(rd, (rrd & 0x80000000)
                                                         ? ((0xFFFFFFFF << (32 - rrs)) | (rrd >> rrs))
                                                         : (rrd >> rrs));
                                        }
                                    }
                                    SET_CPSR(GET_CPSR & ~(N_MASK | Z_MASK));
                                    SET_CPSR(GET_CPSR | HandleALUNZFlags(GET_REGISTER(rd)));
                                    R15 += 2;
                                    break;
                                case 0x5: /* ADC Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    op2=(GET_CPSR & C_MASK) ? 1 : 0;
                                    rn=GET_REGISTER(rd) + GET_REGISTER(rs) + op2;
                                    HandleThumbALUAddFlags(rn, GET_REGISTER(rd), (GET_REGISTER(rs))); // ?
                                    SET_REGISTER(rd, rn);
                                    break;
                                case 0x6: /* SBC Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    op2=(GET_CPSR & C_MASK) ? 0 : 1;
                                    rn=GET_REGISTER(rd) - GET_REGISTER(rs) - op2;
                                    HandleThumbALUSubFlags(rn, GET_REGISTER(rd), (GET_REGISTER(rs))); //?
                                    SET_REGISTER(rd, rn);
                                    break;
                                case 0x7: /* ROR Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    rrd = GET_REGISTER(rd);
                                    imm = GET_REGISTER(rs) & 0x0000001f;
                                    SET_REGISTER(rd, (rrd >> imm) | (rrd << (32 - imm)));
                                    if (rrd & (1 << (imm - 1)))
                                    {
                                        SET_CPSR(GET_CPSR | C_MASK);
                                    }
                                    else
                                    {
                                        SET_CPSR(GET_CPSR & ~C_MASK);
                                    }
                                    SET_CPSR(GET_CPSR & ~(Z_MASK | N_MASK));
                                    SET_CPSR(GET_CPSR | HandleALUNZFlags(GET_REGISTER(rd)));
                                    R15 += 2;
                                    break;
                                case 0x8: /* TST Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    op2 = GET_REGISTER(rd) & GET_REGISTER(rs);
                                    SET_CPSR((GET_CPSR & ~(Z_MASK | N_MASK)) | HandleALUNZFlags(op2));
                                    R15 += 2;
                                    break;
                                case 0x9: /* NEG Rd, Rs - todo: check me */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    rrs = GET_REGISTER(rs);
                                    rn = 0 - rrs;
                                    SET_REGISTER(rd, rn);
                                    HandleThumbALUSubFlags(rn, 0, rrs);
                                    break;
                                case 0xa: /* CMP Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    rrd = GET_REGISTER(rd);
                                    rrs = GET_REGISTER(rs);
                                    HandleThumbALUSubFlags(rrd - rrs, rrd, rrs);
                                    break;
                                case 0xb: /* CMN Rd, Rs - check flags, add dasm */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    rrd = GET_REGISTER(rd);
                                    rrs = GET_REGISTER(rs);
                                    HandleThumbALUAddFlags(rrd + rrs, rrd, rrs);
                                    break;
                                case 0xc: /* ORR Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    op2 = GET_REGISTER(rd) | GET_REGISTER(rs);
                                    SET_REGISTER(rd, op2);
                                    SET_CPSR((GET_CPSR & ~(Z_MASK | N_MASK)) | HandleALUNZFlags(op2));
                                    R15 += 2;
                                    break;
                                case 0xd: /* MUL Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    rn = GET_REGISTER(rd) * GET_REGISTER(rs);
                                    SET_REGISTER(rd, rn);
                                    SET_CPSR((GET_CPSR & ~(Z_MASK | N_MASK)) | HandleALUNZFlags(rn));
                                    R15 += 2;
                                    break;
                                case 0xe: /* BIC Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    op2 = GET_REGISTER(rd) & (~GET_REGISTER(rs));
                                    SET_REGISTER(rd, op2);
                                    SET_CPSR((GET_CPSR & ~(Z_MASK | N_MASK)) | HandleALUNZFlags(op2));
                                    R15 += 2;
                                    break;
                                case 0xf: /* MVN Rd, Rs */
                                    rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                                    rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                                    op2 = ~GET_REGISTER(rs);
                                    SET_REGISTER(rd, op2);
                                    SET_CPSR((GET_CPSR & ~(Z_MASK | N_MASK)) | HandleALUNZFlags(op2));
                                    R15 += 2;
                                    break;
                                default:
                                    fatalerror("%08x: G4-0 Undefined Thumb instruction: %04x %x\n", pc, insn, (insn & THUMB_ALUOP_TYPE) >> THUMB_ALUOP_TYPE_SHIFT);
                                    R15 += 2;
                                    break;
                            }
                            break;
                        case 0x1:
                            switch ((insn & THUMB_HIREG_OP) >> THUMB_HIREG_OP_SHIFT)
                            {
                                case 0x0: /* ADD Rd, Rs */
                                    rs = (insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT;
                                    rd = insn & THUMB_HIREG_RD;
                                    switch ((insn & THUMB_HIREG_H) >> THUMB_HIREG_H_SHIFT)
                                    {
                                        case 0x1: /* ADD Rd, HRs */
                                            SET_REGISTER(rd, GET_REGISTER(rd) + GET_REGISTER(rs+8));
                                            // emulate the effects of pre-fetch
                                            if (rs == 7)
                                            {
                                                SET_REGISTER(rd, GET_REGISTER(rd) + 4);
                                            }
                                            break;
                                        case 0x2: /* ADD HRd, Rs */
                                            SET_REGISTER(rd+8, GET_REGISTER(rd+8) + GET_REGISTER(rs));
                                            if (rd == 7)
                                            {
                                                R15 += 2;
                                            //    change_pc(R15);
                                            }
                                            break;
                                        case 0x3: /* Add HRd, HRs */
                                            SET_REGISTER(rd+8, GET_REGISTER(rd+8) + GET_REGISTER(rs+8));
                                            // emulate the effects of pre-fetch
                                            if (rs == 7)
                                            {
                                                SET_REGISTER(rd+8, GET_REGISTER(rd+8) + 4);
                                            }
                                            if (rd == 7)
                                            {
                                                R15 += 2;
                                            //    change_pc(R15);
                                            }
                                            break;
                                        default:
                                            fatalerror("%08x: G4-1-0 Undefined Thumb instruction: %04x %x\n", pc, insn, (insn & THUMB_HIREG_H) >> THUMB_HIREG_H_SHIFT);
                                            break;
                                    }
                                    R15 += 2;
                                    break;
                                case 0x1: /* CMP */
                                    switch ((insn & THUMB_HIREG_H) >> THUMB_HIREG_H_SHIFT)
                                    {
                                        case 0x0: /* CMP Rd, Rs */
                                            rs = GET_REGISTER(((insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT));
                                            rd = GET_REGISTER(insn & THUMB_HIREG_RD);
                                            rn = rd - rs;
                                            HandleThumbALUSubFlags(rn, rd, rs);
                                            break;
                                        case 0x1: /* CMP Rd, Hs */
                                            rs = GET_REGISTER(((insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT) + 8);
                                            rd = GET_REGISTER(insn & THUMB_HIREG_RD);
                                            rn = rd - rs;
                                            HandleThumbALUSubFlags(rn, rd, rs);
                                            break;
                                        case 0x2: /* CMP Hd, Rs */
                                            rs = GET_REGISTER(((insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT));
                                            rd = GET_REGISTER((insn & THUMB_HIREG_RD) + 8);
                                            rn = rd - rs;
                                            HandleThumbALUSubFlags(rn, rd, rs);
                                            break;
                                        case 0x3: /* CMP Hd, Hs */
                                            rs = GET_REGISTER(((insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT) + 8);
                                            rd = GET_REGISTER((insn & THUMB_HIREG_RD) + 8);
                                            rn = rd - rs;
                                            HandleThumbALUSubFlags(rn, rd, rs);
                                            break;
                                        default:
                                            fatalerror("%08x: G4-1 Undefined Thumb instruction: %04x %x\n", pc, insn, (insn & THUMB_HIREG_H) >> THUMB_HIREG_H_SHIFT);
                                            R15 += 2;
                                            break;
                                    }
                                    break;
                                case 0x2: /* MOV */
                                    switch ((insn & THUMB_HIREG_H) >> THUMB_HIREG_H_SHIFT)
                                    {
                                        case 0x1:       // MOV Rd, Hs
                                            rs = (insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT;
                                            rd = insn & THUMB_HIREG_RD;
                                            if (rs == 7)
                                            {
                                                SET_REGISTER(rd, GET_REGISTER(rs + 8) + 4);
                                            }
                                            else
                                            {
                                                SET_REGISTER(rd, GET_REGISTER(rs + 8));
                                            }
                                            R15 += 2;
                                            break;
                                        case 0x2:       // MOV Hd, Rs
                                            rs = (insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT;
                                            rd = insn & THUMB_HIREG_RD;
                                            SET_REGISTER(rd + 8, GET_REGISTER(rs));
                                            if (rd != 7)
                                            {
                                                R15 += 2;
                                            }
                                            else
                                            {
                                                R15 &= ~1;
                                           //     change_pc(R15);
                                            }
                                            break;
                                        case 0x3:       // MOV Hd, Hs
                                            rs = (insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT;
                                            rd = insn & THUMB_HIREG_RD;
                                            if (rs == 7)
                                            {
                                                SET_REGISTER(rd + 8, GET_REGISTER(rs+8)+4);
                                            }
                                            else
                                            {
                                                SET_REGISTER(rd + 8, GET_REGISTER(rs+8));
                                            }
                                            if (rd != 7)
                                            {
                                                R15 += 2;
                                            }
                                            if (rd == 7)
                                            {
                                                R15 &= ~1;
                                           //     change_pc(R15);
                                            }
                                            break;
                                        default:
                                            fatalerror("%08x: G4-2 Undefined Thumb instruction: %04x (%x)\n", pc, insn, (insn & THUMB_HIREG_H) >> THUMB_HIREG_H_SHIFT);
                                            R15 += 2;
                                            break;
                                    }
                                    break;
                                case 0x3:
                                    switch ((insn & THUMB_HIREG_H) >> THUMB_HIREG_H_SHIFT)
                                    {
                                        case 0x0: /* BX Rs */
                                            rd = (insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT;
                                            addr = GET_REGISTER(rd);
                                            if (addr & 1)
                                            {
                                                addr &= ~1;
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~T_MASK);
                                                if (addr & 2)
                                                {
                                                    addr += 2;
                                                }
                                            }
                                            R15 = addr;
                                            break;
                                        case 0x1: /* BX Hs */
                                            addr = GET_REGISTER(((insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT) + 8);
                                            if ((((insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT) + 8) == 15)
                                            {
                                                addr += 2;
                                            }
                                            if (addr & 1)
                                            {
                                                addr &= ~1;
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~T_MASK);
                                                if (addr & 2)
                                                {
                                                    addr += 2;
                                                }
                                            }
                                            R15 = addr;
                                            break;
                                        case 0x2: /* BLX Rs (ARMv5T) */
                                            rd = (insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT;
                                            addr = GET_REGISTER(rd);
                                            SET_REGISTER(14, (R15 + 2) | 1);
                                            if (addr & 1)
                                            {
                                                addr &= ~1;
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~T_MASK);
                                                if (addr & 2)
                                                {
                                                    addr += 2;
                                                }
                                            }
                                            R15 = addr;
                                            break;
                                        case 0x3: /* BLX Hs (ARMv5T) */
                                            addr = GET_REGISTER(((insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT) + 8);
                                            if ((((insn & THUMB_HIREG_RS) >> THUMB_HIREG_RS_SHIFT) + 8) == 15)
                                            {
                                                addr += 2;
                                            }
                                            SET_REGISTER(14, (R15 + 2) | 1);
                                            if (addr & 1)
                                            {
                                                addr &= ~1;
                                            }
                                            else
                                            {
                                                SET_CPSR(GET_CPSR & ~T_MASK);
                                                if (addr & 2)
                                                {
                                                    addr += 2;
                                                }
                                            }
                                            R15 = addr;
                                            break;
                                        default:
                                            fatalerror("%08x: G4-3 Undefined Thumb instruction: %04x\n", pc, insn);
                                            R15 += 2;
                                            break;
                                    }
                                    break;
                                default:
                                    fatalerror("%08x: G4-x Undefined Thumb instruction: %04x\n", pc, insn);
                                    R15 += 2;
                                    break;
                            }
                            break;
                        case 0x2:
                        case 0x3:
                            readword = READ32((R15 & ~2) + 4 + ((insn & THUMB_INSN_IMM) << 2));
                            SET_REGISTER((insn & THUMB_INSN_IMM_RD) >> THUMB_INSN_IMM_RD_SHIFT, readword);
                            R15 += 2;
                            break;
                        default:
                            fatalerror("%08x: G4-y Undefined Thumb instruction: %04x\n", pc, insn);
                            R15 += 2;
                            break;
                    }
                    break;
                case 0x5: /* LDR* STR* */
                    switch ((insn & THUMB_GROUP5_TYPE) >> THUMB_GROUP5_TYPE_SHIFT)
                    {
                        case 0x0: /* STR Rd, [Rn, Rm] */
                            rm = (insn & THUMB_GROUP5_RM) >> THUMB_GROUP5_RM_SHIFT;
                            rn = (insn & THUMB_GROUP5_RN) >> THUMB_GROUP5_RN_SHIFT;
                            rd = (insn & THUMB_GROUP5_RD) >> THUMB_GROUP5_RD_SHIFT;
                            addr = GET_REGISTER(rn) + GET_REGISTER(rm);
                            WRITE32(addr, GET_REGISTER(rd));
                            R15 += 2;
                            break;
                        case 0x1: /* STRH Rd, [Rn, Rm] */
                            rm = (insn & THUMB_GROUP5_RM) >> THUMB_GROUP5_RM_SHIFT;
                            rn = (insn & THUMB_GROUP5_RN) >> THUMB_GROUP5_RN_SHIFT;
                            rd = (insn & THUMB_GROUP5_RD) >> THUMB_GROUP5_RD_SHIFT;
                            addr = GET_REGISTER(rn) + GET_REGISTER(rm);
                            WRITE16(addr, GET_REGISTER(rd));
                            R15 += 2;
                            break;
                        case 0x2: /* STRB Rd, [Rn, Rm] */
                            rm = (insn & THUMB_GROUP5_RM) >> THUMB_GROUP5_RM_SHIFT;
                            rn = (insn & THUMB_GROUP5_RN) >> THUMB_GROUP5_RN_SHIFT;
                            rd = (insn & THUMB_GROUP5_RD) >> THUMB_GROUP5_RD_SHIFT;
                            addr = GET_REGISTER(rn) + GET_REGISTER(rm);
                            WRITE8(addr, GET_REGISTER(rd));
                            R15 += 2;
                            break;
                        case 0x3: /* LDSB Rd, [Rn, Rm] todo, add dasm */
                            rm = (insn & THUMB_GROUP5_RM) >> THUMB_GROUP5_RM_SHIFT;
                            rn = (insn & THUMB_GROUP5_RN) >> THUMB_GROUP5_RN_SHIFT;
                            rd = (insn & THUMB_GROUP5_RD) >> THUMB_GROUP5_RD_SHIFT;
                            addr = GET_REGISTER(rn) + GET_REGISTER(rm);
                            op2 = READ8(addr);
                            if (op2 & 0x00000080)
                            {
                                op2 |= 0xffffff00;
                            }
                            SET_REGISTER(rd, op2);
                            R15 += 2;
                            break;
                        case 0x4: /* LDR Rd, [Rn, Rm] */
                            rm = (insn & THUMB_GROUP5_RM) >> THUMB_GROUP5_RM_SHIFT;
                            rn = (insn & THUMB_GROUP5_RN) >> THUMB_GROUP5_RN_SHIFT;
                            rd = (insn & THUMB_GROUP5_RD) >> THUMB_GROUP5_RD_SHIFT;
                            addr = GET_REGISTER(rn) + GET_REGISTER(rm);
                            op2 = READ32(addr);
                            SET_REGISTER(rd, op2);
                            R15 += 2;
                            break;
                        case 0x5: /* LDRH Rd, [Rn, Rm] */
                            rm = (insn & THUMB_GROUP5_RM) >> THUMB_GROUP5_RM_SHIFT;
                            rn = (insn & THUMB_GROUP5_RN) >> THUMB_GROUP5_RN_SHIFT;
                            rd = (insn & THUMB_GROUP5_RD) >> THUMB_GROUP5_RD_SHIFT;
                            addr = GET_REGISTER(rn) + GET_REGISTER(rm);
                            op2 = READ16(addr);
                            SET_REGISTER(rd, op2);
                            R15 += 2;
                            break;
                        case 0x6: /* LDRB Rd, [Rn, Rm] */
                            rm = (insn & THUMB_GROUP5_RM) >> THUMB_GROUP5_RM_SHIFT;
                            rn = (insn & THUMB_GROUP5_RN) >> THUMB_GROUP5_RN_SHIFT;
                            rd = (insn & THUMB_GROUP5_RD) >> THUMB_GROUP5_RD_SHIFT;
                            addr = GET_REGISTER(rn) + GET_REGISTER(rm);
                            op2 = READ8(addr);
                            SET_REGISTER(rd, op2);
                            R15 += 2;
                            break;
                        case 0x7: /* LDSH Rd, [Rn, Rm] */
                            rm = (insn & THUMB_GROUP5_RM) >> THUMB_GROUP5_RM_SHIFT;
                            rn = (insn & THUMB_GROUP5_RN) >> THUMB_GROUP5_RN_SHIFT;
                            rd = (insn & THUMB_GROUP5_RD) >> THUMB_GROUP5_RD_SHIFT;
                            addr = GET_REGISTER(rn) + GET_REGISTER(rm);
#if defined(ARM9_MODE) && ARM9_MODE
                            op2 = (UINT32)(INT32)(INT16)(UINT16)READ16(addr & ~1);
#else
                            op2 = READ16(addr);
                            if (op2 & 0x00008000)
                            {
                                op2 |= 0xffff0000;
                            }
#endif
                            SET_REGISTER(rd, op2);
                            R15 += 2;
                            break;
                        default:
                            fatalerror("%08x: G5 Undefined Thumb instruction: %04x\n", pc, insn);
                            R15 += 2;
                            break;
                    }
                    break;
                case 0x6: /* Word Store w/ Immediate Offset */
                    if (insn & THUMB_LSOP_L) /* Load */
                    {
                        rn = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = insn & THUMB_ADDSUB_RD;
                        offs = ((insn & THUMB_LSOP_OFFS) >> THUMB_LSOP_OFFS_SHIFT) << 2;
                        SET_REGISTER(rd, READ32(GET_REGISTER(rn) + offs)); // fix
                        R15 += 2;
                    }
                    else /* Store */
                    {
                        rn = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = insn & THUMB_ADDSUB_RD;
                        offs = ((insn & THUMB_LSOP_OFFS) >> THUMB_LSOP_OFFS_SHIFT) << 2;
                        WRITE32(GET_REGISTER(rn) + offs, GET_REGISTER(rd));
                        R15 += 2;
                    }
                    break;
                case 0x7: /* Byte Store w/ Immeidate Offset */
                    if (insn & THUMB_LSOP_L) /* Load */
                    {
                        rn = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = insn & THUMB_ADDSUB_RD;
                        offs = (insn & THUMB_LSOP_OFFS) >> THUMB_LSOP_OFFS_SHIFT;
                        SET_REGISTER(rd, READ8(GET_REGISTER(rn) + offs));
                        R15 += 2;
                    }
                    else /* Store */
                    {
                        rn = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = insn & THUMB_ADDSUB_RD;
                        offs = (insn & THUMB_LSOP_OFFS) >> THUMB_LSOP_OFFS_SHIFT;
                        WRITE8(GET_REGISTER(rn) + offs, GET_REGISTER(rd));
                        R15 += 2;
                    }
                    break;
                case 0x8: /* Load/Store Halfword */
                    if (insn & THUMB_HALFOP_L) /* Load */
                    {
                        imm = (insn & THUMB_HALFOP_OFFS) >> THUMB_HALFOP_OFFS_SHIFT;
                        rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                        SET_REGISTER(rd, READ16(GET_REGISTER(rs) + (imm << 1)));
                        R15 += 2;
                    }
                    else /* Store */
                    {
                        imm = (insn & THUMB_HALFOP_OFFS) >> THUMB_HALFOP_OFFS_SHIFT;
                        rs = (insn & THUMB_ADDSUB_RS) >> THUMB_ADDSUB_RS_SHIFT;
                        rd = (insn & THUMB_ADDSUB_RD) >> THUMB_ADDSUB_RD_SHIFT;
                        WRITE16(GET_REGISTER(rs) + (imm << 1), GET_REGISTER(rd));
                        R15 += 2;
                    }
                    break;
                case 0x9: /* Stack-Relative Load/Store */
                    if (insn & THUMB_STACKOP_L)
                    {
                        rd = (insn & THUMB_STACKOP_RD) >> THUMB_STACKOP_RD_SHIFT;
                        offs = (UINT8)(insn & THUMB_INSN_IMM);
                        readword = READ32(GET_REGISTER(13) + ((UINT32)offs << 2));
                        SET_REGISTER(rd, readword);
                        R15 += 2;
                    }
                    else
                    {
                        rd = (insn & THUMB_STACKOP_RD) >> THUMB_STACKOP_RD_SHIFT;
                        offs = (UINT8)(insn & THUMB_INSN_IMM);
                        WRITE32(GET_REGISTER(13) + ((UINT32)offs << 2), GET_REGISTER(rd));
                        R15 += 2;
                    }
                    break;
                case 0xa: /* Get relative address */
                    if (insn & THUMB_RELADDR_SP) /* ADD Rd, SP, #nn */
                    {
                        rd = (insn & THUMB_RELADDR_RD) >> THUMB_RELADDR_RD_SHIFT;
                        offs = (UINT8)(insn & THUMB_INSN_IMM) << 2;
                        SET_REGISTER(rd, GET_REGISTER(13) + offs);
                        R15 += 2;
                    }
                    else /* ADD Rd, PC, #nn */
                    {
                        rd = (insn & THUMB_RELADDR_RD) >> THUMB_RELADDR_RD_SHIFT;
                        offs = (UINT8)(insn & THUMB_INSN_IMM) << 2;
                        SET_REGISTER(rd, ((R15 + 4) & ~2) + offs);
                        R15 += 2;
                    }
                    break;
                case 0xb: /* Stack-Related Opcodes */
                    switch ((insn & THUMB_STACKOP_TYPE) >> THUMB_STACKOP_TYPE_SHIFT)
                    {
                        case 0x0: /* ADD SP, #imm */
                            addr = (insn & THUMB_INSN_IMM);
                            addr &= ~THUMB_INSN_IMM_S;
                            SET_REGISTER(13, GET_REGISTER(13) + ((insn & THUMB_INSN_IMM_S) ? -(addr << 2) : (addr << 2)));
                            R15 += 2;
                            break;
                        case 0x4: /* PUSH {Rlist} */
                            {
                                UINT32 sp = GET_REGISTER(13);
                                for (offs = 7; offs >= 0; offs--)
                                {
                                    if (insn & (1 << offs))
                                    {
                                        sp -= 4;
                                        WRITE32(sp, ARM7REG(offs));
                                    }
                                }
                                SET_REGISTER(13, sp);
                            }
                            R15 += 2;
                            break;
                        case 0x5: /* PUSH {Rlist}{LR} */
                            {
                                UINT32 sp = GET_REGISTER(13) - 4;
                                WRITE32(sp, GET_REGISTER(14));
                                for (offs = 7; offs >= 0; offs--)
                                {
                                    if (insn & (1 << offs))
                                    {
                                        sp -= 4;
                                        WRITE32(sp, ARM7REG(offs));
                                    }
                                }
                                SET_REGISTER(13, sp);
                            }
                            R15 += 2;
                            break;
                        case 0xc: /* POP {Rlist} */
                            {
                                UINT32 sp = GET_REGISTER(13);
                                for (offs = 0; offs < 8; offs++)
                                {
                                    if (insn & (1 << offs))
                                    {
                                        ARM7REG(offs) = READ32(sp);
                                        sp += 4;
                                    }
                                }
                                SET_REGISTER(13, sp);
                            }
                            R15 += 2;
                            break;
                        case 0xd: /* POP {Rlist}{PC} */
                            {
                                UINT32 sp = GET_REGISTER(13);
                                for (offs = 0; offs < 8; offs++)
                                {
                                    if (insn & (1 << offs))
                                    {
                                        ARM7REG(offs) = READ32(sp);
                                        sp += 4;
                                    }
                                }
                                UINT32 val = READ32(sp);
                                SET_REGISTER(13, sp + 4);
                                R15 = val & ~1;
#if defined(ARM9_MODE) && ARM9_MODE
                                /* ARMv5TE interworking: switch to ARM if bit 0 clear */
                                if (!(val & 1))
                                    SET_CPSR(GET_CPSR & ~T_MASK);
#endif
                            }
                            break;
                        default:
                            fatalerror("%08x: Gb Undefined Thumb instruction: %04x\n", pc, insn);
                            R15 += 2;
                            break;
                    }
                    break;
                case 0xc: /* Multiple Load/Store */
                    {
                        UINT32 ld_st_address;

                        rd = (insn & THUMB_MULTLS_BASE) >> THUMB_MULTLS_BASE_SHIFT;
                        ld_st_address = GET_REGISTER(rd) & 0xfffffffc;

                        if (insn & THUMB_MULTLS) /* Load */
                        {
                            int rd_in_list;

                            rd_in_list = insn & (1 << rd);
                            for (offs = 0; offs < 8; offs++)
                            {
                                if (insn & (1 << offs))
                                {
                                    SET_REGISTER(offs, READ32(ld_st_address));
                                    ld_st_address += 4;
                                }
                            }
                            if (!rd_in_list)
                                SET_REGISTER(rd, ld_st_address);
                            R15 += 2;
                        }
                        else /* Store */
                        {
                            for (offs = 0; offs < 8; offs++)
                            {
                                if (insn & (1 << offs))
                                {
                                    WRITE32(ld_st_address, GET_REGISTER(offs));
                                    ld_st_address += 4;
                                }
                            }
                            SET_REGISTER(rd, ld_st_address);
                            R15 += 2;
                        }
                    }
                    break;
                case 0xd: /* Conditional Branch */
                    {
                        UINT32 cond = (insn & THUMB_COND_TYPE) >> THUMB_COND_TYPE_SHIFT;
                        if (ARM7_LIKELY(cond < COND_AL))
                        {
                            if ((arm_cond_lut[cond] >> (GET_CPSR >> 28)) & 1u)
                            {
                                offs = (INT8)(insn & THUMB_INSN_IMM);
                                R15 += 4 + (offs << 1);
#if defined(ARM9_MODE) && ARM9_MODE
                                if (ARM7_UNLIKELY(offs < 0 && offs >= -32))
                                {
                                    ARM9_CHECK_IDLE_SPIN(R15);
                                }
#endif
                            }
                            else
                            {
                                R15 += 2;
                            }
                        }
                        else if (cond == COND_NV)
                        {
                            ARM7.pendingSwi = 1;
                            ARM7_CHECKIRQ;
                        }
                        else
                        {
                            fatalerror("%08x: Undefined Thumb instruction: %04x (ARM9 reserved)\n", pc, insn);
                            R15 += 2;
                        }
                    }
                    break;
                case 0xe: /* B #offs or BLX (long branch low half) */
                    if (insn & THUMB_BLOP_LO)
                    {
                        /* BLX long branch low half - switch to ARM mode */
                        addr = GET_REGISTER(14);
                        addr += (insn & THUMB_BLOP_OFFS) << 1;
                        addr &= 0xfffffffc;
                        SET_REGISTER(14, (R15 + 2) | 1);
                        R15 = addr;
                        SET_CPSR(GET_CPSR & ~T_MASK);
                    }
                    else
                    {
                        offs = (insn & THUMB_BRANCH_OFFS) << 1;
                        if (offs & 0x00000800)
                        {
                            offs |= 0xfffff800;
                        }
                        R15 += 4 + offs;
#if defined(ARM9_MODE) && ARM9_MODE
                        if (ARM7_UNLIKELY(offs < 0 && offs >= -64))
                        {
                            ARM9_CHECK_IDLE_SPIN(R15);
                        }
#endif
                    }
                    break;
                case 0xf: /* BL */
                    if (insn & THUMB_BLOP_LO)
                    {
                        addr = GET_REGISTER(14);
                        addr += (insn & THUMB_BLOP_OFFS) << 1;
                        SET_REGISTER(14, (R15 + 2) | 1);
                        R15 = addr;
                        //R15 += 2;
                    }
                    else
                    {
                        addr = (insn & THUMB_BLOP_OFFS) << 12;
                        if (addr & (1 << 22))
                        {
                            addr |= 0xff800000;
                        }
                        addr += R15 + 4;
                        SET_REGISTER(14, addr);
                        R15 += 2;
                    }
                    break;
                default:
                    fatalerror("%08x: Undefined Thumb instruction: %04x\n", pc, insn);
                    R15 += 2;
                    break;
            }
#endif
        }
        else
        {
            /* load 32 bit instruction */
            pc = R15;
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
            {
                UINT32 a = pc & 0x7FFFFFFCu;
                UINT32 pg = a >> 12;
                if (ARM7_LIKELY(pg == f_tag && f_page != NULL)) {
                    insn = arm9_ppc_ld32(f_page, a & 0x0FFCu);
                } else {
                    UINT32 idx = pg & ARM9_TLB_MASK;
                    UINT8 *tp = g_arm9_tlb_ptr[2][idx];
                    if (ARM7_LIKELY(g_arm9_tlb_tag[2][idx] == pg && tp != NULL)) {
                        f_page = tp; f_tag = pg;
                        insn = arm9_ppc_ld32(tp, a & 0x0FFCu);
                    } else {
                        insn = Arm9FetchLong(a);
                        tp = g_arm9_tlb_ptr[2][idx];
                        if (g_arm9_tlb_tag[2][idx] == pg && tp != NULL) { f_page = tp; f_tag = pg; }
                    }
                }
            }
#else
            insn = cpu_readop32(pc);
#endif

#if defined(ARM9_MODE) && ARM9_MODE
            /* ARMv5TE: BLX (immediate) uses condition field = 0xF (NV space re-used)
               Encoding: 1111 101H offset_24  -- unconditional branch with link, switch to THUMB */
            if ((insn >> 28) == 0xf && ((insn >> 25) & 7) == 5)
            {
                INT32 offset = ((insn & 0x00ffffff) << 2) | ((insn >> 24) & 1) << 1;
                if (offset & 0x02000000) offset |= 0xfc000000; /* sign extend 26-bit */
                SET_REGISTER(14, R15 + 4);
                R15 = (R15 + 8 + offset) & ~1;
                SET_CPSR(GET_CPSR | T_MASK); /* switch to THUMB */
                ARM7_ICOUNT -= 3;
                goto L_EndInstruction;
            }
#endif

            /* process condition codes for this instruction (branchless LUT + AL fast path) */
            {
                UINT32 cond = insn >> INSN_COND_SHIFT;
                if (ARM7_UNLIKELY(cond != COND_AL))
                {
#if defined(ARM9_MODE) && ARM9_MODE
                    if (ARM7_UNLIKELY(cond == COND_NV))
                    {
                        /* ARMv5: condition 0xF encodes unconditional instructions */
                        /* BLX (immediate): 1111 101H offset_24 */
                        if ((insn & 0x0E000000) == 0x0A000000) {
                            /* H bit (bit 24) adds 2 to target for Thumb halfword alignment */
                            INT32 off = (INT32)(insn << 8) >> 6;  /* sign-extend 24-bit offset, x4 */
                            if (insn & 0x01000000) off |= 2;      /* H bit */
                            SET_REGISTER(14, (R15 + 4));           /* LR = return address */
                            R15 = (R15 + 8 + off);                 /* target = PC+8+offset */
                            SET_CPSR(GET_CPSR | T_MASK);           /* switch to Thumb mode */
                        } else {
                            /* PLD, CDP2, MCR2, MRC2, STC2, LDC2: treat as NOP */
                        }
                        goto L_Next;
                    }
#endif
                    if (!((arm_cond_lut[cond] >> (GET_CPSR >> 28)) & 1u))
                        goto L_Next;
                }
            }
            /*******************************************************************/
            /* If we got here - condition satisfied, so decode the instruction */
            /*******************************************************************/
            switch ((insn & 0xF000000) >> 24)
            {
                case 2:
                case 3:
                    /* Immediate Data Processing OR Immediate MSR */
                    if (ARM7_UNLIKELY((insn & 0x0fb00000) == 0x03200000))
                    {
                        HandlePSRTransfer(insn);
                        ARM7_ICOUNT += 2;
                        R15 += 4;
                    }
                    else
                    {
                        HandleALU(insn);
                    }
                    break;
                case 0:
                case 1:
#if defined(ARM9_MODE) && ARM9_MODE
                    /* All ARMv5TE misc ops (BLX Rm, CLZ, BX, SMLA/SMUL*, QADD/QSUB) share (insn & 0x0d900000) == 0x01000000 */
                    if (ARM7_UNLIKELY((insn & 0x0d900000) == 0x01000000))
                    {
                    /* ARMv5TE: BLX Rm - Branch with Link and Exchange (register) */
                    /* Encoding: cond 0001 0010 1111 1111 1111 0011 Rm */
                    if ((insn & 0x0ffffff0) == 0x012fff30)
                    {
                        UINT32 rm_val = GET_REGISTER(insn & 0x0f);
                        /* LR = addr of next instruction (PC+4, no thumb adjustment) */
                        SET_REGISTER(14, (R15 + 4) & ~1);
                        /* Switch to THUMB if bit 0 of Rm is set */
                        if (rm_val & 1) {
                            SET_CPSR(GET_CPSR | T_MASK);
                            R15 = rm_val & ~1;
                        } else {
                            SET_CPSR(GET_CPSR & ~T_MASK);
                            R15 = rm_val & ~3;
                        }
                        break;
                    }
                    /* ARMv5TE: CLZ Rd, Rm - Count Leading Zeros */
                    /* Encoding: cond 0001 0110 1111 Rd 1111 0001 Rm */
                    else if ((insn & 0x0fff0ff0) == 0x016f0f10)
                    {
                        UINT32 rm_val = GET_REGISTER(insn & 0x0f);
                        UINT32 rd = (insn >> 12) & 0x0f;
                        UINT32 count = 0;
                        if (rm_val == 0) {
                            count = 32;
                        } else {
                            while ((rm_val & 0x80000000) == 0) { count++; rm_val <<= 1; }
                        }
                        SET_REGISTER(rd, count);
                        R15 += 4;
                        break;
                    }
                    /* Branch and Exchange (BX) */
                    else if ((insn & 0x0ffffff0) == 0x012fff10)
                    {
                        UINT32 rm_val = GET_REGISTER(insn & 0x0f);
                        if (rm_val & 1) {
                            SET_CPSR(GET_CPSR | T_MASK);
                            R15 = rm_val & ~1;
                        } else {
                            SET_CPSR(GET_CPSR & ~T_MASK);
                            R15 = rm_val & ~3;
                        }
                        break;
                    }
                    else
                    /* ARMv5TE: Enhanced DSP multiply instructions */
                    if ((insn & 0x0ff00090) == 0x01000080)  /* SMLAxy */
                    {
                        UINT32 rm = insn & 0x0f;
                        UINT32 rs = (insn >> 8) & 0x0f;
                        UINT32 rn = (insn >> 12) & 0x0f;
                        UINT32 rd = (insn >> 16) & 0x0f;
                        INT32 rm_val = (INT32)GET_REGISTER(rm);
                        INT32 rs_val = (INT32)GET_REGISTER(rs);
                        INT32 rn_val = (INT32)GET_REGISTER(rn);
                        INT16 operand1, operand2;

                        operand1 = (insn & 0x20) ? (INT16)(rm_val >> 16) : (INT16)(rm_val & 0xffff);
                        operand2 = (insn & 0x40) ? (INT16)(rs_val >> 16) : (INT16)(rs_val & 0xffff);
                        INT64 result = (INT64)operand1 * operand2 + rn_val;
                        SET_REGISTER(rd, (UINT32)result);
                        R15 += 4;
                        break;
                    }
                    else if ((insn & 0x0ff00090) == 0x01400080)  /* SMLALxy */
                    {
                        UINT32 rm = insn & 0x0f;
                        UINT32 rs = (insn >> 8) & 0x0f;
                        UINT32 rdlo = (insn >> 12) & 0x0f;
                        UINT32 rdhi = (insn >> 16) & 0x0f;
                        INT16 operand1 = (insn & 0x20) ? (INT16)(GET_REGISTER(rm) >> 16) : (INT16)(GET_REGISTER(rm) & 0xffff);
                        INT16 operand2 = (insn & 0x40) ? (INT16)(GET_REGISTER(rs) >> 16) : (INT16)(GET_REGISTER(rs) & 0xffff);
                        INT64 acc = ((INT64)(INT32)GET_REGISTER(rdhi) << 32) | GET_REGISTER(rdlo);
                        INT64 result = acc + (INT64)operand1 * operand2;
                        SET_REGISTER(rdlo, (UINT32)(result & 0xffffffff));
                        SET_REGISTER(rdhi, (UINT32)(result >> 32));
                        R15 += 4;
                        break;
                    }
                    else if ((insn & 0x0ff00090) == 0x01600080)  /* SMULxy */
                    {
                        UINT32 rm = insn & 0x0f;
                        UINT32 rs = (insn >> 8) & 0x0f;
                        UINT32 rd = (insn >> 16) & 0x0f;
                        INT32 rm_val = (INT32)GET_REGISTER(rm);
                        INT32 rs_val = (INT32)GET_REGISTER(rs);
                        INT16 operand1, operand2;
                        INT32 result;

                        operand1 = (insn & 0x20) ? (INT16)(rm_val >> 16) : (INT16)(rm_val & 0xffff);
                        operand2 = (insn & 0x40) ? (INT16)(rs_val >> 16) : (INT16)(rs_val & 0xffff);
                        result = (INT32)operand1 * operand2;
                        SET_REGISTER(rd, (UINT32)result);
                        R15 += 4;
                        break;
                    }
                    else if ((insn & 0x0ff000b0) == 0x012000a0)  /* SMULWy */
                    {
                        UINT32 rm = insn & 0x0f;
                        UINT32 rs = (insn >> 8) & 0x0f;
                        UINT32 rd = (insn >> 16) & 0x0f;
                        INT32 rm_val = (INT32)GET_REGISTER(rm);
                        INT32 rs_val = (INT32)GET_REGISTER(rs);
                        INT16 operand2;

                        operand2 = (insn & 0x40) ? (INT16)(rs_val >> 16) : (INT16)(rs_val & 0xffff);
                        INT32 result = (INT32)(((INT64)rm_val * operand2) >> 16);
                        SET_REGISTER(rd, (UINT32)result);
                        R15 += 4;
                        break;
                    }
                    else if ((insn & 0x0ff000b0) == 0x01200080)  /* SMLAWy */
                    {
                        UINT32 rm = insn & 0x0f;
                        UINT32 rs = (insn >> 8) & 0x0f;
                        UINT32 rn = (insn >> 12) & 0x0f;
                        UINT32 rd = (insn >> 16) & 0x0f;
                        INT32 rm_val = (INT32)GET_REGISTER(rm);
                        INT32 rs_val = (INT32)GET_REGISTER(rs);
                        INT32 rn_val = (INT32)GET_REGISTER(rn);
                        INT16 operand2;

                        operand2 = (insn & 0x40) ? (INT16)(rs_val >> 16) : (INT16)(rs_val & 0xffff);
                        INT64 result = (INT64)rm_val * operand2;
                        result = (result >> 16) + rn_val;
                        SET_REGISTER(rd, (UINT32)result);
                        R15 += 4;
                        break;
                    }
                    else
                    /* ARMv5TE: Saturated arithmetic: QADD, QSUB, QDADD, QDSUB */
                    if ((insn & 0x0f9000f0) == 0x01000050)
                    {
                        UINT32 rm = insn & 0x0f;
                        UINT32 rn = (insn >> 16) & 0x0f;
                        UINT32 rd = (insn >> 12) & 0x0f;
                        INT32 rm_val = (INT32)GET_REGISTER(rm);
                        INT32 rn_val = (INT32)GET_REGISTER(rn);
                        INT64 result;
                        INT32 doubled;

                        switch ((insn >> 21) & 3) {
                            case 0: /* QADD */
                                result = (INT64)rm_val + rn_val;
                                if (result > 0x7fffffffLL) result = 0x7fffffff;
                                else if (result < -0x80000000LL) result = (INT32)0x80000000u;
                                break;
                            case 1: /* QSUB */
                                result = (INT64)rm_val - rn_val;
                                if (result > 0x7fffffffLL) result = 0x7fffffff;
                                else if (result < -0x80000000LL) result = (INT32)0x80000000u;
                                break;
                            case 2: /* QDADD */
                                doubled = rn_val * 2;
                                if ((INT64)rn_val * 2 != doubled) doubled = (rn_val < 0) ? (INT32)0x80000000u : 0x7fffffff;
                                result = (INT64)rm_val + doubled;
                                if (result > 0x7fffffffLL) result = 0x7fffffff;
                                else if (result < -0x80000000LL) result = (INT32)0x80000000u;
                                break;
                            default: /* QDSUB */
                                doubled = rn_val * 2;
                                if ((INT64)rn_val * 2 != doubled) doubled = (rn_val < 0) ? (INT32)0x80000000u : 0x7fffffff;
                                result = (INT64)rm_val - doubled;
                                if (result > 0x7fffffffLL) result = 0x7fffffff;
                                else if (result < -0x80000000LL) result = (INT32)0x80000000u;
                                break;
                        }
                        SET_REGISTER(rd, (UINT32)(INT32)result);
                        R15 += 4;
                        break;
                    }
                    } /* end ARMv5TE misc fast-gate */
#else
                    /* Branch and Exchange (BX) */
                    if ((insn & 0x0ffffff0) == 0x012fff10)
                    {
                        R15 = GET_REGISTER(insn & 0x0f);
                        if (R15 & 1) {
                            SET_CPSR(GET_CPSR|T_MASK);
                            R15--;
                        }
                        break;
                    }
#endif
                    /* Multiply OR Swap OR Half Word Data Transfer */
                    if ((insn & 0x0e000000) == 0 && (insn & 0x80) && (insn & 0x10))  // bits 27-25=000 bit 7=1 bit 4=1
                    {
                        /* Half Word Data Transfer */
                        if (insn & 0x60)         // bits = 6-5 != 00
                        {
                            HandleHalfWordDT(insn);
                        }
                        else
                        /* Swap */
                        if (insn & 0x01000000)   // bit 24 = 1
                        {
                            HandleSwap(insn);
                        }
                        /* Multiply Or Multiply Long */
                        else
                        {
                            /* multiply long */
                            if (insn & 0x800000) // Bit 23 = 1 for Multiply Long
                            {
                                /* Signed? */
                                if (insn & 0x00400000)
                                    HandleSMulLong(insn);
                                else
                                    HandleUMulLong(insn);
                            }
                            /* multiply */
                            else
                            {
                                HandleMul(insn);
                            }
                            R15 += 4;
                        }
                    }
                    else
                    /* Data Processing OR PSR Transfer */
                    if ((insn & 0x0c000000) == 0)   // bits 27-26 == 00 - This check can only exist properly after Multiplication check above
                    {
                        /* PSR Transfer (MRS & MSR) */
                        if (((insn & 0x00100000) == 0) && ((insn & 0x01800000) == 0x01000000)) // S bit must be clear, and bit 24,23 = 10
                        {
                            HandlePSRTransfer(insn);
                            ARM7_ICOUNT += 2;       // PSR only takes 1 - S Cycle, so we add + 2, since at end, we -3..
                            R15 += 4;
                        }
                        /* Data Processing */
                        else
                        {
                            HandleALU(insn);
                        }
                    }
                    break;
                /* Data Transfer - Single Data Access */
                case 4:
                case 5:
                case 6:
                case 7:
                    HandleMemSingle(insn);
                    R15 += 4;
                    break;
                /* Block Data Transfer/Access */
                case 8:
                case 9:
                    HandleMemBlock(insn);
                    R15 += 4;
                    break;
                /* Branch or Branch & Link */
                case 0xa:
                case 0xb:
                    HandleBranch(insn);
#if defined(ARM9_MODE) && ARM9_MODE
                    if (ARM7_UNLIKELY(!(insn & INSN_BL) && R15 <= pc && (pc - R15) <= 64u)) {
#if defined(_XBOX) || defined(__PS3__)
                        if ((pc - R15) <= 32u && (R15 >> 12) == f_tag && arm9_try_coalesce_arm_loop(pc, R15, insn, f_page)) {
                            /* Coalesced hot ARM loop */
                        } else
#endif
                        {
                            ARM9_CHECK_IDLE_SPIN(R15);
                        }
                    }
#endif
                    break;
                /* Co-Processor Data Transfer */
                case 0xc:
                case 0xd:
                    HandleCoProcDT(insn);
                    R15 += 4;
                    break;
                /* Co-Processor Data Operation or Register Transfer */
                case 0xe:
                    if (insn & 0x10)
                        HandleCoProcRT(insn);
                    else
                        HandleCoProcDO(insn);
                    R15 += 4;
                    break;
                /* Software Interrupt */
                case 0x0f:
                    ARM7.pendingSwi = 1;
                    ARM7_CHECKIRQ;
                    //couldn't find any cycle counts for SWI
                    break;
                /* Undefined */
                default:
                    ARM7.pendingSwi = 1;
                    ARM7_CHECKIRQ;
                    ARM7_ICOUNT -= 1;               //undefined takes 4 cycles (page 77)
                    LOG(("%08x:  Undefined instruction\n",pc-4));
                    L_Next:
                        R15 += 4;
                        ARM7_ICOUNT +=2;    //Any unexecuted instruction only takes 1 cycle (page 193)
            }
        }

        L_EndInstruction:
        ARM7_CHECKIRQ;

        /* All instructions remove 3 cycles.. Others taking less / more will have adjusted this # prior to here */
        ARM7_ICOUNT -= 3;
    } while (ARM7_ICOUNT > 0 && !end_run);

	cycles = curr_cycles - ARM7_ICOUNT;
	total_cycles += cycles;
	curr_cycles = ARM7_ICOUNT = 0;

#if defined(ARM9_MODE) && ARM9_MODE
#undef ARM9_CHECK_IDLE_SPIN
#undef ARM9_CHECK_IDLE_SPIN_EX
#endif
    return cycles;
}
