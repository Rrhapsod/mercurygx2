// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <limits.h>
#include <stdint.h>
/* Count-only form of VIDSoft's bounded Bresenham traversal. The major axis
 * advances max(|dx|,|dy|) times; greedy traversal adds one sample per minor
 * advance, including the last one. Both forms then include the endpoint.
 * Only use when no callback is requested: drawing retains the exact traversal.
 */
static inline int mgx_vdp1_line_length(int dx,int dy,int greedy) {
    if(dx < -999 || dx > 999 || dy < -999 || dy > 999)return INT_MAX;
    unsigned x=dx<0?-dx:dx,y=dy<0?-dy:dy;
    return (int)((x>y?x:y)+(greedy?(x<y?x:y):0)+1);
}
#ifdef __cplusplus
extern "C" {
#endif
#ifdef MERCURYGX2_VDP1_LINES
void mgx_vdp1_lines_reset(void);
void mgx_vdp1_lines_stats(uint64_t *calls,uint64_t *major_steps);
#endif
#ifdef __cplusplus
}
#endif
