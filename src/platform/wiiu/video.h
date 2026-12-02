// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstddef>
#include <cstdint>
namespace mercury {
bool video_init();
void video_draw(const char* const* lines, size_t count);
void video_draw_ui(const uint8_t *rgba, unsigned width, unsigned height, bool changed); /* 71: menu canvas */
void video_set_game_screen(unsigned screen); /* 0 TV, 1 GamePad (game frames only) */
void video_set_aspect(unsigned aspect); /* 0.3.1: game picture 0 4:3, 1 16:9 stretched */
void video_draw_frame(const uint8_t *rgba,unsigned width,unsigned height,const char *status);
void video_shutdown();
#ifdef MERCURYGX2_PRESENT_ASYNC
// true: a game frame is submitted without waiting for the GPU; the wait moves
// to the next point that needs the GPU idle. Select while no game is running.
void video_set_present_async(bool enabled);
bool video_present_async();
// Call once ProcUI no longer has the foreground (HOME, PLUS, exit). libwhb's
// release callback already ran GX2DrawDone while it still owned the GPU; this
// only drops the pending mark so nothing waits on GX2 again in the background.
void video_foreground_released();
unsigned video_release_joins(); // joins done by the ProcUI release callback
#endif
#ifdef MERCURYGX2_GPU_PRESENT
bool video_frame_ok();
#ifdef MERCURYGX2_AUTOTEST
bool video_capture(const char *path); // test builds: displayed Saturn image as PPM
#endif
void video_log_layout();
#endif
#ifdef MERCURYGX2_CORE_LOAD
/* frames, GPU wait us, vsync wait us, frames whose previous GPU work was still running */
void video_present_waits(uint64_t out[10]);
/* 0.3.0: frames per second in a corner of the game picture (Settings). */
void video_set_fps_overlay(bool on); /* frames, gpu_wait_us, vsync_wait_us, gpu_busy, flips, flip_latency_us, late_flips, gpu-timed frames, tv_us, drc_us */
#endif
}
