// SPDX-License-Identifier: GPL-2.0-only
#include "perf.h"
#include <string.h>
#ifdef MERCURYGX2_CPU_COST
#include "cpu_cost.inc"
#endif
enum { MAX_DEPTH=16 };
static uint64_t (*read_clock)(void);
static uint64_t clock_hz, started, last, frame_number;
static unsigned sample_stride, stack[MAX_DEPTH], depth, open_frame, sampled, bad;
int mgx_perf_sampling;
static uint64_t ticks[MGX_PERF_COUNT], calls[MGX_PERF_COUNT], reads;
static MgxPerfWindow window;
#ifdef MERCURYGX2_GRAPHICS36
static uint64_t video_ticks[MGX_VIDEO_COUNT],video_calls[MGX_VIDEO_COUNT];
void mgx_perf_video_end(unsigned id,uint64_t start) {
    if(!start || id>=MGX_VIDEO_COUNT || !open_frame || !sampled || bad)return;
    uint64_t end=mgx_perf_sample_clock();
    if(end<start) {bad=1;return;}
    video_ticks[id]+=end-start;++video_calls[id];
}
#endif
uint64_t mgx_perf_sample_clock(void) {
    if(!open_frame || !sampled || bad || !read_clock)return 0;
    ++reads;return read_clock();
}
#ifdef MERCURYGX2_MATCH_TRACE
#include "match_trace.inc"
#endif

int mgx_perf_configure(uint64_t (*clock_now)(void),uint64_t frequency,unsigned stride) {
    if(open_frame)return 0;
    memset(&window,0,sizeof(window));
#ifdef MERCURYGX2_MATCH_TRACE
    match_reset();
#endif
    read_clock=0;clock_hz=0;
    if(!clock_now || !frequency || frequency>1000000000 || !stride)return 0;
    read_clock=clock_now;clock_hz=frequency;sample_stride=stride;
    return 1;
}
void mgx_perf_frame_begin(uint64_t frame) {
    if(open_frame)mgx_perf_frame_abort();
    if(!read_clock)return;
    memset(ticks,0,sizeof(ticks));memset(calls,0,sizeof(calls));
    #ifdef MERCURYGX2_GRAPHICS36
    memset(video_ticks,0,sizeof(video_ticks));memset(video_calls,0,sizeof(video_calls));
#endif
    open_frame=1;sampled=frame && (frame-1)%sample_stride==0;bad=!frame;mgx_perf_sampling=sampled;
    #ifdef MERCURYGX2_CPU_COST
    mgx_cpu_cost_frame_begin(frame);
#endif
    frame_number=frame;depth=1;stack[0]=MGX_PERF_FRAME;
    reads=1;started=last=read_clock();calls[MGX_PERF_FRAME]=1;
#ifdef MERCURYGX2_MATCH_TRACE
    match_begin();
#endif
}
static uint64_t charge(void) {
    const uint64_t now=read_clock();++reads;
    if(now<last)bad=1;
    else ticks[stack[depth-1]]+=now-last;
    last=now;return now;
}
void mgx_perf_enter(unsigned id) {
    if(!open_frame || !sampled || bad)return;
    if(id==MGX_PERF_FRAME || id>=MGX_PERF_COUNT || depth==MAX_DEPTH) { bad=1;return; }
    charge();
    if(bad)return;
    stack[depth++]=id;++calls[id];
}
void mgx_perf_leave(unsigned id) {
    if(!open_frame || !sampled || bad)return;
    if(depth<2 || stack[depth-1]!=id) { bad=1;return; }
    charge();--depth;
}
void mgx_perf_frame_end(uint64_t core_ticks) {
    uint64_t total,now;
    unsigned i;
    if(!open_frame)return;
    if(sampled && !bad)now=charge();
    else { now=read_clock();++reads; }
    if(now<started || (sampled && depth!=1))bad=1;
    total=now-started;
    if(core_ticks>total)bad=1;
    window.clock_reads+=reads;
    if(bad)++window.invalid_frames;
    else {
        if(!window.frames) { window.first_frame=frame_number;window.min_ticks=total; }
        window.last_frame=frame_number;++window.frames;
        window.active_ticks+=total;window.core_ticks+=core_ticks;
        if(total<window.min_ticks)window.min_ticks=total;
        if(total>window.max_ticks)window.max_ticks=total;
        if(sampled) {
            ++window.samples;window.sampled_ticks+=total;
#ifdef MERCURYGX2_GRAPHICS36
            for(i=0;i<MGX_VIDEO_COUNT;++i) {window.video_ticks[i]+=video_ticks[i];window.video_calls[i]+=video_calls[i];}
#endif
            for(i=0;i<MGX_PERF_COUNT;++i) { window.exclusive[i]+=ticks[i];window.calls[i]+=calls[i]; }
        }
    }
    #ifdef MERCURYGX2_CPU_COST
    mgx_cpu_cost_frame_end(bad);
#endif
#ifdef MERCURYGX2_MATCH_TRACE
    match_end(now,core_ticks,0);
#endif
    open_frame=0;sampled=0;depth=0;mgx_perf_sampling=0;
}
void mgx_perf_frame_abort(void) {
#ifdef MERCURYGX2_MATCH_TRACE
    if(open_frame) {uint64_t now=read_clock();++reads;if(now<started)bad=1;match_end(now,0,1);}
#endif
#ifdef MERCURYGX2_CPU_COST
    mgx_cpu_cost_frame_end(1);
#endif
    if(open_frame) { ++window.aborted_frames;window.clock_reads+=reads; }
    open_frame=sampled=depth=0;mgx_perf_sampling=0;
}
void mgx_perf_peek(MgxPerfWindow *out) { if(out)*out=window; }
int mgx_perf_take(MgxPerfWindow *out) {
    if(!out || open_frame || (!window.frames && !window.invalid_frames && !window.aborted_frames))return 0;
    *out=window;memset(&window,0,sizeof(window));return 1;
}
uint64_t mgx_perf_us(uint64_t value) {
    uint64_t whole,fraction;
    if(!clock_hz)return 0;
    whole=value/clock_hz;
    if(whole>UINT64_MAX/1000000)return UINT64_MAX;
    whole*=1000000;
    fraction=((value%clock_hz)*1000000)/clock_hz;
    return fraction>UINT64_MAX-whole?UINT64_MAX:whole+fraction;
}
