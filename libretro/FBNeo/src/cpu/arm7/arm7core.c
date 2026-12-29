/*****************************************************************************
 *
 *   arm7core.c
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
 *  #3) Thumb support by Ryan Holtz
 *  #4) Additional Thumb support and bugfixes by R. Belmont
 *
 *****************************************************************************/

/******************************************************************************
 *  Notes:

    **This core comes from my AT91 cpu core contributed to PinMAME,
      but with all the AT91 specific junk removed,
      which leaves just the ARM7TDMI core itself. I further removed the CPU specific MAME stuff
      so you just have the actual ARM7 core itself, since many cpu's incorporate an ARM7 core, but add on
      many cpu specific functionality.

      Therefore, to use the core, you simpy include this file along with the .h file into your own cpu specific
      implementation, and therefore, this file shouldn't be compiled as part of your project directly.
      Additionally, you will need to include arm7exec.c in your cpu's execute routine.

      For better or for worse, the code itself is very much intact from it's arm 2/3/6 origins from
      Bryan & Phil's work. I contemplated merging it in, but thought the fact that the CPSR is
      no longer part of the PC was enough of a change to make it annoying to merge.
    **

    Coprocessor functions are heavily implementation specific, so callback handlers are used to allow the
    implementation to handle the functionality. Custom DASM handlers are included as well to allow the DASM
    output to be tailored to the co-proc implementation details.

    Todo:
    26 bit compatibility mode not implemented.
    Data Processing opcodes need cycle count adjustments (see page 194 of ARM7TDMI manual for instruction timing summary)
    Multi-emulated cpu support untested, but probably will not work too well, as no effort was made to code for more than 1.
    Could not find info on what the TEQP opcode is from page 44..
    I have no idea if user bank switching is right, as I don't fully understand it's use.
    Search for Todo: tags for remaining items not done.


    Differences from Arm 2/3 (6 also?)
    -Thumb instruction support
    -Full 32 bit address support
    -PC no longer contains CPSR information, CPSR is own register now
    -New register SPSR to store previous contents of CPSR (this register is banked in many modes)
    -New opcodes for CPSR transfer, Long Multiplication, Co-Processor support, and some others
    -User Bank Mode transfer using certain flags which were previously unallowed (LDM/STM with S Bit & R15)
    -New operation modes? (unconfirmed)

    Based heavily on arm core from MAME 0.76:
    *****************************************
    ARM 2/3/6 Emulation

    Todo:
    Software interrupts unverified (nothing uses them so far, but they should be ok)
    Timing - Currently very approximated, nothing relies on proper timing so far.
    IRQ timing not yet correct (again, nothing is affected by this so far).

    By Bryan McPhail (bmcphail@tendril.co.uk) and Phil Stroffolino
*****************************************************************************/

#include <stdarg.h>
//#include "deprecat.h"

#define ARM7_DEBUG_CORE 0
#define logerror	printf
#define fatalerror	logerror

#if 0
#define LOG(x) mame_printf_debug x
#else
#define LOG(x) logerror x
#endif

#define ARM7_INLINE	static inline

/* Prototypes */

// SJE: should these be inline? or are they too big to see any benefit?

static void HandleCoProcDO(UINT32 insn);
static void HandleCoProcRT(UINT32 insn);
static void HandleCoProcDT(UINT32 insn);
static void HandleHalfWordDT(UINT32 insn);
static void HandleSwap(UINT32 insn);
static void HandlePSRTransfer(UINT32 insn);
static void HandleALU(UINT32 insn);
static void HandleMul(UINT32 insn);
static void HandleUMulLong(UINT32 insn);
static void HandleSMulLong(UINT32 insn);
ARM7_INLINE void HandleBranch(UINT32 insn);       // pretty short, so ARM7_INLINE should be ok
static void HandleMemSingle(UINT32 insn);
static void HandleMemBlock(UINT32 insn);
static UINT32 decodeShift(UINT32 insn, UINT32 *pCarry);
ARM7_INLINE void SwitchMode(int);
static void arm7_check_irq_state(void);

ARM7_INLINE void arm7_cpu_write32(UINT32 addr, UINT32 data);
ARM7_INLINE void arm7_cpu_write16(UINT32 addr, UINT16 data);
ARM7_INLINE void arm7_cpu_write8(UINT32 addr, UINT8 data);
ARM7_INLINE UINT32 arm7_cpu_read32(UINT32 addr);
ARM7_INLINE UINT32 arm7_cpu_read16(UINT32 addr);
ARM7_INLINE UINT8 arm7_cpu_read8(UINT32 addr);

/* Static Vars */
// Note: for multi-cpu implementation, this approach won't work w/o modification
void (*arm7_coproc_do_callback)(unsigned int, unsigned int);    // holder for the co processor Data Operations Callback func.
unsigned int (*arm7_coproc_rt_r_callback)(unsigned int);   // holder for the co processor Register Transfer Read Callback func.
void (*arm7_coproc_rt_w_callback)(unsigned int, unsigned int);  // holder for the co processor Register Transfer Write Callback Callback func.
// holder for the co processor Data Transfer Read & Write Callback funcs
void (*arm7_coproc_dt_r_callback)(UINT32 insn, UINT32 *prn, UINT32 (*read32)(UINT32 addr));
void (*arm7_coproc_dt_w_callback)(UINT32 insn, UINT32 *prn, void (*write32)(UINT32 addr, UINT32 data));


static int burn_until_irq = 0;
#if defined(ARM9_MODE) && ARM9_MODE
static UINT32 arm9_spin_gen = 1u;
#define ARM9_IS_PURE_MEM_READ(a) ( \
    ((a) <= 0x00003FFFu) || \
    (((a) >= 0x10001000u) && ((a) <= 0x10FFFFFFu)) || \
    (((a) >= 0x20000000u) && ((a) <= 0x2007FFFFu)) || \
    (((a) >= 0x02000000u) && ((a) <= 0x0200FFFFu)) || \
    (((a) >= 0x30000000u) && ((a) <= 0x300FFFFFu)) )
UINT32 g_arm9_spin_burns = 0;
UINT64 g_arm9_coal_iters = 0;
#endif


/***************************************************************************
 * Default Memory Handlers
 ***************************************************************************/
ARM7_INLINE void arm7_cpu_write32(UINT32 addr, UINT32 data)
{
	addr &= ~3;
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
	arm9_spin_gen++;
	UINT32 a = addr & 0x7FFFFFFFu;
	UINT32 pg = a >> 12;
	UINT32 idx = pg & ARM9_TLB_MASK;
	UINT8 *p = g_arm9_tlb_ptr[1][idx];
	if (ARM7_LIKELY(g_arm9_tlb_tag[1][idx] == pg && p != NULL)) {
		arm9_ppc_st32(p, a & 0x0FFCu, data);
		return;
	}
#endif
	Arm7WriteLong(addr, data);
}


ARM7_INLINE void arm7_cpu_write16(UINT32 addr, UINT16 data)
{
	addr &= ~1;
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
	arm9_spin_gen++;
	UINT32 a = addr & 0x7FFFFFFFu;
	UINT32 pg = a >> 12;
	UINT32 idx = pg & ARM9_TLB_MASK;
	UINT8 *p = g_arm9_tlb_ptr[1][idx];
	if (ARM7_LIKELY(g_arm9_tlb_tag[1][idx] == pg && p != NULL)) {
		arm9_ppc_st16(p, a & 0x0FFEu, data);
		return;
	}
#endif
	Arm7WriteWord(addr, data);
}

ARM7_INLINE void arm7_cpu_write8(UINT32 addr, UINT8 data)
{
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
	arm9_spin_gen++;
	UINT32 a = addr & 0x7FFFFFFFu;
	UINT32 pg = a >> 12;
	UINT32 idx = pg & ARM9_TLB_MASK;
	UINT8 *p = g_arm9_tlb_ptr[1][idx];
	if (ARM7_LIKELY(g_arm9_tlb_tag[1][idx] == pg && p != NULL)) {
		p[a & 0x0FFFu] = data;
		return;
	}
#endif
	Arm7WriteByte(addr, data);
}

ARM7_INLINE UINT32 arm7_cpu_read32(UINT32 addr)
{
    UINT32 result;
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
    UINT32 a = addr & 0x7FFFFFFCu;
    UINT32 pg = a >> 12;
    UINT32 idx = pg & ARM9_TLB_MASK;
    UINT8 *p = g_arm9_tlb_ptr[0][idx];
    if (ARM7_LIKELY(g_arm9_tlb_tag[0][idx] == pg && p != NULL)) {
        result = arm9_ppc_ld32(p, a & 0x0FFCu);
    } else {
        if (!ARM9_IS_PURE_MEM_READ(a)) arm9_spin_gen++;
        result = Arm7ReadLong(addr & ~3);
    }
    if (ARM7_UNLIKELY(addr & 3))
        result = (result >> (8 * (addr & 3))) | (result << (32 - (8 * (addr & 3))));
    return result;
#else
    if (addr & 3)
    {
        result = Arm7ReadLong(addr & ~3);
        result = (result >> (8 * (addr & 3))) | (result << (32 - (8 * (addr & 3))));
    }
    else
    {
        result = Arm7ReadLong(addr);
    }

    return result;
#endif
}

ARM7_INLINE UINT32 arm7_cpu_read16(UINT32 addr)
{
    UINT32 result;
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
    UINT32 a = addr & 0x7FFFFFFEu;
    UINT32 pg = a >> 12;
    UINT32 idx = pg & ARM9_TLB_MASK;
    UINT8 *p = g_arm9_tlb_ptr[0][idx];
    if (ARM7_LIKELY(g_arm9_tlb_tag[0][idx] == pg && p != NULL)) {
        result = arm9_ppc_ld16(p, a & 0x0FFEu);
    } else {
        if (!ARM9_IS_PURE_MEM_READ(a)) arm9_spin_gen++;
        result = Arm7ReadWord(addr & ~1);
    }
    /* igs036 / arm946es makes no rotation to the result for byte-unaligned read16 */
    return result;
#else
    result = Arm7ReadWord(addr & ~1);

#if defined(ARM9_MODE) && ARM9_MODE
	// igs036 / arm946es makes no rotation to the result for byte-unaligned read16
	return result;
#endif

    if (addr & 1)
    {
        result = ((result >> 8) & 0xff) | ((result & 0xff) << 8);
    }

    return result;
#endif
}

ARM7_INLINE UINT8 arm7_cpu_read8(UINT32 addr)
{
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
	UINT32 a = addr & 0x7FFFFFFFu;
	UINT32 pg = a >> 12;
	UINT32 idx = pg & ARM9_TLB_MASK;
	UINT8 *p = g_arm9_tlb_ptr[0][idx];
	if (ARM7_LIKELY(g_arm9_tlb_tag[0][idx] == pg && p != NULL))
		return p[a & 0x0FFFu];
	if (!ARM9_IS_PURE_MEM_READ(a)) arm9_spin_gen++;
#endif
	UINT8 result = Arm7ReadByte(addr);

    // Handle through normal 8 bit handler (for 32 bit cpu)
    return result;
}

ARM7_INLINE UINT32 cpu_readop32(UINT32 addr)
{
    UINT32 result;
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
    UINT32 a = addr & 0x7FFFFFFCu;
    if (ARM7_UNLIKELY(a == g_arm9_idle_loop))
        Arm7RunEndEatCycles();
    UINT32 pg = a >> 12;
    UINT32 idx = pg & ARM9_TLB_MASK;
    UINT8 *p = g_arm9_tlb_ptr[2][idx];
    if (ARM7_LIKELY(g_arm9_tlb_tag[2][idx] == pg && p != NULL))
        result = arm9_ppc_ld32(p, a & 0x0FFCu);
    else
        result = Arm7FetchLong(addr & ~3);
    if (ARM7_UNLIKELY(addr & 3))
        result = (result >> (8 * (addr & 3))) | (result << (32 - (8 * (addr & 3))));
    return result;
#else
    if (addr & 3)
    {
        result = Arm7FetchLong(addr & ~3);
        result = (result >> (8 * (addr & 3))) | (result << (32 - (8 * (addr & 3))));
    }
    else
    {
        result = Arm7FetchLong(addr);
    }

    return result;
#endif
}

