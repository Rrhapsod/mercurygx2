// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { MGX_GPU_TILES=16384,MGX_GPU_QUADS=49152 };
typedef struct MgxGpuStats {
    unsigned ready,error;
    uint64_t batches,quads,tiles,readbacks,vdp1_commands,vdp1_fallback,vdp2_layers,vdp2_fallback;
    uint64_t atlas_bytes,vertex_bytes,readback_bytes;
    uint64_t sampled_batches,upload_ticks,wait_ticks,invalidate_ticks;
    uint64_t atlas_hits,atlas_evictions,direct_layers,deferred_joins;
} MgxGpuStats;
int mgx_vdp_gpu_init(void);
#ifdef MERCURYGX2_QUAD_TABLES
void mgx_vdp_gpu_quad_tables(uint64_t out[4]); /* on, quads from tables, quads from the formula, mismatches at build */
#endif
int mgx_vdp_gpu_ready(void);
#ifdef MERCURYGX2_GPU_PIPELINE
int mgx_vdp_gpu_set_pipeline(int enabled);
int mgx_vdp_gpu_begin_layer(unsigned,unsigned,unsigned);
int mgx_vdp_gpu_cached_tile(const uint8_t rgba[256],uint32_t key_hash);
#ifdef MERCURYGX2_TILE_LINKS
/* cached_tile which also reports the slot's write serial (0: not linkable).
 * link_hit succeeds only while that exact write is still in the slot, and pins
 * the slot for this frame. Neither replaces the256-byte comparison of a miss. */
int mgx_vdp_gpu_linked_tile(const uint8_t rgba[256],uint32_t key_hash,uint64_t *serial);
int mgx_vdp_gpu_link_hit(unsigned slot,uint64_t serial);
#endif
#endif
void mgx_vdp_gpu_shutdown(void);
/* 78: ProcUI released the GPU for good (exit): no more GX2 calls. */
void mgx_vdp_gpu_foreground_lost(void);
/* Owning emulation thread only, outside worker groups. Source/readback bytes
 * are RGBA, point sampled, no blending/sRGB. Ordinary finish joins before
 * exposing readback. The compositor's begin_layer/finish_layer pair may defer
 * the join; only comp_read_layer exposes completed pixels in that path.
 * No emulated state changes before successful finish; abort joins queued work.
 */
int mgx_vdp_gpu_begin(unsigned w,unsigned h,const uint8_t *base,unsigned stride);
int mgx_vdp_gpu_room(unsigned tiles,unsigned quads);
int mgx_vdp_gpu_tile(const uint8_t rgba[256]); // 8x8, returns slot or -1
int mgx_vdp_gpu_quad(int slot,int x,int y,int w,int h,int u,int v,int du,int dv);
const uint8_t *mgx_vdp_gpu_finish(unsigned *stride);
void mgx_vdp_gpu_abort(void);
void mgx_vdp_gpu_stats(MgxGpuStats *out);
void mgx_vdp_gpu_account(unsigned kind,int accelerated); // 1 VDP1; 2 VDP2
#ifdef __cplusplus
}
#endif
