#include "core/integration/smpc_timing.h"
#ifdef MERCURYGX2_VDP1_LINES
#include "core/integration/vdp1_lines.h"
#endif
#ifdef MERCURYGX2_SETA_CORE
#include "core/integration/seta_core.h"
#endif
#ifdef MERCURYGX2_SOURCE_CACHE
#include "core/integration/sh2_source_cache.h"
#endif
// SPDX-License-Identifier: GPL-2.0-only
#ifdef MERCURYGX2_VDP2_BANDS
#include "core/integration/vdp_bands.h"
#endif
#include "build_info.h"
#ifdef MERCURYGX2_DISPATCHER
#include "core/integration/sh2_dispatch.h"
#endif
#include "core/integration/boot_checkpoint.h"
#ifdef MERCURYGX2_TRACE_JIT
#include "core/integration/sh2_ppc_trace.h"
#endif
#ifdef MERCURYGX2_GPU_COMPOSITOR
#include "core/integration/gpu_compositor.h"
#endif
#ifdef MERCURYGX2_DISC_BOOT
#include "boot_selection.h"
#include "core/integration/disc_image.h"
#ifdef MERCURYGX2_VDP2_REJECTS
extern "C" uint64_t mgx_vdp2_reject[13]; /* vdp_band_scroll.inc */
#endif
#ifdef MERCURYGX2_VDP1_BUDGET
extern "C" unsigned long long mgx_vdp1_budget_cuts,mgx_vdp1_budget_cut_commands; /* vdp1.c */
extern "C" uint32_t mgx_vdp1_budget,mgx_vdp1_budget_max;
#endif
#ifdef MERCURYGX2_SETA_VERSIONS
extern "C" uint32_t seta_ver_hits,seta_ver_stores,seta_reuse_hits,seta_reuse_overflow; /* compiler.c */
#endif
#ifdef MERCURYGX2_VDP1_LATE_READ
extern "C" unsigned long long mgx_vdp1_late_stats[6]; /* vdp1.c */
extern "C" uint32_t mgx_vdp1_late_cap;
#endif
#ifdef MERCURYGX2_SOUND_POSTED_WRITES
extern "C" unsigned long long mgx_snd_posted_writes,mgx_snd_posted_flushes; /* scsp.c */
#endif
#ifdef MERCURYGX2_SOUND_PIPELINE
extern "C" unsigned long long mgx_snd_pipe_lines,mgx_snd_late_reqs; /* scsp.c */
#ifdef MERCURYGX2_SOUND_DEPTH64
extern "C" unsigned long long mgx_snd_wait_kind_us[4],mgx_snd_wait_kind_n[4],mgx_snd_wait_room_us[17],mgx_snd_wait_room_n[17]; /* scsp.c */
#endif
#endif
#ifdef MERCURYGX2_M68K_SCAN_FOLD
extern "C" unsigned long long mgx_m68k_scan_folds,mgx_m68k_scan_iters; /* musashi/m68kcpu.c */
#endif
#ifdef MERCURYGX2_VDP1_DIRTY
extern "C" uint64_t mercury_vdp1_copied_kib; /* vidsoft.c */
#ifdef MERCURYGX2_VDP1_LANES
extern "C" unsigned long long mercury_vdp1_lane_draws[2]; /* vidsoft.c */
extern "C" int mercury_vdp1_split;
#ifdef MERCURYGX2_VDP1_LANES_VERIFY
extern "C" unsigned long long mercury_vdp1_verify_draws,mercury_vdp1_verify_bad,mercury_vdp1_verify_bytes;
#endif
#endif
#endif
#ifdef MERCURYGX2_VDP2_ASYNC
extern "C" uint64_t mercury_vdp2_copied_kib; /* vidsoft.c */
#endif
#ifdef MERCURYGX2_SCU_DSP_IDLE
extern "C" uint64_t mgx_scu_dsp_idle[2]; /* scu.c */
#ifdef MERCURYGX2_DSP_IDLE_DMA
extern "C" uint64_t mgx_scu_dsp_idle_dma[2]; /* scu.c, 71 */
#endif
#endif
#ifndef MERCURYGX2_BOOT_ROOT
#define MERCURYGX2_BOOT_ROOT "/vol/external01/mercurygx2"
#endif

#endif
#include "bios_integration.h"
#ifdef MERCURYGX2_CPU_COST
#include "cpu_benchmark.h"
#include "core/integration/cpu_cost.h"
#endif
#include "core/integration/saturn_core.h"
#include "core/integration/perf.h"
#ifdef MERCURYGX2_MATCH_TRACE
#include "core/integration/match_trace.h"
#include "core/integration/match_skip.h"
#endif
#ifdef MERCURYGX2_ACCELERATED
#include "core/integration/sh2_jit.h"
#ifdef MERCURYGX2_BLOCK_JIT
#include "core/integration/sh2_blocks.h"
#endif
#include "core/integration/vdp_gpu.h"
#ifdef MERCURYGX2_TILE_CACHE
#include "core/integration/vdp_tile_cache.h"
#endif
#endif
#ifdef MERCURYGX2_PARALLEL_VIDEO
#include "core/integration/video_workers.h"
#ifdef MERCURYGX2_SOUND_CORE
#include "core/integration/sound_worker.h"
#ifdef MERCURYGX2_DISC_AHEAD
extern "C" void mgx_disc_ahead_stats(uint64_t out[2]);
#endif
#ifdef MERCURYGX2_SLAVE_CORE
extern "C" int mgx_seta_xcore(int *checked);
extern "C" int mgx_seta_slave_core_active(void);
extern "C" void mgx_seta_slave_stats(uint64_t out[16]);
#endif
extern "C" int MgxSoundAsync(void);
extern "C" int mercury_sound_core;
#endif
#endif
#ifdef MERCURYGX2_SOUND
#include "core/integration/sound_ax.h"
#endif
#include "platform/wiiu/input.h"
#include "platform/wiiu/storage.h"
#include "platform/wiiu/video.h"
#ifdef MERCURYGX2_SETA_WAITS
extern "C" unsigned long long mgx_seta_wait_cycles[2];
#endif
#ifdef MERCURYGX2_VDP2_GPU
#include "platform/wiiu/vdp2_gpu.h"
#endif
#include <whb/log.h>
#include <whb/log_udp.h>
#include <whb/proc.h>
#include <proc_ui/procui.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <sysapp/launch.h>
#include "saturn_pad.h"
#ifdef MERCURYGX2_GUI
#include "platform/wiiu/menu.h"
#include "platform/wiiu/gx2_presenter.h"
#include "ui/settings.h"
#include "ui/catalog.h"
#include <string>
#include <vector>
extern "C" void mgx_sound_route(int device);  /* sound_ax.c: 0 TV, 1 GamePad */
extern "C" void mgx_sound_pause(int pause);
#endif
extern "C" unsigned long long mgx_scu_counts[4],mgx_scu_dma_dst[16]; /* scu.c (70, log only) */
#ifdef MERCURYGX2_SETA_CORE
extern "C" unsigned long long mgx_seta_foreign_slices[2]; /* seta_core.c (0.4.1, log only) */
#endif
#ifdef MERCURYGX2_VG_ASYNC
extern "C" unsigned long long mercury_vg_async_jobs,mercury_vg_async_sync,mercury_vg_copied_kib; /* vidsoft.c */
#endif
#ifdef MERCURYGX2_CORE_LOAD
#include "platform/wiiu/core_load.h"
#include <coreinit/core.h>
#endif
#ifdef MERCURYGX2_PC_SAMPLE
#include "platform/wiiu/pc_sampler.h"
#endif
#include <cstdio>
#ifdef MERCURYGX2_AUTOTEST
#include <cstring>
#include <cstdlib>
#include <sys/stat.h>
#endif