ARM7_INLINE UINT32 cpu_readop16(UINT32 addr)
{
    UINT16 result;
#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
    UINT32 a = addr & 0x7FFFFFFEu;
    if (ARM7_UNLIKELY(a == g_arm9_idle_loop))
        Arm7RunEndEatCycles();
    UINT32 pg = a >> 12;
    UINT32 idx = pg & ARM9_TLB_MASK;
    UINT8 *p = g_arm9_tlb_ptr[2][idx];
    if (ARM7_LIKELY(g_arm9_tlb_tag[2][idx] == pg && p != NULL))
        result = arm9_ppc_ld16(p, a & 0x0FFEu);
    else
        result = Arm7FetchWord(addr & ~1);
    if (ARM7_UNLIKELY(addr & 1))
        result = ((result >> 8) & 0xff) | ((result & 0xff) << 8);
    return result;
#else
    result = Arm7FetchWord(addr & ~1);

    if (addr & 1)
    {
        result = ((result >> 8) & 0xff) | ((result & 0xff) << 8);
    }

    return result;
#endif
}

/***************
 * helper funcs
 ***************/

// TODO LD:
//  - SIGN_BITS_DIFFER = THUMB_SIGN_BITS_DIFFER
//  - do while (0)
//  - HandleALUAddFlags = HandleThumbALUAddFlags except for PC incr
//  - HandleALUSubFlags = HandleThumbALUSubFlags except for PC incr

/* Set NZCV flags for ADDS / SUBS */
#define HandleALUAddFlags(rd, rn, op2)                                                \
  if (insn & INSN_S)                                                                  \
    SET_CPSR(((GET_CPSR & ~(N_MASK | Z_MASK | V_MASK | C_MASK))                       \
              | (((!SIGN_BITS_DIFFER(rn, op2)) && SIGN_BITS_DIFFER(rn, rd)) << V_BIT) \
              | (((~(rn)) < (op2)) << C_BIT)                                          \
              | HandleALUNZFlags(rd)));                                               \
  R15 += 4;

#define HandleThumbALUAddFlags(rd, rn, op2)                                                       \
    SET_CPSR(((GET_CPSR & ~(N_MASK | Z_MASK | V_MASK | C_MASK))                                   \
              | (((!THUMB_SIGN_BITS_DIFFER(rn, op2)) && THUMB_SIGN_BITS_DIFFER(rn, rd)) << V_BIT) \
              | (((~(rn)) < (op2)) << C_BIT)                                                      \
              | HandleALUNZFlags(rd)));                                                           \
  R15 += 2;

#define IsNeg(i) ((i) >> 31)
#define IsPos(i) ((~(i)) >> 31)

#define HandleALUSubFlags(rd, rn, op2)                                                                         \
  if (insn & INSN_S)                                                                                           \
    SET_CPSR(((GET_CPSR & ~(N_MASK | Z_MASK | V_MASK | C_MASK))                                                \
              | ((SIGN_BITS_DIFFER(rn, op2) && SIGN_BITS_DIFFER(rn, rd)) << V_BIT)                             \
              | (((IsNeg(rn) & IsPos(op2)) | (IsNeg(rn) & IsPos(rd)) | (IsPos(op2) & IsPos(rd))) ? C_MASK : 0) \
              | HandleALUNZFlags(rd)));                                                                        \
  R15 += 4;

#define HandleThumbALUSubFlags(rd, rn, op2)                                                                    \
    SET_CPSR(((GET_CPSR & ~(N_MASK | Z_MASK | V_MASK | C_MASK))                                                \
              | ((THUMB_SIGN_BITS_DIFFER(rn, op2) && THUMB_SIGN_BITS_DIFFER(rn, rd)) << V_BIT)                 \
              | (((IsNeg(rn) & IsPos(op2)) | (IsNeg(rn) & IsPos(rd)) | (IsPos(op2) & IsPos(rd))) ? C_MASK : 0) \
              | HandleALUNZFlags(rd)));                                                                        \
  R15 += 2;

/* Set NZC flags for logical operations. */

// This macro (which I didn't write) - doesn't make it obvious that the SIGN BIT = 31, just as the N Bit does,
// therefore, N is set by default
#define HandleALUNZFlags(rd)               \
  (((rd) & SIGN_BIT) | ((!(rd)) << Z_BIT))


// Long ALU Functions use bit 63
#define HandleLongALUNZFlags(rd)                            \
  ((((rd) & ((UINT64)1 << 63)) >> 32) | ((!(rd)) << Z_BIT))

#define HandleALULogicalFlags(rd, sc)                  \
  if (insn & INSN_S)                                   \
    SET_CPSR(((GET_CPSR & ~(N_MASK | Z_MASK | C_MASK)) \
              | HandleALUNZFlags(rd)                   \
              | (((sc) != 0) << C_BIT)));              \
  R15 += 4;

// convert cpsr mode num into to text
static const char modetext[ARM7_NUM_MODES][5] = {
    "USER", "FIRQ", "IRQ",  "SVC", "ILL1", "ILL2", "ILL3", "ABT",
    "ILL4", "ILL5", "ILL6", "UND", "ILL7", "ILL8", "ILL9", "SYS"
};

/*static const char *GetModeText(int cpsr)
{
    return modetext[cpsr & MODE_FLAG];
}*/

// R0..R7 are never banked in any ARM mode: bypass sRegisterTable completely when rIndex < 8.
static inline UINT32 arm7_get_reg_inline(UINT32 rIndex)
{
    return (rIndex < 8u) ? ARM7REG(rIndex) : ARM7REG(sRegisterTable[GET_MODE][rIndex]);
}
static inline void arm7_set_reg_inline(UINT32 rIndex, UINT32 value)
{
    if (rIndex < 8u) ARM7REG(rIndex) = value;
    else ARM7REG(sRegisterTable[GET_MODE][rIndex]) = value;
}
#define GetRegister(rIndex)        arm7_get_reg_inline((UINT32)(rIndex))
#define SetRegister(rIndex, value) arm7_set_reg_inline((UINT32)(rIndex), (UINT32)(value))

