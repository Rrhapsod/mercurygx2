// SPDX-License-Identifier: GPL-2.0-only
#include "video.h"
#include "platform/framebuffer.h"
#include "core/integration/perf.h"
#ifdef MERCURYGX2_GPU_PRESENT
#include "gx2_presenter.h"
#include <whb/log.h>
#endif
#include <whb/gfx.h>
#include <gx2/mem.h>
#include <gx2/surface.h>
#ifdef MERCURYGX2_PRESENT_ASYNC
#include <gx2/display.h>
#include <gx2/event.h>
#include <gx2/state.h>
#include <gx2/swap.h>
#include "gx2_join.h"
#include <proc_ui/procui.h>
#endif
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <coreinit/cache.h>
#include <initializer_list>

namespace mercury {
namespace {
GX2Surface tv{}, drc{};
bool initialized = false;
#ifdef MERCURYGX2_GPU_PRESENT
bool frame_ok=true;
uint8_t footer_pixels[gpu_footer_width*gpu_footer_height*4];
#endif
// Fonte geométrica 3x5 original. Cada linha ocupa os três bits inferiores.
struct Glyph { char character; unsigned char rows[5]; };
constexpr Glyph font[] = {
    {'A',{2,5,7,5,5}}, {'B',{6,5,6,5,6}}, {'C',{3,4,4,4,3}},
    {'D',{6,5,5,5,6}}, {'E',{7,4,6,4,7}}, {'F',{7,4,6,4,4}},
    {'G',{3,4,5,5,3}}, {'H',{5,5,7,5,5}}, {'I',{7,2,2,2,7}},
    {'J',{1,1,1,5,2}}, {'K',{5,5,6,5,5}}, {'L',{4,4,4,4,7}},
    {'M',{5,7,7,5,5}}, {'N',{5,7,7,7,5}}, {'O',{2,5,5,5,2}},
    {'P',{6,5,6,4,4}}, {'Q',{2,5,5,3,1}}, {'R',{6,5,6,5,5}},
    {'S',{3,4,2,1,6}}, {'T',{7,2,2,2,2}}, {'U',{5,5,5,5,7}},
    {'V',{5,5,5,5,2}}, {'W',{5,5,7,7,5}}, {'X',{5,5,2,5,5}},
    {'Y',{5,5,2,2,2}}, {'Z',{7,1,2,4,7}},
    {'0',{7,5,5,5,7}}, {'1',{2,6,2,2,7}}, {'2',{6,1,2,4,7}},
    {'3',{6,1,2,1,6}}, {'4',{5,5,7,1,1}}, {'5',{7,4,6,1,6}},
    {'6',{3,4,6,5,2}}, {'7',{7,1,2,2,2}}, {'8',{2,5,2,5,2}},
    {'9',{2,5,3,1,6}}, {':',{0,2,0,2,0}}, {'.',{0,0,0,0,2}},
    {'-',{0,0,7,0,0}}, {'+',{0,2,7,2,0}}, {'/',{1,1,2,4,4}},
    {'=',{0,7,0,7,0}}, {'?',{6,1,2,0,2}}, {'(',{1,2,2,2,1}},
    {')',{4,2,2,2,4}}, {'_',{0,0,0,0,7}}, {' ',{0,0,0,0,0}}
};
bool allocate(GX2Surface& surface, const GX2Surface& target) {
    surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    surface.width = target.width;
    surface.height = target.height;
    surface.depth = 1;
    surface.mipLevels = 1;
    surface.format = target.format;
    surface.aa = GX2_AA_MODE1X;
    surface.use = GX2_SURFACE_USE_TEXTURE;
    surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    GX2CalcSurfaceSizeAndAlignment(&surface);
    surface.image = memalign(surface.alignment, surface.imageSize);
    return surface.image != nullptr;
}
void pixels(GX2Surface& surface, const char* const* lines, size_t count) {
    auto* data = static_cast<uint32_t*>(surface.image);
    for (size_t i = 0; i < surface.imageSize / sizeof(uint32_t); ++i) data[i] = 0x081126ff;
    const unsigned scale = surface.width >= 1280 ? 4 : 3;
    for (size_t line = 0; line < count; ++line) {
        unsigned x = 24, y = 24 + static_cast<unsigned>(line) * 9 * scale;
        if (y + 5 * scale > surface.height) break;
        for (const char* p = lines[line]; *p && x + 3 * scale < surface.width; ++p, x += 4 * scale) {
            const Glyph* glyph = &font[sizeof(font) / sizeof(font[0]) - 1];
            const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
            for (const auto& g : font) if (g.character == c) { glyph = &g; break; }
            for (unsigned row = 0; row < 5; ++row) for (unsigned col = 0; col < 3; ++col) {
                if (!(glyph->rows[row] & (4 >> col))) continue;
                for (unsigned dy = 0; dy < scale; ++dy) for (unsigned dx = 0; dx < scale; ++dx)
                    data[(y + row * scale + dy) * surface.pitch + x + col * scale + dx] = line == 0 ? 0x3adde6ff : 0xddfbffff;
            }
        }
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, surface.image, surface.imageSize);
}
}
#ifdef MERCURYGX2_PRESENT_ASYNC
static uint32_t release_callback(void *);
#endif
bool video_init() {
    initialized = WHBGfxInit();
    if (!initialized) return false;
#ifdef MERCURYGX2_PRESENT_ASYNC
    static bool release_registered=false; // ProcUI keeps it for the process
    if(!release_registered) {ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, release_callback, nullptr, 50);release_registered=true;}
#endif
    if (!allocate(tv, WHBGfxGetTVColourBuffer()->surface) ||
        !allocate(drc, WHBGfxGetDRCColourBuffer()->surface)) {
        video_shutdown();
        return false;
    }
#ifdef MERCURYGX2_GPU_PRESENT
    frame_ok=gpu_presenter_init();
    if(!frame_ok) {video_shutdown();return false;}
#endif
    return true;
}
#ifdef MERCURYGX2_PRESENT_ASYNC
/* A game frame may be submitted with GX2Flush only. Everything the GPU still
 * has queued then runs while the next frame is emulated. The join happens at
 * the next of: the core's own GPU joins (it is told work is pending), the next
 * presentation, a menu draw, shutdown. libwhb joins by itself before releasing
 * the foreground (GfxProcCallbackReleased calls GX2DrawDone). */
