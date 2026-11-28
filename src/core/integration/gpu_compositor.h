// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MgxComposeStats {
    uint64_t frames,deferred_layers,cpu_bytes,fallbacks;
    uint64_t gpu_copy_bytes,draws,cpu_planes;
    uint64_t checked_pixels,skipped_rows;
    uint64_t priority_layers,window_layers,window_quads;
    uint64_t guard_checks,guard_failures;
    uint32_t guard_selftest,guard_disabled,guard_stage,guard_pixel,guard_expected,guard_actual;
    uint64_t staged_frames,staged_bytes,present_frames,present_bytes,present_checks,present_failures;
} MgxComposeStats;
#ifdef MERCURYGX2_COMPOSE_SPANS
typedef struct MgxComposeSpanStats {
    uint64_t planes,baseline_pixels,converted_pixels,zeroed_pixels;
} MgxComposeSpanStats;
void mgx_comp_span_stats(MgxComposeSpanStats *);
#endif
/* eligible=0 rejects. Renderer17 flags:1=opaque,2=per-pixel priority,
 * 4=full Titan backscreen (otherwise the simplified path's row convention). */
void mgx_comp_frame_begin(unsigned width,unsigned height,int eligible);
int mgx_comp_active(void);
int mgx_comp_finish_layer(unsigned layer,unsigned priority);
unsigned mgx_comp_mask(void);
#ifdef MERCURYGX2_RENDER_CACHE
/* Revision changes on every write/resize. Retained planes require CPU-validated
 * memory/line inputs and the same owner revision; GPU pixels are never flushed. */
uint64_t mgx_comp_layer_revision(unsigned);
int mgx_comp_reuse_layer(unsigned,uint64_t,unsigned);
#endif
#ifdef MERCURYGX2_VDP2_PRIORITY
/* Alpha stores effective priority+1; transparent/priority0 pixels are zero. */
int mgx_comp_finish_priority_layer(unsigned layer,unsigned priorities);
int mgx_comp_layer_tagged(unsigned layer);
void mgx_comp_window_account(unsigned quads);
int TitanPutLayerPriorityRGBA(const uint8_t *,unsigned,unsigned,unsigned,const void *);
#endif
const uint8_t *mgx_comp_read_layer(unsigned layer,unsigned *stride);
/* Titan PixelData views: nativeu32 pixel at0,priority byte at4,stride8.
 * Only opaque/no-effects composition enters. On rejection the caller restores
 * deferred planes from their captured pixels and metadata before Titan CPU.
 */
int mgx_comp_render(const void *const layers[6],const void *back,
                    const int priorities[6],uint32_t *host_readback);
#ifdef MERCURYGX2_GRAPHICS36
/* rows==NULL is dense. Zero rows must be proven all-zero PixelData by Titan. */
int mgx_comp_render_rows(const void *const [6],const void *,const int [6],uint32_t *,const uint8_t [6][256]);
void mgx_titan_row_stats(uint64_t *,uint64_t *);
#endif
const void *mgx_comp_texture(void); /* Borrowed GX2Texture until next frame. */
#ifdef MERCURYGX2_RENDERER26
/* CPU access explicitly stages a completed final; the display path may instead
 * GPU-copy it into its own canonical texture. Never CPU-flush the source. */
int mgx_comp_stage_frame(void);
int mgx_comp_frame_verified(void);
#ifdef MERCURYGX2_SPRITE_DIRECT
/* Owner acquires the CPU sprite plane of the frame in progress (rows of
 * pitch_bytes, 4 bytes per pixel: RGB + priority+1, zero = empty). Workers may
 * fill disjoint rows. end(accepted=1) hands the complete plane to this frame's
 * composition; accepted=0 leaves the ordinary conversion in charge. */
uint8_t *mgx_comp_sprite_begin(unsigned *pitch_bytes);
void mgx_comp_sprite_end(unsigned priorities,int accepted);
#endif
#ifdef MERCURYGX2_FRAME_SKIP
void mgx_comp_frame_skip(unsigned w,unsigned h); /* geometry of an image that will not be drawn */
#endif
void mgx_comp_present_account(unsigned kind,unsigned bytes);
uint64_t mgx_comp_frame_serial(void);
void mgx_comp_frame_complete(void); // At the core's final-image swap boundary.
#endif
void mgx_comp_cancel(void);
void mgx_comp_stats(MgxComposeStats *);
/* Only while the core is stopped; SAFE omits optional compositor resources. */
int mgx_comp_set_enabled(int enabled);
#ifdef MERCURYGX2_COMPOSITOR_GUARD
/* Owner only, after GPU completion. A failed check retires composition for
 * this boot; the caller presents its already completed CPU reference frame. */
int mgx_comp_verify_needed(void);
int mgx_comp_verify_pixels(const uint32_t *reference);
#endif
#ifdef __cplusplus
}
#endif
