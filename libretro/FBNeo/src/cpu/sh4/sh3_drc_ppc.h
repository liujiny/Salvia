// SH3 integer block recompiler for the Xbox 360's big-endian PowerPC CPU.
// Included by sh4.cpp: the interpreter remains the authority for slow paths.
// Generated leaf functions use only volatile r0/r3-r12, CR0 and XER. No calls,
// stack frames, nonvolatile registers, or floating point state are involved.
#ifndef FBNEO_SH3_DRC_PPC_H
#define FBNEO_SH3_DRC_PPC_H

#if defined(LSB_FIRST) || (!defined(_XBOX) && !defined(__powerpc__))
#error The SH3 PPC recompiler requires a 32-bit big-endian PowerPC ABI
#endif
#ifdef _XBOX
#include <ppcintrinsics.h>
#else
#include <sys/mman.h>
#endif
#include "sh3_aot_profile.h"

// Arena size override, so the host differential harness can select an arena
// size from otherwise identical sources. Overflow runs the full reset in
// compile(), which discards every compiled block and makes the guest rebuild
// its whole native working set through the interpreter fallback.
//
// The 131072-entry table removes the set conflicts that made the arena fill
// up, so the measured knee is now 20 MiB: the host sweep recorded the same
// 43214 rebuilds and the same 17 MiB high-water mark at 20, 24, 32 and 64 MiB,
// while 16 MiB already regressed to 58511 rebuilds. On a 512 MiB console the
// arena is a static array in .bss, and the Xenos compositor still has to find
// room for its atlas, so the arena is pinned to the knee instead of the cap.
#ifndef SH3_PPC_CACHE_BYTES
// The fused blocks of the delayed-conditional fall-through grow the live code
// by about 40% (host: 1.23M -> 1.79M arena words at 60 frames, 3.72M -> 5.24M
// at 1800), so the working set reaches a 20 MiB arena inside one 3,500-frame
// console window and the ring starts reusing 1 MiB sectors. 32 MiB is the size
// the pre-ring sweep measured as the default; it keeps the same state inside
// 32 MiB arena keeps the working set bounded within 16 ring sectors while
// preserving crucial title RAM for 160MB-footprint games (ddpsdoj).
#define SH3_PPC_CACHE_BYTES (32 * 1024 * 1024)
#endif

// How many instructions past a delayed conditional's delay slot the fused
// fall-through may still absorb before the block ends. Absorbing the whole
// straight-line run duplicates that run into every predecessor: the console
// image measured +61% generated words, +55-80% budget-boundary interpreter
// steps and a worse tail for the -16.5% of entries the fusion removed. The
// 2026-10-10 console A/B re-ran the uncapped version against the 32 MiB arena
// (which does remove the arena pressure: 63.6% instead of 99.9%) and found the
// cost that survives it -- a fused block no longer fits the remaining slice
// budget, so the outer loop bails, interprets one instruction and re-enters:
// +73% chained dispatcher invocations per frame, worth more than the entries
// the fusion removes. This keeps the first few instructions, which is where
// the saved entries are. 0 restores the pre-fusion behaviour.
#ifndef SALVIA_CV1K_FUSE_CAP
#define SALVIA_CV1K_FUSE_CAP 8
#endif

// Number of block-table entries, four ways per set. The original 32768-entry
// table thrashing on set conflicts was measured as the dominant rebuild cause
// on CV1000; the override lets host differential tests size it from identical
// sources.
#ifndef SH3_PPC_TABLE_SIZE
#define SH3_PPC_TABLE_SIZE 131072
#endif

// Arena sector size. The code arena is a ring of sectors and a block never
// straddles a sector boundary, so reusing a sector can be made safe by
// invalidating exactly the block-table slots that were compiled into it — a
// bounded cost — instead of discarding every compiled block in the cache.
// 2 MiB keeps the alignment waste under 1% while ensuring SECTOR_COUNT <= 32
// so the sector index fits into the 5-bit field of slot_sector without overflow.
#ifndef SH3_PPC_SECTOR_BYTES
#define SH3_PPC_SECTOR_BYTES (2 * 1024 * 1024)
#endif