#ifdef MERCURYGX2_LOG_WORKER
#include <cstring>
extern "C" volatile uint32_t mgx_vdp1_drawing,mgx_watch_slices;
extern "C" volatile unsigned mgx_watch_wait __attribute__((weak));
extern "C" void mgx_sound_worker_debug(uint32_t out[4]) __attribute__((weak));
/* Log writer thread, on a stall: racy reads, diagnostics only. */
static void watch_info_line(char *buffer,unsigned size) {
    std::snprintf(buffer,size,"msh2_pc=%08lx vdp1_drawing=%08x slices=%u waiting=%u",static_cast<unsigned long>(mercury_saturn_pc()),
        unsigned(mgx_vdp1_drawing),unsigned(mgx_watch_slices),&mgx_watch_wait?unsigned(mgx_watch_wait):0u);
    if(mgx_sound_worker_debug) {uint32_t d[4];mgx_sound_worker_debug(d);const size_t used=std::strlen(buffer);
        std::snprintf(buffer+used,size-used," sound_posted=%u sound_done=%u sound_sleeping=%u",unsigned(d[0]),unsigned(d[1]),unsigned(d[2]));}
}
#endif
#ifndef MERCURYGX2_BIOS_PATH
#define MERCURYGX2_BIOS_PATH "/vol/external01/mercurygx2/bios/saturn_bios.bin"
#endif
namespace {
#ifdef MERCURYGX2_MATCH_TRACE
#include "match_report.inc"
#endif
#ifdef MERCURYGX2_AUTOTEST
/* Test builds only (Cemu bench): MERCURYGX2_BOOT_ROOT/autotest.txt boots one
 * game without the menu, presses Start every start_every frames (after 600)
 * and pad bit alt_bit halfway between, writes the displayed image of the listed
 * frames to shots/<frame>.ppm and autotest.done after `frames` frames. Lines:
 * disc=games/...cue region=1|4|12 ram=0|1|4|auto frameskip=0|1|2 async=0|1
 * start_every=N alt_bit=B frames=N shots=a,b,c
 * input=path (96): plays a recorded session (frame,buttons in hex, as
 * extracted from the INPUT log lines) instead of start_every; analog
 * sessions (97) add a third column, the 3D Control Pad axes. */
#include <vector>
namespace {
std::vector<uint16_t> autotest_input;
std::vector<uint32_t> autotest_axes;
struct AutoTest {
    bool active=false,started=false,finished=false;
    char disc[512]{};unsigned region=1,ram=0,frameskip=0,start_every=180,frames=3600,shots[32]{},shot_count=0;
    int alt_bit=-1,async=-1,interp=0,f12=0,pipeline=-1;bool ram_auto=false;
    bool exit_running=false; /* 78: at the end, leave the app with the game still running (HOME -> Close path) */
    bool stop=false; /* 0.5.1 (round 103): at the end, stop the core as the pause menu's Quit does */
    unsigned stall_ms=0;bool crash=false; /* 0.5.1: test of the stop watchdog and of the exception log */
    unsigned hang_frame=0,hang_ms=0; /* 0.5.1 (round 104): sd_hang=FRAME,MS, an SD write of the log writer that lasts MS */
    /* 71, menu builds: menu=1 drives the menu instead of booting directly:
       menu_keys=L:KEY,... presses KEY on main-loop iteration L (A B X Y UP
       DOWN LEFT RIGHT PLUS MINUS L R PAUSE=L3+R3), menu_shots=L,... captures
       the menu, menu_done=L ends the test. */
    bool menu=false;unsigned menu_keys[64][2]{},menu_key_count=0,menu_shots[16]{},menu_shot_count=0,menu_done=0;
} autotest;
void autotest_load() {
    FILE *f=std::fopen(MERCURYGX2_BOOT_ROOT "/autotest.txt","r");if(!f)return;
    char line[600];
    while(std::fgets(line,sizeof(line),f)) {
        char *v=std::strchr(line,'=');if(!v)continue;*v++=0;
        v[std::strcspn(v,"\r\n")]=0;
        if(!std::strcmp(line,"disc"))std::snprintf(autotest.disc,sizeof(autotest.disc),"%s/%s",MERCURYGX2_BOOT_ROOT,v);
        else if(!std::strcmp(line,"region"))autotest.region=unsigned(std::atoi(v));
        else if(!std::strcmp(line,"ram")) {autotest.ram_auto=!std::strcmp(v,"auto");autotest.ram=unsigned(std::atoi(v));}
        else if(!std::strcmp(line,"frameskip"))autotest.frameskip=unsigned(std::atoi(v));
        else if(!std::strcmp(line,"async"))autotest.async=std::atoi(v);
        else if(!std::strcmp(line,"cpu"))autotest.interp=!std::strcmp(v,"interp");
        else if(!std::strcmp(line,"capture"))autotest.f12=!std::strcmp(v,"f12");
        else if(!std::strcmp(line,"pipeline"))autotest.pipeline=std::atoi(v);
        else if(!std::strcmp(line,"start_every"))autotest.start_every=unsigned(std::atoi(v));
        else if(!std::strcmp(line,"alt_bit"))autotest.alt_bit=std::atoi(v);
        else if(!std::strcmp(line,"frames"))autotest.frames=unsigned(std::atoi(v));
        else if(!std::strcmp(line,"exit_running"))autotest.exit_running=std::atoi(v)!=0;
        else if(!std::strcmp(line,"stop"))autotest.stop=std::atoi(v)!=0;
        else if(!std::strcmp(line,"stall_ms"))autotest.stall_ms=unsigned(std::atoi(v));
        else if(!std::strcmp(line,"crash"))autotest.crash=std::atoi(v)!=0;
        else if(!std::strcmp(line,"sd_hang")) {autotest.hang_frame=unsigned(std::atoi(v));if(const char *c=std::strchr(v,','))autotest.hang_ms=unsigned(std::atoi(c+1));}
#ifdef MERCURYGX2_VDP2_GPU
        else if(!std::strcmp(line,"vgdebug"))mgx_vg_debug=std::atoi(v);
        else if(!std::strcmp(line,"vgforce"))mgx_vg_force=std::atoi(v);
        else if(!std::strcmp(line,"vgbob"))mgx_vg_bob=std::atoi(v);
#endif
        else if(!std::strcmp(line,"menu"))autotest.menu=std::atoi(v)!=0;
        else if(!std::strcmp(line,"menu_done"))autotest.menu_done=unsigned(std::atoi(v));
        else if(!std::strcmp(line,"menu_shots"))
            for(char *t=std::strtok(v,",");t && autotest.menu_shot_count<16;t=std::strtok(nullptr,","))autotest.menu_shots[autotest.menu_shot_count++]=unsigned(std::atoi(t));
        else if(!std::strcmp(line,"menu_keys"))
            for(char *t=std::strtok(v,",");t && autotest.menu_key_count<64;t=std::strtok(nullptr,",")) {
                char *k=std::strchr(t,':');if(!k)continue;*k++=0;
                static const struct {const char *name;uint32_t bits;} keys[]={{"A",VPAD_BUTTON_A},{"B",VPAD_BUTTON_B},{"X",VPAD_BUTTON_X},
                    {"Y",VPAD_BUTTON_Y},{"UP",VPAD_BUTTON_UP},{"DOWN",VPAD_BUTTON_DOWN},{"LEFT",VPAD_BUTTON_LEFT},{"RIGHT",VPAD_BUTTON_RIGHT},
                    {"PLUS",VPAD_BUTTON_PLUS},{"MINUS",VPAD_BUTTON_MINUS},{"L",VPAD_BUTTON_L},{"R",VPAD_BUTTON_R},
                    {"PAUSE",VPAD_BUTTON_STICK_L|VPAD_BUTTON_STICK_R}};
                for(const auto &key:keys)if(!std::strcmp(k,key.name)) {
                    autotest.menu_keys[autotest.menu_key_count][0]=unsigned(std::atoi(t));
                    autotest.menu_keys[autotest.menu_key_count++][1]=key.bits;
                }
            }
        else if(!std::strcmp(line,"input")) {
            char path[600];std::snprintf(path,sizeof(path),"%s/%s",MERCURYGX2_BOOT_ROOT,v);
            if(FILE *in=std::fopen(path,"r")) {
                char l[64];unsigned fr,b,a;
                while(std::fgets(l,sizeof(l),in)) {
                    const int n=std::sscanf(l,"%u,%x,%x",&fr,&b,&a);
                    if(n<2 || fr>=(1u<<20))continue;
                    if(autotest_input.size()<=fr)autotest_input.resize(fr+1,0);
                    autotest_input[fr]=uint16_t(b);
                    if(n==3) {
                        if(autotest_axes.size()<=fr)autotest_axes.resize(fr+1,MGX_AXES_CENTRE);
                        autotest_axes[fr]=a;
                    }
                }
                std::fclose(in);
            }
            WHBLogPrintf("AUTOTEST input=%s frames=%u",path,unsigned(autotest_input.size()));
        }
        else if(!std::strcmp(line,"shots"))
            for(char *t=std::strtok(v,",");t && autotest.shot_count<32;t=std::strtok(nullptr,","))autotest.shots[autotest.shot_count++]=unsigned(std::atoi(t));
    }
    std::fclose(f);
    autotest.active=autotest.disc[0]!=0 || autotest.menu;
    WHBLogPrintf("AUTOTEST active=%u disc=%s region=%u ram=%s%u frameskip=%u start_every=%u alt_bit=%d frames=%u shots=%u",
        unsigned(autotest.active),autotest.disc,autotest.region,autotest.ram_auto?"auto/":"",autotest.ram,autotest.frameskip,
        autotest.start_every,autotest.alt_bit,autotest.frames,autotest.shot_count);
}
uint32_t autotest_axis(uint64_t frame) {
    return frame<autotest_axes.size()?autotest_axes[size_t(frame)]:MGX_AXES_CENTRE;
}
uint16_t autotest_buttons(uint64_t frame) {
    if(!autotest_input.empty())return frame<autotest_input.size()?autotest_input[size_t(frame)]:0;
    uint16_t b=0;const unsigned n=autotest.start_every;
    if(frame>600 && n && frame%n<4)b|=1u<<6;
    if(autotest.alt_bit>=0 && frame>600 && n && (frame+n/2)%n<4)b|=uint16_t(1u<<autotest.alt_bit);
    return b;
}
}
#endif
#ifdef MERCURYGX2_PERF_ENABLED
#ifdef MERCURYGX2_VRAM_TRACK
extern "C" void mgx_vram_track_stats(uint64_t out[5]);
#endif
#ifdef MERCURYGX2_SPRITE_DIRECT
extern "C" void mgx_sprite_direct_stats(unsigned long long *frames,unsigned long long *rejects,unsigned long long *restores);
#endif
uint64_t profile_clock() { return static_cast<uint64_t>(OSGetSystemTime()); }
uint64_t previous_report_ticks=0;
unsigned profile_windows=0;
#ifdef MERCURYGX2_FRAME_SKIP
/* Up to this many consecutive frames are emulated without being drawn while
 * emulation is behind real time. 0 draws every frame. Selected before boot. */
unsigned frameskip_limit=0; // 67: off by default (R: OFF -> UP TO 2 -> UP TO 1); the emulation now runs at full speed
uint64_t frameskip_total=0;
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
bool delay_loops_enabled=true; // L in the selector (VDP1_ASYNC builds: always on, L is the VDP1 mode)
#ifdef MERCURYGX2_VDP1_DIRTY
bool vdp1_parallel=true; // L in the selector: VDP1 on its worker core or on the emulation core
#endif
#endif
#ifdef MERCURYGX2_SH2_BOOST
unsigned sh2_boost_pct=100; // MINUS alone in the selector: 100 -> 125 -> 150 -> 175
#endif
#ifdef MERCURYGX2_PRESENT_ASYNC
bool present_async_enabled=true; // ZR in the selector
#ifdef MERCURYGX2_SOUND
int sound_mode=1; // ZL in the selector: 0 off, 1 on (time stretch), 2 on at the Saturn rate
#endif
#endif
void profile_report(bool force) {
    MgxPerfWindow w{};
    mgx_perf_peek(&w);
    if(!force && w.frames<60)return;
    if(!mgx_perf_take(&w))return;
    const auto start=profile_clock();
#ifdef MERCURYGX2_LOG_BATCH
    mercury::storage_log_batch(true); // one write for the whole report, see storage.cpp
#endif
#ifdef MERCURYGX2_CPU_COST
    MgxCpuCostWindow cost{};mgx_cpu_cost_take(&cost);
#endif
    const auto us=[](uint64_t ticks) { return static_cast<unsigned long long>(mgx_perf_us(ticks)); };
    const auto n=[](uint64_t count) { return static_cast<unsigned long long>(count); };
    ++profile_windows;
#ifdef MERCURYGX2_CPU_COST
    WHBLogPrintf("CPU COST window=%u first=%llu last=%llu sampled_frames=%llu clock_reads=%llu invalid=%u aborted=%u root_includes_device_callbacks=1 residual_includes_dispatch_glue=1",
        profile_windows,n(w.first_frame),n(w.last_frame),n(cost.frames),n(cost.reads),cost.invalid,cost.aborted);
    static const char *names[]={"body","lookup","source","fetch","memory","compile","rw","copy_dc","rx","ic","fallback"};
    for(unsigned cpu=0;cpu<2;++cpu) {
        WHBLogPrintf("CPU COST root window=%u cpu=%u ticks=%llu us=%llu",profile_windows,cpu,n(cost.root_ticks[cpu]),us(cost.root_ticks[cpu]));
        for(unsigned id=0;id<MGX_COST_COUNT;++id)
            WHBLogPrintf("CPU COST part window=%u cpu=%u name=%s ticks=%llu us=%llu calls=%llu",profile_windows,cpu,names[id],n(cost.ticks[cpu][id]),us(cost.ticks[cpu][id]),n(cost.calls[cpu][id]));
    }
#endif
    WHBLogPrintf("BIOS PERF window=%u first=%llu last=%llu frames=%llu samples=%llu active_us=%llu core_us=%llu min_us=%llu max_us=%llu sample_us=%llu clock_reads=%llu invalid=%u aborted=%u previous_report_us=%llu",
        profile_windows,n(w.first_frame),n(w.last_frame),n(w.frames),n(w.samples),
        us(w.active_ticks),us(w.core_ticks),us(w.min_ticks),us(w.max_ticks),us(w.sampled_ticks),
        n(w.clock_reads),unsigned(w.invalid_frames),unsigned(w.aborted_frames),us(previous_report_ticks));
#ifdef MERCURYGX2_GRAPHICS36
    const char *video_names[]={"erase","memory","prepare","plan_inclusive","rows","convert","submit","wait","reference","fallback","layer_build","layer_gpu","frame_begin"};
    for(unsigned id=0;id<MGX_VIDEO_COUNT;++id)
        WHBLogPrintf("VIDEO36 window=%u phase=%s sampled_us=%llu calls=%llu",profile_windows,video_names[id],us(w.video_ticks[id]),n(w.video_calls[id]));
    uint64_t cleared=0,dense=0;mgx_titan_row_stats(&cleared,&dense);
    MgxComposeStats sparse{};mgx_comp_stats(&sparse);
    WHBLogPrintf("VIDEO36 work clear_bytes=%llu dense_clear_bytes=%llu checked_pixels=%llu skipped_rows=%llu",n(cleared),n(dense),n(sparse.checked_pixels),n(sparse.skipped_rows));
#ifdef MERCURYGX2_COMPOSE_SPANS
    MgxComposeSpanStats spans{};mgx_comp_span_stats(&spans);
    WHBLogPrintf("COMPOSE SPANS planes=%llu baseline_pixels=%llu converted_pixels=%llu zeroed_pixels=%llu",
        n(spans.planes),n(spans.baseline_pixels),n(spans.converted_pixels),n(spans.zeroed_pixels));
#endif
#ifdef MERCURYGX2_VDP1_LINES
    uint64_t line_counts=0,line_steps=0;mgx_vdp1_lines_stats(&line_counts,&line_steps);
    WHBLogPrintf("VDP1 LINES counts=%llu avoided_steps=%llu",n(line_counts),n(line_steps));
#endif
#endif
    WHBLogPrintf("BIOS PERF core window=%u exclusive_sample_us core_other=%llu msh2=%llu ssh2=%llu scsp=%llu m68k=%llu vdp1=%llu vdp2=%llu titan=%llu scu=%llu smpc=%llu cd=%llu",
        profile_windows,us(w.exclusive[MGX_PERF_CORE]),us(w.exclusive[MGX_PERF_MASTER]),
        us(w.exclusive[MGX_PERF_SLAVE]),us(w.exclusive[MGX_PERF_SCSP]),us(w.exclusive[MGX_PERF_M68K]),
        us(w.exclusive[MGX_PERF_VDP1]),us(w.exclusive[MGX_PERF_VDP2]),us(w.exclusive[MGX_PERF_TITAN]),
        us(w.exclusive[MGX_PERF_SCU]),us(w.exclusive[MGX_PERF_SMPC]),us(w.exclusive[MGX_PERF_CD]));
    WHBLogPrintf("BIOS PERF loop window=%u exclusive_sample_us hblank=%llu soundline=%llu vblank_in=%llu vblank_out=%llu",
        profile_windows,us(w.exclusive[MGX_PERF_HBLANK]),us(w.exclusive[MGX_PERF_SOUNDLINE]),
        us(w.exclusive[MGX_PERF_VBLANK_IN]),us(w.exclusive[MGX_PERF_VBLANK_OUT]));
    WHBLogPrintf("BIOS PERF vg window=%u exclusive_sample_us snapshot=%llu describe=%llu wait=%llu finish=%llu",
        profile_windows,us(w.exclusive[MGX_PERF_VG_SNAPSHOT]),us(w.exclusive[MGX_PERF_VG_DESCRIBE]),
        us(w.exclusive[MGX_PERF_VG_WAIT]),us(w.exclusive[MGX_PERF_VG_FINISH]));
    WHBLogPrintf("BIOS PERF scu window=%u exclusive_sample_us dsp=%llu dma=%llu",
        profile_windows,us(w.exclusive[MGX_PERF_SCU_DSP]),us(w.exclusive[MGX_PERF_SCU_DMA]));
    WHBLogPrintf("BIOS PERF frontend window=%u exclusive_sample_us other=%llu input=%llu gfx_begin=%llu prep_tv=%llu prep_drc=%llu submit=%llu finish_wait=%llu frame_log=%llu upload=%llu",
        profile_windows,us(w.exclusive[MGX_PERF_FRAME]),us(w.exclusive[MGX_PERF_INPUT]),
        us(w.exclusive[MGX_PERF_GFX_BEGIN]),us(w.exclusive[MGX_PERF_PREP_TV]),us(w.exclusive[MGX_PERF_PREP_DRC]),
        us(w.exclusive[MGX_PERF_SUBMIT]),us(w.exclusive[MGX_PERF_FINISH]),us(w.exclusive[MGX_PERF_LOG]),us(w.exclusive[MGX_PERF_UPLOAD]));
    WHBLogPrintf("BIOS PERF calls window=%u msh2=%llu ssh2=%llu scsp=%llu m68k=%llu vdp1=%llu vdp2=%llu titan=%llu scu=%llu smpc=%llu cd=%llu",
        profile_windows,n(w.calls[MGX_PERF_MASTER]),n(w.calls[MGX_PERF_SLAVE]),n(w.calls[MGX_PERF_SCSP]),
        n(w.calls[MGX_PERF_M68K]),n(w.calls[MGX_PERF_VDP1]),n(w.calls[MGX_PERF_VDP2]),
        n(w.calls[MGX_PERF_TITAN]),n(w.calls[MGX_PERF_SCU]),n(w.calls[MGX_PERF_SMPC]),n(w.calls[MGX_PERF_CD]));
#ifdef MERCURYGX2_PARALLEL_VIDEO
    MgxVideoWorkersStats video{};mgx_video_workers_stats(&video);
#ifndef MERCURYGX2_ACCELERATED
    WHBLogPrintf("BIOS VIDEO workers=%u cores=%u,%u,%u batches=%llu worker_jobs=%llu fast_sprites=%llu general_quads=%llu renderer=CPU_ROWS synchronous=1 SH2_JIT=OFF",
        video.workers,video.cores[0],video.cores[1],video.cores[2],n(video.batches),n(video.worker_jobs),
        n(mercury_saturn_fast_sprites()),n(mercury_saturn_general_quads()));
#else
    MgxJitStats jit{};MgxGpuStats gpu{};mgx_vdp_gpu_stats(&gpu);
#ifndef MERCURYGX2_SETA_CORE
    mgx_sh2_jit_stats(&jit);
#else
    MgxSetaStats seta{};mgx_seta_stats(&seta);
    jit.ready=seta.ready;jit.error=seta.error;jit.bytes=seta.published_bytes;jit.core=seta.core;
    WHBLogPrintf("SETA35 selected=%u ready=%u error=%u core=%u compiled=%u published_bytes=%u invalidated=%u faults=%u fault_pc=%08x fault_address=%08x slices=%llu,%llu cycles=%llu,%llu irq=%llu,%llu sleeps=%llu,%llu",
        mgx_seta_selected(),seta.ready,seta.error,seta.core,seta.compiled,seta.published_bytes,seta.invalidations,seta.faults,seta.fault_pc,seta.fault_address,
        (unsigned long long)seta.slices[0],(unsigned long long)seta.slices[1],(unsigned long long)seta.cycles[0],(unsigned long long)seta.cycles[1],
        (unsigned long long)seta.interrupts[0],(unsigned long long)seta.interrupts[1],(unsigned long long)seta.sleeps[0],(unsigned long long)seta.sleeps[1]);
#ifdef MERCURYGX2_SMPC38
    const MgxSmpcTiming timing=mercury_smpc_timing();
    WHBLogPrintf("SMPC38 requests=%u status=%u peripheral=%u max_wait_us=%u last_line=%u",
        unsigned(timing.requests),unsigned(timing.status_reports),unsigned(timing.peripheral_reports),
        unsigned(timing.max_wait_us),unsigned(timing.last_report_line));
#endif
#endif
    WHBLogPrintf("BIOS ACCEL jit_ready=%u jit_opcodes=%u jit_bytes=%u jit_core=%u jit_error=%u sampled_native=%llu sampled_fallback=%llu jit_tier=%s gpu_ready=%u gpu_error=%u gpu_batches=%llu gpu_quads=%llu gpu_tiles=%llu readbacks=%llu vdp1_paths=%llu vdp1_fallback=%llu vdp2_layers=%llu vdp2_fallback=%llu workers=%u cores=%u,%u,%u",
        jit.ready,jit.opcodes,jit.bytes,jit.core,jit.error,n(jit.sampled_native),n(jit.sampled_fallback),
#ifdef MERCURYGX2_SETA_CORE
        "SETA_RESIDENT",
#elif defined(MERCURYGX2_DISPATCHER)
        "RESIDENT_DISPATCHER",
#elif defined(MERCURYGX2_TRACE_JIT)
        "TRACE_BUS_CONTROL",
#elif defined(MERCURYGX2_BLOCK_JIT)
        "BLOCKS",
#else
        "OPCODE",
#endif
        gpu.ready,gpu.error,n(gpu.batches),n(gpu.quads),n(gpu.tiles),n(gpu.readbacks),n(gpu.vdp1_commands),n(gpu.vdp1_fallback),
        n(gpu.vdp2_layers),n(gpu.vdp2_fallback),video.workers,video.cores[0],video.cores[1],video.cores[2]);
#ifdef MERCURYGX2_VDP2_GPU
    {const auto g=mercury::vdp2_gpu_stats();
     WHBLogPrintf("VDP2 GPU ready=%d begins=%u submits=%u images=%u described=%u waits=%u checks=%u bad=%u mode=%s",g.ready?1:0,g.begins,g.submits,g.images,g.described,g.waits,
         g.checks,g.checks_bad,g.mode);}
#endif
#ifdef MERCURYGX2_VDP2_REJECTS
    {const uint64_t *r=mgx_vdp2_reject;
     WHBLogPrintf("VDP2 REJECT zoom=%llu mosaic=%llu line_scroll=%llu vcell_scroll=%llu special_pri=%llu window=%llu interlace=%llu cycle=%llu colors=%llu color_calc=%llu line_table=%llu begin=%llu tile_finish=%llu",
         n(r[0]),n(r[1]),n(r[2]),n(r[3]),n(r[4]),n(r[5]),n(r[6]),n(r[7]),n(r[8]),n(r[9]),n(r[10]),n(r[11]),n(r[12]));}
#endif
#endif
#endif
#ifdef MERCURYGX2_GPU_BATCHED
    WHBLogPrintf("BIOS BATCH VDP1=CPU VDP2=GX2_TILE_BANDS atlas_bytes=%llu vertex_bytes=%llu readback_bytes=%llu sampled_batches=%llu upload_sample_us=%llu wait_sample_us=%llu invalidate_sample_us=%llu fast_sprites=%llu general_quads=%llu",
        n(gpu.atlas_bytes),n(gpu.vertex_bytes),n(gpu.readback_bytes),n(gpu.sampled_batches),
        us(gpu.upload_ticks),us(gpu.wait_ticks),us(gpu.invalidate_ticks),n(mercury_saturn_fast_sprites()),n(mercury_saturn_general_quads()));
#endif
#ifdef MERCURYGX2_TILE_CACHE
    MgxTileStats tiles{};mgx_vdp_tile_stats(&tiles);
    WHBLogPrintf("BIOS TILES hits=%llu misses=%llu raw_bytes=%llu palette_changes=%llu sampled_layers=%llu prepare_sample_us=%llu commit_sample_us=%llu",
        n(tiles.hits),n(tiles.misses),n(tiles.raw_bytes),n(tiles.palette_changes),n(tiles.sampled_layers),us(tiles.prepare_ticks),us(tiles.commit_ticks));
#ifdef MERCURYGX2_TILE_LINKS
    WHBLogPrintf("TILE LINKS hits=%llu slow=%llu resets=%llu changed_pages=%llu",
        n(tiles.link_hits),n(tiles.link_slow),n(tiles.link_resets),n(tiles.changed_pages));
#ifdef MERCURYGX2_CELL_MEMO
    WHBLogPrintf("CELL MEMO hits=%llu misses=%llu flush_state=%llu flush_pages=%llu bypass=%llu",
        n(tiles.memo_hits),n(tiles.memo_misses),n(tiles.memo_flush_state),n(tiles.memo_flush_pages),n(tiles.memo_bypass));
#ifdef MERCURYGX2_CELL_PAGES
    WHBLogPrintf("CELL PAGES stale=%llu vram=%llu cram=%llu any_cram=%llu",n(tiles.memo_cell_stale),n(tiles.memo_stale_vram),n(tiles.memo_stale_cram),n(tiles.memo_stale_anycram));
#ifdef MERCURYGX2_CELL_NAMES
    WHBLogPrintf("CELL NAMES changed=%llu",n(tiles.memo_name_changed));
#endif
#endif
#endif
#endif
#endif
#ifdef MERCURYGX2_BLOCK_JIT
    MgxBlockStats blocks{};mgx_sh2_blocks_stats(&blocks);
    WHBLogPrintf("BIOS BLOCKS ready=%u error=%u core=%u compiled=%u native_bytes=%u arena_bytes=%u invalidations=%u evictions=%u sampled_blocks=%llu sampled_ops=%llu sampled_source_rejects=%llu sampled_short=%llu",
        blocks.ready,blocks.error,blocks.core,blocks.compiled,blocks.code_bytes,unsigned(MGX_BLOCK_ARENA_BYTES),blocks.invalidations,blocks.evictions,
        n(blocks.sampled_blocks),n(blocks.sampled_ops),n(blocks.sampled_source_rejects),n(blocks.sampled_short));
#endif
#ifdef MERCURYGX2_DISC_BOOT
    MgxDiscStats disc{};mgx_disc_stats(&disc);
    WHBLogPrintf("SATURN DISC mounted=%u files=%u tracks=%u leadout=%u reads=%llu failures=%llu",disc.mounted,disc.files,disc.tracks,disc.leadout,n(disc.reads),n(disc.failures));
#endif
#if defined(MERCURYGX2_TRACE_JIT) && !defined(MERCURYGX2_DISPATCHER)
    MgxTraceStats trace{};mgx_sh2_trace_stats(&trace);
    WHBLogPrintf("BIOS TRACE sampled_alu=%llu sampled_memory=%llu sampled_control=%llu sampled_helpers=%llu sampled_fetch_guards=%llu mismatches=%llu slots=8192 max_ops=24 storage=VARIABLE_PAGES",
        n(trace.sampled_alu),n(trace.sampled_memory),n(trace.sampled_control),n(trace.sampled_helpers),n(trace.sampled_guards),n(trace.mismatches));
#ifdef MERCURYGX2_TRACE_SPANS
    WHBLogPrintf("BIOS SPANS sampled_calls=%llu sampled_ops=%llu rejects=%llu register_forwarding=1 cache_line_guard=1",n(trace.sampled_spans),n(trace.sampled_span_ops),n(trace.span_rejects));
#endif
#endif
#ifdef MERCURYGX2_GPU_COMPOSITOR
    MgxComposeStats compose{};mgx_comp_stats(&compose);
#ifdef MERCURYGX2_RENDERER26
    WHBLogPrintf("BIOS RESIDENT staged_frames=%llu staged_bytes=%llu present_frames=%llu present_bytes=%llu checks=%llu failures=%llu",n(compose.staged_frames),n(compose.staged_bytes),n(compose.present_frames),n(compose.present_bytes),n(compose.present_checks),n(compose.present_failures));
#endif
    WHBLogPrintf("BIOS COMPOSITOR frames=%llu deferred_layers=%llu cpu_upload_bytes=%llu fallbacks=%llu native_final_readback="
#ifdef MERCURYGX2_RENDERER26
        "ON_DEMAND resident_present=GPU_COPY_GUARDED"
#elif defined(MERCURYGX2_COMPOSITOR_GUARD)
        "ON resident_present=0"
#else
        "OFF resident_present=1"
#endif
        ,
        n(compose.frames),n(compose.deferred_layers),n(compose.cpu_bytes),n(compose.fallbacks));
#ifdef MERCURYGX2_VDP2_PRIORITY
    WHBLogPrintf("BIOS PRIORITY layers=%llu window_layers=%llu window_quads=%llu mode=TILE_PIXEL_ALPHA",n(compose.priority_layers),n(compose.window_layers),n(compose.window_quads));
#endif
#ifdef MERCURYGX2_TRACE_SPANS
    WHBLogPrintf("BIOS LINEAR gpu_copy_bytes=%llu draws=%llu cpu_planes=%llu independent_planes=1",n(compose.gpu_copy_bytes),n(compose.draws),n(compose.cpu_planes));
#endif
#endif
#ifdef MERCURYGX2_COMPOSITOR_GUARD
    WHBLogPrintf("BIOS GPU VERIFY selftest=%u disabled=%u checks=%llu failures=%llu stage=%u pixel=%u expected=%08X actual=%08X",
        unsigned(compose.guard_selftest),unsigned(compose.guard_disabled),n(compose.guard_checks),n(compose.guard_failures),
        unsigned(compose.guard_stage),unsigned(compose.guard_pixel),unsigned(compose.guard_expected),unsigned(compose.guard_actual));
#endif
#ifdef MERCURYGX2_VDP2_BANDS
    MgxBandStats bands{};mgx_vdp_bands_stats(&bands);
    WHBLogPrintf("BIOS BANDS layers=%llu lines=%llu bands=%llu merged_rows=%llu state_splits=%llu window_splits=%llu horizontal_layers=%llu",
        n(bands.layers),n(bands.lines),n(bands.bands),n(bands.merged_rows),n(bands.state_splits),n(bands.window_splits),n(bands.horizontal_layers));
#endif
#ifdef MERCURYGX2_DISPATCHER
#ifdef MERCURYGX2_SOURCE_CACHE
    MgxSourceStats sources{};mgx_source_stats(&sources);
    WHBLogPrintf("BIOS SOURCE sampled_hits=%llu sampled_resolves=%llu",n(sources.hits),n(sources.resolves));
#endif
#ifdef MERCURYGX2_STRUCTURAL_SH2
    MgxRegionStats regions{};mgx_region_stats(&regions);
    WHBLogPrintf("BIOS REGIONS max_ops=%u wide_entries=%llu links=%llu hash_lookups=%llu token_hits=%llu token_misses=%llu direct_reads=%llu direct_writes=%llu",
        regions.maximum_ops,n(regions.wide_entries),n(regions.links),n(regions.hash_lookups),n(regions.token_hits),n(regions.token_misses),n(regions.direct_reads),n(regions.direct_writes));
#endif
#ifdef MERCURYGX2_NATIVE_EXEC
#ifdef MERCURYGX2_EVENT_EXEC
    MgxEventStats events{};mgx_event_stats(&events);
    WHBLogPrintf("BIOS EVENTS published=%u invalidated=%u dependencies=%u reused_contracts=%u source=EVENT_DIRECTORY policy=GUARDED",
        unsigned(events.published),unsigned(events.invalidated),unsigned(events.dependencies),unsigned(events.reused));
#endif
    MgxNativeStats native{};mgx_native_stats(&native);
    WHBLogPrintf("BIOS NATIVE entries=%u guards=%u misses=%u prepared=%u population=ALL_FRAMES legacy_dispatch_counts=SLOW_PATH_ONLY",
        unsigned(native.entries),unsigned(native.guards),unsigned(native.misses),unsigned(native.prepared));
#endif
    MgxDispatchStats dispatch{};mgx_dispatch_stats(&dispatch);
    WHBLogPrintf("BIOS DISPATCH slices=%llu lookups=%llu native_blocks=%llu native_ops=%llu helpers=%llu memory_calls=%llu memory_rejects=%llu cold_exits=%llu source_rejects=%llu budget_exits=%llu loop_entries=%llu loop_ops=%llu memory_next=%llu memory_next_hits=%llu",
       n(dispatch.slices),n(dispatch.lookups),n(dispatch.native_blocks),n(dispatch.native_ops),n(dispatch.helpers),n(dispatch.memory_calls),n(dispatch.memory_rejects),n(dispatch.cold_exits),n(dispatch.source_rejects),n(dispatch.budget_exits),n(dispatch.loop_entries),n(dispatch.loop_ops),n(dispatch.memory_next),n(dispatch.memory_next_hits));
#ifdef MERCURYGX2_SH2_FUSION
    WHBLogPrintf("BIOS FUSION calls=%llu completed=%llu continued=%llu verified_words=%llu duplicate_words_avoided=%llu",
        n(dispatch.fused_calls),n(dispatch.fused_completed),n(dispatch.fused_hits),n(dispatch.guard_words),n(dispatch.guard_words_saved));
#endif
#endif
#ifdef MERCURYGX2_GPU_PIPELINE
    WHBLogPrintf("BIOS PIPELINE atlas_hits=%llu atlas_evictions=%llu direct_layers=%llu deferred_joins=%llu final_present="
#ifdef MERCURYGX2_RENDERER26
       "CANONICAL_GPU_COPY"
#else
       "CPU_STAGING"
#endif
       ,
       n(gpu.atlas_hits),n(gpu.atlas_evictions),n(gpu.direct_layers),n(gpu.deferred_joins));
#endif
#ifdef MERCURYGX2_RENDER_CACHE
    MgxLayerCacheStats retained{};mgx_vdp_layer_stats(&retained);
#ifdef MERCURYGX2_RENDERER26
    WHBLogPrintf("BIOS PREPARE hits=%llu line_callbacks=%llu line_applies=%llu generations=%llu",n(retained.prepare_hits),n(retained.line_callbacks),n(retained.line_applies),n(retained.line_generations));
#endif
    WHBLogPrintf("BIOS RETAINED attempts=%llu hits=%llu captures=%llu compared_bytes=%llu key_states=%llu memory_updates=%llu",n(retained.attempts),n(retained.hits),n(retained.captures),n(retained.compared_bytes),n(retained.key_states),n(retained.memory_updates));
#endif
#ifdef MERCURYGX2_FRAME_SKIP
    WHBLogPrintf("FRAMESKIP limit=%u skipped=%llu",frameskip_limit,n(frameskip_total));
#endif
#ifdef MERCURYGX2_SETA_FASTPATH
    {uint64_t v[3]={};mgx_seta_fastpath_stats(v);
     WHBLogPrintf("SETA FASTPATH slow_lookups=%llu slow_reads=%llu slow_writes=%llu",n(v[0]),n(v[1]),n(v[2]));}
#endif
#ifdef MERCURYGX2_SOUND
    {MgxSoundStats s{};mgx_sound_stats(&s);
     WHBLogPrintf("SOUND ready=%u error=%u samples=%llu underruns=%llu stretch_segments=%llu dropped=%llu min_tempo_x1000=%u",s.ready,s.error,n(s.samples),n(s.underruns),n(s.stretch_segments),n(s.dropped),s.min_ratio_x1000);
#ifdef MERCURYGX2_SOUND_DIRECT
     WHBLogPrintf("SOUND DIRECT on=%u samples=%llu entries=%llu exits=%llu src_ppm=%d",s.direct,n(s.direct_samples),n(s.direct_entries),n(s.direct_exits),s.src_ppm);
#endif
     if(s.stalls)WHBLogPrintf("SOUND WATCH stalls=%llu restarts=%llu reacquires=%llu reinits=%llu",n(s.stalls),n(s.restarts),n(s.reacquires),n(s.reinits));
     }
#endif
#ifdef MERCURYGX2_QUAD_TABLES
    {uint64_t v[4]={};mgx_vdp_gpu_quad_tables(v);
     WHBLogPrintf("QUAD TABLES enabled=%llu table_quads=%llu formula_quads=%llu build_mismatches=%llu",n(v[0]),n(v[1]),n(v[2]),n(v[3]));}
#endif
#ifdef MERCURYGX2_SETA_LINKS
    {uint64_t v[3]={};mgx_seta_links_stats(v);
     WHBLogPrintf("SETA LINKS direct_branches=%llu veneer_branches=%llu device_reads_asm=%llu",n(v[0]),n(v[1]),n(v[2]));}
#endif
#ifdef MERCURYGX2_SETA_LDC_IRQ
    {uint64_t v[2]={};mgx_seta_ldc_irq_stats(v);
     WHBLogPrintf("SETA LDC IRQ master=%llu slave=%llu",n(v[0]),n(v[1]));}
#endif
#ifdef MERCURYGX2_SETA_VERSIONS
    {/* 108: rewritten blocks installed from a kept version / compiled as a new one (compiler.c) */
     WHBLogPrintf("SETA VERSIONS hits=%u stores=%u reuse_hits=%u overflow=%u",unsigned(seta_ver_hits),unsigned(seta_ver_stores),unsigned(seta_reuse_hits),unsigned(seta_reuse_overflow));}
#endif
#ifdef MERCURYGX2_SETA_WAITS
    {/* 80: device wait states charged (cumulative) */
     WHBLogPrintf("SETA WAITS master=%llu slave=%llu",n(mgx_seta_wait_cycles[0]),n(mgx_seta_wait_cycles[1]));}
#endif
#ifdef MERCURYGX2_SETA_CORE
    {/* 0.4.1: code outside work RAM, interpreted */
     if(mgx_seta_foreign_slices[0] || mgx_seta_foreign_slices[1])
         WHBLogPrintf("SETA FOREIGN master=%llu slave=%llu",n(mgx_seta_foreign_slices[0]),n(mgx_seta_foreign_slices[1]));}
#endif
#ifdef MERCURYGX2_VRAM_TRACK
    {uint64_t v[5]={};mgx_vram_track_stats(v);
     WHBLogPrintf("VRAM TRACK enabled=%u passes=%llu pages=%llu audits=%llu missed=%llu",unsigned(v[0]),n(v[1]),n(v[2]),n(v[3]),n(v[4]));}
#endif
#ifdef MERCURYGX2_SPRITE_DIRECT
    {unsigned long long frames=0,rejects=0,restores=0;mgx_sprite_direct_stats(&frames,&rejects,&restores);
     WHBLogPrintf("SPRITE DIRECT frames=%llu rejects=%llu restores=%llu",frames,rejects,restores);}
#endif
#ifdef MERCURYGX2_SCU_DSP_IDLE
    {WHBLogPrintf("SCU DSP IDLE folds=%llu instructions=%llu",n(mgx_scu_dsp_idle[0]),n(mgx_scu_dsp_idle[1]));}
#ifdef MERCURYGX2_DSP_IDLE_DMA
    {WHBLogPrintf("SCU DSP IDLE DMA folds=%llu instructions=%llu",n(mgx_scu_dsp_idle_dma[0]),n(mgx_scu_dsp_idle_dma[1]));}
#endif
#endif
#ifdef MERCURYGX2_VDP1_ASYNC
    {MgxAsyncStats st{};mgx_async_stats(&st);
     WHBLogPrintf("VDP1 ASYNC jobs=%llu waited=%llu core=%u",n(st.jobs),n(st.waited),st.core);
#ifdef MERCURYGX2_VDP1_BUDGET
     /* 0.4.1: draws cut by the VDP1 work limit (lists of garbage) */
     WHBLogPrintf("VDP1 BUDGET limit=%u cuts=%llu cut_commands=%llu max_uncut=%u",unsigned(mgx_vdp1_budget),
         n(mgx_vdp1_budget_cuts),n(mgx_vdp1_budget_cut_commands),unsigned(mgx_vdp1_budget_max));
#endif
#ifdef MERCURYGX2_VDP1_LATE_READ
     /* 0.4.1: draw starts that waited for the VDP1's read of the list */
     WHBLogPrintf("VDP1 LATE cap=%u draws=%llu at_time=%llu early=%llu log_full=%llu undo_bytes=%llu undo_draws=%llu",
         unsigned(mgx_vdp1_late_cap),n(mgx_vdp1_late_stats[0]),n(mgx_vdp1_late_stats[1]),n(mgx_vdp1_late_stats[2]),
         n(mgx_vdp1_late_stats[3]),n(mgx_vdp1_late_stats[4]),n(mgx_vdp1_late_stats[5]));
#endif
#ifdef MERCURYGX2_VDP1_DIRTY
     WHBLogPrintf("VDP1 SNAPSHOT copied_kib=%llu",n(mercury_vdp1_copied_kib));
#ifdef MERCURYGX2_VDP1_LANES
     {   /* 77: VDP1 drawn as two lanes (rows split between core 2 and core 0) */
         MgxAsyncStats l1{},l0{};mgx_async_stats_slot(1,&l1);mgx_async_stats_slot(0,&l0);
         /* 108: lane 0 (core 2) working time and both lanes' last submission-to-end times */
         WHBLogPrintf("VDP1 LANES one=%llu two=%llu split_row=%d lane1_jobs=%llu lane1_busy_ms=%llu lane1_waited=%llu lane0_busy_ms=%llu span_us=%u,%u",
             n(mercury_vdp1_lane_draws[0]),n(mercury_vdp1_lane_draws[1]),mercury_vdp1_split,n(l1.jobs),n(l1.busy_us/1000),n(l1.waited),
             n(l0.busy_us/1000),mgx_async_last_span_us(0),mgx_async_last_span_us(1));
#ifdef MERCURYGX2_VDP1_LANES_VERIFY
         {WHBLogPrintf("VDP1 LANES VERIFY draws=%llu bad=%llu bad_bytes=%llu",n(mercury_vdp1_verify_draws),n(mercury_vdp1_verify_bad),n(mercury_vdp1_verify_bytes));}
#endif
     }
#endif
#endif
#ifdef MERCURYGX2_VDP2_ASYNC
     {MgxAsyncStats a{},b{};mgx_async_stats_slot(1,&a);mgx_async_stats_slot(2,&b);
      MgxAsyncStats c{};mgx_async_stats_slot(0,&c);
      WHBLogPrintf("VDP2 ASYNC jobs=%llu waited=%llu,%llu cores=%u,%u copied_kib=%llu busy_ms=%llu,%llu vdp1_busy_ms=%llu",n(a.jobs),n(a.waited),n(b.waited),a.core,b.core,n(mercury_vdp2_copied_kib),
          n(a.busy_us/1000),n(b.busy_us/1000),n(c.busy_us/1000));}
#endif
    }
#endif
#ifdef MERCURYGX2_VG_ASYNC
    {
        MgxAsyncStats g{},h{};mgx_async_stats_slot(2,&g);mgx_async_stats_slot(3,&h); // 76: slot 3 = core 2
        WHBLogPrintf("VG ASYNC jobs=%llu owner_describes=%llu waited=%llu core=%u busy_ms=%llu vram_copied_kib=%llu core2_jobs=%llu core2_busy_ms=%llu core2_waited=%llu",
            n(mercury_vg_async_jobs),n(mercury_vg_async_sync),n(g.waited),g.core,n(g.busy_us/1000),n(mercury_vg_copied_kib),n(h.jobs),n(h.busy_us/1000),n(h.waited));
    }
#endif
    {   /* 70: SCU work since the previous report (DSP instructions, DMA ticks) */
        static unsigned long long last[4],last_dst[16];
        WHBLogPrintf("SCU WORK dsp_instr=%llu dsp_calls=%llu exec_calls=%llu dma_ticks=%llu fast_dma_words vdp1=%llu vdp2=%llu vdp2_cram_regs=%llu other=%llu",
            n(mgx_scu_counts[0]-last[0]),n(mgx_scu_counts[1]-last[1]),n(mgx_scu_counts[2]-last[2]),n(mgx_scu_counts[3]-last[3]),
            n(mgx_scu_dma_dst[0xC]-last_dst[0xC]),n(mgx_scu_dma_dst[0xE]-last_dst[0xE]),n(mgx_scu_dma_dst[0xF]-last_dst[0xF]),
            n([&]{unsigned long long t=0;for(int k=0;k<16;++k)if(k!=0xC && k!=0xE && k!=0xF)t+=mgx_scu_dma_dst[k]-last_dst[k];return t;}()));
        for(int k=0;k<4;++k)last[k]=mgx_scu_counts[k];
        for(int k=0;k<16;++k)last_dst[k]=mgx_scu_dma_dst[k];
    }
#ifdef MERCURYGX2_RESET_TRACE
    {   /* 109: the master entered the BIOS reset code after the game ran */
        static MgxResetTrace t;
        if(mgx_reset_trace_take(&t)) {
            WHBLogPrintf("RESET TRACE frame=%llu game_slices=%u sr=%08x pr=%08x vbr=%08x gbr=%08x sp=%08x",
                t.frame,unsigned(t.game_slices),unsigned(t.sr),unsigned(t.pr_now),unsigned(t.vbr),unsigned(t.gbr),unsigned(t.sp));
            for(unsigned k=0;k<64;++k)WHBLogPrintf("RESET SLICE %02u start=%08x pr=%08x r15=%08x end=%08x",k,
                unsigned(t.start[k]),unsigned(t.pr[k]),unsigned(t.r15[k]),unsigned(t.end[k]));
            for(unsigned k=0;k<16;++k)if(t.rom_start[k] || t.rom_end[k])WHBLogPrintf("RESET ROM %02u start=%08x pr=%08x end=%08x",k,
                unsigned(t.rom_start[k]),unsigned(t.rom_pr[k]),unsigned(t.rom_end[k]));
            for(unsigned k=0;k<16;k+=8)WHBLogPrintf("RESET %s %08x %08x %08x %08x %08x %08x %08x %08x",k?"R8-15":"R0-7",
                unsigned(t.r[k]),unsigned(t.r[k+1]),unsigned(t.r[k+2]),unsigned(t.r[k+3]),unsigned(t.r[k+4]),unsigned(t.r[k+5]),unsigned(t.r[k+6]),unsigned(t.r[k+7]));
            for(unsigned k=0;k<16;k+=8)WHBLogPrintf("RESET STACK+%02x %08x %08x %08x %08x %08x %08x %08x %08x",k*4,
                unsigned(t.stack[k]),unsigned(t.stack[k+1]),unsigned(t.stack[k+2]),unsigned(t.stack[k+3]),unsigned(t.stack[k+4]),unsigned(t.stack[k+5]),unsigned(t.stack[k+6]),unsigned(t.stack[k+7]));
            for(unsigned k=0;k<t.cd_count;++k)WHBLogPrintf("RESET CD %02u in=%04x %04x %04x %04x out=%04x %04x %04x %04x hirq=%04x",k,
                t.cd[k][0],t.cd[k][1],t.cd[k][2],t.cd[k][3],t.cd[k][4],t.cd[k][5],t.cd[k][6],t.cd[k][7],t.cd[k][8]);
        }
    }
#endif
#ifdef MERCURYGX2_SOUND_CORE
    {MgxSoundWorkerStats st;mgx_sound_worker_stats(&st);
     WHBLogPrintf("SOUND CORE thread=%u jobs=%llu owner_waits=%llu sleeps=%llu core=%u owner_ran=%llu wait_ms=%llu lane_yields=%llu helper_ran=%llu helper_core=%u",unsigned(MgxSoundAsync()),n(st.jobs),n(st.waits),n(st.sleeps),st.core,n(st.stolen),n(st.wait_us/1000),n(st.yielded),n(st.helper_ran),st.helper_core);}
#ifdef MERCURYGX2_SOUND_POSTED_WRITES
    {WHBLogPrintf("SOUND POSTED writes=%llu owner_flushes=%llu",n(mgx_snd_posted_writes),n(mgx_snd_posted_flushes));}
#endif
#ifdef MERCURYGX2_SOUND_PIPELINE
    {WHBLogPrintf("SOUND PIPELINE queued_lines=%llu late_scu_requests=%llu",n(mgx_snd_pipe_lines),n(mgx_snd_late_reqs));}
#ifdef MERCURYGX2_SOUND_DEPTH64
    {   /* 113: cumulative owner sound waits: us/count by kind, and room waits by 16-line group */
        char wl[640];int at=std::snprintf(wl,sizeof(wl),"SOUND WAITS frame_end=%llu/%llu vg_drain=%llu/%llu access=%llu/%llu dma=%llu/%llu room_us_by_line16=",
            n(mgx_snd_wait_kind_us[0]),n(mgx_snd_wait_kind_n[0]),n(mgx_snd_wait_kind_us[1]),n(mgx_snd_wait_kind_n[1]),
            n(mgx_snd_wait_kind_us[2]),n(mgx_snd_wait_kind_n[2]),n(mgx_snd_wait_kind_us[3]),n(mgx_snd_wait_kind_n[3]));
        for(int k=0;k<17 && at>0 && at<(int)sizeof(wl)-24;++k)at+=std::snprintf(wl+at,sizeof(wl)-at,"%s%llu/%llu",k?",":"",n(mgx_snd_wait_room_us[k]),n(mgx_snd_wait_room_n[k]));
        WHBLogPrintf("%s",wl);
    }
#endif
#endif
#ifdef MERCURYGX2_M68K_SCAN_FOLD
    {WHBLogPrintf("SOUND M68K scan_folds=%llu folded_iterations=%llu",n(mgx_m68k_scan_folds),n(mgx_m68k_scan_iters));}
#endif
#endif
#ifdef MERCURYGX2_CORE_LOAD
    {   /* 69: work per core over the wall time since the previous report.
           Workers time their own jobs (core_load.cpp); the owner's core is
           the wall time minus what the owner waited for: presentation (GPU
           and vsync), async video joins and the sound worker (a spin). */
        static uint32_t last_work[3];static uint64_t last_pw[10],last_join=0,last_sound=0;static OSTime last_at=0;
        uint32_t work[3];mgx_core_load_work_us(work);const OSTime now=OSGetSystemTime();
        uint64_t pw[10];mercury::video_present_waits(pw);
        uint64_t join=0;
#ifdef MERCURYGX2_VDP1_ASYNC
        join=mgx_async_owner_wait_us();
#endif
        uint64_t sound=0;
#ifdef MERCURYGX2_SOUND_CORE
        {MgxSoundWorkerStats st;mgx_sound_worker_stats(&st);sound=st.wait_us;}
#endif
        if(last_at) {
            const uint64_t wall=OSTicksToMicroseconds(now-last_at);
            uint64_t d[3];for(int k=0;k<3;++k)d[k]=uint32_t(work[k]-last_work[k]);
            const uint64_t present=(pw[1]-last_pw[1])+(pw[2]-last_pw[2]),jw=join-last_join,sw=sound>=last_sound?sound-last_sound:0;
            const unsigned oc=unsigned(OSGetCoreId());
            const uint64_t waits=present+jw+sw;
            d[oc]+=wall>waits?wall-waits:0;
            WHBLogPrintf("CORE LOAD window_ms=%llu work_ms=%llu,%llu,%llu work_pct=%llu,%llu,%llu owner_core=%u owner_wait_ms present=%llu video_join=%llu sound_spin=%llu",
                n(wall/1000),n(d[0]/1000),n(d[1]/1000),n(d[2]/1000),
                n(wall?d[0]*100/wall:0),n(wall?d[1]*100/wall:0),n(wall?d[2]*100/wall:0),oc,n(present/1000),n(jw/1000),n(sw/1000));
            if(pw[0]>last_pw[0])WHBLogPrintf("PRESENT WAIT frames=%llu gpu_busy=%llu gpu_wait_ms=%llu vsync_wait_ms=%llu flips=%llu flip_latency_avg_us=%llu late_flips=%llu",
                n(pw[0]-last_pw[0]),n(pw[3]-last_pw[3]),n((pw[1]-last_pw[1])/1000),n((pw[2]-last_pw[2])/1000),
                n(pw[4]-last_pw[4]),n(pw[4]>last_pw[4]?(pw[5]-last_pw[5])/(pw[4]-last_pw[4]):0),n(pw[6]-last_pw[6]));
        }
        for(int k=0;k<3;++k)last_work[k]=work[k];
#ifdef MERCURYGX2_VDP2_GPU
        {   /* 70: GPU time per pass (GPU clock), per measured frame */
            static uint64_t last_gp[15];uint64_t gp[15];mercury::vdp2_gpu_pass_stats(gp);
            const uint64_t f=gp[0]-last_gp[0],pf=pw[7]-last_pw[7];
            auto per=[&](int i){return f?(gp[i]-last_gp[i])/f:0;};
            if(f)WHBLogPrintf("GPU PASSES frames=%llu us_per_frame mask=%llu l0=%llu l1=%llu l2=%llu l3=%llu l4=%llu l5=%llu compose=%llu tv=%llu gamepad=%llu clears_done=%llu clears_skipped=%llu layers_plain=%llu,nofx=%llu,generic=%llu,kept=%llu",
                n(f),n(per(1)),n(per(2)),n(per(3)),n(per(4)),n(per(5)),n(per(6)),n(per(7)),n(per(8)),
                n(pf?(pw[8]-last_pw[8])/pf:0),n(pf?(pw[9]-last_pw[9])/pf:0),n(gp[9]-last_gp[9]),n(gp[10]-last_gp[10]),n(gp[11]-last_gp[11]),n(gp[12]-last_gp[12]),n(gp[13]-last_gp[13]),n(gp[14]-last_gp[14]));
            for(int k=0;k<15;++k)last_gp[k]=gp[k];
            static uint64_t last_di[2];uint64_t di[2];mercury::vdp2_gpu_deint_stats(di); /* 0.4.1 */
            if(di[0]!=last_di[0])WHBLogPrintf("VDP2 DEINT frames=%llu whole=%llu",n(di[0]-last_di[0]),n(di[1]-last_di[1]));
            last_di[0]=di[0];last_di[1]=di[1];
        }
#endif
        for(int k=0;k<10;++k)last_pw[k]=pw[k];
        last_join=join;last_sound=sound;last_at=now;
    }
#endif
#ifdef MERCURYGX2_SLAVE_CORE
    {uint64_t v[16]={};mgx_seta_slave_stats(v);
     WHBLogPrintf("SLAVE CORE posted=%llu kept=%llu cancelled=%llu owner_waits=%llu spec_compiles=%llu",n(v[0]),n(v[1]),n(v[2]),n(v[3]),n(v[4]));
     WHBLogPrintf("SLAVE CORE redo miss=%llu device=%llu code=%llu full=%llu irq=%llu cancel=%llu conflict=%llu changed=%llu event=%llu",
                  n(v[5]),n(v[6]),n(v[7]),n(v[8]),n(v[9]),n(v[10]),n(v[11]),n(v[12]),n(v[13]));}
#endif
#ifdef MERCURYGX2_DISC_AHEAD
    {uint64_t d[2]={};mgx_disc_ahead_stats(d);
     WHBLogPrintf("DISC AHEAD hits=%llu misses=%llu",n(d[0]),n(d[1]));}
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
    {uint64_t folds[2]={},cached[2]={},checks[2]={};mgx_seta_idle_stats(folds,cached,checks);
     WHBLogPrintf("IDLE LOOPS enabled=%u folds=%llu,%llu cached=%llu,%llu checks=%llu,%llu",unsigned(mgx_seta_idle_loops_enabled()),
         n(folds[0]),n(folds[1]),n(cached[0]),n(cached[1]),n(checks[0]),n(checks[1]));}
#endif
#ifdef MERCURYGX2_POLL_LOOPS
    {uint64_t folds[2]={};mgx_seta_poll_stats(folds);
     WHBLogPrintf("POLL LOOPS enabled=%u folds=%llu,%llu",unsigned(mgx_seta_poll_loops_enabled()),n(folds[0]),n(folds[1]));}
#ifdef MERCURYGX2_POLL_MEMO
    {uint64_t hits[2]={};mgx_seta_poll_memo_stats(hits);WHBLogPrintf("POLL MEMO hits=%llu,%llu",n(hits[0]),n(hits[1]));}
#endif
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
    {uint64_t folds[2]={},iterations[2]={};mgx_seta_delay_stats(folds,iterations);
     WHBLogPrintf("DELAY LOOPS enabled=%u folds=%llu,%llu iterations=%llu,%llu",unsigned(mgx_seta_delay_loops_enabled()),n(folds[0]),n(folds[1]),n(iterations[0]),n(iterations[1]));}
#endif
#ifdef MERCURYGX2_MATCH_TRACE
    match_input_progress();
#endif
#ifdef MERCURYGX2_LOG_BATCH
    mercury::storage_log_batch(false);
    // Durable every8 windows and whenever a report is forced (exit/menu/error).
    if(force || profile_windows%8==0)
#endif
    MGX_BOOT_CHECKPOINT("app.frame.window",static_cast<uint32_t>(w.last_frame));
    MGX_HEAP_CHECK("window",1); /* 0.5.1 (round 103): logged only when corrupted */
    previous_report_ticks=profile_clock()-start;
}
#endif
void log_stop(const mercury::BiosIntegration &bios) {
    /* 0.4.1: the error first, before the long reports */
    if(bios.error() && bios.error()[0])
        WHBLogPrintf("BIOS INTEGRATION error frames=%llu error=%s",static_cast<unsigned long long>(mercury_saturn_frames()),bios.error());
#ifdef MERCURYGX2_PC_SAMPLE
    mgx_pc_sampler_stop();mgx_pc_sampler_report([](const char *line){WHBLogPrintf("%s",line);},"stop");
#endif
#ifdef MERCURYGX2_MATCH_TRACE
    match_report();
#endif
#ifdef MERCURYGX2_INPUT37
    MgxInputStats input{};mercury_saturn_input_stats(&input);
    WHBLogPrintf("INPUT37 stop packet_reads=%u start_reads=%u direct_reads=%u",unsigned(input.packet_reads),unsigned(input.start_reads),unsigned(input.direct_reads));
#endif
#ifdef MERCURYGX2_ACCELERATED
    MgxJitStats jit{};MgxGpuStats gpu{};mgx_vdp_gpu_stats(&gpu);
#ifndef MERCURYGX2_SETA_CORE
    mgx_sh2_jit_stats(&jit);
#else
    MgxSetaStats seta{};mgx_seta_stats(&seta);
    jit.ready=seta.ready;jit.error=seta.error;jit.bytes=seta.published_bytes;jit.core=seta.core;
    WHBLogPrintf("SETA35 selected=%u ready=%u error=%u core=%u compiled=%u published_bytes=%u invalidated=%u faults=%u fault_pc=%08x fault_address=%08x slices=%llu,%llu cycles=%llu,%llu irq=%llu,%llu sleeps=%llu,%llu",
        mgx_seta_selected(),seta.ready,seta.error,seta.core,seta.compiled,seta.published_bytes,seta.invalidations,seta.faults,seta.fault_pc,seta.fault_address,
        (unsigned long long)seta.slices[0],(unsigned long long)seta.slices[1],(unsigned long long)seta.cycles[0],(unsigned long long)seta.cycles[1],
        (unsigned long long)seta.interrupts[0],(unsigned long long)seta.interrupts[1],(unsigned long long)seta.sleeps[0],(unsigned long long)seta.sleeps[1]);
#ifdef MERCURYGX2_SMPC38
    const MgxSmpcTiming timing=mercury_smpc_timing();
    WHBLogPrintf("SMPC38 requests=%u status=%u peripheral=%u max_wait_us=%u last_line=%u",
        unsigned(timing.requests),unsigned(timing.status_reports),unsigned(timing.peripheral_reports),
        unsigned(timing.max_wait_us),unsigned(timing.last_report_line));
#endif
#endif
    WHBLogPrintf("BIOS ACCEL stop jit_ready=%u jit_error=%u gpu_ready=%u gpu_error=%u",jit.ready,jit.error,gpu.ready,gpu.error);
#endif
    WHBLogPrintf("BIOS INTEGRATION stop frames=%llu swaps=%llu released=%u state=%u sha256=%s error=%s",
        static_cast<unsigned long long>(mercury_saturn_frames()),static_cast<unsigned long long>(mercury_saturn_swaps()),
        bios.released(),unsigned(bios.state()),bios.hash(),bios.error());
}
#if defined(MERCURYGX2_GUI) && (defined(MERCURYGX2_SAVE_PER_GAME) || defined(MERCURYGX2_BACKUP_CART))
/* 102: a game's save files are named after its list entry (the .cue, .chd,
 * .iso or .m3u name without the extension: every disc of a playlist shares
 * them), with the characters FAT does not take replaced. */
std::string save_base(const std::string &path) {
    const size_t slash=path.find_last_of('/'), dot=path.find_last_of('.');
    std::string name=path.substr(slash == std::string::npos ? 0 : slash + 1);
    if(dot != std::string::npos && (slash == std::string::npos || dot > slash)) name.resize(dot - (slash == std::string::npos ? 0 : slash + 1));
    for(auto &c : name) if(uint8_t(c) < 32 || std::strchr("\\/:*?\"<>|", c)) c='_';
    while(!name.empty() && (name.back() == ' ' || name.back() == '.')) name.pop_back();
    if(name.size() > 150) name.resize(150);
    return name.empty() ? std::string("game") : name;
}
#endif
}
int main() {
    WHBProcInit();
#ifdef MERCURYGX2_LOG_UDP_FALLBACK
    /* Physical test50: the MATCH dump took ~4.9 s even with SD writes batched.
     * Every log line was also sent over UDP. UDP is the fallback for when the
     * SD log cannot be opened; with the SD log working it stays off. */
#ifdef MERCURYGX2_GUI
    /* 71: settings first: the diagnostic log is a menu option (off by
       default); without it nothing is written and UDP stays off too. */
    static mercury::ui::Settings gui_settings;
    gui_settings.load(MERCURYGX2_BOOT_ROOT "/settings.cfg");
#ifdef MERCURYGX2_AUTOTEST
    gui_settings.log=true;
#endif
    mercury::storage_init(gui_settings.log);
    const bool udp=gui_settings.log && !mercury::storage_log_ready() && WHBLogUdpInit();
#else
    mercury::storage_init();
    const bool udp=!mercury::storage_log_ready() && WHBLogUdpInit();
#endif
#else
    const bool udp=WHBLogUdpInit();
    mercury::storage_init();
#endif
    WHBLogPrintf("MercuryGX2 %s build=%s profile=%s startup",MERCURYGX2_VERSION,MERCURYGX2_REVISION,MERCURYGX2_PROFILE);
#ifdef MERCURYGX2_GUI
    /* 71: game saves (Saturn internal backup RAM), read at each start and
       written when the game pauses, quits or the app exits. */
    mercury_saturn_set_backup_path(MERCURYGX2_BOOT_ROOT "/saves/backup.bin");
#endif
#if defined(MERCURYGX2_CELL_NAMES)
    WHBLogPrintf("MATCH TEST53 base=52 cell_names=1 sound_tempo_floor=350 sound_window_us=125000 sound_gain=1.2 sound_target=4096");
#endif
#if defined(MERCURYGX2_SOUND)
    WHBLogPrintf("MATCH TEST52 base=51 sound=AX_TIME_STRETCH cdda_reset=%u",
#ifdef MERCURYGX2_CDDA_RESET
        1u);
#else
        0u);
