// SPDX-License-Identifier: GPL-2.0-or-later
// VDP2 on the GPU, GX2 backend (see vdp2_gpu.cpp). Owner thread only.
#pragma once
#include <gx2/texture.h>
extern int mgx_vg_debug;
extern int mgx_vg_force;
extern int mgx_vg_bob;
#include <cstdint>
namespace mercury {
bool vdp2_gpu_init();
/* Inside the frame's render, before the TV/DRC targets: draws the latest
 * described image, if any; returns the texture to present (or null). The
 * texture is 704x512; the image is its top-left width x height. */
const GX2Texture *vdp2_gpu_frame(unsigned *width, unsigned *height);
/* 0.4.1: the field of the last image (bob deinterlace): 0 whole image, 1 the
 * field of the even display lines, 2 of the odd ones. The presenter places
 * them half a field line apart (they were drawn at the same height, so the
 * picture moved one line up and down every frame: Fighters Megamix shook). */
unsigned vdp2_gpu_field();
/* 0.4.1: interlaced pictures made whole, of which with both earlier fields usable (log). */
void vdp2_gpu_deint_stats(uint64_t out[2]);
struct Vdp2GpuStats {unsigned begins, submits, images, described, waits; bool ready; unsigned checks, checks_bad; const char *mode;};
/* GPU path in use (self-test passed, not withdrawn by the image checks) and
 * the chosen byte-order configuration (log, footer). */
bool vdp2_gpu_active();
const char *vdp2_gpu_mode();
Vdp2GpuStats vdp2_gpu_stats();
/* 70: cumulative GPU time per pass in microseconds: [0] measured frames,
 * [1] mask, [2..7] layers 0..5, [8] compositor; [9]/[10] layer clears done /
 * skipped. */
void vdp2_gpu_pass_stats(uint64_t out[15]); // 79: [11..13] layers drawn plain / nofx / generic; 76: [14] layers kept
#ifdef MERCURYGX2_VG_CHECK
const GX2Texture *vdp2_gpu_check(const GX2Texture *ref, unsigned width, unsigned height);
#endif
void vdp2_gpu_shutdown();
}