namespace Sh3Ppc {
enum { CACHE_BYTES = SH3_PPC_CACHE_BYTES, TABLE_SIZE = SH3_PPC_TABLE_SIZE, WAYS = 4, CACHE_SETS = TABLE_SIZE / WAYS,
       CACHE_WORDS = CACHE_BYTES / 4, MAX_INSNS = 32, MAX_WORDS = 4096 };
// One sector, or the whole arena when a test override makes it smaller.
enum { SECTOR_WORDS = (SH3_PPC_SECTOR_BYTES >= SH3_PPC_CACHE_BYTES) ? CACHE_WORDS : SH3_PPC_SECTOR_BYTES / 4,
       SECTOR_COUNT = (CACHE_WORDS + SECTOR_WORDS - 1) / SECTOR_WORDS };
// Fixed resident registers: r3=&sh3_ppc_state (read-only), r4=ram_base, r5=code_stamp,
// r6=return code (completed), r7=emit_tail pc, r8/r10=specials scratch,
// r9=intra-block JIT T COPY bit (free across block body; scratch in shared tail),
// r11/r12/r0=scratch, r14..r29=SH3 R0..R15, r30=SH3 SR, r31=icount.
enum { TRAMPOLINE_WORDS = 256, RAM_BASE_REG = 4, STAMP_BASE_REG = 5, RET_REG = 6,
       T_COPY_REG = 9, GUEST_R0_REG = 14, GUEST_SR_REG = 30, ICOUNT_REG = 31 };
// Level 1 COLD SPLIT: 32 KiB bidirectional sub-windows inside each 2 MiB sector.
// Hot code grows upward from win_start (16 B aligned); cold stubs/exits grow
// downward from win_end. 8160 words = 32,640 B < +32,764 B max bc +BD
// displacement (and 128 B aligned: 255 Xenon L1I lines).
enum { WIN_WORDS = 8160, MAX_COLD_WORDS = 3072 };
enum { G_SR = 16, G_MACL, G_MACH, G_PR, G_GBR };
#define SO(field) ((int)offsetof(Sh3PpcState, field))

#include "sh3_drc_block.h"
// Four tags share one cache line. Separate metadata keeps misses from
// touching four instruction snapshots. Round-robin eviction runs on misses.
struct Lookup { UINT32 tag[WAYS]; unsigned next; };
static Lookup *lookup;
static Block *blocks;
// Shadow dispatch record (docs/optimization/2026-10-10-cv1k-link-gate.md): one
// copy of a block's record per set index, keyed there by the pc it describes.
// The dispatcher writes it whenever it resolves a record the slow way and reads
// it at the head of the next entry to the same pc, so the fast path makes the
// same checks the slow path makes -- tag, fetch page, read map, snapshot
// comparison -- against a table a fraction of the record's size. Carrying the
// snapshot is what keeps this from needing a store-side signal: the copy never
// claims the bytes are unchanged, it compares them.
//
// The one thing a copy cannot see for itself is the arena handing the code's
// sector out again, which is the only way generated code is ever freed, so it
// carries the sector's generation from the moment it was taken.
// 0 disables the whole mechanism, fast path and bookkeeping.
#ifndef SALVIA_CV1K_SHADOW
#define SALVIA_CV1K_SHADOW 1
#endif
// Whether the fast path also fetches the copy that will answer the successor.
// The fetch is a hint and decides nothing, so this knob trades a few dispatch
// instructions for a hidden miss rather than any behaviour.
#ifndef SALVIA_CV1K_SHADOW_TOUCH
#define SALVIA_CV1K_SHADOW_TOUCH 1
#endif
#if SALVIA_CV1K_SHADOW
// One entry per set index, padded to the console's 128-byte cache line: then a
// whole copy is one line, one miss and one dcbt, where the record it replaces
// costs two record lines plus the set line. The padding is not decoration --
// every offset above it is inside the first line on purpose.
struct Shadow {
 UINT32 pc;
 const UINT16 *source;
 int (*entry)(Sh3PpcState*);
 UINT16 words, cycles;
 UINT8 check_read_map;
 UINT8 sector;
 UINT8 reason;
 UINT8 stores;
 UINT32 epoch;
 // The successor this pc was last seen to run into. Written after the call,
 // read only to prefetch the copy that will answer it, so a stale value costs
 // one fetch and nothing else -- the prefetch is a hint, not a validity test.
 UINT32 next_pc;
 UINT32 stamp_first;
 UINT32 stamp_last;
 UINT8 stamp_ok;
 UINT8 stamp_pad[3];
#if SALVIA_FBNEO_DIAGNOSTICS
 UINT32 slot;
 UINT32 gen;
#endif
 UINT16 original[MAX_INSNS + 1];
#if SALVIA_FBNEO_DIAGNOSTICS
 UINT8 pad[128 - 48 - (MAX_INSNS + 1) * 2];
#else
 UINT8 pad[128 - 40 - (MAX_INSNS + 1) * 2];
#endif
};
// The 32-bit record must be one console cache line; the host fixture builds
// 64-bit and does not model that line.
typedef char ShadowIsOneCacheLine[(sizeof(void*) != 4 || sizeof(Shadow) == 128) ? 1 : -1];
static Shadow *shadow;
#if defined(_XBOX)
// dcbt r0,r3: inline prefetch using the XDK compiler intrinsic, avoiding naked function call/blr overhead.
static inline void sh3_touch_line(const void *line)
{
 __dcbt(0, line);
}
#elif defined(__GNUC__) && (defined(__powerpc__) || defined(__ppc__))
static inline void sh3_touch_line(const void *line)
{
 __asm__ volatile ("dcbt 0, %0" : : "r"(line));
}
#endif
// The generation of each arena sector: bumped every time the ring hands one
// out again, which is what drops the records and the code that named it.
static UINT32 sector_epoch[SECTOR_COUNT];
#endif
#if SALVIA_CV1K_LINK_PROBE
// One byte per lookup set, set by the dispatcher the first time a sampled
// lookup reads that set. A set is 20 bytes, so the count of touched sets at
// report time is the footprint the set array asks of the cache -- the lines a
// successor fast path would stop reading. Diagnostics only.
static UINT8 lookup_touched[CACHE_SETS];
#endif
#if SALVIA_CV1K_LINK_PROBE >= 2
// Gate probe for a block link (docs/optimization/2026-10-10-cv1k-link-gate.md).
// Two tables model where a link would live -- in the predecessor's block-table
// record, or in a compact table indexed by hash(pc) with collisions -- and a
// third pair of bitmaps measures the cache footprint each record layout asks
// for. Diagnostics only: no dispatcher decision reads any of this.
struct LinkProbe {
 UINT32 pc;
 // The fetch page is a host pointer, so it is compared at pointer width: the
 // host fixture builds 64-bit and the console 32-bit.
 uintptr_t page;
 unsigned slot, sector;
};
static LinkProbe lp_rec[TABLE_SIZE];
static LinkProbe lp_set[CACHE_SETS];
// The shadow-record model: the same table shape as lp_set but filled with the
// entry that is being resolved rather than with the successor of an earlier
// one, which is how a one-way copy of the record would behave.
static LinkProbe lp_shadow[CACHE_SETS];
// Every fill and every check below masks the set index with this, so a smaller
// table behaves exactly like a smaller table would: same eviction, same
// collisions. Sweeping it is what sizes the link table.
#ifndef SALVIA_CV1K_LINK_MASK
#define SALVIA_CV1K_LINK_MASK 32767u
#endif
enum { LP_SET_MASK = ((unsigned)SALVIA_CV1K_LINK_MASK < CACHE_SETS) ? (unsigned)SALVIA_CV1K_LINK_MASK : (unsigned)(CACHE_SETS-1) };
// Distinct 64-byte lines touched, keyed by the line each layout would put the
// record in. `HOT_BYTES` is the hot/snapshot split's hot part.
enum { LP_HOT_BYTES = 16, LP_HOT_LINES = (TABLE_SIZE * LP_HOT_BYTES) / 64,
       LP_REC_LINES = (TABLE_SIZE * 84 + 63) / 64, LP_SRC_LINES = 0x1000000 / 64 };
static UINT8 lp_hot_line[LP_HOT_LINES];
static UINT8 lp_rec_line[LP_REC_LINES];
static UINT8 lp_src_line[LP_SRC_LINES];
#endif
// Which arena sector each block-table slot was compiled into, or 0xFF when the
// slot holds no generated code. Sectors are reused in order, so reusing one
// only has to drop the slots that name it; without this map the cache would
// have to scan every record's embedded entry pointer on each reuse.
static UINT8 *slot_sector;
// How many guest stores the block in each slot emitted. A diagnostic array, not
// part of the dispatch contract: the dispatcher reads it only in work-sampled
// builds, and only to weigh the cost a store-side invalidation signal would add
// to every generated store.
static UINT8 *slot_stores;
static unsigned sh3_block_stores;
static bool s_in_aot_precompile = false;
#if SALVIA_FBNEO_DIAGNOSTICS
static UINT8 *slot_aot_state;
static UINT32 *slot_gen;
static unsigned s_sync_code_calls = 0;
static unsigned s_sync_code_words = 0;
#endif
// Write stamps: one byte per 64-byte line of the registered RAM window,
// indexed by the line's byte offset inside that window (so the external
// aliases of CV1000's RAM, and the folded mirror of an 8 MiB backing in a
// 16 MiB span, all land on the one line they share). 0 means "no store has
// written this line since the dispatcher last proved the block that owns it
// still matches its source", and that is what lets the dispatcher skip the
// source comparison -- and, later, what can let a block jump straight into an
// already validated successor. Every writer that can change compiled bytes
// sets it: generated stores inline (five words, see Compiler::mark_store) and
// the interpreter's WB/WW/WL through stamp_mark(), which is also the DMAC's
// and the cheat path's write route. State loads, mapping changes and the
// arena's sector reuse drop the records they affect and clear the table.
#ifndef SALVIA_CV1K_STAMP_PROBE
#define SALVIA_CV1K_STAMP_PROBE 1
#endif
#if SALVIA_CV1K_STAMP_PROBE
enum { STAMP_SHIFT = 6, STAMP_INDEX_BITS = 18, STAMP_LINES = 1u << STAMP_INDEX_BITS };
static UINT8 *code_stamp;
#endif
#ifndef SALVIA_CV1K_CHAIN_PROBE
#define SALVIA_CV1K_CHAIN_PROBE 0
#endif
#if SALVIA_CV1K_CHAIN_PROBE
static UINT32 sh3_chain_dirty;
#endif
static UINT32 sh3_chain_allow;
typedef char PointerAbiMustBe32Bits[(sizeof(void*) == 4) ? 1 : -1];
static UINT32 *code;
static unsigned used;
static unsigned cur_sector;
static unsigned win_start, win_hot, win_cold, win_end;
static UINT32 s_aot_sync_lo, s_aot_sync_hi, s_aot_words_added;
static UINT32 *last_hot_ptr, *last_cold_ptr;
static unsigned last_hot_words, last_cold_words;
static bool failed;
static inline void arena_reset_state();
#if SALVIA_CV1K_SHADOW
// The arena sector a compiled entry lives in. Entries always come out of the
// arena, so this is exact there; the fold only keeps the host fixtures, which
// hand the dispatcher synthetic entry pointers of their own, in range.
static unsigned arena_sector_of(int (*entry)(Sh3PpcState*))
{
 return (unsigned)((((uintptr_t)entry - (uintptr_t)code) / sizeof(UINT32) / SECTOR_WORDS) &
   (unsigned)(SECTOR_COUNT - 1));
}
#endif
// Board-declared data RAM. Registration verifies every page, including the
// optional read-handler mirror. Mapping/handler changes revoke this contract
// and flush generated code before any embedded host pointer can be reused.
struct RamWindow {
 UINT8 *base;
 UINT32 start, span, mask, watch;
 int span_bits, backing_bits;
};
static RamWindow ram_window;
#ifdef _XBOX
// Dedicated executable uninitialized section (/SECTION:.jitc,ERW):
// isolates 32 MiB JIT code from .data globals with proper ERW flags and 0 raw file bytes.
#pragma bss_seg(".jitc")
static __declspec(align(128)) UINT32 xbox_code[CACHE_BYTES / 4];
#pragma bss_seg()
static inline void *drc_alloc_zero(size_t n) { return BurnLargeAlloc(n); }
static inline void  drc_free(void *p) { BurnLargeFree(p); }
static __declspec(naked) void invalidate_line(int offset, const void *base)
{
 __asm { icbi r3, r4 }
 __asm { blr }
}
#else
static inline void *drc_alloc_zero(size_t n) { return calloc(1, n); }
static inline void  drc_free(void *p) { free(p); }
#endif

static void sync_code(UINT32 *begin, UINT32 *end)
{
#if SALVIA_FBNEO_DIAGNOSTICS
 ++s_sync_code_calls;
 s_sync_code_words += (unsigned)(end - begin);
#endif
#ifdef _XBOX
 char *p = (char*)((uintptr_t)begin & ~(uintptr_t)127);
 for (; p < (char*)end; p += 128) __dcbst(0, p);
 __sync();
 p = (char*)((uintptr_t)begin & ~(uintptr_t)127);
 for (; p < (char*)end; p += 128) invalidate_line(0, p);
 __sync();
 __emit(0x4c00012c); // isync
#else
 __builtin___clear_cache((char*)begin, (char*)end);
#endif
}

enum { MAX_LINK_SITES = 131072, LINK_TARGET_BUCKETS = 8192 };
static unsigned link_target_head[LINK_TARGET_BUCKETS];
static unsigned link_target_bucket(UINT32 pc) { return ((pc >> 1) ^ (pc >> 14)) & (LINK_TARGET_BUCKETS - 1); }
struct LinkSite {
 UINT32 *site;
 UINT32 *slow_target;
 UINT32  target_pc;
 unsigned next_target; // Tombstones remain in their bucket until reset.
 UINT8   src_sector;
 UINT8   dst_sector; // 0xFF = unlinked
};
static LinkSite *link_sites;
static unsigned  link_site_count;
static int (*drc_enter)(Sh3PpcState*, int (*)(Sh3PpcState*));
static UINT32 *shared_tail_pc;
static UINT32 *shared_tail_nopc;
static UINT32 *shared_rts_tail;
static UINT32 *shared_shadow_lookup;
#ifndef SALVIA_CV1K_INDIRECT_PIC
#define SALVIA_CV1K_INDIRECT_PIC 1
#endif
#ifndef SALVIA_CV1K_CODE_PREFETCH
#define SALVIA_CV1K_CODE_PREFETCH 0
#endif
#ifdef SH3_PPC_DRC_TEST
static int sh3_code_prefetch_lines = SALVIA_CV1K_CODE_PREFETCH;
#else
enum { sh3_code_prefetch_lines = SALVIA_CV1K_CODE_PREFETCH };
#endif
#if SALVIA_CV1K_INDIRECT_PIC
// 3-instruction xoris/cmplwi 4-way polymorphic inline cache (PIC) for indirect
// jumps (JMP/JSR/BRAF/BSRF). Way 0 lives inline at the end of hot_buf; Ways
// 1..3, RAM stamp checks, and the learning/megamorphic miss stub live in the
// same block's cold_buf. A 5th distinct target degrades the miss branch to
// shared_shadow_lookup (128 KiB DYN_IC) without re-entering the C++ dispatcher.
enum {
 MAX_PIC_SITES = 16384,
 PIC_WAYS = 4,
 PIC_TARGET_BUCKETS = 4096,
 MAX_PIC_TARGET_NODES = MAX_PIC_SITES * PIC_WAYS * 2
};
struct PicSite {
 UINT32 *way_check[PIC_WAYS];    // [0]=xoris r0,r7,hi; [1]=cmplwi cr0,r0,lo; [2]=bne; (w==0: [3]=b hit)
 UINT32 *way_hit[PIC_WAYS];      // 8-word hit body in cold_buf ([6] is pre-patched bne cold_exit_blr)
 UINT32 *miss_branch;            // cold_miss[1]: initially `b cold_learn`, patched to `b shared_shadow_lookup`
 UINT32 *learn_target;           // cold_learn address for reverting on mapping change
 UINT32  way_target_pc[PIC_WAYS];
 UINT8   src_sector;
 UINT8   way_dst_sector[PIC_WAYS]; // 0xFF = empty
 UINT8   megamorphic;
};
struct PicTargetNode {
 UINT16 pic_id;
 UINT8  way;
 UINT8  pad;
 UINT32 next;
};
static PicSite *pic_sites;
static unsigned pic_site_count;
static PicTargetNode *pic_target_nodes;
static unsigned pic_target_node_count;
static UINT32 pic_target_head[PIC_TARGET_BUCKETS];
static unsigned pic_target_bucket(UINT32 pc) { return ((pc >> 1) ^ (pc >> 13)) & (PIC_TARGET_BUCKETS - 1u); }
#endif
#ifndef SALVIA_CV1K_RAS
#define SALVIA_CV1K_RAS 1
#endif
enum { RAS_ENTRIES = 16 };
struct RasEntry {
 UINT32 pc;   // return guest PC | 1 (0 never matches)
 UINT32 stub; // 32-bit host pointer to ras_stub
};
struct RasState {
 RasEntry entries[RAS_ENTRIES]; // 128 bytes: one Xenon L1 cache line
 UINT32 top;                    // offset 128: byte index (0, 8, ..., 120)
};
typedef char RasStateLayoutCheck[(sizeof(RasEntry) == 8 && offsetof(RasState, top) == 128) ? 1 : -1];
#ifdef _XBOX
static __declspec(align(128)) RasState ras_state;
#else
static RasState ras_state __attribute__((aligned(128)));
#endif
static inline void ras_clear() { memset(&ras_state, 0, sizeof(ras_state)); }

#ifndef SALVIA_CV1K_DYN_IC
#define SALVIA_CV1K_DYN_IC 1
#endif
#if SALVIA_CV1K_DYN_IC
// Compact 128 KiB direct-mapped indirect-jump cache (8192 x 16B = 8 entries per
// 128B Xenon cache line, fitting cleanly in L2 alongside 256 KiB code_stamp).
enum { DYN_IC_BITS = 13u, DYN_IC_SIZE = 1u << DYN_IC_BITS, DYN_IC_MASK = DYN_IC_SIZE - 1u };
struct DynIcEntry {
 UINT32 pc;          // +0:  full 32-bit guest PC (0xFFFFFFFF = empty)
 UINT32 entry;       // +4:  32-bit host entry pointer
 UINT32 stamp_addr1; // +8:  pointer to code_stamp byte 1 (or &dyn_ic_zero)
 UINT32 stamp_addr2; // +12: pointer to code_stamp byte 2 (or &dyn_ic_zero)
};
typedef char DynIcEntryIs16Bytes[(sizeof(DynIcEntry) == 16) ? 1 : -1];
#ifdef _XBOX
static __declspec(align(128)) DynIcEntry dyn_ic[DYN_IC_SIZE];
#else
static DynIcEntry dyn_ic[DYN_IC_SIZE] __attribute__((aligned(128)));
#endif
static UINT8 dyn_ic_sector[DYN_IC_SIZE];
static const UINT8 dyn_ic_zero = 0;

static inline UINT32 dyn_ic_index(UINT32 pc) {
 return ((pc >> 1) ^ (pc >> 14)) & DYN_IC_MASK;
}
static inline void dyn_ic_reset() {
 memset(dyn_ic, 0xFF, sizeof(dyn_ic));
 memset(dyn_ic_sector, 0xFF, sizeof(dyn_ic_sector));
}
static inline void dyn_ic_invalidate_sector(UINT8 sector) {
 for (UINT32 i = 0; i < DYN_IC_SIZE; ++i) {
  if (dyn_ic_sector[i] == sector) {
   dyn_ic[i].pc = 0xFFFFFFFFu;
   dyn_ic_sector[i] = 0xFFu;
  }
 }
}
static inline void dyn_ic_invalidate_pc(UINT32 pc) {
 UINT32 idx = dyn_ic_index(pc);
 if (dyn_ic[idx].pc == pc) {
  dyn_ic[idx].pc = 0xFFFFFFFFu;
  dyn_ic_sector[idx] = 0xFFu;
 }
}
static inline void dyn_ic_populate(UINT32 pc, int (*entry)(Sh3PpcState*), UINT8 sector,
                                   UINT8 stamp_ok, UINT32 stamp_first, UINT32 stamp_last) {
 if (sizeof(void*) != 4 || !entry || !stamp_ok) return;
 UINT32 s1, s2;
 if (stamp_ok == 2) {
  s1 = (UINT32)(uintptr_t)&dyn_ic_zero;
  s2 = s1;
 } else if (code_stamp) {
  s1 = (UINT32)(uintptr_t)&code_stamp[stamp_first & ((UINT32)STAMP_LINES - 1)];
  s2 = (UINT32)(uintptr_t)&code_stamp[stamp_last & ((UINT32)STAMP_LINES - 1)];
 } else {
  return;
 }
 UINT32 idx = dyn_ic_index(pc);
 DynIcEntry &e = dyn_ic[idx];
 UINT32 entry_u32 = (UINT32)(uintptr_t)entry;
 if (e.pc == pc && e.entry == entry_u32 && e.stamp_addr1 == s1 && e.stamp_addr2 == s2)
  return;
 e.pc = pc;
 e.entry = entry_u32;
 e.stamp_addr1 = s1;
 e.stamp_addr2 = s2;
 dyn_ic_sector[idx] = sector;
}
#endif

static inline UINT32 ppc_d(int op, int rt, int ra, int imm) {
 return ((UINT32)op << 26) | ((UINT32)rt << 21) | ((UINT32)ra << 16) | ((UINT32)imm & 0xffffu);
}
static inline UINT32 ppc_x(int rt, int ra, int rb, int xo) {
 return 0x7c000000u | ((UINT32)rt << 21) | ((UINT32)ra << 16) | ((UINT32)rb << 11) | ((UINT32)xo << 1);
}
static inline UINT32 ppc_rlwinm(int dst, int src, int sh, int mb, int me) {
 return (21u << 26) | ((UINT32)src << 21) | ((UINT32)dst << 16) |
        ((UINT32)sh << 11) | ((UINT32)mb << 6) | ((UINT32)me << 1);
}
static inline void ppc_emit_imm(UINT32 *&p, int rt, UINT32 value) {
 if ((INT32)value >= -32768 && (INT32)value <= 32767) *p++ = ppc_d(14, rt, 0, (int)value);
 else {
  *p++ = ppc_d(15, rt, 0, (int)(value >> 16));
  if (value & 0xffffu) *p++ = ppc_d(24, rt, rt, (int)(value & 0xffffu));
 }
}
static inline void ppc_patch_bc(UINT32 *br, UINT32 *target) {
 *br |= ((UINT32)((const char*)target - (const char*)br) & 0xfffcu);
}

static void emit_trampoline()
{
 UINT32 *p = code;
#define E(insn) (*p++ = (UINT32)(insn))
#ifdef _XBOX
 E(0x7c0802a6u);                                                  // mflr r0
 E((62u<<26)|(1u<<21)|(1u<<16)|(((UINT32)(-240))&0xfffcu)|1u);    // stdu r1, -240(r1)
 E((62u<<26)|(0u<<21)|(1u<<16)|232u);                             // std  r0, 232(r1)
 for (int r = 14; r <= 31; ++r)
  E((62u<<26)|((UINT32)r<<21)|(1u<<16)|(UINT32)(80 + (r - 14) * 8));
#else
 E(0x7c0802a6u);                                                  // mflr r0
 E((37u<<26)|(1u<<21)|(1u<<16)|(((UINT32)(-96))&0xffffu));        // stwu r1, -96(r1)
 E((36u<<26)|(0u<<21)|(1u<<16)|84u);                              // stw  r0, 84(r1)
 for (int r = 14; r <= 31; ++r)
  E((36u<<26)|((UINT32)r<<21)|(1u<<16)|(UINT32)(8 + (r - 14) * 4));
#endif
 E(0x7c8903a6u);                                                  // mtctr r4 (entry)
 for (int g = 0; g < 16; ++g)
  E((32u<<26)|((UINT32)(GUEST_R0_REG + g)<<21)|(3u<<16)|(UINT32)(SO(r) + g * 4));
 E((32u<<26)|(GUEST_SR_REG<<21)|(3u<<16)|(UINT32)SO(sr));
 E((32u<<26)|(ICOUNT_REG<<21)|(3u<<16)|(UINT32)SO(icount));
 E((32u<<26)|(RAM_BASE_REG<<21)|(3u<<16)|(UINT32)SO(ram_base));
 E((32u<<26)|(STAMP_BASE_REG<<21)|(3u<<16)|(UINT32)SO(code_stamp));
 E(0x4e800421u);                                                  // bctrl (returns code in r6)
 for (int g = 0; g < 16; ++g)
  E((36u<<26)|((UINT32)(GUEST_R0_REG + g)<<21)|(3u<<16)|(UINT32)(SO(r) + g * 4));
 E((36u<<26)|(GUEST_SR_REG<<21)|(3u<<16)|(UINT32)SO(sr));
 E((36u<<26)|(ICOUNT_REG<<21)|(3u<<16)|(UINT32)SO(icount));
 E(0x7c000378u | (RET_REG<<21) | (3u<<16) | (RET_REG<<11));       // mr r3, r6
#ifdef _XBOX
 for (int r = 14; r <= 31; ++r)
  E((58u<<26)|((UINT32)r<<21)|(1u<<16)|(UINT32)(80 + (r - 14) * 8));
 E((58u<<26)|(0u<<21)|(1u<<16)|232u);                             // ld   r0, 232(r1)
 E((14u<<26)|(1u<<21)|(1u<<16)|240u);                             // addi r1, r1, 240
#else
 for (int r = 14; r <= 31; ++r)
  E((32u<<26)|((UINT32)r<<21)|(1u<<16)|(UINT32)(8 + (r - 14) * 4));
 E((32u<<26)|(0u<<21)|(1u<<16)|84u);                              // lwz  r0, 84(r1)
 E((14u<<26)|(1u<<21)|(1u<<16)|96u);                              // addi r1, r1, 96
#endif
 E(0x7c0803a6u);                                                  // mtlr r0
 E(0x4e800020u);                                                  // blr

 // Shared block-exit / shadow-dispatch tail stubs (eliminates per-block emit_tail).
 while ((p - code) & 3) E(0x60000000u);
 shared_tail_pc = p;
 E(ppc_d(36, 0, 3, SO(pc)));                                      // stw  r0, SO(pc)(r3)
 E(ppc_x(0, 7, 0, 444));                                          // mr   r7, r0
 shared_tail_nopc = p;
 E(ppc_d(36, 0, 3, SO(ppc)));                                     // stw  r0, SO(ppc)(r3)
 E(ppc_x(ICOUNT_REG, 12, ICOUNT_REG, 40));                        // subf r31, r12, r31
 shared_rts_tail = NULL;
 shared_shadow_lookup = NULL;
#if SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
 {
  UINT32 *shadow_lookup = NULL;
  UINT32 *ret_blr = NULL;
  if (sizeof(void*) == 4 && sizeof(Shadow) == 128 && shadow && code_stamp) {
   UINT32 *nc[9]; int nnc = 0;
   E(ppc_d(11, 0, RET_REG, 1));                                   // cmpwi r6, 1
   nc[nnc++] = p; E(0x40820000u);                                 // bne ret_blr
   E(ppc_d(11, 0, ICOUNT_REG, 0));                                // cmpwi r31, 0
   nc[nnc++] = p; E(0x40810000u);                                 // ble ret_blr
#if !defined(_XBOX)
   E(ppc_d(32, 0, 3, SO(chain_allow)));                           // lwz r0, SO(chain_allow)(r3)
   E(ppc_d(11, 0, 0, 0));                                         // cmpwi r0, 0
   nc[nnc++] = p; E(0x41820000u);                                 // beq ret_blr
#endif
   E(ppc_d(32, 11, 3, SO(delay)));                                // lwz r11, SO(delay)(r3)
   E(ppc_d(11, 0, 11, 0));                                        // cmpwi r11, 0
   nc[nnc++] = p; E(0x40820000u);                                 // bne ret_blr
   shadow_lookup = p;
   shared_shadow_lookup = shadow_lookup;
#if SALVIA_CV1K_DYN_IC
   E(ppc_rlwinm(8, 7, 19, 13, 31));                               // srwi   r8, r7, 13
   E(ppc_x(8, 8, 7, 316));                                        // xor    r8, r8, r7
   E(ppc_rlwinm(8, 8, 3, 15, 27));                                // rlwinm r8, r8, 3, 15, 27 (idx * 16)
   ppc_emit_imm(p, 9, (UINT32)(uintptr_t)&dyn_ic[0]);             // r9 = &dyn_ic[0]
   E(ppc_x(8, 9, 8, 266));                                        // add    r8, r9, r8
   E(ppc_d(32, 9, 8, (int)offsetof(DynIcEntry, pc)));             // lwz    r9, 0(r8)
   E(ppc_x(0, 9, 7, 0));                                          // cmpw   r9, r7
   nc[nnc++] = p; E(0x40820000u);                                 // bne    ret_blr
   E(ppc_d(32, 11, 8, (int)offsetof(DynIcEntry, entry)));         // lwz    r11, 4(r8)
   E(ppc_d(32, 9, 8, (int)offsetof(DynIcEntry, stamp_addr1)));    // lwz    r9,  8(r8)
   E(ppc_d(32, 10, 8, (int)offsetof(DynIcEntry, stamp_addr2)));   // lwz    r10, 12(r8)
   E(0x7d6903a6u);                                                // mtctr  r11 (hoisted before lbz)
   E(ppc_d(34, 9, 9, 0));                                         // lbz    r9,  0(r9)
   E(ppc_d(34, 10, 10, 0));                                       // lbz    r10, 0(r10)
   E(ppc_x(9, 9, 10, 444));                                       // or     r9,  r9, r10
   E(ppc_d(11, 0, 9, 0));                                         // cmpwi  r9,  0
   nc[nnc++] = p; E(0x40820000u);                                 // bne    ret_blr
   E(0x4e800420u);                                                // bctr
#else
   E(ppc_rlwinm(0, 7, 31, 1, 31));
   E(ppc_rlwinm(8, 7, 21, 11, 31));
   E(ppc_rlwinm(9, 7, 11, 21, 31));
   E(ppc_x(0, 0, 8, 316));
   E(ppc_x(0, 0, 9, 316));
   int set_bits = 0; for (unsigned s = CACHE_SETS; s > 1; s >>= 1) ++set_bits;
   E(ppc_rlwinm(8, 0, 7, 25 - set_bits, 24));
   ppc_emit_imm(p, 9, (UINT32)(uintptr_t)shadow);
   E(ppc_x(8, 9, 8, 266));
   E(ppc_d(32, 9, 8, (int)offsetof(Shadow, pc)));
   E(ppc_d(32, 11, 8, (int)offsetof(Shadow, entry)));
   E(ppc_d(34, 10, 8, (int)offsetof(Shadow, stamp_ok)));
   E(ppc_x(0, 9, 7, 0));                                          // cmpw r9, r7
   nc[nnc++] = p; E(0x40820000u);                                 // bne ret_blr
   E(ppc_d(11, 0, 11, 0));                                        // cmpwi r11, 0
   nc[nnc++] = p; E(0x41820000u);                                 // beq ret_blr
   E(0x7d6903a6u);                                                // mtctr r11
   E(ppc_d(11, 0, 10, 0));                                        // cmpwi r10, 0
   nc[nnc++] = p; E(0x41820000u);                                 // beq ret_blr
   E(ppc_d(11, 0, 10, 2));                                        // cmpwi r10, 2
   UINT32 *imm_ok = p; E(0x41820000u);                            // beq imm_ok
   E(ppc_d(32, 10, 8, (int)offsetof(Shadow, stamp_first)));
   E(ppc_d(32, 12, 8, (int)offsetof(Shadow, stamp_last)));
   E(ppc_x(10, STAMP_BASE_REG, 10, 87));
   E(ppc_x(12, STAMP_BASE_REG, 12, 87));
   E(ppc_x(10, 10, 12, 444));
   E(ppc_d(11, 0, 10, 0));
   nc[nnc++] = p; E(0x40820000u);                                 // bne ret_blr
   ppc_patch_bc(imm_ok, p);
   E(0x4e800420u);                                                // bctr
#endif
   ret_blr = p;
   for (int i = 0; i < nnc; ++i) ppc_patch_bc(nc[i], ret_blr);
   E(0x4e800020u);                                                // blr
  } else {
   ret_blr = p;
   E(0x4e800020u);                                                // blr
  }
#if SALVIA_CV1K_RAS
  if (shadow_lookup) {
   while ((p - code) & 3) E(0x60000000u);
   shared_rts_tail = p;
   E(ppc_d(36, 0, 3, SO(ppc)));                                   // stw  r0, SO(ppc)(r3)
   E(ppc_x(ICOUNT_REG, 12, ICOUNT_REG, 40));                      // subf r31, r12, r31
   E(ppc_d(11, 0, ICOUNT_REG, 0));                                // cmpwi r31, 0
   UINT32 *b0 = p; E(0x40810000u); ppc_patch_bc(b0, ret_blr);     // ble ret_blr
#if !defined(_XBOX)
   E(ppc_d(32, 0, 3, SO(chain_allow)));                           // lwz r0, SO(chain_allow)(r3)
   E(ppc_d(11, 0, 0, 0));                                         // cmpwi r0, 0
   UINT32 *b1 = p; E(0x41820000u); ppc_patch_bc(b1, ret_blr);     // beq ret_blr
#endif
   E(ppc_d(32, 11, 3, SO(delay)));                                // lwz r11, SO(delay)(r3)
   E(ppc_d(11, 0, 11, 0));                                        // cmpwi r11, 0
   UINT32 *b2 = p; E(0x40820000u); ppc_patch_bc(b2, ret_blr);     // bne ret_blr
   ppc_emit_imm(p, 8, (UINT32)(uintptr_t)&ras_state);             // r8 = &ras_state
   E(ppc_d(32, 10, 8, (int)offsetof(RasState, top)));             // lwz r10, 128(r8)
   E(ppc_d(14, 10, 10, -8));                                      // addi r10, r10, -8
   E(ppc_rlwinm(10, 10, 0, 25, 28));                              // r10 &= 0x78
   E(ppc_d(36, 10, 8, (int)offsetof(RasState, top)));             // stw r10, 128(r8)
   E(ppc_x(10, 8, 10, 266));                                      // r10 = &ras_state.entries[idx]
   E(ppc_d(24, 7, 0, 1));                                         // ori r0, r7, 1
   E(ppc_d(32, 9, 10, 0));                                        // lwz r9, 0(r10) (entry.pc)
   E(ppc_d(32, 11, 10, 4));                                       // lwz r11, 4(r10) (entry.stub)
   E(ppc_x(0, 9, 0, 0));                                          // cmpw r9, r0
   UINT32 *m0 = p; E(0x40820000u); ppc_patch_bc(m0, shadow_lookup); // bne shadow_lookup
   E(ppc_d(11, 0, 11, 0));                                        // cmpwi r11, 0
   UINT32 *m1 = p; E(0x41820000u); ppc_patch_bc(m1, shadow_lookup); // beq shadow_lookup
   E(0x7d6903a6u);                                                // mtctr r11
   E(0x4e800420u);                                                // bctr
  }
#endif
 }
#else
 E(0x4e800020u);                                                  // blr
#endif
#undef E
 if ((unsigned)(p - code) > (unsigned)TRAMPOLINE_WORDS) {
  shared_tail_pc = shared_tail_nopc = shared_rts_tail = shared_shadow_lookup = NULL;
 }
 sync_code(code, p);
 drc_enter = (int (*)(Sh3PpcState*, int (*)(Sh3PpcState*)))code;
 arena_reset_state();
}

static inline void link_site_patch(unsigned lid, int (*entry)(Sh3PpcState*), UINT8 dst_sector)
{
 if (!link_sites || !lid || lid > link_site_count || !entry) return;
 LinkSite &ls = link_sites[lid];
 if (!ls.site) return;
 INT32 rel = (INT32)((char*)entry - (char*)ls.site);
 if (rel < -0x02000000 || rel >= 0x02000000) return;
 UINT32 insn = 0x48000000u | ((UINT32)rel & 0x03fffffcu);
 if (*ls.site != insn) {
  *ls.site = insn;
  ls.dst_sector = dst_sector;
  sync_code(ls.site, ls.site + 1);
 }
}

static inline void link_site_revert(LinkSite &ls)
{
 if (!ls.site || ls.dst_sector == 0xFF) return;
 INT32 rel = (INT32)((char*)ls.slow_target - (char*)ls.site);
 *ls.site = 0x48000000u | ((UINT32)rel & 0x03fffffcu);
 ls.dst_sector = 0xFF;
 sync_code(ls.site, ls.site + 1);
}

static void unlink_target_pc(UINT32 target_pc)
{
 if (!link_sites) return;
 for (unsigned i = link_target_head[link_target_bucket(target_pc)]; i; i = link_sites[i].next_target) {
  if (link_sites[i].site && link_sites[i].dst_sector != 0xFF && link_sites[i].target_pc == target_pc)
   link_site_revert(link_sites[i]);
 }
}

#if SALVIA_CV1K_INDIRECT_PIC
static inline void pic_site_clear_way(PicSite &ps, int w)
{
 if (!ps.way_check[w] || ps.way_dst_sector[w] == 0xFF) return;
 ps.way_check[w][0] = 0x6ce0ffffu; // xoris  r0, r7, 0xffff (never matches 2-byte aligned PC)
 ps.way_check[w][1] = 0x2800ffffu; // cmplwi cr0, r0, 0xffff
 ps.way_dst_sector[w] = 0xFF;
 ps.way_target_pc[w] = 0;
 sync_code(ps.way_check[w], ps.way_check[w] + 2);
}

static void pic_invalidate_target_pc(UINT32 target_pc)
{
 if (!pic_sites || !pic_target_nodes) return;
 for (unsigned nid = pic_target_head[pic_target_bucket(target_pc)]; nid; nid = pic_target_nodes[nid].next) {
  unsigned pid = pic_target_nodes[nid].pic_id;
  int w = (int)pic_target_nodes[nid].way;
  if (pid && pid <= pic_site_count) {
   PicSite &ps = pic_sites[pid];
   if (ps.way_check[0] && ps.way_dst_sector[w] != 0xFF && ps.way_target_pc[w] == target_pc)
    pic_site_clear_way(ps, w);
  }
 }
}

static void pic_invalidate_all()
{
 if (!pic_sites) return;
 for (unsigned i = 1; i <= pic_site_count; ++i) {
  PicSite &ps = pic_sites[i];
  if (!ps.way_check[0]) continue;
  for (int w = 0; w < PIC_WAYS; ++w) {
   if (ps.way_dst_sector[w] != 0xFF) pic_site_clear_way(ps, w);
  }
  if (ps.megamorphic && ps.miss_branch && ps.learn_target) {
   INT32 rel = (INT32)((char*)ps.learn_target - (char*)ps.miss_branch);
   if (rel >= -0x02000000 && rel < 0x02000000) {
    *ps.miss_branch = 0x48000000u | ((UINT32)rel & 0x03fffffcu);
    sync_code(ps.miss_branch, ps.miss_branch + 1);
   }
   ps.megamorphic = 0;
  }
 }
}

static inline void pic_site_learn(unsigned pid, UINT32 target_pc, int (*entry)(Sh3PpcState*),
                                  UINT8 dst_sector, UINT8 stamp_ok, UINT32 stamp_first, UINT32 stamp_last)
{
 if (!pic_sites || !pid || pid > pic_site_count || !entry || !stamp_ok || (target_pc & 1u)) return;
 PicSite &ps = pic_sites[pid];
 if (!ps.way_check[0] || ps.megamorphic) return;

 UINT32 off0 = 0, delta = 0;
 if (stamp_ok == 1) {
  if (!code_stamp) return;
  off0 = stamp_first & ((UINT32)STAMP_LINES - 1u);
  UINT32 off1 = stamp_last & ((UINT32)STAMP_LINES - 1u);
  if (off1 == off0) delta = 0;
  else if (off1 == off0 + 1u) delta = 1;
  else return;
 }

 int slot = -1;
 for (int w = 0; w < PIC_WAYS; ++w) {
  if (ps.way_dst_sector[w] != 0xFF && ps.way_target_pc[w] == target_pc) {
   slot = w;
   break;
  }
 }
 bool need_node = false;
 if (slot < 0) {
  for (int w = 0; w < PIC_WAYS; ++w) {
   if (ps.way_dst_sector[w] == 0xFF) {
    slot = w;
    need_node = true;
    break;
   }
  }
 }
 if (slot < 0 || (need_node && (!pic_target_nodes || pic_target_node_count + 1u >= (unsigned)MAX_PIC_TARGET_NODES))) {
  // All 4 ways full (or target-node pool exhausted): degrade miss branch to 128 KiB DYN_IC.
  if (shared_shadow_lookup && ps.miss_branch) {
   INT32 rel = (INT32)((char*)shared_shadow_lookup - (char*)ps.miss_branch);
   if (rel >= -0x02000000 && rel < 0x02000000) {
    *ps.miss_branch = 0x48000000u | ((UINT32)rel & 0x03fffffcu);
    sync_code(ps.miss_branch, ps.miss_branch + 1);
    ps.megamorphic = 1;
   }
  }
  return;
 }

 UINT32 *chk = ps.way_check[slot];
 UINT32 *hit = ps.way_hit[slot];
 if (stamp_ok == 2) {
  UINT32 *br_site = (slot == 0) ? (chk + 3) : hit;
  INT32 rel = (INT32)((char*)entry - (char*)br_site);
  if (rel < -0x02000000 || rel >= 0x02000000) return;
  *br_site = 0x48000000u | ((UINT32)rel & 0x03fffffcu);
  sync_code(br_site, br_site + 1);
 } else {
  INT32 rel = (INT32)((char*)entry - (char*)(hit + 7));
  if (rel < -0x02000000 || rel >= 0x02000000) return;
  INT16 ha = (INT16)((off0 + 0x8000u) >> 16);
  INT16 lo = (INT16)(off0 & 0xffffu);
  hit[0] = ppc_d(15, 10, STAMP_BASE_REG, ha);   // addis r10, r5, ha
  hit[1] = ppc_d(14, 10, 10, lo);               // addi  r10, r10, lo
  hit[2] = ppc_d(34, 0, 10, 0);                 // lbz   r0, 0(r10)
  hit[3] = ppc_d(34, 11, 10, (int)delta);       // lbz   r11, delta(r10)
  hit[4] = ppc_x(0, 0, 11, 444);                // or    r0, r0, r11
  hit[5] = ppc_d(11, 0, 0, 0);                  // cmpwi cr0, r0, 0
  // hit[6] is pre-patched `bne cold_exit_blr`
  hit[7] = 0x48000000u | ((UINT32)rel & 0x03fffffcu);
  sync_code(hit, hit + 8);
  if (slot == 0) {
   INT32 srel = (INT32)((char*)hit - (char*)(chk + 3));
   if (srel < -0x02000000 || srel >= 0x02000000) return;
   chk[3] = 0x48000000u | ((UINT32)srel & 0x03fffffcu);
  }
 }

 chk[0] = 0x6ce00000u | (target_pc >> 16);      // xoris  r0, r7, hi
 chk[1] = 0x28000000u | (target_pc & 0xffffu);  // cmplwi cr0, r0, lo
 sync_code(chk, chk + (slot == 0 ? 4 : 2));

 ps.way_target_pc[slot]  = target_pc;
 ps.way_dst_sector[slot] = dst_sector;
 if (need_node) {
  unsigned nid = ++pic_target_node_count;
  unsigned bkt = pic_target_bucket(target_pc);
  pic_target_nodes[nid].pic_id = (UINT16)pid;
  pic_target_nodes[nid].way = (UINT8)slot;
  pic_target_nodes[nid].next = pic_target_head[bkt];
  pic_target_head[bkt] = nid;
 }
}
#endif

static bool op_may_guard(UINT16 op)
{
 UINT16 hi = op & 0xf000;
 if (hi == 0x1000 || hi == 0x5000 || hi == 0x9000 || hi == 0xd000) return true;
 if (hi == 0x2000 || hi == 0x6000) { int lo = op & 15; return lo <= 2 || (lo >= 4 && lo <= 6); }
 if (hi == 0x0000) { int lo = op & 15; return (lo >= 4 && lo <= 6) || (lo >= 12 && lo <= 14); }
 if (hi == 0x8000) { UINT16 h8 = op & 0xff00; return h8 == 0x8000 || h8 == 0x8100 || h8 == 0x8400 || h8 == 0x8500; }
 if (hi == 0xc000) { int n = (op >> 8) & 15; return n <= 2 || (n >= 4 && n <= 6); }
 if (hi == 0x4000) {
  UINT16 lo8 = op & 0xff;
  return lo8 == 0x02 || lo8 == 0x12 || lo8 == 0x22 || lo8 == 0x06 || lo8 == 0x16 || lo8 == 0x26 || lo8 == 0x13 || lo8 == 0x17;
 }
 return false;
}

static int reg_offset(int guest)
{
 if (guest < 16) return SO(r) + guest * 4;
 switch (guest) {
  case G_SR: return SO(sr); case G_MACL: return SO(macl);
  case G_MACH: return SO(mach); case G_PR: return SO(pr);
  default: return SO(gbr);
 }
}

// A cached guest register. Guest writes are stored straight through to the
// architectural register file, so a slot is always a *read* of what memory
// already holds: no exit or completion has to snapshot anything, and the
// generated block carries one store per guest write instead of one per dirty
// slot at every guard exit. Exits run on under 1% of block entries, so
// deferring the stores would only move them off the disassembled hot path,
// not out of the block; measured static output drops by about a tenth.
struct BranchRef {
 UINT16 off;
 UINT8 in_cold;
};
struct ColdLongBranch {
 UINT16 hot_branch_off;
 UINT16 cold_target_off;
 UINT32 pc, bra_target;
 int cycles;
 bool has_mid;
 UINT16 mid_op, slot_op;
};
struct BlockExit {
 BranchRef branches[8];
 int count, cycles;
 UINT32 pc, target;
 bool delay_slot, conditional;
 unsigned service_opcode;
};
struct CodeWriteCheck { UINT32 *compare; unsigned size; };
struct SlowMemStub {
 BranchRef branch_to_stub, branch_back;
 UINT16 stub_off, back_jump_off;
 UINT32 pc;
 int cycles;
 bool write, delay_slot;
 unsigned device_opcode;
};
struct PendingLinkSite {
 BranchRef patch_ref;
 BranchRef slow_ref;
 BranchRef ret_imm_ref;
 UINT32 target_pc;
};
struct SharedJumpRef {
 BranchRef site;
 const UINT32 *target;
};
// Static staging buffers for Level 1 COLD SPLIT (kept off PPU thread stack).
static UINT32 drc_hot_buf[MAX_WORDS];
static UINT32 drc_cold_buf[MAX_COLD_WORDS];
// Compile-time accounting of emitted words per phase. The emitter runs only on
// compilation, so counting here costs nothing at frame time and is available on
// both host and console. Averages per compiled block say where the generated
// code actually goes.
enum { CAT_BODY=0, CAT_MEMADDR, CAT_MEMGUARD, CAT_MEMACCESS, CAT_COMPLETE, CAT_EXIT, CAT_COUNT };
static unsigned long long sh3_gen_words[CAT_COUNT];
static unsigned long long sh3_gen_blocks;
#if SALVIA_FBNEO_DIAGNOSTICS
static UINT64 s_jit_compile_ticks_frame;
#endif
// Why the block that is being compiled ended. Buckets 0..5 are the classes the
// earlier histogram showed; 6 and 7 split the delayed conditionals by whether
// the block could instead have continued through the delay slot into the
// fall-through, which is what the emitter already does for non-delayed
// conditionals: the delay instruction must compile, must not modify T (the
// branch's condition is evaluated before the delay slot executes) and must not
// be one of the memory forms that add guard exits.
enum { END_WINDOW=0, END_JUMP_REL, END_JUMP_INDIRECT, END_BRANCH_DELAYED, END_SELF_LOOP, END_UNSUPPORTED,
       END_DELAYED_ELIGIBLE, END_DELAYED_INELIGIBLE, END_REASON_COUNT };
static unsigned sh3_block_end_reason;
// Conservative "the delay slot cannot disturb the branch decision or add a
// guard exit" predicate: register moves, immediates, extracts, multiplies,
// PR/MACH/MACL/GBR transfers. Anything touching T (add/sub/logic/shift/negate/
// cmp/div/dt), any memory access (guards) and the control transfers stay out.
static bool delay_slot_eligible(UINT16 op)
{
 switch (op & 0xf00f) {
  case 0x6000: case 0x6001: case 0x6002: case 0x6003: return true; // MOV/MOV.B/MOV.W/MOV.L Rm,Rn
  case 0x6008: case 0x6009: case 0x600a: case 0x600b: case 0x600c: case 0x600d: case 0x600e: case 0x600f: return true; // SWAP/NEGC/NEG/EXTU/EXTS
  case 0x0007: return true; // MUL.L
  case 0x0029: return true; // MOVT
 }
 switch (op & 0xf0ff) {
  case 0x0012: case 0x401e: return true; // STC/LDC GBR
  case 0x000a: case 0x001a: case 0x002a: return true; // STS MACH/MACL/PR
  case 0x400a: case 0x401a: case 0x402a: return true; // LDS MACH/MACL/PR
 }
 if (op == 0x0009) return true; // NOP
 if ((op & 0xf000) == 0x7000) return true; // ADD #imm,Rn
 if ((op & 0xf000) == 0xe000) return true; // MOV #imm,Rn
 if ((op & 0xf00f) == 0x300c || (op & 0xf00f) == 0x3008) return true; // ADD/SUB Rm,Rn
 if ((op & 0xf00f) >= 0x2008 && (op & 0xf00f) <= 0x200b) return true; // TST/AND/XOR/OR Rm,Rn
 if ((op & 0xf000) == 0x2000 && (op & 15) == 14) return true; // MULU.W Rm,Rn
 if ((op & 0xf000) == 0x2000 && (op & 15) == 15) return true; // MULS.W Rm,Rn
 if (op == 0x3005 || op == 0x300d) return true; // DMULU.L / DMULS.L
 return false;
}

struct Compiler {
 UINT32 *hot_buf_ptr, *cold_buf_ptr;
 UINT32 *start, *out;
 unsigned hot_words_len;
 bool in_cold, overflowed;
 UINT32 pc, source_begin, block_pc;
 int cat;
 unsigned long long cat_words[CAT_COUNT];
 int cycles, exit_count, write_check_count, slow_mem_count, cold_branch_count;
 int special_guest[2], special_next;
 // Highest cycle cost any native path through this block reaches. An
 // out-of-line taken edge (below) can cost more than the fall-through that
 // follows it, and the dispatcher admits the block on its worst path.
 int max_taken;
 // A watched read may need separate general, service and mirror guards.
 BlockExit exits[MAX_INSNS*3];
 UINT16 exit_off[MAX_INSNS*3];
 SlowMemStub slow_mems[MAX_INSNS*2];
 ColdLongBranch cold_branches[MAX_INSNS];
 CodeWriteCheck write_checks[MAX_INSNS];
 enum { MAX_PENDING_LINKS = MAX_INSNS*4 + 8, MAX_SHARED_JUMPS = MAX_INSNS*4 + 8 };
 PendingLinkSite pending_links[MAX_PENDING_LINKS];
 int pending_link_count;
 SharedJumpRef shared_jumps[MAX_SHARED_JUMPS];
 int shared_jump_count;
 bool ended, folded_slot, in_delay_slot;
 // Fused fall-through budget: instructions still allowed to be absorbed after
 // a delayed conditional, and whether a fusion is in progress at all.
 bool fuse_active; int fuse_left;
 // Local emit_tail fallback (used only when shared trampoline stubs are inactive).
 BranchRef tail_pc_jump[MAX_INSNS*3+4], tail_nopc_jump[MAX_INSNS*3+4];
 int tail_pc_jumps, tail_nopc_jumps;
 int tail_pc_off, tail_nopc_off;
 bool has_ras_stub;
 UINT32 ras_ret_pc;
 UINT16 ras_push_off, ras_stub_off;
#if SALVIA_CV1K_INDIRECT_PIC
 bool has_pic_stub;
 UINT16 pic_exit_br0_off, pic_exit_br1_off, pic_way0_off;
 UINT16 pic_way0_stamp_off, pic_cold_way_off[PIC_WAYS];
 UINT16 pic_miss_off, pic_miss_br_off, pic_learn_off, pic_exit_blr_off;
#endif
 enum TState { T_UNKNOWN = 0, T_ZERO, T_ONE, T_CR0, T_COPY };
 int t_state, t_cr0_bit;
 bool t_cr0_set, tcopy_arm;