#endif
    WHBLogPrintf("MATCH TEST51 base=50 sound=AX cell_pages=%u udp_fallback=%u exit_join=BEFORE_MENU_AND_RELEASE_CALLBACK",
#ifdef MERCURYGX2_CELL_PAGES
        1u,
#else
        0u,
#endif
#ifdef MERCURYGX2_LOG_UDP_FALLBACK
        1u);
#else
        0u);
#endif
#endif
#if defined(MERCURYGX2_SETA_LINKS)
    WHBLogPrintf("MATCH TEST50 base=49 seta_links=1 quad_tables=%u",
#ifdef MERCURYGX2_QUAD_TABLES
        1u);
#else
        0u);
#endif
#endif
#if defined(MERCURYGX2_PRESENT_ASYNC)
    WHBLogPrintf("MATCH TEST49 base=48 exit_join=FOREGROUND_ONLY match_dump=%s",
#ifdef MERCURYGX2_LOG_BATCH
        "BATCHED");
#else
        "PER_LINE");
#endif
    WHBLogPrintf("MATCH TEST48 base=47 present_async=1 delay_slice=%u log_rotate=%u",
#ifdef MERCURYGX2_DELAY_SLICE
        1u,
#else
        0u,
#endif
#ifdef MERCURYGX2_LOG_ROTATE
        1u);
