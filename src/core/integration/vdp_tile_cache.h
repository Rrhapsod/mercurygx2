// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MgxTileStats {
    uint64_t hits,misses,raw_bytes,palette_changes,sampled_layers,prepare_ticks,commit_ticks;
#ifdef MERCURYGX2_TILE_LINKS
    uint64_t link_hits,link_slow,link_resets,changed_pages;
    uint64_t link_new,link_source,link_slot,link_variant; // why the slow path ran
#ifdef MERCURYGX2_CELL_MEMO
    // Tiles resolved from the cell memo / by the original path with the memo
    // active; whole-layer drops by mapping state and by changed pages; bands
    // which could not use the table of their layer in that build.
    uint64_t memo_hits,memo_misses,memo_flush_state,memo_flush_pages,memo_bypass;
#ifdef MERCURYGX2_CELL_PAGES
    uint64_t memo_cell_stale; // cells refused because one of their own source pages changed
    uint64_t memo_stale_vram,memo_stale_cram,memo_stale_anycram; // ...by kind of source
#ifdef MERCURYGX2_CELL_NAMES
    uint64_t memo_name_changed; // cells refused because their pattern name value changed
#endif
#endif
#endif
#endif
} MgxTileStats;
void mgx_vdp_tile_stats(MgxTileStats *out);
#ifdef __cplusplus
}
#endif
