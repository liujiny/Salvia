// Xenos offscreen compositor for EPIC12. All D3D access shares SDL's Present
// lock. A batch ends with one readback; textures are cached across batches.
#ifndef FBNEO_EPIC12_GPU_XBOX_H
#define FBNEO_EPIC12_GPU_XBOX_H
#include <xtl.h>
#include "salvia_fbneo_diagnostics.h"
#include <d3dx9.h>
#include <xgraphics.h>
#include "epic12_gpu_untile.h"
#include "epic12_gpu_region.h"
#include "epic12_gpu_cache.h"
#include "epic12_gpu_alpha.h"
#include "epic12_gpu_tile.h"
#include "epic12_gpu_tile_alpha.h"

extern "C" void *SDL_XBOX_AcquireCoreGpu(unsigned *generation);
extern "C" void SDL_XBOX_ReleaseCoreGpu(void);
extern "C" void SDL_XBOX_SetCoreGpuDiagnostics(void (*callback)(void));
extern "C" void SDL_XBOX_SetCoreGpuAsync(int enabled);
extern "C" unsigned SDL_XBOX_GetCoreGpuFrameInfo(unsigned *presentSequence);
extern "C" void SDL_XBOX_GetCoreGpuPresentStats(unsigned stats[8]);
extern "C" void SDL_XBOX_GetCoreGpuRecoveryStats(unsigned stats[6]);

static D3DDevice *epic12_xenos_device;
static D3DTexture *epic12_xenos_atlas, *epic12_xenos_input, *epic12_xenos_result;
static D3DSurface *epic12_xenos_target;
static D3DVertexShader *epic12_xenos_vs, *epic12_xenos_uniform_vs;
static D3DPixelShader *epic12_xenos_ps, *epic12_xenos_uniform_ps, *epic12_xenos_copy_ps;
static D3DPixelShader *epic12_xenos_fast_ps, *epic12_xenos_feedback_ps;
static D3DVertexDeclaration *epic12_xenos_decl, *epic12_xenos_uniform_decl;
static D3DStateBlock *epic12_xenos_state;
static unsigned epic12_xenos_generation, epic12_xenos_batches;
static UINT64 epic12_xenos_commands, epic12_xenos_pixels, epic12_xenos_readback;
static UINT64 epic12_xenos_draws, epic12_xenos_feedbacks, epic12_xenos_feedback_pixels;
static Epic12GpuVertex epic12_xenos_vertices[EPIC12_GPU_DRAW_RECTS * 3];
struct Epic12GpuUniformVertex { float x, y, u, v; };
static Epic12GpuUniformVertex epic12_xenos_uniform_vertices[EPIC12_GPU_DRAW_RECTS * 3];
typedef char Epic12VertexStrideIs16[(sizeof(Epic12GpuVertex) == 16 && sizeof(Epic12GpuUniformVertex) == 16) ? 1 : -1];

// Write-Combine physical ring vertex buffer + InsertFence segmented reclamation
// (avoids DrawPrimitiveUP CPU copy and command-buffer bloat on bullet-hell batches).
enum {
	EPIC12_RING_BYTES = 1024 * 1024,
	EPIC12_RING_SEGS = 8,
	EPIC12_RING_SEG_BYTES = EPIC12_RING_BYTES / EPIC12_RING_SEGS,
	EPIC12_RING_MAX_CHUNK_VERTS = 2048 * 3
};
static BYTE *epic12_xenos_ring_mem;
static D3DVertexBuffer epic12_xenos_ring_vb;
static UINT32 epic12_xenos_ring_head, epic12_xenos_ring_safe;
static DWORD epic12_xenos_ring_fences[EPIC12_RING_SEGS];
#if SALVIA_FBNEO_DIAGNOSTICS
static UINT64 epic12_xenos_ring_wraps, epic12_xenos_ring_waits, epic12_xenos_ring_bytes;
#endif
static volatile LONG epic12_xenos_notice;
static int epic12_xenos_status, epic12_xenos_error;
static bool epic12_xenos_attributes;
static bool epic12_xenos_specialized, epic12_xenos_fast_transfer;
static bool epic12_xenos_alpha_trim, epic12_xenos_snapshot_reuse, epic12_xenos_tiled;
static bool epic12_xenos_reorder;
static UINT64 epic12_xenos_reordered;
static Epic12GpuAlphaPage epic12_xenos_alpha[256];
static Epic12GpuCommand epic12_xenos_cropped[4096];
static UINT64 epic12_xenos_raster_commands, epic12_xenos_raster_pixels;
#if SALVIA_FBNEO_DIAGNOSTICS
static UINT64 epic12_xenos_state_redundant, epic12_xenos_state_changes;
#endif

// Randomly sample about one in 64 batches to avoid locking to the same
// batch position in every frame. Lock/readback waits include prior GPU work;
// these are not GPU timestamp queries or an estimate of the game's FPS.
struct Epic12GpuTiming { LARGE_INTEGER stamp[8]; };
static UINT64 epic12_xenos_ticks[7], epic12_xenos_peak_ticks, epic12_xenos_peak_detail[7];
static unsigned epic12_xenos_samples, epic12_xenos_last_report;
struct Epic12GpuTimingBucket {
 UINT64 ticks[7], peak;
 unsigned samples, batches;
};
// Sync/async crossed with first-after-Present/later-in-frame.
static Epic12GpuTimingBucket epic12_xenos_timing_buckets[4];
static unsigned epic12_xenos_sample_rng=0x4713bc29u;
static unsigned epic12_xenos_present_sequence, epic12_xenos_present_mode;
static bool epic12_xenos_present_known;
static bool epic12_xenos_sample_batch()
{
 return SALVIA_FBNEO_DIAGNOSTICS != 0;
}

// The worker only publishes an integer. Libretro consumes it on the emulation
// thread after BurnDrvFrame; frontend UI callbacks never run on the GPU worker.
static void epic12_xenos_set_status(int status)
{
	if (epic12_xenos_status == status) return;
	if(status>=2 && status<=6) SDL_XBOX_SetCoreGpuAsync(0);
	epic12_xenos_status = status;
	InterlockedExchange(&epic12_xenos_notice, status);
}

// Name of the resource whose creation failed, for the fallback message above.
static char epic12_xenos_init_step[64];
static unsigned epic12_xenos_init_entry_free;
static unsigned epic12_xenos_init_hr;
static bool epic12_xenos_init_reported;
// Last HRESULT from a shader compile or resource creation, so a failure can
// name both the step and the code that the banner has no room for.
static HRESULT epic12_xenos_last_hr;
static char epic12_xenos_last_error[128] = "";

static unsigned epic12_xenos_free_mb()
{
	MEMORYSTATUS memory; memory.dwLength=sizeof(memory);
	GlobalMemoryStatus(&memory);
	return (unsigned)(memory.dwAvailPhys>>20);
}

const char *epic12_gpu_take_message()
{
	switch (InterlockedExchange(&epic12_xenos_notice, 0)) {
		case 1: return "CV1000 GPU: active (sprite batching)";
		case 2: return "CV1000 GPU: off - CPU rendering";
		case 3:
		{
			// Lead with the failing resource: the frontend truncates the banner
			// to the overlay width, and this fallback only appears on hardware.
			static char message[160];
			sprintf(message,"CV1000 GPU: init@%s free %u->%uMB hr=%08X",
				epic12_xenos_init_step[0]?epic12_xenos_init_step:"unknown",
				epic12_xenos_init_entry_free,epic12_xenos_free_mb(),
				epic12_xenos_init_hr);
			return message;
		}
		case 4: return "CV1000 GPU: CPU fallback - pixel self-test failed";
		case 5: return "CV1000 GPU: CPU fallback - display unavailable";
		case 6:
		{
			static char message[160];
			sprintf(message, "CV1000 GPU: fallback - %s",
				epic12_xenos_last_error[0] ? epic12_xenos_last_error : "transfer failed");
			return message;
		}
		case 7: return "CV1000 GPU: active (compatible batching)";
	}
	return NULL;
}
static bool epic12_xenos_failed, epic12_xenos_validated;
static int epic12_xenos_consecutive_fails = 0;
static Epic12GpuPageCache epic12_xenos_cache;
static unsigned epic12_gpu_batch_page_capacity()
{
	// Keep the proven cross-batch 256-slot cache, but retire the unproven
	// 256-page batch experiment after the user's frame-rate regression.
	return epic12_xenos_cache.capacity < 128 ? epic12_xenos_cache.capacity : 128;
}
static int epic12_xenos_atlas_height = 1024;
static UINT64 epic12_xenos_cache_hits, epic12_xenos_upload_pages, epic12_xenos_input_pixels;
#if SALVIA_FBNEO_DIAGNOSTICS
static unsigned epic12_diag_upload_snap, epic12_diag_upload_vram;
#endif