namespace {bool present_async=true,present_pending=false;}
static bool present_join() {
    if(!present_pending)return true;
    present_pending=false;
    const bool joined=GX2DrawDone();
#ifdef MERCURYGX2_RENDERER26
    gpu_presenter_complete();
#endif
    return joined;
}
void video_set_present_async(bool enabled) {present_join();present_async=enabled;}
/* Physical test48: PLUS exit hung in video_shutdown. ProcUI had released the
 * foreground (GfxProcCallbackReleased: GX2DrawDone, then sGfxHasForeground=0)
 * and present_join waited on GX2 again without it. libwhb itself never joins
 * after the release (WHBGfxShutdown checks sGfxHasForeground). Everything this
 * file submitted was joined by that callback, so completion is only bookkeeping. */
void video_foreground_released() {
    if(!present_pending)return;
    present_pending=false;
#ifdef MERCURYGX2_RENDERER26
    gpu_presenter_complete();
#endif
}
/* Physical test50: the notification above, driven by ProcUIInForeground() in
 * the main loop, did not prevent the hang: right after the release message
 * that function may still report the foreground, so the mark was never
 * cleared. A ProcUI release callback runs while the GPU is still ours (libwhb
 * joins in its own one): join there. Order relative to libwhb's callback does
 * not matter, a join with nothing pending returns at once. */