#if (defined(_XBOX) || defined(__PS3__)) && defined(ARM9_MODE) && ARM9_MODE
static UINT32 arm9_try_coalesce_arm_loop(UINT32 br_pc, UINT32 tgt_pc, UINT32 br_insn, const UINT8 *f_page)
{
	if (!f_page || ARM7_ICOUNT <= 48) return 0;
	if ((tgt_pc >> 12) != (br_pc >> 12)) return 0;
	const UINT32 base_off = tgt_pc & 0x0FFCu;
	const UINT32 span = br_pc - tgt_pc;

	/* Pattern A: orleg2/kov2nl 16-bit counter memset8/16/32 (bne -7, span=20, 17 cyc/iter) */
	if (br_insn == 0x1afffff9u && span == 20u) {
		if (arm9_ppc_ld32(f_page, base_off + 4u) == 0xe1b0e00cu &&
		    arm9_ppc_ld32(f_page, base_off + 8u) == 0xe24c4001u &&
		    arm9_ppc_ld32(f_page, base_off + 12u) == 0xe1a0c804u &&
		    arm9_ppc_ld32(f_page, base_off + 16u) == 0xe1a0c82cu) {
			UINT32 w0 = arm9_ppc_ld32(f_page, base_off);
			UINT32 step = (w0 == 0xe4c31001u) ? 1u : (w0 == 0xe0c310b2u) ? 2u : (w0 == 0xe4831004u) ? 4u : 0u;
			UINT32 cnt = GET_REGISTER(12);
			if (step && cnt > 0u && cnt <= 0xFFFFu) {
				UINT32 dst = ARM7REG(3);
				if ((dst & (step - 1u)) == 0u) {
					UINT32 a = dst & 0x7FFFFFFFu;
					UINT32 pg = a >> 12;
					UINT32 idx = pg & ARM9_TLB_MASK;
					UINT8 *dp = g_arm9_tlb_ptr[1][idx];
					if (g_arm9_tlb_tag[1][idx] == pg && dp != NULL) {
						UINT32 k = cnt;
						UINT32 pg_rem = (0x1000u - (a & 0xFFFu)) / step;
						UINT32 cyc_rem = (UINT32)(ARM7_ICOUNT - 32) / 17u;
						if (pg_rem < k) k = pg_rem;
						if (cyc_rem < k) k = cyc_rem;
						if (k > 0u) {
							UINT32 val = ARM7REG(1);
							UINT8 *out = dp + (a & 0xFFFu);
							if (step == 1u) {
								memset(out, (int)(val & 0xFFu), k);
							} else if (step == 2u) {
								UINT16 v16 = BURN_ENDIAN_SWAP_INT16((UINT16)val);
								UINT16 *p16 = (UINT16 *)out;
								for (UINT32 i = 0; i < k; i++) p16[i] = v16;
							} else {
								UINT32 v32 = BURN_ENDIAN_SWAP_INT32(val);
								UINT32 *p32 = (UINT32 *)out;
								for (UINT32 i = 0; i < k; i++) p32[i] = v32;
							}
							ARM7REG(3) = dst + k * step;
							SET_REGISTER(14, cnt - (k - 1u));
							ARM7REG(4) = cnt - k;
							SET_REGISTER(12, cnt - k);
							ARM7_ICOUNT -= (INT32)(k * 17u);
							arm9_spin_gen++;
							g_arm9_coal_iters += k;
							return k;
						}
					}
				}
			}
		}
		return 0;
	}

	/* Pattern B1: orleg2/kov2nl 16-bit counter memcpy8/16 (bne -8, span=24, 20 cyc/iter) */
	if (br_insn == 0x1afffff8u && span == 24u) {
		if (arm9_ppc_ld32(f_page, base_off + 8u) == 0xe1b0400eu &&
		    arm9_ppc_ld32(f_page, base_off + 12u) == 0xe24e5001u &&
		    arm9_ppc_ld32(f_page, base_off + 16u) == 0xe1a0e805u &&
		    arm9_ppc_ld32(f_page, base_off + 20u) == 0xe1a0e82eu) {
			UINT32 w0 = arm9_ppc_ld32(f_page, base_off);
			UINT32 w1 = arm9_ppc_ld32(f_page, base_off + 4u);
			UINT32 step = (w0 == 0xe4dc4001u && w1 == 0xe4c34001u) ? 1u :
			              (w0 == 0xe0dc40b2u && w1 == 0xe0c340b2u) ? 2u : 0u;
			UINT32 cnt = GET_REGISTER(14);
			if (step && cnt > 0u && cnt <= 0xFFFFu) {
				UINT32 src = GET_REGISTER(12);
				UINT32 dst = ARM7REG(3);
				if (((src | dst) & (step - 1u)) == 0u) {
					UINT32 sa = src & 0x7FFFFFFFu, da = dst & 0x7FFFFFFFu;
					UINT32 spg = sa >> 12, dpg = da >> 12;
					UINT32 sidx = spg & ARM9_TLB_MASK, didx = dpg & ARM9_TLB_MASK;
					UINT8 *sp = g_arm9_tlb_ptr[0][sidx];
					UINT8 *dp = g_arm9_tlb_ptr[1][didx];
					if (g_arm9_tlb_tag[0][sidx] == spg && sp && g_arm9_tlb_tag[1][didx] == dpg && dp) {
						UINT32 k = cnt;
						UINT32 srem = (0x1000u - (sa & 0xFFFu)) / step;
						UINT32 drem = (0x1000u - (da & 0xFFFu)) / step;
						UINT32 crem = (UINT32)(ARM7_ICOUNT - 32) / 20u;
						if (srem < k) k = srem;
						if (drem < k) k = drem;
						if (crem < k) k = crem;
						UINT32 bytes = k * step;
						UINT8 *in = sp + (sa & 0xFFFu), *out = dp + (da & 0xFFFu);
						if (k > 0u && (out + bytes <= in || in + bytes <= out)) {
							memcpy(out, in, bytes);
							SET_REGISTER(12, src + bytes);
							ARM7REG(3) = dst + bytes;
							ARM7REG(4) = cnt - (k - 1u);
							ARM7REG(5) = cnt - k;
							SET_REGISTER(14, cnt - k);
							ARM7_ICOUNT -= (INT32)(k * 20u);
							arm9_spin_gen++;
							g_arm9_coal_iters += k;
							return k;
						}
					}
				}
			}
		}
		return 0;
	}

	/* Pattern B2: orleg2/kov2nl 16-bit counter memcpy32_2x16 (bne -10, span=32, 25 cyc/iter) */
	if (br_insn == 0x1afffff6u && span == 32u) {
		if (arm9_ppc_ld32(f_page, base_off + 0u) == 0xe0dc40b2u &&
		    arm9_ppc_ld32(f_page, base_off + 4u) == 0xe0c340b2u &&
		    arm9_ppc_ld32(f_page, base_off + 8u) == 0xe0dc40b2u &&
		    arm9_ppc_ld32(f_page, base_off + 12u) == 0xe0c340b2u &&
		    arm9_ppc_ld32(f_page, base_off + 16u) == 0xe1b0400eu &&
		    arm9_ppc_ld32(f_page, base_off + 20u) == 0xe24e5001u &&
		    arm9_ppc_ld32(f_page, base_off + 24u) == 0xe1a0e805u &&
		    arm9_ppc_ld32(f_page, base_off + 28u) == 0xe1a0e82eu) {
			UINT32 cnt = GET_REGISTER(14);
			if (cnt > 0u && cnt <= 0xFFFFu) {
				UINT32 src = GET_REGISTER(12);
				UINT32 dst = ARM7REG(3);
				if (((src | dst) & 1u) == 0u) {
					UINT32 sa = src & 0x7FFFFFFFu, da = dst & 0x7FFFFFFFu;
					UINT32 spg = sa >> 12, dpg = da >> 12;
					UINT32 sidx = spg & ARM9_TLB_MASK, didx = dpg & ARM9_TLB_MASK;
					UINT8 *sp = g_arm9_tlb_ptr[0][sidx];
					UINT8 *dp = g_arm9_tlb_ptr[1][didx];
					if (g_arm9_tlb_tag[0][sidx] == spg && sp && g_arm9_tlb_tag[1][didx] == dpg && dp) {
						UINT32 k = cnt;
						UINT32 srem = (0x1000u - (sa & 0xFFFu)) >> 2;
						UINT32 drem = (0x1000u - (da & 0xFFFu)) >> 2;
						UINT32 crem = (UINT32)(ARM7_ICOUNT - 32) / 25u;
						if (srem < k) k = srem;
						if (drem < k) k = drem;
						if (crem < k) k = crem;
						UINT32 bytes = k << 2;
						UINT8 *in = sp + (sa & 0xFFFu), *out = dp + (da & 0xFFFu);
						if (k > 0u && (out + bytes <= in || in + bytes <= out)) {
							memcpy(out, in, bytes);
							SET_REGISTER(12, src + bytes);
							ARM7REG(3) = dst + bytes;
							ARM7REG(4) = cnt - (k - 1u);
							ARM7REG(5) = cnt - k;
							SET_REGISTER(14, cnt - k);
							ARM7_ICOUNT -= (INT32)(k * 25u);
							arm9_spin_gen++;
							g_arm9_coal_iters += k;
							return k;
						}
					}
				}
			}
		}
		return 0;
	}

	/* Pattern C: ddpdojt 32-bit counter memset8/16/32 (bne -5, span=12, 11 cyc/iter) */
	if (br_insn == 0x1afffffbu && span == 12u) {
		if (arm9_ppc_ld32(f_page, base_off + 4u) == 0xe1b03002u &&
		    arm9_ppc_ld32(f_page, base_off + 8u) == 0xe2422001u) {
			UINT32 w0 = arm9_ppc_ld32(f_page, base_off);
			UINT32 step = (w0 == 0xe4c01001u) ? 1u : (w0 == 0xe0c010b2u) ? 2u : (w0 == 0xe4801004u) ? 4u : 0u;
			UINT32 cnt = ARM7REG(2);
			if (step && cnt > 0u && cnt <= 0x7FFFFFFFu) {
				UINT32 dst = ARM7REG(0);
				if ((dst & (step - 1u)) == 0u) {
					UINT32 a = dst & 0x7FFFFFFFu;
					UINT32 pg = a >> 12;
					UINT32 idx = pg & ARM9_TLB_MASK;
					UINT8 *dp = g_arm9_tlb_ptr[1][idx];
					if (g_arm9_tlb_tag[1][idx] == pg && dp != NULL) {
						UINT32 k = cnt;
						UINT32 pg_rem = (0x1000u - (a & 0xFFFu)) / step;
						UINT32 cyc_rem = (UINT32)(ARM7_ICOUNT - 32) / 11u;
						if (pg_rem < k) k = pg_rem;
						if (cyc_rem < k) k = cyc_rem;
						if (k > 0u) {
							UINT32 val = ARM7REG(1);
							UINT8 *out = dp + (a & 0xFFFu);
							if (step == 1u) {
								memset(out, (int)(val & 0xFFu), k);
							} else if (step == 2u) {
								UINT16 v16 = BURN_ENDIAN_SWAP_INT16((UINT16)val);
								UINT16 *p16 = (UINT16 *)out;
								for (UINT32 i = 0; i < k; i++) p16[i] = v16;
							} else {
								UINT32 v32 = BURN_ENDIAN_SWAP_INT32(val);
								UINT32 *p32 = (UINT32 *)out;
								for (UINT32 i = 0; i < k; i++) p32[i] = v32;
							}
							ARM7REG(0) = dst + k * step;
							ARM7REG(3) = cnt - (k - 1u);
							ARM7REG(2) = cnt - k;
							ARM7_ICOUNT -= (INT32)(k * 11u);
							arm9_spin_gen++;
							g_arm9_coal_iters += k;
							return k;
						}
					}
				}
			}
		}
		return 0;
	}

	/* Pattern D: ddpdojt 32-bit counter memcpy8/16/32 (bne -6, span=16, 14 cyc/iter) */
	if (br_insn == 0x1afffffau && span == 16u) {
		UINT32 w0 = arm9_ppc_ld32(f_page, base_off);
		UINT32 w1 = arm9_ppc_ld32(f_page, base_off + 4u);
		UINT32 w2 = arm9_ppc_ld32(f_page, base_off + 8u);
		UINT32 w3 = arm9_ppc_ld32(f_page, base_off + 12u);
		if (w2 == 0xe1b03002u && w3 == 0xe2422001u) {
			UINT32 step = (w0 == 0xe4d13001u && w1 == 0xe4c03001u) ? 1u :
			              (w0 == 0xe0d130b2u && w1 == 0xe0c030b2u) ? 2u :
			              (w0 == 0xe4913004u && w1 == 0xe4803004u) ? 4u : 0u;
			UINT32 cnt = ARM7REG(2);
			if (step && cnt > 0u && cnt <= 0x7FFFFFFFu) {
				UINT32 src = ARM7REG(1), dst = ARM7REG(0);
				if (((src | dst) & (step - 1u)) == 0u) {
					UINT32 sa = src & 0x7FFFFFFFu, da = dst & 0x7FFFFFFFu;
					UINT32 spg = sa >> 12, dpg = da >> 12;
					UINT32 sidx = spg & ARM9_TLB_MASK, didx = dpg & ARM9_TLB_MASK;
					UINT8 *sp = g_arm9_tlb_ptr[0][sidx];
					UINT8 *dp = g_arm9_tlb_ptr[1][didx];
					if (g_arm9_tlb_tag[0][sidx] == spg && sp && g_arm9_tlb_tag[1][didx] == dpg && dp) {
						UINT32 k = cnt;
						UINT32 srem = (0x1000u - (sa & 0xFFFu)) / step;
						UINT32 drem = (0x1000u - (da & 0xFFFu)) / step;
						UINT32 crem = (UINT32)(ARM7_ICOUNT - 32) / 14u;
						if (srem < k) k = srem;
						if (drem < k) k = drem;
						if (crem < k) k = crem;
						UINT32 bytes = k * step;
						UINT8 *in = sp + (sa & 0xFFFu), *out = dp + (da & 0xFFFu);
						if (k > 0u && (out + bytes <= in || in + bytes <= out)) {
							memcpy(out, in, bytes);
							ARM7REG(1) = src + bytes;
							ARM7REG(0) = dst + bytes;
							ARM7REG(3) = cnt - (k - 1u);
							ARM7REG(2) = cnt - k;
							ARM7_ICOUNT -= (INT32)(k * 14u);
							arm9_spin_gen++;
							g_arm9_coal_iters += k;
							return k;
						}
					}
				}
			}
		} else if (w0 == 0xe490c004u && w1 == 0xe481c004u && w2 == 0xe1b0c003u && w3 == 0xe2433001u) {
			UINT32 cnt = ARM7REG(3);
			if (cnt > 0u && cnt <= 0x7FFFFFFFu) {
				UINT32 src = ARM7REG(0), dst = ARM7REG(1);
				if (((src | dst) & 3u) == 0u) {
					UINT32 sa = src & 0x7FFFFFFFu, da = dst & 0x7FFFFFFFu;
					UINT32 spg = sa >> 12, dpg = da >> 12;
					UINT32 sidx = spg & ARM9_TLB_MASK, didx = dpg & ARM9_TLB_MASK;
					UINT8 *sp = g_arm9_tlb_ptr[0][sidx];
					UINT8 *dp = g_arm9_tlb_ptr[1][didx];
					if (g_arm9_tlb_tag[0][sidx] == spg && sp && g_arm9_tlb_tag[1][didx] == dpg && dp) {
						UINT32 k = cnt;
						UINT32 srem = (0x1000u - (sa & 0xFFFu)) >> 2;
						UINT32 drem = (0x1000u - (da & 0xFFFu)) >> 2;
						UINT32 crem = (UINT32)(ARM7_ICOUNT - 32) / 14u;
						if (srem < k) k = srem;
						if (drem < k) k = drem;
						if (crem < k) k = crem;
						UINT32 bytes = k << 2;
						UINT8 *in = sp + (sa & 0xFFFu), *out = dp + (da & 0xFFFu);
						if (k > 0u && (out + bytes <= in || in + bytes <= out)) {
							memcpy(out, in, bytes);
							ARM7REG(0) = src + bytes;
							ARM7REG(1) = dst + bytes;
							SET_REGISTER(12, cnt - (k - 1u));
							ARM7REG(3) = cnt - k;
							ARM7_ICOUNT -= (INT32)(k * 14u);
							arm9_spin_gen++;
							g_arm9_coal_iters += k;
							return k;
						}
					}
				}
			}
		}
		return 0;
	}

	/* Pattern E: Delay countdown loop (movs r1,r0; sub r0,r0,#1; bne -4, 9 cyc/iter) */
	if (br_insn == 0x1afffffcu && span == 8u) {
		if (arm9_ppc_ld32(f_page, base_off) == 0xe1b01000u &&
		    arm9_ppc_ld32(f_page, base_off + 4u) == 0xe2400001u) {
			UINT32 cnt = ARM7REG(0);
			if (cnt > 0u && cnt <= 0x7FFFFFFFu) {
				UINT32 k = cnt;
				UINT32 crem = (UINT32)(ARM7_ICOUNT - 32) / 9u;
				if (crem < k) k = crem;
				if (k > 0u) {
					ARM7REG(1) = cnt - (k - 1u);
					ARM7REG(0) = cnt - k;
					ARM7_ICOUNT -= (INT32)(k * 9u);
					g_arm9_coal_iters += k;
					return k;
				}
			}
		}
		return 0;
	}

	/* Pattern F: Boot word clear (bcc -5, span=12, 11 cyc/iter) */
	if (br_insn == 0x3afffffbu && span == 12u) {
		UINT32 w0 = arm9_ppc_ld32(f_page, base_off);
		UINT32 w1 = arm9_ppc_ld32(f_page, base_off + 4u);
		UINT32 w2 = arm9_ppc_ld32(f_page, base_off + 8u);
		int variant = (w0 == 0xe4831004u && w1 == 0xe28cc001u && w2 == 0xe15c0002u) ? 1 :
		              (w0 == 0xe4854004u && w1 == 0xe2866001u && w2 == 0xe3560802u) ? 2 : 0;
		if (variant) {
			UINT32 idx_v = (variant == 1) ? GET_REGISTER(12) : ARM7REG(6);
			UINT32 lim_v = (variant == 1) ? ARM7REG(2) : 0x20000u;
			UINT32 dst   = (variant == 1) ? ARM7REG(3) : ARM7REG(5);
			UINT32 val   = (variant == 1) ? ARM7REG(1) : ARM7REG(4);
			if (idx_v < lim_v && (lim_v - idx_v) > 1u && (dst & 3u) == 0u) {
				UINT32 a = dst & 0x7FFFFFFFu;
				UINT32 pg = a >> 12;
				UINT32 idx = pg & ARM9_TLB_MASK;
				UINT8 *dp = g_arm9_tlb_ptr[1][idx];
				if (g_arm9_tlb_tag[1][idx] == pg && dp) {
					UINT32 k = lim_v - idx_v - 1u;
					UINT32 pg_rem = (0x1000u - (a & 0xFFFu)) >> 2;
					UINT32 crem = (UINT32)(ARM7_ICOUNT - 32) / 11u;
					if (pg_rem < k) k = pg_rem;
					if (crem < k) k = crem;
					if (k > 0u) {
						UINT32 v32 = BURN_ENDIAN_SWAP_INT32(val);
						UINT32 *p32 = (UINT32 *)(dp + (a & 0xFFFu));
						for (UINT32 i = 0; i < k; i++) p32[i] = v32;
						if (variant == 1) {
							ARM7REG(3) = dst + (k << 2);
							SET_REGISTER(12, idx_v + k);
						} else {
							ARM7REG(5) = dst + (k << 2);
							ARM7REG(6) = idx_v + k;
						}
						ARM7_ICOUNT -= (INT32)(k * 11u);
						arm9_spin_gen++;
						g_arm9_coal_iters += k;
						return k;
					}
				}
			}
		}
		return 0;
	}

	return 0;
}

