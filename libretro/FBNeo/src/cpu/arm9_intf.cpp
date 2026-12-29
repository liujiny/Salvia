// ARM9 interface for FBNeo - memory mapping, handler dispatch
// Modeled on arm7_intf.cpp with Arm9 naming for ARM946E-S (IGS036)

#include "burnint.h"
#include "arm9_intf.h"

//#define DEBUG_LOG

#define MAX_MEMORY	0x80000000
#define MAX_MEMORY_AND	(MAX_MEMORY - 1)
#define PAGE_SIZE	0x00001000
#define PAGE_COUNT	(MAX_MEMORY/PAGE_SIZE)
#define PAGE_SHIFT	12
#define PAGE_BYTE_AND	0x00fff
#define PAGE_WORD_AND	0x00ffe
#define PAGE_LONG_AND	0x00ffc

#define READ	0
#define WRITE	1
#define FETCH	2

#define L2_SHIFT	8
#define L2_COUNT	(1 << L2_SHIFT)
#define L2_MASK		(L2_COUNT - 1)
#define L1_COUNT	(PAGE_COUNT >> L2_SHIFT)

#if defined(__GNUC__)
#define ARM9_INTF_LIKELY(x)   __builtin_expect(!!(x), 1)
#else
#define ARM9_INTF_LIKELY(x)   (x)
#endif

static UINT8 **membase_l1[3][L1_COUNT];
#if defined(_XBOX) || defined(__PS3__)
UINT32 g_arm9_tlb_tag[3][ARM9_TLB_ENTRIES];
UINT8 *g_arm9_tlb_ptr[3][ARM9_TLB_ENTRIES];
UINT32 g_arm9_idle_loop = ~0u;
#define Arm9IdleLoop g_arm9_idle_loop

static inline void arm9_tlb_invalidate(void)
{
	for (INT32 t = 0; t < 3; t++) {
		for (INT32 i = 0; i < ARM9_TLB_ENTRIES; i++) {
			g_arm9_tlb_tag[t][i] = 0xffffffffu;
			g_arm9_tlb_ptr[t][i] = NULL;
		}
	}
}

static inline UINT8* arm9_get_page(INT32 type, UINT32 addr)
{
	UINT32 page = addr >> PAGE_SHIFT;
	UINT32 idx = page & ARM9_TLB_MASK;
	if (ARM9_INTF_LIKELY(g_arm9_tlb_tag[type][idx] == page)) {
		return g_arm9_tlb_ptr[type][idx];
	}
	UINT8 **l2 = membase_l1[type][page >> L2_SHIFT];
	UINT8 *res = l2 ? l2[page & L2_MASK] : NULL;
	g_arm9_tlb_tag[type][idx] = page;
	g_arm9_tlb_ptr[type][idx] = res;
	return res;
}
#else
static UINT32 s_arm9_last_page_tag[3] = { 0xffffffffu, 0xffffffffu, 0xffffffffu };
static UINT8 *s_arm9_last_page_ptr[3] = { NULL, NULL, NULL };
static UINT32 Arm9IdleLoop = ~0u;

static inline void arm9_tlb_invalidate(void)
{
	s_arm9_last_page_tag[0] = 0xffffffffu;
	s_arm9_last_page_tag[1] = 0xffffffffu;
	s_arm9_last_page_tag[2] = 0xffffffffu;
	s_arm9_last_page_ptr[0] = NULL;
	s_arm9_last_page_ptr[1] = NULL;
	s_arm9_last_page_ptr[2] = NULL;
}

static inline UINT8* arm9_get_page(INT32 type, UINT32 addr)
{
	UINT32 page = addr >> PAGE_SHIFT;
	if (ARM9_INTF_LIKELY(s_arm9_last_page_tag[type] == page)) {
		return s_arm9_last_page_ptr[type];
	}
	UINT8 **l2 = membase_l1[type][page >> L2_SHIFT];
	UINT8 *res = l2 ? l2[page & L2_MASK] : NULL;
	s_arm9_last_page_tag[type] = page;
	s_arm9_last_page_ptr[type] = res;
	return res;
}
#endif