// Positions are pixel boundaries in a 512x512 target. D3D9 pixel centres
// lie on integers; the half-pixel adjustment is explicit in this shader.
static const char epic12_xenos_shader[] =
"struct V { float2 p:POSITION; float2 uv:TEXCOORD0; float4 tint:TEXCOORD1; float4 mode:TEXCOORD2; };\n"
"struct U { float2 p:POSITION; float2 uv:TEXCOORD0; };\n"
"struct P { float4 p:POSITION; float2 uv:TEXCOORD0; float2 dst:TEXCOORD1; float4 tint:TEXCOORD2; float4 mode:TEXCOORD3; };\n"
"float4 atlasScale:register(c0); // vertex shader constants are separate from pixel constants\n"
"P vs_main(V v) { P o; o.p=float4((v.p.x-0.5)/256.0-1.0,1.0-(v.p.y-0.5)/256.0,0,1); o.uv=v.uv*atlasScale.xy; o.dst=v.p/512.0; o.tint=v.tint; o.mode=v.mode; return o; }\n"
"P vs_uniform(U v) { P o; o.p=float4((v.p.x-0.5)/256.0-1.0,1.0-(v.p.y-0.5)/256.0,0,1); o.uv=v.uv; o.dst=v.p/512.0; o.tint=0; o.mode=0; return o; }\n"
"sampler2D source:register(s0); sampler2D destination:register(s1);\n"
"float4 uniformTint:register(c0); // tint RGB (0..63), source alpha (0..31)\n"
"float4 uniformMode:register(c1); // transparency, blend, destination mode, destination alpha\n"
"float4 copy_main(P p):COLOR0 { return tex2D(source,p.uv); }\n"
"float4 shade(P p, float4 tintAlpha, float4 mode) {\n"
" float4 raw=tex2D(source,p.uv);\n"
" if (mode.x>0.5) clip(raw.a-0.0625);\n"
" float3 s=floor(raw.rgb*(255.0/8.0)+0.001);\n"
" s=min(31.0,floor(s*tintAlpha.rgb/31.0+0.0001));\n"
" if (mode.z>2.5 && mode.z<3.5) s=floor(s*s/31.0+0.0001);\n"
" float3 outc=s;\n"
" if(mode.y>0.5) {\n"
"  if(mode.z>3.5 && mode.z<4.5) {\n"
"   float3 d=floor(tex2D(destination,p.dst).rgb*(255.0/8.0)+0.001);\n"
"   outc=min(31.0,floor((31.0-d)*s/31.0+0.0001)+floor(d*mode.w/31.0+0.0001));\n"
"  } else if(mode.z>1.5 && mode.z<2.5) {\n"
"   float3 d=floor(tex2D(destination,p.dst).rgb*(255.0/8.0)+0.001);\n"
"   outc=min(31.0,floor(d*s/31.0+0.0001)+floor(d*mode.w/31.0+0.0001));\n"
"  } else if(mode.z>0.5 && mode.z<1.5 && tintAlpha.a<0.5) {\n"
"   outc=s;\n"
"  } else {\n"
"   outc=floor(s*tintAlpha.a/31.0+0.0001);\n"
"   if((mode.z>0.5 && mode.z<1.5) || (mode.w>0.5 && mode.w<30.5)) {\n"
"    float3 d=floor(tex2D(destination,p.dst).rgb*(255.0/8.0)+0.001);\n"
"    float3 factor=mode.w;\n"
"    if(mode.z>0.5 && mode.z<1.5) factor=s;\n"
"    outc=min(31.0,outc+floor(d*factor/31.0+0.0001));\n"
"   }\n"
"  }\n"
" }\n"
" return float4(outc*(8.0/255.0),raw.a);\n"
"}\n"
"float4 ps_main(P p):COLOR0 { return shade(p,floor(p.tint+0.5),floor(p.mode+0.5)); }\n"
"float4 ps_uniform(P p):COLOR0 { return shade(p,uniformTint,uniformMode); }\n"
"float4 shade_fast(P p, float4 tintAlpha, float4 mode) {\n"
" float4 raw=tex2D(source,p.uv);\n"
" if(mode.x>0.5) clip(raw.a-0.0625);\n"
" float3 s=floor(raw.rgb*(255.0/8.0)+0.001);\n"
" s=min(31.0,floor(s*tintAlpha.rgb/31.0+0.0001));\n"
" if(mode.z>2.5 && mode.z<3.5) s=floor(s*s/31.0+0.0001);\n"
" float3 outc=s;\n"
" if(mode.y>0.5) {\n"
"  if(mode.z>0.5 && mode.z<1.5) outc=s;\n"
"  else outc=floor(s*tintAlpha.a/31.0+0.0001);\n"
" }\n"
" return float4(outc*(8.0/255.0),raw.a);\n"
"}\n"
"float4 shade_feedback(P p, float4 tintAlpha, float4 mode) {\n"
" float4 raw=tex2D(source,p.uv);\n"
" if(mode.x>0.5) clip(raw.a-0.0625);\n"
" float3 s=floor(raw.rgb*(255.0/8.0)+0.001);\n"
" s=min(31.0,floor(s*tintAlpha.rgb/31.0+0.0001));\n"
" float3 d=floor(tex2D(destination,p.dst).rgb*(255.0/8.0)+0.001);\n"
" float3 outc;\n"
" if(mode.z>3.5 && mode.z<4.5) {\n"
"  outc=min(31.0,floor((31.0-d)*s/31.0+0.0001)+floor(d*mode.w/31.0+0.0001));\n"
" } else if(mode.z>1.5 && mode.z<2.5) {\n"
"  outc=min(31.0,floor(d*s/31.0+0.0001)+floor(d*mode.w/31.0+0.0001));\n"
" } else {\n"
"  outc=floor(s*tintAlpha.a/31.0+0.0001);\n"
"  float3 factor=mode.w;\n"
"  if(mode.z>0.5 && mode.z<1.5) factor=s;\n"
"  outc=min(31.0,outc+floor(d*factor/31.0+0.0001));\n"
" }\n"
" return float4(outc*(8.0/255.0),raw.a);\n"
"}\n"
"float4 ps_fast(P p):COLOR0 { return shade_fast(p,floor(p.tint+0.5),floor(p.mode+0.5)); }\n"
"float4 ps_feedback(P p):COLOR0 { return shade_feedback(p,floor(p.tint+0.5),floor(p.mode+0.5)); }\n";

static void epic12_xenos_log(const char *message)
{
	if (message) {
		strncpy(epic12_xenos_last_error, message, sizeof(epic12_xenos_last_error) - 1);
		epic12_xenos_last_error[sizeof(epic12_xenos_last_error) - 1] = 0;
	}
#if SALVIA_FBNEO_DIAGNOSTICS
	// A separate file works even when frontend logging is disabled.
	FILE *f = fopen("game:\\cv1000-gpu.log", "a");
	// The libretro VFS maps append to UPDATE_EXISTING, which cannot create
	// the first log file. Retry in create mode on its first use.
	if (!f) f = fopen("game:\\cv1000-gpu.log", "w");
	if (f) { fprintf(f,"CV1000 GPU: %s (batches=%u)\n",message,epic12_xenos_batches); fclose(f); }
	bprintf(0,_T("CV1000 GPU: %hs\n"),message);
#endif
}

static void epic12_xenos_report()
{
#if SALVIA_FBNEO_DIAGNOSTICS
	if (epic12_xenos_batches == epic12_xenos_last_report) return;
	char message[512];
	sprintf(message,"session renderer=%s commands=%I64u pixels=%I64u readback_pixels=%I64u",
		epic12_xenos_attributes?"sprite-attributes":"uniform-compatible",
		epic12_xenos_commands,epic12_xenos_pixels,epic12_xenos_readback);
	epic12_xenos_log(message);
	sprintf(message,"pipeline shaders=%s transfer=%s alpha_masks=%s page_upload=%s",
		epic12_xenos_attributes?(epic12_xenos_specialized?"split":"unified"):"uniform",
		epic12_xenos_fast_transfer?"vmx-fused":"sdk-compatible",epic12_alpha_vector_enabled?"vmx-bitpack":"scalar",
		epic12_xenos_tiled && epic12_tile_alpha_enabled && epic12_alpha_vector_enabled && epic12_xenos_alpha_trim?"fused-alpha":"separate");
	epic12_xenos_log(message);
	sprintf(message,"work alpha=%s snapshots=%s atlas_layout=%s raster_commands=%I64u raster_pixels=%I64u",
		epic12_xenos_alpha_trim?"cropped":"full",epic12_xenos_snapshot_reuse?"lookahead":"adjacent",
		epic12_xenos_tiled?"tiled":"linear",epic12_xenos_raster_commands,epic12_xenos_raster_pixels);
	epic12_xenos_log(message);
	sprintf(message,"ordering=%s moved_commands=%I64u",
		epic12_xenos_attributes && epic12_xenos_reorder?"disjoint-lookahead8":"original",epic12_xenos_reordered);
	epic12_xenos_log(message);
#if SALVIA_FBNEO_DIAGNOSTICS
	sprintf(message,"submission draws=%I64u feedback_resolves=%I64u feedback_pixels=%I64u state_redundant=%I64u state_changes=%I64u",
		epic12_xenos_draws,epic12_xenos_feedbacks,epic12_xenos_feedback_pixels,
		epic12_xenos_state_redundant,epic12_xenos_state_changes);
#else
	sprintf(message,"submission draws=%I64u feedback_resolves=%I64u feedback_pixels=%I64u",
		epic12_xenos_draws,epic12_xenos_feedbacks,epic12_xenos_feedback_pixels);
#endif
	epic12_xenos_log(message);
#if SALVIA_FBNEO_DIAGNOSTICS
	sprintf(message,"atlas slots=%d batch_page_limit=%u hits=%I64u upload_pages=%I64u upload_bytes=%I64u (snap_up=%u vram_up=%u) input_pixels=%I64u",
		epic12_xenos_cache.capacity,epic12_gpu_batch_page_capacity(),epic12_xenos_cache_hits,epic12_xenos_upload_pages,
		epic12_xenos_upload_pages*65536,epic12_diag_upload_snap,epic12_diag_upload_vram,epic12_xenos_input_pixels);
#else
	sprintf(message,"atlas slots=%d batch_page_limit=%u hits=%I64u upload_pages=%I64u upload_bytes=%I64u input_pixels=%I64u",
		epic12_xenos_cache.capacity,epic12_gpu_batch_page_capacity(),epic12_xenos_cache_hits,epic12_xenos_upload_pages,
		epic12_xenos_upload_pages*65536,epic12_xenos_input_pixels);
#endif
	epic12_xenos_log(message);
	LARGE_INTEGER frequency;
	sprintf(message,"flushes end=%u source_pages=%u region=%u source_dependency=%u command_limit=%u cpu_upload=%u cpu_draw=%u other=%u small_cpu=%u gpu_fallback=%u",
		epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_END_LIST],
		epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_SOURCE_PAGES],
		epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_REGION],
		epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_SOURCE_DEPENDENCY],
		epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_COMMAND_LIMIT],
		epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_CPU_UPLOAD],
		epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_CPU_DRAW],
		epic12_gpu_flush_reasons[EPIC12_GPU_FLUSH_OTHER],
		epic12_gpu_flush_small_cpu,epic12_gpu_flush_render_fallback);
	epic12_xenos_log(message);
#if SALVIA_FBNEO_DIAGNOSTICS
	sprintf(message, "diag_staging snapshots=%u pixels=%u hits=%u misses=%u | src_dep fit2=%u raw768=%u war768=%u",
		epic12_gpu_diag_snapshot_count, epic12_gpu_diag_snapshot_pixels,
		epic12_gpu_diag_snap_hits, epic12_gpu_diag_snap_misses,
		epic12_gpu_diag_fit2_count, epic12_gpu_diag_raw768_count, epic12_gpu_diag_war768_count);
#else
	sprintf(message, "diag_staging snapshots=%u pixels=%u | src_dep fit2=%u raw768=%u war768=%u",
		epic12_gpu_diag_snapshot_count, epic12_gpu_diag_snapshot_pixels,
		epic12_gpu_diag_fit2_count, epic12_gpu_diag_raw768_count, epic12_gpu_diag_war768_count);