 Compiler(UINT32 *hot_dest, UINT32 *cold_dest, UINT32 address, const UINT16 *source)
  : hot_buf_ptr(hot_dest), cold_buf_ptr(cold_dest), start(hot_dest), out(hot_dest),
    hot_words_len(0), in_cold(false), overflowed(false),
    pc(address), block_pc(address), cycles(0), exit_count(0), write_check_count(0),
    slow_mem_count(0), cold_branch_count(0), special_next(0), max_taken(0),
    pending_link_count(0), shared_jump_count(0),
    ended(false), folded_slot(false), in_delay_slot(false), fuse_active(false), fuse_left(0),
    tail_pc_jumps(0), tail_nopc_jumps(0), tail_pc_off(-1), tail_nopc_off(-1),
    has_ras_stub(false), ras_ret_pc(0), ras_push_off(0), ras_stub_off(0),
#if SALVIA_CV1K_INDIRECT_PIC
    has_pic_stub(false), pic_exit_br0_off(0), pic_exit_br1_off(0), pic_way0_off(0),
    pic_way0_stamp_off(0), pic_miss_off(0), pic_miss_br_off(0), pic_learn_off(0), pic_exit_blr_off(0),
#endif
    t_state(T_UNKNOWN), t_cr0_bit(2), t_cr0_set(true), tcopy_arm(false)
 {
  source_begin = (UINT32)(uintptr_t)source;
  cat = CAT_BODY;
  for (int i = 0; i < CAT_COUNT; i++) cat_words[i] = 0;
  special_guest[0] = special_guest[1] = -1;
 }
 unsigned hot_used() const { return in_cold ? hot_words_len : (unsigned)(out - hot_buf_ptr); }
 unsigned cold_used() const { return in_cold ? (unsigned)(out - cold_buf_ptr) : 0u; }
 BranchRef cur_ref() const {
  BranchRef r;
  r.off = (UINT16)(in_cold ? (out - cold_buf_ptr) : (out - hot_buf_ptr));
  r.in_cold = in_cold ? 1u : 0u;
  return r;
 }
 BranchRef ptr_ref(const UINT32 *p) const {
  BranchRef r;
  r.off = (UINT16)(in_cold ? (p - cold_buf_ptr) : (p - hot_buf_ptr));
  r.in_cold = in_cold ? 1u : 0u;
  return r;
 }
 void emit(UINT32 x) {
  if (in_cold) {
   if (out >= cold_buf_ptr + MAX_COLD_WORDS) { overflowed = true; return; }
  } else {
   if (out >= hot_buf_ptr + MAX_WORDS) { overflowed = true; return; }
  }
  *out++ = x;
  ++cat_words[cat];
 }
 // Attribute every word emitted inside the scope to one phase.
 struct CatGuard {
  Compiler &c; int save;
  CatGuard(Compiler &owner, int k) : c(owner), save(owner.cat) { c.cat = k; }
  ~CatGuard() { c.cat = save; }
 };
 static UINT32 d(int op, int rt, int ra, int imm) {
  return ((UINT32)op << 26) | (rt << 21) | (ra << 16) | (imm & 0xffff);
 }
 static UINT32 x(int rt, int ra, int rb, int xo) {
  return 0x7c000000 | (rt << 21) | (ra << 16) | (rb << 11) | (xo << 1);
 }
 void load(int rt, int off) { emit(d(32, rt, 3, off)); }
 void store(int rt, int off) { emit(d(36, rt, 3, off)); }
 void imm(int rt, UINT32 value) {
  if ((INT32)value >= -32768 && (INT32)value <= 32767) emit(d(14, rt, 0, value));
  else {
   emit(d(15, rt, 0, value >> 16));
   if (value & 0xffff) emit(d(24, rt, rt, value));
  }
 }
 void move(int dst, int src) { if (dst != src) emit(x(src, dst, src, 444)); }
 void addi(int dst, int src, int value) { emit(d(14, dst, src, value)); }
 void add(int dst, int a, int b) { emit(x(dst, a, b, 266)); }
 void sub(int dst, int a, int b) { emit(x(dst, b, a, 40)); }
 void logic(int dst, int a, int b, int xo) { emit(x(a, dst, b, xo)); }
 void rotate(int dst, int src, int sh, int mb, int me, bool insert = false) {
  emit(((UINT32)(insert ? 20 : 21) << 26) | (src << 21) | (dst << 16) |
       (sh << 11) | (mb << 6) | (me << 1));
 }
 void t_clobber_cr0() { if (t_state == T_CR0) t_state = T_UNKNOWN; }
 void cmp(int a, int b, bool uns = false) { t_clobber_cr0(); emit(x(0, a, b, uns ? 32 : 0)); }
 void cmpi(int a, int value, bool uns = false) { t_clobber_cr0(); emit(d(uns ? 10 : 11, 0, a, value)); }
 // PPC ISA 2.01 single-field CR0 read (avoids full-CR microcoded mfcr on Xenon/Cell).
 void mfocrf_cr0(int rt) { emit(0x7c180026u | ((UINT32)rt << 21)); }
 // Detect non-empty contiguous 8-bit masks so TST/AND #imm can lower to single rlwinm.
 static bool mask8_contiguous(UINT32 m, int &mb, int &me) {
  if (!m || m > 255u) return false;
  UINT32 lsb = m & (0u - m);
  UINT32 top = m + lsb;
  if (top & (top - 1u)) return false;
  int lo_bit = 0, hi_bit = 0;
  while (((lsb >> lo_bit) & 1u) == 0u) ++lo_bit;
  while (((top >> (hi_bit + 1)) & 1u) == 0u) ++hi_bit;
  mb = 31 - hi_bit;
  me = 31 - lo_bit;
  return true;
 }
 static bool op_writes_t(UINT16 op) {
  if ((op & 0xff00) == 0xc800 || (op & 0xff00) == 0x8800) return true; // TST #imm, CMP/EQ #imm
  switch (op & 0xf00f) {
   case 0x600a: case 0x3004: case 0x2007: // NEGC, DIV1, DIV0S
   case 0x300e: // ADDC
   case 0x2008: case 0x200c: // TST, CMP/STR
   case 0x3000: case 0x3002: case 0x3003: case 0x3006: case 0x3007: // CMP/*
    return true;
   case 0x300a: // SUBC (n == m preserves SR.T)
    return ((op >> 8) & 15) != ((op >> 4) & 15);
  }
  switch (op & 0xf0ff) {
   case 0x4010: case 0x4011: case 0x4015: // DT, CMP/PZ, CMP/PL
   case 0x4024: case 0x4025: // ROTCL, ROTCR
   case 0x4000: case 0x4020: case 0x4001: case 0x4021: case 0x4004: case 0x4005: // SH*/ROT*
    return true;
  }
  return op == 0x0019 || op == 0x0008 || op == 0x0018; // DIV0U, CLRT, SETT
 }
 static bool op_preserves_cr0_no_t(UINT16 op) {
  if ((op & 0xf000) == 0xe000 || (op & 0xf000) == 0x7000) return true; // MOV #imm, ADD #imm
  if ((op & 0xff00) == 0xc700 || (op & 0xff00) == 0xc900 ||
      (op & 0xff00) == 0xca00 || (op & 0xff00) == 0xcb00) return true; // MOVA, AND/XOR/OR #imm
  switch (op & 0xf00f) {
   case 0x6003: case 0x6007: case 0x600b: case 0x600c: case 0x600d: case 0x600e: case 0x600f:
   case 0x6008: case 0x6009: case 0x300c: case 0x3008: case 0x2009: case 0x200a: case 0x200b:
   case 0x200d: case 0x3005: case 0x300d: case 0x0007: case 0x200e: case 0x200f:
    return true;
   case 0x300a: // SUBC Rn,Rn emits no cmp
    return ((op >> 8) & 15) == ((op >> 4) & 15);
  }
  switch (op & 0xf0ff) {
   case 0x0029: case 0x000a: case 0x001a: case 0x002a:
   case 0x400a: case 0x401a: case 0x402a: case 0x0002: case 0x0012: case 0x401e:
   case 0x4008: case 0x4018: case 0x4028: case 0x4009: case 0x4019: case 0x4029:
    return true;
  }
  return op == 0x0009 || op == 0x0028; // NOP, CLRMAC
 }
 static bool op_sets_cr0_for_t(UINT16 op) {
  if ((op & 0xff00) == 0xc800) return (op & 255u) != 0u; // TST #0 uses T_ONE
  if ((op & 0xff00) == 0x8800) return true; // CMP/EQ #imm
  switch (op & 0xf00f) {
   case 0x2008: case 0x200c: // TST, CMP/STR
   case 0x3000: case 0x3002: case 0x3003: case 0x3006: case 0x3007: // CMP/*
    return true;
  }
  switch (op & 0xf0ff) {
   case 0x4010: case 0x4011: case 0x4015: // DT, CMP/PZ, CMP/PL
    return true;
  }
  return false;
 }
 // Returns true if this T-writing op at `idx` feeds a later BT/BF/BT.S/BF.S
 // whose CR0 path is unavailable (either non-CR0 T producer or a CR0 clobber
 // intervenes), so copying r0 -> T_COPY_REG (r9) avoids reloading/masking G_SR.
 static bool need_tcopy_after(const UINT16 *source, int idx, int available) {
  UINT16 wop = source[idx];
  if (!op_writes_t(wop)) return false;
  if (wop == 0x0008 || wop == 0x0018 || wop == 0x0019 || wop == 0xc800) return false; // T_ZERO/T_ONE
  if ((wop & 0xf00f) == 0x300a && ((wop >> 8) & 15) == ((wop >> 4) & 15)) return false; // SUBC Rn,Rn
  bool cr0_ok = op_sets_cr0_for_t(wop);
  for (int i = idx + 1; i < available; ++i) {
   UINT16 op = source[i];
   if ((op & 0xff00) == 0x8900 || (op & 0xff00) == 0x8b00 ||
       (op & 0xff00) == 0x8d00 || (op & 0xff00) == 0x8f00) {
    return !cr0_ok;
   }
   if (op_writes_t(op)) return false;
   if ((op & 0xf000) == 0xa000 || (op & 0xf000) == 0xb000 ||
       (op & 0xf0ff) == 0x0023 || (op & 0xf0ff) == 0x0003 ||
       (op & 0xf0ff) == 0x402b || (op & 0xf0ff) == 0x400b || op == 0x000b) {
    return false;
   }
   if (cr0_ok && !op_preserves_cr0_no_t(op)) cr0_ok = false;
  }
  return false;
 }
 // Emit a conditional branch taken when (T == want_t) using T_CR0 / T_COPY / G_SR.
 UINT32 *emit_t_branch_dynamic(bool want_t) {
  if (t_state == T_CR0) {
   return branch(t_cr0_bit, want_t == t_cr0_set);
  }
  if (t_state == T_COPY) {
   cmpi(T_COPY_REG, 0);
   return branch(2, !want_t);
  }
  int sr = reg(G_SR);
  rotate(0, sr, 0, 31, 31);
  cmpi(0, 0);
  return branch(2, !want_t);
 }
 UINT32 *branch(int bit, bool set) {
  UINT32 *p = out; emit(0x40000000 | ((set ? 12 : 4) << 21) | (bit << 16)); return p;
 }
 UINT32 *jump() { UINT32 *p = out; emit(0x48000000); return p; }
 void patch(UINT32 *p) { *p |= ((UINT32)((char*)out - (char*)p) & ((*p >> 26) == 18 ? 0x03fffffc : 0xfffc)); }
 void constant(int off, UINT32 value) { imm(0, value); store(0, off); }

 void unlock() { special_guest[0] = special_guest[1] = -1; special_next = 0; }
 int reg(int guest, bool read = true) {
  if (guest < 16) return GUEST_R0_REG + guest;
  if (guest == G_SR) return GUEST_SR_REG;
  int slot = (special_guest[0] == guest) ? 0 : (special_guest[1] == guest ? 1 : (special_next++ & 1));
  int host = slot ? 10 : 8;
  special_guest[slot] = guest;
  if (read) load(host, reg_offset(guest));
  return host;
 }
 void dirty(int host) {
  if (host == 8 || host == 10)
   store(host, reg_offset(special_guest[host == 10 ? 1 : 0]));
 }
 void charge(int count) {
  addi(ICOUNT_REG, ICOUNT_REG, -count);
 }
 void emit_direct_chain(UINT32 target, UINT32 exit_ppc, int cost, bool set_ea) {
  CatGuard catScope(*this, cat == CAT_EXIT ? CAT_EXIT : CAT_COMPLETE);
  addi(ICOUNT_REG, ICOUNT_REG, -cost);
  cmpi(ICOUNT_REG, 0);
  UINT32 *slow0 = branch(1, false);
#if !defined(_XBOX)
  load(0, SO(chain_allow)); cmpi(0, 0); UINT32 *slow_ca = branch(2, true);
#endif
#if SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  UINT32 phys = target & AM;
  bool in_ram = sizeof(void*) == 4 && shadow && code_stamp && ram_base_registered() &&
                ((phys & ~(ram_window.span - 1)) == ram_window.start);
  bool is_rom = sizeof(void*) == 4 && shadow && !in_ram && (MemMapW[phys >> SH3_SHIFT] == NULL);
  UINT32 *slow_st = NULL;
  if (in_ram) {
   UINT32 off0 = (((phys - ram_window.start) & ram_window.mask) >> STAMP_SHIFT) & (STAMP_LINES - 1);
   UINT32 off1 = (off0 + 1) & (STAMP_LINES - 1);
   if (off0 < 32767 && off1 == off0 + 1) {
    emit(d(34, 0, STAMP_BASE_REG, (int)off0));
    emit(d(34, 7, STAMP_BASE_REG, (int)off1));
   } else if ((off0 & 0xffffu) != 0x7fffu && off1 == off0 + 1) {
    INT16 ha = (INT16)((off0 + 0x8000u) >> 16);
    INT16 lo = (INT16)(off0 & 0xffffu);
    emit(d(15, 7, STAMP_BASE_REG, ha));
    emit(d(34, 0, 7, lo));
    emit(d(34, 7, 7, lo + 1));
   } else {
    imm(0, off0); imm(7, off1);
    emit(x(0, STAMP_BASE_REG, 0, 87));
    emit(x(7, STAMP_BASE_REG, 7, 87));
   }
   logic(0, 0, 7, 444);
   cmpi(0, 0);
   slow_st = branch(2, false);
  }
  bool emit_link = (in_ram || is_rom) && link_sites &&
                   (link_site_count + (unsigned)pending_link_count + 1u < (unsigned)MAX_LINK_SITES) &&
                   pending_link_count < MAX_PENDING_LINKS;
  BranchRef patch_ref = { 0, 0 };
  if (emit_link) {
   patch_ref = cur_ref();
   jump();
  }
  BranchRef slow_ref = cur_ref();
  patch(slow0);
#if !defined(_XBOX)
  patch(slow_ca);
#endif
  if (slow_st) patch(slow_st);
#else
  bool emit_link = false;
  BranchRef patch_ref = { 0, 0 }, slow_ref = { 0, 0 };
  patch(slow0);
#if !defined(_XBOX)
  patch(slow_ca);
#endif
#endif
  imm(0, target); store(0, SO(pc));
  if (set_ea) store(0, SO(ea));
  if (exit_ppc != target) imm(0, exit_ppc);
  store(0, SO(ppc));
  if (emit_link) {
   PendingLinkSite &pl = pending_links[pending_link_count++];
   pl.patch_ref = patch_ref;
   pl.slow_ref = slow_ref;
   pl.ret_imm_ref = cur_ref();
   pl.target_pc = target;
   emit(d(15, RET_REG, 0, 0));       // lis r6, 0 (patched in finalize)
   emit(d(24, RET_REG, RET_REG, 1)); // ori r6, r6, 1 (patched in finalize)
  } else {
   imm(RET_REG, 1);
  }
  emit(0x4e800020);
 }
 void finish(UINT32 next, int cost, int result, bool set_pc = true, bool may_delay = false) {
  CatGuard catScope(*this, cat == CAT_EXIT ? CAT_EXIT : CAT_COMPLETE);
  if (set_pc && result == 1 && !may_delay) {
   emit_direct_chain(next, next, cost, false);
   return;
  }
  if (!set_pc && result == 1 && may_delay) {
   imm(0, next); store(0, SO(ppc));
   addi(ICOUNT_REG, ICOUNT_REG, -cost);
   imm(RET_REG, 1);
   emit(0x4e800020);
   return;
  }
  if (!set_pc) load(7, SO(pc));
  imm(0,next);
  imm(12,cost);
  imm(RET_REG,result);
  tail_jump(set_pc);
 }
 void tail_jump(bool set_pc, bool is_rts = false) {
  const UINT32 *shared = NULL;
  if (is_rts && shared_rts_tail) shared = shared_rts_tail;
  else shared = set_pc ? shared_tail_pc : shared_tail_nopc;
  if (shared && code && (unsigned)CACHE_BYTES <= 0x02000000u && shared_jump_count < MAX_SHARED_JUMPS) {
   SharedJumpRef &sj = shared_jumps[shared_jump_count++];
   sj.site = cur_ref();
   sj.target = shared;
   jump();
   return;
  }
  BranchRef ref = cur_ref();
  jump();
  if (set_pc) {
   if (tail_pc_jumps < MAX_INSNS*3+4) tail_pc_jump[tail_pc_jumps++] = ref;
   else overflowed = true;
  } else {
   if (tail_nopc_jumps < MAX_INSNS*3+4) tail_nopc_jump[tail_nopc_jumps++] = ref;
   else overflowed = true;
  }
 }
 bool emit_indirect_pic(int cost) {
#if SALVIA_CV1K_INDIRECT_PIC && SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  if (in_cold || sizeof(void*) != 4 || !shadow || !code_stamp || !shared_shadow_lookup ||
      !pic_sites || has_pic_stub || (pic_site_count + 1u >= (unsigned)MAX_PIC_SITES))
   return false;
  CatGuard catScope(*this, CAT_COMPLETE);
  has_pic_stub = true;
  store(7, SO(ppc));                               // stw r7, SO(ppc)(r3)
  addi(ICOUNT_REG, ICOUNT_REG, -cost);             // addi r31, r31, -cost
  cmpi(ICOUNT_REG, 0);                             // cmpwi r31, 0
  pic_exit_br0_off = (UINT16)(out - hot_buf_ptr);
  emit(0x40810000u);                               // ble cold_exit_blr
#if !defined(_XBOX)
  load(0, SO(chain_allow));
  cmpi(0, 0);
  pic_exit_br1_off = (UINT16)(out - hot_buf_ptr);
  emit(0x41820000u);                               // beq cold_exit_blr
#endif
  pic_way0_off = (UINT16)(out - hot_buf_ptr);
  emit(0x6ce0ffffu);                               // [0] xoris  r0, r7, 0xffff
  emit(0x2800ffffu);                               // [1] cmplwi cr0, r0, 0xffff
  emit(0x40820000u);                               // [2] bne    cold_way1
  emit(0x48000000u);                               // [3] b      cold_way0_stamp (or b target0 for ROM)
  return true;
#else
  (void)cost;
  return false;
#endif
 }
 void emit_ras_push(UINT32 ret_pc) {
#if SALVIA_CV1K_RAS && SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  if (in_cold || sizeof(void*) != 4 || !shadow || !code_stamp || !shared_rts_tail || !link_sites ||
      (link_site_count + (unsigned)pending_link_count + 1u >= (unsigned)MAX_LINK_SITES) ||
      pending_link_count >= MAX_PENDING_LINKS || has_ras_stub) return;
  UINT32 phys = ret_pc & AM;
  bool in_ram = ram_base_registered() && ((phys & ~(ram_window.span - 1)) == ram_window.start);
  bool is_rom = !in_ram && (MemMapW[phys >> SH3_SHIFT] == NULL);
  if (!in_ram && !is_rom) return;
  CatGuard catScope(*this, CAT_COMPLETE);
  unlock();
  has_ras_stub = true;
  ras_ret_pc = ret_pc;
  ras_push_off = (UINT16)(out - hot_buf_ptr);
  emit(d(15, 11, 0, 0));
  emit(d(24, 11, 11, 0));
  imm(8, (UINT32)(uintptr_t)&ras_state);
  emit(d(32, 10, 8, (int)offsetof(RasState, top)));
  add(12, 8, 10);
  imm(0, ret_pc | 1u);
  emit(d(36, 0, 12, 0));
  emit(d(36, 11, 12, 4));
  addi(10, 10, 8);
  rotate(10, 10, 0, 25, 28);
  emit(d(36, 10, 8, (int)offsetof(RasState, top)));
#else
  (void)ret_pc;
#endif
 }
 void emit_tail() {
  if (!tail_pc_jumps && !tail_nopc_jumps) return;
  CatGuard catScope(*this, CAT_EXIT);
  if (tail_pc_jumps) {
   tail_pc_off = (int)(out - cold_buf_ptr);
   store(0, SO(pc));
   move(7, 0);
  }
  tail_nopc_off = (int)(out - cold_buf_ptr);
  store(0, SO(ppc));
  sub(ICOUNT_REG, ICOUNT_REG, 12);
#if SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  if (sizeof(void*) == 4 && sizeof(Shadow) == 128 && shadow && code_stamp) {
   cmpi(RET_REG, 1); UINT32 *nc0 = branch(2, false);
   cmpi(ICOUNT_REG, 0); UINT32 *nc1 = branch(1, false);
#if !defined(_XBOX)
   load(0, SO(chain_allow)); cmpi(0, 0); UINT32 *nc3 = branch(2, true);
#endif
   load(11, SO(delay));
   cmpi(11, 0); UINT32 *nc2 = branch(2, false);
   rotate(0, 7, 31, 1, 31);
   rotate(8, 7, 21, 11, 31);
   rotate(9, 7, 11, 21, 31);
   logic(0, 0, 8, 316);
   logic(0, 0, 9, 316);
   int set_bits = 0; for (unsigned s = CACHE_SETS; s > 1; s >>= 1) ++set_bits;
   rotate(8, 0, 7, 25 - set_bits, 24);
   imm(9, (UINT32)(uintptr_t)shadow);
   add(8, 9, 8);
   emit(d(32, 9, 8, (int)offsetof(Shadow, pc)));
   emit(d(32, 11, 8, (int)offsetof(Shadow, entry)));
   emit(d(34, 10, 8, (int)offsetof(Shadow, stamp_ok)));
   cmp(9, 7); UINT32 *nc4 = branch(2, false);
   cmpi(11, 0); UINT32 *nc5 = branch(2, true);
   emit(0x7d6903a6); // mtctr r11
   cmpi(10, 0); UINT32 *nc7 = branch(2, true);
   cmpi(10, 2); UINT32 *imm_ok = branch(2, true);
   emit(d(32, 10, 8, (int)offsetof(Shadow, stamp_first)));
   emit(d(32, 12, 8, (int)offsetof(Shadow, stamp_last)));
   emit(x(10, STAMP_BASE_REG, 10, 87));
   emit(x(12, STAMP_BASE_REG, 12, 87));
   logic(10, 10, 12, 444);
   cmpi(10, 0); UINT32 *nc9 = branch(2, false);
   patch(imm_ok);
   emit(0x4e800420); // bctr
   patch(nc0); patch(nc1); patch(nc2); patch(nc4);
#if !defined(_XBOX)
   patch(nc3);
#endif
   patch(nc5); patch(nc7); patch(nc9);
  }