static void (*pWriteLongHandler)(UINT32, UINT32) = NULL;
static void (*pWriteWordHandler)(UINT32, UINT16) = NULL;
static void (*pWriteByteHandler)(UINT32, UINT8 ) = NULL;

static UINT16 (*pReadWordHandler)(UINT32) = NULL;
static UINT32 (*pReadLongHandler)(UINT32) = NULL;
static UINT8  (*pReadByteHandler)(UINT32) = NULL;

extern void arm9_set_irq_line(INT32 irqline, INT32 state);

static void core_set_irq(INT32 /*cpu*/, INT32 irqline, INT32 state)
{
	arm9_set_irq_line(irqline, state);
}

cpu_core_config Arm9Config =
{
	"Arm9",
	Arm9Open,
	Arm9Close,
	Arm9ReadByte,
	Arm9_write_rom_byte,
	Arm9GetActive,
	Arm9TotalCycles,
	Arm9NewFrame,
	Arm9Idle,
	core_set_irq,
	Arm9Run,
	Arm9RunEnd,
	Arm9Reset,
	Arm9Scan,
	Arm9Exit,
	0x80000000,
	0
};

INT32 Arm9GetActive()
{
	return 0;
}

void Arm9Exit()
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9Exit called without init\n"));
#endif

	arm9_tlb_invalidate();
	for (INT32 t = 0; t < 3; t++) {
		for (UINT32 i = 0; i < L1_COUNT; i++) {
			if (membase_l1[t][i]) {
				free(membase_l1[t][i]);
				membase_l1[t][i] = NULL;
			}
		}
	}

	Arm9IdleLoop = ~0u;

	DebugCPU_ARM9Initted = 0;
}

void Arm9UnmapMemory(UINT32 start, UINT32 finish, INT32 type)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9UnmapMemory called without init\n"));
	if (start >= MAX_MEMORY || finish >= MAX_MEMORY) bprintf(PRINT_ERROR, _T("Arm9UnmapMemory memory range unsupported 0x%8.8x-0x%8.8x\n"), start, finish);
#endif

	arm9_tlb_invalidate();
	UINT32 len = (finish - start) >> PAGE_SHIFT;

	for (UINT32 i = 0; i < len + 1; i++)
	{
		UINT32 offset = i + (start >> PAGE_SHIFT);
		if (offset >= PAGE_COUNT) break;
		UINT32 l1 = offset >> L2_SHIFT;
		UINT32 l2_idx = offset & L2_MASK;
		for (INT32 t = 0; t < 3; t++) {
			if ((type & (1 << t)) && membase_l1[t][l1]) {
				membase_l1[t][l1][l2_idx] = NULL;
			}
		}
	}
}

void Arm9MapMemory(UINT8 *src, UINT32 start, UINT32 finish, INT32 type)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9MapMemory called without init\n"));
	if (start >= MAX_MEMORY || finish >= MAX_MEMORY) bprintf(PRINT_ERROR, _T("Arm9MapMemory memory range unsupported 0x%8.8x-0x%8.8x\n"), start, finish);
#endif

	arm9_tlb_invalidate();
	UINT32 len = (finish - start) >> PAGE_SHIFT;

	for (UINT32 i = 0; i < len + 1; i++)
	{
		UINT32 offset = i + (start >> PAGE_SHIFT);
		if (offset >= PAGE_COUNT) break;
		UINT32 l1 = offset >> L2_SHIFT;
		UINT32 l2_idx = offset & L2_MASK;
		UINT8 *page_ptr = src + (i << PAGE_SHIFT);
		for (INT32 t = 0; t < 3; t++) {
			if (type & (1 << t)) {
				if (!membase_l1[t][l1]) {
					membase_l1[t][l1] = (UINT8**)calloc(L2_COUNT, sizeof(UINT8*));
				}
				if (membase_l1[t][l1]) {
					membase_l1[t][l1][l2_idx] = page_ptr;
				}
			}
		}
	}
}

