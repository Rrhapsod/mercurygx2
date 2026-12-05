// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "perf.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { MGX_MATCH_CAPACITY=4096, MGX_MATCH_COMPILE, MGX_MATCH_DISC };
/* Whole-session input (buttons of every emulated frame from boot, for exact
 * replay off the console): 2^18 frames, about 72 minutes. */
enum { MGX_MATCH_INPUTS=1<<18 };
enum { MGX_MATCH_VALID=1, MGX_MATCH_SAMPLED=2, MGX_MATCH_ABORTED=4,
       MGX_MATCH_GAP_VALID=8 };
typedef struct {
    uint64_t frame, start, gap, active, core, clock_reads;
    uint64_t compile_ticks, disc_ticks;
    uint64_t exclusive[MGX_PERF_COUNT], video[MGX_VIDEO_COUNT];
    uint32_t session, flags, compile_calls, disc_calls;
    uint32_t raw[4]; /* VPAD hold/trigger, Pro1 hold/trigger */
    uint16_t buttons, pressed, released, reserved;
    uint32_t axes; /* 0.4.1: 3D Control Pad axes, 0 with the standard pad */
} MgxMatchFrame;
typedef struct { uint64_t recorded, overwritten; unsigned retained; } MgxMatchStats;
#ifdef MERCURYGX2_MATCH_TRACE
/* Owner only. No allocation/IO; detail keeps the normal profiler stride.
 * Compile and synchronous CD transport timings are inclusive on EVERY frame.
 * They overlap the exclusive CPU/CD scopes: never add them to those scopes.
 * Pop/reset only outside a frame; consumers must finish draining before boot.
 */
void mgx_match_input(uint16_t buttons, const uint32_t raw[4]);
/* 0.4.1: 3D Control Pad axes of this frame (0xXXYYRRLL), analog sessions only. */
void mgx_match_axes(uint32_t axes);
uint64_t mgx_match_clock(void);
void mgx_match_cost(unsigned kind, uint64_t start);
void mgx_match_stats(MgxMatchStats *out);
int mgx_match_pop(MgxMatchFrame *out);
/* Buttons of frames first..first+count-1 of the current session (owner only,
   outside a frame); overflow counts frames past the capacity. */
void mgx_match_inputs(const uint16_t **buttons,uint64_t *first,uint32_t *count,uint32_t *overflow,uint32_t *session);
/* Axes of the same frames; NULL when the session had no 3D Control Pad. */
const uint32_t *mgx_match_input_axes(void);
#endif
#ifdef __cplusplus
}
#endif
