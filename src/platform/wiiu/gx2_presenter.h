// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>
namespace mercury {
constexpr unsigned gpu_footer_width=832, gpu_footer_height=16;
/* 0.4.1: the footer pixels changed since the presenter last copied them
   (video_draw_frame sets it; init sets it). Physical 84: the 53 KB footer was
   cleared, drawn, copied and flushed every frame (~2-3% of the emulation core)
   for a text that changes twice a second. */
extern bool gpu_footer_dirty;
bool gpu_presenter_init();
// Must follow the previous WHBGfxFinishRender/DrawDone. Copies borrowed bytes.
bool gpu_presenter_prepare(const uint8_t *rgba,unsigned width,unsigned height,const uint8_t *footer);
#ifdef MERCURYGX2_RENDERER26
void gpu_presenter_complete(); // Only after WHBGfxFinishRender has joined.
#endif
// Called inside the corresponding WHBGfxBeginRenderTV/DRC and FinishRender pair.
// screen: 0 TV, 1 GamePad (79: the buffer is cleared only when the area around
// the picture may not be black any more).
void gpu_presenter_draw(unsigned width,unsigned height,unsigned screen=0);
void gpu_presenter_set_aspect(unsigned aspect); /* 0.3.1: 0 4:3, 1 16:9 (stretched over the target) */
// 79: something else drew into the TV/GamePad buffers (menu, blank screen).
void gpu_presenter_bars_dirty();
// 0.3.0: characters of the FPS text in the footer texture, drawn over the picture's corner (0: none).
void gpu_presenter_set_fps_chars(unsigned chars);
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