static UINT32 arm9_try_coalesce_thumb_slot_scan(UINT32 br_pc, UINT32 tgt_pc, UINT32 br_insn, const UINT8 *f_page, INT32 *t_ic_ptr)
{
	if (!f_page || *t_ic_ptr <= 96) return 0;
	if ((tgt_pc >> 12) != (br_pc >> 12)) return 0;
	const UINT32 to = tgt_pc & 0x0FFEu;
	const UINT32 bo = br_pc & 0x0FFEu;
	const UINT32 span = br_pc - tgt_pc;

	/* Pattern T1: orleg2 & kov2nl 112-slot (0x70) dirty-slot scan (43 cyc/slot) */
	if (br_insn == 0xdbe8u && span == 0x2Cu) {
		if (arm9_ppc_ld16(f_page, to)       == 0x7805u &&
		    arm9_ppc_ld16(f_page, to + 2u)  == 0x2d02u &&
		    arm9_ppc_ld16(f_page, to + 4u)  == 0xd10du &&
		    arm9_ppc_ld16(f_page, bo - 10u) == 0x300cu &&
		    arm9_ppc_ld16(f_page, bo - 8u)  == 0x1c5du &&
		    arm9_ppc_ld16(f_page, bo - 6u)  == 0x042bu &&
		    arm9_ppc_ld16(f_page, bo - 4u)  == 0x0c1bu &&
		    arm9_ppc_ld16(f_page, bo - 2u)  == 0x2b70u) {
			UINT32 idx_v = ARM7REG(3);
			if (idx_v < 0x6Fu) {
				UINT32 ptr = ARM7REG(0);
				UINT32 max_k = 0x6Fu - idx_v;
				UINT32 cyc_k = (UINT32)(*t_ic_ptr - 48) / 43u;
				if (cyc_k < max_k) max_k = cyc_k;
				UINT32 k = 0u;
				UINT32 cur_p = ptr;
				for (; k < max_k; k++) {
					UINT32 a = cur_p & 0x7FFFFFFFu;
					UINT32 pg = a >> 12;
					UINT32 tidx = pg & ARM9_TLB_MASK;
					UINT8 *rp = g_arm9_tlb_ptr[0][tidx];
					if (g_arm9_tlb_tag[0][tidx] != pg || !rp) break;
					if (rp[a & 0x0FFFu] == 2u) break;
					cur_p += 12u;
				}
				if (k > 0u) {
					ARM7REG(0) = cur_p;
					ARM7REG(3) = idx_v + k;
					ARM7REG(5) = idx_v + k;
					*t_ic_ptr -= (INT32)(k * 43u);
					g_arm9_coal_iters += k;
					return k;
				}
			}
		}
		return 0;
	}

	/* Pattern T2: ddpdojt 112-slot (0x70) dirty-slot scan (49 cyc/slot) */
	if (br_insn == 0xe5e1u && span == 0x43Au) {
		if (arm9_ppc_ld16(f_page, to)         == 0x7814u &&
		    arm9_ppc_ld16(f_page, to + 2u)    == 0x2c02u &&
		    arm9_ppc_ld16(f_page, to + 4u)    == 0xd179u &&
		    arm9_ppc_ld16(f_page, to + 0xFAu) == 0xe198u &&
		    arm9_ppc_ld16(f_page, bo - 12u)   == 0x320cu &&
		    arm9_ppc_ld16(f_page, bo - 10u)   == 0x1c5cu &&
		    arm9_ppc_ld16(f_page, bo - 8u)    == 0x0423u &&
		    arm9_ppc_ld16(f_page, bo - 6u)    == 0x0c1bu &&
		    arm9_ppc_ld16(f_page, bo - 4u)    == 0x2b70u &&
		    arm9_ppc_ld16(f_page, bo - 2u)    == 0xda00u) {
			UINT32 idx_v = ARM7REG(3);
			if (idx_v < 0x6Fu) {
				UINT32 ptr = ARM7REG(2);
				UINT32 max_k = 0x6Fu - idx_v;
				UINT32 cyc_k = (UINT32)(*t_ic_ptr - 64) / 49u;
				if (cyc_k < max_k) max_k = cyc_k;
				UINT32 k = 0u;
				UINT32 cur_p = ptr;
				for (; k < max_k; k++) {
					UINT32 a = cur_p & 0x7FFFFFFFu;
					UINT32 pg = a >> 12;
					UINT32 tidx = pg & ARM9_TLB_MASK;
					UINT8 *rp = g_arm9_tlb_ptr[0][tidx];
					if (g_arm9_tlb_tag[0][tidx] != pg || !rp) break;
					if (rp[a & 0x0FFFu] == 2u) break;
					cur_p += 12u;
				}
				if (k > 0u) {
					ARM7REG(2) = cur_p;
					ARM7REG(3) = idx_v + k;
					ARM7REG(4) = idx_v + k;
					*t_ic_ptr -= (INT32)(k * 49u);
					g_arm9_coal_iters += k;
					return k;
				}
			}
		}
		return 0;
	}

	return 0;
}
#endif

// I could prob. convert to macro, but Switchmode shouldn't occur that often in emulated code..
ARM7_INLINE void SwitchMode(int cpsr_mode_val)
{
#if defined(ARM9_MODE) && ARM9_MODE
    arm9_spin_gen++;
#endif
    UINT32 cspr = GET_CPSR & ~MODE_FLAG;
    SET_CPSR(cspr | cpsr_mode_val);
}


ARM7_INLINE UINT32 BranchLoadPC(UINT32 addr)
{
#if ARM9_MODE
    if (addr & 1)
    {
        SET_CPSR(GET_CPSR | T_MASK);
        return addr & ~1;
    }

    SET_CPSR(GET_CPSR & ~T_MASK);
    return addr & ~3;
#else
    return addr;
#endif
}


/* Decodes an Op2-style shifted-register form.  If @carry@ is non-zero the
 * shifter carry output will manifest itself as @*carry == 0@ for carry clear
 * and @*carry != 0@ for carry set.

   SJE: Rules:
   IF RC = 256, Result = no shift.
   LSL   0   = Result = RM, Carry = Old Contents of CPSR C Bit
   LSL(0,31) = Result shifted, least significant bit is in carry out
   LSL  32   = Result of 0, Carry = Bit 0 of RM
   LSL >32   = Result of 0, Carry out 0
   LSR   0   = LSR 32 (see below)
   LSR  32   = Result of 0, Carry = Bit 31 of RM
   LSR >32   = Result of 0, Carry out 0
   ASR >=32  = ENTIRE Result = bit 31 of RM
   ROR  32   = Result = RM, Carry = Bit 31 of RM
   ROR >32   = Same result as ROR n-32 until amount in range of 1-32 then follow rules
*/

