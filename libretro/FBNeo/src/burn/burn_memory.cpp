// FB Neo memory management module

// The purpose of this module is to offer replacement functions for standard C/C++ ones 
// that allocate and free memory.  This should help deal with the problem of memory
// leaks and non-null pointers on game exit.

#include "burnint.h"
#ifdef _XBOX
#include <xtl.h>
#endif

#define LOG_MEMORY_USAGE    0
#define OOB_CHECKER         1
#define OOB_CHECK			0x200 // default oob detection range (512bytes)

#define MAX_MEM_PTR	2048 // more than 1024 malloc calls should be insane... (fm.c needs a _lot_ for state-ing, increased to 2k)

enum {
	BURN_ALLOC_MALLOC = 0,
	BURN_ALLOC_XPHYS  = 1,
	BURN_ALLOC_VALLOC = 2
};

static UINT8 *memptr[MAX_MEM_PTR]; // pointer to allocated memory
static INT32 memsize[MAX_MEM_PTR];
static UINT8 memkind[MAX_MEM_PTR];
static INT32 mem_allocated;

#ifdef _XBOX
static void *xbox_alloc_block(size_t bytes, UINT8 *out_kind)
{
	const size_t mb16 = (size_t)16u << 20;
	const size_t kb64 = (size_t)64u << 10;
	void *p = NULL;

	if (bytes >= ((size_t)8u << 20)) {
		size_t aligned16 = (bytes + mb16 - 1) & ~(mb16 - 1);
		p = XPhysicalAlloc(aligned16, MAXULONG_PTR, mb16, PAGE_READWRITE | MEM_16MB_PAGES);
		if (p) { *out_kind = BURN_ALLOC_XPHYS; return p; }
	}
	if (bytes >= ((size_t)256u << 10)) {
		size_t aligned64 = (bytes + kb64 - 1) & ~(kb64 - 1);
		p = XPhysicalAlloc(aligned64, MAXULONG_PTR, kb64, PAGE_READWRITE | MEM_LARGE_PAGES);
		if (p) { *out_kind = BURN_ALLOC_XPHYS; return p; }
		p = VirtualAlloc(NULL, aligned64, MEM_RESERVE | MEM_COMMIT | MEM_LARGE_PAGES, PAGE_READWRITE);
		if (p) { *out_kind = BURN_ALLOC_VALLOC; return p; }
	}
	*out_kind = BURN_ALLOC_MALLOC;
	return malloc(bytes);
}

static void xbox_free_block(void *ptr, UINT8 kind)
{
	if (!ptr) return;
	if (kind == BURN_ALLOC_XPHYS) {
		XPhysicalFree(ptr);
	} else if (kind == BURN_ALLOC_VALLOC) {
		VirtualFree(ptr, 0, MEM_RELEASE);
	} else {
		free(ptr);
	}
}

#define MAX_LARGE_PTR 64
static struct {
	void *ptr;
	UINT8 kind;
} large_slots[MAX_LARGE_PTR];

void *BurnLargeAlloc(size_t size)
{
	if (size == 0) return NULL;
	UINT8 kind = BURN_ALLOC_MALLOC;
	void *p = xbox_alloc_block(size, &kind);
	if (!p) return NULL;
	if (kind != BURN_ALLOC_MALLOC) {
		INT32 slot = -1;
		for (INT32 i = 0; i < MAX_LARGE_PTR; i++) {
			if (large_slots[i].ptr == NULL) { slot = i; break; }
		}
		if (slot >= 0) {
			large_slots[slot].ptr = p;
			large_slots[slot].kind = kind;
		} else {
			xbox_free_block(p, kind);
			p = malloc(size);
			if (!p) return NULL;
		}
	}
	memset(p, 0, size);
	return p;
}

void BurnLargeFree(void *ptr)
{
	if (!ptr) return;
	for (INT32 i = 0; i < MAX_LARGE_PTR; i++) {
		if (large_slots[i].ptr == ptr) {
			UINT8 kind = large_slots[i].kind;
			large_slots[i].ptr = NULL;
			large_slots[i].kind = BURN_ALLOC_MALLOC;
			xbox_free_block(ptr, kind);
			return;
		}
	}
	free(ptr);
}
#else
static void *xbox_alloc_block(size_t bytes, UINT8 *out_kind)
{
	*out_kind = BURN_ALLOC_MALLOC;
	return malloc(bytes);
}

static void xbox_free_block(void *ptr, UINT8 /*kind*/)
{
	free(ptr);
}

void *BurnLargeAlloc(size_t size)
{
	return size ? calloc(1, size) : NULL;
}

void BurnLargeFree(void *ptr)
{
	free(ptr);
}
#endif

// this should be called early on... BurnDrvInit?

void BurnInitMemoryManager()
{
	memset (memptr, 0, sizeof(memptr));
	memset (memsize, 0, sizeof(memsize));
	memset (memkind, 0, sizeof(memkind));
	mem_allocated = 0;
}