#endif
	epic12_xenos_log(message);
	sprintf(message, "diag_blits clip=%u stag_ident=%u stag_replay=%u onscreen=%u",
		epic12_gpu_diag_submit_clip, epic12_gpu_diag_submit_staging_ident,
		epic12_gpu_diag_submit_staging_replay, epic12_gpu_diag_submit_onscreen);
	epic12_xenos_log(message);
	for (int s = 0; s < epic12_gpu_diag_stag_sample_count; ++s) {
		sprintf(message, "diag_stag_sample %d: dst=(%d,%d,%d,%d) src=(%d,%d) fl=0x%04x tint=(%d,%d,%d)",
			s, epic12_gpu_diag_stag_samples[s][0], epic12_gpu_diag_stag_samples[s][1],
			epic12_gpu_diag_stag_samples[s][2], epic12_gpu_diag_stag_samples[s][3],
			epic12_gpu_diag_stag_samples[s][4], epic12_gpu_diag_stag_samples[s][5],
			epic12_gpu_diag_stag_samples[s][6],
			(epic12_gpu_diag_stag_samples[s][7] >> 16) & 0xff,
			(epic12_gpu_diag_stag_samples[s][7] >> 8) & 0xff,
			epic12_gpu_diag_stag_samples[s][7] & 0xff);
		epic12_xenos_log(message);
	}
	for (int s = 0; s < epic12_gpu_diag_stag_replay_count; ++s) {
		sprintf(message, "diag_stag_replay %d: dst=(%d,%d,%d,%d) src=(%d,%d) sm=%d dm=%d sa=%d tr=%d da=%d",
			s, epic12_gpu_diag_stag_replay_samples[s][0], epic12_gpu_diag_stag_replay_samples[s][1],
			epic12_gpu_diag_stag_replay_samples[s][2], epic12_gpu_diag_stag_replay_samples[s][3],
			epic12_gpu_diag_stag_replay_samples[s][4], epic12_gpu_diag_stag_replay_samples[s][5],
			(epic12_gpu_diag_stag_replay_samples[s][6] >> 12) & 7,
			(epic12_gpu_diag_stag_replay_samples[s][6] >> 8) & 7,
			(epic12_gpu_diag_stag_replay_samples[s][6] >> 2) & 31,
			epic12_gpu_diag_stag_replay_samples[s][6] & 1,
			(epic12_gpu_diag_stag_replay_samples[s][7] >> 16) & 31);
		epic12_xenos_log(message);
	}
	sprintf(message, "diag_stag_buckets opq=(%u/%I64u,%u/%I64u,%u/%I64u,%u/%I64u) tr=(%u/%I64u,%u/%I64u,%u/%I64u) flip=%u/%I64u",
		epic12_diag_stag_bucket_calls[0], (unsigned __int64)epic12_diag_stag_bucket_px[0],
		epic12_diag_stag_bucket_calls[1], (unsigned __int64)epic12_diag_stag_bucket_px[1],
		epic12_diag_stag_bucket_calls[2], (unsigned __int64)epic12_diag_stag_bucket_px[2],
		epic12_diag_stag_bucket_calls[3], (unsigned __int64)epic12_diag_stag_bucket_px[3],
		epic12_diag_stag_bucket_calls[4], (unsigned __int64)epic12_diag_stag_bucket_px[4],
		epic12_diag_stag_bucket_calls[5], (unsigned __int64)epic12_diag_stag_bucket_px[5],
		epic12_diag_stag_bucket_calls[6], (unsigned __int64)epic12_diag_stag_bucket_px[6],
		epic12_diag_stag_bucket_calls[7], (unsigned __int64)epic12_diag_stag_bucket_px[7]);
	epic12_xenos_log(message);
	sprintf(message, "diag_dep true=%u false=%u (%.1f%% false) c1=%u c2_4=%u c5_16=%u c17_64=%u c_gt64=%u",
		epic12_gpu_diag_dep_true, epic12_gpu_diag_dep_false,
		(epic12_gpu_diag_dep_true + epic12_gpu_diag_dep_false) ?
			(100.0 * epic12_gpu_diag_dep_false / (epic12_gpu_diag_dep_true + epic12_gpu_diag_dep_false)) : 0.0,
		epic12_gpu_diag_dep_count_buckets[0], epic12_gpu_diag_dep_count_buckets[1],
		epic12_gpu_diag_dep_count_buckets[2], epic12_gpu_diag_dep_count_buckets[3],
		epic12_gpu_diag_dep_count_buckets[4]);
	epic12_xenos_log(message);
	sprintf(message, "diag_reg exceed_x=%u exceed_y=%u c1=%u c2_4=%u c5_16=%u c17_64=%u c_gt64=%u",
		epic12_gpu_diag_reg_exceed_x, epic12_gpu_diag_reg_exceed_y,
		epic12_gpu_diag_reg_count_buckets[0], epic12_gpu_diag_reg_count_buckets[1],
		epic12_gpu_diag_reg_count_buckets[2], epic12_gpu_diag_reg_count_buckets[3],
		epic12_gpu_diag_reg_count_buckets[4]);
	epic12_xenos_log(message);
	sprintf(message, "diag_reg_detail clip_fs=%u clip_scr=%u span_512_1k=%u 1k_2k=%u 2k_4k=%u ge4k=%u",
		epic12_gpu_diag_reg_clip_fs, epic12_gpu_diag_reg_clip_scr,
		epic12_gpu_diag_reg_span[0], epic12_gpu_diag_reg_span[1],
		epic12_gpu_diag_reg_span[2], epic12_gpu_diag_reg_span[3]);
	epic12_xenos_log(message);
	for (int s = 0; s < epic12_gpu_diag_reg_sample_count; ++s) {
		sprintf(message, "diag_reg_sample %d: bounds=[%d..%d] incoming=[%d..%d] clip=[%d..%d]",
			s, epic12_gpu_diag_reg_samples[s][0], epic12_gpu_diag_reg_samples[s][1],
			epic12_gpu_diag_reg_samples[s][2], epic12_gpu_diag_reg_samples[s][3],
			epic12_gpu_diag_reg_samples[s][4], epic12_gpu_diag_reg_samples[s][5]);
		epic12_xenos_log(message);
	}
	sprintf(message, "diag_bins hits=[%u,%u,%u,%u,%u,%u,%u,%u]",
		epic12_gpu_diag_bin_hits[0], epic12_gpu_diag_bin_hits[1],
		epic12_gpu_diag_bin_hits[2], epic12_gpu_diag_bin_hits[3],
		epic12_gpu_diag_bin_hits[4], epic12_gpu_diag_bin_hits[5],
		epic12_gpu_diag_bin_hits[6], epic12_gpu_diag_bin_hits[7]);
	epic12_xenos_log(message);
	sprintf(message, "diag_cfail c_dest=%u c_raw=%u", epic12_gpu_diag_c_dest, epic12_gpu_diag_c_raw);
	epic12_xenos_log(message);
	for (int s = 0; s < epic12_gpu_diag_cfail_sample_count; ++s) {
		sprintf(message, "diag_cfail_sample %d: b0=[%d..%d] in_dest=[%d..%d] in_src=[%d..%d] fail=%s c_idx=%d",
			s, epic12_gpu_diag_cfail_samples[s][0], epic12_gpu_diag_cfail_samples[s][1],
			epic12_gpu_diag_cfail_samples[s][2], epic12_gpu_diag_cfail_samples[s][3],
			epic12_gpu_diag_cfail_samples[s][4], epic12_gpu_diag_cfail_samples[s][5],
			epic12_gpu_diag_cfail_samples[s][6] == 1 ? "dest_overlap" : "raw_hazard",
			epic12_gpu_diag_cfail_samples[s][7]);
		epic12_xenos_log(message);
	}
	sprintf(message, "staging_column_rows groups=%u commands=%u pixels=%u counters=cumulative",
		epic12_gpu_diag_column_groups, epic12_gpu_diag_column_commands, epic12_gpu_diag_column_pixels);
	epic12_xenos_log(message);
	sprintf(message, "diag_small_cpu lt512=%u 512_2k=%u 2k_4k=%u 4k_8k=%u",
		epic12_gpu_diag_small_cpu_buckets[0], epic12_gpu_diag_small_cpu_buckets[1],
		epic12_gpu_diag_small_cpu_buckets[2], epic12_gpu_diag_small_cpu_buckets[3]);
	epic12_xenos_log(message);
	for (int s = 0; s < epic12_gpu_diag_small_cpu_sample_count; ++s) {
		sprintf(message, "diag_small_sample %d: bin=%d count=%d px=%d bounds=[%d..%d] reason=%d",
			s, epic12_gpu_diag_small_cpu_samples[s][5],
			epic12_gpu_diag_small_cpu_samples[s][0], epic12_gpu_diag_small_cpu_samples[s][1],
			epic12_gpu_diag_small_cpu_samples[s][2], epic12_gpu_diag_small_cpu_samples[s][3],
			epic12_gpu_diag_small_cpu_samples[s][4]);
		epic12_xenos_log(message);
	}
	for (int s = 0; s < epic12_gpu_diag_war_sample_count; ++s) {
		sprintf(message, "diag_war_sample %d: CPU dst=(%d,%d,%d,%d) src=(%d,%d) | GPU cmd#%d/%d src=(%d,%d,%d,%d) dst=(%d,%d) pg=%d rect_hit=%d",
			s, epic12_gpu_diag_war_samples[s][0], epic12_gpu_diag_war_samples[s][1],
			epic12_gpu_diag_war_samples[s][2], epic12_gpu_diag_war_samples[s][3],
			epic12_gpu_diag_war_samples[s][4], epic12_gpu_diag_war_samples[s][5],
			epic12_gpu_diag_war_samples[s][16], epic12_gpu_diag_war_samples[s][21],
			epic12_gpu_diag_war_samples[s][6], epic12_gpu_diag_war_samples[s][7],
			epic12_gpu_diag_war_samples[s][17], epic12_gpu_diag_war_samples[s][18],
			epic12_gpu_diag_war_samples[s][8], epic12_gpu_diag_war_samples[s][9],
			epic12_gpu_diag_war_samples[s][22],
			epic12_gpu_diag_war_samples[s][23]);
		epic12_xenos_log(message);
	}
	sprintf(message,"rejections blend=%u size=%u oob=%u sy=%u intersect=%u",
		epic12_gpu_reject_blend,epic12_gpu_reject_size,epic12_gpu_reject_oob,
		epic12_gpu_reject_sy,epic12_gpu_reject_intersect);
	epic12_xenos_log(message);
	for (int s = 0; s < 8; ++s) {
		for (int d = 0; d < 8; ++d) {
			if (epic12_gpu_reject_smode_dmode[s][d]) {
				sprintf(message, "reject_mode smode=%d dmode=%d count=%u",
					s, d, epic12_gpu_reject_smode_dmode[s][d]);
				epic12_xenos_log(message);
			}
		}
	}
	if (epic12_xenos_samples && QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0) {
		double ms=1000.0/((double)frequency.QuadPart*epic12_xenos_samples);
		sprintf(message,"sampled_batch_cpu_ms samples=%u lock=%.3f upload=%.3f alpha_plan=%.3f submit=%.3f readback_wait=%.3f untile_mask=%.3f peak_total=%.3f",
			epic12_xenos_samples,epic12_xenos_ticks[0]*ms,(epic12_xenos_ticks[1]+epic12_xenos_ticks[3])*ms,
			epic12_xenos_ticks[2]*ms,epic12_xenos_ticks[4]*ms,epic12_xenos_ticks[5]*ms,epic12_xenos_ticks[6]*ms,
			(double)epic12_xenos_peak_ticks*1000.0/(double)frequency.QuadPart);
		epic12_xenos_log(message);
		double pms=1000.0/(double)frequency.QuadPart;
		sprintf(message,"peak_batch_cpu_ms lock=%.3f source_upload=%.3f plan=%.3f input_upload=%.3f submit=%.3f readback_wait=%.3f untile_mask=%.3f total=%.3f",
			epic12_xenos_peak_detail[0]*pms,epic12_xenos_peak_detail[1]*pms,epic12_xenos_peak_detail[2]*pms,
			epic12_xenos_peak_detail[3]*pms,epic12_xenos_peak_detail[4]*pms,epic12_xenos_peak_detail[5]*pms,
			epic12_xenos_peak_detail[6]*pms,(double)epic12_xenos_peak_ticks*pms);
		epic12_xenos_log(message);
		sprintf(message,"blit_exec_detail stag_ident_ms=%.3f stag_replay_ms=%.3f snap_copy_ms=%.3f onscreen_submit_ms=%.3f",
			epic12_diag_ticks_stag_ident*pms,epic12_diag_ticks_stag_replay*pms,
			epic12_diag_ticks_snap_copy*pms,epic12_diag_ticks_onscreen_submit*pms);
		epic12_xenos_log(message);
	}
	if (thready.diag_wait_samples && QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0) {
		double wait_ms=1000.0/((double)frequency.QuadPart*thready.diag_wait_samples);
		sprintf(message,"worker_wait sampling=random-1-in-64 jobs=%u waits=%u samples=%u avg_ms=%.3f peak_ms=%.3f",
			thready.diag_jobs,thready.diag_wait_calls,thready.diag_wait_samples,
			thready.diag_wait_ticks*wait_ms,(double)thready.diag_wait_peak*1000.0/(double)frequency.QuadPart);
		epic12_xenos_log(message);
	}
	sprintf(message,"presentation=%s sampling=random-1-in-64",
        epic12_xenos_present_mode==1?"async-vsync":(epic12_xenos_present_mode==2?"sync-fallback":"normal"));
    epic12_xenos_log(message);
	sprintf(message,"vb_ring active=%d bytes=%I64u wraps=%I64u waits=%I64u",
		epic12_xenos_ring_mem ? 1 : 0, (unsigned __int64)epic12_xenos_ring_bytes,
		(unsigned __int64)epic12_xenos_ring_wraps, (unsigned __int64)epic12_xenos_ring_waits);
	epic12_xenos_log(message);
	unsigned presentStats[8];
	SDL_XBOX_GetCoreGpuPresentStats(presentStats);
	sprintf(message,"present_state requested=%u active=%u failed=%u retained=%u sequence=%u activations=%u fallbacks=%u timeouts=%u",
		presentStats[0],presentStats[1],presentStats[2],presentStats[3],
		presentStats[4],presentStats[5],presentStats[6],presentStats[7]);
	epic12_xenos_log(message);
	unsigned recoveryStats[6];
	SDL_XBOX_GetCoreGpuRecoveryStats(recoveryStats);
	sprintf(message,"present_recovery reason=%u forced=%u attempts=%u last_epoch=%u ui_state=%u listener=%u",
		recoveryStats[0],recoveryStats[1],recoveryStats[2],recoveryStats[3],recoveryStats[4],recoveryStats[5]);
	epic12_xenos_log(message);
    if(QueryPerformanceFrequency(&frequency) && frequency.QuadPart>0) {
        for(int i=0;i<4;++i) {
            const Epic12GpuTimingBucket &bucket=epic12_xenos_timing_buckets[i];
            if(!bucket.batches) continue;
            double ms=bucket.samples?1000.0/((double)frequency.QuadPart*bucket.samples):0;
            sprintf(message,"batch_timing mode=%s position=%s batches=%u samples=%u lock=%.3f source_upload=%.3f plan=%.3f input_upload=%.3f submit=%.3f readback_wait=%.3f untile_mask=%.3f peak_total=%.3f",
                i<2?"normal":"async",(i&1)?"later":"after-present",bucket.batches,bucket.samples,
                bucket.ticks[0]*ms,bucket.ticks[1]*ms,bucket.ticks[2]*ms,bucket.ticks[3]*ms,
                bucket.ticks[4]*ms,bucket.ticks[5]*ms,bucket.ticks[6]*ms,
                (double)bucket.peak*1000.0/(double)frequency.QuadPart);
            epic12_xenos_log(message);
        }
    }
	epic12_xenos_last_report=epic12_xenos_batches;