#else
        0u);
#endif
#endif
#if defined(MERCURYGX2_SCU_DMA_IDLE)
    WHBLogPrintf("MATCH TEST47 base=46 scu_dma_idle=1 seta_device_read=%u",
#ifdef MERCURYGX2_SETA_DEVICE_READ
        1u);
#else
        0u);
#endif
#endif
#if defined(MERCURYGX2_SETA_FASTPATH)
    WHBLogPrintf("MATCH TEST46 base=45 seta_fastpath=1");
#endif
#if defined(MERCURYGX2_VRAM_TRACK)
    WHBLogPrintf("MATCH TEST45 base=44 vram_track=1");
#endif
#if defined(MERCURYGX2_SPRITE_DIRECT)
    WHBLogPrintf("MATCH TEST44 base=43 sprite_direct=1");
#endif
#if defined(MERCURYGX2_DELAY_LOOPS)
    WHBLogPrintf("MATCH TEST43 base=42 delay_loops=1");
#endif
#if defined(MERCURYGX2_FRAME_SKIP)
    WHBLogPrintf("MATCH TEST42 base_input=38 fast_ram=1 vdp1_spans=1 tile_links=1 match_trace=1 frame_skip=1 cell_memo=%u log_batch=%u",
#ifdef MERCURYGX2_CELL_MEMO
        1u,
#else
        0u,
#endif
#ifdef MERCURYGX2_LOG_BATCH
        1u);
#else
        0u);
#endif
#elif defined(MERCURYGX2_TILE_LINKS)
    WHBLogPrintf("MATCH TEST41 base_input=38 fast_ram=1 vdp1_spans=1 tile_links=1 match_trace=1");
