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
    /* 79 (SOUND_DIRECT): at full speed the samples go straight to AX and the
       AX resampling rate follows the buffer level (+-0.5%); the time stretch
       only runs while the emulation is slower than real time. */
    unsigned direct;               // 1 while in direct mode
    uint64_t direct_samples;       // samples handed over in direct mode
    uint64_t direct_entries, direct_exits;
    int src_ppm;                   // current AX rate correction, parts per million
    /* 0.4.1: output watchdog (mgx_sound_watch) */
    uint64_t stalls;               // times the voices stopped advancing while playing
    uint64_t restarts, reacquires, reinits; // recovery used: restart, new voices, AX again
} MgxSoundStats;
void mgx_sound_stats(MgxSoundStats *out);
void mgx_sound_configure(int stretch);
/* 0.4.1 (owner thread, once per frame, no sound job running): physical 84,
 * Marvel Super Heroes vs. Street Fighter: after each menu pause the voices
 * restarted but their play position never moved again, so the time stretch
 * filled up and no sample reached AX until the next game. When the position
 * stays still for 150 ms while playing, the output is recovered: restart the
 * voices, then new voices, then AX itself. Returns the recovery level used
 * (1..3) or 0; *play and *running describe voice 0 before the recovery. */
int mgx_sound_watch(unsigned *play, int *running);
/* Sound of the next boot: 0 discard (as before), 1 AX output through the
 * pitch-preserving time stretch (default), 2 AX output at the Saturn rate
 * (silence where the emulation falls behind). */
void mercury_saturn_set_sound(int mode);
#ifdef __cplusplus
}
#endif
