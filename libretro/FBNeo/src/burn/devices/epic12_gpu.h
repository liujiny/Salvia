// CV1000 GPU command batching. CPU VRAM remains authoritative between lists.
// Included by epic12.cpp after the original software rasterizers.
#ifndef FBNEO_EPIC12_GPU_H
#define FBNEO_EPIC12_GPU_H

#include "salvia_cv1k_blit_paths.h"

struct Epic12GpuCommand {
	int sx, sy, x, y, w, h;
	int flipx, flipy, transparent, blend, smode, dmode, sa, da;
	clr_t tint;
};

#define EPIC12_GPU_BINS 1
#define EPIC12_VRAM_PAGES 2176
#define EPIC12_SNAPSHOT_Y 4096
#define EPIC12_SNAPSHOT_MAX_Y 4352
static Epic12GpuCommand epic12_gpu_commands[EPIC12_GPU_BINS][4096];
static int epic12_gpu_count[EPIC12_GPU_BINS];
static unsigned epic12_gpu_pixels[EPIC12_GPU_BINS];
static bool epic12_gpu_source_pages[EPIC12_GPU_BINS][EPIC12_VRAM_PAGES];
static bool epic12_gpu_dest_pages[EPIC12_GPU_BINS][EPIC12_VRAM_PAGES];
static unsigned epic12_gpu_source_count[EPIC12_GPU_BINS];
static rectangle epic12_gpu_bounds[EPIC12_GPU_BINS];
static rectangle epic12_gpu_source_bounds[EPIC12_GPU_BINS];
static bool epic12_gpu_enabled;

// Batches below this many pixels are rasterized on the CPU instead of being
// transferred to the Xenos. The split point was chosen against ddpdfk-like
// traffic; epic12.cpp's gfx_exec() re-reads it from the DIPs each list so a
// console A/B can move it without a rebuild.
static unsigned epic12_gpu_threshold = 512;
static bool epic12_gpu_force_bringup = false;

// Replay cost per batch size. The threshold is only worth moving if the CPU
// path's marginal cost per pixel is below the Xenos path's fixed per-batch
// cost, so the size of each replayed batch is the number that decides it.
#define EPIC12_GPU_REPLAY_BUCKETS 4
// One boundary per bucket except the first, so a bucket index is the count of
// boundaries the batch has passed.
static const unsigned epic12_gpu_replay_bucket_px[EPIC12_GPU_REPLAY_BUCKETS - 1] = { 8192, 32768, 131072 };

enum Epic12GpuFlushReason {
	EPIC12_GPU_FLUSH_END_LIST = 0,
	EPIC12_GPU_FLUSH_SOURCE_PAGES,
	EPIC12_GPU_FLUSH_REGION,
	EPIC12_GPU_FLUSH_SOURCE_DEPENDENCY,
	EPIC12_GPU_FLUSH_COMMAND_LIMIT,
	EPIC12_GPU_FLUSH_CPU_UPLOAD,
	EPIC12_GPU_FLUSH_CPU_DRAW,
	EPIC12_GPU_FLUSH_OTHER,
	EPIC12_GPU_FLUSH_REASON_COUNT
};
static void epic12_gpu_cpu_write(int x, int y, int w, int h,
	Epic12GpuFlushReason reason = EPIC12_GPU_FLUSH_OTHER, bool selective = false);
static unsigned epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_REASON_COUNT];
static unsigned epic12_gpu_flush_small_cpu;
static unsigned epic12_gpu_flush_render_fallback;
static unsigned epic12_gpu_reject_blend;
static unsigned epic12_gpu_reject_size;
static unsigned epic12_gpu_reject_oob;
static unsigned epic12_gpu_reject_sy;
static unsigned epic12_gpu_reject_intersect;
static unsigned epic12_gpu_reject_smode_dmode[8][8];
#if SALVIA_FBNEO_DIAGNOSTICS
static unsigned epic12_gpu_diag_snapshot_count;
static unsigned epic12_gpu_diag_snapshot_pixels;
static unsigned epic12_gpu_diag_snap_hits;
static unsigned epic12_gpu_diag_snap_misses;
static unsigned epic12_gpu_diag_fit2_count;
static unsigned epic12_gpu_diag_raw768_count;
static unsigned epic12_gpu_diag_war768_count;
static unsigned epic12_gpu_diag_submit_clip;
static unsigned epic12_gpu_diag_submit_staging_ident;
static unsigned epic12_gpu_diag_submit_staging_replay;
static unsigned epic12_gpu_diag_submit_onscreen;
static unsigned epic12_gpu_diag_column_groups;
static unsigned epic12_gpu_diag_column_commands;
static unsigned epic12_gpu_diag_column_pixels;
static UINT64 epic12_gpu_diag_column3_pixels;
static int epic12_gpu_diag_stag_samples[10][8];
static int epic12_gpu_diag_stag_sample_count;
static int epic12_gpu_diag_stag_replay_samples[10][8];
static int epic12_gpu_diag_stag_replay_count;
static unsigned epic12_diag_stag_bucket_calls[8];
static UINT64 epic12_diag_stag_bucket_px[8];
static int epic12_gpu_diag_war_samples[10][24];
static int epic12_gpu_diag_war_sample_count;
static unsigned epic12_gpu_diag_dep_true;
static unsigned epic12_gpu_diag_dep_false;
static unsigned epic12_gpu_diag_dep_count_buckets[5];
static unsigned epic12_gpu_diag_reg_count_buckets[5];
static unsigned epic12_gpu_diag_small_cpu_buckets[5];
static unsigned epic12_gpu_diag_reg_exceed_x;
static unsigned epic12_gpu_diag_reg_exceed_y;
static unsigned epic12_gpu_diag_reg_clip_fs;
static unsigned epic12_gpu_diag_reg_clip_scr;
static unsigned epic12_gpu_diag_reg_span[4];
static int epic12_gpu_diag_reg_samples[5][6];
static int epic12_gpu_diag_reg_sample_count;
static unsigned epic12_gpu_diag_bin_hits[EPIC12_GPU_BINS];
static unsigned epic12_gpu_diag_c_dest;
static unsigned epic12_gpu_diag_c_raw;
static int epic12_gpu_diag_cfail_samples[5][8];
static int epic12_gpu_diag_cfail_sample_count;
static int epic12_gpu_diag_small_cpu_samples[10][6];
static int epic12_gpu_diag_small_cpu_sample_count;
#ifdef _XBOX
static UINT64 epic12_diag_ticks_stag_ident;
static UINT64 epic12_diag_ticks_stag_replay;
static UINT64 epic12_diag_ticks_snap_copy;
static UINT64 epic12_diag_ticks_onscreen_submit;
#endif
#endif

static void epic12_gpu_diag_reset()
{
	memset(epic12_gpu_flush_reasons,0,sizeof(epic12_gpu_flush_reasons));
	epic12_gpu_flush_small_cpu=0;
	epic12_gpu_flush_render_fallback=0;
	epic12_gpu_reject_blend=0;
	epic12_gpu_reject_size=0;
	epic12_gpu_reject_oob=0;
	epic12_gpu_reject_sy=0;
	epic12_gpu_reject_intersect=0;
	memset(epic12_gpu_reject_smode_dmode,0,sizeof(epic12_gpu_reject_smode_dmode));
#if SALVIA_FBNEO_DIAGNOSTICS
	epic12_gpu_diag_snapshot_count=0;
	epic12_gpu_diag_snapshot_pixels=0;
	epic12_gpu_diag_snap_hits=0;
	epic12_gpu_diag_snap_misses=0;
	epic12_gpu_diag_fit2_count=0;
	epic12_gpu_diag_raw768_count=0;
	epic12_gpu_diag_war768_count=0;
	epic12_gpu_diag_submit_clip=0;
	epic12_gpu_diag_submit_staging_ident=0;
	epic12_gpu_diag_submit_staging_replay=0;
	epic12_gpu_diag_submit_onscreen=0;
	epic12_gpu_diag_column_groups=0;
	epic12_gpu_diag_column_commands=0;
	epic12_gpu_diag_column_pixels=0;
	epic12_gpu_diag_column3_pixels=0;
	epic12_gpu_diag_stag_sample_count=0;
	epic12_gpu_diag_stag_replay_count=0;
	epic12_gpu_diag_war_sample_count=0;
	epic12_gpu_diag_dep_true=0;
	epic12_gpu_diag_dep_false=0;
	memset(epic12_gpu_diag_dep_count_buckets,0,sizeof(epic12_gpu_diag_dep_count_buckets));
	memset(epic12_gpu_diag_reg_count_buckets,0,sizeof(epic12_gpu_diag_reg_count_buckets));
	memset(epic12_gpu_diag_small_cpu_buckets,0,sizeof(epic12_gpu_diag_small_cpu_buckets));
	epic12_gpu_diag_reg_exceed_x=0;
	epic12_gpu_diag_reg_exceed_y=0;
	epic12_gpu_diag_reg_clip_fs=0;
	epic12_gpu_diag_reg_clip_scr=0;
	memset(epic12_gpu_diag_reg_span,0,sizeof(epic12_gpu_diag_reg_span));
	epic12_gpu_diag_reg_sample_count=0;
	memset(epic12_gpu_diag_bin_hits,0,sizeof(epic12_gpu_diag_bin_hits));
	epic12_gpu_diag_c_dest=0;
	epic12_gpu_diag_c_raw=0;
	epic12_gpu_diag_cfail_sample_count=0;
	epic12_gpu_diag_small_cpu_sample_count=0;
#endif
}

static inline bool epic12_gpu_intersects(int x, int y, int w, int h, const rectangle &r)
{
	return x <= r.max_x && x + w > r.min_x && y <= r.max_y && y + h > r.min_y;
}

static inline void epic12_gpu_add_initial_pages(int b, int px0, int px1, int py0, int py1)
{
	if (py0 == py1 && px0 == px1) {
		const int page = (py0 << 6) | px0;
		epic12_gpu_source_pages[b][page] = true;
		epic12_gpu_source_count[b] = 1;
	} else {
		for (int py = py0; py <= py1; ++py) {
			const int row = py << 6;
			for (int px = px0; px <= px1; ++px) {
				const int page = row | px;
				if (!epic12_gpu_source_pages[b][page]) {
					epic12_gpu_source_pages[b][page] = true;
					++epic12_gpu_source_count[b];
				}
			}
		}
	}
}

#if SALVIA_CV1K_BLIT_PATH_PROBE
// Which inner loop epic12_gpu_replay() will pick for this command. This mirrors
// the dispatch below; EPIC12_BLIT_PATH_UNKNOWN is the census's own alarm that
// the two have drifted apart.
static unsigned epic12_blit_path_index(const Epic12GpuCommand &c)
{
	if (!c.blend && c.tint.r == 32 && c.tint.g == 32 && c.tint.b == 32)
		return EPIC12_BLIT_PATH_SIMPLE_F0_TR0 + (c.flipx ? 2 : 0) + (c.transparent ? 1 : 0);
	if (c.blend && c.smode == 0 && c.dmode == 0)
		return EPIC12_BLIT_PATH_FIXED_F0_TR0 + (c.flipx ? 2 : 0) + (c.transparent ? 1 : 0);
	if (!c.blend) return EPIC12_BLIT_PATH_TINTED_PLAIN;
	if (c.dmode == 1) return EPIC12_BLIT_PATH_BLEND_D1;
	if (c.dmode == 4) return EPIC12_BLIT_PATH_BLEND_D4;
	return EPIC12_BLIT_PATH_UNKNOWN;
}
#endif

static void epic12_gpu_replay(const Epic12GpuCommand &c)
{
#if SALVIA_CV1K_BLIT_PATH_PROBE
	// Charge the command to its loop before the clip maths runs: a command the
	// source-wrap check then rejects still cost its dispatch, and it is part of
	// the mixture. The pixels actually drawn are charged by the loop itself.
	const unsigned path = epic12_blit_path_index(c);
	salvia_cv1k_blit_path_current = (int)path;
	++salvia_cv1k_blit_path_commands[path];
#endif
	rectangle clip(c.x, c.x + c.w - 1, c.y, c.y + c.h - 1);
	// Normalized sources name their top-left, including after clipping.
#define GPU_CPU_ARGS &clip,m_bitmaps,c.sx,c.sy,c.x,c.y,c.w,c.h,c.flipy,c.sa,c.da,&c.tint
	if (!c.blend && c.tint.r == 32 && c.tint.g == 32 && c.tint.b == 32) {
		if (c.flipx) {
			if (c.transparent) draw_sprite_f1_ti0_tr1_simple(GPU_CPU_ARGS);
			else draw_sprite_f1_ti0_tr0_simple(GPU_CPU_ARGS);
		} else {
			if (c.transparent) draw_sprite_f0_ti0_tr1_simple(GPU_CPU_ARGS);
			else draw_sprite_f0_ti0_tr0_simple(GPU_CPU_ARGS);
		}
		return;
	}
	if (c.blend && c.smode == 0 && (c.dmode == 0 || (c.dmode == 7 && c.da == 31))) {
		epic12_draw_fixed(c.flipx,c.transparent,GPU_CPU_ARGS);
		return;
	}
	const int tinted = (c.tint.r != 32) | (c.tint.g != 32) | (c.tint.b != 32);
	// Newly admitted source modes must keep their original rasterizer when a
	// small batch, off-screen staging draw or failed GPU batch is replayed.
	// Selecting only by destination mode silently changed square/modulation
	// draws into source-alpha blends and could contaminate later source pages.
	if (c.blend && (c.smode == 1 || c.smode == 2 || c.smode == 6)) {
#define GPU_CPU_SOURCE_DRAW(f,t,s,d) \
		if (tinted) draw_sprite_f##f##_ti1_tr##t##_s##s##_d##d(GPU_CPU_ARGS); \
		else draw_sprite_f##f##_ti0_tr##t##_s##s##_d##d(GPU_CPU_ARGS)
#define GPU_CPU_SOURCE_MODE(f,t,s) \
		if (c.dmode == 0) { GPU_CPU_SOURCE_DRAW(f,t,s,0); } \
		else if (c.dmode == 3) { GPU_CPU_SOURCE_DRAW(f,t,s,3); } \
		else { GPU_CPU_SOURCE_DRAW(f,t,s,7); }
#define GPU_CPU_SOURCE_CASE(f,t) \
		if (c.smode == 1) { GPU_CPU_SOURCE_MODE(f,t,1); } \
		else if (c.smode == 2) { GPU_CPU_SOURCE_MODE(f,t,2); } \
		else { GPU_CPU_SOURCE_MODE(f,t,6); }
		if (c.flipx) { if (c.transparent) { GPU_CPU_SOURCE_CASE(1,1); } else { GPU_CPU_SOURCE_CASE(1,0); } }
		else { if (c.transparent) { GPU_CPU_SOURCE_CASE(0,1); } else { GPU_CPU_SOURCE_CASE(0,0); } }
#undef GPU_CPU_SOURCE_CASE
#undef GPU_CPU_SOURCE_MODE
#undef GPU_CPU_SOURCE_DRAW
		return;
	}
#define GPU_CPU_CASE(f,t) \
	if (!c.blend) draw_sprite_f##f##_ti1_tr##t##_plain(GPU_CPU_ARGS); \
	else if (c.dmode == 1) draw_sprite_f##f##_ti1_tr##t##_s0_d1(GPU_CPU_ARGS); \
	else if (c.dmode == 7) draw_sprite_f##f##_ti1_tr##t##_s0_d7(GPU_CPU_ARGS); \
	else if (c.dmode == 3) draw_sprite_f##f##_ti1_tr##t##_s0_d3(GPU_CPU_ARGS); \
	else draw_sprite_f##f##_ti1_tr##t##_s0_d4(GPU_CPU_ARGS)
	if (c.flipx) { if (c.transparent) { GPU_CPU_CASE(1,1); } else { GPU_CPU_CASE(1,0); } }
	else { if (c.transparent) { GPU_CPU_CASE(0,1); } else { GPU_CPU_CASE(0,0); } }
#undef GPU_CPU_CASE
#undef GPU_CPU_ARGS
}

#include "epic12_gpu_batch.h"
#include "epic12_gpu_region.h"

static void epic12_gpu_snapshot_reset();
static void epic12_gpu_staging_reset();

#ifndef EPIC12_VRAM_STRIDE
#ifdef _XBOX
#define EPIC12_VRAM_STRIDE 8224
#else
#define EPIC12_VRAM_STRIDE 8192
#endif
#endif

struct Epic12UploadPageJob {
	int slot;
	const UINT32 *source;
	int src_stride;
	unsigned block_mask;
};
static void epic12_helper_dispatch_uploads(const Epic12UploadPageJob *jobs, int count,
	void *atlas_bits, int atlas_pitch, bool tiled, bool alpha_trim);

static UINT32 *epic12_snap_pages = NULL;
#if defined(_XBOX)
static bool epic12_snap_pages_phys = false;
#endif
static bool epic12_snap_page_compact[128];

static inline bool epic12_gpu_ensure_snap_pages()
{
	if (epic12_snap_pages) return true;
	const size_t bytes = (size_t)128 * 128 * 128 * sizeof(UINT32);
#if defined(_XBOX)
	epic12_snap_pages = (UINT32*)XPhysicalAlloc(bytes, MAXULONG_PTR, 128, PAGE_READWRITE | MEM_LARGE_PAGES);
	if (epic12_snap_pages) {
		epic12_snap_pages_phys = true;
		return true;
	}
#endif
	epic12_snap_pages = (UINT32*)malloc(bytes);
	return epic12_snap_pages != NULL;
}

static inline void epic12_gpu_free_snap_pages()
{
	if (!epic12_snap_pages) return;
#if defined(_XBOX)
	if (epic12_snap_pages_phys) {
		XPhysicalFree(epic12_snap_pages);
		epic12_snap_pages_phys = false;
	} else {
		free(epic12_snap_pages);
	}
#else
	free(epic12_snap_pages);
#endif
	epic12_snap_pages = NULL;
}

#ifdef EPIC12_GPU_TEST
#include "epic12_gpu_mock.h"
#else
#include "epic12_gpu_xbox.h"
#endif

static int s_snap_page_x = 0;
static int s_snap_page_y = 0;
static int s_snap_page_u = 0;
static int s_snap_page_v = 0;
static int s_snap_page_row_h = 0;
static int s_snap_col256_u = 0;
static int s_snap_max_page_x = 0;
static int s_snap_max_page_y = 0;
static int s_snap_raster_col_x = 0;
static int s_snap_raster_cols = 0;
static int s_snap_raster_v = 0;
static bool epic12_gpu_staging_pages[EPIC12_VRAM_PAGES];
static unsigned epic12_gpu_staging_version[EPIC12_VRAM_PAGES];

