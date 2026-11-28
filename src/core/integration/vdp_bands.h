// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MgxBandStats {
    uint64_t layers,lines,bands,merged_rows,state_splits,window_splits;
    uint64_t horizontal_layers;
#ifdef MERCURYGX2_PLAN_RUNS
    uint64_t prepared_rows;
#endif
} MgxBandStats;
void mgx_vdp_bands_stats(MgxBandStats *out);
void mgx_vdp_bands_reset(void);
#ifdef MERCURYGX2_RENDER_CACHE
typedef struct MgxLayerCacheStats {uint64_t attempts,hits,captures,compared_bytes,key_states,memory_updates;
    uint64_t prepare_hits,line_callbacks,line_applies,line_generations;
} MgxLayerCacheStats;
void mgx_vdp_layer_stats(MgxLayerCacheStats *);
#endif
#ifdef __cplusplus
}
#endif