#endif
  emit(0x4e800020); // blr
 }
 // Branch out of the straight-line fast path only when a guard fails.
 // All guards for one memory operation share an exit before that operation.
 void guard(int bit, bool set, unsigned service_opcode=0) {
  CatGuard catScope(*this, CAT_MEMGUARD);
  // A guard inside a delay slot publishes a pending slot instead of PC, so it
  // can never share an exit with a guard for the same instruction compiled on
  // a path that arrives there directly.
  if (!exit_count || exits[exit_count-1].pc != pc || exits[exit_count-1].conditional ||
      exits[exit_count-1].service_opcode!=service_opcode || exits[exit_count-1].delay_slot!=in_delay_slot) {
   if (exit_count >= MAX_INSNS * 3) { overflowed = true; return; }
   BlockExit &e = exits[exit_count++];
   e.count = 0; e.pc = pc; e.cycles = cycles;
   e.delay_slot = in_delay_slot;
   e.conditional = false; e.service_opcode=service_opcode;
  }
  BlockExit &e = exits[exit_count-1];
  if (e.count >= 8) { overflowed = true; return; }
  e.branches[e.count++] = ptr_ref(branch(bit, !set));
 }
 // A distinct taken edge encodes the validated MOV.L in its return value.
 // Generated functions stay leaf functions; the dispatcher calls RL safely
 // through the normal C++ ABI, with all cached guest registers committed.
 void guard_watch(unsigned opcode) {
  guard(2,false,opcode); // equality with the watched longword
 }
 bool emit_exits() {
  if (in_cold) return !overflowed;
  hot_words_len = (unsigned)(out - hot_buf_ptr);
  in_cold = true;
  out = cold_buf_ptr;
  if (cold_branch_count) {
   CatGuard catScope(*this, CAT_EXIT);
   UINT32 saved_pc = pc; int saved_cycles = cycles; bool saved_delay = in_delay_slot;
   for (int i = 0; i < cold_branch_count; ++i) {
    if (overflowed) break;
    ColdLongBranch &cb = cold_branches[i];
    cb.cold_target_off = (UINT16)(out - cold_buf_ptr);
    t_state = T_UNKNOWN; tcopy_arm = false;
    int ccyc = cb.cycles + 1;
    if (cb.has_mid) {
     pc = cb.pc + 2; cycles = ccyc; in_delay_slot = false;
     instruction(cb.mid_op);
     ++ccyc;
    }
    const bool slot_guard = op_may_guard(cb.slot_op);
    if (slot_guard) {
     imm(0, cb.bra_target); store(0, SO(pc)); store(0, SO(ea));
    }
    pc = cb.pc + (cb.has_mid ? 6 : 4);
    cycles = ccyc; in_delay_slot = true;
    instruction(cb.slot_op);
    in_delay_slot = false;
    ccyc += 3;
    if (ccyc > max_taken) max_taken = ccyc;
    emit_direct_chain(cb.bra_target, cb.bra_target, ccyc, !slot_guard);
   }
   pc = saved_pc; cycles = saved_cycles; in_delay_slot = saved_delay;
  }
  if (slow_mem_count) {
   CatGuard catScope(*this, CAT_MEMADDR);
   UINT32 saved_pc = pc; int saved_cycles = cycles; bool saved_delay = in_delay_slot;
   for (int i = 0; i < slow_mem_count; ++i) {
    if (overflowed) break;
    SlowMemStub &s = slow_mems[i];
    s.stub_off = (UINT16)(out - cold_buf_ptr);
    pc = s.pc; cycles = s.cycles; in_delay_slot = s.delay_slot;
    if (s.write) {
     rotate(0, 11, 16, 16, 31);
     cmpi(0, 0xe000, true);
     UINT32 *not_p4 = branch(0, true);
     cmpi(0, 0xf000, true);
     guard(2, true, s.device_opcode);
     UINT32 *is_cache_ram = jump();
     patch(not_p4);
     rotate(0, 11, 18, 17, 29);
     UINT32 *done_offset = jump();
     patch(is_cache_ram);
     rotate(0, 11, 18, 14, 29);
     patch(done_offset);
     load(12, SO(write_map));
     emit(x(12, 12, 0, 23));
     cmpi(12, SH3_MAXHANDLER, true);
     guard(0, false, s.device_opcode);
     rotate(0, 11, 0, 16, 31);
     add(12, 12, 0);
    } else {
     rotate(0, 11, 16, 16, 31);
     cmpi(0, 0xe000, true);
     guard(1, false, s.device_opcode);
     rotate(0, 11, 18, 17, 29);
     load(12, SO(read_map));
     emit(x(12, 12, 0, 23));
     cmpi(12, SH3_MAXHANDLER, true);
     guard(0, false, s.device_opcode);
     rotate(0, 11, 0, 16, 31);
     add(12, 12, 0);
    }
    if (ram_base_registered()) sub(12, 12, RAM_BASE_REG);
    s.back_jump_off = (UINT16)(out - cold_buf_ptr);
    jump(); // patched to s.branch_back in finalize()
   }
   pc = saved_pc; cycles = saved_cycles; in_delay_slot = saved_delay;
  }
  CatGuard catScope(*this, CAT_EXIT);
  for (int i = 0; i < exit_count; i++) {
   if (overflowed) break;
   BlockExit &e = exits[i];
   exit_off[i] = (UINT16)(out - cold_buf_ptr);
   if (e.conditional) {
    emit_direct_chain(e.target, e.pc, e.cycles, true);
    continue;
   }
   if (e.delay_slot) constant(SO(delay),e.pc);
   else imm(0,e.pc);
   imm(12,e.cycles);
   imm(RET_REG,e.service_opcode ? (int)(2u|(e.service_opcode<<2)) : 0);
   tail_jump(!e.delay_slot);
  }
  emit_tail();
#if SALVIA_CV1K_RAS && SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  if (has_ras_stub && !overflowed) {
   CatGuard catScope(*this, CAT_EXIT);
   ras_stub_off = (UINT16)(out - cold_buf_ptr);
   UINT32 phys = ras_ret_pc & AM;
   bool in_ram = sizeof(void*) == 4 && shadow && code_stamp && ram_base_registered() &&
                 ((phys & ~(ram_window.span - 1)) == ram_window.start);
   UINT32 *slow_st = NULL;
   if (in_ram) {
    UINT32 off0 = (((phys - ram_window.start) & ram_window.mask) >> STAMP_SHIFT) & (STAMP_LINES - 1);
    UINT32 off1 = (off0 + 1) & (STAMP_LINES - 1);
    if (off0 < 32767 && off1 == off0 + 1) {
     emit(d(34, 0, STAMP_BASE_REG, (int)off0));
     emit(d(34, 10, STAMP_BASE_REG, (int)off1));
    } else if ((off0 & 0xffffu) != 0x7fffu && off1 == off0 + 1) {
     INT16 ha = (INT16)((off0 + 0x8000u) >> 16);
     INT16 lo = (INT16)(off0 & 0xffffu);
     emit(d(15, 10, STAMP_BASE_REG, ha));
     emit(d(34, 0, 10, lo));
     emit(d(34, 10, 10, lo + 1));
    } else {
     imm(0, off0); imm(10, off1);
     emit(x(0, STAMP_BASE_REG, 0, 87));
     emit(x(10, STAMP_BASE_REG, 10, 87));
    }
    logic(0, 0, 10, 444);
    cmpi(0, 0);
    slow_st = branch(2, false);
   }
   bool emit_link = link_sites &&
                    (link_site_count + (unsigned)pending_link_count + 1u < (unsigned)MAX_LINK_SITES) &&
                    pending_link_count < MAX_PENDING_LINKS;
   BranchRef patch_ref = { 0, 0 };
   if (emit_link) {
    patch_ref = cur_ref();
    jump();
   }
   BranchRef slow_ref = cur_ref();
   if (slow_st) patch(slow_st);
   if (emit_link) {
    PendingLinkSite &pl = pending_links[pending_link_count++];
    pl.patch_ref = patch_ref;
    pl.slow_ref = slow_ref;
    pl.ret_imm_ref = cur_ref();
    pl.target_pc = ras_ret_pc;
    emit(d(15, RET_REG, 0, 0));
    emit(d(24, RET_REG, RET_REG, 1));
   } else {
    imm(RET_REG, 1);
   }
   emit(0x4e800020);
  }
#endif
#if SALVIA_CV1K_INDIRECT_PIC && SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  if (has_pic_stub && !overflowed) {
   CatGuard catScope(*this, CAT_EXIT);
   if (cold_used() + 52u > MAX_COLD_WORDS) { overflowed = true; return false; }
   pic_way0_stamp_off = (UINT16)(out - cold_buf_ptr);
   for (int k = 0; k < 6; ++k) emit(0x60000000u);
   UINT32 *way_dirty[PIC_WAYS];
   way_dirty[0] = branch(2, false);                // [6] bne cold_exit_blr
   emit(0x48000000u);                              // [7] b target0
   pic_cold_way_off[0] = 0;
   for (int w = 1; w < PIC_WAYS; ++w) {
    pic_cold_way_off[w] = (UINT16)(out - cold_buf_ptr);
    emit(0x6ce0ffffu);                             // [0] xoris  r0, r7, 0xffff
    emit(0x2800ffffu);                             // [1] cmplwi cr0, r0, 0xffff
    emit(0x40820000u | (9u * 4u));                 // [2] bne +36 (skip 8-word hit body)
    for (int k = 0; k < 6; ++k) emit(0x60000000u); // [3..8]
    way_dirty[w] = branch(2, false);               // [9] bne cold_exit_blr
    emit(0x48000000u);                             // [10] b target_w
   }
   pic_miss_off = (UINT16)(out - cold_buf_ptr);
   imm(RET_REG, 1);                                // li r6, 1
   pic_miss_br_off = (UINT16)(out - cold_buf_ptr);
   emit(0x48000000u | 4u);                         // b cold_learn (patched to b shared_shadow_lookup when megamorphic)
   pic_learn_off = (UINT16)(out - cold_buf_ptr);
   emit(d(15, RET_REG, 0, 0));                     // lis r6, hi(ret_val)
   emit(d(24, RET_REG, RET_REG, 5));               // ori r6, r6, lo(ret_val)
   emit(0x4e800020u);                              // blr
   pic_exit_blr_off = (UINT16)(out - cold_buf_ptr);
   for (int w = 0; w < PIC_WAYS; ++w) patch(way_dirty[w]);
   imm(RET_REG, 1);                                // li r6, 1
   emit(0x4e800020u);                              // blr
  }
#endif
  return !overflowed;
 }
 // Relocate staged hot_buf/cold_buf into [hot_dst+pre_words, hot_dst+pre_words+hot_words)
 // and [cold_dst, cold_dst+cold_words), validating every cross-buffer bc (±32 KiB)
 // and unconditional b (±32 MiB) displacement before committing LinkSites/PicSites and copying.
 bool finalize(UINT32 *hot_dst, UINT32 *cold_dst, UINT32 hot_va, UINT32 cold_va, unsigned sector,
               unsigned pre_words = 0, unsigned pre_lines = 0) {
  if (overflowed) return false;
  unsigned hwords = hot_used();
  unsigned cwords = cold_used();
  if (hwords + pre_words > MAX_WORDS || cwords > MAX_COLD_WORDS) return false;
  UINT32 *body_dst = hot_dst + pre_words;
  UINT32 body_va = hot_va + pre_words * 4u;
  // Pass 1: validate and patch all staging-buffer displacements before touching LinkSites/PicSites.
  for (int i = 0; i < shared_jump_count; ++i) {
   SharedJumpRef &sj = shared_jumps[i];
   UINT32 *buf_ptr = sj.site.in_cold ? cold_buf_ptr : hot_buf_ptr;
   unsigned lim = sj.site.in_cold ? cwords : hwords;
   if (sj.site.off >= lim || !sj.target) return false;
   UINT32 site_va = (sj.site.in_cold ? cold_va : body_va) + (UINT32)sj.site.off * 4u;
   INT64 disp = (INT64)(uintptr_t)sj.target - (INT64)site_va;
   if (disp < -0x02000000LL || disp >= 0x02000000LL || (disp & 3)) return false;
   buf_ptr[sj.site.off] = 0x48000000u | ((UINT32)disp & 0x03fffffcu);
  }
  for (int i = 0; i < cold_branch_count; ++i) {
   ColdLongBranch &cb = cold_branches[i];
   if (cb.hot_branch_off >= hwords || cb.cold_target_off >= cwords) return false;
   UINT32 site_va = body_va + (UINT32)cb.hot_branch_off * 4u;
   UINT32 tgt_va  = cold_va + (UINT32)cb.cold_target_off * 4u;
   INT64 disp = (INT64)tgt_va - (INT64)site_va;
   UINT32 insn = hot_buf_ptr[cb.hot_branch_off];
   if ((insn >> 26) == 18u) {
    if (disp < -0x02000000LL || disp >= 0x02000000LL || (disp & 3)) return false;
    hot_buf_ptr[cb.hot_branch_off] = (insn & ~0x03fffffcu) | ((UINT32)disp & 0x03fffffcu);
   } else {
    if (disp < -32768LL || disp > 32764LL || (disp & 3)) return false;
    hot_buf_ptr[cb.hot_branch_off] = (insn & ~0xfffcu) | ((UINT32)disp & 0xfffcu);
   }
  }
  for (int i = 0; i < slow_mem_count; ++i) {
   SlowMemStub &s = slow_mems[i];
   if (s.stub_off >= cwords || s.back_jump_off >= cwords) return false;
   UINT32 *src_buf = s.branch_to_stub.in_cold ? cold_buf_ptr : hot_buf_ptr;
   unsigned src_lim = s.branch_to_stub.in_cold ? cwords : hwords;
   if (s.branch_to_stub.off >= src_lim) return false;
   UINT32 site_va = (s.branch_to_stub.in_cold ? cold_va : body_va) + (UINT32)s.branch_to_stub.off * 4u;
   UINT32 stub_va = cold_va + (UINT32)s.stub_off * 4u;
   INT64 disp = (INT64)stub_va - (INT64)site_va;
   if (disp < -32768LL || disp > 32764LL || (disp & 3)) return false;
   src_buf[s.branch_to_stub.off] = (src_buf[s.branch_to_stub.off] & ~0xfffcu) | ((UINT32)disp & 0xfffcu);
   unsigned back_lim = s.branch_back.in_cold ? cwords : hwords;
   if (s.branch_back.off > back_lim) return false;
   UINT32 back_site_va = cold_va + (UINT32)s.back_jump_off * 4u;
   UINT32 back_tgt_va  = (s.branch_back.in_cold ? cold_va : body_va) + (UINT32)s.branch_back.off * 4u;
   INT64 back_disp = (INT64)back_tgt_va - (INT64)back_site_va;
   if (back_disp < -0x02000000LL || back_disp >= 0x02000000LL || (back_disp & 3)) return false;
   cold_buf_ptr[s.back_jump_off] = 0x48000000u | ((UINT32)back_disp & 0x03fffffcu);
  }
  for (int i = 0; i < exit_count; ++i) {
   BlockExit &e = exits[i];
   if (exit_off[i] >= cwords) return false;
   UINT32 tgt_va = cold_va + (UINT32)exit_off[i] * 4u;
   for (int j = 0; j < e.count; ++j) {
    BranchRef ref = e.branches[j];
    UINT32 *buf_ptr = ref.in_cold ? cold_buf_ptr : hot_buf_ptr;
    unsigned lim = ref.in_cold ? cwords : hwords;
    if (ref.off >= lim) return false;
    UINT32 site_va = (ref.in_cold ? cold_va : body_va) + (UINT32)ref.off * 4u;
    INT64 disp = (INT64)tgt_va - (INT64)site_va;
    UINT32 insn = buf_ptr[ref.off];
    if ((insn >> 26) == 18u) {
     if (disp < -0x02000000LL || disp >= 0x02000000LL || (disp & 3)) return false;
     buf_ptr[ref.off] = (insn & ~0x03fffffcu) | ((UINT32)disp & 0x03fffffcu);
    } else {
     if (disp < -32768LL || disp > 32764LL || (disp & 3)) return false;
     buf_ptr[ref.off] = (insn & ~0xfffcu) | ((UINT32)disp & 0xfffcu);
    }
   }
  }
  if (tail_pc_jumps) {
   if (tail_pc_off < 0 || (unsigned)tail_pc_off >= cwords) return false;
   UINT32 tgt_va = cold_va + (UINT32)tail_pc_off * 4u;
   for (int i = 0; i < tail_pc_jumps; ++i) {
    BranchRef ref = tail_pc_jump[i];
    UINT32 *buf_ptr = ref.in_cold ? cold_buf_ptr : hot_buf_ptr;
    unsigned lim = ref.in_cold ? cwords : hwords;
    if (ref.off >= lim) return false;
    UINT32 site_va = (ref.in_cold ? cold_va : body_va) + (UINT32)ref.off * 4u;
    INT64 disp = (INT64)tgt_va - (INT64)site_va;
    if (disp < -0x02000000LL || disp >= 0x02000000LL || (disp & 3)) return false;
    buf_ptr[ref.off] = (buf_ptr[ref.off] & ~0x03fffffcu) | ((UINT32)disp & 0x03fffffcu);
   }
  }
  if (tail_nopc_jumps) {
   if (tail_nopc_off < 0 || (unsigned)tail_nopc_off >= cwords) return false;
   UINT32 tgt_va = cold_va + (UINT32)tail_nopc_off * 4u;
   for (int i = 0; i < tail_nopc_jumps; ++i) {
    BranchRef ref = tail_nopc_jump[i];
    UINT32 *buf_ptr = ref.in_cold ? cold_buf_ptr : hot_buf_ptr;
    unsigned lim = ref.in_cold ? cwords : hwords;
    if (ref.off >= lim) return false;
    UINT32 site_va = (ref.in_cold ? cold_va : body_va) + (UINT32)ref.off * 4u;
    INT64 disp = (INT64)tgt_va - (INT64)site_va;
    if (disp < -0x02000000LL || disp >= 0x02000000LL || (disp & 3)) return false;
    buf_ptr[ref.off] = (buf_ptr[ref.off] & ~0x03fffffcu) | ((UINT32)disp & 0x03fffffcu);
   }
  }
#if SALVIA_CV1K_RAS && SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  if (has_ras_stub) {
   if ((unsigned)ras_push_off + 1u >= hwords || ras_stub_off >= cwords) return false;
   UINT32 stub_va = cold_va + (UINT32)ras_stub_off * 4u;
   hot_buf_ptr[ras_push_off]     = d(15, 11, 0, (int)(stub_va >> 16));
   hot_buf_ptr[ras_push_off + 1] = d(24, 11, 11, (int)(stub_va & 0xffffu));
  }
#endif
#if SALVIA_CV1K_INDIRECT_PIC && SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  if (has_pic_stub) {
   if (pic_exit_br0_off >= hwords || (unsigned)pic_way0_off + 3u >= hwords ||
       pic_exit_blr_off >= cwords || pic_cold_way_off[1] >= cwords ||
       pic_way0_stamp_off >= cwords || (unsigned)pic_learn_off + 2u >= cwords ||
       pic_miss_br_off >= cwords)
    return false;
   UINT32 exit_va = cold_va + (UINT32)pic_exit_blr_off * 4u;
   INT64 d0 = (INT64)exit_va - (INT64)(body_va + (UINT32)pic_exit_br0_off * 4u);
   if (d0 < -32768LL || d0 > 32764LL || (d0 & 3)) return false;
   hot_buf_ptr[pic_exit_br0_off] = (hot_buf_ptr[pic_exit_br0_off] & ~0xfffcu) | ((UINT32)d0 & 0xfffcu);
#if !defined(_XBOX)
   if (pic_exit_br1_off >= hwords) return false;
   INT64 d1 = (INT64)exit_va - (INT64)(body_va + (UINT32)pic_exit_br1_off * 4u);
   if (d1 < -32768LL || d1 > 32764LL || (d1 & 3)) return false;
   hot_buf_ptr[pic_exit_br1_off] = (hot_buf_ptr[pic_exit_br1_off] & ~0xfffcu) | ((UINT32)d1 & 0xfffcu);
#endif
   INT64 dw1 = (INT64)(cold_va + (UINT32)pic_cold_way_off[1] * 4u) - (INT64)(body_va + (UINT32)(pic_way0_off + 2u) * 4u);
   if (dw1 < -32768LL || dw1 > 32764LL || (dw1 & 3)) return false;
   hot_buf_ptr[pic_way0_off + 2u] = 0x40820000u | ((UINT32)dw1 & 0xfffcu);
   INT64 ds0 = (INT64)(cold_va + (UINT32)pic_way0_stamp_off * 4u) - (INT64)(body_va + (UINT32)(pic_way0_off + 3u) * 4u);
   if (ds0 < -0x02000000LL || ds0 >= 0x02000000LL || (ds0 & 3)) return false;
   hot_buf_ptr[pic_way0_off + 3u] = 0x48000000u | ((UINT32)ds0 & 0x03fffffcu);
  }
#endif
  for (int i = 0; i < pending_link_count; ++i) {
   PendingLinkSite &pl = pending_links[i];
   unsigned plim = pl.patch_ref.in_cold ? cwords : hwords;
   unsigned slim = pl.slow_ref.in_cold ? cwords : hwords;
   unsigned rlim = pl.ret_imm_ref.in_cold ? cwords : hwords;
   if (pl.patch_ref.off >= plim || pl.slow_ref.off >= slim || (unsigned)pl.ret_imm_ref.off + 1u >= rlim)
    return false;
  }
  // Pass 2: commit LinkSites/PicSites (all validations passed) and copy hot/cold buffers.
#if SALVIA_CV1K_STAMP_PROBE >= 1 && SALVIA_CV1K_SHADOW
  for (int i = 0; i < pending_link_count; ++i) {
   PendingLinkSite &pl = pending_links[i];
   UINT32 *patch_buf = pl.patch_ref.in_cold ? cold_buf_ptr : hot_buf_ptr;
   UINT32 *ret_buf   = pl.ret_imm_ref.in_cold ? cold_buf_ptr : hot_buf_ptr;
   UINT32 *real_site = (pl.patch_ref.in_cold ? cold_dst : body_dst) + pl.patch_ref.off;
   UINT32 *real_slow = (pl.slow_ref.in_cold ? cold_dst : body_dst) + pl.slow_ref.off;
   INT32 slow_rel = (INT32)((char*)real_slow - (char*)real_site);
   patch_buf[pl.patch_ref.off] = 0x48000000u | ((UINT32)slow_rel & 0x03fffffcu);
   unsigned lid = 0;
   if (link_sites && link_site_count + 1 < MAX_LINK_SITES) {
    lid = ++link_site_count;
    LinkSite &ls = link_sites[lid];
    ls.site = real_site; ls.slow_target = real_slow; ls.target_pc = pl.target_pc;
    ls.src_sector = (UINT8)sector;
    ls.dst_sector = 0xFF;
    unsigned bucket = link_target_bucket(pl.target_pc);
    ls.next_target = link_target_head[bucket];
    link_target_head[bucket] = lid;
    if (shadow) {
     const Shadow &sh = shadow[((pl.target_pc >> 1) ^ (pl.target_pc >> 11) ^ (pl.target_pc >> 21)) & (CACHE_SETS - 1)];
     if (sh.pc == pl.target_pc && sh.entry && sh.stamp_ok &&
         (!sh.check_read_map || MemMapR[(pl.target_pc & AM) >> SH3_SHIFT] == MemMapF[(pl.target_pc & AM) >> SH3_SHIFT])) {
      INT32 rel = (INT32)((char*)sh.entry - (char*)real_site);
      if (rel >= -0x02000000 && rel < 0x02000000) {
       patch_buf[pl.patch_ref.off] = 0x48000000u | ((UINT32)rel & 0x03fffffcu);
       ls.dst_sector = sh.sector;
      }
     }
    }
   }
   UINT32 ret_val = 1u | (lid << 4);
   ret_buf[pl.ret_imm_ref.off]     = d(15, RET_REG, 0, (int)(ret_val >> 16));
   ret_buf[pl.ret_imm_ref.off + 1] = d(24, RET_REG, RET_REG, (int)(ret_val & 0xffffu));
  }