namespace {unsigned release_joins=0;}
static uint32_t release_callback(void *) {
    if(present_pending) {present_join();++release_joins;}
    return 0;
}
unsigned video_release_joins() {return release_joins;}
bool video_present_async() {return present_async;}
#endif
#ifdef MERCURYGX2_AUTOTEST
bool video_capture(const char *path) {
#ifdef MERCURYGX2_GPU_PRESENT
    return gpu_presenter_capture(path);
#else
    (void)path;return false;
#endif
}
#endif
namespace {unsigned game_screen=0;unsigned unused_blank=3;} /* see video_set_game_screen */
#ifdef MERCURYGX2_GPU_PRESENT
/* 71: the menu canvas on both screens (uploaded only when it changed). */
void video_draw_ui(const uint8_t *rgba, unsigned width, unsigned height, bool changed) {
    unused_blank=3; /* the menu is on both screens: blank the unused one again after it */
#ifdef MERCURYGX2_PRESENT_ASYNC
    present_join();
#endif
    WHBGfxBeginRender();
    if (changed) gpu_presenter_ui_upload(rgba, width, height);
    WHBGfxBeginRenderTV();
    gpu_presenter_draw_ui(WHBGfxGetTVColourBuffer()->surface.width, WHBGfxGetTVColourBuffer()->surface.height);
    WHBGfxFinishRenderTV();
    WHBGfxBeginRenderDRC();
    gpu_presenter_draw_ui(WHBGfxGetDRCColourBuffer()->surface.width, WHBGfxGetDRCColourBuffer()->surface.height);
    WHBGfxFinishRenderDRC();
    WHBGfxFinishRender(); // joins: the next upload may rewrite the texture
}
#endif
void video_draw(const char* const* lines, size_t count) {
#ifdef MERCURYGX2_PRESENT_ASYNC
    present_join();
#endif
    WHBGfxBeginRender();
    pixels(tv, lines, count);
    pixels(drc, lines, count);
#ifdef MERCURYGX2_GPU_PRESENT
    gpu_presenter_bars_dirty(); /* the text screen covers the whole buffers */
#endif
    WHBGfxBeginRenderTV();
    GX2CopySurface(&tv, 0, 0, &WHBGfxGetTVColourBuffer()->surface, 0, 0);
    WHBGfxFinishRenderTV();
    WHBGfxBeginRenderDRC();
    GX2CopySurface(&drc, 0, 0, &WHBGfxGetDRCColourBuffer()->surface, 0, 0);
    WHBGfxFinishRenderDRC();
    // libwhb faz GX2DrawDone: as superfícies CPU só são reescritas após a GPU terminar.
    WHBGfxFinishRender();
}
#ifdef MERCURYGX2_CORE_LOAD
/* 68: what the start of a presentation waits for, on every presented frame:
 * first the GPU finishing everything submitted for the previous one
 * (GX2WaitTimeStamp), then libwhb's wait for the previous swap to flip
 * (vsync). Diagnostics only; the order of work is unchanged. */
/* 69: flip latency, from the swap request (GX2SwapScanBuffers) to the flip
 * of that image (GX2GetSwapStatus lastFlip, read at the next presentation's
 * start): above one vsync period (16.7 ms) the image missed its first vsync. */
namespace {OSTime present_submitted=0,present_swap_at=0;uint32_t present_flip_seen=0;
uint64_t present_gpu_wait=0,present_vsync_wait=0,present_frames=0,present_gpu_busy=0,present_flips=0,present_flip_ticks=0,present_flip_late=0;
void present_flip_account() {
    uint32_t swaps=0,flips=0;OSTime last_flip=0,last_vsync=0;
    GX2GetSwapStatus(&swaps,&flips,&last_flip,&last_vsync);
    if(present_swap_at && flips!=present_flip_seen && last_flip>=present_swap_at) {
        const OSTime d=last_flip-present_swap_at;
        ++present_flips;present_flip_ticks+=uint64_t(d);
        if(OSTicksToMicroseconds(d)>16683)++present_flip_late;
        present_swap_at=0;
    }
    present_flip_seen=flips;
}
void present_swap_mark() {
    uint32_t swaps=0,flips=0;OSTime last_flip=0,last_vsync=0;
    GX2GetSwapStatus(&swaps,&flips,&last_flip,&last_vsync);
    present_flip_seen=flips;present_swap_at=OSGetSystemTime();
}
}
/* 70: GPU time of the TV and GamePad presentation passes (GPU clock after
 * each, read once the frame is retired). */