static UINT32 decodeShift(UINT32 insn, UINT32 *pCarry)
{
    UINT32 k  = (insn & INSN_OP2_SHIFT) >> INSN_OP2_SHIFT_SHIFT;  // Bits 11-7
    UINT32 rm = GET_REGISTER(insn & INSN_OP2_RM);
    UINT32 t  = (insn & INSN_OP2_SHIFT_TYPE) >> INSN_OP2_SHIFT_TYPE_SHIFT;

    if ((insn & INSN_OP2_RM) == 0xf) {
        rm += 8;
    }

    /* All shift types ending in 1 are Rk, not #k */
    if (t & 1)
    {
//      LOG(("%08x:  RegShift %02x %02x\n", R15, k >> 1, GET_REGISTER(k >> 1)));
#if ARM7_DEBUG_CORE
            if ((insn & 0x80) == 0x80)
                LOG(("%08x:  RegShift ERROR (p36)\n", R15));
#endif

        // see p35 for check on this
        //k = GET_REGISTER(k >> 1) & 0x1f;

        // Keep only the bottom 8 bits for a Register Shift
        k = GET_REGISTER(k >> 1) & 0xff;

        if (k == 0) /* Register shift by 0 is a no-op for all shift types */
        {
//          LOG(("%08x:  NO-OP Regshift\n", R15));
            /* k[7:0]==0: result = Rm, carry = old C (correct per ARM ARM) */
            if (pCarry)
                *pCarry = GET_CPSR & C_MASK;
            return rm;
        }
    }
    /* Decode the shift type and perform the shift */
    switch (t >> 1)
    {
    case 0:                     /* LSL */
        // LSL  32   = Result of 0, Carry = Bit 0 of RM
        // LSL >32   = Result of 0, Carry out 0
        if (k >= 32)
        {
            if (pCarry)
                *pCarry = (k == 32) ? rm & 1 : 0;
            return 0;
        }
        else
        {
            if (pCarry)
            {
            // LSL      0   = Result = RM, Carry = Old Contents of CPSR C Bit
            // LSL (0,31)   = Result shifted, least significant bit is in carry out
            *pCarry = k ? (rm & (1 << (32 - k))) : (GET_CPSR & C_MASK);
            }
            return k ? LSL(rm, k) : rm;
        }
        break;

    case 1:                         /* LSR */
        if (k == 0 || k == 32)
        {
            if (pCarry)
                *pCarry = rm & SIGN_BIT;
            return 0;
        }
        else if (k > 32)
        {
            if (pCarry)
                *pCarry = 0;
            return 0;
        }
        else
        {
            if (pCarry)
                *pCarry = (rm & (1 << (k - 1)));
            return LSR(rm, k);
        }
        break;

    case 2:                     /* ASR */
        if (k == 0 || k > 32)
            k = 32;

        if (pCarry)
            *pCarry = (rm & (1 << (k - 1)));
        if (k >= 32)
            return rm & SIGN_BIT ? 0xffffffffu : 0;
        else
        {
            if (rm & SIGN_BIT)
                return LSR(rm, k) | (0xffffffffu << (32 - k));
            else
                return LSR(rm, k);
        }
        break;

    case 3:                     /* ROR and RRX */
        if (k)
        {
            k &= 0x1fu;  /* ROR amount mod 32; ROR(x,0) = identity */
            if (k == 0)
            {
                /* k was a non-zero multiple of 32: result = rm, carry = bit 31 */
                if (pCarry)
                    *pCarry = rm & SIGN_BIT;
                return rm;
            }
            if (pCarry)
                *pCarry = rm & (1 << (k - 1));
            return ROR(rm, k);
        }
        else
        {
            /* RRX */
            if (pCarry)
                *pCarry = (rm & 1);
            return LSR(rm, 1) | ((GET_CPSR & C_MASK) << 2);
        }
        break;
    }

    LOG(("%08x: Decodeshift error\n", R15));
    return 0;
} /* decodeShift */


static int loadInc(UINT32 pat, UINT32 rbv, UINT32 s)
{
    int i, result;
    UINT32 value;

    result = 0;
    rbv &= ~3;
    for (i = 0; i < 16; i++)
    {
        if ((pat >> i) & 1)
        {
            if (i == 15) {
                value = READ32(rbv += 4);
                if (s) /* Pull full contents from stack */
                    SET_REGISTER(15, value);
                else /* Pull only address, preserve mode & status flags */
                    SET_REGISTER(15, BranchLoadPC(value));
            } else
                SET_REGISTER(i, READ32(rbv += 4));

            result++;
        }
    }
    return result;
}

static int loadDec(UINT32 pat, UINT32 rbv, UINT32 s)
{
    int i, result;
    UINT32 value;

    result = 0;
    rbv &= ~3;
    for (i = 15; i >= 0; i--)
    {
        if ((pat >> i) & 1)
        {
            if (i == 15) {
                value = READ32(rbv -= 4);
                if (s) /* Pull full contents from stack */
                    SET_REGISTER(15, value);
                else /* Pull only address, preserve mode & status flags */
                    SET_REGISTER(15, BranchLoadPC(value));
            }
            else
                SET_REGISTER(i, READ32(rbv -= 4));
            result++;
        }
    }
    return result;
}

static int storeInc(UINT32 pat, UINT32 rbv)
{
    int i, result;

    result = 0;
    for (i = 0; i < 16; i++)
    {
        if ((pat >> i) & 1)
        {
#if ARM7_DEBUG_CORE
            if (i == 15) /* R15 is plus 12 from address of STM */
                LOG(("%08x: StoreInc on R15\n", R15));
#endif
            WRITE32(rbv += 4, GET_REGISTER(i));
            result++;
        }
    }
    return result;
} /* storeInc */

static int storeDec(UINT32 pat, UINT32 rbv)
{
    int i, result;

    result = 0;
    for (i = 15; i >= 0; i--)
    {
        if ((pat >> i) & 1)
        {
#if ARM7_DEBUG_CORE
            if (i == 15) /* R15 is plus 12 from address of STM */
                LOG(("%08x: StoreDec on R15\n", R15));
#endif
            WRITE32(rbv -= 4, GET_REGISTER(i));
            result++;
        }
    }
    return result;
} /* storeDec */

/***************************************************************************
 *                            Main CPU Funcs
 ***************************************************************************/

// CPU INIT
#if 0
static void arm7_core_init(const char *cpuname, int index)
{
    state_save_register_item_array(cpuname, index, ARM7.sArmRegister);
    state_save_register_item(cpuname, index, ARM7.pendingIrq);
    state_save_register_item(cpuname, index, ARM7.pendingFiq);
    state_save_register_item(cpuname, index, ARM7.pendingAbtD);
    state_save_register_item(cpuname, index, ARM7.pendingAbtP);
    state_save_register_item(cpuname, index, ARM7.pendingUnd);
    state_save_register_item(cpuname, index, ARM7.pendingSwi);
}
#endif

// CPU RESET
static void arm7_core_reset(void)
{
    memset(&ARM7, 0, sizeof(ARM7));

    /* start up in SVC mode with interrupts disabled. */
    SwitchMode(eARM7_MODE_SVC);
    SET_CPSR(GET_CPSR | I_MASK | F_MASK | 0x10);
    R15 = 0;
//    change_pc(R15);
	burn_until_irq = 0;
}

// Execute used to be here.. moved to separate file (arm7exec.c) to be included by cpu cores separately

// CPU CHECK IRQ STATE
// Note: couldn't find any exact cycle counts for most of these exceptions
static void arm7_check_irq_state(void)
{
    UINT32 cpsr = GET_CPSR;   /* save current CPSR */
    UINT32 pc = R15 + 4;      /* save old pc (already incremented in pipeline) */;

    /* Exception priorities:

        Reset
        Data abort
        FIRQ
        IRQ
        Prefetch abort
        Undefined instruction
        Software Interrupt
    */

    // Data Abort
    if (ARM7.pendingAbtD) {
        SwitchMode(eARM7_MODE_ABT);             /* Set ABT mode so PC is saved to correct R14 bank */
        SET_REGISTER(14, pc);                   /* save PC to R14 */
        SET_REGISTER(SPSR, cpsr);               /* Save current CPSR */
        SET_CPSR(GET_CPSR | I_MASK);            /* Mask IRQ */
        SET_CPSR(GET_CPSR & ~T_MASK);
        R15 = 0x10;                             /* IRQ Vector address */
//        change_pc(R15);
        ARM7.pendingAbtD = 0;
        return;
    }

    // FIQ
    if (ARM7.pendingFiq && (cpsr & F_MASK) == 0) {
        SwitchMode(eARM7_MODE_FIQ);             /* Set FIQ mode so PC is saved to correct R14 bank */
        SET_REGISTER(14, pc);                   /* save PC to R14 */
        SET_REGISTER(SPSR, cpsr);               /* Save current CPSR */
        SET_CPSR(GET_CPSR | I_MASK | F_MASK);   /* Mask both IRQ & FIQ */
        SET_CPSR(GET_CPSR & ~T_MASK);
        R15 = 0x1c;                             /* IRQ Vector address */
  //      change_pc(R15);
        return;
    }

    // IRQ
    if (ARM7.pendingIrq && (cpsr & I_MASK) == 0) {
        SwitchMode(eARM7_MODE_IRQ);             /* Set IRQ mode so PC is saved to correct R14 bank */
        SET_REGISTER(14, pc);                   /* save PC to R14 */
        SET_REGISTER(SPSR, cpsr);               /* Save current CPSR */
        SET_CPSR(GET_CPSR | I_MASK);            /* Mask IRQ */
        SET_CPSR(GET_CPSR & ~T_MASK);
        R15 = 0x18;                             /* IRQ Vector address */
  //      change_pc(R15);
        return;
    }

    // Prefetch Abort
    if (ARM7.pendingAbtP) {
        SwitchMode(eARM7_MODE_ABT);             /* Set ABT mode so PC is saved to correct R14 bank */
        SET_REGISTER(14, pc);                   /* save PC to R14 */
        SET_REGISTER(SPSR, cpsr);               /* Save current CPSR */
        SET_CPSR(GET_CPSR | I_MASK);            /* Mask IRQ */
        SET_CPSR(GET_CPSR & ~T_MASK);
        R15 = 0x0c;                             /* IRQ Vector address */
  //      change_pc(R15);
        ARM7.pendingAbtP = 0;
        return;
    }

    // Undefined instruction
    if (ARM7.pendingUnd) {
        SwitchMode(eARM7_MODE_UND);             /* Set UND mode so PC is saved to correct R14 bank */
        SET_REGISTER(14, pc);                   /* save PC to R14 */
        SET_REGISTER(SPSR, cpsr);               /* Save current CPSR */
        SET_CPSR(GET_CPSR | I_MASK);            /* Mask IRQ */
        SET_CPSR(GET_CPSR & ~T_MASK);
        R15 = 0x04;                             /* IRQ Vector address */
 //       change_pc(R15);
        ARM7.pendingUnd = 0;
        return;
    }

    // Software Interrupt
    if (ARM7.pendingSwi) {
        SwitchMode(eARM7_MODE_SVC);             /* Set SVC mode so PC is saved to correct R14 bank */
        // compensate for prefetch (should this also be done for normal IRQ?)
        if (T_IS_SET(GET_CPSR))
        {
                SET_REGISTER(14, pc-2);         /* save PC to R14 */
        }
        else
        {
                SET_REGISTER(14, pc);           /* save PC to R14 */
        }
        SET_REGISTER(SPSR, cpsr);               /* Save current CPSR */
        SET_CPSR(GET_CPSR | I_MASK);            /* Mask IRQ */
        SET_CPSR(GET_CPSR & ~T_MASK);           /* Go to ARM mode */
        R15 = 0x08;                             /* Jump to the SWI vector */
   //     change_pc(R15);
        ARM7.pendingSwi = 0;
        return;
    }
}

static void arm7_burn_until_irq(int state)
{
	burn_until_irq = state;
	if (state) ARM7_ICOUNT = 0;
}

// CPU - SET IRQ LINE
static void arm7_core_set_irq_line(int irqline, int state)
{
	if (state != 0) {
		burn_until_irq = 0;
	}

    switch (irqline) {

    case ARM7_IRQ_LINE: /* IRQ */
        ARM7.pendingIrq = state & 1;
        break;

    case ARM7_FIRQ_LINE: /* FIRQ */
        ARM7.pendingFiq = state & 1;
        break;

    case ARM7_ABORT_EXCEPTION:
        ARM7.pendingAbtD = state & 1;
        break;
    case ARM7_ABORT_PREFETCH_EXCEPTION:
        ARM7.pendingAbtP = state & 1;
        break;

    case ARM7_UNDEFINE_EXCEPTION:
        ARM7.pendingUnd = state & 1;
        break;
    }

    ARM7_CHECKIRQ;
}

/***************************************************************************
 *                            OPCODE HANDLING
 ***************************************************************************/

// Co-Processor Data Operation
static void HandleCoProcDO(UINT32 insn)
{
    // This instruction simply instructs the co-processor to do something, no data is returned to ARM7 core
    if (arm7_coproc_do_callback)
        arm7_coproc_do_callback(0, insn);   // simply pass entire opcode to callback - since data format is actually dependent on co-proc implementation
    else
        LOG(("%08x: Co-Processor Data Operation executed, but no callback defined!\n", R15));
}

