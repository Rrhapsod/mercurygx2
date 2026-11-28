// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum MgxPerfId {
    MGX_PERF_FRAME, MGX_PERF_CORE, MGX_PERF_MASTER, MGX_PERF_SLAVE,
    MGX_PERF_SCSP, MGX_PERF_M68K, MGX_PERF_VDP1, MGX_PERF_VDP2,
    MGX_PERF_TITAN, MGX_PERF_SCU, MGX_PERF_SMPC, MGX_PERF_CD,
    MGX_PERF_INPUT, MGX_PERF_GFX_BEGIN, MGX_PERF_PREP_TV, MGX_PERF_PREP_DRC,
    MGX_PERF_SUBMIT, MGX_PERF_FINISH, MGX_PERF_LOG, MGX_PERF_UPLOAD,
    /* 68: parts of the core loop that were only in core_other */
    MGX_PERF_HBLANK, MGX_PERF_SOUNDLINE, MGX_PERF_VBLANK_IN, MGX_PERF_VBLANK_OUT,
    /* 69: VDP2 on the GPU, owner side (VBLANK-OUT copy, describe when on the
       owner, wait for the describe job, compositor and packet submit) */
    MGX_PERF_VG_SNAPSHOT, MGX_PERF_VG_DESCRIBE, MGX_PERF_VG_WAIT, MGX_PERF_VG_FINISH,
    /* 70: parts of the SCU slice (DSP program, DMA while a transfer is active) */
    MGX_PERF_SCU_DSP, MGX_PERF_SCU_DMA, MGX_PERF_COUNT
};
enum MgxVideoCost { MGX_VIDEO_ERASE, MGX_VIDEO_MEMORY, MGX_VIDEO_PREPARE, MGX_VIDEO_PLAN,
    MGX_VIDEO_ROWS, MGX_VIDEO_CONVERT, MGX_VIDEO_SUBMIT, MGX_VIDEO_WAIT,
    MGX_VIDEO_REFERENCE, MGX_VIDEO_FALLBACK,
    /* Children of PLAN (rebuilt layers only) and the frame-start GPU join. */
    MGX_VIDEO_LAYER_BUILD, MGX_VIDEO_LAYER_GPU, MGX_VIDEO_FRAME_BEGIN, MGX_VIDEO_COUNT };
typedef struct MgxPerfWindow {
    uint64_t first_frame, last_frame, frames, samples;
    uint64_t active_ticks, core_ticks, min_ticks, max_ticks, sampled_ticks;
    uint64_t exclusive[MGX_PERF_COUNT], calls[MGX_PERF_COUNT], clock_reads;
    uint32_t invalid_frames, aborted_frames;
#ifdef MERCURYGX2_GRAPHICS36
    uint64_t video_ticks[MGX_VIDEO_COUNT],video_calls[MGX_VIDEO_COUNT];
#endif
} MgxPerfWindow;
/* Single-thread wall-clock profiler. No allocation, IO, or emulated state access.
 * All active frames get coarse timing; detailed scopes run once per stride.
 * Nested scope time is exclusive: a VDP draw from an SH-2 write is not charged
 * to both SH-2 and VDP. Configure/take only while no frame is open. */
int mgx_perf_configure(uint64_t (*clock_now)(void), uint64_t frequency, unsigned stride);
void mgx_perf_frame_begin(uint64_t frame);
void mgx_perf_enter(unsigned id);
void mgx_perf_leave(unsigned id);
void mgx_perf_frame_end(uint64_t core_ticks);
void mgx_perf_frame_abort(void);
void mgx_perf_peek(MgxPerfWindow *out);
int mgx_perf_take(MgxPerfWindow *out);
uint64_t mgx_perf_us(uint64_t ticks);
/* Optional phase measurements on the existing detailed-sample population.
 * No state charge/scope changes; counted in clock_reads. Zero outside a sample.
 */
uint64_t mgx_perf_sample_clock(void);
#ifdef MERCURYGX2_GRAPHICS36
void mgx_perf_video_end(unsigned id,uint64_t start);
#endif
#ifdef MERCURYGX2_PERF_ENABLED
/* Nonzero only inside a detailed sample frame: outside it enter/leave do
 * nothing, so the call itself is skipped (same results, no per-scope call). */
extern int mgx_perf_sampling;
#define MGX_PROFILE_BEGIN(id) ((void)(mgx_perf_sampling && (mgx_perf_enter(id),1)))
#define MGX_PROFILE_END(id) ((void)(mgx_perf_sampling && (mgx_perf_leave(id),1)))
#else
#define MGX_PROFILE_BEGIN(id) ((void)0)
#define MGX_PROFILE_END(id) ((void)0)
#endif
#ifdef __cplusplus
}
#endif