extern "C" void GX2SampleBottomGPUCycle(int64_t *sample);
extern "C" uint64_t GX2GPUTimeToCPUTime(uint64_t gpu_time);
namespace {int64_t *present_ts=nullptr;uint64_t present_tv_us=0,present_drc_us=0,present_ts_frames=0;bool present_ts_pending=false;
void present_ts_collect() {
    if(!present_ts || !present_ts_pending)return;
    present_ts_pending=false;
    DCInvalidateRange(present_ts,64);
    if(present_ts[0]>0 && present_ts[1]>=present_ts[0] && present_ts[2]>=present_ts[1]) {
        /* Convert instants, then subtract (the conversion has an offset). */
        const uint64_t t0=GX2GPUTimeToCPUTime(uint64_t(present_ts[0])),t1=GX2GPUTimeToCPUTime(uint64_t(present_ts[1])),t2=GX2GPUTimeToCPUTime(uint64_t(present_ts[2]));
        present_tv_us+=OSTicksToMicroseconds(OSTime(t1-t0));
        present_drc_us+=OSTicksToMicroseconds(OSTime(t2-t1));
        ++present_ts_frames;
    }
}
}
void video_present_waits(uint64_t out[10]) {
    out[0]=present_frames;out[1]=OSTicksToMicroseconds(present_gpu_wait);out[2]=OSTicksToMicroseconds(present_vsync_wait);out[3]=present_gpu_busy;
    out[4]=present_flips;out[5]=OSTicksToMicroseconds(present_flip_ticks);out[6]=present_flip_late;
    out[7]=present_ts_frames;out[8]=present_tv_us;out[9]=present_drc_us;
}
#endif
/* 70: the game image goes to one screen only (menu choice, Renan): the other
 * one is cleared to black, so the GPU draws the image once per frame. */
/* 73: the screen not chosen for the game gets nothing from the GPU. It is
 * cleared to black for a few presentations (the scan-out buffers alternate),
 * then neither cleared nor copied again: 2.1 ms of GPU per frame on the TV
 * in physical 72. The menu draws on both screens, so after it the black
 * presentations start again. */