void Arm9SetWriteByteHandler(void (*write)(UINT32, UINT8))
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9SetWriteByteHandler called without init\n"));
#endif
	pWriteByteHandler = write;
}

void Arm9SetWriteWordHandler(void (*write)(UINT32, UINT16))
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9SetWriteWordHandler called without init\n"));
#endif
	pWriteWordHandler = write;
}

void Arm9SetWriteLongHandler(void (*write)(UINT32, UINT32))
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9SetWriteLongHandler called without init\n"));
#endif
	pWriteLongHandler = write;
}

void Arm9SetReadByteHandler(UINT8 (*read)(UINT32))
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9SetReadByteHandler called without init\n"));
#endif
	pReadByteHandler = read;
}

void Arm9SetReadWordHandler(UINT16 (*read)(UINT32))
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9SetReadWordHandler called without init\n"));
#endif
	pReadWordHandler = read;
}

void Arm9SetReadLongHandler(UINT32 (*read)(UINT32))
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9SetReadLongHandler called without init\n"));
#endif
	pReadLongHandler = read;
}

void Arm9WriteByte(UINT32 addr, UINT8 data)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9WriteByte called without init\n"));
#endif

	addr &= MAX_MEMORY_AND;

	UINT8 *page = arm9_get_page(WRITE, addr);
	if (page != NULL) {
		page[addr & PAGE_BYTE_AND] = data;
		return;
	}

	if (pWriteByteHandler) {
		pWriteByteHandler(addr, data);
	}
}

void Arm9WriteWord(UINT32 addr, UINT16 data)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9WriteWord called without init\n"));
#endif

	addr &= MAX_MEMORY_AND;

	UINT8 *page = arm9_get_page(WRITE, addr);
	if (page != NULL) {
#if defined(_XBOX) || defined(__PS3__)
		arm9_ppc_st16(page, addr & PAGE_WORD_AND, data);
#else
		*((UINT16*)(page + (addr & PAGE_WORD_AND))) = BURN_ENDIAN_SWAP_INT16(data);
#endif
		return;
	}

	if (pWriteWordHandler) {
		pWriteWordHandler(addr, data);
	}
}

void Arm9WriteLong(UINT32 addr, UINT32 data)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9WriteLong called without init\n"));
#endif

	addr &= MAX_MEMORY_AND;

	UINT8 *page = arm9_get_page(WRITE, addr);
	if (page != NULL) {
#if defined(_XBOX) || defined(__PS3__)
		arm9_ppc_st32(page, addr & PAGE_LONG_AND, data);
#else
		*((UINT32*)(page + (addr & PAGE_LONG_AND))) = BURN_ENDIAN_SWAP_INT32(data);
#endif
		return;
	}

	if (pWriteLongHandler) {
		pWriteLongHandler(addr, data);
	}
}

UINT8 Arm9ReadByte(UINT32 addr)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9ReadByte called without init\n"));
#endif

	addr &= MAX_MEMORY_AND;

	UINT8 *page = arm9_get_page(READ, addr);
	if (page != NULL) {
		return page[addr & PAGE_BYTE_AND];
	}

	if (pReadByteHandler) {
		return pReadByteHandler(addr);
	}

	return 0;
}

UINT16 Arm9ReadWord(UINT32 addr)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9ReadWord called without init\n"));
#endif

	addr &= MAX_MEMORY_AND;

	UINT8 *page = arm9_get_page(READ, addr);
	if (page != NULL) {
#if defined(_XBOX) || defined(__PS3__)
		return arm9_ppc_ld16(page, addr & PAGE_WORD_AND);
#else
		return BURN_ENDIAN_SWAP_INT16(*((UINT16*)(page + (addr & PAGE_WORD_AND))));
#endif
	}

	if (pReadWordHandler) {
		return pReadWordHandler(addr);
	}

	return 0;
}

