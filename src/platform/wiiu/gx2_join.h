// SPDX-License-Identifier: GPL-2.0-only
#pragma once
/* GPU joins. On the console GX2DrawDone reports whether the GPU finished
 * (FALSE on timeout) and every caller treats FALSE as a GPU failure. Cemu's
 * HLE GX2DrawDone does not return a meaningful value, which made every join
 * "fail" on the Cemu bench. Test builds (AUTOTEST, Cemu only) still wait and
 * treat the join as complete; console candidates keep the checked result. */
#include <gx2/event.h>
#ifdef MERCURYGX2_AUTOTEST
static inline BOOL mgx_gx2_draw_done(void) {GX2DrawDone();return TRUE;}
#define GX2DrawDone mgx_gx2_draw_done
#endif