void video_set_game_screen(unsigned screen) {game_screen=screen?1u:0u;unused_blank=3;}
void video_set_aspect(unsigned aspect) {gpu_presenter_set_aspect(aspect);}
namespace {bool fps_overlay=false;}
void video_set_fps_overlay(bool on) {fps_overlay=on;}
void video_draw_frame(const uint8_t *rgba,unsigned width,unsigned height,const char *status) {
#ifdef MERCURYGX2_GUI
    /* 0.3.0: presented frames per second, over the last half second */
    char fps_text[16];
    if(fps_overlay) {
        static OSTime since=0;static unsigned count=0,shown=0;
        const OSTime now=OSGetSystemTime();
        if(!since)since=now;
        ++count;
        const uint64_t us=OSTicksToMicroseconds(now-since);
        if(us>=500000) {shown=unsigned((count*1000000ull+us/2)/us);count=0;since=now;}
        std::snprintf(fps_text,sizeof(fps_text),"%u FPS",shown);
        status=fps_text;
        gpu_presenter_set_fps_chars(unsigned(std::strlen(fps_text)));
    } else gpu_presenter_set_fps_chars(0);
#endif
    MGX_PROFILE_BEGIN(MGX_PERF_GFX_BEGIN);
#ifdef MERCURYGX2_CORE_LOAD
    {   const OSTime t0=OSGetSystemTime();
        if(present_submitted && GX2GetRetiredTimeStamp()<present_submitted) {++present_gpu_busy;GX2WaitTimeStamp(present_submitted);}
        const OSTime t1=OSGetSystemTime();
        WHBGfxBeginRender();
        const OSTime t2=OSGetSystemTime();
        present_gpu_wait+=uint64_t(t1-t0);present_vsync_wait+=uint64_t(t2-t1);++present_frames;
        present_flip_account();
        if(GX2GetRetiredTimeStamp()>=present_submitted)present_ts_collect(); // previous frame retired
    }
#else
    WHBGfxBeginRender();
#endif
    MGX_PROFILE_END(MGX_PERF_GFX_BEGIN);
#ifdef MERCURYGX2_GPU_PRESENT
    MGX_PROFILE_BEGIN(MGX_PERF_UPLOAD);
#ifdef MERCURYGX2_PRESENT_ASYNC
    // The presenter rewrites CPU textures: the previous submission must be done.
    if(!present_join()) {frame_ok=false;MGX_PROFILE_END(MGX_PERF_UPLOAD);return;}
#endif
    {   /* 0.4.1: drawn only when the text changes (gpu_footer_dirty) */
        static char shown[gpu_footer_width/8+2];static bool drawn=false;
        const char *text=status?status:"";
        if(!drawn || std::strncmp(shown,text,sizeof(shown)-1)!=0) {
            std::strncpy(shown,text,sizeof(shown)-1);shown[sizeof(shown)-1]=0;drawn=true;
            std::memset(footer_pixels,0,sizeof(footer_pixels));
            unsigned x=0;
            for(const char *p=status;p && *p && x+6<gpu_footer_width;++p,x+=8) {
                const char c=static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
                for(const auto &g:font)if(g.character==c) {
                    for(unsigned y=0;y<5;++y)for(unsigned col=0;col<3;++col)if(g.rows[y]&(4>>col))
                        for(unsigned dy=0;dy<2;++dy)for(unsigned dx=0;dx<2;++dx) {
                            auto *pixel=footer_pixels+((y*2+dy)*gpu_footer_width+x+col*2+dx)*4;
                            pixel[0]=0xdd;pixel[1]=0xfb;pixel[2]=0xff;pixel[3]=0xff;
                        }
                    break;
                }
            }
            gpu_footer_dirty=true;
        }
    }
    frame_ok=gpu_presenter_prepare(rgba,width,height,footer_pixels);
    MGX_PROFILE_END(MGX_PERF_UPLOAD);
    if(!frame_ok)return; // Main requests exit; failed-join GPU copies retain their allocations.
    MGX_PROFILE_BEGIN(MGX_PERF_SUBMIT);
#ifdef MERCURYGX2_CORE_LOAD
    if(!present_ts) {present_ts=static_cast<int64_t *>(memalign(64,64));if(present_ts) {std::memset(present_ts,0,64);DCFlushRange(present_ts,64);}}
    const bool ts_on=present_ts && !present_ts_pending;
    if(ts_on)GX2SampleBottomGPUCycle(&present_ts[0]);
#endif
    const bool blank=unused_blank>0;
    if(blank)--unused_blank;
    if(game_screen==0 || blank) {
        WHBGfxBeginRenderTV();
        if(game_screen==0)gpu_presenter_draw(WHBGfxGetTVColourBuffer()->surface.width,WHBGfxGetTVColourBuffer()->surface.height,0);
        else {WHBGfxClearColor(0.0f,0.0f,0.0f,1.0f);gpu_presenter_bars_dirty();}
        WHBGfxFinishRenderTV();
    }
#ifdef MERCURYGX2_CORE_LOAD
    if(ts_on)GX2SampleBottomGPUCycle(&present_ts[1]);
#endif
    if(game_screen==1 || blank) {
        WHBGfxBeginRenderDRC();
        if(game_screen==1)gpu_presenter_draw(WHBGfxGetDRCColourBuffer()->surface.width,WHBGfxGetDRCColourBuffer()->surface.height,1);
        else {WHBGfxClearColor(0.0f,0.0f,0.0f,1.0f);gpu_presenter_bars_dirty();}
        WHBGfxFinishRenderDRC();
    }
#ifdef MERCURYGX2_CORE_LOAD
    if(ts_on) {GX2SampleBottomGPUCycle(&present_ts[2]);DCFlushRange(present_ts,64);present_ts_pending=true;}
#endif
    MGX_PROFILE_END(MGX_PERF_SUBMIT);
#else
    for(auto *surface : {&tv,&drc}) {
        MGX_PROFILE_BEGIN(surface==&tv?MGX_PERF_PREP_TV:MGX_PERF_PREP_DRC);
        auto *data=static_cast<uint32_t *>(surface->image);
        // Reserve a footer so a black BIOS boot still shows frame progress.
        if(surface->height<=32) {
            MGX_PROFILE_END(surface==&tv?MGX_PERF_PREP_TV:MGX_PERF_PREP_DRC);
            continue;
        }
        for(size_t i=0;i<surface->imageSize/4;++i)data[i]=0x000000ff;
        scale_saturn_rgba(data,surface->width,surface->height-32,surface->pitch,rgba,width,height);
        unsigned x=12;
        for(const char *p=status; p && *p && x+6<surface->width; ++p,x+=8) {
            const char c=static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
            for(const auto &g:font)if(g.character==c) {
                for(unsigned y=0;y<5;++y)for(unsigned col=0;col<3;++col)if(g.rows[y]&(4>>col))
                    for(unsigned dy=0;dy<2;++dy)for(unsigned dx=0;dx<2;++dx)
                        data[(surface->height-22+y*2+dy)*surface->pitch+x+col*2+dx]=0xddfbffff;
                break;
            }
        }
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,surface->image,surface->imageSize);
        MGX_PROFILE_END(surface==&tv?MGX_PERF_PREP_TV:MGX_PERF_PREP_DRC);
    }
    MGX_PROFILE_BEGIN(MGX_PERF_SUBMIT);
    WHBGfxBeginRenderTV();
    GX2CopySurface(&tv,0,0,&WHBGfxGetTVColourBuffer()->surface,0,0);
    WHBGfxFinishRenderTV();
    WHBGfxBeginRenderDRC();
    GX2CopySurface(&drc,0,0,&WHBGfxGetDRCColourBuffer()->surface,0,0);
    WHBGfxFinishRenderDRC();
    MGX_PROFILE_END(MGX_PERF_SUBMIT);