// Co-Processor Register Transfer - To/From Arm to Co-Proc
static void HandleCoProcRT(UINT32 insn)
{

    /* xxxx 1110 oooL nnnn dddd cccc ppp1 mmmm */

    // Load (MRC) data from Co-Proc to ARM7 register
    if (insn & 0x00100000)       // Bit 20 = Load or Store
    {
        if (arm7_coproc_rt_r_callback)
        {
            UINT32 res = arm7_coproc_rt_r_callback(insn);   // RT Read handler must parse opcode & return appropriate result
            SET_REGISTER((insn >> 12) & 0xf, res);
        }
        else
        {
            /* ARM9 default CP15 handling (no external callback needed for basic operation) */
            UINT32 cp_num = (insn >> 8) & 0xf;
            if (cp_num == 15) /* CP15 system control */
            {
                UINT32 crn = (insn >> 16) & 0xf;
                UINT32 op1 = (insn >> 21) & 7;
                UINT32 crm = insn & 0xf;
                if (crn == 0 && op1 == 0 && crm == 0) /* CPU ID register */
                    SET_REGISTER((insn >> 12) & 0xf, 0x41069265); /* ARM946E-S */
                else
                    SET_REGISTER((insn >> 12) & 0xf, 0);
            }
            else
                LOG(("%08x: Co-Processor Register Transfer executed, but no RT Read callback defined!\n", R15));
        }
    }
    // Store (MCR) data from ARM7 to Co-Proc register
    else
    {
        if (arm7_coproc_rt_w_callback)
            arm7_coproc_rt_w_callback(insn, GET_REGISTER((insn >> 12) & 0xf));
        /* else: ARM9 CP15 writes (cache control etc) are safely ignored in stub mode */
    }
}

/* Data Transfer - To/From Arm to Co-Proc
   Loading or Storing, the co-proc function is responsible to read/write from the base register supplied + offset
   8 bit immediate value Base Offset address is << 2 to get the actual #

  issues - #1 - the co-proc function, needs direct access to memory reads or writes (ie, so we must send a pointer to a func)
         - #2 - the co-proc may adjust the base address (especially if it reads more than 1 word), so a pointer to the register must be used
                but the old value of the register must be restored if write back is not set..
         - #3 - when post incrementing is used, it's up to the co-proc func. to add the offset, since the transfer
                address supplied in that case, is simply the base. I suppose this is irrelevant if write back not set
                but if co-proc reads multiple address, it must handle the offset adjustment itself.
*/
// todo: test with valid instructions
static void HandleCoProcDT(UINT32 insn)
{
    UINT32 rn = (insn >> 16) & 0xf;
    UINT32 rnv = GET_REGISTER(rn);    // Get Address Value stored from Rn
    UINT32 ornv = rnv;                // Keep value of Rn
    UINT32 off = (insn & 0xff) << 2;  // Offset is << 2 according to manual
    UINT32 *prn = &ARM7REG(rn);       // Pointer to our register, so it can be changed in the callback

    // Pointers to read32/write32 functions
    void (*write32)(UINT32 addr, UINT32 data);
    UINT32 (*read32)(UINT32 addr);
    write32 = PTR_WRITE32;
    read32 = PTR_READ32;

#if ARM7_DEBUG_CORE
    if (((insn >> 16) & 0xf) == 15 && (insn & 0x200000))
        LOG(("%08x: Illegal use of R15 as base for write back value!\n", R15));
#endif

    // Pre-Increment base address (IF POST INCREMENT - CALL BACK FUNCTION MUST DO IT)
    if ((insn & 0x1000000) && off)
    {
        // Up - Down bit
        if (insn & 0x800000)
            rnv += off;
        else
            rnv -= off;
    }

    // Load (LDC) data from ARM7 memory to Co-Proc memory
    if (insn & 0x00100000)
    {
        if (arm7_coproc_dt_r_callback)
            arm7_coproc_dt_r_callback(insn, prn, read32);
        else
            LOG(("%08x: Co-Processer Data Transfer executed, but no READ callback defined!\n", R15));
    }
    // Store (STC) data from Co-Proc to ARM7 memory
    else
    {
        if (arm7_coproc_dt_w_callback)
            arm7_coproc_dt_w_callback(insn, prn, write32);
        else
            LOG(("%08x: Co-Processer Data Transfer executed, but no WRITE callback defined!\n", R15));
    }

    // If writeback not used - ensure the original value of RN is restored in case co-proc callback changed value
    if ((insn & 0x200000) == 0)
        SET_REGISTER(rn, ornv);
}

static void HandleBranch(UINT32 insn)
{
    UINT32 off = (insn & INSN_BRANCH) << 2;

    /* Save PC into LR if this is a branch with link */
    if (insn & INSN_BL)
    {
        SET_REGISTER(14, R15 + 4);
    }

    /* Sign-extend the 24-bit offset in our calculations */
    if (off & 0x2000000u)
    {
        R15 -= ((~(off | 0xfc000000u)) + 1) - 8;
    }
    else
    {
        R15 += off + 8;
    }

//    change_pc(R15);
}

static void HandleMemSingle(UINT32 insn)
{
    UINT32 rn, rnv, off, rd;

    /* Fetch the offset */
    if (insn & INSN_I)
    {
        /* Register Shift */
        off = decodeShift(insn, NULL);
    }
    else
    {
        /* Immediate Value */
        off = insn & INSN_SDT_IMM;
    }

    /* Calculate Rn, accounting for PC */
    rn = (insn & INSN_RN) >> INSN_RN_SHIFT;

    if (insn & INSN_SDT_P)
    {
        /* Pre-indexed addressing */
        if (insn & INSN_SDT_U)
        {
            rnv = (GET_REGISTER(rn) + off);
        }
        else
        {
            rnv = (GET_REGISTER(rn) - off);
        }

        if (insn & INSN_SDT_W)
        {
            SET_REGISTER(rn, rnv);

    // check writeback???
        }
        else if (rn == eR15)
        {
            rnv = rnv + 8;
        }
    }
    else
    {
        /* Post-indexed addressing */
        if (rn == eR15)
        {
            rnv = R15 + 8;
        }
        else
        {
            rnv = GET_REGISTER(rn);
        }
    }

    /* Do the transfer */
    rd = (insn & INSN_RD) >> INSN_RD_SHIFT;
    if (insn & INSN_SDT_L)
    {
        /* Load */
        if (insn & INSN_SDT_B)
        {
            SET_REGISTER(rd, (UINT32)READ8(rnv));
        }
        else
        {
            if (rd == eR15)
            {
                R15 = BranchLoadPC(READ32(rnv));
                R15 -= 4;
           //     change_pc(R15);
                // LDR, PC takes 2S + 2N + 1I (5 total cycles)
                ARM7_ICOUNT -= 2;
            }
            else
            {
                SET_REGISTER(rd, READ32(rnv));
            }
        }
    }
    else
    {
        /* Store */
        if (insn & INSN_SDT_B)
        {
#if ARM7_DEBUG_CORE
                if (rd == eR15)
                    LOG(("Wrote R15 in byte mode\n"));
#endif

            WRITE8(rnv, (UINT8) GET_REGISTER(rd) & 0xffu);
        }
        else
        {
#if ARM7_DEBUG_CORE
                if (rd == eR15)
                    LOG(("Wrote R15 in 32bit mode\n"));
#endif

            //WRITE32(rnv, rd == eR15 ? R15 + 8 : GET_REGISTER(rd));
            WRITE32(rnv, rd == eR15 ? R15 + 8 + 4 : GET_REGISTER(rd)); // manual says STR rd = PC, +12
        }
        // Store takes only 2 N Cycles, so add + 1
        ARM7_ICOUNT += 1;
    }

    /* Do post-indexing writeback */
    if (!(insn & INSN_SDT_P)/* && (insn & INSN_SDT_W)*/)
    {
        if (insn & INSN_SDT_U)
        {
            /* Writeback is applied in pipeline, before value is read from mem,
                so writeback is effectively ignored */
            if (rd == rn) {
                SET_REGISTER(rn, GET_REGISTER(rd));
                // todo: check for offs... ?
            }
            else {

                if ((insn & INSN_SDT_W) != 0)
                    LOG(("%08x:  RegisterWritebackIncrement %d %d %d\n", R15, (insn & INSN_SDT_P) != 0, (insn & INSN_SDT_W) != 0, (insn & INSN_SDT_U) != 0));

                SET_REGISTER(rn, (rnv + off));
            }
        }
        else
        {
            /* Writeback is applied in pipeline, before value is read from mem,
                so writeback is effectively ignored */
            if (rd == rn) {
                SET_REGISTER(rn, GET_REGISTER(rd));
            }
            else {
                SET_REGISTER(rn, (rnv - off));

                if ((insn & INSN_SDT_W) != 0)
                    LOG(("%08x:  RegisterWritebackDecrement %d %d %d\n", R15, (insn & INSN_SDT_P) != 0, (insn & INSN_SDT_W) != 0, (insn & INSN_SDT_U) != 0));
            }
        }
    }

//  ARM7_CHECKIRQ

} /* HandleMemSingle */