#endif
}

// Registered/unregistered on the emulation thread. Pause callbacks run there
// too. Join before touching counters, without holding SDL's GPU lock.
static void epic12_xenos_pause_diagnostics()
{
	thready.notify_wait();
	// This is independent of successful GPU batches, including GPU-Off runs.
	cv1k_review_report(epic12_xenos_log);
	epic12_xenos_report();
}

static void epic12_gpu_invalidate(const rectangle &r)
{
	epic12_xenos_cache.invalidate(r.min_x,r.min_y,r.max_x,r.max_y);
}

static void epic12_gpu_reset()
{
	epic12_xenos_cache.clear();
	for (int b = 0; b < EPIC12_GPU_BINS; ++b) {
		epic12_gpu_count[b] = 0;
		epic12_gpu_pixels[b] = 0;
		epic12_gpu_source_count[b] = 0;
		memset(epic12_gpu_source_pages[b], 0, sizeof(epic12_gpu_source_pages[b]));
		memset(epic12_gpu_dest_pages[b], 0, sizeof(epic12_gpu_dest_pages[b]));
	}
	epic12_gpu_snapshot_reset();
	epic12_gpu_staging_reset();
}

static void epic12_xenos_ring_init()
{
	if (epic12_xenos_ring_mem) return;
	epic12_xenos_ring_mem = (BYTE*)XPhysicalAlloc(
		EPIC12_RING_BYTES, MAXULONG_PTR, 4096, PAGE_READWRITE | PAGE_WRITECOMBINE);
	if (!epic12_xenos_ring_mem) {
		epic12_xenos_log("WC vertex ring alloc failed; using DrawPrimitiveUP");
		return;
	}
	XGSetVertexBufferHeader(EPIC12_RING_BYTES, 0, D3DPOOL_DEFAULT, 0, &epic12_xenos_ring_vb);
	XGOffsetResourceAddress(&epic12_xenos_ring_vb, epic12_xenos_ring_mem);
	epic12_xenos_ring_head = 0;
	epic12_xenos_ring_safe = 0;
	memset(epic12_xenos_ring_fences, 0, sizeof(epic12_xenos_ring_fences));
}

static void epic12_xenos_ring_release()
{
	if (epic12_xenos_ring_mem) {
		XPhysicalFree(epic12_xenos_ring_mem);
		epic12_xenos_ring_mem = NULL;
	}
	epic12_xenos_ring_head = 0;
	epic12_xenos_ring_safe = 0;
	memset(epic12_xenos_ring_fences, 0, sizeof(epic12_xenos_ring_fences));
}

static void *epic12_xenos_ring_reserve(D3DDevice *d, UINT32 bytes, UINT32 *out_byte_off)
{
	if (!epic12_xenos_ring_mem || !bytes) return NULL;
	UINT32 aligned = (bytes + 127u) & ~127u;
	if (aligned > EPIC12_RING_BYTES) return NULL;
	if (epic12_xenos_ring_head + aligned > EPIC12_RING_BYTES) {
		if (epic12_xenos_ring_head < EPIC12_RING_BYTES) {
			DWORD f = d->InsertFence();
			UINT32 s0 = epic12_xenos_ring_head / EPIC12_RING_SEG_BYTES;
			for (UINT32 s = s0; s < EPIC12_RING_SEGS; ++s)
				epic12_xenos_ring_fences[s] = f;
		}
		epic12_xenos_ring_head = 0;
		epic12_xenos_ring_safe = 0;
#if SALVIA_FBNEO_DIAGNOSTICS
		++epic12_xenos_ring_wraps;
#endif
	}
	UINT32 end = epic12_xenos_ring_head + aligned;
	if (end > epic12_xenos_ring_safe) {
		UINT32 to = (end + EPIC12_RING_SEG_BYTES - 1u) & ~(EPIC12_RING_SEG_BYTES - 1u);
		if (to > EPIC12_RING_BYTES) to = EPIC12_RING_BYTES;
		UINT32 s0 = epic12_xenos_ring_safe / EPIC12_RING_SEG_BYTES;
		UINT32 s1 = to / EPIC12_RING_SEG_BYTES;
		for (UINT32 s = s0; s < s1 && s < EPIC12_RING_SEGS; ++s) {
			DWORD f = epic12_xenos_ring_fences[s];
			if (f) {
				if (d->IsFencePending(f)) {
					d->BlockOnFence(f);
#if SALVIA_FBNEO_DIAGNOSTICS
					++epic12_xenos_ring_waits;
#endif
				}
				epic12_xenos_ring_fences[s] = 0;
			}
		}
		epic12_xenos_ring_safe = to;
	}
	*out_byte_off = epic12_xenos_ring_head;
	return epic12_xenos_ring_mem + epic12_xenos_ring_head;
}

static void epic12_xenos_ring_draw(D3DDevice *d, UINT32 byte_off, int vertices, bool count_draw)
{
	if (!vertices) return;
	UINT32 bytes = (UINT32)vertices * 16u;
	UINT32 aligned = (bytes + 127u) & ~127u;
	d->DrawVertices(D3DPT_RECTLIST, byte_off >> 4, (UINT)vertices);
	UINT32 old_seg = byte_off / EPIC12_RING_SEG_BYTES;
	UINT32 new_head = byte_off + aligned;
	if (new_head > EPIC12_RING_BYTES) new_head = EPIC12_RING_BYTES;
	UINT32 new_seg = new_head / EPIC12_RING_SEG_BYTES;
	if (new_seg > old_seg) {
		DWORD f = d->InsertFence();
		for (UINT32 s = old_seg; s < new_seg && s < EPIC12_RING_SEGS; ++s)
			epic12_xenos_ring_fences[s] = f;
	}
	epic12_xenos_ring_head = new_head;
#if SALVIA_FBNEO_DIAGNOSTICS
	epic12_xenos_ring_bytes += bytes;
#endif
	if (count_draw) ++epic12_xenos_draws;
}

static void epic12_xenos_release()
{
	epic12_xenos_ring_release();
#define EPIC12_RELEASE(p) if(p) { (p)->Release(); (p)=NULL; }
	EPIC12_RELEASE(epic12_xenos_state);
	EPIC12_RELEASE(epic12_xenos_decl);
	EPIC12_RELEASE(epic12_xenos_uniform_decl);
	EPIC12_RELEASE(epic12_xenos_vs);
	EPIC12_RELEASE(epic12_xenos_uniform_vs);
	EPIC12_RELEASE(epic12_xenos_ps);
	EPIC12_RELEASE(epic12_xenos_fast_ps);
	EPIC12_RELEASE(epic12_xenos_feedback_ps);
	EPIC12_RELEASE(epic12_xenos_uniform_ps);
	EPIC12_RELEASE(epic12_xenos_copy_ps);
	EPIC12_RELEASE(epic12_xenos_atlas);
	EPIC12_RELEASE(epic12_xenos_input);
	EPIC12_RELEASE(epic12_xenos_result);
	EPIC12_RELEASE(epic12_xenos_target);
#undef EPIC12_RELEASE
	epic12_xenos_validated=false;
	epic12_gpu_reset();
}

static void epic12_gpu_exit()
{
	epic12_gpu_free_snap_pages();
	SDL_XBOX_SetCoreGpuDiagnostics(NULL);
	SDL_XBOX_SetCoreGpuAsync(0);
	epic12_xenos_report();
	unsigned generation;
	D3DDevice *d=(D3DDevice*)SDL_XBOX_AcquireCoreGpu(&generation);
	if (d) {
		d->BlockUntilIdle();
		epic12_xenos_release();
		SDL_XBOX_ReleaseCoreGpu();
	}
	epic12_xenos_device=NULL;
	epic12_xenos_failed=false;
	epic12_xenos_batches=0;
	epic12_xenos_commands=epic12_xenos_pixels=epic12_xenos_readback=0;
	epic12_xenos_draws=epic12_xenos_feedbacks=epic12_xenos_feedback_pixels=0;
	epic12_xenos_cache_hits=epic12_xenos_upload_pages=epic12_xenos_input_pixels=0;
	epic12_xenos_raster_commands=epic12_xenos_raster_pixels=0; epic12_xenos_reordered=0;
#if SALVIA_FBNEO_DIAGNOSTICS
	epic12_xenos_ring_wraps=epic12_xenos_ring_waits=epic12_xenos_ring_bytes=0;
#endif
	memset(epic12_xenos_ticks,0,sizeof(epic12_xenos_ticks));
	epic12_xenos_peak_ticks=0; epic12_xenos_samples=epic12_xenos_last_report=0;
    memset(epic12_xenos_timing_buckets,0,sizeof(epic12_xenos_timing_buckets));
    epic12_xenos_sample_rng=0x4713bc29u; epic12_xenos_present_known=false;
    epic12_xenos_present_mode=epic12_xenos_present_sequence=0;
	epic12_xenos_status=epic12_xenos_error=0;
	InterlockedExchange(&epic12_xenos_notice,0);
}

static bool epic12_xenos_compile(const char *entry, const char *profile, ID3DXBuffer **code)
{
	ID3DXBuffer *error=NULL;
	HRESULT hr=D3DXCompileShader(epic12_xenos_shader,(UINT)strlen(epic12_xenos_shader),NULL,NULL,
		entry,profile,0,code,&error,NULL);
	epic12_xenos_last_hr=hr;
	if (error) { if (FAILED(hr)) epic12_xenos_log((const char*)error->GetBufferPointer()); error->Release(); }
	return SUCCEEDED(hr) && *code;
}

