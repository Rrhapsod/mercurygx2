// SPDX-License-Identifier: GPL-2.0-only
/* Included by perf.c so the recorder reuses existing frame timestamps. */
#include "match_trace.h"
#include "match_skip.h"
static MgxMatchFrame match_ring[MGX_MATCH_CAPACITY], match_current;
static MgxMatchStats match_stats;
static unsigned match_head, match_session, match_has_previous;
static uint64_t match_previous_end, match_previous_frame;
static uint16_t match_previous_buttons;
static uint16_t match_inputs[MGX_MATCH_INPUTS];
static uint64_t match_input_first;
static uint32_t match_input_count, match_input_overflow;
static uint32_t match_axes[MGX_MATCH_INPUTS];
static unsigned match_input_analog;
static void match_reset(void) {
    memset(&match_stats,0,sizeof(match_stats));
    match_head=match_session=match_has_previous=0;
    match_previous_end=match_previous_frame=match_previous_buttons=0;
    match_input_count=match_input_overflow=0;
    match_input_analog=0;
}
static void match_begin(void) {
    memset(&match_current,0,sizeof(match_current));
    /* a new session when the frame number goes back (new boot); the same
       number again is the frame aborted by a pause, run once more */
    if(!match_session || frame_number<match_previous_frame) {
        ++match_session;match_has_previous=0;match_previous_buttons=0;
        match_input_count=match_input_overflow=0;
        match_input_analog=0;
    }
    match_current.frame=frame_number;match_current.start=started;
    match_current.session=match_session;
    if(match_has_previous && started>=match_previous_end) {
        match_current.gap=started-match_previous_end;
        match_current.flags|=MGX_MATCH_GAP_VALID;
    }
    match_previous_frame=frame_number;
}
void mgx_match_input(uint16_t buttons,const uint32_t raw[4]) {
    if(!open_frame)return;
    match_current.buttons=buttons;
    match_current.pressed=buttons&~match_previous_buttons;
    match_current.released=match_previous_buttons&~buttons;
    if(raw)memcpy(match_current.raw,raw,sizeof(match_current.raw));
    match_previous_buttons=buttons;
}
void mgx_match_axes(uint32_t axes) {
    if(!open_frame)return;
    match_current.axes=axes;
    if(axes)match_input_analog=1;
}
void mgx_match_mark(uint32_t flags) {if(open_frame)match_current.flags|=flags&MGX_MATCH_SKIPPED;}
uint64_t mgx_match_clock(void) {
    if(!open_frame || !read_clock || bad)return 0;
    ++reads;return read_clock();
}
void mgx_match_cost(unsigned kind,uint64_t start) {
    if(!open_frame || bad || !read_clock)return;
    uint64_t end=mgx_match_clock();
    if(end<start) {bad=1;return;}
    if(kind==MGX_MATCH_COMPILE) {
        match_current.compile_ticks+=end-start;++match_current.compile_calls;
    } else if(kind==MGX_MATCH_DISC) {
        match_current.disc_ticks+=end-start;++match_current.disc_calls;
    }
}
static void match_end(uint64_t now,uint64_t core,unsigned aborted) {
    match_current.active=now>=started?now-started:0;
    match_current.core=core;match_current.clock_reads=reads;
    if(aborted)match_current.flags|=MGX_MATCH_ABORTED;
    if(!bad && !aborted) {
        match_current.flags|=MGX_MATCH_VALID;
        if(sampled) {
            match_current.flags|=MGX_MATCH_SAMPLED;
            memcpy(match_current.exclusive,ticks,sizeof(ticks));
#ifdef MERCURYGX2_GRAPHICS36
            memcpy(match_current.video,video_ticks,sizeof(video_ticks));
#endif
        }
    }
    /* every frame of the session, in order (a missing frame repeats the
       previous buttons) */
    if(!match_input_count && !match_input_overflow)match_input_first=match_current.frame;
    if(match_current.frame>=match_input_first) {
        const uint64_t at=match_current.frame-match_input_first;
        if(at<MGX_MATCH_INPUTS) {
            while(match_input_count<at) {
                match_inputs[match_input_count]=match_input_count?match_inputs[match_input_count-1]:0;
                match_axes[match_input_count]=match_input_count?match_axes[match_input_count-1]:0;
                ++match_input_count;
            }
            match_inputs[at]=match_current.buttons;match_axes[at]=match_current.axes;
            if(at>=match_input_count)match_input_count=(uint32_t)at+1;
        } else ++match_input_overflow;
    }
    match_ring[match_head]=match_current;
    match_head=(match_head+1)%MGX_MATCH_CAPACITY;
    ++match_stats.recorded;
    if(match_stats.retained==MGX_MATCH_CAPACITY)++match_stats.overwritten;
    else ++match_stats.retained;
    match_previous_end=now;match_has_previous=!bad;
}
void mgx_match_stats(MgxMatchStats *out) {if(out)*out=match_stats;}
void mgx_match_inputs(const uint16_t **buttons,uint64_t *first,uint32_t *count,uint32_t *overflow,uint32_t *session) {
    *buttons=match_inputs;*first=match_input_first;*count=match_input_count;*overflow=match_input_overflow;*session=match_session;
}
const uint32_t *mgx_match_input_axes(void) { return match_input_analog?match_axes:0; }
int mgx_match_pop(MgxMatchFrame *out) {
    if(open_frame || !out || !match_stats.retained)return 0;
    *out=match_ring[(match_head+MGX_MATCH_CAPACITY-match_stats.retained)%MGX_MATCH_CAPACITY];
    --match_stats.retained;return 1;
}