static inline void epic12_gpu_staging_reset()
{
	memset(epic12_gpu_staging_pages, 0, sizeof(epic12_gpu_staging_pages));
}

static void epic12_gpu_snapshot_reset()
{
	if (s_snap_max_page_x > 0 || s_snap_max_page_y > 0 || s_snap_page_u > 0 || s_snap_page_v > 0 || s_snap_col256_u > 0) {
		int max_px = s_snap_max_page_x;
		int max_py = s_snap_max_page_y;
		int x1 = ((max_px + 1) << 7) - 1;
		if (x1 > 8191) x1 = 8191;
		int y1 = EPIC12_SNAPSHOT_Y + ((max_py + 1) << 7) - 1;
		if (y1 > EPIC12_SNAPSHOT_MAX_Y - 1) y1 = EPIC12_SNAPSHOT_MAX_Y - 1;
		rectangle snap_r(0, x1, EPIC12_SNAPSHOT_Y, y1);
		epic12_gpu_invalidate(snap_r);
	}
	s_snap_page_x = 0;
	s_snap_page_y = 0;
	s_snap_page_u = 0;
	s_snap_page_v = 0;
	s_snap_page_row_h = 0;
	s_snap_col256_u = 0;
	s_snap_max_page_x = 0;
	s_snap_max_page_y = 0;
	s_snap_raster_col_x = 0;
	s_snap_raster_cols = 0;
	s_snap_raster_v = 0;
	memset(epic12_snap_page_compact, 0, sizeof(epic12_snap_page_compact));
}

static inline bool epic12_gpu_snapshot_alloc(int w, int h, int &out_x, int &out_y)
{
	if (w > 512 || h > 256) return false;

	if (w <= 128 && h <= 128) {
		const int aligned_w = (w + 15) & ~15;
		const int aligned_h = (h + 3) & ~3;

		if (s_snap_col256_u > 0) {
			++s_snap_page_x;
			s_snap_col256_u = 0;
		}

		if (s_snap_page_u + aligned_w > 128) {
			s_snap_page_u = 0;
			s_snap_page_v += s_snap_page_row_h;
			s_snap_page_row_h = 0;
		}
		if (s_snap_page_v + aligned_h > 128) {
			s_snap_page_u = 0;
			s_snap_page_v = 0;
			s_snap_page_row_h = 0;
			++s_snap_page_x;
			if (s_snap_page_x >= 64) {
				s_snap_page_x = 0;
				++s_snap_page_y;
			}
		}
		if (s_snap_page_y >= 2) return false;

		out_x = (s_snap_page_x << 7) + s_snap_page_u;
		out_y = EPIC12_SNAPSHOT_Y + (s_snap_page_y << 7) + s_snap_page_v;
		epic12_snap_page_compact[(s_snap_page_y << 6) | s_snap_page_x] = true;

		s_snap_page_u += aligned_w;
		if (aligned_h > s_snap_page_row_h) s_snap_page_row_h = aligned_h;

		if (s_snap_page_x > s_snap_max_page_x) s_snap_max_page_x = s_snap_page_x;
		if (s_snap_page_y > s_snap_max_page_y) s_snap_max_page_y = s_snap_page_y;
		return true;
	}

	// Tall or large staging sprite (w > 128 or h > 128, up to 512x256).
	// If coming from 128x128 cell packing, advance to next column.
	if (s_snap_page_u > 0 || s_snap_page_v > 0 || s_snap_page_y > 0) {
		++s_snap_page_x;
		s_snap_page_u = 0;
		s_snap_page_v = 0;
		s_snap_page_row_h = 0;
		s_snap_page_y = 0;
		s_snap_col256_u = 0;
	}

	if (w <= 128) {
		// Tall sprite (w <= 128, 128 < h <= 256, e.g. 32x224 water slices):
		// Shelf pack horizontally within 128-wide column across full 256 height
		const int aligned_w = (w + 15) & ~15;
		if (s_snap_col256_u + aligned_w > 128) {
			++s_snap_page_x;
			s_snap_col256_u = 0;
		}
		if (s_snap_page_x >= 64) return false;

		out_x = (s_snap_page_x << 7) + s_snap_col256_u;
		out_y = EPIC12_SNAPSHOT_Y;
		s_snap_col256_u += aligned_w;

		if (s_snap_page_x > s_snap_max_page_x) s_snap_max_page_x = s_snap_page_x;
		if (1 > s_snap_max_page_y) s_snap_max_page_y = 1;
		return true;
	}

	// Wide thin raster / scanline strip (w > 128, h <= 4):
	// Pack vertically on a shared set of page-aligned columns across full 256 height.
	// This prevents page exhaustion while eliminating all WAR hazard flushes on bank 768.
	if (w > 128 && h <= 4) {
		const int cols = (w + 127) >> 7;
		const int aligned_h = (h + 3) & ~3;
		if (s_snap_raster_cols != cols || s_snap_raster_v + aligned_h > 256) {
			s_snap_raster_col_x = s_snap_page_x;
			s_snap_raster_cols = cols;
			s_snap_raster_v = 0;
			s_snap_page_x += cols;
		}
		if (s_snap_raster_col_x + cols > 64) return false;

		out_x = s_snap_raster_col_x << 7;
		out_y = EPIC12_SNAPSHOT_Y + s_snap_raster_v;
		s_snap_raster_v += aligned_h;

		const int last_x = s_snap_raster_col_x + cols - 1;
		if (last_x > s_snap_max_page_x) s_snap_max_page_x = last_x;
		const int last_y = (s_snap_raster_v > 128) ? 1 : 0;
		if (last_y > s_snap_max_page_y) s_snap_max_page_y = last_y;
		return true;
	}

	// Wide sprite (w > 128): allocate dedicated page-aligned column(s)
	if (s_snap_col256_u > 0) {
		++s_snap_page_x;
		s_snap_col256_u = 0;
	}

	const int cols = (w + 127) >> 7;
	if (s_snap_page_x + cols > 64) return false;

	out_x = s_snap_page_x << 7;
	out_y = EPIC12_SNAPSHOT_Y;

	const int last_x = s_snap_page_x + cols - 1;
	if (last_x > s_snap_max_page_x) s_snap_max_page_x = last_x;
	const int last_y = (h > 128) ? 1 : 0;
	if (last_y > s_snap_max_page_y) s_snap_max_page_y = last_y;

	s_snap_page_x += cols;
	return true;
}

static void epic12_gpu_flush_bin(int b, Epic12GpuFlushReason reason = EPIC12_GPU_FLUSH_OTHER)
{
	if (!epic12_gpu_count[b]) return;
	++epic12_gpu_flush_reasons[reason];
	bool rendered=false;
#if SALVIA_CV1K_PROBE
	bool probeSteady=epic12_xenos_validated;
	unsigned long long probeStart=salvia_cv1k_tick();
#endif
	bool routeCpu = epic12_gpu_pixels[b] < epic12_gpu_threshold;
#ifdef _XBOX
	if (routeCpu && epic12_gpu_force_bringup && !epic12_xenos_validated && !epic12_xenos_failed) routeCpu=false;
#endif
	if (routeCpu) {
		++epic12_gpu_flush_small_cpu;
#if SALVIA_FBNEO_DIAGNOSTICS
		int sb = epic12_gpu_pixels[b] < 512 ? 0 : (epic12_gpu_pixels[b] < 2048 ? 1 : (epic12_gpu_pixels[b] < 4096 ? 2 : (epic12_gpu_pixels[b] < 8192 ? 3 : 4)));
		++epic12_gpu_diag_small_cpu_buckets[sb];
		if (epic12_gpu_diag_small_cpu_sample_count < 10) {
			int s = epic12_gpu_diag_small_cpu_sample_count++;
			epic12_gpu_diag_small_cpu_samples[s][0] = epic12_gpu_count[b];
			epic12_gpu_diag_small_cpu_samples[s][1] = epic12_gpu_pixels[b];
			epic12_gpu_diag_small_cpu_samples[s][2] = epic12_gpu_bounds[b].min_x;
			epic12_gpu_diag_small_cpu_samples[s][3] = epic12_gpu_bounds[b].max_x;
			epic12_gpu_diag_small_cpu_samples[s][4] = (int)reason;
			epic12_gpu_diag_small_cpu_samples[s][5] = b;
		}
#endif
	} else if (epic12_gpu_render(epic12_gpu_commands[b], epic12_gpu_count[b], epic12_gpu_bounds[b])) {
		rendered=true;
	} else {
		++epic12_gpu_flush_render_fallback;
	}
	if (!rendered) {
#if defined(_XBOX)
		if (epic12_snap_pages) {
			for (int sp = 0; sp < 128; ++sp) {
				if (!epic12_snap_page_compact[sp]) continue;
				int sx = (sp & 63) * 128, sy = EPIC12_SNAPSHOT_Y + (sp >> 6) * 128;
				epic12_gpu_copy_rows(m_bitmaps + (size_t)sy * EPIC12_VRAM_STRIDE + sx, EPIC12_VRAM_STRIDE * sizeof(UINT32),
					epic12_snap_pages + (size_t)sp * 16384, 128 * sizeof(UINT32), 128 * sizeof(UINT32), 128);
			}
		}
#endif
		UINT64 delay = epic12_device_blit_delay;
		for (int i = 0; i < epic12_gpu_count[b]; ++i) epic12_gpu_replay(epic12_gpu_commands[b][i]);
		epic12_device_blit_delay = delay;
#if SALVIA_CV1K_BLIT_PATH_PROBE
		salvia_cv1k_blit_path_current = -1;
#endif
	}
#if SALVIA_CV1K_PROBE
	if (probeStart) {
		unsigned long long probeEnd=salvia_cv1k_tick();
		if (probeEnd) {
			unsigned long long ticks=probeEnd-probeStart;
			if (rendered) {
				if (probeSteady) {
					salvia_cv1k_probe[14]+=ticks; ++salvia_cv1k_probe[15];
					salvia_cv1k_probe[19]+=epic12_gpu_pixels[b];
				}
			} else {
				salvia_cv1k_probe[16]+=ticks; ++salvia_cv1k_probe[17];
				salvia_cv1k_probe[18]+=epic12_gpu_pixels[b];
				unsigned bucket=0;
				while (bucket+1<EPIC12_GPU_REPLAY_BUCKETS &&
				       epic12_gpu_pixels[b]>=epic12_gpu_replay_bucket_px[bucket]) ++bucket;
				salvia_cv1k_probe[24+bucket*3]+=ticks;
				salvia_cv1k_probe[25+bucket*3]+=epic12_gpu_pixels[b];
				++salvia_cv1k_probe[26+bucket*3];
			}
		}
	}
#endif
	epic12_gpu_invalidate(epic12_gpu_bounds[b]);
	epic12_gpu_snapshot_reset();
	epic12_gpu_count[b] = 0;
	epic12_gpu_pixels[b] = 0;
	epic12_gpu_source_count[b] = 0;
	memset(epic12_gpu_source_pages[b],0,sizeof(epic12_gpu_source_pages[b]));
	memset(epic12_gpu_dest_pages[b],0,sizeof(epic12_gpu_dest_pages[b]));
}

static void epic12_gpu_retire_bin0(Epic12GpuFlushReason reason)
{
	epic12_gpu_flush_bin(0, reason);
}

static void epic12_gpu_flush(Epic12GpuFlushReason reason = EPIC12_GPU_FLUSH_OTHER)
{
	epic12_gpu_flush_bin(0, reason);
	if (reason == EPIC12_GPU_FLUSH_END_LIST || reason == EPIC12_GPU_FLUSH_OTHER) {
		epic12_gpu_staging_reset();
	}
}


static inline int epic12_gpu_can_fit(int b, const rectangle &dest, int sx, int sy, int w, int h,
	int px0, int px1, int py0, int py1, unsigned &newPages, int *newPageList, rectangle &merged)
{
	if (!epic12_gpu_count[b]) {
		merged = dest;
		newPages = 0;
		return 0;
	}
	merged = epic12_gpu_bounds[b];
	if (dest.min_x >= merged.min_x && dest.max_x <= merged.max_x &&
	    dest.min_y >= merged.min_y && dest.max_y <= merged.max_y) {
		if (epic12_gpu_count[b] >= 4096) return 1;
	} else {
		if (dest.min_x < merged.min_x) merged.min_x = dest.min_x;
		if (dest.min_y < merged.min_y) merged.min_y = dest.min_y;
		if (dest.max_x > merged.max_x) merged.max_x = dest.max_x;
		if (dest.max_y > merged.max_y) merged.max_y = dest.max_y;

		if (epic12_gpu_count[b] >= 4096) return 1;
		if (merged.max_x - merged.min_x >= 512 || merged.max_y - merged.min_y >= 512)
			return 1;
	}

	bool page_overlap = false;
	if (py0 < 4) {
		if (py0 == py1 && px0 == px1) {
			page_overlap = epic12_gpu_dest_pages[b][(py0 << 6) | px0];
		} else {
			const int max_py = py1 < 3 ? py1 : 3;
			for (int py = py0; py <= max_py; ++py) {
				const int row = py << 6;
				for (int px = px0; px <= px1; ++px) {
					if (epic12_gpu_dest_pages[b][row | px]) {
						page_overlap = true;
						break;
					}
				}
				if (page_overlap) break;
			}
		}
		if (page_overlap && epic12_gpu_intersects(sx, sy, w, h, epic12_gpu_bounds[b])) {
			return 2;
		}
	}

	newPages = 0;
	if (py0 == py1 && px0 == px1) {
		const int page = (py0 << 6) | px0;
		if (!epic12_gpu_source_pages[b][page]) {
			newPageList[0] = page;
			newPages = 1;
		}
	} else {
		for (int py = py0; py <= py1; ++py) {
			const int row = py << 6;
			for (int px = px0; px <= px1; ++px) {
				const int page = row | px;
				if (!epic12_gpu_source_pages[b][page]) {
					if (newPages < 128) {
						newPageList[newPages++] = page;
					} else {
						return 3;
					}
				}
			}
		}
	}
	if (epic12_gpu_source_count[b] + newPages > epic12_gpu_batch_page_capacity())
		return 3;

	return 0;
}

static inline void epic12_gpu_add_to_bin(int b, const rectangle &merged, unsigned newPages, const int *newPageList,
	int px0, int px1, int py0, int py1,
	int sx, int sy, int x, int y, int w, int h, int flipx, int flipy, int transparent,
	int blend, int smode, int dmode, int s_alpha, int d_alpha, const clr_t *tint_clr)
{
	const int dpy0 = y >> 7, dpy1 = (y + h - 1) >> 7;
	const int dpx0 = x >> 7, dpx1 = (x + w - 1) >> 7;
	if (dpy0 == dpy1 && dpx0 == dpx1) {
		epic12_gpu_dest_pages[b][(dpy0 << 6) | dpx0] = true;
	} else {
		for (int dpy = dpy0; dpy <= dpy1; ++dpy) {
			const int row = dpy << 6;
			for (int dpx = dpx0; dpx <= dpx1; ++dpx) {
				epic12_gpu_dest_pages[b][row | dpx] = true;
			}
		}
	}
	if (!epic12_gpu_count[b]) {
		epic12_gpu_bounds[b] = merged;
		epic12_gpu_source_bounds[b] = rectangle(sx, sx + w - 1, sy, sy + h - 1);
		epic12_gpu_add_initial_pages(b, px0, px1, py0, py1);
	} else {
		epic12_gpu_bounds[b] = merged;
		if (sx < epic12_gpu_source_bounds[b].min_x) epic12_gpu_source_bounds[b].min_x = sx;
		if (sy < epic12_gpu_source_bounds[b].min_y) epic12_gpu_source_bounds[b].min_y = sy;
		if (sx + w - 1 > epic12_gpu_source_bounds[b].max_x) epic12_gpu_source_bounds[b].max_x = sx + w - 1;
		if (sy + h - 1 > epic12_gpu_source_bounds[b].max_y) epic12_gpu_source_bounds[b].max_y = sy + h - 1;
		for (unsigned i = 0; i < newPages; ++i) {
			epic12_gpu_source_pages[b][newPageList[i]] = true;
		}
		epic12_gpu_source_count[b] += newPages;
	}
	Epic12GpuCommand &cmd = epic12_gpu_commands[b][epic12_gpu_count[b]++];
	cmd.sx = sx; cmd.sy = sy; cmd.x = x; cmd.y = y; cmd.w = w; cmd.h = h;
	cmd.flipx = !!flipx; cmd.flipy = !!flipy; cmd.transparent = !!transparent;
	cmd.blend = !!blend; cmd.smode = smode; cmd.dmode = dmode; cmd.sa = s_alpha; cmd.da = d_alpha; cmd.tint = *tint_clr;
	const unsigned pixels = (unsigned)(w * h);
	epic12_gpu_pixels[b] += pixels;
	epic12_device_blit_delay += pixels;
}

// Precomputed universal tint tables (64 tints x 32 channel values):
// ARGB32 format: R is at [23:19], G is at [15:11], B is at [7:3].
static UINT32 epic12_gpu_tint_r_lut[64][32];
static UINT32 epic12_gpu_tint_g_lut[64][32];
static UINT32 epic12_gpu_tint_b_lut[64][32];
static bool epic12_gpu_tint_lut_ready = false;

static void epic12_gpu_init_tint_luts()
{
	for (int tint = 0; tint < 64; ++tint) {
		for (int i = 0; i < 32; ++i) {
			epic12_gpu_tint_r_lut[tint][i] = (UINT32)epic12_device_colrtable[i][tint] << 19;
			epic12_gpu_tint_g_lut[tint][i] = (UINT32)epic12_device_colrtable[i][tint] << 11;
			epic12_gpu_tint_b_lut[tint][i] = (UINT32)epic12_device_colrtable[i][tint] << 3;
		}
	}
	epic12_gpu_tint_lut_ready = true;
}