#if SALVIA_CV1K_INDIRECT_PIC
  if (has_pic_stub) {
   unsigned pid = 0;
   if (pic_sites && pic_site_count + 1u < (unsigned)MAX_PIC_SITES) {
    pid = ++pic_site_count;
    PicSite &ps = pic_sites[pid];
    ps.way_check[0] = body_dst + pic_way0_off;
    ps.way_hit[0]   = cold_dst + pic_way0_stamp_off;
    for (int w = 1; w < PIC_WAYS; ++w) {
     ps.way_check[w] = cold_dst + pic_cold_way_off[w];
     ps.way_hit[w]   = cold_dst + pic_cold_way_off[w] + 3;
    }
    ps.miss_branch  = cold_dst + pic_miss_br_off;
    ps.learn_target = cold_dst + pic_learn_off;
    ps.src_sector   = (UINT8)sector;
    ps.megamorphic  = 0;
    for (int w = 0; w < PIC_WAYS; ++w) {
     ps.way_target_pc[w]  = 0;
     ps.way_dst_sector[w] = 0xFF;
    }
   }
   UINT32 ret_val = pid ? (1u | 4u | (pid << 4)) : 1u;
   cold_buf_ptr[pic_learn_off]     = d(15, RET_REG, 0, (int)(ret_val >> 16));
   cold_buf_ptr[pic_learn_off + 1] = d(24, RET_REG, RET_REG, (int)(ret_val & 0xffffu));
  }
#endif
#endif
  if (pre_words && hot_dst) {
   UINT32 line1 = (hot_va & ~127u) + 128u;
   UINT32 *p = hot_dst;
   *p++ = d(15, 11, 0, (int)(line1 >> 16));       // lis  r11, hi(line1)
   *p++ = d(24, 11, 11, (int)(line1 & 0xffffu));  // ori  r11, r11, lo(line1)
   *p++ = x(0, 0, 11, 278);                       // dcbt 0, r11
   for (unsigned k = 1; k < pre_lines; ++k) {
    *p++ = d(14, 0, 0, (int)(k * 128u));          // li   r0, k*128
    *p++ = x(0, 11, 0, 278);                      // dcbt r11, r0
   }
  }
  if (hwords && body_dst) memcpy(body_dst, hot_buf_ptr, (size_t)hwords * 4u);
  if (cwords && cold_dst) memcpy(cold_dst, cold_buf_ptr, (size_t)cwords * 4u);
  return true;
 }
 void protect_code(int words) {
  for (int i=0;i<write_check_count;i++) {
   CodeWriteCheck &w=write_checks[i];
   UINT32 begin=source_begin&~(w.size-1);
   UINT32 end=(source_begin+words*2+w.size-1)&~(w.size-1);
   *w.compare |= end-begin;
  }
 }
 void commit_t_from_r0(int sr, bool from_cr0) {
  rotate(sr, 0, 0, 31, 31, true); // rlwimi sr,r0,0,31,31
  if (tcopy_arm) {
   move(T_COPY_REG, 0);
   t_state = T_COPY;
  } else if (!from_cr0) {
   t_state = T_UNKNOWN;
  }
  dirty(sr);
 }
 void set_t(int value, bool from_cr0 = false) {
  int sr = reg(G_SR);
  // T is the low bit of G_SR. From r0 (a 0/1 produced by compare_t or a shift)
  // one rlwimi replaces the clear-then-OR pair; setting T outright is a single
  // OR; only clearing needs the masked move.
  if (value < 0) {
   commit_t_from_r0(sr, from_cr0);
   return;
  }
  if (value) { emit(d(24, sr, sr, 1)); t_state = T_ONE; }   // ori sr,sr,1
  else { rotate(sr, sr, 0, 0, 30); t_state = T_ZERO; }      // clear T, keep the rest
  dirty(sr);
 }
 void compare_t(int bit, bool set) {
  mfocrf_cr0(0);
  int sr = reg(G_SR);
  if (tcopy_arm) {
   rotate(0, 0, bit + 1, 31, 31);
   if (!set) emit(d(26, 0, 0, 1));
   rotate(sr, 0, 0, 31, 31, true);
   move(T_COPY_REG, 0);
   t_state = T_COPY;
  } else {
   rotate(sr, 0, bit + 1, 31, 31, true);
   if (!set) emit(d(26, sr, sr, 1));
   t_state = T_CR0;
   t_cr0_bit = bit;
   t_cr0_set = set;
  }
  dirty(sr);
 }

 // Effective guest address -> r11. Special base -1 = constant, -2 = G_GBR.
 void address(int base, int index, int disp, UINT32 absolute) {
  if (base == -1) imm(11, absolute);
  else {
   int b = reg(base == -2 ? G_GBR : base);
   if (index >= 0) { int ix = reg(index); add(11, b, ix); }
   else addi(11, b, disp);
  }
 }
 // True when r4 really holds the registered RAM window base. The driver field
 // is refreshed wherever the window is set; an out-of-sync pair falls back to
 // the immediate form rather than trusting the register.
 bool ram_base_registered() const {
  return ram_window.base && sh3_ppc_state.ram_base == ram_window.base;
 }
 // rD = ram_window.base + off, where off is an offset inside the window.
 void ram_address(int rd, UINT32 off) {
  if (ram_base_registered() && off <= 32767) addi(rd, RAM_BASE_REG, (int)off);
  else imm(rd, (UINT32)(uintptr_t)ram_window.base + off);
 }
 // rD += ram_window.base: the direct path already holds a window-relative
 // offset in rD, so one register add replaces lis/ori plus an add.
 void ram_bias(int rd) {
  if (ram_base_registered()) add(rd, rd, RAM_BASE_REG);
  else { imm(0, (UINT32)(uintptr_t)ram_window.base); add(rd, rd, 0); }
 }
#if SALVIA_CV1K_STAMP_PROBE
 // r12 holds the host address this store is about to write -- in both the
 // RAM-window path (window base plus offset) and the generic map path (page
 // pointer plus page offset), and the aliases have already folded by the time
 // it does. Mark the 64-byte guest line it lands on: the dispatcher looks up
 // the same lines for the bytes a block was compiled from, so "clean" means no
 // store has written them since it last validated that block. The mask keeps
 // an address that is not in the registered window (a device page on the
 // generic path) inside the table, where it only makes the dispatcher compare
 // more often, never less. r0, r11 and r12 are all dead here: the effective
 // address is published and the pre/post update reloads the base it needs.
 void mark_store() {
  rotate(0, 12, 32 - STAMP_SHIFT, 32 - STAMP_INDEX_BITS, 31);  // r0 = line index
  imm(11, 1);
  emit(x(11, STAMP_BASE_REG, 0, 215));                         // stbx r11,r5,r0
 }
#endif
 bool memory(bool write, int size, int value, int base, int index, int disp,
             UINT32 absolute, bool ea, bool pre, bool post, unsigned service_opcode=0) {
  CatGuard catScope(*this, CAT_MEMADDR);
  const RamWindow &ram=ram_window;
  const unsigned device_opcode=service_opcode;
  bool constant_ram=ram.base && base==-1 &&
   ((absolute&AM)&~(ram.span-1))==ram.start;
  bool source_in_ram=ram.base &&
   ((block_pc&AM)&~(ram.span-1))==ram.start;
  bool direct=constant_ram || (ram.base && base!=-1);
  // A constant PC-relative operand needs no runtime address translation.
  // Keep real memory reads: literal data can change without changing code.
  if (constant_ram && ((absolute&(size-1)) ||
      (!write && size==4 && (absolute&AM)==ram.watch))) return false;
  // A load overwrites its destination. Its old value is needed only when
  // that same guest register supplies the address. Guard exits preserve an
  // uncached destination in architectural RAM; already dirty slots retain
  // their normal snapshots and flushes even when read is false.
  bool address_value=value==base || value==index || (base==-2 && value==G_GBR);
  int data = reg(value,write || address_value);
  const bool use_indexed = direct && ram_base_registered();
  if (constant_ram) {
   UINT32 off = ((absolute&AM)-ram.start)&ram.mask;
   if (use_indexed) imm(12, off);
   else ram_address(12, off);
  } else if (direct) {
   address(base,index,disp,absolute);
   if (size > 1) {
    rotate(0,11,3,size==2?28:27,31);
    cmpi(0,6,true); guard(1,false,device_opcode);
   } else {
    rotate(0,11,3,29,31); cmpi(0,7,true); guard(0,true,device_opcode);
   }
   rotate(0,11,32-ram.span_bits,ram.span_bits+3,31);
   cmpi(0,ram.start>>ram.span_bits,true);
   if (slow_mem_count >= MAX_INSNS * 2) { overflowed = true; return false; }
   SlowMemStub &sm = slow_mems[slow_mem_count++];
   sm.branch_to_stub = ptr_ref(branch(2, false));
   const unsigned extract_bits=(ram.backing_bits && ram.backing_bits<ram.span_bits)?ram.backing_bits:ram.span_bits;
   rotate(12,11,0,32-extract_bits,31);
   if(!write && size==4 && ram.watch!=0xffffffffu) {
    UINT32 watch_off=(ram.watch-ram.start)&((1u<<extract_bits)-1);
    if(watch_off<=0xffff) { cmpi(12,(int)watch_off,true); guard(2,false,service_opcode); }
    else { imm(0,watch_off); cmp(12,0); guard_watch(service_opcode); }
   }
   if (!use_indexed) ram_bias(12);
   sm.branch_back = cur_ref();
   sm.pc = pc; sm.cycles = cycles; sm.write = write; sm.delay_slot = in_delay_slot; sm.device_opcode = device_opcode;
  } else {
   address(base, index, disp, absolute);
   // All address arithmetic is explicitly reduced to 32 bits for Xenon.
   rotate(11, 11, 0, 0, 31);
   if (size > 1) { rotate(0, 11, 0, size == 2 ? 31 : 30, 31); cmpi(0, 0); guard(2, true, device_opcode); }
   rotate(0, 11, 16, 16, 31); // r0 = (r11 >> 16) & 0xffff
   cmpi(0, 0xe000, true);
   UINT32 *not_p4 = branch(0, true); // if r0 < 0xe000, P0..P3
   cmpi(0, 0xf000, true);
   guard(2, true, device_opcode); // if not DrvCacheRAM, guard trips
   UINT32 *is_cache_ram = jump();
   patch(not_p4);
   rotate(11, 11, 0, 3, 31); // SH3 physical address mask (AM) for P0..P3
   patch(is_cache_ram);
   rotate(0, 11, 18, 14, 29); // (address >> 16) * sizeof(pointer)
   load(12, write ? SO(write_map) : SO(read_map));
   emit(x(12, 12, 0, 23)); // lwzx map entry
   cmpi(12, SH3_MAXHANDLER, true);
   if (write) guard(0, false, device_opcode);
   else {
    UINT32 *mapped = branch(0, false);
    // CV1000 routes a busy RAM page through its idle-loop read handler.
    // The board can explicitly expose that RAM while keeping the watched
    // longword on its real handler. Explicitly registered device reads can
    // use the tagged service exit; other handlers still fall back normally.
    load(0, SO(mirror_handler)); cmp(12, 0); guard(2, true,device_opcode);
    rotate(0, 11, 0, 0, 15); load(12, SO(mirror_page)); cmp(0, 12); guard(2, true,device_opcode);
    if (size == 4) { load(12, SO(mirror_watch)); cmp(11, 12); guard_watch(service_opcode); }
    load(12, SO(read_mirror)); cmpi(12, SH3_MAXHANDLER, true); guard(0, false, device_opcode);
    patch(mapped);
   }
   rotate(11, 11, 0, 16, 31);
   add(12, 12, 11);
  }
  if (write && (source_in_ram || MemMapW[(block_pc&AM)>>SH3_SHIFT]!=NULL)) {
   UINT32 src=source_begin&~((UINT32)size-1);
   if (use_indexed) {
    UINT32 src_off=src-(UINT32)(uintptr_t)ram.base;
    if((INT32)src_off>=-32767 && (INT32)src_off<=32767) addi(0,12,-(int)src_off);
    else { imm(0,src_off); sub(0,12,0); }
   } else {
    imm(0,src); sub(0,12,0);
   }
   CodeWriteCheck &w=write_checks[write_check_count++];
   w.compare=out; w.size=size;
   cmpi(0,0,true); guard(0,false);
  }
  {
  CatGuard accessScope(*this, CAT_MEMACCESS);
#if !defined(_XBOX) || defined(SH3_PPC_DRC_TEST)
  if (ea) {
   if(!direct || constant_ram)address(base,index,disp,absolute);
   store(11, SO(ea));
  }
#endif
  if (write) {
   if (use_indexed) emit(x(data, RAM_BASE_REG, 12, size == 1 ? 215 : size == 2 ? 407 : 151));
   else emit(d(size == 1 ? 38 : size == 2 ? 44 : 36, data, 12, 0));
#if SALVIA_CV1K_STAMP_PROBE
   if (use_indexed) mark_store();
#endif
  }
  else {
   if (use_indexed) emit(x(data, RAM_BASE_REG, 12, size == 1 ? 87 : size == 2 ? 343 : 23));
   else if (size == 2) emit(d(42, data, 12, 0));
   else emit(d(size == 1 ? 34 : 32, data, 12, 0));
   if (size == 1) emit(x(data, data, 0, 954));
   dirty(data);
  }
  if (pre || (post && value != base)) {
   int b = reg(base); addi(b, b, pre ? -size : size); dirty(b);
  }
  }
  return true;
 }

 bool instruction(UINT16 op) {
  int n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
  int a, b, dst;
  unlock();
  // Transfers, with every alignment/MMIO/self-modification guard preceding
  // architectural changes (including predecrement, T and effective address).
  if ((op & 0xf000) == 0x1000) return memory(true,4,m,n,-1,lo*4,0,true,false,false);
  if ((op & 0xf000) == 0x5000) return memory(false,4,n,m,-1,lo*4,0,true,false,false);
  if ((op & 0xf000) == 0x9000) return memory(false,2,n,-1,-1,0,pc+4+(op&255)*2,true,false,false);
  if ((op & 0xf000) == 0xd000) return memory(false,4,n,-1,-1,0,((pc+4)&~3u)+(op&255)*4,true,false,false);
  if ((op & 0xf000) == 0x2000 && (lo <= 2 || (lo >= 4 && lo <= 6))) {
   int size = 1 << (lo & 3); bool pre = (lo & 4) != 0;
   return memory(true,size,m,n,-1,pre?-size:0,0,!pre,pre,false,op);
  }
  if ((op & 0xf000) == 0x6000 && (lo <= 2 || (lo >= 4 && lo <= 6))) {
   bool post = (lo & 4) != 0;
   return memory(false,1<<(lo&3),n,m,-1,0,0,!post,false,post,op);
  }
  if ((op & 0xf000) == 0 && ((lo >= 4 && lo <= 6) || (lo >= 12 && lo <= 14))) {
   bool wr = lo < 8;
   return memory(wr,1<<(lo&3),wr?m:n,wr?n:m,0,0,0,true,false,false);
  }
  if ((op & 0xff00) == 0x8000 || (op & 0xff00) == 0x8100 ||
      (op & 0xff00) == 0x8400 || (op & 0xff00) == 0x8500) {
   int size = (op & 0x100) ? 2 : 1;
   return memory(!(op&0x400),size,0,m,-1,lo*size,0,true,false,false);
  }
  if ((op & 0xf000) == 0xc000 && (n <= 2 || (n >= 4 && n <= 6))) {
   int size = 1 << (n & 3);
   return memory(!(n&4),size,0,-2,-1,(op&255)*size,0,true,false,false);
  }
  if ((op & 0xf0ff) == 0x4002 || (op & 0xf0ff) == 0x4012 || (op & 0xf0ff) == 0x4022 ||
      (op & 0xf0ff) == 0x4006 || (op & 0xf0ff) == 0x4016 || (op & 0xf0ff) == 0x4026) {
   int special=(op&0xf0)==0?G_MACH:(op&0xf0)==0x10?G_MACL:G_PR;
   bool wr=(op&15)==2;
   return memory(wr,4,special,n,-1,wr?-4:0,0,true,wr,!wr);
  }
  if ((op & 0xf0ff) == 0x4013 || (op & 0xf0ff) == 0x4017) {
   // STC.L GBR,@-Rn / LDC.L @Rn+,GBR. Reuse the checked memory
   // transfer, including EA and stack updates only after its guards.
   // These control transfers cost 2 / 3 guest cycles respectively.
   bool wr=(op&15)==3;
   if(!memory(wr,4,G_GBR,n,-1,wr?-4:0,0,true,wr,!wr))return false;
   cycles+=wr?1:2;
   return true;
  }
  if ((op & 0xf000) == 0xe000) { dst=reg(n,false); imm(dst,(INT32)(INT8)op); dirty(dst); return true; }
  if ((op & 0xf000) == 0x7000) { dst=reg(n); addi(dst,dst,(INT8)op); dirty(dst); return true; }
  if ((op & 0xff00) == 0xc700) {
   UINT32 ea = ((pc+4)&~3u)+(op&255)*4;
   dst=reg(0,false); imm(dst,ea); store(dst,SO(ea)); dirty(dst); return true;
  }
  if ((op & 0xff00) >= 0xc800 && (op & 0xff00) <= 0xcb00) {
   dst=reg(0);
   switch (n) {
    case 8: {
     UINT32 mask = op & 255u;
     int mb = 0, me = 0;
     if (!mask) { set_t(1); }
     else {
      if (mask8_contiguous(mask, mb, me)) rotate(0, dst, 0, mb, me);
      else { imm(0, mask); logic(0, dst, 0, 28); }
      cmpi(0, 0);
      compare_t(2, true);
     }
     break;
    }
    case 9: {
     UINT32 mask = op & 255u;
     int mb = 0, me = 0;
     if (!mask) imm(dst, 0);
     else if (mask8_contiguous(mask, mb, me)) rotate(dst, dst, 0, mb, me);
     else { imm(0, mask); logic(dst, dst, 0, 28); }
     dirty(dst);
     break;
    }
    case 10: emit(d(26,dst,dst,op&255)); dirty(dst); break;
    case 11: emit(d(24,dst,dst,op&255)); dirty(dst); cycles+=2; break;
   }
   return true;
  }
  if ((op & 0xff00) == 0x8800) { a=reg(0); cmpi(a,(INT8)op); compare_t(2,true); return true; }

  switch (op & 0xf00f) {
   case 0x6003: a=reg(m); dst=reg(n,false); move(dst,a); dirty(dst); return true;
   case 0x6007: a=reg(m); dst=reg(n,false); logic(dst,a,a,124); dirty(dst); return true; // nor
   case 0x600a: { // NEGC Rm, Rn: Rn = -Rm - T, T = (Rm != 0) | T
    a=reg(m); dst=reg(n,false); int sr=reg(G_SR);
    rotate(11,sr,0,31,31);
    cmpi(a,0);
    mfocrf_cr0(0);
    rotate(0,0,3,31,31);
    emit(d(26,0,0,1));
    logic(0,0,11,444);
    emit(x(12,a,0,104));
    sub(dst,12,11);
    dirty(dst);
    commit_t_from_r0(sr, false);
    return true;
   }
   case 0x600b: a=reg(m); dst=reg(n,false); emit(x(dst,a,0,104)); dirty(dst); return true;
   case 0x600c: case 0x600d: case 0x600e: case 0x600f:
    a=reg(m); dst=reg(n,false);
    if (lo<14) rotate(dst,a,0,lo==12?24:16,31);
    else emit(x(a,dst,0,lo==14?954:922));
    dirty(dst); return true;
   case 0x6008: // SWAP.B preserves the upper half
    a=reg(m); dst=reg(n,false); rotate(0,a,24,24,31);
    move(dst,a); rotate(dst,a,8,16,23,true); rotate(dst,0,0,24,31,true);
    dirty(dst); return true;
   case 0x6009: a=reg(m); dst=reg(n,false); rotate(dst,a,16,0,31); dirty(dst); return true;
   case 0x3004: { // DIV1: use word comparisons, never Xenon's 64-bit CA flag.
    a=reg(n); b=reg(m); int sr=reg(G_SR);
#ifdef _XBOX
    // Branchless, mfcr-free DIV1 using Xenon's 64-bit GPR bit 32 as carry/!borrow.
    rotate(11,a,1,31,31); rotate(12,sr,24,31,31); logic(11,11,12,316);
    emit(d(26,11,11,1)); // r11 = new_q ^ old_q ^ 1
    rotate(0,sr,0,31,31); rotate(a,a,1,0,30); logic(a,a,0,444); // Rn = (Rn << 1) | T
    rotate(0,sr,23,31,31); // r0 = M
    logic(12,12,0,316); emit(d(26,12,12,1)); // r12 = sub_flag (1 if old_q == M, 0 if !=)
    emit(x(0,12,0,104)); // neg r0, r12 (inv_mask: -1 for SUB, 0 for ADD)
    logic(0,b,0,316); rotate(0,0,0,0,31); // r0 = (u32)(Rm ^ inv_mask)
    add(0,0,12); add(a,a,0); // 64-bit sum; bit 32 is !borrow (SUB) or carry (ADD)
    emit((30u<<26)|((UINT32)a<<21)|(0u<<16)|(0u<<11)|(63u<<5)|(1u<<1)); // rldicl r0, a, 32, 63
    logic(11,11,0,316); // Q_final = new_q ^ old_q ^ 1 ^ bit32
    rotate(0,sr,23,31,31); logic(0,0,11,316); emit(d(26,0,0,1)); // T_final = (Q_final == M)
    rotate(sr,11,8,23,23,true);
    dirty(a);
    commit_t_from_r0(sr, false);
    return true;
#else
    rotate(12,sr,24,31,31); rotate(0,sr,23,31,31); logic(12,12,0,316);
    cmpi(12,0); // old Q xor M selects addition vs subtraction
    rotate(11,a,1,31,31); // previous sign of Rn
    rotate(0,sr,0,31,31); rotate(a,a,1,0,30); logic(a,a,0,444);
    move(0,a); // shifted value, before the add/sub (also handles n == m)
    UINT32 *do_add=branch(2,false);
    sub(a,a,b); cmp(a,0,true); mfocrf_cr0(0); rotate(0,0,2,31,31); // borrow
    UINT32 *done=jump(); patch(do_add);
    add(a,a,b); cmp(a,0,true); mfocrf_cr0(0); rotate(0,0,1,31,31); // carry
    patch(done);
    logic(11,11,0,316); // sign xor carry/borrow
    rotate(0,sr,23,31,31); logic(0,0,11,316); rotate(sr,0,8,23,23,true); // Q
    emit(d(26,11,0,1));
    dirty(a);
    commit_t_from_r0(sr, false); // T = Q == M
    return true;
#endif
   }
   case 0x2007: { // DIV0S
    a=reg(n); b=reg(m); int sr=reg(G_SR);
    rotate(11,a,1,31,31); rotate(12,b,1,31,31);
    rotate(sr,11,8,23,23,true); rotate(sr,12,9,22,22,true);
    logic(0,11,12,316);
    commit_t_from_r0(sr, false);
    return true;
   }
   case 0x300a: case 0x300e: { // SUBC / ADDC: explicit 32-bit borrow/carry
    if(lo==10 && n==m) {
     // Rn-Rn-T = -T; the outgoing borrow equals the incoming T. Preserve
     // SR and avoid reading the overwritten Rn, even in a dirty slot.
     int sr=reg(G_SR); dst=reg(n,false);
     rotate(0,sr,0,31,31); emit(x(dst,0,0,104)); dirty(dst);
     return true;
    }
    a=reg(n); b=reg(m); int sr=reg(G_SR);
    rotate(11,sr,0,31,31); move(12,a); // incoming T and original Rn
    if(lo==14)add(a,a,b);else sub(a,a,b);
    // cmplw compares only the low word, including when Xenon's add/sub
    // leaves a nonzero upper half. Do not use its 64-bit XER CA flag.
    cmp(a,12,true); mfocrf_cr0(0);
    rotate(0,0,lo==14?1:2,31,31); // first carry (LT) / borrow (GT)
    move(12,a); // intermediate word, before applying incoming T
    if(lo==14)add(a,a,11);else sub(a,a,11);
    cmp(a,12,true); mfocrf_cr0(11);
    rotate(11,11,lo==14?1:2,31,31);
    logic(0,0,11,444);
    dirty(a);
    commit_t_from_r0(sr, false);
    return true;
   }
   case 0x300c: case 0x3008:
    a=reg(n); b=reg(m); if (lo==12) add(a,a,b); else sub(a,a,b); dirty(a); return true;
   case 0x2009: case 0x200a: case 0x200b:
    a=reg(n); b=reg(m); logic(a,a,b,lo==9?28:lo==10?316:444); dirty(a); return true;
   case 0x2008:
    // On 64-bit Xenon (MSR.SF=1), `and.` tests all 64 bits and breaks whenever
    // cached slot registers carry sign-extended/carry-polluted upper 32 bits.
    // Use `and` + strictly 32-bit `cmpwi`.
    a=reg(n); b=reg(m); logic(0,a,b,28); cmpi(0,0); compare_t(2,true); return true;
   case 0x200c: { // CMP/STR Rm, Rn: T = (any byte of Rn ^ Rm == 0)
    a=reg(n); b=reg(m);
    emit(x(a,0,b,316)); // xor r0, a, b (r0 = a ^ b)
    imm(12,0x01010101);
    sub(11,0,12); // subf r11, r12, r0: r11 = r0 - 0x01010101
    emit(x(11,11,0,60)); // andc r11, r11, r0: r11 = r11 & ~r0
    imm(12,0x80808080);
    logic(12,11,12,28); // and r12, r11, r12 (no Rc=1)
    cmpi(12,0); // strictly 32-bit compare for 64-bit Xenon (MSR.SF=1)
    compare_t(2,false); // T = (CR0_EQ == 0)
    return true;
   }
   case 0x3000: case 0x3002: case 0x3003: case 0x3006: case 0x3007:
    a=reg(n); b=reg(m); cmp(a,b,lo==2||lo==6);
    compare_t(lo==0?2:lo==2||lo==3?0:1,lo!=2&&lo!=3); return true;
   case 0x200d:
    a=reg(n); b=reg(m); rotate(0,b,16,0,15); rotate(a,a,16,16,31); logic(a,a,0,444); dirty(a); return true;
   case 0x3005: case 0x300d: { // DMULU.L / DMULS.L, exact 32x32 -> 64
    a=reg(n); b=reg(m);
    int low=reg(G_MACL,false), high=reg(G_MACH,false);
    // Word multiply instructions select the low 32 operand bits on Xenon;
    // no 64-bit carry flag or sign extension of cached GPRs is assumed.
    emit(x(high,a,b,lo==13?75:11)); // mulhw / mulhwu
    emit(x(low,a,b,235)); // mullw
    dirty(high); dirty(low); cycles++; // one extra cycle, plus base cycle
    return true;
   }
   case 0x0007: case 0x200e: case 0x200f:
    a=reg(n); b=reg(m); dst=reg(G_MACL,false);
    if (lo==7) { emit(x(dst,a,b,235)); cycles++; }
    else {
     if (lo==14) { rotate(11,a,0,16,31); rotate(12,b,0,16,31); }
     else { emit(x(a,11,0,922)); emit(x(b,12,0,922)); }
     emit(x(dst,11,12,235));
    }
    dirty(dst); return true;
   case 0x400c: case 0x400d: // SHAD / SHLD
    a=reg(n); b=reg(m); cmpi(b,0); {
     UINT32 *right=branch(0,true);
     rotate(0,b,0,27,31); emit(x(a,a,0,24));
     UINT32 *done=jump(); patch(right);
     // The SH3's negative multiples of 32 mean shift by 32, not by zero.
     logic(0,b,b,124); rotate(0,0,0,27,31);
     imm(12,1); add(0,0,12); // addi cannot use r0 as a source
     emit(x(a,a,0,lo==12?792:536)); patch(done);
    } dirty(a); return true;
  }
  switch (op & 0xf0ff) {
   case 0x0029:
    dst=reg(n,false);
    if (t_state == T_ZERO) imm(dst, 0);
    else if (t_state == T_ONE) imm(dst, 1);
    else if (t_state == T_COPY) move(dst, T_COPY_REG);
    else { a=reg(G_SR); rotate(dst,a,0,31,31); }
    dirty(dst); return true;
   case 0x000a: case 0x001a: case 0x002a:
    a=reg((op&0xf0)==0?G_MACH:(op&0xf0)==0x10?G_MACL:G_PR); dst=reg(n,false); move(dst,a); dirty(dst); return true;
   case 0x400a: case 0x401a: case 0x402a:
    a=reg(n); dst=reg((op&0xf0)==0?G_MACH:(op&0xf0)==0x10?G_MACL:G_PR,false); move(dst,a); dirty(dst); return true;
   case 0x0002: // STC G_SR,Rn
    a=reg(G_SR); dst=reg(n,false); move(dst,a); dirty(dst); return true;
   case 0x0012: // STC G_GBR,Rn
    a=reg(G_GBR); dst=reg(n,false); move(dst,a); dirty(dst); return true;
   case 0x401e: a=reg(n); dst=reg(G_GBR,false); move(dst,a); dirty(dst); return true;
   case 0x4010: {
    a=reg(n); addi(a,a,-1); dirty(a);
    // cntlzw is 32 only for zero. Copy its bit 5 into SR.T.
    emit(x(a,0,0,26));
    int sr=reg(G_SR);
    if (tcopy_arm) {
     rotate(0,0,27,31,31);
     commit_t_from_r0(sr, false);
    } else {
     rotate(sr,0,27,31,31,true); dirty(sr);
     cmpi(a,0);
     t_state = T_CR0; t_cr0_bit = 2; t_cr0_set = true;
    }
    return true;
   }
   case 0x4011: {
    a=reg(n); int sr=reg(G_SR);
    // CMP/PZ is the complement of the sign bit (signed a >= 0 -> !CR0.LT).
    if (tcopy_arm) {
     rotate(0,a,1,31,31); emit(d(26,0,0,1));
     commit_t_from_r0(sr, false);
    } else {
     rotate(sr,a,1,31,31,true); emit(d(26,sr,sr,1)); dirty(sr);
     cmpi(a,0);
     t_state = T_CR0; t_cr0_bit = 0; t_cr0_set = false;
    }
    return true;
   }
   case 0x4015:
    a=reg(n); cmpi(a,0); compare_t(1,true); return true;
   case 0x4008: case 0x4018: case 0x4028: case 0x4009: case 0x4019: case 0x4029:
    a=reg(n); { int count=(op&0xf0)==0?2:(op&0xf0)==0x10?8:16;
     if (lo==8) rotate(a,a,count,0,31-count); else rotate(a,a,32-count,count,31);
    } dirty(a); return true;
   case 0x4024: case 0x4025: { // ROTCL / ROTCR
    a=reg(n); int sr=reg(G_SR);
    if(lo==4) {
     rotate(0,a,1,31,31); rotate(11,sr,0,31,31);
     rotate(a,a,1,0,30); logic(a,a,11,444);
    } else {
     rotate(0,a,0,31,31); rotate(11,sr,31,0,0);
     rotate(a,a,31,1,31); logic(a,a,11,444);
    }
    dirty(a);
    commit_t_from_r0(sr, false);
    return true;
   }
   case 0x4000: case 0x4020: case 0x4001: case 0x4021: case 0x4004: case 0x4005:
    a=reg(n); rotate(0,a,(lo==0||lo==4)?1:0,31,31); set_t(-1);
    if ((op&255)==0x21) emit(x(a,a,1,824)); // srawi
    else if (lo==0) rotate(a,a,1,0,30);
    else if (lo==1) rotate(a,a,31,1,31);
    else rotate(a,a,lo==4?1:31,0,31);
    dirty(a); return true;
  }
  switch (op) {
   case 0x0009: return true;
   case 0x0019: a=reg(G_SR); imm(0,~(UINT32)(M|Q|T)); logic(a,a,0,28); dirty(a); t_state=T_ZERO; return true;
   case 0x0008: set_t(0); return true;
   case 0x0018: set_t(1); return true;
   case 0x0028: a=reg(G_MACH,false); imm(a,0); dirty(a); b=reg(G_MACL,false); imm(b,0); dirty(b); return true;
  }
  return false;
 }

 bool delay_instruction(int op) {
  if (op < 0) return false;
  // PC-relative operands use the branch target while in a delay slot.
  // DT also peeks at the next opcode for the interpreter's idle shortcut.
  // Keep both on the existing path until their distinct semantics are
  // explicitly implemented here. Control/system ops are not in instruction().
  if ((op&0xf000)==0x9000 || (op&0xf000)==0xd000 ||
      (op&0xff00)==0xc700 || (op&0xf0ff)==0x4010) return false;
  pc += 2;
  in_delay_slot = true;
  tcopy_arm = false;
  bool ok = instruction((UINT16)op);
  in_delay_slot = false;
  pc -= 2;
  if (ok) cycles++;
  return ok;
 }

 void finish_delay(bool loop, bool pc_in_r7=false, bool is_rts=false) {
  CatGuard catScope(*this, cat == CAT_EXIT ? CAT_EXIT : CAT_COMPLETE);
  if (!loop) {
   // A completed slot leaves PC at the target and PPC at that same value.
   // r7 passes PC into emit_tail() without an SO(pc) store-reload LHS.
   if (!pc_in_r7) load(7,SO(pc));
   move(0,7);
   imm(12,cycles);
   imm(RET_REG,1);
   tail_jump(false, is_rts);
   return;
  }
  charge(cycles);
  cmpi(ICOUNT_REG,cycles);
  UINT32 *done=branch(0,true);
  emit(0x48000000 | ((UINT32)((char*)start-(char*)out)&0x03fffffc));
  patch(done);
  // A completed slot leaves PC at the target, and PPC at that same value.
  load(0,SO(pc)); store(0,SO(ppc));
  imm(RET_REG,1); emit(0x4e800020);
 }

 bool control(UINT16 op, int slot) {
  int n=(op>>8)&15;
  if ((op&0xff00)==0x8900 || (op&0xff00)==0x8b00 ||
      (op&0xff00)==0x8d00 || (op&0xff00)==0x8f00) {
   unlock();
   bool delayed=(op&0x400)!=0, on_t=(op&0x200)==0;
   UINT32 target=pc+4+(INT8)op*2;
   bool slot_loop_ok = (slot == 0x0009) ||
       (slot >= 0 && !op_may_guard((UINT16)slot) &&
        (delay_slot_eligible((UINT16)slot) || (slot & 0xf00f) == 0x3006 ||
         (slot & 0xf00f) == 0x3000 || (slot & 0xf0ff) == 0x4015 || (slot & 0xf0ff) == 0x4011));
   bool loop = target == block_pc && (!delayed || slot_loop_ok);
   bool is_known = (t_state == T_ZERO || t_state == T_ONE);
   bool will_take = is_known && ((t_state == T_ONE) == on_t);
   if (is_known && !will_take) {
    if (!delayed && target != block_pc) {
     cycles++;
     return true;
    }
    if (delayed && target != block_pc) {
     cycles++;
     fuse_active = true; fuse_left = SALVIA_CV1K_FUSE_CAP;
     return true;
    }
    folded_slot = loop && delayed && slot == 0x0009;
    finish(pc + (folded_slot ? 4 : 2), cycles + (folded_slot ? 2 : 1), 1);
    ended = true;
    return true;
   }
   if (is_known && will_take) {
    if (!delayed && target != block_pc) {
     emit_direct_chain(target, pc + 2, cycles + 3, true);
     ended = true;
     return true;
    }
    if (delayed && target != block_pc) {
     const bool slot_guard = (slot >= 0) && op_may_guard((UINT16)slot);
     if (slot_guard) { constant(SO(pc),target); constant(SO(ea),target); }
     cycles += 2;
     tcopy_arm = false; t_state = on_t ? T_ONE : T_ZERO;
     folded_slot = delay_instruction(slot);
     if (folded_slot) {
      if (slot_guard) emit_direct_chain(target, target, cycles, false);
      else emit_direct_chain(target, target, cycles, true);
     } else {
      if (!slot_guard) { constant(SO(pc),target); constant(SO(ea),target); }
      constant(SO(delay),pc+2); finish(pc+2,cycles,1,false,true);
     }
     ended = true;
     return true;
    }
   }
   UINT32 *taken = (is_known && will_take) ? (loop ? NULL : jump()) : emit_t_branch_dynamic(on_t);
   if (!delayed && target!=block_pc) {
    // Continue the not-taken path in this block. Only the taken edge needs
    // a register snapshot and an exit; no dispatcher round trip is needed
    // for the common fallthrough case. Both paths keep their exact costs.
    BlockExit &e=exits[exit_count++];
    e.branches[0]=ptr_ref(taken); e.count=1; e.pc=pc+2; e.target=target;
    e.cycles=cycles+3; e.delay_slot=false; e.conditional=true; e.service_opcode=0;
    cycles++;
    tcopy_arm = false; t_state = on_t ? T_ZERO : T_ONE;
    return true;
   }
   if (delayed && target!=block_pc) {
    // A delayed conditional whose condition is false is a no-op: BFS/BTS only
    // touch the pending slot and PC inside their taken branch, so the
    // interpreter runs straight on at pc+2 with m_delay still zero. Continue
    // that fall-through -- the delay instruction and everything after it -- in
    // this block, exactly as the non-delayed case above does, and keep the
    // taken edge out of line so the fall-through pays nothing for it beyond the
    // jump that skips it. The taken edge costs one cycle more than the
    // fall-through's single EAT; the out-of-line path still folds the delay
    // instruction natively when the emitter can compile it (finish_delay adds
    // that instruction's own cycle), and otherwise leaves the slot pending for
    // the interpreter exactly as before.
    UINT32 *not_taken=jump();
    patch(taken);
    {
     const int branch_cycles=cycles;
     cycles=branch_cycles+2;
     tcopy_arm = false; t_state = on_t ? T_ONE : T_ZERO;
     const bool slot_guard = (slot >= 0) && op_may_guard((UINT16)slot);
     if (slot_guard) { constant(SO(pc),target); constant(SO(ea),target); }
     if (delay_instruction(slot)) {
      if (slot_guard) emit_direct_chain(target, target, cycles, false);
      else emit_direct_chain(target, target, cycles, true);
     } else {
      if (!slot_guard) { constant(SO(pc),target); constant(SO(ea),target); }
      constant(SO(delay),pc+2); finish(pc+2,cycles,1,false,true);
     }
     if(cycles>max_taken) max_taken=cycles;
     cycles=branch_cycles+1;
    }
    patch(not_taken);
    tcopy_arm = false; t_state = on_t ? T_ZERO : T_ONE;
    // Continue for at most SALVIA_CV1K_FUSE_CAP more instructions, starting
    // with the delay instruction itself.
    fuse_active=true; fuse_left=SALVIA_CV1K_FUSE_CAP;
    return true;
   }
   folded_slot=loop && delayed && slot==0x0009;
   if (!(is_known && will_take && loop))
    finish(pc+(folded_slot?4:2),cycles+(folded_slot?2:1),1);
   if (taken) patch(taken);
   if(loop) {
    // The original opcode bytes were checked on entry. No native store may
    // touch this block's code bytes, and devices/timers run outside it.
    // Stay in generated code for short loops instead of redispatching every
    // few SH3 instructions. A NOP delay slot can be folded without changing
    // the interpreter's PC-relative or interrupt semantics.
    tcopy_arm = false; t_state = on_t ? T_ONE : T_ZERO;
    if (delayed && slot != 0x0009) folded_slot = delay_instruction(slot);
    int cost=cycles+(delayed && slot != 0x0009 ? 2 : 3);
    CatGuard catScope(*this, CAT_COMPLETE);
    constant(SO(ea),target); charge(cost);
    cmpi(ICOUNT_REG,cost);
    UINT32 *done=branch(0,true);
    emit(0x48000000 | ((UINT32)((char*)start-(char*)out)&0x03fffffc));
    patch(done);
    constant(SO(pc),target);
    constant(SO(ppc),delayed?target:pc+2);
    imm(RET_REG,1); emit(0x4e800020);
    cycles=cost;
   } else {
    constant(SO(pc),target); constant(SO(ea),target);
    cycles+=delayed?2:3;
    tcopy_arm = false; t_state = on_t ? T_ONE : T_ZERO;
    folded_slot=delayed && delay_instruction(slot);
    if (folded_slot) finish_delay(target==block_pc);
    else {
     if (delayed) constant(SO(delay),pc+2);
     finish(pc+2,cycles,1,false);
    }
   }
   ended=true; return true;
  }
  bool relative=(op&0xf000)==0xa000||(op&0xf000)==0xb000;
  bool regrel=(op&0xf0ff)==0x0023||(op&0xf0ff)==0x0003;
  bool regabs=(op&0xf0ff)==0x402b||(op&0xf0ff)==0x400b;
  if (relative || regrel || regabs || op==0x000b) {
   // Preserve the interpreter's BRA/NOP idle-loop cycle shortcut.
   if ((op&0xffff)==0xaffe) return false;
   unlock();
   bool call=(op&0xf000)==0xb000||(op&0xf0ff)==0x0003||(op&0xf0ff)==0x400b;
   if (relative) {
    INT32 disp=(INT32)(op&0xfff); if(disp&0x800)disp-=0x1000;
    UINT32 target = pc+4+disp*2;
    const bool slot_guard = (slot >= 0) && op_may_guard((UINT16)slot);
    if (slot_guard) { constant(SO(pc),target); constant(SO(ea),target); }
    if (call) { int pr=reg(G_PR,false); imm(pr,pc+4); dirty(pr); emit_ras_push(pc+4); }
    cycles += 2;
    folded_slot = delay_instruction(slot);
    if (folded_slot) emit_direct_chain(target, target, cycles, !slot_guard);
    else {
     if (!slot_guard) { constant(SO(pc),target); constant(SO(ea),target); }
     constant(SO(delay),pc+2); finish(pc+2,cycles,1,false,true);
    }
    ended=true; return true;
   }
   if (op==0x000b) { int pr=reg(G_PR); move(7,pr); }
   else { int a=reg(n); if(regrel) { imm(7,pc+4); add(7,7,a); } else move(7,a); }
   store(7,SO(pc)); if(!regrel)store(7,SO(ea));
   if(call) { int pr=reg(G_PR,false); imm(pr,pc+4); dirty(pr); emit_ras_push(pc+4); }
   cycles+=((op&0xf0ff)==0x402b)?1:2;
   folded_slot=delay_instruction(slot);
   if (folded_slot) {
    if (op == 0x000b || !emit_indirect_pic(cycles))
     finish_delay(false, true, op==0x000b);
   }
   else { constant(SO(delay),pc+2); finish(pc+2,cycles,1,false,true); }
   ended=true; return true;
  }
  return false;
 }
};