#elif defined(MERCURYGX2_VDP1_SPANS) && defined(MERCURYGX2_FAST_RAM)
    WHBLogPrintf("MATCH TEST40 base_input=38 fast_ram=1 vdp1_spans=1 match_trace=1");
#elif defined(MERCURYGX2_VDP1_LINES)
    WHBLogPrintf("MATCH TEST39 base_input=38 vdp1_lines=1 match_trace=1; inspect build profile for other options");
#endif
    MGX_BOOT_CHECKPOINT("app.startup",0);
#ifdef MERCURYGX2_DISC_BOOT
    WHBLogPrintf("SATURN DISC BOOT core=Yabause-7e38821 SH2="
#ifdef MERCURYGX2_GRAPHICS36
       "SELECTOR_SETA_OR_INTERPRETER"
#elif defined(MERCURYGX2_DISPATCHER)
       "RESIDENT_DISPATCHER"
#else
       "PARTIAL_BLOCK_JIT"
#endif
       " region=USER cart=USER drive=EMPTY_OR_BINARY_CUE audio_output=DISCARD HLE_BIOS=OFF quickload=OFF backups=VOLATILE");
#elif defined(MERCURYGX2_ACCELERATED)
    WHBLogPrintf("BIOS INTEGRATION core=Yabause-7e38821 SH2=PPC_OPCODE_JIT_WITH_FALLBACK VDP=GX2_ELIGIBLE_WITH_VIDSOFT_TITAN_FALLBACK region=JP video=NTSC cart=NONE drive=EMPTY audio_output=DISCARD HLE_BIOS=OFF quickload=OFF backups=VOLATILE");
#else
    WHBLogPrintf("BIOS INTEGRATION core=Yabause-7e38821 SH2=INTERPRETER M68K=MUSASHI VDP=VIDSOFT-TITAN region=JP video=NTSC cart=NONE drive=EMPTY audio_output=DISCARD HLE_BIOS=OFF quickload=OFF "
#ifdef MERCURYGX2_PARALLEL_VIDEO
        "video_workers=2 scheduler_threads=OFF "
#else
        "threads=OFF "
#endif
        "JIT=OFF backups=VOLATILE");
#endif
#if defined(MERCURYGX2_PARALLEL_VIDEO) && !defined(MERCURYGX2_ACCELERATED)
    WHBLogPrintf("BIOS VIDEO enabled=1 CPU_workers=2 main=1 sprite_fastpath=1 rotation=SERIAL core_scheduler_threads=OFF JIT=OFF");
#endif
#ifdef MERCURYGX2_PERF_ENABLED
    previous_report_ticks=0;profile_windows=0;
    const auto frequency=static_cast<uint64_t>(OSMillisecondsToTicks(1000));
    const bool profiling=mgx_perf_configure(profile_clock,frequency,16)!=0;
#ifdef MERCURYGX2_CPU_COST
    mgx_cpu_cost_configure(profile_clock);
    WHBLogPrintf("CPU EXPERIMENT protocol=1 passes=4 frames_per_pass=1800 checkpoint_stride=60 detailed_stride=16 input=NEUTRAL baseline=INTERPRETER_SAME_BUILD external_control=27 observer=ON renderer=UNCHANGED");
#endif
    WHBLogPrintf("BIOS PERF enabled=%u stride=16 report_frames=60 clock_hz=%llu exclusive=1 active_frame_excludes_ProcUI_background_and_periodic_reports=1",
        profiling,static_cast<unsigned long long>(frequency));
#endif
#ifdef MERCURYGX2_GPU_BATCHED
    WHBLogPrintf("BIOS BATCH VDP1=CPU VDP2=GX2_TILE_BANDS atlas_flush=OCCUPIED_ROWS clocks_unchanged=1");
#endif
#if defined(MERCURYGX2_AUTOTEST) && defined(MERCURYGX2_VDP2_GPU)
    /* vgforce= picks the VDP2 GPU configuration at its initialization, before
       the rest of autotest.txt is read. */
    if(FILE *f=std::fopen(MERCURYGX2_BOOT_ROOT "/autotest.txt","r")) {
        char line[600];
        while(std::fgets(line,sizeof(line),f))if(!std::strncmp(line,"vgforce=",8))mgx_vg_force=std::atoi(line+8);
        std::fclose(f);
    }
#endif
    if(!mercury::video_init()) {
        WHBLogPrintf("ERROR: GX2 initialization/allocation failed");
        SYSLaunchMenu();
        while(WHBProcIsRunning())OSSleepTicks(OSMillisecondsToTicks(20));
        mercury::storage_shutdown();
        if(udp)WHBLogUdpDeinit();
        WHBProcShutdown();return 1;
    }
    mercury::input_init();
#ifdef MERCURYGX2_GPU_PRESENT
    mercury::video_log_layout();
    unsigned last_width=0,last_height=0;
#endif
    mercury::BiosIntegration bios;
#ifdef MERCURYGX2_GUI
    /* 0.3.1: never destroyed (no static destructor after main: the network
       thread may still use it); menu.shutdown() joins that thread first */
    mercury::Menu &menu=*new mercury::Menu;
    mercury::ui::Paths gui_paths;
    gui_paths.sd_root="/vol/external01";gui_paths.app_root=MERCURYGX2_BOOT_ROOT;
    gui_paths.bios_dir=gui_paths.app_root+"/bios";gui_paths.covers_dir=gui_paths.app_root+"/covers";
    gui_paths.settings_file=gui_paths.app_root+"/settings.cfg";
#ifdef MERCURYGX2_USB_FAT
    {
        const char *usb[2];
        const int drives=mercury::storage_usb_mount(usb);
        if(drives>0)gui_paths.usb_root=usb[0];
        if(drives>1)gui_paths.usb2_root=usb[1];
        WHBLogPrintf("USB FAT mounted=%d status=%s",drives,mercury::storage_usb_status());
    }
#endif
    const bool gui=menu.init(gui_settings,gui_paths,"v" MERCURYGX2_VERSION);
    bool gui_paused=false,gui_touch_prev=false;
    static mercury::ui::Action gui_action;
#ifdef MERCURYGX2_DISC_M3U
    /* 102: discs of the running playlist game (empty: one image), the one
       inserted, and frames left before the chosen disc goes in (lid open) */
    static std::vector<std::string> gui_discs;
    static int gui_disc=0,disc_swap_frames=0,disc_swap_to=0;
#endif
    WHBLogPrintf("BOOT MENU gui=%u screen=%s region=%u frameskip=%u log=%u",unsigned(gui),gui_settings.screen?"GAMEPAD":"TV",
        gui_settings.region,gui_settings.frameskip,unsigned(gui_settings.log));
#endif
#ifdef MERCURYGX2_CPU_COST
    mercury::CpuBenchmark benchmark;
#endif
#ifdef MERCURYGX2_DISC_BOOT
    static mercury::BootSelection selection;
#ifdef MERCURYGX2_GUI
    if(!gui) /* the menu has its own game list */
#endif
    selection.scan(MERCURYGX2_BOOT_ROOT);
#ifdef MERCURYGX2_AUTOTEST
    autotest_load();
#endif
    uint16_t previous_pad=0;
#ifdef MERCURYGX2_BOOT_CHECKPOINTS
#if defined(MERCURYGX2_NATIVE_EXEC) || defined(MERCURYGX2_SETA_CORE)
    bool trace_enabled=true; // Native execution candidate; X retains interpreter control.
#elif defined(MERCURYGX2_CPU_RECOVERY)
    bool trace_enabled=false; // Recover the physically faster CPU20 interpreter.
#elif defined(MERCURYGX2_DISPATCHER) || (defined(MERCURYGX2_TRACE_SPANS) && !defined(MERCURYGX2_VDP2_PRIORITY))
    bool trace_enabled=true;
#else
    bool trace_enabled=false; // Recovery default; X opts into isolated trace JIT.
#endif
#endif
#endif
#ifdef MERCURYGX2_GPU_PIPELINE
    bool pipeline_enabled=true;
#endif
    bool exit_requested=false,error_logged=false;
    uint64_t presents=0;
    uint16_t last_tvmd=0;
#ifdef MERCURYGX2_FRAME_SKIP
    unsigned skip_run=0;
    int64_t skip_debt=0; // system ticks the emulation is behind real time
#endif
#ifdef MERCURYGX2_LOG_WORKER
    mercury::watch_info=watch_info_line;
#endif
#ifdef MERCURYGX2_CORE_LOAD
    mgx_core_load_start();
    WHBLogPrintf("BOOT CORE LOAD meter=THREAD_TIME (busy time per core of the app threads)");
