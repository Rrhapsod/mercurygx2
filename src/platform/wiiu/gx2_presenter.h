// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>
namespace mercury {
constexpr unsigned gpu_footer_width=832, gpu_footer_height=16;
bool gpu_presenter_init();
// Must follow the previous WHBGfxFinishRender/DrawDone. Copies borrowed bytes.
bool gpu_presenter_prepare(const uint8_t *rgba,unsigned width,unsigned height,const uint8_t *footer);
#ifdef MERCURYGX2_RENDERER26
void gpu_presenter_complete(); // Only after WHBGfxFinishRender has joined.
#endif
// Called inside the corresponding WHBGfxBeginRenderTV/DRC and FinishRender pair.
void gpu_presenter_draw(unsigned width,unsigned height);
#ifdef MERCURYGX2_AUTOTEST
// Test builds only: waits for the GPU and writes the displayed Saturn image
// (the texture the TV/DRC quads sample) as binary PPM. Main thread, after a draw.
bool gpu_presenter_capture(const char *path);
// The menu texture memory (what the GPU samples), binary PPM.
bool gpu_presenter_ui_capture(const char *path);
#endif
// 71: menu canvas (RGBA bytes) and its draw, full buffer 16:9 (linear filter).
bool gpu_presenter_ui_upload(const uint8_t *rgba,unsigned width,unsigned height);
void gpu_presenter_draw_ui(unsigned width,unsigned height);
// No outstanding draws; call before WHBGfxShutdown (GX2R allocator still alive).
void gpu_presenter_shutdown();
}