static bool allocate()
{
 if (failed) return false;
 if (blocks) return true;
 blocks=(Block*)drc_alloc_zero((size_t)TABLE_SIZE*sizeof(Block));
 lookup=(Lookup*)drc_alloc_zero((size_t)CACHE_SETS*sizeof(Lookup));
 slot_sector=(UINT8*)malloc(TABLE_SIZE);
 if(slot_sector)memset(slot_sector,0xFF,TABLE_SIZE); // no slot has code yet
 slot_stores=(UINT8*)calloc(TABLE_SIZE,1);
#if SALVIA_FBNEO_DIAGNOSTICS
 slot_aot_state=(UINT8*)calloc(TABLE_SIZE,1);
 slot_gen=(UINT32*)drc_alloc_zero((size_t)TABLE_SIZE*sizeof(UINT32));
#endif
#if SALVIA_CV1K_SHADOW
 shadow=(Shadow*)drc_alloc_zero((size_t)CACHE_SETS*sizeof(Shadow));
#endif
#if SALVIA_CV1K_STAMP_PROBE
 code_stamp=(UINT8*)drc_alloc_zero(STAMP_LINES);
#endif
 link_sites=(LinkSite*)drc_alloc_zero((size_t)MAX_LINK_SITES*sizeof(LinkSite));
#if SALVIA_CV1K_INDIRECT_PIC
 pic_sites=(PicSite*)drc_alloc_zero((size_t)MAX_PIC_SITES*sizeof(PicSite));
 pic_target_nodes=(PicTargetNode*)drc_alloc_zero((size_t)MAX_PIC_TARGET_NODES*sizeof(PicTargetNode));
#endif
#ifdef _XBOX
 code=xbox_code;
#else
 code=(UINT32*)mmap(NULL,CACHE_BYTES,PROT_READ|PROT_WRITE|PROT_EXEC,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 if(code==MAP_FAILED)code=NULL;
#endif
 if(!blocks || !lookup || !slot_sector || !slot_stores || !code || !link_sites
#if SALVIA_CV1K_INDIRECT_PIC
    || !pic_sites || !pic_target_nodes
#endif
#if SALVIA_FBNEO_DIAGNOSTICS
    || !slot_aot_state || !slot_gen
#endif
#if SALVIA_CV1K_SHADOW
    || !shadow
#endif
#if SALVIA_CV1K_STAMP_PROBE
    || !code_stamp
#endif
    ) {
  drc_free(blocks); blocks=NULL; drc_free(lookup); lookup=NULL;
  free(slot_sector); slot_sector=NULL;
  free(slot_stores); slot_stores=NULL;
#if SALVIA_FBNEO_DIAGNOSTICS
  free(slot_aot_state); slot_aot_state=NULL;
  drc_free(slot_gen); slot_gen=NULL;
#endif
#if SALVIA_CV1K_SHADOW
  drc_free(shadow); shadow=NULL;
#endif
#if SALVIA_CV1K_STAMP_PROBE
  drc_free(code_stamp); code_stamp=NULL;
#endif
  drc_free(link_sites); link_sites=NULL; link_site_count=0;
#if SALVIA_CV1K_INDIRECT_PIC
  drc_free(pic_sites); pic_sites=NULL; pic_site_count=0;
  drc_free(pic_target_nodes); pic_target_nodes=NULL; pic_target_node_count=0;
#endif
#ifndef _XBOX
  if(code)munmap(code,CACHE_BYTES);
#endif
  code=NULL; failed=true; return false;
 }
 link_site_count = 0;
 memset(link_target_head, 0, sizeof(link_target_head));
#if SALVIA_CV1K_INDIRECT_PIC
 pic_site_count = 0;
 pic_target_node_count = 0;
 memset(pic_target_head, 0, sizeof(pic_target_head));
#endif
 ras_clear();
#if SALVIA_CV1K_DYN_IC
 dyn_ic_reset();
#endif
 emit_trampoline();
 sh3_ppc_state.read_map=MemMapR;
 sh3_ppc_state.write_map=MemMapW;
#if SALVIA_CV1K_STAMP_PROBE
 sh3_ppc_state.code_stamp=code_stamp;
#endif
 return true;
}

#if SALVIA_CV1K_STAMP_PROBE
// Every interpreted write that reaches RAM passes through WB/WW/WL, so this is
// the only hook those three need; it also covers the DMAC, which writes through
// them, and the cheat path, which routes to WB. The index is the window offset
// of the write, computed exactly as the generated stores compute it, so both
// paths set the same byte for the same guest line. An address outside the
// window folds onto some line inside the table, which only costs the dispatcher
// a comparison it did not have to make.
static void stamp_mark(UINT32 addr)
{
 if(code_stamp) code_stamp[((((addr&AM)-ram_window.start)&ram_window.mask)>>STAMP_SHIFT)&((UINT32)STAMP_LINES-1)]=1;
}
#endif

// Drop every block-table slot whose code lived in this sector. The slot keeps
// its lookup tag until the next compile rewrites that record; a cleared record
// is simply an entry the dispatcher has to compile again, which is what a
// reused sector needs. The pass is over the slot map, not over the records, so
// it is a 128 KiB scan rather than an 11 MiB one.
static void arena_reuse_sector(unsigned sector)
{
 if(!slot_sector || !blocks || !lookup) return;
 ras_clear();
#if SALVIA_CV1K_DYN_IC
 dyn_ic_invalidate_sector((UINT8)sector);
#endif
 if (link_sites) {
  for (unsigned i = 1; i <= link_site_count; ++i) {
   if (!link_sites[i].site) continue;
   if (link_sites[i].src_sector == (UINT8)sector) {
    link_sites[i].site = NULL; link_sites[i].dst_sector = 0xFF;
   } else if (link_sites[i].dst_sector == (UINT8)sector) {
    link_site_revert(link_sites[i]);
   }
  }
 }
#if SALVIA_CV1K_INDIRECT_PIC
 if (pic_sites) {
  for (unsigned i = 1; i <= pic_site_count; ++i) {
   PicSite &ps = pic_sites[i];
   if (!ps.way_check[0]) continue;
   if (ps.src_sector == (UINT8)sector) {
    ps.way_check[0] = NULL;
    for (int w = 0; w < PIC_WAYS; ++w) ps.way_dst_sector[w] = 0xFF;
   } else {
    for (int w = 0; w < PIC_WAYS; ++w) {
     if (ps.way_dst_sector[w] == (UINT8)sector)
      pic_site_clear_way(ps, w);
    }
   }
  }
 }
#endif
 // Handing this sector out again is the only way generated code is freed, so
 // every shadow record that named code in it stops answering from here.
#if SALVIA_CV1K_SHADOW
 if(sector < (unsigned)SECTOR_COUNT) ++sector_epoch[sector];
 if(shadow) {
  for(unsigned i=0;i<CACHE_SETS;++i)
   if(shadow[i].sector==sector) shadow[i].entry=0;
 }
#endif
 unsigned cleared=0;
 for(unsigned i=0;i<TABLE_SIZE;i++) {
  // Only the low five bits are the sector; the top three carry the block-end
  // reason recorded by arena_note_slot().
  if((slot_sector[i]&0x1Fu)!=(UINT8)sector) continue;
#if SALVIA_FBNEO_DIAGNOSTICS
		if(slot_aot_state) {
			if (slot_aot_state[i] == 1) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_0c_replaced_cold;
			} else if (slot_aot_state[i] == 3) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_ac_replaced_cold;
			}
			slot_aot_state[i] = 0;
		}
		if(slot_gen) ++slot_gen[i];
#endif
  slot_sector[i]=0xFF;
  if(slot_stores) slot_stores[i]=0;
  lookup[i/WAYS].tag[i%WAYS]=0;
  memset(&blocks[i],0,sizeof(Block));
  ++cleared;
 }
 if(cleared) {
  ++sh3_drc_work.arena_evictions;
  sh3_drc_work.arena_evicted_slots+=cleared;
 }
}

// Called by the dispatcher for the table slot it just filled.
static void arena_note_slot(unsigned slot,const Block &block)
{
	if(!slot_sector || slot>=TABLE_SIZE) return;
#if SALVIA_FBNEO_DIAGNOSTICS
	if(slot_gen) {
		++slot_gen[slot];
	}
	if(slot_aot_state) {
		if(!block.entry) {
			if(slot_aot_state[slot]==1) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_0c_replaced_cold;
			} else if(slot_aot_state[slot]==3) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_ac_replaced_cold;
			}
			slot_aot_state[slot]=0;
			return;
		}
		if(s_in_aot_precompile) {
			if(slot_aot_state[slot]==1) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_0c_replaced_cold;
			} else if(slot_aot_state[slot]==3) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_ac_replaced_cold;
			}
			slot_aot_state[slot]=(block.pc < 0x20000000u) ? 1 : 3;
		} else {
			if(slot_aot_state[slot]==1) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_0c_replaced_cold;
			} else if(slot_aot_state[slot]==3) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_ac_replaced_cold;
			}
			slot_aot_state[slot]=5;
			++sh3_aot_profile.total_jit_compiled;
		}
	}
#endif
	if(!block.entry) return;
	slot_sector[slot]=(UINT8)((((UINT32*)block.entry-code)/SECTOR_WORDS) | (sh3_block_end_reason<<5));
	if(slot_stores) slot_stores[slot]=(UINT8)(sh3_block_stores>255?255:sh3_block_stores);
}

