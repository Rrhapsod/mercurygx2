// SPDX-License-Identifier: GPL-2.0-only
/* Included by perf.c. Owner thread only; never logs, allocates or changes the core.
 * Exclusive CPU categories partition root wall time, including device callbacks.
 * BODY is a residual including dispatcher/glue, NOT pure emitted instruction time.
 * Aborted/malformed frames are discarded. Existing subsystem profiler is separate. */
#include "cpu_cost.h"
enum { COST_DEPTH=16 };
int mgx_cpu_cost_active;
static uint64_t (*cost_clock)(void);
static unsigned cost_enabled,cost_open,cost_sample,cost_bad,cost_depth,cost_cpu;
static unsigned cost_stack[COST_DEPTH];
static uint64_t cost_last,cost_root;
static MgxCpuCostWindow cost_frame,cost_window;
void mgx_cpu_cost_configure(uint64_t (*clock_now)(void)) {
    cost_clock=clock_now;cost_enabled=cost_open=cost_depth=0;mgx_cpu_cost_active=0;
    memset(&cost_window,0,sizeof(cost_window));
}
int mgx_cpu_cost_enable(int enabled) {
    if(cost_open)return 0;
    cost_enabled=!!enabled;return 1;
}
void mgx_cpu_cost_frame_begin(uint64_t frame) {
    if(cost_open)mgx_cpu_cost_frame_end(1);
    memset(&cost_frame,0,sizeof(cost_frame));cost_bad=cost_depth=0;cost_open=1;
    cost_sample=cost_enabled && cost_clock && frame && (frame-1)%16==0;
    mgx_cpu_cost_active=cost_sample;
}
static uint64_t cost_now(void) { ++cost_frame.reads;return cost_clock(); }
unsigned mgx_cpu_cost_enter(unsigned id,unsigned cpu) {
    if(!mgx_cpu_cost_active || cost_bad)return 0;
    if(id>=MGX_COST_COUNT || cost_depth==COST_DEPTH ||
       (!cost_depth && (id!=MGX_COST_BODY || cpu>1)) || (cost_depth && cpu!=2)) {
        cost_bad=1;return 0;
    }
    uint64_t now=cost_now();
    if(cost_depth) {
        if(now<cost_last) { cost_bad=1;return 0; }
        cost_frame.ticks[cost_cpu][cost_stack[cost_depth-1]]+=now-cost_last;
    } else { cost_cpu=cpu;cost_root=now; }
    cost_last=now;cost_stack[cost_depth++]=id;++cost_frame.calls[cost_cpu][id];
    return id+1;
}
void mgx_cpu_cost_leave(unsigned token) {
    if(cost_bad)return;
    if(!cost_depth || token!=cost_stack[cost_depth-1]+1) { cost_bad=1;return; }
    uint64_t now=cost_now();
    if(now<cost_last) { cost_bad=1;return; }
    cost_frame.ticks[cost_cpu][cost_stack[cost_depth-1]]+=now-cost_last;
    if(!--cost_depth)cost_frame.root_ticks[cost_cpu]+=now-cost_root;
    cost_last=now;
}
void mgx_cpu_cost_frame_end(int abort_frame) {
    if(!cost_open)return;
    mgx_cpu_cost_active=0;cost_open=0;
    if(!cost_sample)return;
    cost_window.reads+=cost_frame.reads;
    if(abort_frame) { ++cost_window.aborted;return; }
    if(cost_bad || cost_depth) { ++cost_window.invalid;return; }
    ++cost_window.frames;
    for(unsigned cpu=0;cpu<2;++cpu) {
        cost_window.root_ticks[cpu]+=cost_frame.root_ticks[cpu];
        for(unsigned id=0;id<MGX_COST_COUNT;++id) {
            cost_window.ticks[cpu][id]+=cost_frame.ticks[cpu][id];
            cost_window.calls[cpu][id]+=cost_frame.calls[cpu][id];
        }
    }
}
int mgx_cpu_cost_take(MgxCpuCostWindow *out) {
    if(cost_open || !out)return 0;
    *out=cost_window;memset(&cost_window,0,sizeof(cost_window));return 1;
}
uint64_t mgx_cpu_cost_calibrate(unsigned pairs) {
    if(cost_open || !cost_clock || !pairs || pairs>4096)return 0;
    /* Preserve accumulated evidence and mode; calibration never enters a frame. */
    MgxCpuCostWindow saved=cost_frame;unsigned old_enabled=cost_enabled;
    unsigned old_bad=cost_bad;cost_bad=cost_depth=0;mgx_cpu_cost_active=1;
    memset(&cost_frame,0,sizeof(cost_frame));
    uint64_t begin=cost_clock();
    unsigned root=mgx_cpu_cost_enter(MGX_COST_BODY,0);
    for(unsigned i=0;i<pairs;++i) {
        unsigned t=mgx_cpu_cost_enter(MGX_COST_LOOKUP,2);mgx_cpu_cost_leave(t);
    }
    mgx_cpu_cost_leave(root);
    uint64_t end=cost_clock();
    unsigned valid=!cost_bad && !cost_depth && end>=begin;
    mgx_cpu_cost_active=0;cost_frame=saved;cost_bad=old_bad;cost_enabled=old_enabled;
    return valid?end-begin:0;
}