#endif
    while(WHBProcIsRunning()) {
#ifdef MERCURYGX2_LOG_WORKER
        mercury::watch_running=!exit_requested && ProcUIInForeground() && bios.state()==mercury::IntegrationState::Running;
        mercury::watch_beat(uint32_t(mercury_saturn_frames()),1); /* 1: loop top (input, menu, present) */
#endif
        if(exit_requested || !ProcUIInForeground()) {
#ifdef MERCURYGX2_PRESENT_ASYNC
            // WHBProcIsRunning ran libwhb's release callback (GX2DrawDone) on this thread.
            if(!ProcUIInForeground())mercury::video_foreground_released();
#endif
            OSSleepTicks(OSMillisecondsToTicks(20));
#ifdef MERCURYGX2_FRAME_SKIP
            skip_debt=0;skip_run=0;
#endif
            continue;
        }
#ifdef MERCURYGX2_FRAME_SKIP
        const auto loop_start=OSGetSystemTime();
#endif
#ifdef MERCURYGX2_PERF_ENABLED
#ifdef MERCURYGX2_GUI
        /* 73: no profile/match frame while the pause screen runs: the Saturn
           frame number does not advance there, and each repeat restarted the
           recorded input session (physical 72 logs kept 1 frame per game) */
        if(bios.state()==mercury::IntegrationState::Running && !gui_paused)mgx_perf_frame_begin(mercury_saturn_frames()+1);
#else
        if(bios.state()==mercury::IntegrationState::Running)mgx_perf_frame_begin(mercury_saturn_frames()+1);
#endif
        MGX_PROFILE_BEGIN(MGX_PERF_INPUT);
#endif
#if defined(MERCURYGX2_GUI) && defined(MERCURYGX2_AUTOTEST)
        auto input=mercury::input_poll();
        static unsigned gui_loop=0;++gui_loop;
        if(autotest.menu)
            for(unsigned k=0;k<autotest.menu_key_count;++k)
                if(autotest.menu_keys[k][0]==gui_loop) {input.gamepad_hold|=autotest.menu_keys[k][1];input.gamepad_trigger|=autotest.menu_keys[k][1];}
        if(autotest.menu && autotest.menu_done && gui_loop==autotest.menu_done) {
            WHBLogPrintf("AUTOTEST done menu_loop=%u",gui_loop);
            if(FILE *d=std::fopen(MERCURYGX2_BOOT_ROOT "/autotest.done","w")) {std::fprintf(d,"done menu %u\n",gui_loop);std::fclose(d);}
        }
#else
        const auto input=mercury::input_poll();
#endif
        MGX_PROFILE_END(MGX_PERF_INPUT);
#ifdef MERCURYGX2_GUI
        /* 71: the menu runs while no game runs and while a game is paused */
        bool gui_boot=false;
        if(gui
#ifdef MERCURYGX2_AUTOTEST
           && (!autotest.active || autotest.menu)
#endif
        ) {
            using namespace mercury::ui;
            const auto st=bios.state();
            const uint32_t held=mercury::Menu::buttons(input,true),trig=mercury::Menu::buttons(input,false);
            mercury::pad_map_set(gui_settings.pad_map); /* 0.4.1: the Controls screen's mapping */
            if(st==mercury::IntegrationState::Running && !gui_paused) {
                /* 72: - (unused by the Saturn pad) or a touch, on either screen,
                   opens the pause; L3 + R3 too */
                const uint32_t sticks=B_L3|B_R3;
                const bool tap=gui_settings.touch && input.touch && !gui_touch_prev; /* 0.3.0: Touch screen setting */
                if((trig&B_MINUS) || ((held&sticks)==sticks && (trig&sticks)) || tap) {
                    gui_paused=true;
#ifdef MERCURYGX2_SOUND
                    mgx_sound_worker_wait(); /* 0.4.1: no sound job runs while the voices stop */
#endif
                    mgx_sound_pause(1);
#ifdef MERCURYGX2_DISC_M3U
                    menu.app().enter_pause(gui_action.name,int(gui_discs.size()),gui_disc);
#else
                    menu.app().enter_pause(gui_action.name);
#endif
                    const int saved=mercury_saturn_flush_backup();
                    WHBLogPrintf("MENU pause frame=%llu backup_saved=%d",static_cast<unsigned long long>(mercury_saturn_frames()),saved);
                    MGX_HEAP_CHECK("pause",0); /* 0.5.1 (round 103) */
#ifdef MERCURYGX2_PC_SAMPLE
                    mgx_pc_sampler_report([](const char *line){WHBLogPrintf("%s",line);},"pause");
#endif
#ifdef MERCURYGX2_SCSP_TRACE
                    mgx_scsp_trace_dump([](const char *line){WHBLogPrintf("%s",line);});
#endif
#ifdef MERCURYGX2_PAUSE_DUMP
                    { /* 81: picture data of this pause (last 4 kept): logs/pause-N-*.bin */
                        static unsigned pause_dumps=0;
                        const std::string prefix=gui_paths.app_root+"/logs/pause-"+std::to_string(pause_dumps++%4);
                        const int vg=mgx_vg_dump_last(prefix.c_str()),v1=mercury_saturn_dump_vdp1((prefix+"-vdp1.bin").c_str());
                        const int wr=mercury_saturn_dump_wram((prefix+"-wram.bin").c_str()); /* 0.4.1 */
                        WHBLogPrintf("MENU pause dump=%s vg=%d vdp1=%d wram=%d frame=%llu",prefix.c_str(),vg,v1,wr,static_cast<unsigned long long>(mercury_saturn_frames()));
                    }
#endif
                }
            }
            gui_touch_prev=input.touch;
            if(st==mercury::IntegrationState::Error) {
                if(!error_logged) {log_stop(bios);error_logged=true;}
                menu.app().show_error(mercury::ui::text(mercury::ui::Lang::En).stopped,bios.error());
                bios.reset();error_logged=false;
            }
            if(gui_paused || bios.state()==mercury::IntegrationState::Idle) {
#ifdef MERCURYGX2_PERF_ENABLED
                if(st==mercury::IntegrationState::Running)mgx_perf_frame_abort();
#endif
                const Action a=menu.frame(input);
                switch(a.type) {
                case ActionType::Boot:
                    gui_action=a;gui_boot=true;gui_paused=false;
#ifdef MERCURYGX2_DISC_M3U
                    gui_discs.clear();gui_disc=0;disc_swap_frames=0;
                    if(is_playlist(a.disc)) {
                        gui_discs=read_playlist(a.disc);
                        WHBLogPrintf("DISC PLAYLIST %s discs=%u",a.disc.c_str(),unsigned(gui_discs.size()));
                        for(size_t k=0;k<gui_discs.size();++k)WHBLogPrintf("DISC PLAYLIST disc=%u %s",unsigned(k+1),gui_discs[k].c_str());
                    }
#endif
                    mercury::video_set_fps_overlay(gui_settings.show_fps);
                    menu.cancel_downloads(); /* 72: no cover downloads during a game */
                    WHBLogPrintf("MENU boot game=%s region=%u",a.disc.c_str(),a.region);
                    {   /* 0.4.1: button mapping (Saturn=Wii U) */
                        std::string m;
                        for(unsigned k=0;k<saturn_button_count;++k)
                            m+=std::string(k?" ":"")+saturn_buttons[k].name+"="+pad_source_key(gui_settings.pad_map[k]);
                        WHBLogPrintf("PAD MAP %s",m.c_str());
                    }
                    break;
                case ActionType::Exit:
                    bios.stop();log_stop(bios);
                    WHBLogPrintf("Exit requested from the menu: requesting system menu");
#ifdef MERCURYGX2_PRESENT_ASYNC
                    mercury::video_set_present_async(false);
#endif
                    exit_requested=true;SYSLaunchMenu();
                    break;
                case ActionType::InstallUpdate: {
                    /* 0.3.0: replace the .wuhb and start it again (Aroma loader) */
                    std::string why;
                    if(menu.install_update(why)) {
                        bios.stop();log_stop(bios);
#ifdef MERCURYGX2_PRESENT_ASYNC
                        mercury::video_set_present_async(false);
#endif
                        exit_requested=true;menu.relaunch();
                    } else {
                        WHBLogPrintf("UPDATE install failed: %s",why.c_str());
                        menu.app().show_error(menu.app().texts().s_update,why);
                    }
                    break;
                }
                case ActionType::Resume:
                    gui_paused=false;mgx_sound_pause(0);
                    WHBLogPrintf("MENU resume");
                    break;
#ifdef MERCURYGX2_DISC_M3U
                case ActionType::ChangeDisc:
                    /* 102: open the lid now, resume, insert the disc 1.5 s
                       later (the game sees the tray open, then a new disc) */
                    if(a.disc_index>=0 && size_t(a.disc_index)<gui_discs.size() && !disc_swap_frames) {
                        mercury_saturn_tray_open();
                        disc_swap_to=a.disc_index;disc_swap_frames=90;
                        WHBLogPrintf("DISC CHANGE open frame=%llu to=%d %s",static_cast<unsigned long long>(mercury_saturn_frames()),
                            disc_swap_to+1,gui_discs[size_t(disc_swap_to)].c_str());
                    }
                    gui_paused=false;mgx_sound_pause(0);
                    WHBLogPrintf("MENU resume");
                    break;
#endif
                case ActionType::QuitGame:
                    WHBLogPrintf("MENU quit backup_saved=%d",mercury_saturn_flush_backup());
                    profile_report(true);bios.reset();error_logged=false;gui_paused=false;mgx_sound_pause(0);
#ifdef MERCURYGX2_MATCH_TRACE
                    match_report();
#endif
                    menu.app().back_to_list();
                    WHBLogPrintf("MENU quit game: back to the list");
                    break;
                case ActionType::ScreenChanged:
                    mercury::video_set_game_screen(gui_settings.screen);mercury::video_set_aspect(gui_settings.aspect);mgx_sound_route(int(gui_settings.screen));
                    break;
                case ActionType::FrameskipChanged:
                    frameskip_limit=gui_settings.frameskip;
                    break;
                default: break;
                }
#ifdef MERCURYGX2_AUTOTEST
                for(unsigned k=0;k<autotest.menu_shot_count;++k)if(autotest.menu && autotest.menu_shots[k]==gui_loop) {
                    char path[700];mkdir(MERCURYGX2_BOOT_ROOT "/shots",0777);
                    std::snprintf(path,sizeof(path),"%s/shots/t%u.ppm",MERCURYGX2_BOOT_ROOT,gui_loop);
                    mercury::gpu_presenter_ui_capture(path);
                    std::snprintf(path,sizeof(path),"%s/shots/m%u.ready",MERCURYGX2_BOOT_ROOT,gui_loop);
                    if(FILE *m=std::fopen(path,"w")) {
                        std::fclose(m);
                        for(unsigned t=0;t<1200;++t) {
                            menu.frame(mercury::Input{});OSSleepTicks(OSMillisecondsToTicks(16));
                            FILE *mm=std::fopen(path,"r");if(!mm)break;std::fclose(mm);
                        }
                    }
                    WHBLogPrintf("AUTOTEST menu shot loop=%u",gui_loop);
                }
#endif
                if(!gui_boot) {++presents;continue;}
            }
        }
#endif
#ifdef MERCURYGX2_MATCH_TRACE
        const uint32_t raw[]={input.gamepad_hold,input.gamepad_trigger,input.pro_hold[0],input.pro_trigger[0]};
        mgx_match_input(mercury::pad_buttons(input),raw);
#endif
#ifdef MERCURYGX2_GUI
        if(input.exit_requested && !gui) {
#else
        if(input.exit_requested) {
#endif
#ifdef MERCURYGX2_CPU_COST
            if(benchmark.active) { WHBLogPrintf("CPU EXPERIMENT aborted pass=%u reason=PLUS",benchmark.pass+1);benchmark.abort(); }
#endif
#ifdef MERCURYGX2_DISC_BOOT
            selection.cancel();
#endif
#ifdef MERCURYGX2_PERF_ENABLED
            mgx_perf_frame_abort();profile_report(true);
#endif
            bios.stop();log_stop(bios);
            WHBLogPrintf("Exit requested via PLUS: requesting system menu");
#ifdef MERCURYGX2_PRESENT_ASYNC
            // Join the last frame while the GPU is certainly ours: the release
            // then starts from the same state as the synchronous builds (<=46).
            mercury::video_set_present_async(false);
#endif
            exit_requested=true;SYSLaunchMenu();continue;
        }
#ifdef MERCURYGX2_DISC_BOOT
        const auto pad=mercury::pad_buttons(input);
        const auto pressed=static_cast<uint16_t>(pad&~previous_pad);previous_pad=pad;
        bool returned_to_menu=false;
        constexpr uint16_t menu_chord=(1u<<6)|(1u<<9)|(1u<<12); // MINUS + ZR + ZL
#ifdef MERCURYGX2_GUI
        if(!gui && (pad&menu_chord)==menu_chord && (pressed&menu_chord)) {
#else
        if((pad&menu_chord)==menu_chord && (pressed&menu_chord)) {
#endif
#ifdef MERCURYGX2_CPU_COST
            if(benchmark.active) { WHBLogPrintf("CPU EXPERIMENT aborted pass=%u reason=MENU",benchmark.pass+1);benchmark.abort(); }
#endif
            const auto return_start=OSGetSystemTime();
            mgx_perf_frame_abort();profile_report(true);bios.reset();error_logged=false;returned_to_menu=true;
            const auto reset_done=OSGetSystemTime();
#ifdef MERCURYGX2_MATCH_TRACE
            match_report();
#endif
            WHBLogPrintf("SATURN DISC return to selection; released=%u reset_us=%llu total_us=%llu",bios.released(),
                static_cast<unsigned long long>(OSTicksToMicroseconds(reset_done-return_start)),
                static_cast<unsigned long long>(OSTicksToMicroseconds(OSGetSystemTime()-return_start)));
        }
        if(bios.state()==mercury::IntegrationState::Error && (pressed&(1u<<8))) {
            bios.reset();error_logged=false;returned_to_menu=true;
        }
        if(bios.state()==mercury::IntegrationState::Idle
#ifdef MERCURYGX2_CPU_COST
           && !benchmark.active
#endif
        ) {
#ifdef MERCURYGX2_BOOT_CHECKPOINTS
#ifndef MERCURYGX2_CPU_COST
            if(pressed&(1u<<10))trace_enabled=!trace_enabled; // X: safe interpreter
#endif
#endif
#ifdef MERCURYGX2_GPU_PIPELINE
#ifndef MERCURYGX2_CPU_COST
            if(!returned_to_menu && (pressed&(1u<<8)))pipeline_enabled=!pipeline_enabled;
#endif
#endif
            if(pressed&(1u<<11))selection.scan(MERCURYGX2_BOOT_ROOT);
#ifdef MERCURYGX2_FRAME_SKIP
            if(pressed&(1u<<4))frameskip_limit=(frameskip_limit+2)%3; // R: 0 -> 2 -> 1 -> 0
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
#ifdef MERCURYGX2_VDP1_DIRTY
            if(pressed&(1u<<5))vdp1_parallel=!vdp1_parallel; // L
#else
            if(pressed&(1u<<5))delay_loops_enabled=!delay_loops_enabled; // L
#endif
#endif
#ifdef MERCURYGX2_PRESENT_ASYNC
            if((pressed&(1u<<9)) && !(pad&((1u<<6)|(1u<<12))))present_async_enabled=!present_async_enabled; // ZR alone
#ifdef MERCURYGX2_SOUND
            if((pressed&(1u<<12)) && !(pad&((1u<<6)|(1u<<9))))sound_mode=(sound_mode+1)%3; // ZL alone: ON -> SATURN RATE -> OFF
#ifdef MERCURYGX2_SH2_BOOST
            if((pressed&(1u<<6)) && !(pad&((1u<<9)|(1u<<12))))sh2_boost_pct=sh2_boost_pct>=175?100:sh2_boost_pct+25; // MINUS alone
#endif
#endif
#endif
            selection.tick();selection.move(pressed);
        }
#ifdef MERCURYGX2_CPU_COST
        if(input.action_pressed && !benchmark.active && bios.state()==mercury::IntegrationState::Idle && !selection.scanning() && !returned_to_menu)benchmark.start();
        const bool boot_requested=benchmark.pending;
#else
#ifdef MERCURYGX2_AUTOTEST
        const bool boot_requested=
#ifdef MERCURYGX2_GUI
            (gui?gui_boot:input.action_pressed)
#else
            input.action_pressed
#endif
            || (autotest.active && !autotest.menu && !autotest.started);
#else
#ifdef MERCURYGX2_GUI
        const bool boot_requested=gui?gui_boot:input.action_pressed;
#else
        const bool boot_requested=input.action_pressed;
#endif
#endif
#endif
        if(boot_requested && bios.state()==mercury::IntegrationState::Idle && !selection.scanning() && !returned_to_menu) {
#ifdef MERCURYGX2_AUTOTEST
            if(autotest.active && !autotest.started) {
                autotest.started=true;
                if(autotest.menu)WHBLogPrintf("AUTOTEST started from the menu");
#ifdef MERCURYGX2_FRAME_SKIP
                frameskip_limit=autotest.frameskip;
#endif
#ifdef MERCURYGX2_PRESENT_ASYNC
                if(autotest.async>=0)present_async_enabled=autotest.async!=0;
#endif
#ifdef MERCURYGX2_BOOT_CHECKPOINTS
                if(autotest.interp)trace_enabled=false; // Cemu runs generated code interpreted
#endif
#ifdef MERCURYGX2_GPU_PIPELINE
                if(autotest.pipeline>=0)pipeline_enabled=autotest.pipeline!=0;
#endif
            }
#endif
#ifdef MERCURYGX2_CPU_COST
            trace_enabled=benchmark.regions();pipeline_enabled=true;
            previous_report_ticks=0;profile_windows=0;last_tvmd=0;
            if(!mgx_cpu_cost_enable(benchmark.detail())) { benchmark.abort();continue; }
            WHBLogPrintf("CPU EXPERIMENT begin pass=%u label=%s regions=%u detail=%u frames=1800 cold_reset=1",
                benchmark.pass+1,benchmark.label(),unsigned(trace_enabled),unsigned(benchmark.detail()));
            for(unsigned i=0;i<5;++i) {
                const uint64_t ticks=mgx_cpu_cost_calibrate(256);
                WHBLogPrintf("CPU CALIBRATION pass=%u repeat=%u pairs=256 ticks=%llu us=%llu subtraction=NONE",
                    benchmark.pass+1,i,static_cast<unsigned long long>(ticks),static_cast<unsigned long long>(mgx_perf_us(ticks)));
            }
            benchmark.pending=false;
#endif
#ifdef MERCURYGX2_BOOT_CHECKPOINTS
#ifdef MERCURYGX2_SETA_CORE
            if(!mgx_seta_select(trace_enabled))continue;
#ifdef MERCURYGX2_DELAY_LOOPS
            if(!mgx_seta_delay_loops(delay_loops_enabled))continue;
            WHBLogPrintf("BOOT DELAY LOOPS fold=%u idiom=DT_BF scope=SETA_PPC",unsigned(delay_loops_enabled));
#endif
            WHBLogPrintf("BOOT CPU policy=SETA35 backend=%s cache_model=%s dispatcher33=OFF renderer=RESIDENT26",trace_enabled?"SETA_PPC":"INTERPRETER",trace_enabled?"UNCACHED_COMPATIBILITY":"ACCURATE");
#ifdef MERCURYGX2_SETA_LDC_IRQ
            WHBLogPrintf("BOOT COMPAT seta_ldc_irq=%u cs2_word_data=%u cache_purge4=%u",unsigned(mgx_seta_ldc_irq_enabled()),
#ifdef MERCURYGX2_CS2_WORD_DATA
                1u,
#else
                0u,
#endif
#ifdef MERCURYGX2_CACHE_PURGE4
                1u);
#else
                0u);
#endif
#endif
#ifdef MERCURYGX2_VDP1_ASYNC
#ifdef MERCURYGX2_VDP1_DIRTY
            mercury_saturn_set_vdp1_parallel(vdp1_parallel);
            WHBLogPrintf("BOOT VIDEO vdp1=%s vdp2_rows=%s snapshot=DIRTY_PAGES",vdp1_parallel?"ASYNC_WORKER":"SAME_CORE",
#if defined(MERCURYGX2_VDP2_GPU)
                mercury::vdp2_gpu_active()?"GPU_SHADERS (layers+compose on the GPU)":"CPU (GPU path off, see VDP2 GPU MODE)"
#elif defined(MERCURYGX2_VIDEO_PIPE)
                vdp1_parallel?"ASYNC_2_WORKERS compose=PIPELINED_1_FRAME gpu_plan=OFF":"SAME_CORE"
#elif defined(MERCURYGX2_VDP2_ASYNC)
                vdp1_parallel?"ASYNC_2_WORKERS":"SAME_CORE"
#else
                "SAME_CORE"
#endif
            );
#else
            WHBLogPrintf("BOOT VIDEO vdp1=ASYNC_WORKER");
#endif
#endif
#ifdef MERCURYGX2_SH2_BOOST
            mercury_saturn_set_sh2_boost(sh2_boost_pct);
            WHBLogPrintf("BOOT COMPAT sh2_master_clock=%u%%",sh2_boost_pct);
#endif
#ifdef MERCURYGX2_SETA_CYCLES
            WHBLogPrintf("BOOT COMPAT seta_cycles=1 trapa=8 tas=4 mac=3");
#endif
#ifdef MERCURYGX2_SOUND_CORE
            WHBLogPrintf("BOOT COMPAT sound_core=%u (SCSP + 68000 per scanline on a free core)",unsigned(mercury_sound_core));
#endif
#ifdef MERCURYGX2_VDP1_EXACT
            WHBLogPrintf("BOOT COMPAT vdp1_exact=1 (Saturn edge/texel stepping for scaled/distorted sprites and polygons)");
#endif
#ifdef MERCURYGX2_SETA_CODE_MAP
            WHBLogPrintf("BOOT COMPAT seta_code_map=1 (32-byte compiled-source map, bitmap invalidation scan)");
#endif
#ifdef MERCURYGX2_SETA_DCACHE
            WHBLogPrintf("BOOT COMPAT seta_dcache=1 (SH-2 data cache model with the Seta core, cache-through/refill timing)");
#endif
#ifdef MERCURYGX2_SLAVE_CORE
            {int checked=0;const int ok=mgx_seta_xcore(&checked);
             WHBLogPrintf("XCORE codegen_exec_other_core=%s",checked?(ok?"PASS":"FAIL"):"NOT_RUN");
             WHBLogPrintf("BOOT COMPAT slave_core=%u (speculative slave SH-2 on a free core, kept only if equal to the in-order slice)",unsigned(mgx_seta_slave_core_active()));}
#endif
#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
            WHBLogPrintf("BOOT COMPAT scu_dsp_dma_now=1 (SCU DSP DMA moves data at the instruction, T0 busy for the transfer time: Mednafen)");
#endif
#ifdef MERCURYGX2_CD_SEEK
            WHBLogPrintf("BOOT COMPAT cd_seek=1 (CD play seeks before the first sector, Mednafen drive timing)");
#endif
#ifdef MERCURYGX2_DISC_AHEAD
            WHBLogPrintf("BOOT COMPAT disc_ahead=1 (disc image read ahead on a free core)");
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
            WHBLogPrintf("BOOT COMPAT idle_loops=%u (write-free wait loops of both SH-2s folded at slice start)",unsigned(mgx_seta_idle_loops_enabled()));
#endif
#ifdef MERCURYGX2_POLL_LOOPS
            WHBLogPrintf("BOOT COMPAT poll_loops=%u scsp_eghold=%u scu_dsp_idle=%u cart_auto=%u",unsigned(mgx_seta_poll_loops_enabled()),
#ifdef MERCURYGX2_SCSP_EGHOLD
                1u,
#else
                0u,
#endif
#ifdef MERCURYGX2_SCU_DSP_IDLE
                1u,
#else
                0u,
#endif
#ifdef MERCURYGX2_CART_AUTO
                1u);
#else
                0u);
#endif
#endif
#else
            if(!mgx_sh2_trace_set_enabled(trace_enabled))continue;
#endif
#ifdef MERCURYGX2_GPU_PIPELINE
            if(!mgx_vdp_gpu_set_pipeline(pipeline_enabled))continue;
            WHBLogPrintf("BOOT PIPELINE enabled=%u",unsigned(pipeline_enabled));
#endif
#ifdef MERCURYGX2_VDP2_PRIORITY
            if(!mgx_comp_set_enabled(1))continue;
            WHBLogPrintf("BOOT MODE trace_jit=%u compositor=PRIORITY",unsigned(trace_enabled));
#ifdef MERCURYGX2_CPU_RECOVERY
            WHBLogPrintf("BOOT CPU policy="
#if defined(MERCURYGX2_CPU_COST)
                "CPU_COST31"
#elif defined(MERCURYGX2_EVENT_EXEC)
                "EVENT_EXEC33"
#elif defined(MERCURYGX2_NATIVE_EXEC)
                "NATIVE_EXEC32"
#elif defined(MERCURYGX2_STRUCTURAL_SH2)
                "STRUCTURAL_SH2_30"
#elif defined(MERCURYGX2_SOURCE_CACHE)
                "SOURCE_CACHE29"
#elif defined(MERCURYGX2_SH2_FUSION)
                "SH2_FUSION28"
#else
                "RECOVERY27"
#endif
                " backend=%s experimental=%u renderer=RESIDENT26",
                trace_enabled?"PPC_DISPATCHER":"INTERPRETER",unsigned(trace_enabled));
#endif
#elif defined(MERCURYGX2_TRACE_SPANS)
            if(!mgx_comp_set_enabled(trace_enabled))continue;
            WHBLogPrintf("BOOT MODE trace_jit=%u compositor=%s",unsigned(trace_enabled),trace_enabled?"LINEAR":"OFF");
#else
            WHBLogPrintf("BOOT MODE trace_jit=%u compositor=OFF",unsigned(trace_enabled));
#endif
#endif
#ifdef MERCURYGX2_FRAME_SKIP
            WHBLogPrintf("BOOT FRAMESKIP limit=%u policy=REAL_TIME_DEBT emulation=EVERY_FRAME",frameskip_limit);
#endif
#ifdef MERCURYGX2_PRESENT_ASYNC
            mercury::video_set_present_async(present_async_enabled);
#ifdef MERCURYGX2_DISC_BOOT
#ifdef MERCURYGX2_GUI
            if(gui) {
                frameskip_limit=gui_settings.frameskip;
                mercury::video_set_game_screen(gui_settings.screen);mercury::video_set_aspect(gui_settings.aspect);mgx_sound_route(int(gui_settings.screen));mgx_sound_pause(0);
            } else
#endif
            mercury::video_set_game_screen(selection.screen());
            WHBLogPrintf("BOOT SCREEN game_image=%s",selection.screen()?"GAMEPAD":"TV");
#endif
            WHBLogPrintf("BOOT PRESENT gpu_wait=%s",present_async_enabled?"OVERLAPPED":"AFTER_EACH_FRAME");
#ifdef MERCURYGX2_SOUND
            mercury_saturn_set_sound(sound_mode);
            WHBLogPrintf("BOOT SOUND mode=%s",sound_mode==0?"OFF":sound_mode==1?"AX_TIME_STRETCH":"AX_SATURN_RATE");
#endif
#endif
            unsigned ram_mib=selection.ram(),boot_region=selection.region();
            const char *boot_disc=selection.disc(),*boot_bios=selection.bios();
#ifdef MERCURYGX2_GUI
            if(gui_boot) {
                ram_mib=mercury::BootSelection::RamAuto;boot_region=gui_action.region;
                boot_disc=gui_action.disc.c_str();boot_bios=gui_action.bios.c_str();
#ifdef MERCURYGX2_DISC_M3U
                if(!gui_discs.empty())boot_disc=gui_discs[0].c_str(); /* 102: playlist: disc 1 */
#endif
#if defined(MERCURYGX2_SAVE_PER_GAME) || defined(MERCURYGX2_BACKUP_CART)
                {   /* 102: the game's own save files (saves/<name>.bkr internal, .bcr cartridge) */
                    static std::string bkr,bcr;
                    const std::string base=std::string(MERCURYGX2_BOOT_ROOT "/saves/")+save_base(gui_action.disc);
                    bkr=base+".bkr";bcr=base+".bcr";
#ifdef MERCURYGX2_SAVE_PER_GAME
                    const int seeded=mercury_saturn_seed_backup(bkr.c_str(),MERCURYGX2_BOOT_ROOT "/saves/backup.bin");
                    mercury_saturn_set_backup_path(bkr.c_str());
                    WHBLogPrintf("SAVE internal=%s seeded_from_shared=%d",bkr.c_str(),seeded);
#endif
#ifdef MERCURYGX2_BACKUP_CART
                    mercury_saturn_set_cart_backup_path(bcr.c_str());
                    WHBLogPrintf("SAVE cartridge=%s (used when the game needs no RAM cartridge)",bcr.c_str());
#endif
                }
#endif
            }
#if defined(MERCURYGX2_SAVE_PER_GAME) || defined(MERCURYGX2_BACKUP_CART)
            else {
                mercury_saturn_set_backup_path(MERCURYGX2_BOOT_ROOT "/saves/backup.bin"); /* other boots: shared file, no cartridge */
#ifdef MERCURYGX2_BACKUP_CART
                mercury_saturn_set_cart_backup_path(nullptr);
#endif
            }
#endif
#endif
#ifdef MERCURYGX2_AUTOTEST
            static char autotest_bios[600];
            if(autotest.started && !autotest.menu) {
                boot_disc=autotest.disc;boot_region=autotest.region;
                ram_mib=autotest.ram_auto?mercury::BootSelection::RamAuto:autotest.ram;
                std::snprintf(autotest_bios,sizeof(autotest_bios),"%s/bios/saturn_bios_%s.bin",MERCURYGX2_BOOT_ROOT,boot_region==1?"J":boot_region==4?"U":"E");
                boot_bios=autotest_bios;
            }
#endif
#ifdef MERCURYGX2_CART_AUTO
            {
                char product[11]={},peripherals[17]={};
                const int found=boot_disc && mgx_disc_ip_fields(boot_disc,product,peripherals);
                if(ram_mib==mercury::BootSelection::RamAuto) {
                    int known=0;
                    ram_mib=found?mgx_cart_auto_mib(product,&known):0;
                    WHBLogPrintf("CART AUTO product=%s listed=%u RAM_MiB=%u",found?product:"UNKNOWN",unsigned(known),ram_mib);
                }
                /* 0.4.1: games that need the SH-2 cache model */
                const int cache=found && mgx_cache_auto(product);
                mercury_saturn_set_sh2_cache(cache);
                if(cache)WHBLogPrintf("CACHE AUTO product=%s sh2_cache=1",product);
                /* 0.4.1: games that list the 3D Control Pad get it in analog mode */
                const int analog=found && mgx_pad_analog_auto(peripherals);
                mercury_saturn_set_pad_analog(analog);
                WHBLogPrintf("PAD AUTO product=%s peripherals=%s pad=%s",found?product:"UNKNOWN",peripherals[0]?peripherals:"-",analog?"3D_ANALOG":"STANDARD");
            }
#endif
            WHBLogPrintf("SATURN DISC boot bios=%s region=%u RAM_MiB=%u image=%s quickload=OFF",boot_bios,boot_region,ram_mib,boot_disc?boot_disc:"EMPTY");
            MGX_BOOT_CHECKPOINT("app.boot.selected",0);
            bios.start(boot_bios,boot_region,ram_mib,boot_disc);
#ifdef MERCURYGX2_PC_SAMPLE
            if(mercury::storage_log_ready())mgx_pc_sampler_start(250); /* this thread's core: the emulation core */
#endif
        }
#else
        if(input.action_pressed && bios.state()==mercury::IntegrationState::Idle) {
            WHBLogPrintf("BIOS INTEGRATION A: bounded external BIOS load start");
            bios.start(MERCURYGX2_BIOS_PATH);
        }
#endif
        if(bios.state()==mercury::IntegrationState::Initializing) {
            WHBLogPrintf("BIOS INTEGRATION verified bytes=%lu sha256=%s initializing core",
                static_cast<unsigned long>(bios.loaded()),bios.hash());
            MGX_BOOT_CHECKPOINT("app.bios.verified",static_cast<uint32_t>(bios.loaded()));
        }
#ifdef MERCURYGX2_INPUT37
        static unsigned input_reports=0;
        static bool last_start=false;
        const bool start_down=(mercury::pad_buttons(input)&(1u<<6))!=0;
        const bool input_report=bios.state()==mercury::IntegrationState::Running &&
            input_reports<64 && (start_down!=last_start ||
                (start_down && mercury_saturn_frames()%60==0));
        last_start=start_down;
#endif
#ifdef MERCURYGX2_FRAME_SKIP
        // Decided from wall-clock debt only; the emulated machine never sees it.
        bool skip_video=false;
        if(bios.state()==mercury::IntegrationState::Running) {
            const int64_t period=static_cast<int64_t>(OSMillisecondsToTicks(static_cast<int64_t>(mercury_saturn_frame_us()))/1000);
            skip_video=frameskip_limit && skip_run<frameskip_limit && skip_debt>period/2 && mercury_saturn_frames()>=3;
            mercury_saturn_video_skip(skip_video);
        } else {skip_debt=0;skip_run=0;}
#endif
        const auto start=OSGetSystemTime();
#ifdef MERCURYGX2_LOG_WORKER
        mercury::watch_beat(uint32_t(mercury_saturn_frames()),2); /* 2: emulating a frame */
#endif
        {   /* 0.4.1: the 3D Control Pad's thumb stick and triggers (games
               that list it in their IP.BIN; otherwise ignored by the core) */
            uint32_t axes=mercury::pad_axes(input,mercury::pad_buttons(input));
#ifdef MERCURYGX2_MATCH_TRACE
            if(mercury_saturn_pad_analog())mgx_match_axes(axes);
#endif
#ifdef MERCURYGX2_CPU_COST
            if(benchmark.active)axes=MGX_AXES_CENTRE;
#endif
#ifdef MERCURYGX2_AUTOTEST
            if(autotest.started && !autotest.finished && !autotest.menu && !autotest_input.empty())axes=autotest_axis(mercury_saturn_frames()+1);
#endif
            mercury_saturn_set_axes(axes);
        }
#if defined(MERCURYGX2_GUI) && defined(MERCURYGX2_DISC_M3U)
        /* 102: the chosen disc goes in after the lid was open 90 frames */
        if(disc_swap_frames>0 && bios.state()==mercury::IntegrationState::Running && !gui_paused && --disc_swap_frames==0) {
#ifdef MERCURYGX2_SOUND
            mgx_sound_worker_wait();
#endif
            const int rc=mercury_saturn_change_disc(gui_discs[size_t(disc_swap_to)].c_str());
            if(!rc)gui_disc=disc_swap_to;
            WHBLogPrintf("DISC CHANGE insert frame=%llu disc=%d rc=%d %s",static_cast<unsigned long long>(mercury_saturn_frames()),
                disc_swap_to+1,rc,rc?mgx_disc_error():"");
        }
#endif
#ifdef MERCURYGX2_CPU_COST
        bios.tick(benchmark.active?0:mercury::pad_buttons(input));
#else
#ifdef MERCURYGX2_AUTOTEST
        bios.tick(autotest.started && !autotest.finished && !autotest.menu?autotest_buttons(mercury_saturn_frames()+1):mercury::pad_buttons(input));
#else
        bios.tick(mercury::pad_buttons(input));
#endif
#endif
#ifdef MERCURYGX2_LOG_WORKER
        mercury::watch_beat(uint32_t(mercury_saturn_frames()),3); /* 3: after the frame (video, present) */
#endif
#ifdef MERCURYGX2_SOUND
        /* 0.4.1: AX output watchdog (sound_ax.h), with no sound job running */
        if(bios.state()==mercury::IntegrationState::Running && !gui_paused) {
            mgx_sound_worker_wait();
            unsigned play=0;int running=0;
            const int level=mgx_sound_watch(&play,&running);
            if(level)WHBLogPrintf("SOUND STALL frame=%llu level=%d play=%u running=%d",
                static_cast<unsigned long long>(mercury_saturn_frames()),level,play,running);
        }
#endif
        const auto elapsed=OSGetSystemTime()-start;
#if defined(MERCURYGX2_FRAME_SKIP) && defined(MERCURYGX2_MATCH_TRACE)
        if(bios.state()==mercury::IntegrationState::Running && !mercury_saturn_image_drawn())mgx_match_mark(MGX_MATCH_SKIPPED);
#endif
#ifdef MERCURYGX2_INPUT37
        if(input_report) {
            MGX_PROFILE_BEGIN(MGX_PERF_LOG);
            MgxInputStats st{};mercury_saturn_input_stats(&st);++input_reports;
            WHBLogPrintf("INPUT37 frame=%llu vpad_hold=%08x vpad_trigger=%08x pro_hold=%08x pro_trigger=%08x mapped=%04x packet=%04x oreg=%04x packet_reads=%u start_reads=%u direct_reads=%u",
                (unsigned long long)mercury_saturn_frames(),unsigned(input.gamepad_hold),unsigned(input.gamepad_trigger),
                unsigned(input.pro_hold[0]),unsigned(input.pro_trigger[0]),unsigned(mercury::pad_buttons(input)),
                unsigned(st.packet),unsigned(st.oreg_packet),unsigned(st.packet_reads),unsigned(st.start_reads),unsigned(st.direct_reads));
            MGX_PROFILE_END(MGX_PERF_LOG);
        }
#endif
        if(bios.state()==mercury::IntegrationState::Running) {
            const auto frame=mercury_saturn_frames();
            const auto tvmd=mercury_saturn_tvmd();
            if(frame<=1 || frame%60==0 || tvmd!=last_tvmd) {
                MGX_PROFILE_BEGIN(MGX_PERF_LOG);
#ifdef MERCURYGX2_LOG_BATCH
                mercury::storage_log_batch(frame>1 && tvmd==last_tvmd);
#endif
                WHBLogPrintf("BIOS INTEGRATION frame=%llu swaps=%llu pc=%08lX TVMD=%04X core_us=%llu",
                    static_cast<unsigned long long>(frame),static_cast<unsigned long long>(mercury_saturn_swaps()),
                    static_cast<unsigned long>(mercury_saturn_pc()),unsigned(tvmd),
                    static_cast<unsigned long long>(OSTicksToMicroseconds(elapsed)));
#ifdef MERCURYGX2_LOG_BATCH
                mercury::storage_log_batch(false);
#endif
                MGX_PROFILE_END(MGX_PERF_LOG);
            }
            last_tvmd=tvmd;
            unsigned w=0,h=0;
#ifdef MERCURYGX2_RENDERER26
            const auto *rgba=mercury_saturn_present_pixels(&w,&h);
#else
            const auto *rgba=mercury_saturn_pixels(&w,&h);
#endif
            char status[100];
#ifdef MERCURYGX2_GPU_PRESENT
            if(w!=last_width || h!=last_height) {
                MGX_PROFILE_BEGIN(MGX_PERF_LOG);
                WHBLogPrintf("BIOS GX2 source=%ux%u packed_RGBA=1 frame=%llu",w,h,static_cast<unsigned long long>(frame));
                MGX_PROFILE_END(MGX_PERF_LOG);
                last_width=w;last_height=h;
            }
#ifdef MERCURYGX2_DISC_BOOT
#ifdef MERCURYGX2_COMPOSITOR_GUARD
            MgxComposeStats current_compose{};mgx_comp_stats(&current_compose);
            std::snprintf(status,sizeof(status),current_compose.guard_disabled?
                "FRAME %llu  CPU VIDEO  PLUS: EXIT  ZL+ZR+MINUS: MENU":
                "FRAME %llu  ZL+ZR+MINUS: MENU  PLUS: EXIT",
#else
            std::snprintf(status,sizeof(status),"FRAME %llu  ZL+ZR+MINUS: MENU  PLUS: EXIT",
#endif
#elif defined(MERCURYGX2_BLOCK_JIT)
            std::snprintf(status,sizeof(status),"BLOCKS BIOS FRAME %llu  PLUS EXIT  MINUS START",
#elif defined(MERCURYGX2_TILE_CACHE)
            std::snprintf(status,sizeof(status),"TILES BIOS FRAME %llu  PLUS EXIT  MINUS START",
#elif defined(MERCURYGX2_GPU_BATCHED)
            std::snprintf(status,sizeof(status),"BATCH BIOS FRAME %llu  PLUS EXIT  MINUS START",
#elif defined(MERCURYGX2_ACCELERATED)
            std::snprintf(status,sizeof(status),"ACCEL BIOS FRAME %llu  PLUS EXIT  MINUS START",
#elif defined(MERCURYGX2_PARALLEL_VIDEO)
            std::snprintf(status,sizeof(status),"SMP BIOS FRAME %llu  PLUS EXIT  MINUS START",
#else
            std::snprintf(status,sizeof(status),"GX2 BIOS FRAME %llu  PLUS EXIT  MINUS START",
#endif
#elif defined(MERCURYGX2_PERF_ENABLED)
            std::snprintf(status,sizeof(status),"PERF BIOS FRAME %llu  PLUS EXIT  MINUS START",
#else
            std::snprintf(status,sizeof(status),"BIOS FRAME %llu  PLUS EXIT  MINUS START  A B X Y",
#endif
                static_cast<unsigned long long>(frame));
#ifdef MERCURYGX2_CPU_COST
            if(benchmark.active)std::snprintf(status,sizeof(status),"CPU TEST %u/4 - FRAME %llu/1800 - PLUS: STOP",benchmark.pass+1,static_cast<unsigned long long>(frame));
#endif
#ifdef MERCURYGX2_INPUT37
#ifdef MERCURYGX2_VDP2_GPU
            /* VDP2 on the GPU or back on the CPU renderer (self-test/image checks) */
            std::snprintf(status,sizeof(status),"FRAME %llu  VDP2:%s  MINUS: START%s  PLUS: EXIT  ZL+ZR+MINUS: MENU",
                static_cast<unsigned long long>(frame),mercury::vdp2_gpu_active()?"GPU":"CPU",start_down?" [ON]":"");
#else
            std::snprintf(status,sizeof(status),"FRAME %llu  MINUS: START%s  PLUS: EXIT  ZL+ZR+MINUS: MENU",
                static_cast<unsigned long long>(frame),start_down?" [ON]":"");
#endif
#endif
            if(frame<=3)MGX_BOOT_CHECKPOINT("app.present.before",static_cast<uint32_t>(frame));
#ifdef MERCURYGX2_FRAME_SKIP
            // The image this call completed was started (and decided) one call earlier.
            const bool image_drawn=mercury_saturn_image_drawn()!=0;
            if(rgba && image_drawn)mercury::video_draw_frame(rgba,w,h,status);
#ifdef MERCURYGX2_AUTOTEST
            if(autotest.started && !autotest.finished) {
                const unsigned f=unsigned(frame);
#ifdef MERCURYGX2_LOG_WORKER
                { /* 0.5.1 (round 104): the game runs on while the log writer is stuck */
                    static OSTime hang_at=0;
                    if(autotest.hang_ms && f==autotest.hang_frame && !hang_at) {
                        hang_at=OSGetSystemTime();mercury::storage_test_hang(autotest.hang_ms);
                        WHBLogPrintf("AUTOTEST sd_hang frame=%u ms=%u",f,autotest.hang_ms);
                    }
                    if(hang_at && f%30==0) {
                        const unsigned long long e=static_cast<unsigned long long>(OSTicksToMilliseconds(OSGetSystemTime()-hang_at));
                        if(e<autotest.hang_ms+5000ull)WHBLogPrintf("AUTOTEST hang frame=%u elapsed_ms=%llu",f,e);
                    }
                }
#endif
                for(unsigned k=0;k<autotest.shot_count;++k)if(autotest.shots[k]==f) {
                    char path[700];mkdir(MERCURYGX2_BOOT_ROOT "/shots",0777);
                    bool ok=false;
                    if(autotest.f12) {
                        /* Cemu bench: the GPU image is not readable from RAM. Raise a
                         * marker, keep presenting this frame until the driver has taken
                         * Cemu's own screenshot (F12) and removed the marker (<= 20 s). */
                        std::snprintf(path,sizeof(path),"%s/shots/%u.ready",MERCURYGX2_BOOT_ROOT,f);
                        if(FILE *m=std::fopen(path,"w")) {std::fclose(m);ok=true;}
                        for(unsigned t=0;ok && t<1200;++t) {
                            if(rgba)mercury::video_draw_frame(rgba,w,h,status);
                            OSSleepTicks(OSMillisecondsToTicks(16));
                            FILE *m=std::fopen(path,"r");if(!m)break;std::fclose(m);
                        }
                    } else {
                        std::snprintf(path,sizeof(path),"%s/shots/%u.ppm",MERCURYGX2_BOOT_ROOT,f);
                        ok=rgba && image_drawn && mercury::video_capture(path);
                    }
                    WHBLogPrintf("AUTOTEST shot frame=%u ok=%u drawn=%u",f,unsigned(ok),unsigned(image_drawn));
                }
                if(f>=autotest.frames) {
                    autotest.finished=true;profile_report(true);
                    WHBLogPrintf("AUTOTEST done frames=%u",f);
#ifdef MERCURYGX2_PC_SAMPLE
                    mgx_pc_sampler_report([](const char *line){WHBLogPrintf("%s",line);},"autotest");
#endif
                    if(autotest.stop) { /* the Quit path: backup flush, core stop (no menu in this build) */
                        WHBLogPrintf("AUTOTEST stop backup_saved=%d",mercury_saturn_flush_backup());
                        if(autotest.stall_ms) { /* a watched step that lasts stall_ms */
                            MGX_STOP_WATCH(1);MGX_BOOT_CHECKPOINT("autotest.stall",autotest.stall_ms);
                            OSSleepTicks(OSMillisecondsToTicks(autotest.stall_ms));MGX_STOP_WATCH(0);
                        }
                        bios.reset();
                        WHBLogPrintf("AUTOTEST stopped");
                        if(autotest.crash) {WHBLogPrintf("AUTOTEST crash");volatile uintptr_t bad=4;*reinterpret_cast<volatile uint32_t *>(bad)=0x4D475832u;}
                    }
                    if(FILE *d=std::fopen(MERCURYGX2_BOOT_ROOT "/autotest.done","w")) {std::fprintf(d,"done %u\n",f);std::fclose(d);}
                    if(autotest.stop)continue; /* nothing of the stopped core is drawn */
                    if(autotest.exit_running) {WHBLogPrintf("AUTOTEST exit with the game running");exit_requested=true;SYSLaunchMenu();continue;}
                }
            }
#endif
#else
            if(rgba)mercury::video_draw_frame(rgba,w,h,status);
#endif
            if(frame<=3)MGX_BOOT_CHECKPOINT("app.present.after",static_cast<uint32_t>(frame));
#ifdef MERCURYGX2_GPU_PRESENT
            if(rgba && !mercury::video_frame_ok()) {
                mgx_perf_frame_abort();profile_report(true);
                WHBLogPrintf("ERROR: native GX2 frame rejected; requesting menu");
#ifdef MERCURYGX2_PRESENT_ASYNC
                mercury::video_set_present_async(false);
#endif
                bios.stop();log_stop(bios);exit_requested=true;SYSLaunchMenu();continue;
            }
#endif
#ifdef MERCURYGX2_PERF_ENABLED
            mgx_perf_frame_end(static_cast<uint64_t>(elapsed));
            profile_report(false);
#ifdef MERCURYGX2_FRAME_SKIP
            {
                const int64_t period=static_cast<int64_t>(OSMillisecondsToTicks(static_cast<int64_t>(mercury_saturn_frame_us()))/1000);
                skip_debt+=static_cast<int64_t>(OSGetSystemTime()-loop_start)-period;
                if(skip_debt<-period)skip_debt=-period;   // never bank more than one early frame
                if(skip_debt>4*period)skip_debt=4*period; // nor try to recover an unbounded delay
                if(skip_video) {++skip_run;++frameskip_total;} else skip_run=0;
                (void)image_drawn;
            }
#endif
#ifdef MERCURYGX2_CPU_COST
            if(benchmark.active && frame && frame%mercury::CpuBenchmark::interval==0) {
                const auto hash=mercury_saturn_checkpoint();
                const bool equal=benchmark.checkpoint(static_cast<unsigned>(frame),hash);
                WHBLogPrintf("CPU CHECKPOINT pass=%u frame=%llu hash=%016llx match=%u outside_frame_timing=1",
                    benchmark.pass+1,static_cast<unsigned long long>(frame),static_cast<unsigned long long>(hash),unsigned(equal));
                if(!equal) {
                    WHBLogPrintf("CPU EXPERIMENT aborted pass=%u reason=CHECKPOINT_MISMATCH",benchmark.pass+1);
                    bios.reset();
                } else if(frame==mercury::CpuBenchmark::frames) {
                    WHBLogPrintf("CPU EXPERIMENT end pass=%u frames=1800 checkpoints=30 mismatches=%u",benchmark.pass+1,benchmark.mismatches);
                    bios.reset();log_stop(bios);benchmark.next();
                    if(benchmark.complete)WHBLogPrintf("CPU EXPERIMENT complete passes=4 result=MEASUREMENT_READY speedup=UNASSESSED");
                }
            }
#endif
#endif
        } else {
#ifdef MERCURYGX2_PERF_ENABLED
            mgx_perf_frame_abort();
#endif
            if(bios.state()==mercury::IntegrationState::Error && !error_logged) {
#ifdef MERCURYGX2_CPU_COST
                if(benchmark.active) { WHBLogPrintf("CPU EXPERIMENT aborted pass=%u reason=CORE_ERROR",benchmark.pass+1);benchmark.abort(); }
#endif
                log_stop(bios);error_logged=true;
            }
            char progress[80];
            std::snprintf(progress,sizeof(progress),"BIOS BYTES %lu / 524288",static_cast<unsigned long>(bios.loaded()));
#ifdef MERCURYGX2_DISC_BOOT
            char disc_line[128],region_line[128],ram_line[128],screen_line[128];
#ifdef MERCURYGX2_SH2_BOOST
            char boost_line[64];std::snprintf(boost_line,sizeof(boost_line),"MINUS: MASTER SH-2 CLOCK - %u%%%s",sh2_boost_pct,sh2_boost_pct==100?"":" (TEST)");
#endif
            selection.lines(disc_line,region_line,ram_line,screen_line);
            // Test54: after a core error only B is accepted; say so on top.
            char control_line[128];
            if(bios.state()==mercury::IntegrationState::Error)
                std::snprintf(control_line,sizeof(control_line),"GAME STOPPED: %.56s - B: BACK",bios.error());
            else std::snprintf(control_line,sizeof(control_line),"UP/DOWN: OPTION   LEFT/RIGHT: CHANGE   A: BOOT");
            const char *lines[]={
#ifdef MERCURYGX2_RENDER_CACHE
#if defined(MERCURYGX2_SETA_CORE)
#if defined(MERCURYGX2_VG_ASYNC)
                "MERCURYGX2 - MATCH TEST 70",
#elif defined(MERCURYGX2_LOG_WORKER)
                "MERCURYGX2 - MATCH TEST 68",
#elif defined(MERCURYGX2_SLAVE_CORE)
                "MERCURYGX2 - MATCH TEST 67",
#elif defined(MERCURYGX2_SETA_CODE_MAP) || defined(MERCURYGX2_CD_SEEK) || defined(MERCURYGX2_DISC_AHEAD)
                "MERCURYGX2 - MATCH TEST 66",
#elif defined(MERCURYGX2_SOUND_CORE) || defined(MERCURYGX2_VDP1_EXACT)
                "MERCURYGX2 - MATCH TEST 65",
#elif defined(MERCURYGX2_IDLE_LOOPS)
                "MERCURYGX2 - MATCH TEST 64",
#elif defined(MERCURYGX2_VDP2_GPU)
                "MERCURYGX2 - MATCH TEST 62",
#elif defined(MERCURYGX2_SETA_STORE_RUNS)
                "MERCURYGX2 - MATCH TEST 60",
#elif defined(MERCURYGX2_VIDEO_PIPE)
                "MERCURYGX2 - MATCH TEST 59",
#elif defined(MERCURYGX2_VDP2_ASYNC)
                "MERCURYGX2 - MATCH TEST 58",
#elif defined(MERCURYGX2_VDP1_DIRTY)
                "MERCURYGX2 - MATCH TEST 58",
#elif defined(MERCURYGX2_VDP1_ASYNC)
                "MERCURYGX2 - MATCH TEST 57",
#elif defined(MERCURYGX2_POLL_LOOPS)
                "MERCURYGX2 - MATCH TEST 56",
#elif defined(MERCURYGX2_SETA_CYCLES)
                "MERCURYGX2 - MATCH TEST 55",
#elif defined(MERCURYGX2_SETA_LDC_IRQ)
                "MERCURYGX2 - MATCH TEST 54",
#elif defined(MERCURYGX2_CELL_NAMES)
                "MERCURYGX2 - MATCH TEST 53",
#elif defined(MERCURYGX2_SOUND)
                "MERCURYGX2 - MATCH TEST 52",
#elif defined(MERCURYGX2_SETA_LINKS)
                "MERCURYGX2 - MATCH TEST 50",
#elif defined(MERCURYGX2_PRESENT_ASYNC)
                "MERCURYGX2 - MATCH TEST 49",
#elif defined(MERCURYGX2_SCU_DMA_IDLE)
                "MERCURYGX2 - MATCH TEST 47",
#elif defined(MERCURYGX2_SETA_FASTPATH)
                "MERCURYGX2 - MATCH TEST 46",
#elif defined(MERCURYGX2_VRAM_TRACK)
                "MERCURYGX2 - MATCH TEST 45",
#elif defined(MERCURYGX2_SPRITE_DIRECT)
                "MERCURYGX2 - MATCH TEST 44",
#elif defined(MERCURYGX2_DELAY_LOOPS)
                "MERCURYGX2 - MATCH TEST 43",
#elif defined(MERCURYGX2_FRAME_SKIP)
                "MERCURYGX2 - MATCH TEST 42",
#elif defined(MERCURYGX2_TILE_LINKS)
                "MERCURYGX2 - MATCH TEST 41",
#elif defined(MERCURYGX2_VDP1_SPANS) && defined(MERCURYGX2_FAST_RAM)
                "MERCURYGX2 - MATCH TEST 40",
#elif defined(MERCURYGX2_VDP1_LINES)
                "MERCURYGX2 - MATCH TEST 39",
#elif defined(MERCURYGX2_SMPC38)
                "MERCURYGX2 - INPUT FIX 38",
#elif defined(MERCURYGX2_INPUT37)
                "MERCURYGX2 - INPUT 37",
#elif defined(MERCURYGX2_GRAPHICS36)
                "MERCURYGX2 - GRAPHICS 36",
#else
                "MERCURYGX2 - SETA SATURN 35",
#endif
#elif defined(MERCURYGX2_CPU_COST)
                "MERCURYGX2 - CPU COMPARISON 31",
#elif defined(MERCURYGX2_EVENT_EXEC)
                "MERCURYGX2 - EVENT PPC32 33",
#elif defined(MERCURYGX2_NATIVE_EXEC)
                "MERCURYGX2 - NATIVE PPC32 32",
#elif defined(MERCURYGX2_STRUCTURAL_SH2)
                "MERCURYGX2 - SH2 REGIONS 30",
#elif defined(MERCURYGX2_SOURCE_CACHE)
                "MERCURYGX2 - SOURCE CACHE 29",
#elif defined(MERCURYGX2_SH2_FUSION)
                "MERCURYGX2 - SH2 FUSION 28",
#elif defined(MERCURYGX2_CPU_RECOVERY)
                "MERCURYGX2 - CPU RECOVERY 27",
#elif defined(MERCURYGX2_RENDERER26)
                "MERCURYGX2 - RENDERER RESIDENT 26",
#elif defined(MERCURYGX2_MEMORY_DISPATCH)
                "MERCURYGX2 - MEMORY BLOCKS 25",
#elif defined(MERCURYGX2_LOOP_DISPATCH)
                "MERCURYGX2 - NATIVE LOOPS 24",
#elif defined(MERCURYGX2_COMPACT_DISPATCH)
                "MERCURYGX2 - NATIVE BLOCKS 23",
#else
                "MERCURYGX2 - CPU + LAYER CACHE 22",
#endif
#elif defined(MERCURYGX2_DISPATCHER)
                "MERCURYGX2 - DISPATCH + GX2 21",
#elif defined(MERCURYGX2_VDP2_BANDS)
                "MERCURYGX2 - VDP BANDS 20",
#elif defined(MERCURYGX2_COMPOSITOR_GUARD)
                "MERCURYGX2 - VIDEO RECOVERY 19",
#elif defined(MERCURYGX2_DISPLAY_FIX)
                "MERCURYGX2 - DISPLAY FIX 18",
#elif defined(MERCURYGX2_VDP2_PRIORITY)
                "MERCURYGX2 - RENDERER 20261025",
#elif defined(MERCURYGX2_TRACE_SPANS)
                "MERCURYGX2 - REWORK 20261025",
#elif defined(MERCURYGX2_BOOT_CHECKPOINTS)
                "MERCURYGX2 - PERFORMANCE FIX 20261025",
#elif defined(MERCURYGX2_TRACE_JIT)
                "MERCURYGX2 - PERFORMANCE 20261025",
#else
                "MERCURYGX2 - DISC BOOT 20261025",
#endif
                control_line,
#ifdef MERCURYGX2_BOOT_CHECKPOINTS
#ifdef MERCURYGX2_SETA_CORE
                trace_enabled?"X: CPU - SETA PPC":"X: CPU - INTERPRETER",
#ifdef MERCURYGX2_GPU_PIPELINE
                // B toggles this since build 21; the Seta menu never showed it.
                pipeline_enabled?"B: VIDEO - CACHED":"B: VIDEO - COMPATIBILITY",
#else
                "EXPERIMENTAL - UNCACHED CPU MODEL",
#endif
#elif defined(MERCURYGX2_DISPATCHER)
#if defined(MERCURYGX2_CPU_COST)
                "A: AUTOMATIC CPU TEST - 4 PASSES",
#elif defined(MERCURYGX2_EVENT_EXEC)
                trace_enabled?"X: CPU - EVENT PPC32":"X: CPU - INTERPRETER",
#elif defined(MERCURYGX2_NATIVE_EXEC)
                trace_enabled?"X: CPU - NATIVE PPC32":"X: CPU - INTERPRETER",
#elif defined(MERCURYGX2_STRUCTURAL_SH2)
                trace_enabled?"X: CPU - SH2 REGIONS TEST":"X: CPU - INTERPRETER",
#elif defined(MERCURYGX2_SH2_FUSION)
                trace_enabled?"X: CPU - SH2 FUSION TEST":"X: CPU - INTERPRETER",
#else
                trace_enabled?"X: CPU - RECOMPILER":"X: CPU - INTERPRETER",
#endif
#ifdef MERCURYGX2_CPU_COST
                "VIDEO CACHED - NEUTRAL INPUT DURING TEST",
#else
                pipeline_enabled?"B: VIDEO - CACHED":"B: VIDEO - COMPATIBILITY",
#endif
#elif defined(MERCURYGX2_VDP2_PRIORITY)
                trace_enabled?"X: CPU - TRACE EXPERIMENTAL":"X: CPU - INTERPRETER / GX2 PRIORITY",
#elif defined(MERCURYGX2_TRACE_SPANS)
                trace_enabled?"X: MODE - CURRENT: OPTIMIZED":"X: MODE - CURRENT: SAFE",
#else
                trace_enabled?"X: CHANGE CPU MODE - CURRENT: FAST":"X: CHANGE CPU MODE - CURRENT: SAFE",
#endif
#endif
#ifdef MERCURYGX2_FRAME_SKIP
                frameskip_limit==2?"R: FRAMESKIP - AUTO, UP TO 2":frameskip_limit==1?"R: FRAMESKIP - AUTO, UP TO 1":"R: FRAMESKIP - OFF",
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
#ifdef MERCURYGX2_VDP1_DIRTY
#ifdef MERCURYGX2_VDP2_ASYNC
                vdp1_parallel?"L: VIDEO - PARALLEL CORES":"L: VIDEO - SAME CORE",
#else
                vdp1_parallel?"L: VDP1 - PARALLEL CORE":"L: VDP1 - SAME CORE",
#endif
#else
                delay_loops_enabled?"L: CPU DELAY LOOPS - FAST":"L: CPU DELAY LOOPS - STEP BY STEP",
#endif
#endif
#ifdef MERCURYGX2_PRESENT_ASYNC
                present_async_enabled?"ZR: GPU WAIT - OVERLAPPED":"ZR: GPU WAIT - AFTER EACH FRAME",
#endif
#ifdef MERCURYGX2_SOUND
                sound_mode==0?"ZL: SOUND - OFF":sound_mode==1?"ZL: SOUND - ON":"ZL: SOUND - ON, NO STRETCH (GAPS)",
#endif
#ifdef MERCURYGX2_SH2_BOOST
                boost_line,
#endif
                disc_line,region_line,ram_line,screen_line,selection.scan_status(),
                "CUE + BINARY TRACKS IN MERCURYGX2/GAMES",
                "Y: RESCAN   B (AFTER ERROR): RETURN   PLUS: EXIT",
                "ZL+ZR+MINUS: RETURN TO THIS SCREEN",
#ifndef MERCURYGX2_SH2_BOOST
                "SAVES ARE TEMPORARY - NO SOUND OUTPUT YET",
#endif
#ifdef MERCURYGX2_CPU_COST
                benchmark.complete?"TEST COMPLETE - SEND DIAGNOSTIC.LOG":benchmark.failed?"TEST STOPPED - SEND DIAGNOSTIC.LOG":"AUTOMATIC BOOTS - GAME INPUT DISABLED",
#endif
                progress,bios.error()[0]?bios.error():bios.state()==mercury::IntegrationState::Idle?"READY":"LOADING..."};
#else
            const char *lines[]={
#ifdef MERCURYGX2_BLOCK_JIT
                "MERCURYGX2 - BIOS BLOCKS 20261025",
#elif defined(MERCURYGX2_TILE_CACHE)
                "MERCURYGX2 - BIOS TILES 20261025",
#elif defined(MERCURYGX2_GPU_BATCHED)
                "MERCURYGX2 - BIOS BATCH 20261025",
#elif defined(MERCURYGX2_ACCELERATED)
                "MERCURYGX2 - BIOS ACCEL 20261025",
#elif defined(MERCURYGX2_PARALLEL_VIDEO)
                "MERCURYGX2 - BIOS SMP 20261024",
#elif defined(MERCURYGX2_GPU_PRESENT)
                "MERCURYGX2 - BIOS GX2 20261024",
#elif defined(MERCURYGX2_PERF_ENABLED)
                "MERCURYGX2 - BIOS PROFILE 20261024",
#else
                "MERCURYGX2 - BIOS INTEGRATION 20261024",
#endif
                "A: BOOT SATURN BIOS    PLUS: EXIT", "HOME: SYSTEM MENU / RETURN OR CLOSE",
                "EXTERNAL BIOS: MERCURYGX2/BIOS/SATURN_BIOS.BIN", "JAPAN / NTSC / EMPTY DRIVE / VOLATILE SAVES",
                "FIRST SOFTWARE BOOT CAN TAKE A FEW MINUTES", "FRAME COUNTER SHOWS BOOT PROGRESS - NO AUDIO OUTPUT",
                progress,bios.error()[0]?bios.error():bios.state()==mercury::IntegrationState::Idle?"READY - PRESS A":"LOADING / INITIALIZING",
                "GAMEPAD OR PRO 1: DPAD AND A B X Y", "ZR: C  ZL: Z  L R: SHOULDERS  MINUS: START",
                mercury::storage_log_ready()?"SD DIAGNOSTIC LOG ENABLED":"SD LOG UNAVAILABLE"};
#endif
#ifdef MERCURYGX2_GUI
            if(gui) menu.frame(input); /* "Starting..." while the BIOS and disc load */
            else
#endif
            mercury::video_draw(lines,sizeof(lines)/sizeof(lines[0]));
        }
        ++presents;
    }
#ifdef MERCURYGX2_PERF_ENABLED
    mgx_perf_frame_abort();profile_report(true);
#endif
#ifdef MERCURYGX2_DISC_BOOT
    selection.cancel();
#endif
#ifdef MERCURYGX2_CPU_COST
    if(benchmark.active) { WHBLogPrintf("CPU EXPERIMENT aborted pass=%u reason=PROCUI",benchmark.pass+1);benchmark.abort(); }
#endif
    // PRESENT_ASYNC: a release is its own ProcUI status, so the loop body above
    // already saw it and called video_foreground_released (which also clears the
    // core's pending mark before bios.stop). Exiting while in the foreground keeps
    // the ordinary joins, which are safe there.
    /* 78: every ProcUI exit comes after a release: the GPU is no longer
       ours. A game still running (HOME -> Close) is stopped here, after
       libwhb's ProcUIShutdown: its GPU layer must not wait on GX2 again. */
    WHBLogPrintf("Shutdown stage=core begin running=%u",unsigned(bios.state()==mercury::IntegrationState::Running));
#ifdef MERCURYGX2_ACCELERATED
    mgx_vdp_gpu_foreground_lost();
#endif
    bios.stop();log_stop(bios);
    WHBLogPrintf("Shutdown stage=core done");
#ifdef MERCURYGX2_USB_FAT
    mercury::storage_usb_unmount(); /* the disc image is closed: nothing reads the drive now */
    WHBLogPrintf("Shutdown stage=usb done");
#endif
#ifdef MERCURYGX2_GUI
    WHBLogPrintf("Shutdown stage=network begin");menu.shutdown();WHBLogPrintf("Shutdown stage=network done");
#endif
    WHBLogPrintf("ProcUI exit completed; shutdown presents=%llu",static_cast<unsigned long long>(presents));
#ifdef MERCURYGX2_PRESENT_ASYNC
    WHBLogPrintf("Shutdown present: release_callback_joins=%u",mercury::video_release_joins());
#endif
    WHBLogPrintf("Shutdown stage=input begin");mercury::input_shutdown();
    WHBLogPrintf("Shutdown stage=input done; video begin");mercury::video_shutdown();
    WHBLogPrintf("Shutdown stage=video done; proc begin");WHBProcShutdown();
    WHBLogPrintf("Shutdown stage=proc done; closing diagnostics and returning");
#ifdef MERCURYGX2_CORE_LOAD
    mgx_core_load_stop();
#endif
    mercury::storage_shutdown();
    if(udp)WHBLogUdpDeinit();
    return 0;
}