static bool epic12_xenos_create_pixel_shader(const char *entry, D3DPixelShader **shader)
{
	ID3DXBuffer *code=NULL;
	if(!epic12_xenos_compile(entry,"ps_3_0",&code)) return false;
	HRESULT hr=epic12_xenos_device->CreatePixelShader((DWORD*)code->GetBufferPointer(),shader);
	epic12_xenos_last_hr=hr;
	code->Release();
	return SUCCEEDED(hr);
}

// Only source-cache capacity changes: each batch still uses at most 128 pages.
// Allocate after mandatory GPU resources; low-memory machines retain 128 slots.
static bool epic12_xenos_create_atlas(int capacity)
{
	if(epic12_xenos_atlas) { epic12_xenos_atlas->Release(); epic12_xenos_atlas=NULL; }
	epic12_xenos_cache.reset(capacity);
	epic12_xenos_atlas_height=capacity*8;
	HRESULT hr=epic12_xenos_device->CreateTexture(2048,epic12_xenos_atlas_height,1,0,
		(epic12_xenos_tiled?D3DFMT_A8R8G8B8:D3DFMT_LIN_A8R8G8B8),D3DPOOL_DEFAULT,&epic12_xenos_atlas,NULL);
	epic12_xenos_last_hr=hr;
	return SUCCEEDED(hr);
}

// Record the failing step and keep the false return readable at each call site.
// The banner is clipped to the overlay width on hardware, so the first failure
// of a boot is also written once to a file with the HRESULT and the free-memory
// delta. This runs only when the GPU path is about to be lost.
static bool epic12_xenos_init_failed(const char *step, HRESULT hr)
{
	unsigned i=0;
	if (step) while (step[i] && i+1<sizeof(epic12_xenos_init_step)) { epic12_xenos_init_step[i]=step[i]; ++i; }
	epic12_xenos_init_step[i]=0;
	epic12_xenos_init_hr=(unsigned)hr;
	if(!epic12_xenos_init_reported) {
		epic12_xenos_init_reported=true;
		FILE *f=fopen("game:\\cv1000-gpu.log","a");
		if(!f) f=fopen("game:\\cv1000-gpu.log","w");
		if(f) {
			fprintf(f,"CV1000 GPU: INIT FAILED step=%s hr=0x%08X free=%uMB->%uMB "
				"tiled=%d fast_transfer=%d alpha_vector=%d tile_alpha=%d cache=%u "
				"specialized=%d attributes=%d (batches=%u)\n",
				epic12_xenos_init_step,(unsigned)hr,epic12_xenos_init_entry_free,
				epic12_xenos_free_mb(),epic12_xenos_tiled?1:0,epic12_xenos_fast_transfer?1:0,
				epic12_alpha_vector_enabled?1:0,epic12_tile_alpha_enabled?1:0,
				epic12_xenos_cache.capacity,epic12_xenos_specialized?1:0,
				epic12_xenos_attributes?1:0,epic12_xenos_batches);
			fclose(f);
		}
	}
	return false;
}

