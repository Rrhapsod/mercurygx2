// SPDX-License-Identifier: GPL-2.0-only
#include "core/integration/video_workers.h"
#include <coreinit/thread.h>
#include <coreinit/semaphore.h>
#include <coreinit/core.h>
#ifdef MERCURYGX2_SETA_CORE
#include <coreinit/codegen.h>
#endif
#include <cstdint>
#ifdef MERCURYGX2_VDP1_ASYNC
#include <cstdlib>
#include <cstring>
#if !defined(__WIIU__)
#include <chrono>
#include <thread>
#else
#include <coreinit/time.h>
#endif
#endif
extern "C" void mgx_guard_thread(void *thread) __attribute__((weak)); /* storage.cpp (LOG_WORKER) */
namespace {
constexpr unsigned stack_size=64*1024;
struct Worker {
    alignas(8) OSThread thread;
    alignas(16) uint8_t stack[stack_size];
    OSSemaphore work,done;
    bool created;
    unsigned core;
    volatile uint32_t *load;   // CORE_LOAD work counter of its core (or null)
};
Worker workers[2]{};
OSThread *owner=nullptr;
uint32_t saved_affinity=0;
bool pinned=false,ready=false,stop=false,active=false;
MgxVideoJob callback=nullptr;
void *job_context=nullptr;
MgxVideoWorkersStats stats{};
int entry(int index,const char **) {
    auto &worker=workers[index];
    worker.core=OSGetCoreId();
    OSSignalSemaphore(&worker.done); // startup handshake, including affinity
    for(;;) {
        OSWaitSemaphore(&worker.work);
        if(stop)return 0;
#if defined(__WIIU__) && defined(MERCURYGX2_CORE_LOAD)
        const OSTime t0=OSGetSystemTime();
        callback(job_context,unsigned(index+1));
        if(worker.load)*worker.load+=uint32_t(OSTicksToMicroseconds(OSGetSystemTime()-t0));
#else
        callback(job_context,unsigned(index+1));
#endif
        OSSignalSemaphore(&worker.done);
    }
}
#ifdef MERCURYGX2_VDP1_ASYNC
/* Background slots: 0 = VDP1 drawing; with VDP2_ASYNC, 1 and 2 = the two
 * halves of the VDP2 row work (slot 1 also runs the serial tail layers). */
#if defined(MERCURYGX2_VG_ASYNC) && defined(MERCURYGX2_VG_CORE0)
/* 76: slot 2 = the VDP2 describe job on core 0, slot 3 = the same job on
   core 2 behind the VDP1 drawing (picked per image, mgx_vg_pick_slot) */
constexpr unsigned async_slots=4;
#elif defined(MERCURYGX2_VDP2_ASYNC) || defined(MERCURYGX2_VG_ASYNC)
/* VG_ASYNC: slot 2 = the VDP2 describe job (core 2; slot 1 is unused). */
constexpr unsigned async_slots=3;
#else
constexpr unsigned async_slots=1;
#endif
struct Async {
    alignas(8) OSThread thread;
    alignas(16) uint8_t stack[stack_size];
    OSSemaphore work,done;
    bool created,pending;
    int lane;               // row half drawn by the running job, -1 = whole height
    unsigned seed;
    volatile int finished;
    MgxAsyncJob job;
    void *context;
    MgxAsyncStats stats;
    uint64_t job_start,waited_us,last_us; // last job's working time (barrier waits excluded)
    uint64_t submit_us,span_us; // 108: submission time / last job's submission-to-end time (VDP1_LANE_SPAN)
    volatile uint32_t *load;  // CORE_LOAD work counter of its core (or null)
    int rows_on;unsigned rows_begin,rows_end; // explicit row range (work chunks)
};
Async async_slot[async_slots]{};
bool async_lazy=false;
#if !defined(__WIIU__)
bool async_jitter=false; // host only
#endif
int lazy_running=-1;        // slot whose job runs inside a lazy join (owner thread)
OSSemaphore async_barrier[2]; // VIDEO_PIPE: [0] slot 2 composed, [1] slot 1 composed
unsigned async_split=128;   // VDP2 row split between slots 1 and 2, in 1/256 of the height
int owner_rows_on;unsigned owner_rows_begin,owner_rows_end; // owner helping with a chunk
uint64_t now_us() {
#if defined(__WIIU__)
    return uint64_t(OSTicksToMicroseconds(OSGetSystemTime()));
#else
    return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
void job_run(Async &a) {
    a.waited_us=0;a.job_start=now_us();
    a.job(a.context);
    const uint64_t total=now_us()-a.job_start;
    a.last_us=total>a.waited_us?total-a.waited_us:0;a.stats.busy_us+=a.last_us;
    a.span_us=a.submit_us?now_us()-a.submit_us:a.last_us;
    if(a.load && lazy_running<0)*a.load+=uint32_t(a.last_us);
}
int async_entry(int index,const char **) {
    auto &a=async_slot[index];
    OSSignalSemaphore(&a.done); // startup handshake
    for(;;) {
        OSWaitSemaphore(&a.work);
        if(stop)return 0;
#if !defined(__WIIU__)
        if(async_jitter) {a.seed=a.seed*1103515245u+12345u;std::this_thread::sleep_for(std::chrono::microseconds((a.seed>>8)%20000));}
#endif
        job_run(a);
        a.finished=1; // hint for statistics only; the semaphore orders memory
        OSSignalSemaphore(&a.done);
    }
}
int async_current() { // slot of the calling thread, or of the lazily running job
    if(lazy_running>=0)return lazy_running;
    auto *thread=OSGetCurrentThread();
    for(unsigned i=0;i<async_slots;++i)if(async_slot[i].created && thread==&async_slot[i].thread)return int(i);
    return -1;
}
#endif
}
extern "C" volatile uint32_t *mgx_core_load_counter(unsigned core) __attribute__((weak)); /* core_load.cpp (CORE_LOAD builds) */
#ifdef MERCURYGX2_VDP1_ASYNC
namespace {uint64_t owner_join_wait_us=0;} // owner time blocked in async joins (CORE_LOAD)
extern "C" uint64_t mgx_async_owner_wait_us() {return owner_join_wait_us;}
#endif
extern "C" volatile unsigned mgx_watch_wait __attribute__((weak)); /* sound_worker.c (SOUND_CORE), read by the watchdog */
extern "C" int mgx_video_workers_init() {
    if(ready)return 1;
    stats={};stop=false;active=false;owner=OSGetCurrentThread();
    saved_affinity=OSGetThreadAffinity(owner);
#if defined(MERCURYGX2_SETA_CORE) && defined(MERCURYGX2_AUTOTEST)
    // Cemu bench: its codegen core (0) differs from the GX2Init core (1) and
    // Cemu only reads the GX2 command pipe of the GX2Init core, so moving the
    // owner stops all rendering there. The console reports codegen core 1.
    const auto core=OSGetCoreId();
#elif defined(MERCURYGX2_SETA_CORE)
    const auto core=OSGetCodegenCore();
#else
    const auto core=OSGetCoreId();
#endif
    if(core>2 || !OSSetThreadAffinity(owner,1u<<core)) {owner=nullptr;return 0;}
    pinned=true;stats.cores[0]=core;
    for(unsigned i=0;i<2;++i) {
        auto &worker=workers[i];
        OSInitSemaphore(&worker.work,0);OSInitSemaphore(&worker.done,0);
        const auto target=(core+i+1)%3;
        worker.created=OSCreateThread(&worker.thread,entry,int(i),nullptr,worker.stack+stack_size,
            stack_size,OSGetThreadPriority(owner),static_cast<OSThreadAttributes>(1u<<target));
        if(!worker.created) {mgx_video_workers_shutdown();return 0;}
        static const char *const row_names[2]={"MercuryGX2 rows 1","MercuryGX2 rows 2"}; /* 0.5.1: named for the guard report */
        OSSetThreadName(&worker.thread,row_names[i]);
        if(mgx_guard_thread)mgx_guard_thread(&worker.thread);
        OSResumeThread(&worker.thread);OSWaitSemaphore(&worker.done);
        if(!worker.load && mgx_core_load_counter)worker.load=mgx_core_load_counter(target); // kept across boots
        if(worker.core!=target) {mgx_video_workers_shutdown();return 0;}
        stats.cores[i+1]=worker.core;++stats.workers;
    }
#ifdef MERCURYGX2_VDP1_ASYNC
    // Lower priority (higher number) than the row workers on the same cores:
    // a synchronous row group preempts background work, never waits on it.
#if !defined(__WIIU__)
    async_lazy=async_jitter=false;
    if(const char *mode=getenv("MGX_VDP1_ASYNC")) {async_lazy=!strcmp(mode,"lazy");async_jitter=!strcmp(mode,"jitter");}
#endif
    for(unsigned i=0;i<async_slots;++i) {
        auto &a=async_slot[i];
#ifdef MERCURYGX2_VG_CORE0
        /* 73: the VDP2 describe job (slot 2) on the third core (the sound
           worker's, core 0 on the console) instead of behind the VDP1 drawing
           on core 2: both run at once, the owner waits for the longer one */
        const auto target=(i==1 || i==2)?(core+2)%3:(core+1)%3; // 76: slot 3 on core 2 with VDP1
#else
        const auto target=i==1?(core+2)%3:(core+1)%3;
#endif
        a.stats={};a.pending=false;a.finished=1;a.job=nullptr;a.context=nullptr;a.lane=-1;a.seed=1+i;
        OSInitSemaphore(&a.work,0);OSInitSemaphore(&a.done,0);
#ifdef MERCURYGX2_VG_ASYNC
        /* The VDP2 describe job (slot 2) shares core 2 with the VDP1 drawing
           (slot 0) one level lower: VDP1 runs as before, the describe uses the
           rest of the frame (joined at VBLANK-IN). */
#ifdef MERCURYGX2_VG_CORE0
        /* the owner's priority: the sound worker spins on that core one level
           lower and would starve a lower job; the describe preempts it for
           ~1-2 ms per frame (a sound wait of the owner at most that long) */
#ifdef MERCURYGX2_VG_SPLIT
        /* 80: the describe parts (slots 2 and 3) at the owner's priority:
           they are joined at VBLANK-IN of this frame, the VDP1 lanes (slots 0
           and 1) only at the next frame change */
        const int priority=OSGetThreadPriority(owner)+(i==2||i==3?0:1);
#else
        const int priority=OSGetThreadPriority(owner)+(i==2?0:i==3?2:1); // 76: slot 3 below VDP1
#endif
#else
        const int priority=OSGetThreadPriority(owner)+(i==2?2:1);
#endif
#else
        const int priority=OSGetThreadPriority(owner)+1;
#endif
        a.created=OSCreateThread(&a.thread,async_entry,int(i),nullptr,a.stack+stack_size,
            stack_size,priority,static_cast<OSThreadAttributes>(1u<<target));
        if(!a.created) {mgx_video_workers_shutdown();return 0;}
        static const char *const async_names[4]={"MercuryGX2 vdp1 a","MercuryGX2 vdp1 b","MercuryGX2 vdp2 a","MercuryGX2 vdp2 b"};
        OSSetThreadName(&a.thread,async_names[i]);
        if(mgx_guard_thread)mgx_guard_thread(&a.thread);
        OSResumeThread(&a.thread);OSWaitSemaphore(&a.done);
        if(!a.load && mgx_core_load_counter)a.load=mgx_core_load_counter(target); // kept across boots
        a.stats.core=target;
    }
#endif
    ready=true;return 1;
}
extern "C" void mgx_video_parallel(MgxVideoJob job,void *context) {
    // Caller is always the owning emulation thread, never a worker/GX2 callback.
    if(!ready) {job(context,0);return;}
    callback=job;job_context=context;active=true;
    for(auto &worker:workers)OSSignalSemaphore(&worker.work);
    job(context,0);
    for(auto &worker:workers)OSWaitSemaphore(&worker.done);
    active=false;callback=nullptr;job_context=nullptr;
    ++stats.batches;stats.worker_jobs+=2;
}
extern "C" int mgx_video_parallel_active() {
#if defined(MERCURYGX2_VDP2_ASYNC) || defined(MERCURYGX2_VG_ASYNC)
    const int slot=async_current();
    if(slot>=0)return async_slot[slot].rows_on || async_slot[slot].lane>=0;
    if(owner_rows_on && OSGetCurrentThread()==owner)return 1;
#endif
    return active;
}
extern "C" void mgx_video_row_range(unsigned height,unsigned *begin,unsigned *end) {
    unsigned lane=0;
#if defined(MERCURYGX2_VDP2_ASYNC) || defined(MERCURYGX2_VG_ASYNC)
    const int slot=async_current();
    if(slot>=0 && async_slot[slot].rows_on) {
        *begin=async_slot[slot].rows_begin;*end=async_slot[slot].rows_end<height?async_slot[slot].rows_end:height;return;
    }
    if(slot<0 && owner_rows_on && OSGetCurrentThread()==owner) {
        *begin=owner_rows_begin;*end=owner_rows_end<height?owner_rows_end:height;return;
    }
    if(slot>=0) {
        const int half=async_slot[slot].lane;
        const unsigned split=(height*async_split/256)&~1u;
        if(half<0) {*begin=0;*end=height;}
        else {*begin=half?split:0;*end=half?height:split;}
        return;
    }
#endif
    if(active) {
        auto *thread=OSGetCurrentThread();
        for(unsigned i=0;i<2;++i)if(thread==&workers[i].thread)lane=i+1;
        *begin=(height*lane/3)&~1u;
        *end=lane==2?height:(height*(lane+1)/3)&~1u;
    } else {*begin=0;*end=height;}
}
extern "C" void mgx_video_workers_shutdown() {
    // All public dispatches are synchronous, including the last partial frame.
#ifdef MERCURYGX2_VDP1_ASYNC
    for(unsigned i=0;i<async_slots;++i)mgx_async_join_slot(i);
#endif
    stop=true;
#ifdef MERCURYGX2_VDP1_ASYNC
    for(auto &a:async_slot)if(a.created) {
        OSSignalSemaphore(&a.work);
        int result=0;OSJoinThread(&a.thread,&result);a.created=false;
    }
#endif
    for(auto &worker:workers)if(worker.created)OSSignalSemaphore(&worker.work);
    for(auto &worker:workers)if(worker.created) {
        int result=0;OSJoinThread(&worker.thread,&result);worker.created=false;
    }
    if(pinned)OSSetThreadAffinity(owner,saved_affinity);
    ready=false;active=false;pinned=false;owner=nullptr;callback=nullptr;job_context=nullptr;
    stats.workers=0;
}
/* 0.5.1 (round 103): the VDP1/VDP2 jobs in flight end; the threads stay
   (blocked on their semaphores) and the owner keeps its core until the
   shutdown at the end of the core stop. */
extern "C" void mgx_video_workers_quiesce() {
#ifdef MERCURYGX2_VDP1_ASYNC
    if(ready)for(unsigned i=0;i<async_slots;++i)mgx_async_join_slot(i);
#endif
}
extern "C" void mgx_video_workers_stats(MgxVideoWorkersStats *out) {if(out)*out=stats;}
#ifdef MERCURYGX2_VDP1_ASYNC
extern "C" int mgx_async_available_slot(unsigned slot) {return ready && slot<async_slots && async_slot[slot].created;}
extern "C" void mgx_async_submit_slot(unsigned slot,MgxAsyncJob job,void *context) {
    // Owner only, after joining this slot: at most one job per slot is outstanding.
    if(!mgx_async_available_slot(slot) || async_slot[slot].pending) {job(context);return;}
    auto &a=async_slot[slot];
    a.job=job;a.context=context;a.pending=true;++a.stats.jobs;a.submit_us=now_us();
    if(async_lazy) {++a.stats.lazy;return;}
    a.finished=0;OSSignalSemaphore(&a.work);
}
extern "C" int mgx_async_join_slot(unsigned slot) {
    if(slot>=async_slots || !async_slot[slot].pending)return 0;
    auto &a=async_slot[slot];
    a.pending=false;
    if(async_lazy) {lazy_running=int(slot);job_run(a);lazy_running=-1;return 0;}
    const int waited=!a.finished;
    if(&mgx_watch_wait)mgx_watch_wait=2; /* watchdog: waiting for a VDP1/VDP2 async job */
    const uint64_t t0=waited?now_us():0;
    OSWaitSemaphore(&a.done);
    if(waited)owner_join_wait_us+=now_us()-t0;
    if(&mgx_watch_wait)mgx_watch_wait=0;
    if(waited)++a.stats.waited;
    return waited;
}
extern "C" void mgx_async_set_lane(int lane) { // from inside a job: row half, -1 = whole height
    const int slot=async_current();
    if(slot>=0)async_slot[slot].lane=lane;
}
extern "C" void mgx_async_barrier_reset() {OSInitSemaphore(&async_barrier[0],0);OSInitSemaphore(&async_barrier[1],0);}
extern "C" void mgx_async_barrier_signal(int which) {OSSignalSemaphore(&async_barrier[which&1]);}
extern "C" void mgx_async_barrier_wait(int which) {
    const uint64_t t0=now_us();
    OSWaitSemaphore(&async_barrier[which&1]);
    const int slot=async_current();
    if(slot>=0)async_slot[slot].waited_us+=now_us()-t0;
}
extern "C" void mgx_async_set_rows(int on,unsigned begin,unsigned end) {
    const int slot=async_current();
    if(slot>=0) {auto &a=async_slot[slot];a.rows_on=on;a.rows_begin=begin;a.rows_end=end;}
    else if(OSGetCurrentThread()==owner) {owner_rows_on=on;owner_rows_begin=begin;owner_rows_end=end;}
}
extern "C" void mgx_async_set_split(unsigned split) {async_split=split<16?16:split>240?240:split;}
extern "C" unsigned mgx_async_last_us(unsigned slot) {return slot<async_slots?unsigned(async_slot[slot].last_us):0;}
/* 108: from the owner's submission to the end of the slot's last job: what
   the owner's join waits for, including a late start on a busy core. */
extern "C" unsigned mgx_async_last_span_us(unsigned slot) {return slot<async_slots?unsigned(async_slot[slot].span_us):0;}
extern "C" int mgx_async_lazy() {return async_lazy;}
#if defined(MERCURYGX2_VG_ASYNC) && defined(MERCURYGX2_VG_CORE0)
/* 76: where the next VDP2 describe job runs. Core 0 also runs the sound
   worker; core 2 the VDP1 drawing. 2D games (Guardian Heroes: ~7 ms of
   describe per frame, VDP1 ~0) starved the sound on core 0 while core 2 was
   idle; 3D games keep core 2 busy with VDP1. VDP1 working time since the
   previous pick, over the elapsed time: below 25% -> core 2, above 40% ->
   core 0 (between: unchanged). */
extern "C" int mgx_vg_pick_slot() {
    static uint64_t last_at=0,last_busy=0;static int slot=2;
    const uint64_t now=now_us(),busy=async_slot[0].stats.busy_us;
    if(last_at && now>last_at) {
        const uint64_t pct=(busy-last_busy)*100/(now-last_at);
        if(pct<25)slot=3;else if(pct>40)slot=2;
    }
    last_at=now;last_busy=busy;
    return async_lazy?2:slot;
}
#endif
extern "C" void mgx_async_stats_slot(unsigned slot,MgxAsyncStats *out) {if(out && slot<async_slots)*out=async_slot[slot].stats;}
extern "C" int mgx_async_available() {return mgx_async_available_slot(0);}
extern "C" void mgx_async_submit(MgxAsyncJob job,void *context) {mgx_async_submit_slot(0,job,context);}
extern "C" int mgx_async_join() {return mgx_async_join_slot(0);}
extern "C" void mgx_async_stats(MgxAsyncStats *out) {mgx_async_stats_slot(0,out);}
#endif