static void HandleHalfWordDT(UINT32 insn)
{
    UINT32 rn, rnv, off, rd;

    // Immediate or Register Offset?
    if (insn & 0x400000) {               // Bit 22 - 1 = immediate, 0 = register
        // imm. value in high nibble (bits 8-11) and lo nibble (bit 0-3)
        off = (((insn >> 8) & 0x0f) << 4) | (insn & 0x0f);
    }
    else {
        // register
        off = GET_REGISTER(insn & 0x0f);
    }

    /* Calculate Rn, accounting for PC */
    rn = (insn & INSN_RN) >> INSN_RN_SHIFT;

    if (insn & INSN_SDT_P)
    {
        /* Pre-indexed addressing */
        if (insn & INSN_SDT_U)
        {
            rnv = (GET_REGISTER(rn) + off);
        }
        else
        {
            rnv = (GET_REGISTER(rn) - off);
        }

        if (insn & INSN_SDT_W)
        {
            SET_REGISTER(rn, rnv);

        // check writeback???
        }
        else if (rn == eR15)
        {
            rnv = (rnv) + 8;
        }
    }
    else
    {
        /* Post-indexed addressing */
        if (rn == eR15)
        {
            rnv = R15 + 8;
        }
        else
        {
            rnv = GET_REGISTER(rn);
        }
    }

    /* Do the transfer */
    rd = (insn & INSN_RD) >> INSN_RD_SHIFT;


#if ARM9_MODE
    /* ARMv5TE: LDRD (L=0 SH=10) / STRD (L=0 SH=11) -- doubleword load/store
       These reuse the previously-undefined L=0 SH!=01 encoding space. */
    if (!(insn & INSN_SDT_L)) {
        UINT32 sh = (insn >> 5) & 3;
        if (sh == 2) {
            /* LDRD Rd, [Rn, #off] -- load 64 bits into Rd and Rd+1 */
            SET_REGISTER(rd,     READ32(rnv));
            SET_REGISTER(rd + 1, READ32(rnv + 4));
            R15 += 4;
            /* Post-indexed writeback */
            if (!(insn & INSN_SDT_P)) {
                if (insn & INSN_SDT_U)
                    SET_REGISTER(rn, GET_REGISTER(rn) + off);
                else
                    SET_REGISTER(rn, GET_REGISTER(rn) - off);
            }
            return;
        } else if (sh == 3) {
            /* STRD Rd, [Rn, #off] -- store Rd and Rd+1 as 64 bits */
            WRITE32(rnv,     GET_REGISTER(rd));
            WRITE32(rnv + 4, GET_REGISTER(rd + 1));
            R15 += 4;
            if (!(insn & INSN_SDT_P)) {
                if (insn & INSN_SDT_U)
                    SET_REGISTER(rn, GET_REGISTER(rn) + off);
                else
                    SET_REGISTER(rn, GET_REGISTER(rn) - off);
            }
            return;
        }
        /* sh == 1: STRH -- fall through to existing code */
    }
#endif

    /* Load */
    if (insn & INSN_SDT_L)
    {
        // Signed?
        if (insn & 0x40)
        {
            UINT32 newval = 0;

            // Signed Half Word?
            if (insn & 0x20) {
#if ARM9_MODE
                newval = (UINT32)(INT32)(INT16)(UINT16)READ16(rnv & ~1);
#else
                UINT16 signbyte, databyte;
                databyte = READ16(rnv) & 0xFFFF;
                signbyte = (databyte & 0x8000) ? 0xffff : 0;
                newval = (UINT32)(signbyte << 16)|databyte;
#endif
            }
            // Signed Byte
            else {
                UINT8 databyte;
                UINT32 signbyte;
                databyte = READ8(rnv) & 0xff;
                signbyte = (databyte & 0x80) ? 0xffffff : 0;
                newval = (UINT32)(signbyte << 8)|databyte;
            }

            // PC?
            if (rd == eR15)
            {
                R15 = newval + 8;
                // LDR(H,SH,SB) PC takes 2S + 2N + 1I (5 total cycles)
                ARM7_ICOUNT -= 2;

            }
            else
            {
                SET_REGISTER(rd, newval);
                R15 += 4;
            }
        }
        // Unsigned Half Word
        else
        {
            if (rd == eR15)
            {
                R15 = READ16(rnv) + 8;
            }
            else
            {
                SET_REGISTER(rd, READ16(rnv));
                R15 += 4;
            }
        }


    }
    /* Store */
    else
    {
        // WRITE16(rnv, rd == eR15 ? R15 + 8 : GET_REGISTER(rd));
        WRITE16(rnv, rd == eR15 ? R15 + 8 + 4 : GET_REGISTER(rd)); // manual says STR RD=PC, +12 of address
        if (rn != eR15)
            R15 += 4;
        // STRH takes 2 cycles, so we add + 1
        ARM7_ICOUNT += 1;
    }



    // SJE: No idea if this writeback code works or makes sense here..

    /* Do post-indexing writeback */
    if (!(insn & INSN_SDT_P)/* && (insn & INSN_SDT_W)*/)
    {
        if (insn & INSN_SDT_U)
        {
            /* Writeback is applied in pipeline, before value is read from mem,
                so writeback is effectively ignored */
            if (rd == rn) {
                SET_REGISTER(rn, GET_REGISTER(rd));
                // todo: check for offs... ?
            }
            else {

                if ((insn & INSN_SDT_W) != 0)
                    LOG(("%08x:  RegisterWritebackIncrement %d %d %d\n", R15, (insn & INSN_SDT_P) != 0, (insn & INSN_SDT_W) != 0, (insn & INSN_SDT_U) != 0));

                SET_REGISTER(rn, (rnv + off));
            }
        }
        else
        {
            /* Writeback is applied in pipeline, before value is read from mem,
                so writeback is effectively ignored */
            if (rd == rn) {
                SET_REGISTER(rn, GET_REGISTER(rd));
            }
            else {
                SET_REGISTER(rn, (rnv - off));

                if ((insn & INSN_SDT_W) != 0)
                    LOG(("%08x:  RegisterWritebackDecrement %d %d %d\n", R15, (insn & INSN_SDT_P) != 0, (insn & INSN_SDT_W) != 0, (insn & INSN_SDT_U) != 0));
            }
        }
    }
 //   change_pc(R15);
}

static void HandleSwap(UINT32 insn)
{
    UINT32 rn, rm, rd, tmp;

    rn = GET_REGISTER((insn >> 16) & 0xf);  // reg. w/read address
    rm = GET_REGISTER(insn & 0xf);          // reg. w/write address
    rd = (insn >> 12) & 0xf;                // dest reg

#if ARM7_DEBUG_CORE
    if (rn == 15 || rm == 15 || rd == 15)
        LOG(("%08x: Illegal use of R15 in Swap Instruction\n", R15));
#endif

    // can be byte or word
    if (insn & 0x400000)
    {
        tmp = READ8(rn);
        WRITE8(rn, rm);
        SET_REGISTER(rd, tmp);
    }
    else
    {
        tmp = READ32(rn);
        WRITE32(rn, rm);
        SET_REGISTER(rd, tmp);
    }

    R15 += 4;
    // Instruction takes 1S+2N+1I cycles - so we subtract one more..
    ARM7_ICOUNT -= 1;
}

static void HandlePSRTransfer(UINT32 insn)
{
    int reg = (insn & 0x400000) ? SPSR : eCPSR; // Either CPSR or SPSR
    UINT32 newval, val = 0;
    UINT32 oldmode = GET_CPSR & MODE_FLAG;

    // get old value of CPSR/SPSR
    newval = GET_REGISTER(reg);

    // MSR (bit 21 set) - Copy value to CPSR/SPSR
    if ((insn & 0x00200000))
    {
        // Immediate Value?
        if (insn & INSN_I) {
            // Value can be specified for a Right Rotate, 2x the value specified.
            int by = (insn & INSN_OP2_ROTATE) >> INSN_OP2_ROTATE_SHIFT;
            if (by)
                val = ROR(insn & INSN_OP2_IMM, by << 1);
            else
                val = insn & INSN_OP2_IMM;
        }
        // Value from Register
        else
        {
            val = GET_REGISTER(insn & 0x0f);
        }

        // apply field code bits
        if (reg == eCPSR)
        {
            if (oldmode != eARM7_MODE_USER)
            {
                if (insn & 0x00010000)
                {
                    newval = (newval & 0xffffff00) | (val & 0x000000ff);
                }
                if (insn & 0x00020000)
                {
                    newval = (newval & 0xffff00ff) | (val & 0x0000ff00);
                }
                if (insn & 0x00040000)
                {
                    newval = (newval & 0xff00ffff) | (val & 0x00ff0000);
                }
            }

            // status flags can be modified regardless of mode
            if (insn & 0x00080000)
            {
                // TODO for non ARMv5E mask should be 0xf0000000 (ie mask Q bit)
                newval = (newval & 0x00ffffff) | (val & 0xf8000000);
            }
        }
        else    // SPSR has stricter requirements
        {
            if (((GET_CPSR & 0x1f) > 0x10) && ((GET_CPSR & 0x1f) < 0x1f))
            {
                if (insn & 0x00010000)
                {
                    newval = (newval & 0xffffff00) | (val & 0xff);
                }
                if (insn & 0x00020000)
                {
                    newval = (newval & 0xffff00ff) | (val & 0xff00);
                }
                if (insn & 0x00040000)
                {
                    newval = (newval & 0xff00ffff) | (val & 0xff0000);
                }
                if (insn & 0x00080000)
                {
                    // TODO for non ARMv5E mask should be 0xf0000000 (ie mask Q bit)
                    newval = (newval & 0x00ffffff) | (val & 0xf8000000);
                }
            }
        }

        // force valid mode
        newval |= 0x10;

        // Update the Register
        SET_REGISTER(reg, newval);

        // Switch to new mode if changed
        if ((newval & MODE_FLAG) != oldmode)
            SwitchMode(GET_MODE);

    }
    // MRS (bit 21 clear) - Copy CPSR or SPSR to specified Register
    else
    {
        SET_REGISTER((insn >> 12)& 0x0f, GET_REGISTER(reg));
    }
}

static void HandleALU(UINT32 insn)
{
    UINT32 op2, sc = 0, rd, rn, opcode;
    UINT32 by, rdn;
 //   UINT32 oldR15 = R15;

    opcode = (insn & INSN_OPCODE) >> INSN_OPCODE_SHIFT;

    rd = 0;
    rn = 0;

    /* --------------*/
    /* Construct Op2 */
    /* --------------*/

    /* Immediate constant */
    if (insn & INSN_I)
    {
        by = (insn & INSN_OP2_ROTATE) >> INSN_OP2_ROTATE_SHIFT;
        if (by)
        {
            op2 = ROR(insn & INSN_OP2_IMM, by << 1);
            sc = op2 & SIGN_BIT;
        }
        else
        {
            op2 = insn & INSN_OP2;      // SJE: Shouldn't this be INSN_OP2_IMM?
            sc = GET_CPSR & C_MASK;
        }
    }
    /* Op2 = Register Value */
    else
    {
        op2 = decodeShift(insn, (insn & INSN_S) ? &sc : NULL);

        // LD TODO sc will always be 0 if this applies
        if (!(insn & INSN_S))
            sc = 0;
    }

    // LD TODO this comment is wrong
    /* Calculate Rn to account for pipelining */
    if ((opcode & 0xd) != 0xd) /* No Rn in MOV */
    {
        if ((rn = (insn & INSN_RN) >> INSN_RN_SHIFT) == eR15)
        {
#if ARM7_DEBUG_CORE
            LOG(("%08x:  Pipelined R15 (Shift %d)\n", R15, (insn & INSN_I ? 8 : insn & 0x10u ? 12 : 12)));
#endif
            rn = R15 + 8;
        }
        else
        {
            rn = GET_REGISTER(rn);
        }
    }

    /* Perform the operation */

    switch (opcode)
    {
    /* Arithmetic operations */
    case OPCODE_SBC:
        rd = (rn - op2 - (GET_CPSR & C_MASK ? 0 : 1));
        HandleALUSubFlags(rd, rn, op2);
        break;
    case OPCODE_CMP:
    case OPCODE_SUB:
        rd = (rn - op2);
        HandleALUSubFlags(rd, rn, op2);
        break;
    case OPCODE_RSC:
        rd = (op2 - rn - (GET_CPSR & C_MASK ? 0 : 1));
        HandleALUSubFlags(rd, op2, rn);
        break;
    case OPCODE_RSB:
        rd = (op2 - rn);
        HandleALUSubFlags(rd, op2, rn);
        break;
    case OPCODE_ADC:
        rd = (rn + op2 + ((GET_CPSR & C_MASK) >> C_BIT));
        HandleALUAddFlags(rd, rn, op2);
        break;
    case OPCODE_CMN:
    case OPCODE_ADD:
        rd = (rn + op2);
        HandleALUAddFlags(rd, rn, op2);
        break;

    /* Logical operations */
    case OPCODE_AND:
    case OPCODE_TST:
        rd = rn & op2;
        HandleALULogicalFlags(rd, sc);
        break;
    case OPCODE_BIC:
        rd = rn & ~op2;
        HandleALULogicalFlags(rd, sc);
        break;
    case OPCODE_TEQ:
    case OPCODE_EOR:
        rd = rn ^ op2;
        HandleALULogicalFlags(rd, sc);
        break;
    case OPCODE_ORR:
        rd = rn | op2;
        HandleALULogicalFlags(rd, sc);
        break;
    case OPCODE_MOV:
        rd = op2;
        HandleALULogicalFlags(rd, sc);
        break;
    case OPCODE_MVN:
        rd = (~op2);
        HandleALULogicalFlags(rd, sc);
        break;
    }

    /* Put the result in its register if not one of the test only opcodes (TST,TEQ,CMP,CMN) */
    rdn = (insn & INSN_RD) >> INSN_RD_SHIFT;
    if ((opcode & 0xc) != 0x8)
    {
        // If Rd = R15, but S Flag not set, Result is placed in R15, but CPSR is not affected (page 44)
        if (rdn == eR15 && !(insn & INSN_S))
        {
            R15 = rd;
        }
        else
        {
            // Rd = 15 and S Flag IS set, Result is placed in R15, and current mode SPSR moved to CPSR
            if (rdn == eR15) {

                // Update CPSR from SPSR
                SET_CPSR(GET_REGISTER(SPSR));
                SwitchMode(GET_MODE);

                R15 = rd;

                /* IRQ masks may have changed in this instruction */
//              ARM7_CHECKIRQ;
            }
            else
                /* S Flag is set - Write results to register & update CPSR (which was already handled using HandleALU flag macros) */
                SET_REGISTER(rdn, rd);
        }
    }
    // SJE: Don't think this applies any more.. (see page 44 at bottom)
    /* TST & TEQ can affect R15 (the condition code register) with the S bit set */
    else if (rdn == eR15)
    {
        if (insn & INSN_S) {
#if ARM7_DEBUG_CORE
                LOG(("%08x: TST class on R15 s bit set\n", R15));
#endif
            R15 = rd;

            /* IRQ masks may have changed in this instruction */
//          ARM7_CHECKIRQ;
        }
        else
        {
#if ARM7_DEBUG_CORE
                LOG(("%08x: TST class on R15 no s bit set\n", R15));
#endif
        }
    }

 //   if (oldR15 != R15)
//        change_pc(R15);
}