static inline unsigned sector_end_of(unsigned sector)
{
 unsigned base = sector * (unsigned)SECTOR_WORDS;
 unsigned lim = base + (unsigned)SECTOR_WORDS;
 return (lim < (unsigned)CACHE_WORDS) ? lim : (unsigned)CACHE_WORDS;
}

static inline void arena_open_window(unsigned sector, unsigned start_word)
{
 unsigned send = sector_end_of(sector);
 unsigned wend = start_word + (unsigned)WIN_WORDS;
 if (wend > send) wend = send;
 cur_sector = sector;
 win_start = start_word;
 win_hot = start_word;
 win_end = wend;
 win_cold = wend;
}

static inline void arena_reset_state()
{
 unsigned base = code ? (unsigned)TRAMPOLINE_WORDS : 0u;
 used = base;
 arena_open_window(0, base);
 last_hot_ptr = last_cold_ptr = NULL;
 last_hot_words = last_cold_words = 0;
}

static bool arena_alloc_block(unsigned hot_words, unsigned cold_words,
                              unsigned &hot_off, unsigned &cold_off)
{
 unsigned hot_aligned = (hot_words + 3u) & ~3u; // 16-byte hot block alignment
 unsigned need = hot_aligned + cold_words;
 if (win_cold >= win_hot && need <= (win_cold - win_hot)) {
  hot_off = win_hot;
  cold_off = win_cold - cold_words;
  win_hot += hot_aligned;
  win_cold = cold_off;
  used = win_hot;
  return true;
 }
 unsigned send = sector_end_of(cur_sector);
 if (win_end + need <= send) {
  arena_open_window(cur_sector, win_end);
  hot_off = win_hot;
  cold_off = win_cold - cold_words;
  win_hot += hot_aligned;
  win_cold = cold_off;
  used = win_hot;
  return true;
 }
 unsigned next_sector = (cur_sector + 1u) % (unsigned)SECTOR_COUNT;
 arena_reuse_sector(next_sector);
 unsigned next_start = (next_sector == 0) ? (unsigned)TRAMPOLINE_WORDS : (next_sector * (unsigned)SECTOR_WORDS);
 arena_open_window(next_sector, next_start);
 if (win_cold >= win_hot && need <= (win_cold - win_hot)) {
  hot_off = win_hot;
  cold_off = win_cold - cold_words;
  win_hot += hot_aligned;
  win_cold = cold_off;
  used = win_hot;
  return true;
 }
 return false;
}

static void compile(Block &block, UINT32 pc, const UINT16 *source)
{
#if SALVIA_FBNEO_DIAGNOSTICS
 volatile UINT64 c0 = sh3_aot_timer_ticks();
#endif
 Compiler c(drc_hot_buf, drc_cold_buf, pc, source);
 int available=(int)((4096-((uintptr_t)source&4095))/2);
 int guest_available=(int)((SH3_PAGE_SIZE-(pc&SH3_PAGEM))/2);
 if(available>guest_available)available=guest_available;
 if(available>MAX_INSNS)available=MAX_INSNS;
 int count=0, validate=0; bool check_read=false;
 for(;count<available;count++) {
  // Fused fall-through budget exhausted: end the block here, which is the
  // ordinary sequential completion, so the dispatcher picks the run up again at
  // this PC. Everything past the cap is compiled once as its own block instead
  // of being duplicated into every predecessor.
  if(c.fuse_active && c.fuse_left==0) { sh3_block_end_reason=END_WINDOW; break; }
  if(c.overflowed || c.exit_count>MAX_INSNS*3-3 || c.write_check_count>=MAX_INSNS-1 ||
     c.slow_mem_count>=MAX_INSNS-1 || c.cold_branch_count>=MAX_INSNS-1 ||
     c.hot_used()>MAX_WORDS-256 ||
     c.exit_count*16 + c.slow_mem_count*20 + c.cold_branch_count*48 + 192 > MAX_COLD_WORDS) {
   sh3_block_end_reason=END_WINDOW; break;
  } // reserve the largest instruction and exit
  UINT16 op=source[count];
  if((op&0xf0ff)==0x4010) {
   // DT reads the following opcode for the existing busy-loop hack. Do not
   // fold a handler read, or translate the hack itself. Include lookahead in
   // validation even when DT ends the block.
   bool busy_loop = (count+1<available) && (
     source[count+1]==0x8bfd ||
     (source[count+1]==0x8ffd && count+2<available && source[count+2]==0x0009) ||
     (source[count+1]==0x8ffc && count+2<available && source[count+2]==0x0009));
   if(count+1>=available || MemMapR[(pc&AM)>>SH3_SHIFT]!=MemMapF[(pc&AM)>>SH3_SHIFT] || busy_loop) {
    int loop_words = (busy_loop && source[count+1] != 0x8bfd) ? 3 : 2;
    if (count + loop_words > available) loop_words = available - count;
    validate = count + loop_words;
    check_read = true;
    sh3_block_end_reason = END_WINDOW;
    break;
   }
   validate=count+2; check_read=true;
  }
  c.pc=pc+count*2;
  // Long-branch idiom: BT/BF +1..+2 skipping [0..1 insn] + BRA target + delay slot.
  // Keep the hot taken fallthrough in the current block; emit the cold BRA path
  // out-of-line in emit_exits().
  if (((op & 0xfd00) == 0x8900) && ((INT8)op == 1 || (INT8)op == 2)) {
   int disp = (INT8)op;
   int bra_idx = count + disp;
   if (bra_idx + 1 < available && c.cold_branch_count < MAX_INSNS &&
       c.exit_count + 8 < MAX_INSNS * 3 && c.write_check_count + disp + 2 < MAX_INSNS) {
    UINT16 bra_op = source[bra_idx], slot_op = source[bra_idx + 1];
    bool mid_ok = (disp == 1) || ((source[count + 1] & 0xf000) != 0xa000 &&
        (source[count + 1] & 0xf000) != 0xb000 && (source[count + 1] & 0xf800) != 0x8800 &&
        (source[count + 1] & 0xf0ff) != 0x4010 && (source[count + 1] & 0xff00) != 0xc300 &&
        source[count + 1] != 0x000b && source[count + 1] != 0x002b && source[count + 1] != 0x001b &&
        (source[count + 1] & 0xf0ff) != 0x0003 && (source[count + 1] & 0xf0ff) != 0x0023 &&
        (source[count + 1] & 0xf0ff) != 0x400b && (source[count + 1] & 0xf0ff) != 0x402b);
    bool slot_ok = ((slot_op & 0xf000) != 0x9000 && (slot_op & 0xf000) != 0xd000 &&
        (slot_op & 0xff00) != 0xc700 && (slot_op & 0xf000) != 0xa000 &&
        (slot_op & 0xf000) != 0xb000 && (slot_op & 0xf800) != 0x8800 &&
        (slot_op & 0xf0ff) != 0x4010 && (slot_op & 0xff00) != 0xc300 &&
        slot_op != 0x000b && slot_op != 0x002b && slot_op != 0x001b &&
        (slot_op & 0xf0ff) != 0x0003 && (slot_op & 0xf0ff) != 0x0023 &&
        (slot_op & 0xf0ff) != 0x400b && (slot_op & 0xf0ff) != 0x402b);
    if (mid_ok && slot_ok && (bra_op & 0xf000) == 0xa000 && bra_op != 0xaffe) {
     UINT32 bra_pc = pc + bra_idx * 2;
     INT32 bdisp = (INT32)(bra_op & 0xfff); if (bdisp & 0x800) bdisp -= 0x1000;
     c.unlock();
     bool on_t = (op & 0x200) == 0;
     ColdLongBranch &cb = c.cold_branches[c.cold_branch_count++];
     cb.hot_branch_off = (UINT16)(c.emit_t_branch_dynamic(!on_t) - c.hot_buf_ptr);
     cb.cold_target_off = 0;
     cb.pc = c.pc; cb.bra_target = bra_pc + 4 + bdisp * 2;
     cb.cycles = c.cycles; cb.has_mid = (disp == 2);
     cb.mid_op = (disp == 2) ? source[count + 1] : 0; cb.slot_op = slot_op;
#if !defined(_XBOX) || defined(SH3_PPC_DRC_TEST)
     c.constant(SO(ea), pc + (count + 2 + disp) * 2);
#endif
     c.cycles += 3;
     if (c.cycles > c.max_taken) c.max_taken = c.cycles;
     c.tcopy_arm = false; c.t_state = on_t ? Compiler::T_ONE : Compiler::T_ZERO;
     count += disp + 1;
     continue;
    }
   }
  }
  if (((op & 0xfd00) == 0x8900) && (INT8)op >= 0 && (INT8)op <= 16) {
   int disp = (INT8)op;
   if (count + 2 + disp < available &&
       c.exit_count + 12 < MAX_INSNS * 3 &&
       c.write_check_count + disp + 2 < MAX_INSNS) {
    bool safe = true;
    for (int k = 0; k <= disp; ++k) {
     UINT16 s = source[count + 1 + k];
     UINT16 hi = s & 0xf000;
     if (hi == 0xa000 || hi == 0xb000 || (s & 0xf800) == 0x8800 ||
         (s & 0xf0ff) == 0x4010 || (s & 0xff00) == 0xc300 ||
         s == 0x000b || s == 0x002b || s == 0x001b ||
         (s & 0xf0ff) == 0x0003 || (s & 0xf0ff) == 0x0023 ||
         (s & 0xf0ff) == 0x400b || (s & 0xf0ff) == 0x402b) {
      safe = false; break;
     }
    }
    if (safe) {
     UINT32 *saved_out = c.out;
     int saved_cycles = c.cycles, saved_exits = c.exit_count, saved_wc = c.write_check_count, saved_sm = c.slow_mem_count, saved_max = c.max_taken;
     int saved_sj = c.shared_jump_count, saved_pl = c.pending_link_count;
     bool saved_ov = c.overflowed;
     int saved_t_state = c.t_state, saved_t_bit = c.t_cr0_bit;
     bool saved_t_set = c.t_cr0_set;
     c.unlock();
     bool on_t = (op & 0x200) == 0;
     UINT32 *taken = c.emit_t_branch_dynamic(on_t);
     int branch_cycles = c.cycles;
     c.tcopy_arm = false; c.t_state = on_t ? Compiler::T_ZERO : Compiler::T_ONE;
     bool ok = true;
     for (int k = 0; k <= disp; ++k) {
      c.pc = pc + (count + 1 + k) * 2;
      c.tcopy_arm = false;
      if (!c.instruction(source[count + 1 + k])) { ok = false; break; }
      c.cycles++;
     }
     if (ok && !c.overflowed) {
      c.cycles++;
      int diff = 3 - (c.cycles - branch_cycles);
      if (branch_cycles + 3 > c.max_taken) c.max_taken = branch_cycles + 3;
      UINT32 *done = c.jump();
      c.patch(taken);
#if !defined(_XBOX) || defined(SH3_PPC_DRC_TEST)
      c.constant(SO(ea), pc + (count + 2 + disp) * 2);
#endif
      if (diff != 0) c.charge(diff);
      c.patch(done);
      c.tcopy_arm = false; c.t_state = Compiler::T_UNKNOWN;
      count += disp + 1;
      continue;
     }
     c.out = saved_out; c.cycles = saved_cycles; c.exit_count = saved_exits; c.write_check_count = saved_wc; c.slow_mem_count = saved_sm; c.max_taken = saved_max;
     c.shared_jump_count = saved_sj; c.pending_link_count = saved_pl; c.overflowed = saved_ov;
     c.t_state = saved_t_state; c.t_cr0_bit = saved_t_bit; c.t_cr0_set = saved_t_set;
     c.pc = pc + count * 2;
    }
   }
  }
  if(c.control(op,count+1<available ? source[count+1] : -1)) {
   if(c.ended) {
    // Bucket the branch that ended the block. Branch targets that are
    // PC-relative (BRA/BSR and the /S conditionals) are what a fusion pass
    // could continue into; register-indirect transfers are not.
    bool cond=(op&0xff00)==0x8900||(op&0xff00)==0x8b00||(op&0xff00)==0x8d00||(op&0xff00)==0x8f00;
    bool indirect=(op&0xf0ff)==0x0023||(op&0xf0ff)==0x0003||(op&0xf0ff)==0x402b||(op&0xf0ff)==0x400b||op==0x000b;
    if (cond) {
     bool delayed=(op&0x400)!=0;
     // A delayed conditional whose delay slot is usable could continue the
     // fall-through in this block instead of ending it; record whether this
     // one could have.
     bool usable=delayed && count+1<available && delay_slot_eligible(source[count+1]);
     sh3_block_end_reason = usable ? END_DELAYED_ELIGIBLE
                          : (delayed ? END_DELAYED_INELIGIBLE : END_SELF_LOOP);
    } else {
     sh3_block_end_reason = indirect ? END_JUMP_INDIRECT : END_JUMP_REL;
    }
    count+=c.folded_slot?2:1; break;
   }
   continue;
  }
#ifdef _XBOX
  if ((op & 0xf00f) == 0x3004 && count + 1 < available && (source[count + 1] & 0xf0ff) == 0x4024) {
   int n = (op >> 8) & 15, m = (op >> 4) & 15, qn = (source[count + 1] >> 8) & 15;
   if (n != qn && m != qn) {
    int a = c.reg(n), b = c.reg(m), q = c.reg(qn), sr = c.reg(G_SR);
    c.rotate(10, sr, 23, 31, 31); // M
    c.rotate(12, sr, 24, 31, 31); // old_q
    c.rotate(0, sr, 0, 31, 31);   // T_in
    int end_k = count;
    UINT16 rot_op = source[count + 1];
    while (end_k + 1 < available && source[end_k] == op && source[end_k + 1] == rot_op) {
     c.rotate(11, a, 1, 31, 31);
     c.rotate(a, a, 1, 0, 30); c.logic(a, a, 0, 444);
     c.logic(11, 11, 12, 316);
     c.logic(12, 12, 10, 316); c.emit(Compiler::d(26, 12, 12, 1));
     c.emit(Compiler::x(0, 12, 0, 104));
     c.logic(0, b, 0, 316); c.rotate(0, 0, 0, 0, 31);
     c.add(0, 0, 12); c.add(a, a, 0);
     c.emit((30u<<26)|((UINT32)a<<21)|(0u<<16)|(0u<<11)|(63u<<5)|(1u<<1));
     c.logic(11, 11, 0, 316);
     c.logic(0, 10, 11, 316);
     c.emit(Compiler::d(26, 11, 12, 1));
     c.rotate(11, q, 1, 31, 31);
     c.rotate(q, q, 1, 0, 30);
     c.logic(q, q, 0, 444);
     c.move(0, 11);
     c.cycles += 2;
     end_k += 2;
    }
    c.rotate(sr, 12, 8, 23, 23, true);
    c.tcopy_arm = Compiler::need_tcopy_after(source, end_k - 1, available);
    c.commit_t_from_r0(sr, false);
    count = end_k - 1;
    continue;
   }
  }
#endif
  c.tcopy_arm = Compiler::need_tcopy_after(source, count, available);
  if(!c.instruction(op)) { sh3_block_end_reason=END_UNSUPPORTED; break; }
  c.cycles++;
  if(c.fuse_active && c.fuse_left>0) --c.fuse_left;
 }
 if(count>=available) sh3_block_end_reason=END_WINDOW;
 // A taken conditional near the end can cost more than the fallthrough.
 // Reserve enough budget for every native path before entering the block.
 int max_cycles=c.cycles;
 for(int i=0;i<c.exit_count;i++)
  if(c.exits[i].cycles>max_cycles)max_cycles=c.exits[i].cycles;
 if(c.max_taken>max_cycles)max_cycles=c.max_taken;
 if(!c.ended)c.finish(pc+count*2,c.cycles,1);
 block.pc=pc; block.source=source;
 block.words=(UINT16)(validate>count?validate:count);
 // Keep unsupported first opcodes in the lookup table without generating
 // useless native calls. Validate the opcode so later code changes work.
 if(!block.words)block.words=1;
 sh3_block_stores=(unsigned)c.write_check_count;
 memcpy(block.original,source,block.words*2);
 block.cycles=(UINT16)max_cycles; block.check_read_map=check_read;
 block.entry=NULL;
 if(count) {
  bool emit_ok = c.emit_exits();
  c.protect_code(block.words);
  unsigned hot_words = c.hot_used();
  unsigned cold_words = c.cold_used();
  unsigned pre_lines = 0, pre_words = 0;
  if (sizeof(void*) == 4 && sh3_code_prefetch_lines > 0 && hot_words > 32u) {
   unsigned max_lines = (hot_words - 1u) >> 5;
   pre_lines = (unsigned)sh3_code_prefetch_lines;
   if (pre_lines > 3u) pre_lines = 3u;
   if (pre_lines > max_lines) pre_lines = max_lines;
   if (pre_lines) pre_words = 3u + (pre_lines - 1u) * 2u;
  }
  unsigned total_hot_words = hot_words + pre_words;
  unsigned hot_off = 0, cold_off = 0;
  unsigned saved_sector = cur_sector, saved_start = win_start, saved_hot = win_hot, saved_cold = win_cold, saved_end = win_end;
  if(emit_ok && arena_alloc_block(total_hot_words, cold_words, hot_off, cold_off)) {
   UINT32 *hot_va = code + hot_off;
   UINT32 *cold_va = code + cold_off;
   if(c.finalize(hot_va, cold_va, (UINT32)(uintptr_t)hot_va, (UINT32)(uintptr_t)cold_va, cur_sector, pre_words, pre_lines)) {
    ++sh3_gen_blocks;
    for(int i=0;i<CAT_COUNT;i++)sh3_gen_words[i]+=c.cat_words[i];
    block.entry=(int (*)(Sh3PpcState*))hot_va;
    last_hot_ptr = hot_va; last_hot_words = total_hot_words;
    last_cold_ptr = cold_va; last_cold_words = cold_words;
    if(!s_in_aot_precompile) {
     sync_code(hot_va, hot_va + total_hot_words);
     if(cold_words) sync_code(cold_va, cold_va + cold_words);
    } else {
     if(hot_off < s_aot_sync_lo) s_aot_sync_lo = hot_off;
     if(hot_off + total_hot_words > s_aot_sync_hi) s_aot_sync_hi = hot_off + total_hot_words;
     if(cold_words) {
      if(cold_off < s_aot_sync_lo) s_aot_sync_lo = cold_off;
      if(cold_off + cold_words > s_aot_sync_hi) s_aot_sync_hi = cold_off + cold_words;
     }
     s_aot_words_added += ((total_hot_words + 3u) & ~3u) + cold_words;
    }
    if(win_end > sh3_drc_work.arena_peak) sh3_drc_work.arena_peak = win_end;
   } else if(cur_sector == saved_sector && win_start == saved_start) {
    win_hot = saved_hot; win_cold = saved_cold; win_end = saved_end; used = saved_hot;
   }
  }
 }
#if SALVIA_FBNEO_DIAGNOSTICS
 volatile UINT64 c1 = sh3_aot_timer_ticks();
 if (c1 >= c0 && !s_in_aot_precompile) {
  s_jit_compile_ticks_frame += (c1 - c0);
 }
#endif
}
#if SALVIA_FBNEO_DIAGNOSTICS
static inline void Sh3DrcReportResidentSlots(void (*emit)(const char*))
{
	if (!emit || !slot_aot_state) return;
	unsigned res_0c_cold = 0, res_0c_hot = 0;
	unsigned res_ac_cold = 0, res_ac_hot = 0;
	unsigned res_jit_cold = 0, res_jit_hot = 0;
	for (unsigned i = 0; i < TABLE_SIZE; ++i) {
		switch (slot_aot_state[i]) {
		case 1: ++res_0c_cold; break;
		case 2: ++res_0c_hot; break;
		case 3: ++res_ac_cold; break;
		case 4: ++res_ac_hot; break;
		case 5: ++res_jit_cold; break;
		case 6: ++res_jit_hot; break;
		}
	}
	char buf[256];
	sprintf(buf, "aot_resident total_aot=%u (0c_hot=%u 0c_cold=%u ac_hot=%u ac_cold=%u) total_jit=%u (jit_hot=%u jit_cold=%u)",
		res_0c_cold + res_0c_hot + res_ac_cold + res_ac_hot,
		res_0c_hot, res_0c_cold, res_ac_hot, res_ac_cold,
		res_jit_cold + res_jit_hot, res_jit_hot, res_jit_cold);
	emit(buf);
}
#endif
#undef SO
} // namespace Sh3Ppc

static bool sh3_drc_enabled=true;
void Sh3SetDrc(INT32 enabled) { sh3_drc_enabled=enabled!=0; }
static void sh3_drc_invalidate_ram()
{
 if(Sh3Ppc::ram_window.base) {
  Sh3Ppc::ram_window.base=NULL;
  sh3_ppc_state.ram_base=NULL;
  sh3_drc_reset();
 }
}
static void sh3_drc_mapping_changed(UINT32 start, UINT32 end, INT32 type)
{
 if (type & (MAP_READ | MAP_WRITE | MAP_FETCHOP)) {
  Sh3Ppc::ras_clear();
#if SALVIA_CV1K_DYN_IC
  Sh3Ppc::dyn_ic_reset();
#endif
#if SALVIA_CV1K_INDIRECT_PIC
  Sh3Ppc::pic_invalidate_all();
#endif
 }
 const Sh3Ppc::RamWindow &ram=Sh3Ppc::ram_window;
 if(ram.base && (type&(MAP_READ|MAP_WRITE)) &&
    start<ram.start+ram.span && end>=ram.start)sh3_drc_invalidate_ram();
}
void Sh3SetDrcIdleWatch(const UINT32* idle_ram, const UINT32* idle_pc)
{
 sh3_idle_watch_ram=idle_ram; sh3_idle_watch_pc=idle_pc;
}
void Sh3SetDrcDeviceRead(INT32 slot, UINT32 address, INT32 handler)
{
 if(slot<0 || slot>=2)return;
 Sh3DrcDeviceRead &read=sh3_device_reads[slot];
 read.address=0; read.handler=0; read.callback=NULL;
 if(handler>=0 && handler<SH3_MAXHANDLER && address<=AM && !(address&3)) {
  UINT8 *pr = MemMapR[(address&AM) >> SH3_SHIFT];
  if((uintptr_t)pr < SH3_MAXHANDLER) handler = (INT32)(uintptr_t)pr;
  read.address=address; read.handler=handler; read.callback=ReadLong[handler];
 }
 // Tagged exits depend on registration at compile time, not just execution.
 sh3_drc_reset();
}
void Sh3SetDrcReadMirror(UINT8* ram, UINT32 page, UINT32 watched, INT32 handler)
{
 Sh3SetDrcIdleWatch(NULL,NULL);
 sh3_drc_invalidate_ram();
 sh3_ppc_state.read_mirror=ram;
 sh3_ppc_state.mirror_page=page;
 sh3_ppc_state.mirror_watch=watched;
 sh3_ppc_state.mirror_handler=handler;
}
INT32 Sh3SetDrcRam(UINT8* ram, UINT32 start, UINT32 span, UINT32 backing_size)
{
 using namespace Sh3Ppc;
 sh3_drc_invalidate_ram();
 if(!ram)return 0;
 if(((uintptr_t)ram&3) || span<SH3_PAGE_SIZE || span>0x1000000 || (span&(span-1)) ||
    backing_size<SH3_PAGE_SIZE || backing_size>span || (backing_size&(backing_size-1)) ||
    (start&(span-1)) || start>0x20000000u-span)return 1;
 UINT32 watch=0xffffffffu;
 for(UINT32 off=0;off<span;off+=SH3_PAGE_SIZE) {
  UINT32 page=(start+off)>>SH3_SHIFT;
  UINT8 *expected=ram+(off&(backing_size-1));
  if(MemMapW[page]!=expected)return 1;
  if(MemMapR[page]!=expected) {
   if(MemMapR[page]!=(UINT8*)(uintptr_t)sh3_ppc_state.mirror_handler ||
      sh3_ppc_state.read_mirror!=expected || sh3_ppc_state.mirror_page!=start+off)return 1;
   if((sh3_ppc_state.mirror_watch&~SH3_PAGEM)==start+off)
    watch=sh3_ppc_state.mirror_watch;
  }
 }
 ram_window.base=ram; ram_window.start=start; ram_window.span=span;
 sh3_ppc_state.ram_base=ram;
 ram_window.mask=backing_size-1; ram_window.watch=watch;
 ram_window.span_bits=ram_window.backing_bits=0;
 while((1u<<ram_window.span_bits)<span)ram_window.span_bits++;
 while((1u<<ram_window.backing_bits)<backing_size)ram_window.backing_bits++;
 sh3_drc_reset();
 return 0;
}
static void sh3_drc_reset()
{
 if(Sh3Ppc::blocks)memset(Sh3Ppc::blocks,0,Sh3Ppc::TABLE_SIZE*sizeof(Sh3Ppc::Block));
 if(Sh3Ppc::lookup)memset(Sh3Ppc::lookup,0,Sh3Ppc::CACHE_SETS*sizeof(Sh3Ppc::Lookup));
 if(Sh3Ppc::slot_sector)memset(Sh3Ppc::slot_sector,0xFF,Sh3Ppc::TABLE_SIZE);
 if(Sh3Ppc::slot_stores)memset(Sh3Ppc::slot_stores,0,Sh3Ppc::TABLE_SIZE);
#if SALVIA_FBNEO_DIAGNOSTICS
	if (Sh3Ppc::slot_aot_state) {
		for (unsigned i = 0; i < Sh3Ppc::TABLE_SIZE; ++i) {
			if (Sh3Ppc::slot_aot_state[i] == 1) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_0c_replaced_cold;
			} else if (Sh3Ppc::slot_aot_state[i] == 3) {
				++sh3_aot_profile.total_aot_replaced_cold;
				++sh3_aot_profile.total_aot_ac_replaced_cold;
			}
		}
		memset(Sh3Ppc::slot_aot_state, 0, Sh3Ppc::TABLE_SIZE);
	}
	if (Sh3Ppc::slot_gen) memset(Sh3Ppc::slot_gen, 0, Sh3Ppc::TABLE_SIZE * sizeof(UINT32));
