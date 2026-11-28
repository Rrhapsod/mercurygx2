// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Saturn sound output (opt-in SOUND), src/platform/wiiu/sound_ax.c. */
enum { SNDCORE_WIIU_AX=30 };
typedef struct MgxSoundStats {
    unsigned ready,error;          // error: 1 alloc, 2 buffer outside DSP range, 3 no voice
    uint64_t samples;              // stereo samples handed to AX
    uint64_t underruns;            // times the voice passed the writer (silence inserted)
    uint64_t stretch_segments;     // segments produced by the time stretch
    uint64_t dropped;              // samples dropped (stretch FIFO full)
    unsigned min_ratio_x1000;      // lowest tempo used, x1000 (1000 = real time)
} MgxSoundStats;
void mgx_sound_stats(MgxSoundStats *out);
void mgx_sound_configure(int stretch);
/* Sound of the next boot: 0 discard (as before), 1 AX output through the
 * pitch-preserving time stretch (default), 2 AX output at the Saturn rate
 * (silence where the emulation falls behind). */
void mercury_saturn_set_sound(int mode);
#ifdef __cplusplus
}
#endif
