// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "perf.h"
#if defined(MERCURYGX2_GRAPHICS36) && defined(MERCURYGX2_PERF_ENABLED)
#define MGX_VIDEO_START(name) uint64_t name=mgx_perf_sample_clock()
#define MGX_VIDEO_END(id,name) mgx_perf_video_end(id,name)
#else
#define MGX_VIDEO_START(name) ((void)0)
#define MGX_VIDEO_END(id,name) ((void)0)
#endif
#ifdef __cplusplus
struct MgxVideoPhase {
    unsigned id;uint64_t started;
    explicit MgxVideoPhase(unsigned value):id(value),started(0) {
#if defined(MERCURYGX2_GRAPHICS36) && defined(MERCURYGX2_PERF_ENABLED)
        started=mgx_perf_sample_clock();
#endif
    }
    ~MgxVideoPhase() { finish(); }
    void finish() {
#if defined(MERCURYGX2_GRAPHICS36) && defined(MERCURYGX2_PERF_ENABLED)
        mgx_perf_video_end(id,started);started=0;
#endif
    }
};
#endif