static inline void epic12_staging_rasterize_row(UINT32 *d, const UINT32 *s, int w,
	int flipx, int transparent, bool is_identity_tint,
	const UINT32 *lut_r, const UINT32 *lut_g, const UINT32 *lut_b)
{
	if (transparent) {
		if (is_identity_tint) {
			if (!flipx) {
				int col = 0;
				for (; col <= w - 4; col += 4) {
					UINT32 p0 = s[col + 0];
					UINT32 p1 = s[col + 1];
					UINT32 p2 = s[col + 2];
					UINT32 p3 = s[col + 3];
					UINT32 any_p = (p0 | p1 | p2 | p3) & 0x20000000;
					if (any_p) {
						UINT32 all_p = (p0 & p1 & p2 & p3) & 0x20000000;
						if (all_p) {
							d[col + 0] = p0;
							d[col + 1] = p1;
							d[col + 2] = p2;
							d[col + 3] = p3;
						} else {
							if (p0 & 0x20000000) d[col + 0] = p0;
							if (p1 & 0x20000000) d[col + 1] = p1;
							if (p2 & 0x20000000) d[col + 2] = p2;
							if (p3 & 0x20000000) d[col + 3] = p3;
						}
					}
				}
				for (; col < w; ++col) {
					UINT32 p = s[col];
					if (p & 0x20000000) d[col] = p;
				}
			} else {
				int col = 0;
				for (; col <= w - 4; col += 4) {
					UINT32 p0 = s[-col - 0];
					UINT32 p1 = s[-col - 1];
					UINT32 p2 = s[-col - 2];
					UINT32 p3 = s[-col - 3];
					UINT32 any_p = (p0 | p1 | p2 | p3) & 0x20000000;
					if (any_p) {
						UINT32 all_p = (p0 & p1 & p2 & p3) & 0x20000000;
						if (all_p) {
							d[col + 0] = p0;
							d[col + 1] = p1;
							d[col + 2] = p2;
							d[col + 3] = p3;
						} else {
							if (p0 & 0x20000000) d[col + 0] = p0;
							if (p1 & 0x20000000) d[col + 1] = p1;
							if (p2 & 0x20000000) d[col + 2] = p2;
							if (p3 & 0x20000000) d[col + 3] = p3;
						}
					}
				}
				for (; col < w; ++col) {
					UINT32 p = s[-col];
					if (p & 0x20000000) d[col] = p;
				}
			}
		} else {
			// tinted + transparent
			if (!flipx) {
				int col = 0;
				for (; col <= w - 4; col += 4) {
					UINT32 p0 = s[col + 0];
					UINT32 p1 = s[col + 1];
					UINT32 p2 = s[col + 2];
					UINT32 p3 = s[col + 3];
					UINT32 any_p = (p0 | p1 | p2 | p3) & 0x20000000;
					if (any_p) {
						if (p0 & 0x20000000) d[col + 0] = lut_r[(p0 >> 19) & 0x1f] | lut_g[(p0 >> 11) & 0x1f] | lut_b[(p0 >> 3) & 0x1f] | 0x20000000;
						if (p1 & 0x20000000) d[col + 1] = lut_r[(p1 >> 19) & 0x1f] | lut_g[(p1 >> 11) & 0x1f] | lut_b[(p1 >> 3) & 0x1f] | 0x20000000;
						if (p2 & 0x20000000) d[col + 2] = lut_r[(p2 >> 19) & 0x1f] | lut_g[(p2 >> 11) & 0x1f] | lut_b[(p2 >> 3) & 0x1f] | 0x20000000;
						if (p3 & 0x20000000) d[col + 3] = lut_r[(p3 >> 19) & 0x1f] | lut_g[(p3 >> 11) & 0x1f] | lut_b[(p3 >> 3) & 0x1f] | 0x20000000;
					}
				}
				for (; col < w; ++col) {
					UINT32 p = s[col];
					if (p & 0x20000000) d[col] = lut_r[(p >> 19) & 0x1f] | lut_g[(p >> 11) & 0x1f] | lut_b[(p >> 3) & 0x1f] | 0x20000000;
				}
			} else {
				int col = 0;
				for (; col <= w - 4; col += 4) {
					UINT32 p0 = s[-col - 0];
					UINT32 p1 = s[-col - 1];
					UINT32 p2 = s[-col - 2];
					UINT32 p3 = s[-col - 3];
					UINT32 any_p = (p0 | p1 | p2 | p3) & 0x20000000;
					if (any_p) {
						if (p0 & 0x20000000) d[col + 0] = lut_r[(p0 >> 19) & 0x1f] | lut_g[(p0 >> 11) & 0x1f] | lut_b[(p0 >> 3) & 0x1f] | 0x20000000;
						if (p1 & 0x20000000) d[col + 1] = lut_r[(p1 >> 19) & 0x1f] | lut_g[(p1 >> 11) & 0x1f] | lut_b[(p1 >> 3) & 0x1f] | 0x20000000;
						if (p2 & 0x20000000) d[col + 2] = lut_r[(p2 >> 19) & 0x1f] | lut_g[(p2 >> 11) & 0x1f] | lut_b[(p2 >> 3) & 0x1f] | 0x20000000;
						if (p3 & 0x20000000) d[col + 3] = lut_r[(p3 >> 19) & 0x1f] | lut_g[(p3 >> 11) & 0x1f] | lut_b[(p3 >> 3) & 0x1f] | 0x20000000;
					}
				}
				for (; col < w; ++col) {
					UINT32 p = s[-col];
					if (p & 0x20000000) d[col] = lut_r[(p >> 19) & 0x1f] | lut_g[(p >> 11) & 0x1f] | lut_b[(p >> 3) & 0x1f] | 0x20000000;
				}
			}
		}
	} else {
		// !transparent (opaque copy)
		if (is_identity_tint) {
			if (!flipx) {
				if ((((uintptr_t)d | (uintptr_t)s) & 7) == 0) {
					if (w == 16) {
						const UINT64 *s64 = (const UINT64*)s;
						UINT64 *d64 = (UINT64*)d;
						d64[0] = s64[0]; d64[1] = s64[1]; d64[2] = s64[2]; d64[3] = s64[3];
						d64[4] = s64[4]; d64[5] = s64[5]; d64[6] = s64[6]; d64[7] = s64[7];
					} else if (w == 8) {
						const UINT64 *s64 = (const UINT64*)s;
						UINT64 *d64 = (UINT64*)d;
						d64[0] = s64[0]; d64[1] = s64[1]; d64[2] = s64[2]; d64[3] = s64[3];
					} else if (w == 4) {
						const UINT64 *s64 = (const UINT64*)s;
						UINT64 *d64 = (UINT64*)d;
						d64[0] = s64[0]; d64[1] = s64[1];
					} else {
						const UINT64 *s64 = (const UINT64*)s;
						UINT64 *d64 = (UINT64*)d;
						int col = 0;
						const int count64 = w >> 1;
						for (; col < count64; ++col) d64[col] = s64[col];
						if (w & 1) d[w - 1] = s[w - 1];
					}
				} else {
					for (int col = 0; col < w; ++col) d[col] = s[col];
				}
			} else {
				for (int col = 0; col < w; ++col) d[col] = s[-col];
			}
		} else {
			if (!flipx) {
				int col = 0;
				for (; col <= w - 4; col += 4) {
					UINT32 p0 = s[col + 0], p1 = s[col + 1], p2 = s[col + 2], p3 = s[col + 3];
					d[col + 0] = lut_r[(p0 >> 19) & 0x1f] | lut_g[(p0 >> 11) & 0x1f] | lut_b[(p0 >> 3) & 0x1f] | (p0 & 0x20000000);
					d[col + 1] = lut_r[(p1 >> 19) & 0x1f] | lut_g[(p1 >> 11) & 0x1f] | lut_b[(p1 >> 3) & 0x1f] | (p1 & 0x20000000);
					d[col + 2] = lut_r[(p2 >> 19) & 0x1f] | lut_g[(p2 >> 11) & 0x1f] | lut_b[(p2 >> 3) & 0x1f] | (p2 & 0x20000000);
					d[col + 3] = lut_r[(p3 >> 19) & 0x1f] | lut_g[(p3 >> 11) & 0x1f] | lut_b[(p3 >> 3) & 0x1f] | (p3 & 0x20000000);
				}
				for (; col < w; ++col) {
					UINT32 p = s[col];
					d[col] = lut_r[(p >> 19) & 0x1f] | lut_g[(p >> 11) & 0x1f] | lut_b[(p >> 3) & 0x1f] | (p & 0x20000000);
				}
			} else {
				for (int col = 0; col < w; ++col) {
					UINT32 p = s[-col];
					d[col] = lut_r[(p >> 19) & 0x1f] | lut_g[(p >> 11) & 0x1f] | lut_b[(p >> 3) & 0x1f] | (p & 0x20000000);
				}
			}
		}
	}
}

static inline void epic12_staging_write_trans4(UINT32 *d, const UINT32 *s)
{
	UINT32 p0 = s[0], p1 = s[1], p2 = s[2], p3 = s[3];
	UINT32 any_p = (p0 | p1 | p2 | p3) & 0x20000000;
	if (any_p) {
		UINT32 all_p = (p0 & p1 & p2 & p3) & 0x20000000;
		if (all_p && ((((uintptr_t)d | (uintptr_t)s) & 7) == 0)) {
			const UINT64 *s64 = (const UINT64*)s;
			UINT64 *d64 = (UINT64*)d;
			d64[0] = s64[0];
			d64[1] = s64[1];
		} else {
			if (p0 & 0x20000000) d[0] = p0;
			if (p1 & 0x20000000) d[1] = p1;
			if (p2 & 0x20000000) d[2] = p2;
			if (p3 & 0x20000000) d[3] = p3;
		}
	}
}

static inline UINT32 epic12_tint63_pixel(UINT32 p)
{
	const UINT32 hi = p & 0x00808080;
	const UINT32 sat = (hi << 1) - (hi >> 4);
	const UINT32 doubled = (p << 1) & 0x00f8f8f8;
	return (p & 0x20000000) | doubled | sat;
}

static inline UINT64 epic12_tint63_2pix(UINT64 s)
{
	const UINT64 hi = s & 0x0080808000808080ULL;
	const UINT64 sat = (hi << 1) - (hi >> 4);
	const UINT64 doubled = (s << 1) & 0x00f8f8f800f8f8f8ULL;
	return (s & 0x2000000020000000ULL) | doubled | sat;
}

static inline void epic12_staging_write_tint63_trans4(UINT32 *d, const UINT32 *s)
{
	UINT32 p0 = s[0], p1 = s[1], p2 = s[2], p3 = s[3];
	UINT32 any_p = (p0 | p1 | p2 | p3) & 0x20000000;
	if (any_p) {
		UINT32 all_p = (p0 & p1 & p2 & p3) & 0x20000000;
		if (all_p && ((((uintptr_t)d | (uintptr_t)s) & 7) == 0)) {
			const UINT64 *s64 = (const UINT64*)s;
			UINT64 *d64 = (UINT64*)d;
			d64[0] = epic12_tint63_2pix(s64[0]);
			d64[1] = epic12_tint63_2pix(s64[1]);
		} else {
			if (p0 & 0x20000000) d[0] = epic12_tint63_pixel(p0);
			if (p1 & 0x20000000) d[1] = epic12_tint63_pixel(p1);
			if (p2 & 0x20000000) d[2] = epic12_tint63_pixel(p2);
			if (p3 & 0x20000000) d[3] = epic12_tint63_pixel(p3);
		}
	}
}

static inline void epic12_staging_write_tint4(UINT32 *d, const UINT32 *s,
	const UINT32 *lut_r, const UINT32 *lut_g, const UINT32 *lut_b)
{
	UINT32 p0 = s[0], p1 = s[1], p2 = s[2], p3 = s[3];
	UINT32 r0 = lut_r[(p0 >> 19) & 0x1f] | lut_g[(p0 >> 11) & 0x1f] | lut_b[(p0 >> 3) & 0x1f] | (p0 & 0x20000000);
	UINT32 r1 = lut_r[(p1 >> 19) & 0x1f] | lut_g[(p1 >> 11) & 0x1f] | lut_b[(p1 >> 3) & 0x1f] | (p1 & 0x20000000);
	UINT32 r2 = lut_r[(p2 >> 19) & 0x1f] | lut_g[(p2 >> 11) & 0x1f] | lut_b[(p2 >> 3) & 0x1f] | (p2 & 0x20000000);
	UINT32 r3 = lut_r[(p3 >> 19) & 0x1f] | lut_g[(p3 >> 11) & 0x1f] | lut_b[(p3 >> 3) & 0x1f] | (p3 & 0x20000000);
	if ((((uintptr_t)d) & 7) == 0) {
		UINT64 *d64 = (UINT64*)d;
		d64[0] = ((UINT64)r0 << 32) | (UINT64)r1;
		d64[1] = ((UINT64)r2 << 32) | (UINT64)r3;
	} else {
		d[0] = r0; d[1] = r1; d[2] = r2; d[3] = r3;
	}
}

static inline void epic12_staging_write_tint_trans4(UINT32 *d, const UINT32 *s,
	const UINT32 *lut_r, const UINT32 *lut_g, const UINT32 *lut_b)
{
	UINT32 p0 = s[0], p1 = s[1], p2 = s[2], p3 = s[3];
	UINT32 any_p = (p0 | p1 | p2 | p3) & 0x20000000;
	if (any_p) {
		if (p0 & 0x20000000) d[0] = lut_r[(p0 >> 19) & 0x1f] | lut_g[(p0 >> 11) & 0x1f] | lut_b[(p0 >> 3) & 0x1f] | 0x20000000;
		if (p1 & 0x20000000) d[1] = lut_r[(p1 >> 19) & 0x1f] | lut_g[(p1 >> 11) & 0x1f] | lut_b[(p1 >> 3) & 0x1f] | 0x20000000;
		if (p2 & 0x20000000) d[2] = lut_r[(p2 >> 19) & 0x1f] | lut_g[(p2 >> 11) & 0x1f] | lut_b[(p2 >> 3) & 0x1f] | 0x20000000;
		if (p3 & 0x20000000) d[3] = lut_r[(p3 >> 19) & 0x1f] | lut_g[(p3 >> 11) & 0x1f] | lut_b[(p3 >> 3) & 0x1f] | 0x20000000;
	}
}

