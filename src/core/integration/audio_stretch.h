// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Time stretch of interleaved stereo s16 at 44.1 kHz, pitch preserved
 * (WSOLA: overlap-add of input segments chosen by cross-correlation).
 * tempo = input consumed / output produced: 1 = unchanged duration, 0.8 =
 * 25% longer. Written for MercuryGX2's sound output, independent of AX. */
enum { MGX_STRETCH_SEQ=1323,   /* 30 ms segment */
       MGX_STRETCH_OVL=441,    /* 10 ms crossfade */
       MGX_STRETCH_SEEK=441,   /* 10 ms search for the best join */
       MGX_STRETCH_IN=16384 }; /* input FIFO, stereo frames */
typedef struct MgxStretch {
    int16_t in[MGX_STRETCH_IN*2];
    uint32_t in_count;         /* frames in the FIFO */
    double position;           /* fractional input position of the next segment */
    int16_t mid[MGX_STRETCH_OVL*2]; /* tail to crossfade with the next segment */
    int primed;
    uint64_t segments,input_frames,output_frames,dropped_frames;
} MgxStretch;
void mgx_stretch_reset(MgxStretch *s);
/* Frames the FIFO can take now. */
uint32_t mgx_stretch_space(const MgxStretch *s);
/* Input frames not yet consumed (the FIFO level a rate controller wants). */
uint32_t mgx_stretch_pending(const MgxStretch *s);
/* Appends up to n stereo frames (excess beyond the FIFO is dropped, counted). */
void mgx_stretch_push(MgxStretch *s,const int16_t *stereo,uint32_t n);
/* Produces at most max stereo frames into out at the given tempo
 * (clamped to [0.3,1.5]); returns the number produced (a multiple of the
 * segment step, or 0 while not enough input is buffered). */
uint32_t mgx_stretch_pull(MgxStretch *s,int16_t *out,uint32_t max,double tempo);
#ifdef __cplusplus
}
#endif