#endif
#if SALVIA_CV1K_SHADOW
 // Every record is gone, so every copy of one is too, and the sector
 // generations start over with the arena.
 if(Sh3Ppc::shadow)memset(Sh3Ppc::shadow,0,Sh3Ppc::CACHE_SETS*sizeof(Sh3Ppc::Shadow));
 memset(&Sh3Ppc::sector_epoch[0],0,sizeof(Sh3Ppc::sector_epoch));
#endif
#if SALVIA_CV1K_STAMP_PROBE
 // Every record is gone, so nothing can be skipped on a stamp; clearing the
 // table here is the conservative direction and keeps a reloaded state from
 // inheriting the stamps of the bytes it replaced.
 if(Sh3Ppc::code_stamp)memset(Sh3Ppc::code_stamp,0,Sh3Ppc::STAMP_LINES);
#endif
#if SALVIA_CV1K_LINK_PROBE
 memset(&Sh3Ppc::lookup_touched[0],0,sizeof(Sh3Ppc::lookup_touched));
#endif
#if SALVIA_CV1K_LINK_PROBE >= 2
 // Every record is gone, so every recorded link points at code the dispatcher
 // has just abandoned; start the tables and the footprint bitmaps over.
 memset(&Sh3Ppc::lp_rec[0],0,sizeof(Sh3Ppc::lp_rec));
 memset(&Sh3Ppc::lp_set[0],0,sizeof(Sh3Ppc::lp_set));
 memset(&Sh3Ppc::lp_shadow[0],0,sizeof(Sh3Ppc::lp_shadow));
 memset(&Sh3Ppc::lp_hot_line[0],0,sizeof(Sh3Ppc::lp_hot_line));
 memset(&Sh3Ppc::lp_rec_line[0],0,sizeof(Sh3Ppc::lp_rec_line));
 memset(&Sh3Ppc::lp_src_line[0],0,sizeof(Sh3Ppc::lp_src_line));
#endif
 Sh3Ppc::arena_reset_state();
 Sh3Ppc::link_site_count = 0;
 memset(Sh3Ppc::link_target_head, 0, sizeof(Sh3Ppc::link_target_head));
#if SALVIA_CV1K_INDIRECT_PIC
 Sh3Ppc::pic_site_count = 0;
 Sh3Ppc::pic_target_node_count = 0;
 memset(Sh3Ppc::pic_target_head, 0, sizeof(Sh3Ppc::pic_target_head));
#endif
 Sh3Ppc::ras_clear();
#if SALVIA_CV1K_DYN_IC
 Sh3Ppc::dyn_ic_reset();
#endif
}
static void sh3_drc_exit()
{
 Sh3Ppc::drc_free(Sh3Ppc::blocks); Sh3Ppc::blocks=NULL;
 Sh3Ppc::drc_free(Sh3Ppc::lookup); Sh3Ppc::lookup=NULL;
 free(Sh3Ppc::slot_sector); Sh3Ppc::slot_sector=NULL;
 free(Sh3Ppc::slot_stores); Sh3Ppc::slot_stores=NULL;
#if SALVIA_FBNEO_DIAGNOSTICS
 free(Sh3Ppc::slot_aot_state); Sh3Ppc::slot_aot_state=NULL;
 Sh3Ppc::drc_free(Sh3Ppc::slot_gen); Sh3Ppc::slot_gen=NULL;
#endif
#if SALVIA_CV1K_SHADOW
 Sh3Ppc::drc_free(Sh3Ppc::shadow); Sh3Ppc::shadow=NULL;
#endif
#if SALVIA_CV1K_STAMP_PROBE
 Sh3Ppc::drc_free(Sh3Ppc::code_stamp); Sh3Ppc::code_stamp=NULL;
 sh3_ppc_state.code_stamp=NULL;
#endif
 Sh3Ppc::drc_free(Sh3Ppc::link_sites); Sh3Ppc::link_sites=NULL; Sh3Ppc::link_site_count=0;
#if SALVIA_CV1K_INDIRECT_PIC
 Sh3Ppc::drc_free(Sh3Ppc::pic_sites); Sh3Ppc::pic_sites=NULL; Sh3Ppc::pic_site_count=0;
 Sh3Ppc::drc_free(Sh3Ppc::pic_target_nodes); Sh3Ppc::pic_target_nodes=NULL; Sh3Ppc::pic_target_node_count=0;
 memset(Sh3Ppc::pic_target_head, 0, sizeof(Sh3Ppc::pic_target_head));
#endif
 Sh3Ppc::drc_enter=NULL;
 Sh3Ppc::shared_tail_pc=NULL; Sh3Ppc::shared_tail_nopc=NULL; Sh3Ppc::shared_rts_tail=NULL; Sh3Ppc::shared_shadow_lookup=NULL;
 Sh3Ppc::ras_clear();
#if SALVIA_CV1K_DYN_IC
 Sh3Ppc::dyn_ic_reset();
#endif
#ifndef _XBOX
 if(Sh3Ppc::code)munmap(Sh3Ppc::code,Sh3Ppc::CACHE_BYTES);
#endif
 Sh3Ppc::code=NULL; Sh3Ppc::arena_reset_state(); Sh3Ppc::failed=false;
 sh3_drc_enabled=true;
 memset(sh3_device_reads,0,sizeof(sh3_device_reads));
 Sh3SetDrcReadMirror(NULL,0,0,0);
}
#include "sh3_drc_dispatch.h"

// Preserve the one-block entry for the existing instruction differential tests.
static bool sh3_drc_run() { return sh3_drc_dispatch<false>(); }

UINT32 Sh3DrcCompileCount() { return (UINT32)Sh3Ppc::sh3_gen_blocks; }
#if SALVIA_FBNEO_DIAGNOSTICS
UINT64 Sh3DrcGetCompileTicksFrame() { return Sh3Ppc::s_jit_compile_ticks_frame; }
void Sh3DrcResetCompileTicksFrame() { Sh3Ppc::s_jit_compile_ticks_frame = 0; }
#else
UINT64 Sh3DrcGetCompileTicksFrame() { return 0; }
void Sh3DrcResetCompileTicksFrame() {}
#endif

struct Sh3PrecompileQueue {
	UINT8 *visited;
	UINT32 bitmap_bytes;
	UINT32 start_pc;
	UINT32 size;
	UINT32 *queue;
	UINT32 q_head;
	UINT32 q_tail;
	UINT32 q_mask;

	UINT32 push_attempts;
	UINT32 push_success;
	UINT32 push_duplicate;
	UINT32 push_full;
	UINT32 queue_peak;

	bool is_visited(UINT32 a) const {
		if (a < start_pc || a >= start_pc + size || (a & 1)) return true;
		UINT32 off = (a - start_pc) >> 1;
		if ((off >> 3) >= bitmap_bytes) return true;
		return (visited[off >> 3] & (1u << (off & 7))) != 0;
	}
	void mark_visited(UINT32 a) {
		if (a < start_pc || a >= start_pc + size || (a & 1)) return;
		UINT32 off = (a - start_pc) >> 1;
		if ((off >> 3) < bitmap_bytes) {
			visited[off >> 3] |= (1u << (off & 7));
		}
	}
	void push(UINT32 a) {
		++push_attempts;
		if (a < start_pc || a >= start_pc + size || (a & 1)) return;
		if (is_visited(a)) {
			++push_duplicate;
			return;
		}
		if (((q_tail + 1) & q_mask) != q_head) {
			mark_visited(a);
			queue[q_tail] = a;
			q_tail = (q_tail + 1) & q_mask;
			++push_success;
			UINT32 count = (q_tail - q_head) & q_mask;
			if (count > queue_peak) queue_peak = count;
		} else {
			++push_full;
		}
	}
	bool pop(UINT32 &a) {
		if (q_head == q_tail) return false;
		a = queue[q_head];
		q_head = (q_head + 1) & q_mask;
		return true;
	}
};

void Sh3DrcPrecompile(UINT32 start_pc, UINT32 size, INT32 trigger, const Sh3AotSeed *seeds, unsigned seed_count)
{
	if (!sh3_drc_enabled || (!Sh3Ppc::blocks && !Sh3Ppc::allocate()) || !Sh3Ppc::lookup || size < 2) return;

	Sh3Ppc::s_in_aot_precompile = true;
	Sh3Ppc::s_aot_sync_lo = Sh3Ppc::CACHE_WORDS;
	Sh3Ppc::s_aot_sync_hi = 0;
	Sh3Ppc::s_aot_words_added = 0;
#if SALVIA_FBNEO_DIAGNOSTICS
	volatile UINT64 t0 = sh3_aot_timer_ticks();
	unsigned sync_calls_before = Sh3Ppc::s_sync_code_calls;
	unsigned sync_words_before = Sh3Ppc::s_sync_code_words;
	UINT32 seed_prologues = 0;
	UINT32 seed_pointers = 0;
	UINT32 seed_fixed = 0;
	UINT32 popped = 0;
	UINT32 map_reject = 0;
	UINT32 already_compiled = 0;
	UINT32 compile_attempts = 0;
	UINT32 compile_success = 0;
	UINT32 compile_failed = 0;
	UINT32 slots_replaced = 0;
	UINT32 exit_reason = SH3_AOT_EXIT_QUEUE_EMPTY;
#endif

	UINT32 span_words = (size + 1) >> 1;
	UINT32 bitmap_bytes = (span_words + 7) >> 3;
	if (bitmap_bytes > (1024 * 1024)) bitmap_bytes = (1024 * 1024);
	UINT8 *visited = (UINT8*)calloc(1, bitmap_bytes);
	if (!visited) {
		Sh3Ppc::s_in_aot_precompile = false;
		return;
	}

	const UINT32 QUEUE_MASK = 65535u;
	UINT32 *queue = (UINT32*)malloc((QUEUE_MASK + 1) * sizeof(UINT32));
	if (!queue) {
		free(visited);
		Sh3Ppc::s_in_aot_precompile = false;
		return;
	}

	Sh3PrecompileQueue q;
	q.visited = visited;
	q.bitmap_bytes = bitmap_bytes;
	q.start_pc = start_pc;
	q.size = size;
	q.queue = queue;
	q.q_head = 0;
	q.q_tail = 0;
	q.q_mask = QUEUE_MASK;
	q.push_attempts = 0;
	q.push_success = 0;
	q.push_duplicate = 0;
	q.push_full = 0;
	q.queue_peak = 0;

	// 1. Seed vector and primary entry points
	q.push(start_pc);
	q.push(start_pc + 0x100);
	q.push(start_pc + 0x400);
	q.push(start_pc + 0x600);
	// Specific hot entry outside BFS scan window (frame 965 logic stall)
	if (start_pc == 0x0c000000) {
		q.push(0x0c07f50a);
	}
#if SALVIA_FBNEO_DIAGNOSTICS
	seed_fixed = (start_pc == 0x0c000000) ? 5 : 4;
#endif

   // A driver may prioritise observed cold entries without increasing the traversal budget.
    for (unsigned i = 0; i < seed_count; ++i) {
        const UINT32 pc = seeds[i].pc;
        if (q.is_visited(pc)) continue;
        const UINT32 phys = pc & AM;
        const UINT8 *page = MemMapF[phys >> SH3_SHIFT];
        if (!page || (uintptr_t)page < SH3_MAXHANDLER) continue;
        const UINT16 *word = (const UINT16 *)(page + (phys & SH3_PAGEM));
        if (*word != seeds[i].opcode) continue;
        q.push(pc);
#if SALVIA_FBNEO_DIAGNOSTICS
        ++seed_fixed;
#endif
    }

    UINT32 phys_start = start_pc & AM;
	const UINT8 *base_page = MemMapF[phys_start >> SH3_SHIFT];
	const UINT16 *words = NULL;
	UINT32 scan_words = 0;
	if (base_page && (uintptr_t)base_page >= SH3_MAXHANDLER) {
		words = (const UINT16*)(base_page + (phys_start & SH3_PAGEM));
		scan_words = (size >> 1);
		if (scan_words >= 2) {
			UINT32 reset_pc = ((UINT32)words[0] << 16) | words[1];
			UINT32 phys_reset = reset_pc & AM;
			if (phys_reset >= phys_start && phys_reset < phys_start + size && !(phys_reset & 1)) {
				q.push((start_pc & ~AM) | phys_reset);
#if SALVIA_FBNEO_DIAGNOSTICS
				++seed_fixed;
#endif
			}
		}
	}

	// 2. Priority-ordered BFS control-flow traversal and precompilation
	UINT32 legacy_budget = 0;
	UINT32 precompiled_count = 0;
	UINT32 prologue_scan_idx = 0;
	UINT32 pointer_scan_idx = 0;
	UINT32 pc = 0;

	for (;;) {
		// If queue is empty, replenish with next unvisited seed from memory (prologues first, then pointers)
		if (q.q_head == q.q_tail) {
			if (words) {
				bool found_seed = false;
				while (prologue_scan_idx < scan_words - 1) {
					UINT32 i = prologue_scan_idx++;
					UINT16 op = words[i];
					if (op == 0x4f22 || op == 0x2fe6 || op == 0x2fd6 || op == 0x2fc6 ||
					    op == 0x2fb6 || op == 0x2fa6 || op == 0x2f96 || op == 0x2f86) {
						UINT32 cand_pc = start_pc + (i << 1);
						if (!q.is_visited(cand_pc)) {
							q.push(cand_pc);
#if SALVIA_FBNEO_DIAGNOSTICS
							++seed_prologues;
#endif
							found_seed = true;
							break;
						}
					}
				}
				if (!found_seed) {
					while (pointer_scan_idx < scan_words - 1) {
						UINT32 i = pointer_scan_idx++;
						if ((i & 1) == 0 && i + 1 < scan_words) {
							UINT32 ptr = ((UINT32)words[i] << 16) | words[i + 1];
							UINT32 phys_ptr = ptr & AM;
							if (phys_ptr >= phys_start && phys_ptr < phys_start + size && !(phys_ptr & 1)) {
								UINT32 cand_pc = (start_pc & ~AM) | phys_ptr;
								if (!q.is_visited(cand_pc)) {
									q.push(cand_pc);
#if SALVIA_FBNEO_DIAGNOSTICS
									++seed_pointers;
#endif
									found_seed = true;
									break;
								}
							}
						}
					}
				}
				if (!found_seed) {
					break;
				}
			} else {
				break;
			}
		}

		if (!q.pop(pc)) break;

#if SALVIA_FBNEO_DIAGNOSTICS
		++popped;
#endif
		if (++legacy_budget >= 24576) {
#if SALVIA_FBNEO_DIAGNOSTICS
			exit_reason = SH3_AOT_EXIT_BUDGET_REACHED;
#endif
			break;
		}
		if (Sh3Ppc::used + Sh3Ppc::MAX_WORDS >= (Sh3Ppc::CACHE_WORDS - 262144)) {
#if SALVIA_FBNEO_DIAGNOSTICS
			exit_reason = SH3_AOT_EXIT_ARENA_FULL;
#endif
			break;
		}

		UINT32 phys = pc & AM;
		const UINT8 *page = MemMapF[phys >> SH3_SHIFT];
		if (!page || (uintptr_t)page < SH3_MAXHANDLER || (phys & 1)) {
#if SALVIA_FBNEO_DIAGNOSTICS
			++map_reject;
#endif
			continue;
		}
		const UINT16 *source = (const UINT16*)(page + (phys & SH3_PAGEM));

		unsigned index = ((pc >> 1) ^ (pc >> 11) ^ (pc >> 21)) & (Sh3Ppc::CACHE_SETS - 1);
		Sh3Ppc::Lookup &set = Sh3Ppc::lookup[index];
		bool is_already = false;
		for (unsigned w = 0; w < Sh3Ppc::WAYS; ++w) {
			if (set.tag[w] == pc) {
				Sh3Ppc::Block &ex = Sh3Ppc::blocks[index * Sh3Ppc::WAYS + w];
				if (ex.entry && ex.pc == pc && ex.source == source) {
					is_already = true;
					break;
				}
			}
		}
		if (is_already) {
#if SALVIA_FBNEO_DIAGNOSTICS
			++already_compiled;
#endif
			continue;
		}

		unsigned way = sh3_drc_lookup4(set.tag, set.next, pc);
		Sh3Ppc::Block &b = Sh3Ppc::blocks[index * Sh3Ppc::WAYS + way];
#if SALVIA_FBNEO_DIAGNOSTICS
		if (b.entry) ++slots_replaced;
		++compile_attempts;
#endif
		Sh3Ppc::compile(b, pc, source);
		Sh3Ppc::arena_note_slot(index * Sh3Ppc::WAYS + way, b);
		set.tag[way] = pc;

		if (b.entry) {
			precompiled_count++;
#if SALVIA_FBNEO_DIAGNOSTICS
			++compile_success;
#endif
#if SALVIA_CV1K_SHADOW
			if (Sh3Ppc::shadow) {
				Sh3Ppc::Shadow &dst = Sh3Ppc::shadow[index];
				dst.pc = b.pc; dst.source = b.source; dst.entry = b.entry;
				dst.words = b.words; dst.cycles = b.cycles;
				dst.check_read_map = b.check_read_map ? 1 : 0;
				dst.sector = (UINT8)Sh3Ppc::arena_sector_of(b.entry);
				dst.epoch = Sh3Ppc::sector_epoch[dst.sector];
				dst.reason = (UINT8)(Sh3Ppc::slot_sector ? (Sh3Ppc::slot_sector[index * Sh3Ppc::WAYS + way] >> 5) : 0);
				dst.stores = (UINT8)(Sh3Ppc::slot_stores ? Sh3Ppc::slot_stores[index * Sh3Ppc::WAYS + way] : 0);
#if SALVIA_FBNEO_DIAGNOSTICS
				dst.slot = (UINT32)(index * Sh3Ppc::WAYS + way);
				dst.gen = Sh3Ppc::slot_gen ? Sh3Ppc::slot_gen[dst.slot] : 0;
#endif
				memcpy(dst.original, b.original, (unsigned)b.words * 2);
				dst.stamp_ok = 0;
#if SALVIA_CV1K_STAMP_PROBE
				if (Sh3Ppc::code_stamp && Sh3Ppc::ram_window.base && sh3_ppc_state.ram_base == Sh3Ppc::ram_window.base && b.words) {
					const UINT32 off = (UINT32)((uintptr_t)(const UINT8*)b.source - (uintptr_t)Sh3Ppc::ram_window.base);
					const UINT32 end = off + (UINT32)b.words * 2 - 1;
					if (off <= Sh3Ppc::ram_window.mask && end <= Sh3Ppc::ram_window.mask) {
						dst.stamp_first = off >> Sh3Ppc::STAMP_SHIFT;
						dst.stamp_last = end >> Sh3Ppc::STAMP_SHIFT;
						dst.stamp_ok = 1;
						for (UINT32 l = dst.stamp_first; l <= dst.stamp_last; ++l)
							Sh3Ppc::code_stamp[l & ((UINT32)Sh3Ppc::STAMP_LINES - 1)] = 0;
					}
				} else if (MemMapW[(b.pc & AM) >> SH3_SHIFT] == NULL) {
					dst.stamp_ok = 2;
				}
#if SALVIA_CV1K_DYN_IC
				if (dst.stamp_ok && (!dst.check_read_map || MemMapR[(b.pc & AM) >> SH3_SHIFT] == MemMapF[(b.pc & AM) >> SH3_SHIFT])) {
					Sh3Ppc::dyn_ic_populate(b.pc, b.entry, dst.sector, dst.stamp_ok, dst.stamp_first, dst.stamp_last);
				}
#endif
#endif
			}
#endif
			for (unsigned i = 0; i < b.words; ++i) {
				UINT16 op = source[i];
				UINT32 cur_pc = pc + (i << 1);
				if ((op & 0xff00) == 0x8b00) { // BF
					INT8 disp = (INT8)(op & 0xff);
					q.push(cur_pc + 4 + disp * 2);
					q.push(cur_pc + 2);
				} else if ((op & 0xff00) == 0x8f00) { // BF/S
					INT8 disp = (INT8)(op & 0xff);
					q.push(cur_pc + 4 + disp * 2);
					q.push(cur_pc + 4);
				} else if ((op & 0xff00) == 0x8900) { // BT
					INT8 disp = (INT8)(op & 0xff);
					q.push(cur_pc + 4 + disp * 2);
					q.push(cur_pc + 2);
				} else if ((op & 0xff00) == 0x8d00) { // BT/S
					INT8 disp = (INT8)(op & 0xff);
					q.push(cur_pc + 4 + disp * 2);
					q.push(cur_pc + 4);
				} else if ((op & 0xf000) == 0xa000) { // BRA
					INT16 disp12 = (INT16)((op & 0xfff) << 4) >> 4;
					q.push(cur_pc + 4 + disp12 * 2);
				} else if ((op & 0xf000) == 0xb000) { // BSR
					INT16 disp12 = (INT16)((op & 0xfff) << 4) >> 4;
					q.push(cur_pc + 4 + disp12 * 2);
					q.push(cur_pc + 4);
				} else if ((op & 0xf0ff) == 0x0003 || (op & 0xf0ff) == 0x400b) { // BSRF / JSR
					q.push(cur_pc + 4);
				}
			}
			if (Sh3Ppc::sh3_block_end_reason == Sh3Ppc::END_WINDOW) {
				q.push(pc + (b.words << 1));
			}
		} else {
#if SALVIA_FBNEO_DIAGNOSTICS
			++compile_failed;
#endif
		}
	}

#if SALVIA_FBNEO_DIAGNOSTICS
	UINT32 queue_remaining = (q.q_tail - q.q_head) & q.q_mask;
#endif
	Sh3Ppc::s_in_aot_precompile = false;

	free(queue);
	free(visited);

	if (precompiled_count > 0) {
		if (Sh3Ppc::link_sites && Sh3Ppc::shadow) {
			for (unsigned i = 1; i <= Sh3Ppc::link_site_count; ++i) {
				Sh3Ppc::LinkSite &ls = Sh3Ppc::link_sites[i];
				if (!ls.site || ls.dst_sector != 0xFF) continue;
				const Sh3Ppc::Shadow &sh = Sh3Ppc::shadow[((ls.target_pc >> 1) ^ (ls.target_pc >> 11) ^ (ls.target_pc >> 21)) & (Sh3Ppc::CACHE_SETS - 1)];
				if (sh.pc == ls.target_pc && sh.entry && sh.stamp_ok &&
				    (!sh.check_read_map || MemMapR[(ls.target_pc & AM) >> SH3_SHIFT] == MemMapF[(ls.target_pc & AM) >> SH3_SHIFT])) {
					INT32 rel = (INT32)((char*)sh.entry - (char*)ls.site);
					if (rel >= -0x02000000 && rel < 0x02000000) {
						*ls.site = 0x48000000u | ((UINT32)rel & 0x03fffffcu);
						ls.dst_sector = sh.sector;
					}
				}
			}
		}
		if (Sh3Ppc::s_aot_sync_lo < Sh3Ppc::s_aot_sync_hi) {
			Sh3Ppc::sync_code(Sh3Ppc::code + Sh3Ppc::s_aot_sync_lo, Sh3Ppc::code + Sh3Ppc::s_aot_sync_hi);
		}
	}

#if SALVIA_FBNEO_DIAGNOSTICS
	volatile UINT64 t1 = sh3_aot_timer_ticks();
	unsigned sync_calls_after = Sh3Ppc::s_sync_code_calls;
	unsigned sync_words_after = Sh3Ppc::s_sync_code_words;
	Sh3AotRunRecord rec;
	memset(&rec, 0, sizeof(rec));
	rec.start_pc = start_pc;
	rec.size = size;
	rec.trigger = (UINT32)trigger;
	rec.seed_fixed = seed_fixed;
	rec.seed_prologues = seed_prologues;
	rec.seed_pointers = seed_pointers;
	rec.push_attempts = q.push_attempts;
	rec.push_success = q.push_success;
	rec.push_duplicate = q.push_duplicate;
	rec.push_full = q.push_full;
	rec.queue_peak = q.queue_peak;
	rec.popped = popped;
	rec.map_reject = map_reject;
	rec.already_compiled = already_compiled;
	rec.compile_attempts = compile_attempts;
	rec.compile_success = compile_success;
	rec.compile_failed = compile_failed;
	rec.legacy_precompiled_count = legacy_budget;
	rec.exit_reason = exit_reason;
	rec.queue_remaining = queue_remaining;
	rec.words_added = Sh3Ppc::s_aot_words_added;
	rec.slots_replaced = slots_replaced;
	rec.sync_calls = sync_calls_after - sync_calls_before;
	rec.sync_words = sync_words_after - sync_words_before;
	rec.arena_used_after = Sh3Ppc::used;
	rec.duration_ticks = (t1 > t0) ? (UINT64)(t1 - t0) : 0;
	sh3_aot_profile.record_run(rec);

	const char *trig_name = (trigger == SH3_AOT_TRIGGER_BOOT) ? "boot" :
	                        (trigger == SH3_AOT_TRIGGER_LOAD) ? "load" :
	                        (trigger == SH3_AOT_TRIGGER_RESET) ? "reset" : "test";
	const char *exit_name = (exit_reason == SH3_AOT_EXIT_QUEUE_EMPTY) ? "queue_empty" :
	                        (exit_reason == SH3_AOT_EXIT_BUDGET_REACHED) ? "budget_reached" : "arena_full";
	double dur_ms = sh3_aot_ticks_to_ms(rec.duration_ticks);
	bprintf(PRINT_IMPORTANT, _T("CV1000: AOT [%hs] 0x%08X (size %u KB): compiled %u/%u (legacy_count=%u, PPC +%u KB) in %.2f ms, exit=%hs q_rem=%u\n"),
		trig_name, start_pc, size / 1024,
		compile_success, compile_attempts, precompiled_count,
		(rec.words_added * 4) / 1024, dur_ms, exit_name, queue_remaining);
#else
	bprintf(PRINT_IMPORTANT, _T("CV1000: AOT precompiled %u blocks (%u KB PPC code)\n"),
		precompiled_count, (Sh3Ppc::used * 4) / 1024);
#endif
}
#endif