UINT32 Arm9ReadLong(UINT32 addr)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9ReadLong called without init\n"));
#endif

	addr &= MAX_MEMORY_AND;

	UINT8 *page = arm9_get_page(READ, addr);
	if (page != NULL) {
#if defined(_XBOX) || defined(__PS3__)
		return arm9_ppc_ld32(page, addr & PAGE_LONG_AND);
#else
		return BURN_ENDIAN_SWAP_INT32(*((UINT32*)(page + (addr & PAGE_LONG_AND))));
#endif
	}

	if (pReadLongHandler) {
		return pReadLongHandler(addr);
	}

	return 0;
}

UINT16 Arm9FetchWord(UINT32 addr)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9FetchWord called without init\n"));
#endif

	addr &= MAX_MEMORY_AND;

	if (addr == Arm9IdleLoop) {
		Arm9RunEndEatCycles();
	}

	UINT8 *page = arm9_get_page(FETCH, addr);
	if (page != NULL) {
#if defined(_XBOX) || defined(__PS3__)
		return arm9_ppc_ld16(page, addr & PAGE_WORD_AND);
#else
		return BURN_ENDIAN_SWAP_INT16(*((UINT16*)(page + (addr & PAGE_WORD_AND))));
#endif
	}

	if (pReadWordHandler) {
		return pReadWordHandler(addr);
	}

	return 0;
}

UINT32 Arm9FetchLong(UINT32 addr)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9FetchLong called without init\n"));
#endif

	addr &= MAX_MEMORY_AND;

	if (addr == Arm9IdleLoop) {
		Arm9RunEndEatCycles();
	}

	UINT8 *page = arm9_get_page(FETCH, addr);
	if (page != NULL) {
#if defined(_XBOX) || defined(__PS3__)
		return arm9_ppc_ld32(page, addr & PAGE_LONG_AND);
#else
		return BURN_ENDIAN_SWAP_INT32(*((UINT32*)(page + (addr & PAGE_LONG_AND))));
#endif
	}

	if (pReadLongHandler) {
		return pReadLongHandler(addr);
	}

	return 0;
}

void Arm9SetIRQLine(INT32 line, INT32 state)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9SetIRQLine called without init\n"));
#endif

	if (state == CPU_IRQSTATUS_NONE || state == CPU_IRQSTATUS_ACK) {
		arm9_set_irq_line(line, state);
	}
	else if (CPU_IRQSTATUS_AUTO) {
		arm9_set_irq_line(line, CPU_IRQSTATUS_ACK);
		Arm9Run(0);
		arm9_set_irq_line(line, CPU_IRQSTATUS_NONE);
	}
}

void Arm9SetIdleLoopAddress(UINT32 address)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9SetIdleLoopAddress called without init\n"));
#endif
	Arm9IdleLoop = address;
}

void Arm9_write_rom_byte(UINT32 addr, UINT8 data)
{
#if defined FBNEO_DEBUG
	if (!DebugCPU_ARM9Initted) bprintf(PRINT_ERROR, _T("Arm9_write_rom_byte called without init\n"));
#endif
	addr &= MAX_MEMORY_AND;

	UINT8 *wpage = arm9_get_page(WRITE, addr);
	if (wpage != NULL) {
		wpage[addr & PAGE_BYTE_AND] = data;
	}

	UINT8 *rpage = arm9_get_page(READ, addr);
	if (rpage != NULL) {
		rpage[addr & PAGE_BYTE_AND] = data;
	}

	if (pWriteByteHandler) {
		pWriteByteHandler(addr, data);
	}
}

void Arm9Init(INT32 nCPU)
{
	DebugCPU_ARM9Initted = 1;

	arm9_tlb_invalidate();
	for (INT32 t = 0; t < 3; t++) {
		for (UINT32 i = 0; i < L1_COUNT; i++) {
			if (membase_l1[t][i]) {
				free(membase_l1[t][i]);
				membase_l1[t][i] = NULL;
			}
		}
	}

	CpuCheatRegister(nCPU, &Arm9Config);
}
