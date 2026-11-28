// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
/* Frame-skip addition to the match recorder. Kept apart from match_trace.h so
 * the CPU backend objects, which include that header, stay byte-identical. */
#ifdef __cplusplus
extern "C" {
#endif
enum { MGX_MATCH_SKIPPED=16 }; /* frame emulated, its image not drawn/presented */
#ifdef MERCURYGX2_MATCH_TRACE
void mgx_match_mark(uint32_t flags); /* OR into the open frame; MGX_MATCH_SKIPPED only */
#endif
#ifdef __cplusplus
}
#endif