static inline void epic12_staging_rasterize_blit_core(UINT32 *d_row, const UINT32 *s_row, int dimx, int dimy, int s_step,
	int flipx, int transparent, int tint_mode,
	const UINT32 *lut_r, const UINT32 *lut_g, const UINT32 *lut_b, bool no_overlap)
{
#ifdef _XBOX
	if (dimy > 0) __dcbt(0, s_row);
#endif
	if (!transparent && tint_mode == 0 && !flipx) {
#ifdef _XBOX
		if (dimx >= 16) {
			for (int r = 0; r < dimy; ++r) {
				if (r + 4 < dimy) {
					const UINT32 *pf = s_row + (size_t)4 * s_step;
					for (int p = 0; p < dimx * 4; p += 128) __dcbt(p, pf);
				}
				int col = 0;
				while (col < dimx && (((uintptr_t)(d_row + col)) & 15) != 0) {
					d_row[col] = s_row[col];
					++col;
				}
				const bool src_aligned = ((((uintptr_t)(s_row + col)) & 15) == 0);
				const int to128 = (int)((128u - ((uintptr_t)(d_row + col) & 127u)) & 127u) >> 2;
				if (no_overlap && (dimx - col - to128) >= 32) {
					for (int k = 0; k < to128; k += 4, col += 4) {
						__vector4 v = src_aligned ? __lvx(s_row + col, 0)
						                          : __loadunalignedvector((const unsigned int*)(s_row + col));
						__stvx(v, d_row + col, 0);
					}
					if (src_aligned) {
						for (; col <= dimx - 32; col += 32) {
							__vector4 v0 = __lvx(s_row + col, 0),  v1 = __lvx(s_row + col, 16);
							__vector4 v2 = __lvx(s_row + col, 32), v3 = __lvx(s_row + col, 48);
							__vector4 v4 = __lvx(s_row + col, 64), v5 = __lvx(s_row + col, 80);
							__vector4 v6 = __lvx(s_row + col, 96), v7 = __lvx(s_row + col, 112);
							__dcbz128(0, d_row + col);
							__stvx(v0, d_row + col, 0);  __stvx(v1, d_row + col, 16);
							__stvx(v2, d_row + col, 32); __stvx(v3, d_row + col, 48);
							__stvx(v4, d_row + col, 64); __stvx(v5, d_row + col, 80);
							__stvx(v6, d_row + col, 96); __stvx(v7, d_row + col, 112);
						}
					} else {
						for (; col <= dimx - 32; col += 32) {
							__vector4 v0 = __loadunalignedvector((const unsigned int*)(s_row + col));
							__vector4 v1 = __loadunalignedvector((const unsigned int*)(s_row + col + 4));
							__vector4 v2 = __loadunalignedvector((const unsigned int*)(s_row + col + 8));
							__vector4 v3 = __loadunalignedvector((const unsigned int*)(s_row + col + 12));
							__vector4 v4 = __loadunalignedvector((const unsigned int*)(s_row + col + 16));
							__vector4 v5 = __loadunalignedvector((const unsigned int*)(s_row + col + 20));
							__vector4 v6 = __loadunalignedvector((const unsigned int*)(s_row + col + 24));
							__vector4 v7 = __loadunalignedvector((const unsigned int*)(s_row + col + 28));
							__dcbz128(0, d_row + col);
							__stvx(v0, d_row + col, 0);  __stvx(v1, d_row + col, 16);
							__stvx(v2, d_row + col, 32); __stvx(v3, d_row + col, 48);
							__stvx(v4, d_row + col, 64); __stvx(v5, d_row + col, 80);
							__stvx(v6, d_row + col, 96); __stvx(v7, d_row + col, 112);
						}
					}
				}
				if (src_aligned) {
					for (; col <= dimx - 16; col += 16) {
						__vector4 v0 = __lvx(s_row + col, 0),  v1 = __lvx(s_row + col, 16);
						__vector4 v2 = __lvx(s_row + col, 32), v3 = __lvx(s_row + col, 48);
						__stvx(v0, d_row + col, 0);  __stvx(v1, d_row + col, 16);
						__stvx(v2, d_row + col, 32); __stvx(v3, d_row + col, 48);
					}
					for (; col <= dimx - 4; col += 4) __stvx(__lvx(s_row + col, 0), d_row + col, 0);
				} else {
					for (; col <= dimx - 4; col += 4)
						__stvx(__loadunalignedvector((const unsigned int*)(s_row + col)), d_row + col, 0);
				}
				for (; col < dimx; ++col) d_row[col] = s_row[col];
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
#endif
		if ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0) {
			if (dimx == 8) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					d64[0] = w0; d64[1] = w1; d64[2] = w2; d64[3] = w3;
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			if (dimx == 4) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1];
					d64[0] = w0; d64[1] = w1;
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			const int count64 = dimx >> 1;
			const bool odd = (dimx & 1) != 0;
			for (int r = 0; r < dimy; ++r) {
#ifdef _XBOX
				if (r + 2 < dimy) { __dcbt(0, s_row + 2 * s_step); if (dimx > 32) __dcbt(128, s_row + 2 * s_step); }
#endif
				const UINT64 *s64 = (const UINT64*)s_row;
				UINT64 *d64 = (UINT64*)d_row;
				int col = 0;
				for (; col <= count64 - 16; col += 16) {
					UINT64 v0 = s64[col + 0], v1 = s64[col + 1], v2 = s64[col + 2], v3 = s64[col + 3];
					UINT64 v4 = s64[col + 4], v5 = s64[col + 5], v6 = s64[col + 6], v7 = s64[col + 7];
					UINT64 v8 = s64[col + 8], v9 = s64[col + 9], v10 = s64[col + 10], v11 = s64[col + 11];
					UINT64 v12 = s64[col + 12], v13 = s64[col + 13], v14 = s64[col + 14], v15 = s64[col + 15];
#ifdef _XBOX
					if ((((uintptr_t)(d64 + col)) & 127) == 0 && d_row != s_row) __dcbz128(0, d64 + col);
#endif
					d64[col + 0] = v0; d64[col + 1] = v1; d64[col + 2] = v2; d64[col + 3] = v3;
					d64[col + 4] = v4; d64[col + 5] = v5; d64[col + 6] = v6; d64[col + 7] = v7;
					d64[col + 8] = v8; d64[col + 9] = v9; d64[col + 10] = v10; d64[col + 11] = v11;
					d64[col + 12] = v12; d64[col + 13] = v13; d64[col + 14] = v14; d64[col + 15] = v15;
				}
				for (; col <= count64 - 4; col += 4) {
					UINT64 w0 = s64[col + 0], w1 = s64[col + 1], w2 = s64[col + 2], w3 = s64[col + 3];
					d64[col + 0] = w0; d64[col + 1] = w1; d64[col + 2] = w2; d64[col + 3] = w3;
				}
				for (; col < count64; ++col) d64[col] = s64[col];
				if (odd) d_row[dimx - 1] = s_row[dimx - 1];
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		for (int r = 0; r < dimy; ++r) {
			int col = 0;
			for (; col <= dimx - 4; col += 4) {
				UINT32 p0 = s_row[col + 0], p1 = s_row[col + 1], p2 = s_row[col + 2], p3 = s_row[col + 3];
				d_row[col + 0] = p0; d_row[col + 1] = p1; d_row[col + 2] = p2; d_row[col + 3] = p3;
			}
			for (; col < dimx; ++col) d_row[col] = s_row[col];
			d_row += EPIC12_VRAM_STRIDE;
			s_row += s_step;
		}
		return;
	}

	if (!transparent && tint_mode == 1 && !flipx) {
		if ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0) {
			if (dimx == 16) {
				for (int r = 0; r < dimy; ++r) {
#ifdef _XBOX
					if (r + 2 < dimy) __dcbt(0, s_row + 2 * s_step);
#endif
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					UINT64 w4 = s64[4], w5 = s64[5], w6 = s64[6], w7 = s64[7];
					d64[0] = epic12_tint63_2pix(w0);
					d64[1] = epic12_tint63_2pix(w1);
					d64[2] = epic12_tint63_2pix(w2);
					d64[3] = epic12_tint63_2pix(w3);
					d64[4] = epic12_tint63_2pix(w4);
					d64[5] = epic12_tint63_2pix(w5);
					d64[6] = epic12_tint63_2pix(w6);
					d64[7] = epic12_tint63_2pix(w7);
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			if (dimx == 8) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					d64[0] = epic12_tint63_2pix(w0);
					d64[1] = epic12_tint63_2pix(w1);
					d64[2] = epic12_tint63_2pix(w2);
					d64[3] = epic12_tint63_2pix(w3);
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			if (dimx == 4) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1];
					d64[0] = epic12_tint63_2pix(w0);
					d64[1] = epic12_tint63_2pix(w1);
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
#ifdef _XBOX
			if (dimx >= 16 && (((uintptr_t)d_row | (uintptr_t)s_row) & 15) == 0) {
				static const __declspec(align(16)) UINT32 k_f8[4] = { 0x00f8f8f8U, 0x00f8f8f8U, 0x00f8f8f8U, 0x00f8f8f8U };
				static const __declspec(align(16)) UINT32 k_20[4] = { 0x20000000U, 0x20000000U, 0x20000000U, 0x20000000U };
				const __vector4 vf8 = __lvx(k_f8, 0);
				const __vector4 v20 = __lvx(k_20, 0);
				for (int r = 0; r < dimy; ++r) {
					if (r + 4 < dimy) {
						const UINT32 *pf = s_row + (size_t)4 * s_step;
						for (int p = 0; p < dimx * 4; p += 128) __dcbt(p, pf);
					}
					int col = 0;
					const int to128 = (int)((128u - ((uintptr_t)d_row & 127u)) & 127u) >> 2;
					if (no_overlap && (dimx - to128) >= 32) {
						for (; col < to128; col += 4) {
							__vector4 s0 = __lvx(s_row + col, 0);
							__stvx(__vor(__vand(__vaddubs(s0, s0), vf8), __vand(s0, v20)), d_row + col, 0);
						}
						for (; col <= dimx - 32; col += 32) {
							__vector4 s0 = __lvx(s_row + col, 0),  s1 = __lvx(s_row + col, 16);
							__vector4 s2 = __lvx(s_row + col, 32), s3 = __lvx(s_row + col, 48);
							__vector4 s4 = __lvx(s_row + col, 64), s5 = __lvx(s_row + col, 80);
							__vector4 s6 = __lvx(s_row + col, 96), s7 = __lvx(s_row + col, 112);
							__vector4 d0 = __vor(__vand(__vaddubs(s0, s0), vf8), __vand(s0, v20));
							__vector4 d1 = __vor(__vand(__vaddubs(s1, s1), vf8), __vand(s1, v20));
							__vector4 d2 = __vor(__vand(__vaddubs(s2, s2), vf8), __vand(s2, v20));
							__vector4 d3 = __vor(__vand(__vaddubs(s3, s3), vf8), __vand(s3, v20));
							__vector4 d4 = __vor(__vand(__vaddubs(s4, s4), vf8), __vand(s4, v20));
							__vector4 d5 = __vor(__vand(__vaddubs(s5, s5), vf8), __vand(s5, v20));
							__vector4 d6 = __vor(__vand(__vaddubs(s6, s6), vf8), __vand(s6, v20));
							__vector4 d7 = __vor(__vand(__vaddubs(s7, s7), vf8), __vand(s7, v20));
							__dcbz128(0, d_row + col);
							__stvx(d0, d_row + col, 0);  __stvx(d1, d_row + col, 16);
							__stvx(d2, d_row + col, 32); __stvx(d3, d_row + col, 48);
							__stvx(d4, d_row + col, 64); __stvx(d5, d_row + col, 80);
							__stvx(d6, d_row + col, 96); __stvx(d7, d_row + col, 112);
						}
					}
					for (; col <= dimx - 16; col += 16) {
						__vector4 s0 = __lvx(s_row + col, 0),  s1 = __lvx(s_row + col, 16);
						__vector4 s2 = __lvx(s_row + col, 32), s3 = __lvx(s_row + col, 48);
						__vector4 d0 = __vor(__vand(__vaddubs(s0, s0), vf8), __vand(s0, v20));
						__vector4 d1 = __vor(__vand(__vaddubs(s1, s1), vf8), __vand(s1, v20));
						__vector4 d2 = __vor(__vand(__vaddubs(s2, s2), vf8), __vand(s2, v20));
						__vector4 d3 = __vor(__vand(__vaddubs(s3, s3), vf8), __vand(s3, v20));
						__stvx(d0, d_row + col, 0);  __stvx(d1, d_row + col, 16);
						__stvx(d2, d_row + col, 32); __stvx(d3, d_row + col, 48);
					}
					for (; col <= dimx - 4; col += 4) {
						__vector4 s0 = __lvx(s_row + col, 0);
						__stvx(__vor(__vand(__vaddubs(s0, s0), vf8), __vand(s0, v20)), d_row + col, 0);
					}
					for (; col < dimx; ++col) d_row[col] = epic12_tint63_pixel(s_row[col]);
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
#endif
			const int count64 = dimx >> 1;
			const bool odd = (dimx & 1) != 0;
			for (int r = 0; r < dimy; ++r) {
				const UINT64 *s64 = (const UINT64*)s_row;
				UINT64 *d64 = (UINT64*)d_row;
				int col = 0;
				for (; col <= count64 - 4; col += 4) {
					UINT64 w0 = s64[col + 0], w1 = s64[col + 1], w2 = s64[col + 2], w3 = s64[col + 3];
					d64[col + 0] = epic12_tint63_2pix(w0);
					d64[col + 1] = epic12_tint63_2pix(w1);
					d64[col + 2] = epic12_tint63_2pix(w2);
					d64[col + 3] = epic12_tint63_2pix(w3);
				}
				for (; col < count64; ++col) {
					d64[col] = epic12_tint63_2pix(s64[col]);
				}
				if (odd) d_row[dimx - 1] = epic12_tint63_pixel(s_row[dimx - 1]);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		for (int r = 0; r < dimy; ++r) {
			for (int col = 0; col < dimx; ++col) d_row[col] = epic12_tint63_pixel(s_row[col]);
			d_row += EPIC12_VRAM_STRIDE;
			s_row += s_step;
		}
		return;
	}

	if (!transparent && tint_mode == 2 && !flipx) {
		if ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0) {
			if (dimx == 8) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					d64[0] = w0 & 0x2000000020000000ULL;
					d64[1] = w1 & 0x2000000020000000ULL;
					d64[2] = w2 & 0x2000000020000000ULL;
					d64[3] = w3 & 0x2000000020000000ULL;
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			if (dimx == 16) {
				for (int r = 0; r < dimy; ++r) {
#ifdef _XBOX
					if (r + 2 < dimy) __dcbt(0, s_row + 2 * s_step);
#endif
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					UINT64 w4 = s64[4], w5 = s64[5], w6 = s64[6], w7 = s64[7];
					d64[0] = w0 & 0x2000000020000000ULL;
					d64[1] = w1 & 0x2000000020000000ULL;
					d64[2] = w2 & 0x2000000020000000ULL;
					d64[3] = w3 & 0x2000000020000000ULL;
					d64[4] = w4 & 0x2000000020000000ULL;
					d64[5] = w5 & 0x2000000020000000ULL;
					d64[6] = w6 & 0x2000000020000000ULL;
					d64[7] = w7 & 0x2000000020000000ULL;
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
#ifdef _XBOX
			if (dimx >= 16 && (((uintptr_t)d_row | (uintptr_t)s_row) & 15) == 0) {
				static const __declspec(align(16)) UINT32 k_20[4] = { 0x20000000U, 0x20000000U, 0x20000000U, 0x20000000U };
				const __vector4 v20 = __lvx(k_20, 0);
				for (int r = 0; r < dimy; ++r) {
					if (r + 4 < dimy) {
						const UINT32 *pf = s_row + (size_t)4 * s_step;
						for (int p = 0; p < dimx * 4; p += 128) __dcbt(p, pf);
					}
					int col = 0;
					const int to128 = (int)((128u - ((uintptr_t)d_row & 127u)) & 127u) >> 2;
					if (no_overlap && (dimx - to128) >= 32) {
						for (; col < to128; col += 4) {
							__vector4 v0 = __lvx(s_row + col, 0);
							__stvx(__vand(v0, v20), d_row + col, 0);
						}
						for (; col <= dimx - 32; col += 32) {
							__vector4 v0 = __lvx(s_row + col, 0),  v1 = __lvx(s_row + col, 16);
							__vector4 v2 = __lvx(s_row + col, 32), v3 = __lvx(s_row + col, 48);
							__vector4 v4 = __lvx(s_row + col, 64), v5 = __lvx(s_row + col, 80);
							__vector4 v6 = __lvx(s_row + col, 96), v7 = __lvx(s_row + col, 112);
							__dcbz128(0, d_row + col);
							__stvx(__vand(v0, v20), d_row + col, 0);  __stvx(__vand(v1, v20), d_row + col, 16);
							__stvx(__vand(v2, v20), d_row + col, 32); __stvx(__vand(v3, v20), d_row + col, 48);
							__stvx(__vand(v4, v20), d_row + col, 64); __stvx(__vand(v5, v20), d_row + col, 80);
							__stvx(__vand(v6, v20), d_row + col, 96); __stvx(__vand(v7, v20), d_row + col, 112);
						}
					}
					for (; col <= dimx - 16; col += 16) {
						__vector4 v0 = __lvx(s_row + col, 0),  v1 = __lvx(s_row + col, 16);
						__vector4 v2 = __lvx(s_row + col, 32), v3 = __lvx(s_row + col, 48);
						__stvx(__vand(v0, v20), d_row + col, 0);  __stvx(__vand(v1, v20), d_row + col, 16);
						__stvx(__vand(v2, v20), d_row + col, 32); __stvx(__vand(v3, v20), d_row + col, 48);
					}
					for (; col <= dimx - 4; col += 4) {
						__vector4 v0 = __lvx(s_row + col, 0);
						__stvx(__vand(v0, v20), d_row + col, 0);
					}
					for (; col < dimx; ++col) d_row[col] = s_row[col] & 0x20000000U;
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
#endif
			const int count64 = dimx >> 1;
			const bool odd = (dimx & 1) != 0;
			for (int r = 0; r < dimy; ++r) {
#ifdef _XBOX
				if (r + 2 < dimy) { __dcbt(0, s_row + 2 * s_step); if (dimx > 32) __dcbt(128, s_row + 2 * s_step); }
#endif
				const UINT64 *s64 = (const UINT64*)s_row;
				UINT64 *d64 = (UINT64*)d_row;
				int col = 0;
				for (; col <= count64 - 8; col += 8) {
					UINT64 w0 = s64[col + 0], w1 = s64[col + 1], w2 = s64[col + 2], w3 = s64[col + 3];
					UINT64 w4 = s64[col + 4], w5 = s64[col + 5], w6 = s64[col + 6], w7 = s64[col + 7];
					d64[col + 0] = w0 & 0x2000000020000000ULL;
					d64[col + 1] = w1 & 0x2000000020000000ULL;
					d64[col + 2] = w2 & 0x2000000020000000ULL;
					d64[col + 3] = w3 & 0x2000000020000000ULL;
					d64[col + 4] = w4 & 0x2000000020000000ULL;
					d64[col + 5] = w5 & 0x2000000020000000ULL;
					d64[col + 6] = w6 & 0x2000000020000000ULL;
					d64[col + 7] = w7 & 0x2000000020000000ULL;
				}
				for (; col <= count64 - 4; col += 4) {
					UINT64 w0 = s64[col + 0], w1 = s64[col + 1], w2 = s64[col + 2], w3 = s64[col + 3];
					d64[col + 0] = w0 & 0x2000000020000000ULL;
					d64[col + 1] = w1 & 0x2000000020000000ULL;
					d64[col + 2] = w2 & 0x2000000020000000ULL;
					d64[col + 3] = w3 & 0x2000000020000000ULL;
				}
				for (; col < count64; ++col) {
					d64[col] = s64[col] & 0x2000000020000000ULL;
				}
				if (odd) d_row[dimx - 1] = s_row[dimx - 1] & 0x20000000;
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		for (int r = 0; r < dimy; ++r) {
			int col = 0;
			for (; col <= dimx - 4; col += 4) {
				UINT32 p0 = s_row[col + 0], p1 = s_row[col + 1], p2 = s_row[col + 2], p3 = s_row[col + 3];
				d_row[col + 0] = p0 & 0x20000000;
				d_row[col + 1] = p1 & 0x20000000;
				d_row[col + 2] = p2 & 0x20000000;
				d_row[col + 3] = p3 & 0x20000000;
			}
			for (; col < dimx; ++col) d_row[col] = s_row[col] & 0x20000000;
			d_row += EPIC12_VRAM_STRIDE;
			s_row += s_step;
		}
		return;
	}

	if (transparent && tint_mode == 0 && !flipx) {
		if (dimx == 16) {
			if ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0) {
				for (int r = 0; r < dimy; ++r) {
#ifdef _XBOX
					if (r + 2 < dimy) __dcbt(0, s_row + 2 * s_step);
#endif
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					UINT64 w4 = s64[4], w5 = s64[5], w6 = s64[6], w7 = s64[7];
					UINT64 all_bits = w0 & w1 & w2 & w3 & w4 & w5 & w6 & w7;
					if ((all_bits & 0x2000000020000000ULL) == 0x2000000020000000ULL) {
						d64[0] = w0; d64[1] = w1; d64[2] = w2; d64[3] = w3;
						d64[4] = w4; d64[5] = w5; d64[6] = w6; d64[7] = w7;
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					UINT64 any_bits = w0 | w1 | w2 | w3 | w4 | w5 | w6 | w7;
					if ((any_bits & 0x2000000020000000ULL) == 0) {
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					epic12_staging_write_trans4(d_row, s_row);
					epic12_staging_write_trans4(d_row + 4, s_row + 4);
					epic12_staging_write_trans4(d_row + 8, s_row + 8);
					epic12_staging_write_trans4(d_row + 12, s_row + 12);
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_trans4(d_row, s_row);
				epic12_staging_write_trans4(d_row + 4, s_row + 4);
				epic12_staging_write_trans4(d_row + 8, s_row + 8);
				epic12_staging_write_trans4(d_row + 12, s_row + 12);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		if (dimx == 8) {
			if ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					UINT64 all_bits = w0 & w1 & w2 & w3;
					if ((all_bits & 0x2000000020000000ULL) == 0x2000000020000000ULL) {
						d64[0] = w0; d64[1] = w1; d64[2] = w2; d64[3] = w3;
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					UINT64 any_bits = w0 | w1 | w2 | w3;
					if ((any_bits & 0x2000000020000000ULL) == 0) {
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					epic12_staging_write_trans4(d_row, s_row);
					epic12_staging_write_trans4(d_row + 4, s_row + 4);
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_trans4(d_row, s_row);
				epic12_staging_write_trans4(d_row + 4, s_row + 4);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		if (dimx == 4) {
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_trans4(d_row, s_row);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		for (int r = 0; r < dimy; ++r) {
			int col = 0;
			for (; col <= dimx - 4; col += 4) {
				epic12_staging_write_trans4(d_row + col, s_row + col);
			}
			for (; col < dimx; ++col) {
				UINT32 p = s_row[col];
				if (p & 0x20000000) d_row[col] = p;
			}
			d_row += EPIC12_VRAM_STRIDE;
			s_row += s_step;
		}
		return;
	}

	if (transparent && tint_mode == 1 && !flipx) {
		if (dimx == 16) {
			if ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					UINT64 w4 = s64[4], w5 = s64[5], w6 = s64[6], w7 = s64[7];
					UINT64 all_bits = w0 & w1 & w2 & w3 & w4 & w5 & w6 & w7;
					if ((all_bits & 0x2000000020000000ULL) == 0x2000000020000000ULL) {
						d64[0] = epic12_tint63_2pix(w0); d64[1] = epic12_tint63_2pix(w1);
						d64[2] = epic12_tint63_2pix(w2); d64[3] = epic12_tint63_2pix(w3);
						d64[4] = epic12_tint63_2pix(w4); d64[5] = epic12_tint63_2pix(w5);
						d64[6] = epic12_tint63_2pix(w6); d64[7] = epic12_tint63_2pix(w7);
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					UINT64 any_bits = w0 | w1 | w2 | w3 | w4 | w5 | w6 | w7;
					if ((any_bits & 0x2000000020000000ULL) == 0) {
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					epic12_staging_write_tint63_trans4(d_row, s_row);
					epic12_staging_write_tint63_trans4(d_row + 4, s_row + 4);
					epic12_staging_write_tint63_trans4(d_row + 8, s_row + 8);
					epic12_staging_write_tint63_trans4(d_row + 12, s_row + 12);
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_tint63_trans4(d_row, s_row);
				epic12_staging_write_tint63_trans4(d_row + 4, s_row + 4);
				epic12_staging_write_tint63_trans4(d_row + 8, s_row + 8);
				epic12_staging_write_tint63_trans4(d_row + 12, s_row + 12);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		if (dimx == 8) {
			if ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					UINT64 all_bits = w0 & w1 & w2 & w3;
					if ((all_bits & 0x2000000020000000ULL) == 0x2000000020000000ULL) {
						d64[0] = epic12_tint63_2pix(w0); d64[1] = epic12_tint63_2pix(w1);
						d64[2] = epic12_tint63_2pix(w2); d64[3] = epic12_tint63_2pix(w3);
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					UINT64 any_bits = w0 | w1 | w2 | w3;
					if ((any_bits & 0x2000000020000000ULL) == 0) {
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					epic12_staging_write_tint63_trans4(d_row, s_row);
					epic12_staging_write_tint63_trans4(d_row + 4, s_row + 4);
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_tint63_trans4(d_row, s_row);
				epic12_staging_write_tint63_trans4(d_row + 4, s_row + 4);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		if (dimx == 4) {
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_tint63_trans4(d_row, s_row);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		for (int r = 0; r < dimy; ++r) {
			int col = 0;
			for (; col <= dimx - 4; col += 4) {
				epic12_staging_write_tint63_trans4(d_row + col, s_row + col);
			}
			for (; col < dimx; ++col) {
				UINT32 p = s_row[col];
				if (p & 0x20000000) d_row[col] = epic12_tint63_pixel(p);
			}
			d_row += EPIC12_VRAM_STRIDE;
			s_row += s_step;
		}
		return;
	}

	if (transparent && tint_mode == 2 && !flipx) {
		if ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0) {
			if (dimx == 16) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					UINT64 w4 = s64[4], w5 = s64[5], w6 = s64[6], w7 = s64[7];
					UINT64 all_bits = w0 & w1 & w2 & w3 & w4 & w5 & w6 & w7;
					if ((all_bits & 0x2000000020000000ULL) == 0x2000000020000000ULL) {
						d64[0] = 0x2000000020000000ULL; d64[1] = 0x2000000020000000ULL;
						d64[2] = 0x2000000020000000ULL; d64[3] = 0x2000000020000000ULL;
						d64[4] = 0x2000000020000000ULL; d64[5] = 0x2000000020000000ULL;
						d64[6] = 0x2000000020000000ULL; d64[7] = 0x2000000020000000ULL;
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					UINT64 any_bits = w0 | w1 | w2 | w3 | w4 | w5 | w6 | w7;
					if ((any_bits & 0x2000000020000000ULL) == 0) {
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					for (int col = 0; col < 16; ++col) {
						if (s_row[col] & 0x20000000) d_row[col] = 0x20000000;
					}
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
			if (dimx == 8) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 *d64 = (UINT64*)d_row;
					UINT64 w0 = s64[0], w1 = s64[1], w2 = s64[2], w3 = s64[3];
					UINT64 all_bits = w0 & w1 & w2 & w3;
					if ((all_bits & 0x2000000020000000ULL) == 0x2000000020000000ULL) {
						d64[0] = 0x2000000020000000ULL; d64[1] = 0x2000000020000000ULL;
						d64[2] = 0x2000000020000000ULL; d64[3] = 0x2000000020000000ULL;
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					UINT64 any_bits = w0 | w1 | w2 | w3;
					if ((any_bits & 0x2000000020000000ULL) == 0) {
						d_row += EPIC12_VRAM_STRIDE;
						s_row += s_step;
						continue;
					}
					for (int col = 0; col < 8; ++col) {
						if (s_row[col] & 0x20000000) d_row[col] = 0x20000000;
					}
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
				return;
			}
		}
		for (int r = 0; r < dimy; ++r) {
			for (int col = 0; col < dimx; ++col) {
				if (s_row[col] & 0x20000000) d_row[col] = 0x20000000;
			}
			d_row += EPIC12_VRAM_STRIDE;
			s_row += s_step;
		}
		return;
	}

	if (!transparent && tint_mode == 3 && !flipx) {
		if (dimx == 16) {
			for (int r = 0; r < dimy; ++r) {
#ifdef _XBOX
				if (r + 3 < dimy) __dcbt(0, s_row + 3 * s_step);
#endif
				epic12_staging_write_tint4(d_row, s_row, lut_r, lut_g, lut_b);
				epic12_staging_write_tint4(d_row + 4, s_row + 4, lut_r, lut_g, lut_b);
				epic12_staging_write_tint4(d_row + 8, s_row + 8, lut_r, lut_g, lut_b);
				epic12_staging_write_tint4(d_row + 12, s_row + 12, lut_r, lut_g, lut_b);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		if (dimx == 8) {
			for (int r = 0; r < dimy; ++r) {
#ifdef _XBOX
				if (r + 3 < dimy) __dcbt(0, s_row + 3 * s_step);
#endif
				epic12_staging_write_tint4(d_row, s_row, lut_r, lut_g, lut_b);
				epic12_staging_write_tint4(d_row + 4, s_row + 4, lut_r, lut_g, lut_b);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		if (dimx == 4) {
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_tint4(d_row, s_row, lut_r, lut_g, lut_b);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		for (int r = 0; r < dimy; ++r) {
			int col = 0;
			for (; col <= dimx - 4; col += 4) {
				epic12_staging_write_tint4(d_row + col, s_row + col, lut_r, lut_g, lut_b);
			}
			for (; col < dimx; ++col) {
				UINT32 p = s_row[col];
				d_row[col] = lut_r[(p >> 19) & 0x1f] | lut_g[(p >> 11) & 0x1f] | lut_b[(p >> 3) & 0x1f] | (p & 0x20000000);
			}
			d_row += EPIC12_VRAM_STRIDE;
			s_row += s_step;
		}
		return;
	}

	if (transparent && tint_mode == 3 && !flipx) {
		if (dimx == 16) {
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_tint_trans4(d_row, s_row, lut_r, lut_g, lut_b);
				epic12_staging_write_tint_trans4(d_row + 4, s_row + 4, lut_r, lut_g, lut_b);
				epic12_staging_write_tint_trans4(d_row + 8, s_row + 8, lut_r, lut_g, lut_b);
				epic12_staging_write_tint_trans4(d_row + 12, s_row + 12, lut_r, lut_g, lut_b);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		if (dimx == 8) {
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_tint_trans4(d_row, s_row, lut_r, lut_g, lut_b);
				epic12_staging_write_tint_trans4(d_row + 4, s_row + 4, lut_r, lut_g, lut_b);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
		if (dimx == 4) {
			for (int r = 0; r < dimy; ++r) {
				epic12_staging_write_tint_trans4(d_row, s_row, lut_r, lut_g, lut_b);
				d_row += EPIC12_VRAM_STRIDE;
				s_row += s_step;
			}
			return;
		}
	}

	if (!transparent && tint_mode == 2 && !flipx) {
		for (int r = 0; r < dimy; ++r) {
			int col = 0;
			if ((((uintptr_t)d_row) & 7) == 0) {
				UINT64 *d64 = (UINT64*)d_row;
				for (; col <= dimx - 8; col += 8) {
					d64[0] = 0x2000000020000000ULL; d64[1] = 0x2000000020000000ULL;
					d64[2] = 0x2000000020000000ULL; d64[3] = 0x2000000020000000ULL;
					d64 += 4;
				}
			}
			for (; col < dimx; ++col) d_row[col] = 0x20000000;
			d_row += EPIC12_VRAM_STRIDE;
		}
		return;
	}

	for (int r = 0; r < dimy; ++r) {
		epic12_staging_rasterize_row(d_row, s_row, dimx, flipx, transparent, tint_mode == 0, lut_r, lut_g, lut_b);
		d_row += EPIC12_VRAM_STRIDE;
		s_row += s_step;
	}
}

struct Epic12StagBatchOp {
	UINT32 *d_row;
	const UINT32 *s_row;
	int x, y, w, h, sx, sy, s_step, flipx, trans, tint_mode;
	const UINT32 *lut_r, *lut_g, *lut_b;
	bool no_overlap, dead;
};

static inline void epic12_staging_repeat16_core(UINT32 *d_row, const UINT32 *s_row,
	int dimy, int s_step, int step_count, int tint_mode, bool no_overlap)
{
#ifdef _XBOX
	static const __declspec(align(16)) UINT32 k_f8[4] = { 0x00f8f8f8U, 0x00f8f8f8U, 0x00f8f8f8U, 0x00f8f8f8U };
	static const __declspec(align(16)) UINT32 k_20[4] = { 0x20000000U, 0x20000000U, 0x20000000U, 0x20000000U };
	const __vector4 vf8 = __lvx(k_f8, 0), v20 = __lvx(k_20, 0);
	const bool s_al = (((uintptr_t)s_row) & 15) == 0;
	const bool d_al = (((uintptr_t)d_row) & 15) == 0;
	if (d_al) {
		for (int r = 0; r < dimy; ++r) {
			if (r + 4 < dimy) __dcbt(0, s_row + (size_t)4 * s_step);
			__vector4 v0 = s_al ? __lvx(s_row, 0)  : __loadunalignedvector((const unsigned int*)(s_row + 0));
			__vector4 v1 = s_al ? __lvx(s_row, 16) : __loadunalignedvector((const unsigned int*)(s_row + 4));
			__vector4 v2 = s_al ? __lvx(s_row, 32) : __loadunalignedvector((const unsigned int*)(s_row + 8));
			__vector4 v3 = s_al ? __lvx(s_row, 48) : __loadunalignedvector((const unsigned int*)(s_row + 12));
			if (tint_mode == 1) {
				v0 = __vor(__vand(__vaddubs(v0, v0), vf8), __vand(v0, v20));
				v1 = __vor(__vand(__vaddubs(v1, v1), vf8), __vand(v1, v20));
				v2 = __vor(__vand(__vaddubs(v2, v2), vf8), __vand(v2, v20));
				v3 = __vor(__vand(__vaddubs(v3, v3), vf8), __vand(v3, v20));
			}
			int k = 0;
			UINT32 *dst = d_row;
			if (no_overlap && (((uintptr_t)dst) & 127) == 64 && k < step_count) {
				__stvx(v0, dst, 0); __stvx(v1, dst, 16); __stvx(v2, dst, 32); __stvx(v3, dst, 48);
				dst += 16; ++k;
			}
			if (no_overlap && (((uintptr_t)dst) & 127) == 0) {
				for (; k <= step_count - 2; k += 2, dst += 32) {
					__dcbz128(0, dst);
					__stvx(v0, dst, 0);  __stvx(v1, dst, 16); __stvx(v2, dst, 32); __stvx(v3, dst, 48);
					__stvx(v0, dst, 64); __stvx(v1, dst, 80); __stvx(v2, dst, 96); __stvx(v3, dst, 112);
				}
			}
			for (; k < step_count; ++k, dst += 16) {
				__stvx(v0, dst, 0); __stvx(v1, dst, 16); __stvx(v2, dst, 32); __stvx(v3, dst, 48);
			}
			d_row += EPIC12_VRAM_STRIDE;
			s_row += s_step;
		}
		return;
	}
#endif
	for (int r = 0; r < dimy; ++r) {
		for (int k = 0; k < step_count; ++k) {
			UINT32 *dst = d_row + k * 16;
			for (int c = 0; c < 16; ++c) dst[c] = (tint_mode == 1) ? epic12_tint63_pixel(s_row[c]) : s_row[c];
		}
		d_row += EPIC12_VRAM_STRIDE;
		s_row += s_step;
	}
}

static inline void epic12_upload_page_range(const Epic12UploadPageJob *jobs, int first, int last,
	void *atlas_bits, int atlas_pitch, bool tiled, bool alpha_trim)
{
#ifdef _XBOX
	for (int i = first; i < last; ++i) {
		const int next = jobs[i].slot;
		const UINT32 *source = jobs[i].source;
		const int src_stride = jobs[i].src_stride;
		if (tiled) {
			if (!alpha_trim || !epic12_gpu_tile_alpha_page(atlas_bits, source, next, epic12_xenos_alpha[next], src_stride, jobs[i].block_mask)) {
				epic12_gpu_tile_page(atlas_bits, source, next, src_stride);
				if (alpha_trim) epic12_xenos_alpha[next].build(source, src_stride);
			}
		} else {
			int ax = (next & 15) * 128, ay = (next >> 4) * 128;
			epic12_gpu_copy_rows((BYTE*)atlas_bits + (size_t)ay * atlas_pitch + (size_t)ax * 4,
				(size_t)atlas_pitch, source, (size_t)src_stride * sizeof(UINT32), 128 * sizeof(UINT32), 128);
			if (alpha_trim) epic12_xenos_alpha[next].build(source, src_stride);
		}
	}
#else
	(void)jobs; (void)first; (void)last; (void)atlas_bits; (void)atlas_pitch; (void)tiled; (void)alpha_trim;
#endif
}

#include "epic12_staging_columns.h"

#ifdef _XBOX
enum Epic12HelperMode { EPIC12_H_SINGLE = 0, EPIC12_H_BATCH = 1, EPIC12_H_UPLOAD = 2, EPIC12_H_REPEAT = 3, EPIC12_H_COLUMNS = 4 };
struct Epic12StagHelperJob {
	const Epic12StagingColumns *columns;
	unsigned column_destination;
	int mode;
	UINT32 *d_row;
	const UINT32 *s_row;
	int dimx, dimy, s_step, flipx, transparent, tint_mode, step_count;
	const UINT32 *lut_r, *lut_g, *lut_b;
	bool no_overlap;
	const Epic12StagBatchOp *batch_ops; int batch_first, batch_last;
	const Epic12UploadPageJob *up_jobs; int up_first, up_last;
	void *atlas_bits; int atlas_pitch; bool tiled, alpha_trim;
	HANDLE go_event;
	volatile LONG state; // 0=sleep, 1=spin/idle, 2=work, -1=exit
};
static Epic12StagHelperJob s_stag_helper = {0};
static HANDLE s_stag_helper_thread = NULL;
#define EPIC12_SMT_NORMAL() __emit(0x7C421378)

static DWORD WINAPI epic12_stag_helper_proc(LPVOID)
{
	while (true) {
		WaitForSingleObject(s_stag_helper.go_event, INFINITE);
		if (s_stag_helper.state < 0) break;
		while (s_stag_helper.state > 0) {
			if (s_stag_helper.state == 2) {
				EPIC12_SMT_NORMAL();
				if (s_stag_helper.mode == EPIC12_H_BATCH) {
					for (int i = s_stag_helper.batch_first; i < s_stag_helper.batch_last; ++i) {
						const Epic12StagBatchOp &op = s_stag_helper.batch_ops[i];
						if (!op.dead)
							epic12_staging_rasterize_blit_core(op.d_row, op.s_row, op.w, op.h, op.s_step,
								op.flipx, op.trans, op.tint_mode, op.lut_r, op.lut_g, op.lut_b, op.no_overlap);
					}
				} else if (s_stag_helper.mode == EPIC12_H_COLUMNS) {
                    const Epic12StagingColumns &columns = *s_stag_helper.columns;
                    epic12_staging_draw_column_rows(m_bitmaps, s_stag_helper.column_destination,
                        columns, columns.height/2, columns.height);
                } else if (s_stag_helper.mode == EPIC12_H_UPLOAD) {
					epic12_upload_page_range(s_stag_helper.up_jobs, s_stag_helper.up_first, s_stag_helper.up_last,
						s_stag_helper.atlas_bits, s_stag_helper.atlas_pitch, s_stag_helper.tiled, s_stag_helper.alpha_trim);
				} else if (s_stag_helper.mode == EPIC12_H_REPEAT) {
					epic12_staging_repeat16_core(s_stag_helper.d_row, s_stag_helper.s_row,
						s_stag_helper.dimy, s_stag_helper.s_step, s_stag_helper.step_count,
						s_stag_helper.tint_mode, s_stag_helper.no_overlap);
				} else {
					epic12_staging_rasterize_blit_core(
						s_stag_helper.d_row, s_stag_helper.s_row,
						s_stag_helper.dimx, s_stag_helper.dimy, s_stag_helper.s_step,
						s_stag_helper.flipx, s_stag_helper.transparent, s_stag_helper.tint_mode,
						s_stag_helper.lut_r, s_stag_helper.lut_g, s_stag_helper.lut_b, s_stag_helper.no_overlap);
				}
				MemoryBarrier();
				s_stag_helper.state = 1;
			} else {
				YieldProcessor();
			}
		}
		EPIC12_SMT_NORMAL();
	}
	return 0;
}

static inline void epic12_stag_helper_begin_frame()
{
	if (!s_stag_helper_thread) {
		s_stag_helper.go_event = CreateEvent(NULL, FALSE, FALSE, NULL);
		s_stag_helper_thread = CreateThread(NULL, 65536, epic12_stag_helper_proc, NULL, CREATE_SUSPENDED, NULL);
		if (s_stag_helper_thread) {
			XSetThreadProcessor(s_stag_helper_thread, 4);
			ResumeThread(s_stag_helper_thread);
		}
	}
	if (s_stag_helper_thread && s_stag_helper.go_event) {
		s_stag_helper.state = 1;
		MemoryBarrier();
		SetEvent(s_stag_helper.go_event);
	}
}

static inline void epic12_stag_helper_end_frame()
{
	if (s_stag_helper_thread) {
		while (s_stag_helper.state == 2) { YieldProcessor(); }
		EPIC12_SMT_NORMAL();
		s_stag_helper.state = 0;
		MemoryBarrier();
	}
}
#endif

static void epic12_helper_dispatch_uploads(const Epic12UploadPageJob *jobs, int count,
	void *atlas_bits, int atlas_pitch, bool tiled, bool alpha_trim)
{
#ifdef _XBOX
	if (s_stag_helper.state == 1 && count >= 4) {
		const int mid = count >> 1;
		s_stag_helper.mode = EPIC12_H_UPLOAD;
		s_stag_helper.up_jobs = jobs;
		s_stag_helper.up_first = mid;
		s_stag_helper.up_last = count;
		s_stag_helper.atlas_bits = atlas_bits;
		s_stag_helper.atlas_pitch = atlas_pitch;
		s_stag_helper.tiled = tiled;
		s_stag_helper.alpha_trim = alpha_trim;
		MemoryBarrier();
		s_stag_helper.state = 2;
		epic12_upload_page_range(jobs, 0, mid, atlas_bits, atlas_pitch, tiled, alpha_trim);
		while (s_stag_helper.state == 2) { YieldProcessor(); }
		EPIC12_SMT_NORMAL();
		MemoryBarrier();
		return;
	}
#endif
	epic12_upload_page_range(jobs, 0, count, atlas_bits, atlas_pitch, tiled, alpha_trim);
}

static inline void epic12_staging_rasterize_blit(UINT32 *d_row, const UINT32 *s_row, int dimx, int dimy, int s_step,
	int flipx, int transparent, int tint_mode,
	const UINT32 *lut_r, const UINT32 *lut_g, const UINT32 *lut_b, bool no_overlap = false)
{
#if SALVIA_FBNEO_DIAGNOSTICS
	{
		int b = flipx ? 7 : ((transparent ? 4 : 0) + (tint_mode < 3 ? tint_mode : 3));
		++epic12_diag_stag_bucket_calls[b];
		epic12_diag_stag_bucket_px[b] += (UINT64)dimx * (UINT64)dimy;
	}
#endif
#ifdef _XBOX
	if (s_stag_helper.state == 1 && dimy >= 16 && (dimx * dimy) >= 1024 && !flipx && s_step == EPIC12_VRAM_STRIDE && no_overlap) {
		const int half = dimy >> 1;
		s_stag_helper.mode = EPIC12_H_SINGLE;
		s_stag_helper.d_row = d_row + (size_t)half * EPIC12_VRAM_STRIDE;
		s_stag_helper.s_row = s_row + (size_t)half * EPIC12_VRAM_STRIDE;
		s_stag_helper.dimx = dimx;
		s_stag_helper.dimy = dimy - half;
		s_stag_helper.s_step = EPIC12_VRAM_STRIDE;
		s_stag_helper.flipx = flipx;
		s_stag_helper.transparent = transparent;
		s_stag_helper.tint_mode = tint_mode;
		s_stag_helper.lut_r = lut_r;
		s_stag_helper.lut_g = lut_g;
		s_stag_helper.lut_b = lut_b;
		s_stag_helper.no_overlap = true;
		MemoryBarrier();
		s_stag_helper.state = 2;
		epic12_staging_rasterize_blit_core(d_row, s_row, dimx, half, EPIC12_VRAM_STRIDE,
			flipx, transparent, tint_mode, lut_r, lut_g, lut_b, true);
		while (s_stag_helper.state == 2) { YieldProcessor(); }
		EPIC12_SMT_NORMAL();
		MemoryBarrier();
		return;
	}
#endif
	epic12_staging_rasterize_blit_core(d_row, s_row, dimx, dimy, s_step,
		flipx, transparent, tint_mode, lut_r, lut_g, lut_b, no_overlap);
}

#if SALVIA_FBNEO_DIAGNOSTICS
static void epic12_gpu_record_war_sample(int x, int y, int w, int h, int sx, int sy, int dpx0, int dpx1, int dpy0, int dpy1)
{
	if (epic12_gpu_diag_war_sample_count < 10) {
		int s = epic12_gpu_diag_war_sample_count++;
		epic12_gpu_diag_war_samples[s][0] = x;
		epic12_gpu_diag_war_samples[s][1] = y;
		epic12_gpu_diag_war_samples[s][2] = w;
		epic12_gpu_diag_war_samples[s][3] = h;
		epic12_gpu_diag_war_samples[s][4] = sx;
		epic12_gpu_diag_war_samples[s][5] = sy;
		int cmd_idx = -1;
		int conf_page = -1;
		for (int py = dpy0; py <= dpy1 && conf_page < 0; ++py) {
			const int row = py << 6;
			for (int px = dpx0; px <= dpx1; ++px) {
				if (epic12_gpu_source_pages[0][row | px]) {
					conf_page = row | px;
					break;
				}
			}
		}
		for (unsigned ci = 0; ci < epic12_gpu_count[0]; ++ci) {
			const Epic12GpuCommand &cmd = epic12_gpu_commands[0][ci];
			int c_px0 = cmd.sx >> 7, c_px1 = (cmd.sx + cmd.w - 1) >> 7;
			int c_py0 = cmd.sy >> 7, c_py1 = (cmd.sy + cmd.h - 1) >> 7;
			if (conf_page >= 0) {
				int conf_px = conf_page & 63;
				int conf_py = conf_page >> 6;
				if (conf_px >= c_px0 && conf_px <= c_px1 && conf_py >= c_py0 && conf_py <= c_py1) {
					cmd_idx = ci;
					break;
				}
			}
		}
		if (cmd_idx >= 0) {
			const Epic12GpuCommand &cmd = epic12_gpu_commands[0][cmd_idx];
			epic12_gpu_diag_war_samples[s][6] = cmd.sx;
			epic12_gpu_diag_war_samples[s][7] = cmd.sy;
			epic12_gpu_diag_war_samples[s][8] = cmd.x;
			epic12_gpu_diag_war_samples[s][9] = cmd.y;
			epic12_gpu_diag_war_samples[s][16] = cmd_idx;
			epic12_gpu_diag_war_samples[s][17] = cmd.w;
			epic12_gpu_diag_war_samples[s][18] = cmd.h;
			epic12_gpu_diag_war_samples[s][19] = cmd.blend;
			epic12_gpu_diag_war_samples[s][20] = cmd.transparent;
			epic12_gpu_diag_war_samples[s][21] = epic12_gpu_count[0];
			epic12_gpu_diag_war_samples[s][22] = conf_page;
			bool intersects = epic12_gpu_intersects(x, y, w, h, rectangle(cmd.sx, cmd.sx + cmd.w - 1, cmd.sy, cmd.sy + cmd.h - 1));
			epic12_gpu_diag_war_samples[s][23] = intersects ? 1 : 0;
		} else {
			epic12_gpu_diag_war_samples[s][21] = epic12_gpu_count[0];
			epic12_gpu_diag_war_samples[s][22] = conf_page;
			epic12_gpu_diag_war_samples[s][23] = -1;
		}
	}
}
#endif

// Direct fast path for off-screen staging blits (x >= 768, non-blended):
// Avoids 17-argument function spills, LHS hazards, dynamic stack table generation,
// and CRT memcpy overhead on in-order PowerPC cores.
static inline bool epic12_gpu_staging_blit(int x, int y, int sx, int sy, int w, int h,
	int flipx, int flipy, int transparent, int tint_r_idx, int tint_g_idx, int tint_b_idx)
{
#if SALVIA_CV1K_PROBE
	SalviaCv1kSampledSpan<64> submitSpan(36);
#endif
	if (!epic12_gpu_tint_lut_ready) epic12_gpu_init_tint_luts();
	// Off-screen destinations can still read an unfinished on-screen draw.
	if (epic12_gpu_count[0] && epic12_gpu_intersects(sx, sy, w, h, epic12_gpu_bounds[0]))
		epic12_gpu_flush(EPIC12_GPU_FLUSH_SOURCE_DEPENDENCY);

#if SALVIA_FBNEO_DIAGNOSTICS
	if (epic12_gpu_diag_stag_sample_count < 10) {
		int s = epic12_gpu_diag_stag_sample_count++;
		epic12_gpu_diag_stag_samples[s][0] = x;
		epic12_gpu_diag_stag_samples[s][1] = y;
		epic12_gpu_diag_stag_samples[s][2] = w;
		epic12_gpu_diag_stag_samples[s][3] = h;
		epic12_gpu_diag_stag_samples[s][4] = sx;
		epic12_gpu_diag_stag_samples[s][5] = sy;
		epic12_gpu_diag_stag_samples[s][6] = ((!!flipx) << 8) | ((!!flipy) << 4) | (transparent ? 1 : 0);
		epic12_gpu_diag_stag_samples[s][7] = ((tint_r_idx & 63) << 16) | ((tint_g_idx & 63) << 8) | (tint_b_idx & 63);
	}
#endif
	const int dpy0 = y >> 7, dpy1 = (y + h - 1) >> 7;
	const int dpx0 = x >> 7, dpx1 = (x + w - 1) >> 7;
	if (dpy0 == dpy1 && dpx0 == dpx1) {
		const int p = (dpy0 << 6) | dpx0;
		epic12_gpu_staging_pages[p] = true;
		++epic12_gpu_staging_version[p];
	} else {
		for (int py = dpy0; py <= dpy1; ++py) {
			const int row = py << 6;
			for (int px = dpx0; px <= dpx1; ++px) {
				const int p = row | px;
				epic12_gpu_staging_pages[p] = true;
				++epic12_gpu_staging_version[p];
			}
		}
	}

	// Fallback WAR check: in case any queued GPU command samples directly from
	// this destination rectangle (e.g. if snapshot allocation had failed).
	if (epic12_gpu_count[0]) {
		bool war_overlap = false;
		if (dpy0 == dpy1 && dpx0 == dpx1) {
			war_overlap = epic12_gpu_source_pages[0][(dpy0 << 6) | dpx0];
		} else {
			for (int py = dpy0; py <= dpy1 && !war_overlap; ++py) {
				const int row = py << 6;
				for (int px = dpx0; px <= dpx1; ++px) {
					if (epic12_gpu_source_pages[0][row | px]) {
						war_overlap = true;
						break;
					}
				}
			}
		}
		bool war_conflict = false;
		if (war_overlap) {
			const int x_max = x + w - 1;
			const int y_max = y + h - 1;
			for (int ci = 0; ci < epic12_gpu_count[0]; ++ci) {
				const Epic12GpuCommand &cmd = epic12_gpu_commands[0][ci];
				if (cmd.sx <= x_max && cmd.sx + cmd.w > x &&
				    cmd.sy <= y_max && cmd.sy + cmd.h > y) {
					war_conflict = true;
					break;
				}
			}
		}
		if (war_conflict) {
#if SALVIA_FBNEO_DIAGNOSTICS
			++epic12_gpu_diag_war768_count;
			epic12_gpu_record_war_sample(x, y, w, h, sx, sy, dpx0, dpx1, dpy0, dpy1);
#endif
			epic12_gpu_flush_bin(0, EPIC12_GPU_FLUSH_SOURCE_DEPENDENCY);
		}
	}

	rectangle r_inv(x, x + w - 1, y, y + h - 1);
	epic12_gpu_invalidate(r_inv);

	int tint_mode = 3;
	if (tint_r_idx == 32 && tint_g_idx == 32 && tint_b_idx == 32) {
		tint_mode = 0;
	} else if (tint_r_idx == 63 && tint_g_idx == 63 && tint_b_idx == 63) {
		tint_mode = 1;
	} else if (tint_r_idx == 0 && tint_g_idx == 0 && tint_b_idx == 0) {
		tint_mode = 2;
	}

	const UINT32 *lut_r = (tint_mode <= 2) ? NULL : epic12_gpu_tint_r_lut[tint_r_idx & 63];
	const UINT32 *lut_g = (tint_mode <= 2) ? NULL : epic12_gpu_tint_g_lut[tint_g_idx & 63];
	const UINT32 *lut_b = (tint_mode <= 2) ? NULL : epic12_gpu_tint_b_lut[tint_b_idx & 63];

	const int cur_y_start = flipy ? (h - 1) : 0;
	const int s_step = flipy ? -EPIC12_VRAM_STRIDE : EPIC12_VRAM_STRIDE;
	UINT32 *d = m_bitmaps + ((size_t)y) * EPIC12_VRAM_STRIDE + x;
	const int s_x_start = flipx ? (sx + w - 1) : sx;
	const UINT32 *s = m_bitmaps + ((size_t)((sy + cur_y_start) & 4095)) * EPIC12_VRAM_STRIDE + s_x_start;
	const bool no_overlap = (x + w <= sx) || (sx + w <= x) || (y + h <= sy) || (sy + h <= y);

	epic12_staging_rasterize_blit(d, s, w, h, s_step, flipx, transparent, tint_mode, lut_r, lut_g, lut_b, no_overlap);
	epic12_device_blit_delay += (unsigned)(w * h);
#if SALVIA_FBNEO_DIAGNOSTICS
	++epic12_gpu_diag_submit_staging_ident;
#endif
	return true;
}



// Direct stream execution for contiguous off-screen staging blits (x >= 768, non-blended).
// Streams through consecutive staging commands in m_ram16_copy in a single tight loop,
// eliminating function dispatch, stack saves, and WAR checks for thousands of blits per frame.
static inline void epic12_flush_stag_batch(Epic12StagBatchOp *batch, int &batch_n)
{
	if (!batch_n) return;
	int active = 0, single_idx = -1;
	unsigned total_px = 0;
	for (int i = 0; i < batch_n; ++i) {
		if (!batch[i].dead) {
			++active; single_idx = i;
			total_px += (unsigned)(batch[i].w * batch[i].h);
#if SALVIA_FBNEO_DIAGNOSTICS
			int b = batch[i].flipx ? 7 : ((batch[i].trans ? 4 : 0) + (batch[i].tint_mode < 3 ? batch[i].tint_mode : 3));
			++epic12_diag_stag_bucket_calls[b];
			epic12_diag_stag_bucket_px[b] += (UINT64)batch[i].w * (UINT64)batch[i].h;
#endif
		}
	}
	if (!active) { batch_n = 0; return; }
#ifdef _XBOX
	if (s_stag_helper.state == 1 && total_px >= 4096) {
		if (active == 1) {
			const Epic12StagBatchOp &op = batch[single_idx];
			if (op.h >= 16 && !op.flipx && op.s_step == EPIC12_VRAM_STRIDE && op.no_overlap) {
				const int half = op.h >> 1;
				s_stag_helper.mode = EPIC12_H_SINGLE;
				s_stag_helper.d_row = op.d_row + (size_t)half * EPIC12_VRAM_STRIDE;
				s_stag_helper.s_row = op.s_row + (size_t)half * EPIC12_VRAM_STRIDE;
				s_stag_helper.dimx = op.w; s_stag_helper.dimy = op.h - half;
				s_stag_helper.s_step = EPIC12_VRAM_STRIDE;
				s_stag_helper.flipx = op.flipx; s_stag_helper.transparent = op.trans;
				s_stag_helper.tint_mode = op.tint_mode;
				s_stag_helper.lut_r = op.lut_r; s_stag_helper.lut_g = op.lut_g; s_stag_helper.lut_b = op.lut_b;
				s_stag_helper.no_overlap = true;
				MemoryBarrier();
				s_stag_helper.state = 2;
				epic12_staging_rasterize_blit_core(op.d_row, op.s_row, op.w, half, EPIC12_VRAM_STRIDE,
					op.flipx, op.trans, op.tint_mode, op.lut_r, op.lut_g, op.lut_b, true);
				while (s_stag_helper.state == 2) { YieldProcessor(); }
				EPIC12_SMT_NORMAL();
				MemoryBarrier();
				batch_n = 0;
				return;
			}
		} else {
			unsigned half_px = total_px >> 1, acc = 0;
			int mid = 1;
			Epic12StagBatchOp upper;
			bool split_rows = false;
			for (int i = 0; i < batch_n; ++i) {
				Epic12StagBatchOp &op = batch[i];
				if (op.dead) continue;
				unsigned next = acc + (unsigned)(op.w * op.h);
				if (next >= half_px) {
					// Split only independent opaque rows. Both cores finish before
					// the ordered batch retires or its descriptors are reused.
					if (op.w == 32 && op.no_overlap && !op.flipx && !op.trans &&
						op.tint_mode == 0 && op.s_step == EPIC12_VRAM_STRIDE) {
						int rows = (int)((half_px - acc) >> 5);
						if (rows >= 8 && op.h - rows >= 8) {
							upper = op;
							upper.h = rows;
							op.h -= rows;
							op.d_row += (size_t)rows * EPIC12_VRAM_STRIDE;
							op.s_row += (size_t)rows * EPIC12_VRAM_STRIDE;
							mid = i;
							split_rows = true;
							break;
						}
					}
					if (i + 1 < batch_n) mid = i + 1;
					break;
				}
				acc = next;
			}
			s_stag_helper.mode = EPIC12_H_BATCH;
			s_stag_helper.batch_ops = batch;
			s_stag_helper.batch_first = mid;
			s_stag_helper.batch_last = batch_n;
			MemoryBarrier();
			s_stag_helper.state = 2;
			for (int i = 0; i < mid; ++i) {
				const Epic12StagBatchOp &op = batch[i];
				if (!op.dead)
					epic12_staging_rasterize_blit_core(op.d_row, op.s_row, op.w, op.h, op.s_step,
						op.flipx, op.trans, op.tint_mode, op.lut_r, op.lut_g, op.lut_b, op.no_overlap);
			}
			if (split_rows)
				epic12_staging_rasterize_blit_core(upper.d_row, upper.s_row, upper.w, upper.h,
					upper.s_step, 0, 0, 0, upper.lut_r, upper.lut_g, upper.lut_b, true);
			while (s_stag_helper.state == 2) { YieldProcessor(); }
			EPIC12_SMT_NORMAL();
			MemoryBarrier();
			batch_n = 0;
			return;
		}
	}
#endif
	for (int i = 0; i < batch_n; ++i) {
#ifdef _XBOX
		if (i + 2 < batch_n && !batch[i + 2].dead) __dcbt(0, batch[i + 2].s_row);
#endif
		const Epic12StagBatchOp &op = batch[i];
		if (!op.dead)
			epic12_staging_rasterize_blit_core(op.d_row, op.s_row, op.w, op.h, op.s_step,
				op.flipx, op.trans, op.tint_mode, op.lut_r, op.lut_g, op.lut_b, op.no_overlap);
	}
	batch_n = 0;
}

static inline int epic12_gpu_staging_stream(UINT32 start_addr)
{
#if SALVIA_CV1K_PROBE
	SalviaCv1kSampledSpan<64> submitSpan(36);
#endif
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
	LARGE_INTEGER st0, st1; QueryPerformanceCounter(&st0);
#endif
	if (!epic12_gpu_tint_lut_ready) epic12_gpu_init_tint_luts();

	const UINT32 max_ram = (UINT32)m_main_rammask + 1;
	UINT32 cur_addr = start_addr;
	int fused_count = 0;
	Epic12StagBatchOp batch[256];
	int batch_n = 0;

	int inv_min_x = 8192, inv_min_y = 4096;
	int inv_max_x = -1, inv_max_y = -1;

	while (1) {
		const UINT32 ram_offset = cur_addr & m_main_rammask;
		if (ram_offset + 20 > max_ram) break;

		const UINT16 *p = &m_ram16_copy[ram_offset >> 1];
		const UINT16 attr = p[0];

		// Must be a draw command (0x1000) and not blended
		if ((attr & 0xf000) != 0x1000 || (attr & 0x0200)) break;

		const UINT16 dst_x_start = p[4];
		// Must be offscreen staging destination (>= 768)
		if (dst_x_start < 768) break;

		const UINT16 dst_y_start = p[5];
		const UINT16 w_raw = p[6];
		const UINT16 h_raw = p[7];
		const int dimx = (w_raw & 0x1fff) + 1;
		const int dimy = (h_raw & 0x0fff) + 1;
		const int x = (INT16)dst_x_start;
		const int y = (INT16)dst_y_start;

		const int sx = p[2] & 0x1fff;
		const int sy = p[3] & 0x0fff;

		// Boundary sanity check
		if (sx + dimx > 8192 || sy + dimy > 4096 || x + dimx > 8192 || y + dimy > 4096 || dimx > 512 || dimy > 512) {
			break;
		}

		// Fast clip rejection
		if (x > m_clip.max_x || y > m_clip.max_y || x + dimx - 1 < m_clip.min_x || y + dimy - 1 < m_clip.min_y) {
#if SALVIA_FBNEO_DIAGNOSTICS
			++epic12_gpu_diag_submit_clip;
#endif
			cur_addr += 20;
			++fused_count;
			continue;
		}

		const int flipx = attr & 0x0800;
		const int flipy = attr & 0x0400;
		const int trans = attr & 0x0100;
		const int tint_r_idx = (p[8] & 0x00ff) >> 2;
		const int tint_g_idx = ((p[9] >> 8) & 0xff) >> 2;
		const int tint_b_idx = (p[9] & 0xff) >> 2;

		int total_dimx = dimx;
		int total_dimy = dimy;
		int step_count = 1;
		bool repeated_src = false;
		int fusion_dir = 0;
		Epic12StagingColumns columns;
		const unsigned column_count = ((dimx == 2 || dimx == 3) && dimy >= 8) ?
			epic12_staging_collect_columns(m_ram16_copy, m_main_rammask, cur_addr,
				m_clip.min_x, m_clip.min_y, m_clip.max_x, m_clip.max_y, columns) : 0;
		if (column_count) {
			total_dimx = (int)columns.width;
			step_count = (int)column_count;
		}

		// Peek forward to fuse adjacent horizontal or vertical strips
		while (!column_count) {
			const UINT32 next_ram = (cur_addr + step_count * 20) & m_main_rammask;
			if (next_ram + 20 > max_ram) break;

			const UINT16 *np = &m_ram16_copy[next_ram >> 1];
			const UINT16 nattr = np[0];
			if ((nattr & 0xf000) != 0x1000 || (nattr & 0x0200)) break;

			const int nx = (INT16)np[4];
			const int ny = (INT16)np[5];
			const int ndimx = (np[6] & 0x1fff) + 1;
			const int ndimy = (np[7] & 0x0fff) + 1;
			const int nsx = np[2] & 0x1fff;
			const int nsy = np[3] & 0x0fff;

			if ((nattr & 0x0d00) != (attr & 0x0d00)) break;
			if (np[8] != p[8] || np[9] != p[9]) break;

			if (fusion_dir == 0) {
				if (ny == y && ndimy == dimy && nx == x + total_dimx) {
					fusion_dir = 1;
				} else if (nx == x && ndimx == dimx && ny == y + total_dimy) {
					fusion_dir = 2;
				} else {
					break;
				}
			}

			if (fusion_dir == 1) {
				if (ny != y || ndimy != dimy || nx != x + total_dimx) break;

				if (!repeated_src && step_count == 1 && nsx == sx && nsy == sy && ndimx == dimx) {
					repeated_src = true;
				} else if (repeated_src) {
					if (nsx != sx || nsy != sy || ndimx != dimx) break;
				} else {
					if (nsx != sx + total_dimx || nsy != sy) break;
				}

				if (x + total_dimx + ndimx > 8192) break;
				if (!repeated_src && (sx + total_dimx + ndimx > 8192)) break;

				total_dimx += ndimx;
				++step_count;
			} else {
				if (nx != x || ndimx != dimx || ny != y + total_dimy) break;

				if (!repeated_src && step_count == 1 && nsx == sx && nsy == sy && ndimy == dimy) {
					repeated_src = true;
				} else if (repeated_src) {
					if (nsx != sx || nsy != sy || ndimy != dimy) break;
				} else {
					if (flipx || flipy) break;
					if (nsx != sx || nsy != sy + total_dimy) break;
				}

				if (y + total_dimy + ndimy > 4096) break;
				if (!repeated_src && (sy + total_dimy + ndimy > 4096)) break;

				total_dimy += ndimy;
				++step_count;
			}
		}

		// Check WAR hazard against queued GPU commands in bin 0
		const int dpy0 = y >> 7, dpy1 = (y + total_dimy - 1) >> 7;
		const int dpx0 = x >> 7, dpx1 = (x + total_dimx - 1) >> 7;
		const int source_width = column_count ? columns.source_width : (repeated_src ? dimx : total_dimx);
		const int source_height = column_count ? columns.source_height : (repeated_src ? dimy : total_dimy);
		const int source_x = column_count ? columns.source_x : sx;
		const int source_y = column_count ? columns.source_y : sy;
		if (epic12_gpu_count[0] && epic12_gpu_intersects(source_x, source_y, source_width, source_height, epic12_gpu_bounds[0])) {
			// Earlier fused CPU writes may be sources of the pending GPU batch.
			// Publish their dirty pages before finishing that producer.
			if (inv_max_x >= inv_min_x) {
				rectangle r_inv(inv_min_x, inv_max_x, inv_min_y, inv_max_y);
				epic12_gpu_invalidate(r_inv);
				inv_min_x = 8192; inv_min_y = 4096;
				inv_max_x = -1; inv_max_y = -1;
			}
			epic12_flush_stag_batch(batch, batch_n);
			epic12_gpu_flush_bin(0, EPIC12_GPU_FLUSH_SOURCE_DEPENDENCY);
		}
		if (epic12_gpu_count[0]) {
			bool war_overlap = false;
			if (dpy0 == dpy1 && dpx0 == dpx1) {
				war_overlap = epic12_gpu_source_pages[0][(dpy0 << 6) | dpx0];
			} else {
				for (int py = dpy0; py <= dpy1 && !war_overlap; ++py) {
					const int row = py << 6;
					for (int px = dpx0; px <= dpx1; ++px) {
						if (epic12_gpu_source_pages[0][row | px]) {
							war_overlap = true;
							break;
						}
					}
				}
			}
			bool war_conflict = false;
			if (war_overlap) {
				const int x_max = x + total_dimx - 1;
				const int y_max = y + total_dimy - 1;
				for (int ci = 0; ci < epic12_gpu_count[0]; ++ci) {
					const Epic12GpuCommand &cmd = epic12_gpu_commands[0][ci];
					if (cmd.sx <= x_max && cmd.sx + cmd.w > x &&
					    cmd.sy <= y_max && cmd.sy + cmd.h > y) {
						war_conflict = true;
						break;
					}
				}
			}
			if (war_conflict) {
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_gpu_diag_war768_count;
				epic12_gpu_record_war_sample(x, y, total_dimx, total_dimy, sx, sy, dpx0, dpx1, dpy0, dpy1);
#endif
				if (inv_max_x >= inv_min_x) {
					rectangle r_inv(inv_min_x, inv_max_x, inv_min_y, inv_max_y);
					epic12_gpu_invalidate(r_inv);
					inv_min_x = 8192; inv_min_y = 4096;
					inv_max_x = -1; inv_max_y = -1;
				}
				epic12_flush_stag_batch(batch, batch_n);
				epic12_gpu_flush_bin(0, EPIC12_GPU_FLUSH_SOURCE_DEPENDENCY);
			}
		}

		// Mark staging pages
		if (dpy0 == dpy1 && dpx0 == dpx1) {
			const int p_idx = (dpy0 << 6) | dpx0;
			epic12_gpu_staging_pages[p_idx] = true;
			++epic12_gpu_staging_version[p_idx];
		} else {
			for (int py = dpy0; py <= dpy1; ++py) {
				const int row = py << 6;
				for (int px = dpx0; px <= dpx1; ++px) {
					const int p_idx = row | px;
					epic12_gpu_staging_pages[p_idx] = true;
					++epic12_gpu_staging_version[p_idx];
				}
			}
		}

		if (x < inv_min_x) inv_min_x = x;
		if (column_count) {
			// Preserve the original per-command page versions rather than only
			// the single increment already applied to the combined rectangle.
			for (unsigned i = 0; i < column_count; ++i) {
				const int cx = x + i * (dimx - 1);
				for (int py = dpy0; py <= dpy1; ++py)
					for (int px = cx >> 7; px <= (cx + dimx - 1) >> 7; ++px)
						++epic12_gpu_staging_version[(py << 6) | px];
			}
			for (int py = dpy0; py <= dpy1; ++py)
				for (int px = dpx0; px <= dpx1; ++px)
					--epic12_gpu_staging_version[(py << 6) | px];
		}
		if (y < inv_min_y) inv_min_y = y;
		if (x + total_dimx - 1 > inv_max_x) inv_max_x = x + total_dimx - 1;
		if (y + total_dimy - 1 > inv_max_y) inv_max_y = y + total_dimy - 1;

#if SALVIA_FBNEO_DIAGNOSTICS
		if (epic12_gpu_diag_stag_sample_count < 10) {
			int s = epic12_gpu_diag_stag_sample_count++;
			epic12_gpu_diag_stag_samples[s][0] = x;
			epic12_gpu_diag_stag_samples[s][1] = y;
			epic12_gpu_diag_stag_samples[s][2] = total_dimx;
			epic12_gpu_diag_stag_samples[s][3] = total_dimy;
			epic12_gpu_diag_stag_samples[s][4] = sx;
			epic12_gpu_diag_stag_samples[s][5] = sy;
			epic12_gpu_diag_stag_samples[s][6] = ((!!flipx) << 8) | ((!!flipy) << 4) | (trans ? 1 : 0);
			epic12_gpu_diag_stag_samples[s][7] = ((tint_r_idx & 63) << 16) | ((tint_g_idx & 63) << 8) | (tint_b_idx & 63);
		}
#endif

		int tint_mode = 3;
		if (tint_r_idx == 32 && tint_g_idx == 32 && tint_b_idx == 32) {
			tint_mode = 0;
		} else if (tint_r_idx == 63 && tint_g_idx == 63 && tint_b_idx == 63) {
			tint_mode = 1;
		} else if (tint_r_idx == 0 && tint_g_idx == 0 && tint_b_idx == 0) {
			tint_mode = 2;
		}

		const UINT32 *lut_r = (tint_mode <= 2) ? NULL : epic12_gpu_tint_r_lut[tint_r_idx & 63];
		const UINT32 *lut_g = (tint_mode <= 2) ? NULL : epic12_gpu_tint_g_lut[tint_g_idx & 63];
		const UINT32 *lut_b = (tint_mode <= 2) ? NULL : epic12_gpu_tint_b_lut[tint_b_idx & 63];

		UINT32 *d_row = m_bitmaps + ((size_t)y) * EPIC12_VRAM_STRIDE + x;
		const int s_x_start = flipx ? (sx + dimx - 1) : sx;
		const int s_y_start = flipy ? (sy + dimy - 1) : sy;
		const int s_step = flipy ? -EPIC12_VRAM_STRIDE : EPIC12_VRAM_STRIDE;
		const UINT32 *s_row = m_bitmaps + ((size_t)(s_y_start & 4095)) * EPIC12_VRAM_STRIDE + s_x_start;

		if (column_count) {
			epic12_flush_stag_batch(batch, batch_n);
			const unsigned destination = (unsigned)y * EPIC12_VRAM_STRIDE + x;
#ifdef _XBOX
            if (s_stag_helper.state == 1 && columns.height >= 16 && columns.count * columns.height >= 2048) {
                s_stag_helper.mode = EPIC12_H_COLUMNS;
                s_stag_helper.columns = &columns;
                s_stag_helper.column_destination = destination;
                MemoryBarrier();
                s_stag_helper.state = 2;
                epic12_staging_draw_column_rows(m_bitmaps, destination, columns, 0, columns.height/2);
                while (s_stag_helper.state == 2) { YieldProcessor(); }
                EPIC12_SMT_NORMAL();
                MemoryBarrier();
            } else
#endif
            {
                epic12_staging_draw_columns(m_bitmaps, destination, columns);
            }
#if SALVIA_FBNEO_DIAGNOSTICS
			++epic12_gpu_diag_column_groups;
			epic12_gpu_diag_column_commands += column_count;
			epic12_gpu_diag_column_pixels += column_count * dimx * dimy;
			if (dimx == 3) epic12_gpu_diag_column3_pixels += column_count * dimx * dimy;
#endif
		} else if (fusion_dir == 2 && repeated_src) {
			epic12_flush_stag_batch(batch, batch_n);
			for (int k = 0; k < step_count; ++k) {
				UINT32 *d_k = m_bitmaps + ((size_t)(y + k * dimy)) * EPIC12_VRAM_STRIDE + x;
				const bool no_ov = (x + dimx <= sx) || (sx + dimx <= x) || (y + (k + 1) * dimy <= sy) || (sy + dimy <= y + k * dimy);
				epic12_staging_rasterize_blit(d_k, s_row, dimx, dimy, s_step, flipx, trans, tint_mode, lut_r, lut_g, lut_b, no_ov);
			}
		} else if (step_count > 1 && repeated_src) {
			epic12_flush_stag_batch(batch, batch_n);
			if (!trans && !flipx && dimx == 16 && (tint_mode == 0 || tint_mode == 1)) {
				const bool no_ov = (x + total_dimx <= sx) || (sx + dimx <= x) || (y + dimy <= sy) || (sy + dimy <= y);
#ifdef _XBOX
				if (s_stag_helper.state == 1 && dimy >= 16 && s_step == EPIC12_VRAM_STRIDE) {
					const int half = dimy >> 1;
					s_stag_helper.mode = EPIC12_H_REPEAT;
					s_stag_helper.d_row = d_row + (size_t)half * EPIC12_VRAM_STRIDE;
					s_stag_helper.s_row = s_row + (size_t)half * EPIC12_VRAM_STRIDE;
					s_stag_helper.dimy = dimy - half;
					s_stag_helper.s_step = EPIC12_VRAM_STRIDE;
					s_stag_helper.step_count = step_count;
					s_stag_helper.tint_mode = tint_mode;
					s_stag_helper.no_overlap = no_ov;
					MemoryBarrier();
					s_stag_helper.state = 2;
					epic12_staging_repeat16_core(d_row, s_row, half, EPIC12_VRAM_STRIDE, step_count, tint_mode, no_ov);
					while (s_stag_helper.state == 2) { YieldProcessor(); }
					EPIC12_SMT_NORMAL();
					MemoryBarrier();
				} else
#endif
				{
					epic12_staging_repeat16_core(d_row, s_row, dimy, s_step, step_count, tint_mode, no_ov);
				}
			} else if (!trans && tint_mode == 2 && !flipx && dimx == 8 && ((((uintptr_t)d_row | (uintptr_t)s_row) & 7) == 0)) {
				for (int r = 0; r < dimy; ++r) {
					const UINT64 *s64 = (const UINT64*)s_row;
					UINT64 w0 = s64[0] & 0x2000000020000000ULL;
					UINT64 w1 = s64[1] & 0x2000000020000000ULL;
					UINT64 w2 = s64[2] & 0x2000000020000000ULL;
					UINT64 w3 = s64[3] & 0x2000000020000000ULL;
					UINT64 *d64 = (UINT64*)d_row;
					for (int k = 0; k < step_count; ++k) {
						d64[4 * k + 0] = w0;
						d64[4 * k + 1] = w1;
						d64[4 * k + 2] = w2;
						d64[4 * k + 3] = w3;
					}
					d_row += EPIC12_VRAM_STRIDE;
					s_row += s_step;
				}
			} else {
				for (int k = 0; k < step_count; ++k) {
					UINT32 *d_k = m_bitmaps + ((size_t)y) * EPIC12_VRAM_STRIDE + (x + k * dimx);
					const bool no_ov = (x + (k + 1) * dimx <= sx) || (sx + dimx <= x + k * dimx) || (y + dimy <= sy) || (sy + dimy <= y);
					epic12_staging_rasterize_blit(d_k, s_row, dimx, dimy, s_step, flipx, trans, tint_mode, lut_r, lut_g, lut_b, no_ov);
				}
			}
		} else {
			const int bw = total_dimx, bh = (fusion_dir == 2) ? total_dimy : dimy;
			bool conflict = (batch_n >= 256);
			for (int i = 0; i < batch_n && !conflict; ++i) {
				if (batch[i].dead) continue;
				const Epic12StagBatchOp &o = batch[i];
				bool raw = (sx < o.x + o.w && sx + bw > o.x && sy < o.y + o.h && sy + bh > o.y);
				bool war = (x < o.sx + o.w && x + bw > o.sx && y < o.sy + o.h && y + bh > o.sy);
				if (raw || war) { conflict = true; break; }
				bool dst_hit = (x < o.x + o.w && x + bw > o.x && y < o.y + o.h && y + bh > o.y);
				if (dst_hit) {
					if (!trans && o.x >= x && o.x + o.w <= x + bw && o.y >= y && o.y + o.h <= y + bh) {
						batch[i].dead = true;
					} else {
						conflict = true; break;
					}
				}
			}
			if (conflict) epic12_flush_stag_batch(batch, batch_n);
			Epic12StagBatchOp &op = batch[batch_n++];
			op.d_row = d_row; op.s_row = s_row;
			op.x = x; op.y = y; op.w = bw; op.h = bh; op.sx = sx; op.sy = sy;
			op.s_step = s_step; op.flipx = flipx; op.trans = trans; op.tint_mode = tint_mode;
			op.lut_r = lut_r; op.lut_g = lut_g; op.lut_b = lut_b;
			op.no_overlap = (x + bw <= sx) || (sx + bw <= x) || (y + bh <= sy) || (sy + bh <= y);
			op.dead = false;
		}

		epic12_device_blit_delay += (unsigned)(column_count ? (step_count * dimx * dimy) : (total_dimx * total_dimy));
#if SALVIA_FBNEO_DIAGNOSTICS
		epic12_gpu_diag_submit_staging_ident += step_count;
#endif
		cur_addr += step_count * 20;
		fused_count += step_count;
	}

	epic12_flush_stag_batch(batch, batch_n);

	if (inv_max_x >= inv_min_x) {
		rectangle r_inv(inv_min_x, inv_max_x, inv_min_y, inv_max_y);
		epic12_gpu_invalidate(r_inv);
	}
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
	QueryPerformanceCounter(&st1);
	epic12_diag_ticks_stag_ident += (UINT64)(st1.QuadPart - st0.QuadPart);
#endif

	return fused_count;
}

// Return true only when the draw was queued, or is an original no-op.
static bool epic12_gpu_submit(int flipx, int transparent, int blend, int smode, int dmode, BLIT_PARAMS)
{
#if SALVIA_CV1K_PROBE
	SalviaCv1kSampledSpan<64> submitSpan(36);
#endif
	if (!epic12_gpu_enabled) return false;
	int sm = smode, dm = dmode, sa = s_alpha, da = d_alpha;
	if (blend) {
		if (dm == 4) {
			dm = 0;
			da = 31 - da;
		}
		if (sm == 3 && (dm == 0 || dm == 3 || dm == 7)) {
			sm = 0;
			sa = 31;
		} else if (sm == 4 && (dm == 0 || dm == 3 || dm == 7)) {
			sm = 0;
			sa = 31 - sa;
		} else if (sm == 7 && (dm == 0 || dm == 3 || dm == 7)) {
			sm = 0;
			sa = 31;
		} else if (sm == 1 && (dm == 0 || dm == 3 || dm == 7)) {
			sa = 31;
		}
	}
	const bool smode6_valid = (sm == 6 && (dm == 0 || dm == 3 || dm == 7));
	const bool smode2_valid = (sm == 2 && (dm == 0 || dm == 3 || dm == 7));
	const bool smode1_valid = (sm == 1 && (dm == 0 || dm == 3 || dm == 7));
	const bool smode0_valid = (sm == 0 && (dm == 0 || dm == 1 || dm == 4 || dm == 7 || dm == 3));
	if (blend && !smode0_valid && !smode1_valid && !smode2_valid && !smode6_valid) {
		++epic12_gpu_reject_blend;
		++epic12_gpu_reject_smode_dmode[smode & 7][dmode & 7];
		return false;
	}
	// Original rasterizers reject horizontal wrap before clipping.
	if (src_x + dimx > 8192) return true;
	int x, y, w, h, sx, sy;
	if (dst_x_start >= clip->min_x && dst_y_start >= clip->min_y &&
	    dst_x_start + dimx - 1 <= clip->max_x && dst_y_start + dimy - 1 <= clip->max_y) {
		x = dst_x_start;
		y = dst_y_start;
		w = dimx;
		h = dimy;
		sx = src_x;
		sy = (src_y) & 4095;
	} else {
		int x0 = dst_x_start < clip->min_x ? clip->min_x - dst_x_start : 0;
		int y0 = dst_y_start < clip->min_y ? clip->min_y - dst_y_start : 0;
		int x1 = dimx, y1 = dimy;
		if (dst_x_start + x1 - 1 > clip->max_x) x1 = clip->max_x - dst_x_start + 1;
		if (dst_y_start + y1 - 1 > clip->max_y) y1 = clip->max_y - dst_y_start + 1;
		if (x1 <= x0 || y1 <= y0) {
#if SALVIA_FBNEO_DIAGNOSTICS
			++epic12_gpu_diag_submit_clip;
#endif
			return true;
		}
		w = x1 - x0;
		h = y1 - y0;
		x = dst_x_start + x0;
		y = dst_y_start + y0;
		sx = src_x + (flipx ? dimx - x1 : x0);
		sy = (src_y + (flipy ? dimy - y1 : y0)) & 4095;
	}
	if (w > 512 || h > 512) {
		++epic12_gpu_reject_size;
		return false;
	}
	if (x < 0 || y < 0 || x + w > 8192 || y + h > 4096) {
		++epic12_gpu_reject_oob;
		return false;
	}
	if (sy + h > 4096) {
		++epic12_gpu_reject_sy;
		return false;
	}
	const rectangle dest(x, x + w - 1, y, y + h - 1);
	// In-place copies depend on the original per-pixel write order.
	if (epic12_gpu_intersects(sx, sy, w, h, dest)) {
		++epic12_gpu_reject_intersect;
		return false;
	}
	// Direct CPU blit for off-screen staging buffers (x >= 768):
	// Cave CV1000 games use off-screen VRAM (Zones 1 & 2, x >= 768) as scratchpads
	// to composite multi-part sprites with a few tiny draws (<8,192 px) before
	// blitting them onto the visible display (Buffer 0: x < 320, Buffer 1: 384 <= x < 704).
	// Keeping x < 768 ensures both on-screen double buffers remain fully on the GPU.
	if (x >= 768) {
		if (!blend) {
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
			LARGE_INTEGER t0, t1; QueryPerformanceCounter(&t0);
			bool ok = epic12_gpu_staging_blit(x, y, sx, sy, w, h,
				flipx, flipy, transparent, tint_clr->r, tint_clr->g, tint_clr->b);
			QueryPerformanceCounter(&t1);
			epic12_diag_ticks_stag_ident += (UINT64)(t1.QuadPart - t0.QuadPart);
			return ok;
#else
			return epic12_gpu_staging_blit(x, y, sx, sy, w, h,
				flipx, flipy, transparent, tint_clr->r, tint_clr->g, tint_clr->b);
#endif
		}

		// General fallback for complex off-screen staging blits (e.g. blend != 0)
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
		LARGE_INTEGER r0, r1; QueryPerformanceCounter(&r0);
#endif
		Epic12GpuCommand c;
		c.sx = sx; c.sy = sy; c.x = x; c.y = y; c.w = w; c.h = h;
		c.flipx = !!flipx; c.flipy = !!flipy; c.transparent = !!transparent;
		c.blend = !!blend; c.smode = sm; c.dmode = dm; c.sa = sa; c.da = da; c.tint = *tint_clr;
		if (epic12_gpu_count[0] && epic12_gpu_intersects(sx, sy, w, h, epic12_gpu_bounds[0]))
			epic12_gpu_flush(EPIC12_GPU_FLUSH_SOURCE_DEPENDENCY);
		epic12_gpu_cpu_write(x, y, w, h, EPIC12_GPU_FLUSH_CPU_DRAW, true);
#if SALVIA_FBNEO_DIAGNOSTICS
		++epic12_gpu_diag_submit_staging_replay;
		if (epic12_gpu_diag_stag_replay_count < 5 ||
		    (epic12_gpu_diag_stag_replay_count < 10 && epic12_gpu_diag_submit_staging_replay >= 200000)) {
			int s = epic12_gpu_diag_stag_replay_count++;
			epic12_gpu_diag_stag_replay_samples[s][0] = x;
			epic12_gpu_diag_stag_replay_samples[s][1] = y;
			epic12_gpu_diag_stag_replay_samples[s][2] = w;
			epic12_gpu_diag_stag_replay_samples[s][3] = h;
			epic12_gpu_diag_stag_replay_samples[s][4] = sx;
			epic12_gpu_diag_stag_replay_samples[s][5] = sy;
			epic12_gpu_diag_stag_replay_samples[s][6] = ((sm & 7) << 12) | ((dm & 7) << 8) | ((sa & 31) << 2) | (transparent ? 1 : 0);
			epic12_gpu_diag_stag_replay_samples[s][7] = ((da & 31) << 16) | ((tint_clr->r & 63) << 10) | ((tint_clr->g & 63) << 4) | (flipx ? 2 : 0) | (flipy ? 1 : 0);
		}
#endif
		epic12_gpu_replay(c);
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
		QueryPerformanceCounter(&r1);
		epic12_diag_ticks_stag_replay += (UINT64)(r1.QuadPart - r0.QuadPart);
#endif
		return true;
	}

#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
	LARGE_INTEGER o0, o1; QueryPerformanceCounter(&o0);
#endif

#if SALVIA_FBNEO_DIAGNOSTICS
	++epic12_gpu_diag_submit_onscreen;
#endif
	unsigned np = 0;
	int npl[128];
	rectangle m;
	int draw_sx = sx;
	int draw_sy = sy;
	bool is_staging = false;
	// Staging sprites and raster scanlines (sx >= 768) are snapshotted to dedicated
	// snapshot pages (w <= 128 cell shelf, tall column shelf, or wide raster shelf),
	// completely eliminating WAR hazard flushes on bank 768.
	if (sx >= 768 && sy < 4096 && w <= 512 && h <= 256) {
		const int spx0 = sx >> 7, spx1 = (sx + w - 1) >> 7;
		const int spy0 = sy >> 7, spy1 = (sy + h - 1) >> 7;
		if (spx0 == spx1 && spy0 == spy1) {
			is_staging = epic12_gpu_staging_pages[(spy0 << 6) | spx0];
		} else {
			for (int py = spy0; py <= spy1 && !is_staging; ++py) {
				const int row = py << 6;
				for (int px = spx0; px <= spx1; ++px) {
					if (epic12_gpu_staging_pages[row | px]) {
						is_staging = true;
						break;
					}
				}
			}
		}

		if (is_staging) {
#if SALVIA_FBNEO_DIAGNOSTICS
			++epic12_gpu_diag_snap_misses;
#endif
			int snap_x, snap_y;
			if (epic12_gpu_snapshot_alloc(w, h, snap_x, snap_y)) {
				draw_sx = snap_x;
				draw_sy = snap_y;
			} else {
				epic12_gpu_retire_bin0(EPIC12_GPU_FLUSH_SOURCE_PAGES);
				if (epic12_gpu_snapshot_alloc(w, h, snap_x, snap_y)) {
					draw_sx = snap_x;
					draw_sy = snap_y;
				} else {
					draw_sx = sx;
					draw_sy = sy;
				}
			}
		}
	}

	int py0 = draw_sy >> 7, py1 = (draw_sy + h - 1) >> 7;
	int px0 = draw_sx >> 7, px1 = (draw_sx + w - 1) >> 7;

	int fit = epic12_gpu_can_fit(0, dest, draw_sx, draw_sy, w, h, px0, px1, py0, py1, np, npl, m);
	if (fit != 0) {
#if SALVIA_FBNEO_DIAGNOSTICS
		if (fit == 2) ++epic12_gpu_diag_fit2_count;
#endif
		Epic12GpuFlushReason reason0 = (fit == 2) ? EPIC12_GPU_FLUSH_SOURCE_DEPENDENCY :
			((fit == 3) ? EPIC12_GPU_FLUSH_SOURCE_PAGES : EPIC12_GPU_FLUSH_REGION);
		epic12_gpu_retire_bin0(reason0);
		if (is_staging) {
			int snap_x, snap_y;
			if (epic12_gpu_snapshot_alloc(w, h, snap_x, snap_y)) {
				draw_sx = snap_x;
				draw_sy = snap_y;
			} else {
				draw_sx = sx;
				draw_sy = sy;
			}
		}
		py0 = draw_sy >> 7; py1 = (draw_sy + h - 1) >> 7;
		px0 = draw_sx >> 7; px1 = (draw_sx + w - 1) >> 7;
		fit = epic12_gpu_can_fit(0, dest, draw_sx, draw_sy, w, h, px0, px1, py0, py1, np, npl, m);
	}
	if (fit == 0) {
		if (is_staging && draw_sy >= EPIC12_SNAPSHOT_Y) {
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
			LARGE_INTEGER s0, s1; QueryPerformanceCounter(&s0);
#endif
			{
#if defined(_XBOX)
				if (epic12_gpu_ensure_snap_pages()) {
					const int dst_y0 = draw_sy - EPIC12_SNAPSHOT_Y;
					for (int dy = 0; dy < h; ) {
						const int cur_y = dst_y0 + dy;
						const int py = cur_y >> 7, ly = cur_y & 127;
						int ch = 128 - ly; if (ch > h - dy) ch = h - dy;
						for (int dx = 0; dx < w; ) {
							const int cur_x = draw_sx + dx;
							const int px = cur_x >> 7, lx = cur_x & 127;
							int cw = 128 - lx; if (cw > w - dx) cw = w - dx;
							const int sp = (py << 6) | px;
							epic12_snap_page_compact[sp] = true;
							epic12_gpu_copy_rows(
								epic12_snap_pages + (size_t)sp * 16384 + (size_t)ly * 128 + lx,
								128 * sizeof(UINT32),
								m_bitmaps + (size_t)(sy + dy) * EPIC12_VRAM_STRIDE + (sx + dx),
								EPIC12_VRAM_STRIDE * sizeof(UINT32),
								(size_t)cw * sizeof(UINT32), (size_t)ch);
							dx += cw;
						}
						dy += ch;
					}
				} else
#endif
				{
					epic12_gpu_copy_rows(
						m_bitmaps + (size_t)draw_sy * EPIC12_VRAM_STRIDE + draw_sx, EPIC12_VRAM_STRIDE * sizeof(UINT32),
						m_bitmaps + (size_t)sy * EPIC12_VRAM_STRIDE + sx, EPIC12_VRAM_STRIDE * sizeof(UINT32),
						w * sizeof(UINT32), h);
				}
			}
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
			QueryPerformanceCounter(&s1);
			epic12_diag_ticks_snap_copy += (UINT64)(s1.QuadPart - s0.QuadPart);
#endif
#if SALVIA_FBNEO_DIAGNOSTICS
			++epic12_gpu_diag_snapshot_count;
			epic12_gpu_diag_snapshot_pixels += w * h;
#endif
		}
#if SALVIA_FBNEO_DIAGNOSTICS
		++epic12_gpu_diag_bin_hits[0];
#endif
		epic12_gpu_add_to_bin(0, m, np, npl, px0, px1, py0, py1,
			draw_sx, draw_sy, x, y, w, h, flipx, flipy, transparent, blend, sm, dm, sa, da, tint_clr);
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
		QueryPerformanceCounter(&o1);
		epic12_diag_ticks_onscreen_submit += (UINT64)(o1.QuadPart - o0.QuadPart);
#endif
		return true;
	}
#if defined(_XBOX) && SALVIA_FBNEO_DIAGNOSTICS
	QueryPerformanceCounter(&o1);
	epic12_diag_ticks_onscreen_submit += (UINT64)(o1.QuadPart - o0.QuadPart);
#endif
	return false;
}

static void epic12_gpu_cpu_write(int x, int y, int w, int h,
	Epic12GpuFlushReason reason, bool selective)
{
	// Conservative invalidation also handles a wrapped source/large upload.
	// The upload loop can spill across a VRAM row; a geometric rectangle
	// alone would miss the beginning of the next row in that case.
	if (x < 0 || y < 0 || x+w > 8192 || y+h > 4096) {
		epic12_gpu_flush(reason);
		epic12_gpu_reset();
		return;
	}
	if (reason == EPIC12_GPU_FLUSH_CPU_UPLOAD || selective) {
		bool conflict = false;
		if (epic12_gpu_count[0]) {
			if (epic12_gpu_intersects(x, y, w, h, epic12_gpu_bounds[0])) {
				conflict = true;
			} else {
				const int py0 = y >> 7, py1 = (y + h - 1) >> 7;
				const int px0 = x >> 7, px1 = (x + w - 1) >> 7;
				for (int py = py0; py <= py1 && !conflict; ++py) {
					const int row = py << 6;
					for (int px = px0; px <= px1; ++px) {
						if (epic12_gpu_source_pages[0][row | px]) {
							conflict = true;
							break;
						}
					}
				}
			}
		}
		if (conflict) {
			epic12_gpu_flush(reason);
		}
	} else {
		epic12_gpu_flush(reason);
	}
	if (x >= 768) {
		const int dpy0 = y >> 7, dpy1 = (y + h - 1) >> 7;
		const int dpx0 = x >> 7, dpx1 = (x + w - 1) >> 7;
		for (int py = dpy0; py <= dpy1; ++py) {
			const int row = py << 6;
			for (int px = dpx0; px <= dpx1; ++px) {
				epic12_gpu_staging_pages[row | px] = true;
				++epic12_gpu_staging_version[row | px];
			}
		}
	}
	rectangle r(x,x+w-1,y,y+h-1);
	epic12_gpu_invalidate(r);
}
// Software sprite rasterizers clip destination writes; uploads can spill rows
// and must keep the conservative cpu_write path above. Always drain queued
// draws, including for an empty rectangle, preserving the existing ordering.
static void epic12_gpu_cpu_draw(int x, int y, int w, int h, const rectangle &clip)
{
	int x0=x>clip.min_x?x:clip.min_x;
	int y0=y>clip.min_y?y:clip.min_y;
	int x1=x+w-1<clip.max_x?x+w-1:clip.max_x;
	int y1=y+h-1<clip.max_y?y+h-1:clip.max_y;
	if (x1<x0 || y1<y0) {
		return;
	}
	epic12_gpu_cpu_write(x0,y0,x1-x0+1,y1-y0+1,EPIC12_GPU_FLUSH_CPU_DRAW);
}
#endif