// call BurnMalloc() instead of 'malloc' (see macro in burnint.h)
UINT8 *_BurnMalloc(INT32 size, char *file, INT32 line)
{
	for (INT32 i = 0; i < MAX_MEM_PTR; i++)
	{
		if (memptr[i] == NULL) {
			INT32 spill = (OOB_CHECKER) ? OOB_CHECK : 0;
			UINT8 kind = BURN_ALLOC_MALLOC;
			memptr[i] = (UINT8*)xbox_alloc_block((size_t)size + (size_t)spill, &kind);

			if (memptr[i] == NULL) {
				bprintf (0, _T("BurnMalloc failed to allocate %d bytes of memory!\n"), size);
				return NULL;
			}

			memset (memptr[i], 0, size + spill); // set contents to 0

			mem_allocated += size; // important: do not record "spill" here (see check_overwrite())
			memsize[i] = size;
			memkind[i] = kind;

#if LOG_MEMORY_USAGE
			bprintf (0, _T("(%S:%d) BurnMalloc(%x): index %d.  %d total!\n"), file, line, size, i, mem_allocated);
#endif

			return memptr[i];
		}
	}

	bprintf (0, _T("BurnMalloc called too many times!\n"));

	return NULL; // Freak out!
}

enum {
	BURN_MEM_FREE = 0,
	BURN_MEM_REALLOC
};

static void check_overwrite(INT32 i, INT32 type)
{
	if (OOB_CHECKER == 0) return;

	UINT8 *p = memptr[i];
	INT32 size = memsize[i];

	INT32 found_oob = 0;

	for (INT32 z = 0; z < OOB_CHECK; z++) {
		if (p[size + z] != 0) {
			bprintf(0, _T("burn_memory.cpp(%s): OOB detected in allocated index %d @ %x!!\n"), (type == BURN_MEM_FREE) ? _T("BurnFree()") : _T("BurnRealloc()"), i, z);
			found_oob = 1;
		}
	}

	if (found_oob) {
		bprintf(0, _T("->OOB memory issue detected in allocated index %d, please let FBNeo team know!\n"), i);
	}
}

UINT8 *BurnRealloc(void *ptr, INT32 size)
{
	UINT8 *mptr = (UINT8*)ptr;

	for (INT32 i = 0; i < MAX_MEM_PTR; i++)
	{
		if (memptr[i] == mptr) {
			check_overwrite(i, BURN_MEM_REALLOC);
			INT32 spill = (OOB_CHECKER) ? OOB_CHECK : 0;
			if (memkind[i] == BURN_ALLOC_MALLOC) {
				UINT8 *newptr = (UINT8*)realloc(ptr, size + spill);
				if (!newptr) return NULL;
				memptr[i] = newptr;
			} else {
				UINT8 newkind = BURN_ALLOC_MALLOC;
				UINT8 *newptr = (UINT8*)xbox_alloc_block((size_t)size + (size_t)spill, &newkind);
				if (!newptr) return NULL;
				INT32 copy_len = (memsize[i] < size) ? memsize[i] : size;
				if (copy_len > 0) memcpy(newptr, mptr, copy_len);
				if (size > copy_len) memset(newptr + copy_len, 0, size - copy_len);
				xbox_free_block(mptr, memkind[i]);
				memptr[i] = newptr;
				memkind[i] = newkind;
			}
			if (spill) memset (memptr[i] + size, 0, spill);
			mem_allocated -= memsize[i];
			mem_allocated += size;
			memsize[i] = size;
			return memptr[i];
		}
	}

	return NULL;
}

// call BurnFree() instead of "free" (see macro in burnint.h)
void _BurnFree(void *ptr)
{
	UINT8 *mptr = (UINT8*)ptr;

	for (INT32 i = 0; i < MAX_MEM_PTR; i++)
	{
		if (mptr != NULL && memptr[i] == mptr) {
			check_overwrite(i, BURN_MEM_FREE);
			xbox_free_block (memptr[i], memkind[i]);
			memptr[i] = NULL;
			memkind[i] = BURN_ALLOC_MALLOC;

			mem_allocated -= memsize[i];
#if LOG_MEMORY_USAGE
			bprintf(0, _T("BurnFree(): index %d, size %x.  %d total!\n"), i, memsize[i], mem_allocated);
#endif
			memsize[i] = 0;
			break;
		}
	}
}

// Swap contents of src with dst
void BurnSwapMemBlock(UINT8 *src, UINT8 *dst, INT32 size)
{
	UINT8 *temp = BurnMalloc(size);

	memcpy(temp,	src,	size);
	memcpy(src,		dst,	size);
	memcpy(dst,		temp,	size);

	BurnFree(temp);
}


// call in BurnDrvExit?

void BurnExitMemoryManager()
{
	for (INT32 i = 0; i < MAX_MEM_PTR; i++)
	{
		if (memptr[i] != NULL) {
#if defined FBNEO_DEBUG
			bprintf(PRINT_ERROR, _T("BurnExitMemoryManager had to free mem pointer %i (%d bytes)\n"), i, memsize[i]);
#endif
			xbox_free_block (memptr[i], memkind[i]);
			memptr[i] = NULL;
			memkind[i] = BURN_ALLOC_MALLOC;

			mem_allocated -= memsize[i];
			memsize[i] = 0;
		}
	}

	mem_allocated = 0;
}

UINT32 BurnRoundPowerOf2(UINT32 in)
{ // bonus feature: even rounds 0 up to 1! -dink
	unsigned int t = 1;
	while (in > t) {
		t <<= 1;
	}
	return t;
}