static bool epic12_xenos_create()
{
	D3DDevice *d=epic12_xenos_device;
	ID3DXBuffer *code=NULL;
	HRESULT hr;
	epic12_xenos_init_entry_free=epic12_xenos_free_mb();
	if (!epic12_xenos_compile("vs_main","vs_3_0",&code)) return epic12_xenos_init_failed("vs_main shader",epic12_xenos_last_hr);
	hr=d->CreateVertexShader((DWORD*)code->GetBufferPointer(),&epic12_xenos_vs); code->Release(); code=NULL;
	if (FAILED(hr)) return epic12_xenos_init_failed("vs_main create",hr);
	if (!epic12_xenos_compile("vs_uniform","vs_3_0",&code)) return epic12_xenos_init_failed("vs_uniform shader",epic12_xenos_last_hr);
	hr=d->CreateVertexShader((DWORD*)code->GetBufferPointer(),&epic12_xenos_uniform_vs); code->Release(); code=NULL;
	if (FAILED(hr)) return epic12_xenos_init_failed("vs_uniform create",hr);
	if (!epic12_xenos_compile("ps_uniform","ps_3_0",&code)) return epic12_xenos_init_failed("ps_uniform shader",epic12_xenos_last_hr);
	hr=d->CreatePixelShader((DWORD*)code->GetBufferPointer(),&epic12_xenos_uniform_ps); code->Release(); code=NULL;
	if (FAILED(hr)) return epic12_xenos_init_failed("ps_uniform create",hr);
	// Keep the already tested uniform path if the new shader cannot be used.
	epic12_xenos_attributes=false;
	if (epic12_xenos_compile("ps_main","ps_3_0",&code)) {
		hr=d->CreatePixelShader((DWORD*)code->GetBufferPointer(),&epic12_xenos_ps); code->Release(); code=NULL;
		epic12_xenos_attributes=SUCCEEDED(hr);
	}
	epic12_xenos_specialized=epic12_xenos_attributes &&
		epic12_xenos_create_pixel_shader("ps_fast",&epic12_xenos_fast_ps) &&
		epic12_xenos_create_pixel_shader("ps_feedback",&epic12_xenos_feedback_ps);
	if (!epic12_xenos_compile("copy_main","ps_3_0",&code)) return epic12_xenos_init_failed("copy_main shader",epic12_xenos_last_hr);
	hr=d->CreatePixelShader((DWORD*)code->GetBufferPointer(),&epic12_xenos_copy_ps); code->Release();
	if (FAILED(hr)) return epic12_xenos_init_failed("copy_main create",hr);
	D3DVERTEXELEMENT9 elements[]={
		{0,0,D3DDECLTYPE_USHORT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
		{0,4,D3DDECLTYPE_USHORT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,0},
		{0,8,D3DDECLTYPE_UBYTE4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,1},
		{0,12,D3DDECLTYPE_UBYTE4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,2},D3DDECL_END()};
	hr=d->CreateVertexDeclaration(elements,&epic12_xenos_decl);
	if (FAILED(hr)) return epic12_xenos_init_failed("vertex declaration",hr);
	D3DVERTEXELEMENT9 uniformElements[]={
		{0,0,D3DDECLTYPE_FLOAT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
		{0,8,D3DDECLTYPE_FLOAT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};
	hr=d->CreateVertexDeclaration(uniformElements,&epic12_xenos_uniform_decl);
	if (FAILED(hr)) return epic12_xenos_init_failed("uniform declaration",hr);
	hr=d->CreateStateBlock(D3DSBT_ALL,&epic12_xenos_state);
	if (FAILED(hr)) return epic12_xenos_init_failed("state block",hr);
	hr=d->CreateTexture(512,512,1,0,D3DFMT_LIN_A8R8G8B8,D3DPOOL_DEFAULT,&epic12_xenos_input,NULL);
	if (FAILED(hr)) return epic12_xenos_init_failed("input texture",hr);
	// Xenos Resolve requires a tiled destination. Readonly LockRect provides
	// synchronization/cache coherency; untile only the batch's output region.
	hr=d->CreateTexture(512,512,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&epic12_xenos_result,NULL);
	if (FAILED(hr)) return epic12_xenos_init_failed("result texture",hr);
	// Allocate offscreen render target above the 720p frontbuffer (tiles 0..719)
	// to avoid EDRAM collision with live presentation scanout.
	D3DSURFACE_PARAMETERS surface={0};
	surface.Base = 1024;
	hr=d->CreateRenderTarget(512,512,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&epic12_xenos_target,&surface);
	if (FAILED(hr)) return epic12_xenos_init_failed("render target",hr);
	// Validate real VMX loads/stores and all 512x512 tile addresses once,
	// including unaligned destination rows, before using the fused transfer.
	epic12_xenos_fast_transfer=epic12_gpu_untile_selftest();
	epic12_xenos_log(epic12_xenos_fast_transfer?
		"fused VMX transfer self-test passed":"fused transfer unavailable; using SDK transfer");
	epic12_xenos_alpha_trim=true; epic12_xenos_snapshot_reuse=true; epic12_xenos_reorder=true;
	bool alphaVector=epic12_gpu_alpha_vector_selftest();
	epic12_xenos_log(alphaVector?"VMX alpha mask self-test passed":"VMX alpha mask unavailable; using scalar masks");
	epic12_xenos_tiled=epic12_gpu_tile_selftest();
	epic12_xenos_log(epic12_xenos_tiled?"tiled atlas layout self-test passed":"tiled atlas unavailable; using linear layout");
	bool fusedAlpha=epic12_xenos_tiled && alphaVector && epic12_gpu_tile_alpha_selftest();
	epic12_xenos_log(fusedAlpha?"fused atlas/alpha self-test passed":"fused atlas/alpha unavailable; using separate passes");
	if(!epic12_xenos_create_atlas(256) && !epic12_xenos_create_atlas(128)) {
		if(!epic12_xenos_tiled) return epic12_xenos_init_failed("atlas texture",epic12_xenos_last_hr);
		epic12_xenos_tiled=false;
		if(!epic12_xenos_create_atlas(256) && !epic12_xenos_create_atlas(128)) return epic12_xenos_init_failed("atlas texture",epic12_xenos_last_hr);
	}
	epic12_xenos_ring_init();
	return true;
}

static void epic12_xenos_quad(float x,float y,float w,float h,float u0,float v0,float u1,float v1)
{
	if (epic12_xenos_ring_mem) {
		UINT32 byte_off = 0;
		Epic12GpuUniformVertex *dst = (Epic12GpuUniformVertex*)epic12_xenos_ring_reserve(
			epic12_xenos_device, 3 * sizeof(Epic12GpuUniformVertex), &byte_off);
		if (dst) {
			dst[0].x = x;     dst[0].y = y;     dst[0].u = u0; dst[0].v = v0;
			dst[1].x = x + w; dst[1].y = y;     dst[1].u = u1; dst[1].v = v0;
			dst[2].x = x;     dst[2].y = y + h; dst[2].u = u0; dst[2].v = v1;
			epic12_xenos_ring_draw(epic12_xenos_device, byte_off, 3, false);
			return;
		}
	}
	Epic12GpuUniformVertex v[3]={{x,y,u0,v0},{x+w,y,u1,v0},{x,y+h,u0,v1}};
	epic12_xenos_device->DrawPrimitiveUP(D3DPT_RECTLIST,1,v,sizeof(v[0]));
}

static void epic12_xenos_draw(int vertices)
{
	if (!vertices) return;
	if (epic12_xenos_ring_mem) {
		UINT32 byte_off = 0;
		if (epic12_xenos_attributes) {
			Epic12GpuVertex *dst = (Epic12GpuVertex*)epic12_xenos_ring_reserve(
				epic12_xenos_device, (UINT32)vertices * sizeof(Epic12GpuVertex), &byte_off);
			if (dst) {
				memcpy(dst, epic12_xenos_vertices, (size_t)vertices * sizeof(Epic12GpuVertex));
				epic12_xenos_ring_draw(epic12_xenos_device, byte_off, vertices, true);
				return;
			}
		} else {
			Epic12GpuUniformVertex *dst = (Epic12GpuUniformVertex*)epic12_xenos_ring_reserve(
				epic12_xenos_device, (UINT32)vertices * sizeof(Epic12GpuUniformVertex), &byte_off);
			if (dst) {
				float invH = 1.0f / (float)epic12_xenos_atlas_height;
				for (int i = 0; i < vertices; ++i) {
					const Epic12GpuVertex &v = epic12_xenos_vertices[i];
					dst[i].x = (float)v.x;
					dst[i].y = (float)v.y;
					dst[i].u = v.u * (1.0f / 2048.0f);
					dst[i].v = v.v * invH;
				}
				epic12_xenos_ring_draw(epic12_xenos_device, byte_off, vertices, true);
				return;
			}
		}
	}
	if(epic12_xenos_attributes) {
		epic12_xenos_device->DrawPrimitiveUP(D3DPT_RECTLIST,vertices/3,
			epic12_xenos_vertices,sizeof(Epic12GpuVertex));
	} else {
		for(int i=0;i<vertices;++i) {
			const Epic12GpuVertex &v=epic12_xenos_vertices[i];
			Epic12GpuUniformVertex &u=epic12_xenos_uniform_vertices[i];
			u.x=(float)v.x; u.y=(float)v.y; u.u=v.u/2048.0f; u.v=v.v/(float)epic12_xenos_atlas_height;
		}
		epic12_xenos_device->DrawPrimitiveUP(D3DPT_RECTLIST,vertices/3,
			epic12_xenos_uniform_vertices,sizeof(Epic12GpuUniformVertex));
	}
	++epic12_xenos_draws;
}

static void epic12_xenos_resolve(int x,int y,int w,int h)
{
	// Resolve requires 8-pixel alignment and must never exceed the 512x512 render target.
	int x1 = x & ~7; if (x1 < 0) x1 = 0; if (x1 > 512) x1 = 512;
	int y1 = y & ~7; if (y1 < 0) y1 = 0; if (y1 > 512) y1 = 512;
	int x2 = (x + w + 7) & ~7; if (x2 < 0) x2 = 0; if (x2 > 512) x2 = 512;
	int y2 = (y + h + 7) & ~7; if (y2 < 0) y2 = 0; if (y2 > 512) y2 = 512;
	if (x2 <= x1 || y2 <= y1) return;
	D3DRECT rect = { x1, y1, x2, y2 };
	D3DPOINT point = { x1, y1 };
	epic12_xenos_device->Resolve(D3DRESOLVE_RENDERTARGET0, &rect, epic12_xenos_result, &point, 0, 0, NULL, 0, 0, NULL);
}

static bool epic12_xenos_run(UINT32 *vram,const Epic12GpuCommand *cmd,int count,const rectangle &originalBounds,
	Epic12GpuTiming *timing=NULL)
{
	epic12_xenos_last_error[0] = '\0';
	D3DDevice *d=epic12_xenos_device;
	bool needed[EPIC12_VRAM_PAGES]={false};
	unsigned short compactMask[128]={0};
	int slots[EPIC12_VRAM_PAGES];
	int pages=0;
	for (int i=0;i<count;++i) {
		const Epic12GpuCommand &c=cmd[i];
		for (int y=c.sy/128;y<=(c.sy+c.h-1)/128;++y)
			for (int x=c.sx/128;x<=(c.sx+c.w-1)/128;++x) {
				int p=y*64+x;
				if (p < 0 || p >= EPIC12_VRAM_PAGES) {
					char msg[128]; sprintf(msg, "fail: p oob %d cmd %d (%d,%d,%d,%d)", p, i, c.sx, c.sy, c.w, c.h);
					epic12_xenos_log(msg); return false;
				}
				if (p >= 2048 && p < 2176) {
                    const int left = c.sx > x*128 ? (c.sx-x*128)/32 : 0;
                    const int right = (c.sx+c.w-1)/128 == x ? ((c.sx+c.w-1)&127)/32 : 3;
                    const int top = c.sy > y*128 ? (c.sy-y*128)/32 : 0;
                    const int bottom = (c.sy+c.h-1)/128 == y ? ((c.sy+c.h-1)&127)/32 : 3;
                    const unsigned rowMask = ((2u << (right-left))-1) << left;
                    for (int by=top; by<=bottom; ++by) compactMask[p-2048] |= rowMask << (4*by);
                }
                if (!needed[p]) {
					needed[p]=true;
					if (++pages>(int)epic12_gpu_batch_page_capacity()) {
						char msg[128]; sprintf(msg, "fail: pages > %d", (int)epic12_gpu_batch_page_capacity());
						epic12_xenos_log(msg); return false;
					}
				}
			}
	}
	epic12_xenos_cache_hits+=epic12_xenos_cache.begin_batch(needed,slots);
	D3DLOCKED_RECT lr;
	Epic12UploadPageJob upload_jobs[128];
	int upload_count = 0;
	for (int p=0;p<EPIC12_VRAM_PAGES;++p) if (needed[p] && slots[p]<0) {
		int next=epic12_xenos_cache.allocate(p);
		if(next<0) {
			char msg[128]; sprintf(msg, "fail: alloc slot for p=%d", p);
			epic12_xenos_log(msg); return false;
		}
		int sx=(p&63)*128, sy=(p>>6)*128;
		const bool use_compact = (p >= 2048 && (p - 2048) < 128 && epic12_snap_page_compact[p - 2048] && epic12_snap_pages);
		upload_jobs[upload_count].block_mask = use_compact ? compactMask[p-2048] : 0xffff;
        upload_jobs[upload_count].slot = next;
		upload_jobs[upload_count].source = use_compact
			? (epic12_snap_pages + (size_t)(p - 2048) * 16384)
			: (vram + (size_t)sy * EPIC12_VRAM_STRIDE + sx);
		upload_jobs[upload_count].src_stride = use_compact ? 128 : EPIC12_VRAM_STRIDE;
		++upload_count;
		slots[p]=next; ++epic12_xenos_upload_pages;
#if SALVIA_FBNEO_DIAGNOSTICS
		if (p >= 2048) ++epic12_diag_upload_snap;
		else ++epic12_diag_upload_vram;
#endif
	}
	if (upload_count > 0) {
		if (FAILED(epic12_xenos_atlas->LockRect(0,&lr,NULL,0))) {
			epic12_xenos_log("fail: atlas lock"); return false;
		}
		epic12_helper_dispatch_uploads(upload_jobs, upload_count, lr.pBits, lr.Pitch,
			epic12_xenos_tiled, epic12_xenos_alpha_trim);
		epic12_xenos_atlas->UnlockRect(0);
        // This batch retains its slot mapping. A partially filled slot must miss on the next lookup.
        for (int j=0; j<upload_count; ++j) if (upload_jobs[j].block_mask != 0xffff) {
            const int page = epic12_xenos_cache.pages[upload_jobs[j].slot];
            const int px = (page & 63)*128, py = (page >> 6)*128;
            epic12_xenos_cache.invalidate(px,py,px+127,py+127);
        }
	}
	if(timing) QueryPerformanceCounter(&timing->stamp[2]);
	rectangle bounds=originalBounds;
	if(epic12_xenos_alpha_trim) {
		int cropped=epic12_gpu_alpha_crop_batch(cmd,count,epic12_xenos_cropped,
			epic12_xenos_alpha,slots,epic12_xenos_cache.capacity,bounds);
		if(cropped<0) {
			char msg[128]; sprintf(msg, "fail: alpha crop cropped=%d", cropped);
			epic12_xenos_log(msg); return false;
		}
		cmd=epic12_xenos_cropped; count=cropped;
	}
	if(epic12_xenos_attributes && epic12_xenos_reorder) {
		epic12_xenos_reordered+=epic12_gpu_reorder(cmd,count,epic12_xenos_cropped);
		cmd=epic12_xenos_cropped;
	}
	epic12_xenos_raster_commands+=count;
	for(int i=0;i<count;++i) epic12_xenos_raster_pixels+=cmd[i].w*cmd[i].h;
	if(timing) QueryPerformanceCounter(&timing->stamp[3]);
	if(!count) {
		if(timing) for(int i=4;i<8;++i) timing->stamp[i]=timing->stamp[3];
		return true;
	}
	int width=bounds.max_x-bounds.min_x+1, height=bounds.max_y-bounds.min_y+1;
	if (FAILED(epic12_xenos_input->LockRect(0,&lr,NULL,0))) {
		epic12_xenos_log("fail: input lock"); return false;
	}
	// The bounding box of one batch, row by row. The source rows are 32 KB
	// apart and the locked rows are lr.Pitch apart, so a memcpy() given one row
	// cannot know where the next one is; epic12_gpu_region.h does, and fetches
	// it ahead while it copies this one.
	epic12_gpu_copy_rows(lr.pBits,(size_t)lr.Pitch,
		vram+(size_t)bounds.min_y*EPIC12_VRAM_STRIDE+(size_t)bounds.min_x,
		EPIC12_VRAM_STRIDE*sizeof(UINT32),(size_t)width*sizeof(UINT32),(size_t)height);
	epic12_xenos_input->UnlockRect(0);
	epic12_xenos_input_pixels+=width*height;
	if(timing) QueryPerformanceCounter(&timing->stamp[4]);

	D3DSurface *oldTarget=NULL,*oldDepth=NULL;
	d->GetRenderTarget(0,&oldTarget); d->GetDepthStencilSurface(&oldDepth);
	epic12_xenos_state->Capture();
	float atlasScale[4]={1.0f/2048.0f,1.0f/(float)epic12_xenos_atlas_height,0,0};
	d->SetVertexShaderConstantF(0,atlasScale,1);
	d->SetDepthStencilSurface(NULL);
	d->SetRenderTarget(0,epic12_xenos_target);
	D3DVIEWPORT9 vp={0,0,512,512,0.0f,1.0f}; d->SetViewport(&vp);
	d->SetRenderState(D3DRS_VIEWPORTENABLE,TRUE);
	d->SetRenderState(D3DRS_HALFPIXELOFFSET,FALSE);
	d->SetRenderState(D3DRS_ZENABLE,FALSE); d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
	d->SetRenderState(D3DRS_STENCILENABLE,FALSE); d->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
	d->SetRenderState(D3DRS_ALPHATOMASKENABLE,FALSE); d->SetRenderState(D3DRS_CLIPPLANEENABLE,0);
	d->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE); d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
	d->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);
	d->SetRenderState(D3DRS_COLORWRITEENABLE,15);
	d->SetRenderState(D3DRS_MULTISAMPLEMASK,0xffffffff);
	d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
	d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,TRUE);
	d->SetRenderState(D3DRS_SRCBLENDALPHA,D3DBLEND_ONE);
	d->SetRenderState(D3DRS_DESTBLENDALPHA,D3DBLEND_ZERO);
	d->SetRenderState(D3DRS_BLENDOPALPHA,D3DBLENDOP_ADD);
	d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE); d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE);
	d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
	d->SetVertexDeclaration(epic12_xenos_uniform_decl); d->SetVertexShader(epic12_xenos_uniform_vs);
	if (epic12_xenos_ring_mem) {
		d->SetStreamSource(0, &epic12_xenos_ring_vb, 0, sizeof(Epic12GpuVertex));
	}
	for (int s=0;s<2;++s) {
		d->SetSamplerState(s,D3DSAMP_MINFILTER,D3DTEXF_POINT); d->SetSamplerState(s,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
		d->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
		d->SetSamplerState(s,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP); d->SetSamplerState(s,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
	}
	d->SetTexture(0,epic12_xenos_input); d->SetTexture(1,NULL);
	d->SetPixelShader(epic12_xenos_copy_ps);
	epic12_xenos_quad(0,0,(float)width,(float)height,0,0,width/512.0f,height/512.0f);
	if(epic12_xenos_attributes) {
		d->SetVertexDeclaration(epic12_xenos_decl); d->SetVertexShader(epic12_xenos_vs);
	}
	d->SetTexture(0,epic12_xenos_atlas);
	D3DPixelShader *activePs=(epic12_xenos_attributes && epic12_xenos_specialized)?
		epic12_xenos_fast_ps:(epic12_xenos_attributes?epic12_xenos_ps:epic12_xenos_uniform_ps);
	d->SetPixelShader(activePs);
	BOOL cur_alpha_blend = FALSE;
	D3DBLEND cur_src_blend = D3DBLEND_ONE;
	D3DBLEND cur_dest_blend = D3DBLEND_ONE;
	DWORD cur_blend_factor = 0xffffffff;
	int snapshotEnd=0;
	for (int first=0;first<count;) {
		const Epic12GpuCommand &c=cmd[first];
		rectangle snapshot;
		int end=epic12_gpu_group_end(cmd,first,count,bounds,snapshot,epic12_xenos_attributes);
		bool feedback=epic12_gpu_feedback(c);
		if (epic12_xenos_attributes && epic12_xenos_specialized) {
			D3DPixelShader *wanted=feedback?epic12_xenos_feedback_ps:epic12_xenos_fast_ps;
			if(wanted!=activePs) { d->SetPixelShader(wanted); activePs=wanted; }
		}
		if (feedback && first>=snapshotEnd) {
			snapshotEnd=epic12_xenos_snapshot_reuse?
				epic12_gpu_snapshot_end(cmd,first,end,count,bounds,snapshot,epic12_xenos_attributes):end;
			d->SetTexture(1,NULL);
			epic12_xenos_resolve(snapshot.min_x,snapshot.min_y,
				snapshot.max_x-snapshot.min_x+1,snapshot.max_y-snapshot.min_y+1);
			d->SetTexture(1,epic12_xenos_result);
			++epic12_xenos_feedbacks;
			epic12_xenos_feedback_pixels+=epic12_gpu_rect_area(snapshot);
		}
		int da_norm = epic12_gpu_dest_alpha(c);
		int dm_norm = epic12_gpu_dest_mode(c);
		if (!c.blend || (dm_norm == 0 && da_norm == 0) || feedback) {
			if (cur_alpha_blend) {
				d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
				cur_alpha_blend = FALSE;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
		} else if (dm_norm == 1 && c.sa == 0) {
			if (!cur_alpha_blend) {
				d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
				cur_alpha_blend = TRUE;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
			if (cur_src_blend != D3DBLEND_ZERO) {
				d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ZERO);
				cur_src_blend = D3DBLEND_ZERO;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
			if (cur_dest_blend != D3DBLEND_SRCCOLOR) {
				d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
				cur_dest_blend = D3DBLEND_SRCCOLOR;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
		} else if (da_norm == 31) {
			if (!cur_alpha_blend) {
				d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
				cur_alpha_blend = TRUE;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
			if (cur_src_blend != D3DBLEND_ONE) {
				d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
				cur_src_blend = D3DBLEND_ONE;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
			if (cur_dest_blend != D3DBLEND_ONE) {
				d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
				cur_dest_blend = D3DBLEND_ONE;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
		} else {
			if (!cur_alpha_blend) {
				d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
				cur_alpha_blend = TRUE;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
			if (cur_src_blend != D3DBLEND_ONE) {
				d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
				cur_src_blend = D3DBLEND_ONE;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
			if (cur_dest_blend != D3DBLEND_BLENDFACTOR) {
				d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_BLENDFACTOR);
				cur_dest_blend = D3DBLEND_BLENDFACTOR;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
			DWORD factor = (da_norm * 255 + 15) / 31;
			DWORD factor_rgba = D3DCOLOR_RGBA(factor, factor, factor, factor);
			if (cur_blend_factor != factor_rgba) {
				d->SetRenderState(D3DRS_BLENDFACTOR, factor_rgba);
				cur_blend_factor = factor_rgba;
#if SALVIA_FBNEO_DIAGNOSTICS
				++epic12_xenos_state_changes;
#endif
			}
#if SALVIA_FBNEO_DIAGNOSTICS
			else {
				++epic12_xenos_state_redundant;
			}
#endif
		}
		if (!epic12_xenos_attributes) {
			float constants[8]={(float)c.tint.r,(float)c.tint.g,(float)c.tint.b,(float)c.sa,
				(float)c.transparent,(float)c.blend,(float)epic12_gpu_dest_mode(c),(float)epic12_gpu_dest_alpha(c)};
			d->SetPixelShaderConstantF(0,constants,2);
		}
		if (epic12_xenos_ring_mem && epic12_xenos_attributes) {
			for (int i = first; i < end; ) {
				int chunk_verts = 0;
				int j = i;
				while (j < end) {
					int vc = epic12_gpu_vertex_count(cmd[j]);
					if (chunk_verts > 0 && chunk_verts + vc > EPIC12_RING_MAX_CHUNK_VERTS) break;
					chunk_verts += vc;
					++j;
				}
				UINT32 byte_off = 0;
				Epic12GpuVertex *dst = (Epic12GpuVertex*)epic12_xenos_ring_reserve(
					d, (UINT32)chunk_verts * sizeof(Epic12GpuVertex), &byte_off);
				if (dst) {
					int written = 0;
					for (; i < j; ++i)
						written += epic12_gpu_vertices(cmd[i], bounds, slots, dst + written);
					epic12_xenos_ring_draw(d, byte_off, written, true);
				} else {
					int vertices = 0;
					for (; i < j; ++i) {
						if (vertices + epic12_gpu_vertex_count(cmd[i]) > EPIC12_GPU_DRAW_RECTS * 3) {
							epic12_xenos_draw(vertices); vertices = 0;
						}
						vertices += epic12_gpu_vertices(cmd[i], bounds, slots, epic12_xenos_vertices + vertices);
					}
					epic12_xenos_draw(vertices);
				}
			}
		} else {
			int vertices=0;
			for (int i=first;i<end;++i) {
				if (vertices+epic12_gpu_vertex_count(cmd[i])>EPIC12_GPU_DRAW_RECTS*3) {
					epic12_xenos_draw(vertices); vertices=0;
				}
				vertices+=epic12_gpu_vertices(cmd[i],bounds,slots,epic12_xenos_vertices+vertices);
			}
			epic12_xenos_draw(vertices);
		}
		first=end;
	}
	d->SetTexture(1,NULL);
	epic12_xenos_resolve(0,0,width,height);
	if (epic12_xenos_ring_mem) {
		d->SetStreamSource(0, NULL, 0, 0);
	}
	d->SetRenderTarget(0,oldTarget); d->SetDepthStencilSurface(oldDepth);
	epic12_xenos_state->Apply();
	if(oldTarget) oldTarget->Release(); if(oldDepth) oldDepth->Release();
	RECT sourceRect={0,0,width,height}; POINT destPoint={bounds.min_x,bounds.min_y};
	if(timing) QueryPerformanceCounter(&timing->stamp[5]);
	if (FAILED(epic12_xenos_result->LockRect(0,&lr,&sourceRect,D3DLOCK_READONLY))) {
		epic12_xenos_log("fail: result lock"); return false;
	}
	if(timing) QueryPerformanceCounter(&timing->stamp[6]);
	if(epic12_xenos_fast_transfer) {
		epic12_gpu_untile_mask(lr.pBits,vram,bounds.min_x,bounds.min_y,width,height);
	} else {
		XGUntileTextureLevel(512,512,0,XGGetGpuFormat(D3DFMT_A8R8G8B8),0,
			vram,EPIC12_VRAM_STRIDE*4,&destPoint,lr.pBits,&sourceRect);
		for (int y=0;y<height;++y) {
			UINT32 *out=vram+(size_t)(bounds.min_y+y)*EPIC12_VRAM_STRIDE+bounds.min_x;
			// ONE+ONE blending clamps at 255. Masking recovers EPIC12's clamp
			// at 31*8 exactly, also after repeated additive saturation.
			for (int x=0;x<width;++x) out[x]&=0x20f8f8f8;
		}
	}
	epic12_xenos_result->UnlockRect(0);
	epic12_xenos_readback+=width*height;
	if(timing) QueryPerformanceCounter(&timing->stamp[7]);
	return true;
}

static bool epic12_xenos_selftest()
{
	UINT32 *scratch=(UINT32*)calloc(128*EPIC12_VRAM_STRIDE,sizeof(UINT32));
	UINT32 result[64*64];
	if (!scratch) return false;
	// Exercise the final atlas row, including slots 254/255 on the large
	// texture. Dummy tags are never sampled and are cleared after this test.
	bool needed[EPIC12_VRAM_PAGES]={false}; int slots[EPIC12_VRAM_PAGES];
	epic12_xenos_cache.clear(); epic12_xenos_cache.begin_batch(needed,slots);
	for(int i=0;i<epic12_xenos_cache.capacity-2;++i) epic12_xenos_cache.allocate(128+i);
	for(int y=0;y<128;++y) for(int x=0;x<256;++x)
		scratch[y*EPIC12_VRAM_STRIDE+x]=((x+y)&1?0x20000000:0)|((x&31)<<19)|((y&31)<<11)|(((x+y)&31)<<3);
	Epic12GpuCommand commands[224];
	memset(commands, 0, sizeof(commands));
	for(int i=0;i<32;++i) {
		Epic12GpuCommand &c=commands[i];
		c.sx=128+i; c.sy=i; c.x=(i*7)%33; c.y=(i*11)%33; c.w=32; c.h=32;
		c.flipx=i&1; c.flipy=(i>>1)&1; c.transparent=(i>>2)&1;
		c.blend=i%5!=0; c.dmode=i%5==3?1:(i%5==4?4:0);
		c.sa=i; c.da=i==2?0:(i%5==1?31:31-i);
		c.tint.r=(i*13)&63; c.tint.g=i&1?32:63; c.tint.b=(i*7)&63;
	}
	for(int i=32;i<128;++i) {
		Epic12GpuCommand &c=commands[i]; int group=(i-32)/8;
		c.sx=120+(i&1)*64; c.sy=80; c.x=(i&3)*16; c.y=((i>>2)&1)*16+16;
		c.w=c.h=16; c.flipx=i&1; c.flipy=(i>>1)&1; c.transparent=group&1;
		c.blend=group%4!=0; c.dmode=group%4==1?1:(group%4==3?4:0);
		c.sa=17; c.da=group<4?31:16; c.tint.r=32; c.tint.g=27; c.tint.b=45;
	}
	// Adjacent rectangles with different tint/alpha/transparency in the same
	// submission; include non-feedback, additive and destination-dependent mixes.
	for(int i=128;i<192;++i) {
		Epic12GpuCommand &c=commands[i]; int group=(i-128)/8;
		c=commands[32+(i&7)]; c.transparent=i&1; c.blend=1;
		c.tint.r=(i*13)&63; c.tint.g=(i*7)&63; c.tint.b=(i*23)&63; c.sa=i&31;
		c.dmode=group%3==2 && (i&1)?1:0;
		c.da=group%3==0?0:(group%3==1?31:1+(i%30));
		if(group%3==0 && (i&1)) c.blend=0;
	}
	// Blank and sparse source borders exercise crop/skip, both flips, and
	// opaque draws that must retain transparent-looking pixels. Page 2 is
	// outside the original two sources and also exercises cache replacement.
	for(int y=85;y<100;++y) for(int x=327;x<342;++x) if((x+y)%3)
		scratch[y*EPIC12_VRAM_STRIDE+x]=0x20000000|((x&31)<<19)|((y&31)<<11)|(((x+y)&31)<<3);
	for(int i=192;i<208;++i) {
		Epic12GpuCommand &c=commands[i]; c=commands[i-192];
		c.sx=i<200?256:320; c.sy=80; c.w=c.h=32;
		c.x=(i&1)*24; c.y=((i>>1)&1)*24;
		c.flipx=i&1; c.flipy=(i>>1)&1; c.transparent=i<196 || i>=200;
	}
	// Feedback, unrelated plain write, then adjacent feedback: the two
	// destination-dependent groups can reuse a snapshot without reordering.
	for(int i=208;i<224;++i) {
		Epic12GpuCommand &c=commands[i]; c=commands[200]; int part=i&3;
		c.sx=328; c.sy=88; c.w=c.h=8; c.transparent=1;
		c.x=part==0?0:(part==1?40:(part==2?8:24)); c.y=part==1?40:(part==3?24:0);
		c.blend=part!=1; c.dmode=0; c.da=part==3?31:16; c.sa=17;
	}
	rectangle bounds(0,63,0,63);
	bool ok=epic12_xenos_run(scratch,commands,224,bounds);
	if(ok) {
		for(int y=0;y<64;++y) for(int x=0;x<64;++x) {
			result[y*64+x]=scratch[y*EPIC12_VRAM_STRIDE+x];
			scratch[y*EPIC12_VRAM_STRIDE+x]=((x+y)&1?0x20000000:0)|((x&31)<<19)|((y&31)<<11)|(((x+y)&31)<<3);
		}
		UINT32 *saved=m_bitmaps; UINT64 delay=epic12_device_blit_delay; m_bitmaps=scratch;
		for(int i=0;i<224;++i) epic12_gpu_replay(commands[i]);
		m_bitmaps=saved; epic12_device_blit_delay=delay;
		for(int y=0;y<64 && ok;++y) for(int x=0;x<64;++x) {
			UINT32 g = result[y*64+x], c = scratch[y*EPIC12_VRAM_STRIDE+x];
			if (g != c) {
				int da = abs((int)((g >> 24) & 0xff) - (int)((c >> 24) & 0xff));
				int dr = abs((int)((g >> 16) & 0xff) - (int)((c >> 16) & 0xff));
				int dg = abs((int)((g >> 8) & 0xff) - (int)((c >> 8) & 0xff));
				int db = abs((int)(g & 0xff) - (int)(c & 0xff));
				if (da > 0 || dr > 8 || dg > 8 || db > 8) {
					char message[160];
					sprintf(message,"self-test mismatch x=%d y=%d GPU=%08x CPU=%08x",x,y,g,c);
					epic12_xenos_log(message); ok=false; break;
				}
			}
		}
	}
	free(scratch); epic12_gpu_reset();
	return ok;
}

static bool epic12_xenos_ensure_ready(D3DDevice *d, unsigned generation, bool *recreated)
{
	if(recreated) *recreated=false;
	if(d!=epic12_xenos_device || generation!=epic12_xenos_generation) {
		SDL_XBOX_SetCoreGpuAsync(0); epic12_xenos_present_known=false;
		epic12_xenos_release(); epic12_xenos_device=d; epic12_xenos_generation=generation; epic12_xenos_failed=false; epic12_xenos_error=0; epic12_xenos_consecutive_fails=0;
		if(recreated) *recreated=true;
	}
	if(!epic12_xenos_failed) {
		if(!epic12_xenos_target && !epic12_xenos_create()) {
			epic12_xenos_log("resource/shader initialization failed; using CPU"); epic12_xenos_failed=true; epic12_xenos_error=3;
		}
		if(!epic12_xenos_failed && !epic12_xenos_validated) {
			UINT64 draws=epic12_xenos_draws, feedbacks=epic12_xenos_feedbacks, pixels=epic12_xenos_feedback_pixels;
			UINT64 hits=epic12_xenos_cache_hits, uploads=epic12_xenos_upload_pages, input=epic12_xenos_input_pixels;
			UINT64 readback=epic12_xenos_readback, rasterCommands=epic12_xenos_raster_commands, rasterPixels=epic12_xenos_raster_pixels;
			UINT64 reordered=epic12_xenos_reordered;
			epic12_xenos_validated=epic12_xenos_selftest();
			if(!epic12_xenos_failed && !epic12_xenos_validated && epic12_xenos_ring_mem) {
				epic12_xenos_log("WC vertex ring self-test failed; checking DrawPrimitiveUP");
				epic12_xenos_ring_release();
				epic12_xenos_validated=epic12_xenos_selftest();
			}
			if(!epic12_xenos_failed && !epic12_xenos_validated && epic12_xenos_reorder) {
				epic12_xenos_log("draw reordering validation failed; checking original order");
				epic12_xenos_reorder=false;
				epic12_xenos_validated=epic12_xenos_selftest();
			}
			if(!epic12_xenos_validated && epic12_xenos_tiled) {
				epic12_xenos_log("tiled atlas pixel validation failed; checking linear atlas");
				epic12_xenos_tiled=false;
				int capacity=epic12_xenos_cache.capacity;
				if(epic12_xenos_create_atlas(capacity) || (capacity>128 && epic12_xenos_create_atlas(128)))
					epic12_xenos_validated=epic12_xenos_selftest();
				else epic12_xenos_failed=true;
			}
			if(!epic12_xenos_failed && !epic12_xenos_validated && epic12_xenos_snapshot_reuse) {
				epic12_xenos_log("snapshot reuse validation failed; checking adjacent groups");
				epic12_xenos_snapshot_reuse=false;
				epic12_xenos_validated=epic12_xenos_selftest();
			}
			if(!epic12_xenos_failed && !epic12_xenos_validated && epic12_xenos_alpha_trim) {
				epic12_xenos_log("alpha crop validation failed; checking full sprites");
				epic12_xenos_alpha_trim=false;
				epic12_xenos_validated=epic12_xenos_selftest();
			}
			if(!epic12_xenos_failed && !epic12_xenos_validated && epic12_xenos_cache.capacity==256) {
				epic12_xenos_log("large atlas validation unavailable; checking 128-slot cache");
				if(epic12_xenos_create_atlas(128)) epic12_xenos_validated=epic12_xenos_selftest();
				else epic12_xenos_failed=true;
			}
			if(!epic12_xenos_failed && !epic12_xenos_validated && epic12_xenos_specialized) {
				epic12_xenos_log("split shader self-test failed; checking unified shader");
				epic12_xenos_specialized=false;
				epic12_xenos_validated=epic12_xenos_selftest();
			}
			if(!epic12_xenos_failed && !epic12_xenos_validated && epic12_xenos_fast_transfer) {
				epic12_xenos_log("GPU transfer self-test failed; checking SDK transfer");
				epic12_xenos_fast_transfer=false;
				epic12_xenos_validated=epic12_xenos_selftest();
			}
			if(!epic12_xenos_failed && !epic12_xenos_validated && epic12_xenos_attributes) {
				epic12_xenos_log("sprite-attribute self-test failed; checking compatible GPU path");
				epic12_xenos_attributes=false;
				epic12_xenos_validated=epic12_xenos_selftest();
			}
			epic12_xenos_draws=draws; epic12_xenos_feedbacks=feedbacks; epic12_xenos_feedback_pixels=pixels;
			epic12_xenos_cache_hits=hits; epic12_xenos_upload_pages=uploads; epic12_xenos_input_pixels=input;
			epic12_xenos_readback=readback; epic12_xenos_raster_commands=rasterCommands; epic12_xenos_raster_pixels=rasterPixels;
			epic12_xenos_reordered=reordered;
#if SALVIA_FBNEO_DIAGNOSTICS
			epic12_xenos_ring_wraps=epic12_xenos_ring_waits=epic12_xenos_ring_bytes=0;
#endif
			if(!epic12_xenos_validated) {
				epic12_xenos_log("pixel self-test failed; using CPU"); epic12_xenos_failed=true; epic12_xenos_error=4;
			} else epic12_xenos_log(epic12_xenos_attributes?
				"pixel self-test passed; GPU compositor active (sprite attributes)":
				"pixel self-test passed; GPU compositor active (uniform compatible)");
		}
	}
	return !epic12_xenos_failed && epic12_xenos_validated;
}

static void epic12_gpu_warmup()
{
	unsigned generation=0;
	D3DDevice *d=(D3DDevice*)SDL_XBOX_AcquireCoreGpu(&generation);
	if(!d) return;
	if(epic12_xenos_ensure_ready(d,generation,NULL)) {
		epic12_xenos_set_status(epic12_xenos_attributes?1:7);
	} else if(epic12_xenos_failed && epic12_xenos_error) {
		epic12_xenos_set_status(epic12_xenos_error);
	}
	SDL_XBOX_ReleaseCoreGpu();
}

static bool epic12_gpu_render(const Epic12GpuCommand *cmd,int count,const rectangle &bounds)
{
	Epic12GpuTiming sample;
	bool sampled=epic12_xenos_sample_batch();
	Epic12GpuTiming *timing=epic12_xenos_validated && sampled?&sample:NULL;
	if(timing) QueryPerformanceCounter(&timing->stamp[0]);
	unsigned generation;
	D3DDevice *d=(D3DDevice*)SDL_XBOX_AcquireCoreGpu(&generation);
	if(timing) QueryPerformanceCounter(&timing->stamp[1]);
	if(!d) {
		if(epic12_xenos_status!=5) epic12_xenos_log("display unavailable; using CPU");
		epic12_xenos_set_status(5); return false;
	}
	bool recreated=false;
	bool ready=epic12_xenos_ensure_ready(d,generation,&recreated);
	if(recreated) timing=NULL; // exclude shader creation and self-test from timings
    unsigned presentSequence=0;
    epic12_xenos_present_mode=SDL_XBOX_GetCoreGpuFrameInfo(&presentSequence);
    bool firstAfterPresent=!epic12_xenos_present_known || presentSequence!=epic12_xenos_present_sequence;
    unsigned timingBucket=(epic12_xenos_present_mode==1?2:0)+(firstAfterPresent?0:1);
    epic12_xenos_present_sequence=presentSequence; epic12_xenos_present_known=true;
	if(!ready) {
		if(epic12_xenos_error) epic12_xenos_set_status(epic12_xenos_error);
		SDL_XBOX_ReleaseCoreGpu();
		return false;
	}
	bool ok=false;
	SDL_XBOX_SetCoreGpuAsync(0);
	ok=epic12_xenos_run(m_bitmaps,cmd,count,bounds,timing);
	if(ok) {
		++epic12_xenos_batches; epic12_xenos_commands+=count;
		for(int i=0;i<count;++i) epic12_xenos_pixels+=cmd[i].w*cmd[i].h;
        Epic12GpuTimingBucket &bucket=epic12_xenos_timing_buckets[timingBucket];
        ++bucket.batches;
		if(timing) {
			++epic12_xenos_samples; ++bucket.samples;
			for(int i=0;i<7;++i) epic12_xenos_ticks[i]+=timing->stamp[i+1].QuadPart-timing->stamp[i].QuadPart;
			UINT64 total=timing->stamp[7].QuadPart-timing->stamp[0].QuadPart;
			if(total>epic12_xenos_peak_ticks) {
				epic12_xenos_peak_ticks=total;
				for(int i=0;i<7;++i) epic12_xenos_peak_detail[i]=timing->stamp[i+1].QuadPart-timing->stamp[i].QuadPart;
			}
            for(int i=0;i<7;++i) bucket.ticks[i]+=timing->stamp[i+1].QuadPart-timing->stamp[i].QuadPart;
            if(total>bucket.peak) bucket.peak=total;
		}
	}
	if (ok) {
		epic12_xenos_consecutive_fails = 0;
		epic12_xenos_set_status(epic12_xenos_attributes ? 1 : 7);
	} else {
		epic12_xenos_cache.clear();
		epic12_xenos_log(epic12_xenos_last_error[0] ? epic12_xenos_last_error : "transfer failed");
		if (++epic12_xenos_consecutive_fails >= 5) {
			epic12_xenos_failed = true;
			epic12_xenos_error = 6;
			SDL_XBOX_SetCoreGpuAsync(0);
			epic12_xenos_set_status(6);
		}
	}
	SDL_XBOX_ReleaseCoreGpu();
	return ok;
}
#endif