#endif
    MGX_PROFILE_BEGIN(MGX_PERF_FINISH);
#ifdef MERCURYGX2_PRESENT_ASYNC
    if(present_async) {
        // WHBGfxFinishRender without its GX2DrawDone.
#ifdef MERCURYGX2_CORE_LOAD
        present_swap_mark();
#endif
        GX2SwapScanBuffers();GX2Flush();GX2SetTVEnable(TRUE);GX2SetDRCEnable(TRUE);
        present_pending=true;
#ifdef MERCURYGX2_CORE_LOAD
        present_submitted=GX2GetLastSubmittedTimeStamp();
#endif
    } else
#endif
    {
#ifdef MERCURYGX2_CORE_LOAD
    present_swap_mark(); /* WHBGfxFinishRender: GPU drain, then the swap */
#endif
    WHBGfxFinishRender();
#ifdef MERCURYGX2_RENDERER26
    gpu_presenter_complete();
#endif
#ifdef MERCURYGX2_CORE_LOAD
    present_submitted=GX2GetLastSubmittedTimeStamp();
#endif
    }
    MGX_PROFILE_END(MGX_PERF_FINISH);
}
#ifdef MERCURYGX2_GPU_PRESENT
bool video_frame_ok() {return frame_ok;}
void video_log_layout() {
    // Called once outside the profiled frame; avoid SD/UDP IO per upload.
    WHBLogPrintf("BIOS GX2 presenter=NATIVE_TEXTURE filter=POINT aspect=4:3 alpha=OPAQUE footer=832x16 tv=%lux%lu drc=%lux%lu max_source=704x512 sync=WHB_DrawDone",
        static_cast<unsigned long>(tv.width),static_cast<unsigned long>(tv.height),
        static_cast<unsigned long>(drc.width),static_cast<unsigned long>(drc.height));
}
#endif
void video_shutdown() {
#ifdef MERCURYGX2_PRESENT_ASYNC
    // Only reached after ProcUI EXITING, i.e. after the foreground release in
    // which everything submitted was joined. Never wait on GX2 here.
    if(initialized)video_foreground_released();
    WHBLogPrintf("Shutdown video: async released, presenter begin");
#endif
#ifdef MERCURYGX2_GPU_PRESENT
    if(initialized)gpu_presenter_shutdown();
#endif
#ifdef MERCURYGX2_PRESENT_ASYNC
    WHBLogPrintf("Shutdown video: presenter done, libwhb begin");
#endif
    if (initialized) WHBGfxShutdown();
    initialized = false;
    std::free(tv.image); std::free(drc.image);
    tv = {}; drc = {};
}
}