static void HandleMul(UINT32 insn)
{
    UINT32 r;

    /* Do the basic multiply of Rm and Rs */
    r = GET_REGISTER(insn & INSN_MUL_RM) *
        GET_REGISTER((insn & INSN_MUL_RS) >> INSN_MUL_RS_SHIFT);

#if ARM7_DEBUG_CORE
    if ((insn & INSN_MUL_RM) == 0xf ||
        ((insn & INSN_MUL_RS) >> INSN_MUL_RS_SHIFT) == 0xf ||
        ((insn & INSN_MUL_RN) >> INSN_MUL_RN_SHIFT) == 0xf)
        LOG(("%08x:  R15 used in mult\n", R15));
#endif

    /* Add on Rn if this is a MLA */
    if (insn & INSN_MUL_A)
    {
        r += GET_REGISTER((insn & INSN_MUL_RN) >> INSN_MUL_RN_SHIFT);
    }

    /* Write the result */
    SET_REGISTER((insn & INSN_MUL_RD) >> INSN_MUL_RD_SHIFT, r);

    /* Set N and Z if asked */
    if (insn & INSN_S)
    {
        SET_CPSR((GET_CPSR & ~(N_MASK | Z_MASK)) | HandleALUNZFlags(r));
    }
}

// todo: add proper cycle counts
static void HandleSMulLong(UINT32 insn)
{
    INT32 rm, rs;
    UINT32 rhi, rlo;
    INT64 res = 0;

    rm  = (INT32)GET_REGISTER(insn & 0xf);
    rs  = (INT32)GET_REGISTER(((insn >> 8) & 0xf));
    rhi = (insn >> 16) & 0xf;
    rlo = (insn >> 12) & 0xf;

#if ARM7_DEBUG_CORE
        if ((insn & 0xf) == 15 || ((insn >> 8) & 0xf) == 15 || ((insn >> 16) & 0xf) == 15 || ((insn >> 12) & 0xf) == 15)
            LOG(("%08x: Illegal use of PC as a register in SMULL opcode\n", R15));
#endif

    /* Perform the multiplication */
    res = (INT64)rm * rs;

    /* Add on Rn if this is a MLA */
    if (insn & INSN_MUL_A)
    {
        INT64 acum = (INT64)((((INT64)(GET_REGISTER(rhi))) << 32) | GET_REGISTER(rlo));
        res += acum;
    }

    /* Write the result (upper dword goes to RHi, lower to RLo) */
    SET_REGISTER(rhi, res >> 32);
    SET_REGISTER(rlo, res & 0xFFFFFFFF);

    /* Set N and Z if asked */
    if (insn & INSN_S)
    {
        SET_CPSR((GET_CPSR & ~(N_MASK | Z_MASK)) | HandleLongALUNZFlags(res));
    }
}

// todo: add proper cycle counts
static void HandleUMulLong(UINT32 insn)
{
    UINT32 rm, rs;
    UINT32 rhi, rlo;
    UINT64 res = 0;

    rm  = (INT32)GET_REGISTER(insn & 0xf);
    rs  = (INT32)GET_REGISTER(((insn >> 8) & 0xf));
    rhi = (insn >> 16) & 0xf;
    rlo = (insn >> 12) & 0xf;

#if ARM7_DEBUG_CORE
        if (((insn & 0xf) == 15) || (((insn >> 8) & 0xf) == 15) || (((insn >> 16) & 0xf) == 15) || (((insn >> 12) & 0xf) == 15)
            LOG(("%08x: Illegal use of PC as a register in SMULL opcode\n", R15));
#endif

    /* Perform the multiplication */
    res = (UINT64)rm * rs;

    /* Add on Rn if this is a MLA */
    if (insn & INSN_MUL_A)
    {
        UINT64 acum = (UINT64)((((UINT64)(GET_REGISTER(rhi))) << 32) | GET_REGISTER(rlo));
        res += acum;
    }

    /* Write the result (upper dword goes to RHi, lower to RLo) */
    SET_REGISTER(rhi, res >> 32);
    SET_REGISTER(rlo, res & 0xFFFFFFFF);

    /* Set N and Z if asked */
    if (insn & INSN_S)
    {
        SET_CPSR((GET_CPSR & ~(N_MASK | Z_MASK)) | HandleLongALUNZFlags(res));
    }
}

static void HandleMemBlock(UINT32 insn)
{
    UINT32 rb = (insn & INSN_RN) >> INSN_RN_SHIFT;
    UINT32 rbp = GET_REGISTER(rb);
//    UINT32 oldR15 = R15;
    int result;

#if ARM7_DEBUG_CORE
    if (rbp & 3)
        LOG(("%08x: Unaligned Mem Transfer @ %08x\n", R15, rbp));
#endif

    // We will specify the cycle count for each case, so remove the -3 that occurs at the end
    ARM7_ICOUNT += 3;

    if (insn & INSN_BDT_L)
    {
        /* Loading */
        if (insn & INSN_BDT_U)
        {
            /* Incrementing */
            if (!(insn & INSN_BDT_P))
            {
                rbp = rbp + (- 4);
            }

            // S Flag Set, but R15 not in list = User Bank Transfer
            if (insn & INSN_BDT_S && (insn & 0x8000) == 0)
            {
                // set to user mode - then do the transfer, and set back
                int curmode = GET_MODE;
                SwitchMode(eARM7_MODE_USER);
                LOG(("%08x: User Bank Transfer not fully tested - please check if working properly!\n", R15));
                result = loadInc(insn & 0xffff, rbp, insn & INSN_BDT_S);
                // todo - not sure if Writeback occurs on User registers also..
                SwitchMode(curmode);
            }
            else
                result = loadInc(insn & 0xffff, rbp, insn & INSN_BDT_S);

            if (insn & INSN_BDT_W)
            {
#if ARM7_DEBUG_CORE
                    if (rb == 15)
                        LOG(("%08x:  Illegal LDRM writeback to r15\n", R15));
#endif
                SET_REGISTER(rb, GET_REGISTER(rb) + result * 4);
            }

            // R15 included? (NOTE: CPSR restore must occur LAST otherwise wrong registers restored!)
            if (insn & 0x8000) {
                R15 -= 4;     // SJE: I forget why i did this?
                // S - Flag Set? Signals transfer of current mode SPSR->CPSR
                if (insn & INSN_BDT_S) {
                    SET_CPSR(GET_REGISTER(SPSR));
                    SwitchMode(GET_MODE);
                }
            }
            // LDM PC - takes 1 extra cycle
            ARM7_ICOUNT -= 1;
        }
        else
        {
            /* Decrementing */
            if (!(insn & INSN_BDT_P))
            {
                rbp = rbp - (- 4);
            }

            // S Flag Set, but R15 not in list = User Bank Transfer
            if (insn & INSN_BDT_S && ((insn & 0x8000) == 0))
            {
                // set to user mode - then do the transfer, and set back
                int curmode = GET_MODE;
                SwitchMode(eARM7_MODE_USER);
                LOG(("%08x: User Bank Transfer not fully tested - please check if working properly!\n", R15));
                result = loadDec(insn & 0xffff, rbp, insn & INSN_BDT_S);
                // todo - not sure if Writeback occurs on User registers also..
                SwitchMode(curmode);
            }
            else
                result = loadDec(insn & 0xffff, rbp, insn & INSN_BDT_S);

            if (insn & INSN_BDT_W)
            {
                if (rb == 0xf)
                    LOG(("%08x:  Illegal LDRM writeback to r15\n", R15));
                SET_REGISTER(rb, GET_REGISTER(rb)-result*4);
            }

            // R15 included? (NOTE: CPSR restore must occur LAST otherwise wrong registers restored!)
            if (insn & 0x8000) {
                R15 -= 4;     // SJE: I forget why i did this?
                // S - Flag Set? Signals transfer of current mode SPSR->CPSR
                if (insn & INSN_BDT_S) {
                    SET_CPSR(GET_REGISTER(SPSR));
                    SwitchMode(GET_MODE);
                }
                // LDM PC - takes 1 extra cycle
                ARM7_ICOUNT -= 1;
            }

            // LDM (NO PC) takes nS + 1n + 1I cycles (n = # of register transfers)
            ARM7_ICOUNT -= result + 1 + 1;
        }
    } /* Loading */
    else
    {
        /* Storing */
        if (insn & (1 << eR15))
        {
#if ARM7_DEBUG_CORE
                LOG(("%08x: Writing R15 in strm\n", R15));
#endif
            /* special case handling if writing to PC */
            R15 += 12;
        }
        if (insn & INSN_BDT_U)
        {
            /* Incrementing */
            if (!(insn & INSN_BDT_P))
            {
                rbp = rbp + (- 4);
            }

            // S Flag Set, but R15 not in list = User Bank Transfer
            if (insn & INSN_BDT_S && (insn & 0x8000) == 0)
            {
                // todo: needs to be tested..

                // set to user mode - then do the transfer, and set back
                int curmode = GET_MODE;
                SwitchMode(eARM7_MODE_USER);
                LOG(("%08x: User Bank Transfer not fully tested - please check if working properly!\n", R15));
                result = storeInc(insn & 0xffff, rbp);
                // todo - not sure if Writeback occurs on User registers also..
                SwitchMode(curmode);
            }
            else
                result = storeInc(insn & 0xffff, rbp);

            if (insn & INSN_BDT_W)
            {
                SET_REGISTER(rb, GET_REGISTER(rb) + result * 4);
            }
        }
        else
        {
            /* Decrementing */
            if (!(insn & INSN_BDT_P))
            {
                rbp = rbp - (-4);
            }

            // S Flag Set, but R15 not in list = User Bank Transfer
            if (insn & INSN_BDT_S && (insn & 0x8000) == 0)
            {
                // set to user mode - then do the transfer, and set back
                int curmode = GET_MODE;
                SwitchMode(eARM7_MODE_USER);
                LOG(("%08x: User Bank Transfer not fully tested - please check if working properly!\n", R15));
                result = storeDec(insn & 0xffff, rbp);
                // todo - not sure if Writeback occurs on User registers also..
                SwitchMode(curmode);
            }
            else
                result = storeDec(insn & 0xffff, rbp);

            if (insn & INSN_BDT_W)
            {
                SET_REGISTER(rb, GET_REGISTER(rb) - result * 4);
            }
        }
        if (insn & (1 << eR15))
            R15 -= 12;

        // STM takes (n+1)S+2N+1I cycles (n = # of register transfers)
        ARM7_ICOUNT -= (result + 1) + 2 + 1;
    }

 //   if (oldR15 != R15)
 //       change_pc(R15);
} /* HandleMemBlock */
