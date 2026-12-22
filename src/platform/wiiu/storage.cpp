// SPDX-License-Identifier: GPL-2.0-only
#include "storage.h"
#include <whb/log.h>
#include <cerrno>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#ifdef MERCURYGX2_LOG_WORKER
extern "C" void mgx_guard_thread(void *thread); /* 0.5.1 (round 104): threads listed by the guard */
#endif
#ifndef MERCURYGX2_STORAGE_ROOT
#define MERCURYGX2_STORAGE_ROOT "/vol/external01/mercurygx2"
#endif

namespace mercury {
namespace {
FILE* logfile = nullptr;
#ifdef MERCURYGX2_LOG_BATCH
/* Periodic report lines may stay in this buffer; every other line still
 * flushes, and so does any checkpoint/exit. A hang can lose at most the lines
 * batched since the last flush; boot checkpoints remain durable. */
char log_buffer[128*1024];
bool log_batch=false;
FILE *open_log(const char *path) {
    FILE *file=std::fopen(path,"a");
    if(file)std::setvbuf(file,log_buffer,_IOFBF,sizeof(log_buffer));
    return file;
}
#else
FILE *open_log(const char *path) {return std::fopen(path,"a");}
#endif
bool directory(const std::string& path) {
    if (mkdir(path.c_str(), 0777) == 0) return true;
    struct stat info{};
    return errno == EEXIST && stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}
#ifdef MERCURYGX2_LOG_WORKER
/* MercuryGX2 (GPL-2.0-only), candidate 68: lines are copied into memory by
 * the logging thread (any thread) and written + flushed by a writer thread on
 * another core every 100 ms, so a hang of the main thread loses nothing it
 * already logged and the SD write never costs the emulation. The writer is
 * also the watchdog: while the emulation runs, a main loop that stops beating
 * for 3 s gets a "WATCHDOG stall" line (frame, phase, extra info) written and
 * synced at once, then every 10 s. */
}
} // namespace mercury
#include <coreinit/thread.h>
#include <coreinit/mutex.h>
#include <coreinit/time.h>
#include <coreinit/core.h>
#include <coreinit/exception.h>
#include <coreinit/debug.h>
#include <coreinit/memorymap.h>
#include <cstring>
#include <cstdarg>
#include <algorithm>
namespace mercury {
volatile uint32_t watch_frame,watch_phase,watch_running,watch_beat_count;
volatile uint32_t watch_guard,watch_step_count;
const char *volatile watch_step_name;
void (*watch_info)(char *buffer,unsigned size)=nullptr;
namespace {
constexpr unsigned ring_bytes=256*1024;
char ring[2][ring_bytes];
unsigned ring_fill[2],ring_cur;
uint32_t ring_dropped;
OSMutex ring_mutex,file_mutex;
OSThread writer __attribute__((aligned(8)));
uint8_t writer_stack[32*1024] __attribute__((aligned(16)));
volatile bool writer_live,writer_stop;
/* 0.5.1 (round 104): progress of the writer, read by the guard thread: one
 * count per loop, and since when a write to the SD card is in progress. */
volatile uint32_t writer_loops;
volatile OSTime writer_io_since;
/* 0.5.1 (round 104): no other thread writes to the SD card any more. Physical
 * 96 froze in Saturn Bomberman with the log ending after a normal second: an
 * SD write that never returned (the card's contacts failed again the same
 * day) held the file lock, and the game thread took that lock for its
 * checkpoint every 8 s (and when the ring was full), so the game froze with
 * it. Now a checkpoint asks the writer for a sync (writer_wake, sync_wanted)
 * and waits for sync_done for a bounded time, never while the writer is
 * stuck; a full ring waits for the writer the same way, then drops lines. */
volatile uint32_t writer_wake,sync_wanted,sync_done;
bool writer_stuck(OSTime now) { /* an SD write running for 1 s or more */
    const OSTime io=writer_io_since;
    return io && now-io>=OSTime(OSSecondsToTicks(1));
}
#ifdef MERCURYGX2_AUTOTEST
volatile unsigned test_hang_ms;
#endif
bool write_out(const char *data,unsigned bytes,bool sync) {
    if(!logfile)return false;
    writer_io_since=OSGetSystemTime();
#ifdef MERCURYGX2_AUTOTEST
    if(const unsigned ms=test_hang_ms) {test_hang_ms=0;OSSleepTicks(OSMillisecondsToTicks(ms));}
#endif
    bool ok=!bytes || std::fwrite(data,1,bytes,logfile)==bytes;
    if(ok)ok=std::fflush(logfile)==0;
    if(ok && sync)ok=fsync(fileno(logfile))==0;
    writer_io_since=0;
    if(!ok) {std::fclose(logfile);logfile=nullptr;}
    return ok;
}
/* Writer thread: drain the ring (swap buffers under the ring lock, write
 * under the file lock). */
void drain(bool sync) {
    OSLockMutex(&ring_mutex);
    const unsigned full=ring_cur;ring_cur^=1u;ring_fill[ring_cur]=0;
    const unsigned bytes=ring_fill[full];const uint32_t dropped=ring_dropped;ring_dropped=0;
    OSUnlockMutex(&ring_mutex);
    OSLockMutex(&file_mutex);
    if(dropped && logfile)std::fprintf(logfile,"LOG dropped_lines=%u (ring full)\n",unsigned(dropped));
    if(bytes || sync)write_out(ring[full],bytes,sync);
    OSUnlockMutex(&file_mutex);
}
/* 0.5.1 (round 103): a DSI/ISI/program exception in any thread of the app
 * (no handler before: the console froze with nothing logged). The handler
 * keeps the first one's registers and saved return addresses and parks the
 * thread; the writer logs them, syncs and shows the error on screen. */
struct CrashRecord {
    volatile uint32_t state; // 0 none, 1 capturing, 2 captured, 5 writer reporting, 3 reported, 6 guard reporting
    const char *type;uint32_t core,thread_id;const char *name;
    uint32_t srr0,srr1,lr,ctr,cr,xer,dar,dsisr;uint32_t gpr[32];
    uint32_t calls[10];unsigned ncalls;
};
CrashRecord crash;
void crash_park() {for(;;)OSSleepTicks(OSSecondsToTicks(1));}
BOOL crash_capture(OSContext *c,const char *type) {
    uint32_t expected=0;
    if(__atomic_compare_exchange_n(&crash.state,&expected,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        OSThread *t=OSGetCurrentThread();
        crash.type=type;crash.core=OSGetCoreId();crash.thread_id=t?t->id:0;crash.name=t?OSGetThreadName(t):nullptr;
        crash.srr0=c->srr0;crash.srr1=c->srr1;crash.lr=c->lr;crash.ctr=c->ctr;crash.cr=c->cr;crash.xer=c->xer;
        crash.dar=c->dar;crash.dsisr=c->dsisr;
        for(unsigned i=0;i<32;++i)crash.gpr[i]=c->gpr[i];
        crash.ncalls=0;
        if(t) { /* frames inside the thread's own stack only, mapped memory */
            const uintptr_t lo=reinterpret_cast<uintptr_t>(t->stackEnd),hi=reinterpret_cast<uintptr_t>(t->stackStart);
            uintptr_t sp=c->gpr[1];
            while(hi>lo && hi-lo<=(16u<<20) && crash.ncalls<10 && sp>=lo && sp+8<=hi && !(sp&3)) {
                if(!OSIsAddressValid(uint32_t(sp)) || !OSIsAddressValid(uint32_t(sp+4)))break;
                const uintptr_t next=*reinterpret_cast<const uint32_t *>(sp);
                if(next<=sp || next+8>hi || (next&3) || !OSIsAddressValid(uint32_t(next+4)))break;
                crash.calls[crash.ncalls++]=*reinterpret_cast<const uint32_t *>(next+4);
                sp=next;
            }
        }
        __atomic_store_n(&crash.state,2u,__ATOMIC_RELEASE);
    }
    c->srr0=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&crash_park));
    return TRUE;
}
BOOL crash_dsi(OSContext *c) {return crash_capture(c,"DSI");}
BOOL crash_isi(OSContext *c) {return crash_capture(c,"ISI");}
BOOL crash_program(OSContext *c) {return crash_capture(c,"PROGRAM");}
extern "C" void mgx_thread_dump(const char *why) __attribute__((weak)); // boot_checkpoint.cpp
extern "C" void mgx_pc_sampler_last(uint32_t out[3]) __attribute__((weak)); // pc_sampler.cpp (PC_SAMPLE)
extern "C" void mgx_pc_sampler_core_last(unsigned core,uint32_t out[2]) __attribute__((weak)); // pc_sampler.cpp (PC_SAMPLE)
void ring_put(const char *line) {
    OSLockMutex(&ring_mutex);
    const unsigned n=unsigned(std::strlen(line));
    if(ring_fill[ring_cur]+n<=ring_bytes) {std::memcpy(ring[ring_cur]+ring_fill[ring_cur],line,n);ring_fill[ring_cur]+=n;}
    OSUnlockMutex(&ring_mutex);
}
int writer_entry(int,const char **) {
    uint32_t last_beat=watch_beat_count;OSTime last_change=OSGetSystemTime(),last_report=0,last_sync=0;
    uint32_t last_step=watch_step_count;OSTime step_since=0,step_report=0;
    while(!writer_stop) {
        /* every 100 ms, sooner when a thread asks (a checkpoint or a full ring) */
        for(unsigned slice=0;slice<10 && !writer_wake && !writer_stop;++slice)OSSleepTicks(OSMillisecondsToTicks(10));
        writer_wake=0;
        ++writer_loops;
        const OSTime now=OSGetSystemTime();
        const uint32_t wanted=sync_wanted;
        bool sync=wanted!=sync_done || now-last_sync>=OSTime(OSSecondsToTicks(1));
        const uint32_t beat=watch_beat_count;
        if(beat!=last_beat || !watch_running) {last_beat=beat;last_change=now;last_report=0;}
        else if(now-last_change>=OSTime(OSSecondsToTicks(3)) && (!last_report || now-last_report>=OSTime(OSSecondsToTicks(10)))) {
            char info[256];info[0]=0;
            if(watch_info)watch_info(info,sizeof(info));
            char line[400];
            std::snprintf(line,sizeof(line),"WATCHDOG stall seconds=%llu frame=%u phase=%u %s\n",
                (unsigned long long)OSTicksToMilliseconds(now-last_change)/1000ull,unsigned(watch_frame),unsigned(watch_phase),info);
            ring_put(line);
            /* 94: the first report of a stall also lists every thread (state,
               core time, saved pc): what holds or starves the owner */
            if(!last_report && mgx_thread_dump)mgx_thread_dump("watchdog stall");
            last_report=now;sync=true;
        }
        /* 0.5.1 (round 103): an exception caught by crash_capture (round 104:
           taken over by the guard thread if this thread does not report it) */
        uint32_t captured=2;
        if(__atomic_compare_exchange_n(&crash.state,&captured,5u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            char line[400];
            std::snprintf(line,sizeof(line),"CRASH type=%s core=%u thread=%u name=%s srr0=%08X lr=%08X dar=%08X dsisr=%08X srr1=%08X ctr=%08X cr=%08X xer=%08X frame=%u phase=%u\n",
                crash.type,unsigned(crash.core),unsigned(crash.thread_id),crash.name?crash.name:"-",unsigned(crash.srr0),unsigned(crash.lr),
                unsigned(crash.dar),unsigned(crash.dsisr),unsigned(crash.srr1),unsigned(crash.ctr),unsigned(crash.cr),unsigned(crash.xer),
                unsigned(watch_frame),unsigned(watch_phase));
            ring_put(line);
            for(unsigned r=0;r<32;r+=8) {
                std::snprintf(line,sizeof(line),"CRASH r%u-r%u %08X %08X %08X %08X %08X %08X %08X %08X\n",r,r+7,
                    unsigned(crash.gpr[r]),unsigned(crash.gpr[r+1]),unsigned(crash.gpr[r+2]),unsigned(crash.gpr[r+3]),
                    unsigned(crash.gpr[r+4]),unsigned(crash.gpr[r+5]),unsigned(crash.gpr[r+6]),unsigned(crash.gpr[r+7]));
                ring_put(line);
            }
            int used=std::snprintf(line,sizeof(line),"CRASH calls=");
            for(unsigned k=0;k<crash.ncalls && used<int(sizeof(line))-12;++k)
                used+=std::snprintf(line+used,sizeof(line)-size_t(used),"%s%08X",k?",":"",unsigned(crash.calls[k]));
            std::snprintf(line+used,sizeof(line)-size_t(used),"\n");
            ring_put(line);
            if(mgx_thread_dump)mgx_thread_dump("crash");
            drain(true);
            crash.state=3;
            char message[200];
            std::snprintf(message,sizeof(message),"MercuryGX2 stopped: %s exception at %08X (thread %s).\nDetails are in mercurygx2/logs/diagnostic.log.\nHold POWER to turn the console off.",
                crash.type,unsigned(crash.srr0),crash.name?crash.name:"-");
            OSFatal(message);
        }
        /* 0.5.1 (round 103): the stop watchdog */
        if(!watch_guard) step_since=0;
        else {
            const uint32_t step=watch_step_count;
            if(!step_since || step!=last_step) {last_step=step;step_since=now;step_report=0;}
            else if(now-step_since>=OSTime(OSSecondsToTicks(2)) && (!step_report || now-step_report>=OSTime(OSSecondsToTicks(10)))) {
                uint32_t pc[3]={0,0,0};
                if(mgx_pc_sampler_last)mgx_pc_sampler_last(pc);
                const char *name=watch_step_name;
                char line[300];
                std::snprintf(line,sizeof(line),"STOP STALL ms=%llu after=%s core_samples=%u core_pc=%08X core_lr=%08X\n",
                    (unsigned long long)OSTicksToMilliseconds(now-step_since),name?name:"-",unsigned(pc[0]),unsigned(pc[1]),unsigned(pc[2]));
                ring_put(line);
                if(mgx_thread_dump)mgx_thread_dump("stop stall");
                if(mgx_pc_sampler_last) { /* do the samples still count? */
                    OSSleepTicks(OSMillisecondsToTicks(20));mgx_pc_sampler_last(pc);
                    std::snprintf(line,sizeof(line),"STOP STALL again core_samples=%u core_pc=%08X core_lr=%08X\n",unsigned(pc[0]),unsigned(pc[1]),unsigned(pc[2]));
                    ring_put(line);
                }
                step_report=now;sync=true;
            }
        }
        drain(sync);
        if(sync)last_sync=now;
        __atomic_store_n(&sync_done,wanted,__ATOMIC_RELEASE);
    }
    drain(true);
    sync_done=sync_wanted;
    return 0;
}
} // namespace
extern "C" void mgx_core_load_register(void *thread,unsigned core) __attribute__((weak)); /* core_load.cpp (CORE_LOAD builds) */
namespace {
void writer_start() {
    OSInitMutex(&ring_mutex);OSInitMutex(&file_mutex);
    ring_cur=0;ring_fill[0]=ring_fill[1]=0;ring_dropped=0;writer_stop=false;
    const unsigned core=OSGetCoreId()==2?0u:2u;
    /* 0.5.1 (round 104): one level above the app's threads. Core 2 also runs
       the VDP2 describe parts and the disc reader at the owner's priority;
       equal priorities do not preempt each other on the console, so a busy
       one there kept this thread (and its watchdog) from running at all. */
    const int priority=OSGetThreadPriority(OSGetCurrentThread());
    if(!OSCreateThread(&writer,writer_entry,0,nullptr,writer_stack+sizeof(writer_stack),sizeof(writer_stack),
                       priority>0?priority-1:0,static_cast<OSThreadAttributes>(1u<<core)))return;
    OSSetThreadName(&writer,"MercuryGX2 log");
    OSResumeThread(&writer);writer_live=true;
    mgx_guard_thread(&writer);
    if(mgx_core_load_register)mgx_core_load_register(&writer,core);
}
void writer_halt() {
    if(!writer_live)return;
    writer_stop=true;int r=0;OSJoinThread(&writer,&r);writer_live=false;
}
/* 0.5.1 (round 104): the guard thread. Physical 96 froze in Saturn
 * Bomberman with nothing logged after a normal second: the writer and its
 * watchdog stopped too (a blocked SD card, or a busy thread on its core).
 * This thread never touches the SD card and runs above every app thread on
 * another core. When the game loop has not run for 15 s while a game runs in
 * the foreground, when closing a game stays at one step for 15 s, or when a
 * caught exception was not reported, it shows the cause on the screen (OSFatal):
 * the game frame and step, the code of the emulation core, the log writer's
 * state and every thread's state, code, saved calls and busy time. It also
 * runs without the diagnostic log. */
/* The app's threads, registered where they are created (mgx_guard_thread):
   Cemu links no other thread to the active-thread list, and that list was
   never seen on the console, so the report does not depend on it. */
constexpr unsigned guard_thread_max=24;
OSThread *volatile guard_threads[guard_thread_max];
volatile unsigned guard_thread_count;
OSThread guard __attribute__((aligned(8)));
uint8_t guard_stack[16*1024] __attribute__((aligned(16)));
volatile bool guard_live,guard_stop;
OSThread *guard_main;
char guard_text[1536];
bool ring_try_put(const char *line) { /* never waits on another thread */
    if(!writer_live || !OSTryLockMutex(&ring_mutex))return false;
    const unsigned n=unsigned(std::strlen(line));
    if(ring_fill[ring_cur]+n<=ring_bytes) {std::memcpy(ring[ring_cur]+ring_fill[ring_cur],line,n);ring_fill[ring_cur]+=n;}
    OSUnlockMutex(&ring_mutex);
    return true;
}
struct GuardSeen {OSThread *thread;uint64_t core_ns;};
unsigned guard_list(OSThread **out,unsigned max) { /* main thread first, then the registered ones */
    unsigned n=0;
    if(guard_main && n<max)out[n++]=guard_main;
    const unsigned count=std::min(unsigned(guard_thread_count),guard_thread_max);
    for(unsigned k=0;k<count && n<max;++k)if(OSThread *t=guard_threads[k])out[n++]=t;
    return n;
}
unsigned guard_snapshot(GuardSeen *seen,unsigned max) {
    OSThread *list[guard_thread_max+1];const unsigned n=guard_list(list,std::min(max,guard_thread_max+1));
    for(unsigned k=0;k<n;++k) {seen[k].thread=list[k];seen[k].core_ns=list[k]->coreTimeConsumedNs;}
    return n;
}
int guard_put(int used,const char *format,...) __attribute__((format(printf,2,3)));
int guard_put(int used,const char *format,...) {
    if(used<0 || used>=int(sizeof(guard_text))-1)return used;
    va_list args;va_start(args,format);
    const int n=std::vsnprintf(guard_text+used,sizeof(guard_text)-size_t(used),format,args);
    va_end(args);
    return n<0?used:std::min(used+n,int(sizeof(guard_text))-1);
}
/* The report: reason, frame/step, emulation core code, log writer, threads.
   Lines stay short: the error screen does not wrap them. */
void guard_report(const char *reason,const GuardSeen *seen,unsigned seen_n,uint64_t span_ms) {
    static const char *const steps[4]={"-","loop top","emulating a frame","video and present"};
    const uint32_t phase=watch_phase;
    int used=guard_put(0,"MercuryGX2 stopped responding:\n%s\n",reason);
    used=guard_put(used,"Game frame %u, step: %s.\n",unsigned(watch_frame),phase<4?steps[phase]:"-");
    uint32_t pc[3]={0,0,0};
    if(mgx_pc_sampler_last) {
        uint32_t cores_first[3][2]={},cores_now[3][2]={};
        if(mgx_pc_sampler_core_last)for(unsigned k=0;k<3;++k)mgx_pc_sampler_core_last(k,cores_first[k]);
        mgx_pc_sampler_last(pc);const uint32_t first=pc[0];
        OSSleepTicks(OSMillisecondsToTicks(20));mgx_pc_sampler_last(pc);
        used=guard_put(used,"Emulation core: code %08X, return %08X (%s).\n",unsigned(pc[1]),unsigned(pc[2]),
            pc[0]!=first?"running":"not interrupted");
        /* 0.5.1 (round 114): every core's last sampled code; "stopped" = no
           sampler interrupt there in 20 ms */
        if(mgx_pc_sampler_core_last) {
            for(unsigned k=0;k<3;++k)mgx_pc_sampler_core_last(k,cores_now[k]);
            used=guard_put(used,"Cores: 0 %08X %s, 1 %08X %s, 2 %08X %s.\n",
                unsigned(cores_now[0][1]),cores_now[0][0]!=cores_first[0][0]?"running":"stopped",
                unsigned(cores_now[1][1]),cores_now[1][0]!=cores_first[1][0]?"running":"stopped",
                unsigned(cores_now[2][1]),cores_now[2][0]!=cores_first[2][0]?"running":"stopped");
        }
    }
    /* 0.5.1 (round 115): an exception whose capture never finished (state
       1: the handler itself stuck, e.g. in an interrupt) */
    if(const uint32_t cs=__atomic_load_n(&crash.state,__ATOMIC_ACQUIRE))
        used=guard_put(used,"Exception record state %u (core %u, code %08X).\n",unsigned(cs),unsigned(crash.core),unsigned(crash.srr0));
    if(!writer_live)used=guard_put(used,"Log: off.\n");
    else {
        const OSTime io=writer_io_since;
        const unsigned io_ms=io?unsigned(OSTicksToMilliseconds(OSGetSystemTime()-io)):0;
        if(io)used=guard_put(used,"Log: writing to the SD card for %u ms.\n",io_ms);
        else used=guard_put(used,"Log: writer state %u, not writing.\n",unsigned(writer.state));
        if(io_ms>=5000)used=guard_put(used,"The SD card stopped responding: clean its contacts or try another card.\n");
    }
    used=guard_put(used,"Threads (state, code, calls, busy ms in %u ms):\n",unsigned(span_ms));
    OSThread *list[guard_thread_max+1];const unsigned listed=guard_list(list,guard_thread_max+1);
    for(unsigned i=0;i<listed && i<16;++i) {
        OSThread *t=list[i];
        if(t->tag!=OS_THREAD_TAG)continue;
        const char *name=OSGetThreadName(t);
        uint64_t busy=0;
        for(unsigned k=0;k<seen_n;++k)if(seen[k].thread==t) {busy=(t->coreTimeConsumedNs-seen[k].core_ns)/1000000u;break;}
        const char *label=t==guard_main?"main":name && !std::strncmp(name,"MercuryGX2 ",11)?name+11:name?name:"-";
        used=guard_put(used,"%-9.9s s%u p%d %08X",label,unsigned(t->state),int(t->priority),unsigned(t->context.srr0));
        const uintptr_t lo=reinterpret_cast<uintptr_t>(t->stackEnd),hi=reinterpret_cast<uintptr_t>(t->stackStart);
        if(t->state!=OS_THREAD_STATE_RUNNING && hi>lo && hi-lo<=(16u<<20)) {
            uintptr_t sp=t->context.gpr[1];
            for(unsigned f=0;f<3 && sp>=lo && sp+8<=hi && !(sp&3);++f) {
                if(!OSIsAddressValid(uint32_t(sp)) || !OSIsAddressValid(uint32_t(sp+4)))break;
                const uintptr_t next=*reinterpret_cast<const uint32_t *>(sp);
                if(next<=sp || next+8>hi || (next&3) || !OSIsAddressValid(uint32_t(next+4)))break;
                used=guard_put(used," %08X",unsigned(*reinterpret_cast<const uint32_t *>(next+4)));
                sp=next;
            }
        }
        used=guard_put(used," +%u\n",unsigned(busy));
    }
    used=guard_put(used,"Please take a photo of this screen.\nHold POWER to turn the console off.");
}
int guard_entry(int,const char **) {
    static GuardSeen seen[guard_thread_max+1];unsigned seen_n=0;
    uint32_t last_beat=watch_beat_count,last_step=watch_step_count;
    OSTime beat_since=OSGetSystemTime(),step_since=beat_since,crash_since=0,pending_since=0;
    const char *pending=nullptr;bool reported=false;
    static char stop_reason[120];
    while(!guard_stop) {
        OSSleepTicks(OSMillisecondsToTicks(200));
        const OSTime now=OSGetSystemTime();
        const bool running=watch_running,stopping=watch_guard;
        const uint32_t beat=watch_beat_count,step=watch_step_count;
        if(beat!=last_beat || !running) {last_beat=beat;beat_since=now;}
        if(step!=last_step || !stopping) {last_step=step;step_since=now;}
        const uint32_t state=__atomic_load_n(&crash.state,__ATOMIC_ACQUIRE);
        if(state==2 || state==5) {if(!crash_since)crash_since=now;} else crash_since=0;
        const char *reason=nullptr;
        if(crash_since && (now-crash_since>=OSTime(OSSecondsToTicks(3)) || !writer_live)) {
            uint32_t from=state;
            if(__atomic_compare_exchange_n(&crash.state,&from,6u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
                std::snprintf(guard_text,sizeof(guard_text),
                    "MercuryGX2 stopped: %s exception at %08X\n(thread %s, core %u, return %08X, address %08X).\n"
                    "The log could not record it.\nPlease take a photo of this screen.\nHold POWER to turn the console off.",
                    crash.type,unsigned(crash.srr0),crash.name?crash.name:"-",unsigned(crash.core),unsigned(crash.lr),unsigned(crash.dar));
                OSFatal(guard_text);
            }
        }
        /* (a log writer stuck on the SD card no longer stops the game: the
           game thread never waits on it; the reports below show it) */
        if(running && now-beat_since>=OSTime(OSSecondsToTicks(15)))reason="the game loop has not run for 15 s.";
        else if(stopping && now-step_since>=OSTime(OSSecondsToTicks(15))) {
            if(!pending) {
                const char *name=watch_step_name;
                std::snprintf(stop_reason,sizeof(stop_reason),"closing the game is stuck after step %s (15 s).",name?name:"-");
            }
            reason=stop_reason;
        }
        if(!reason) {pending=nullptr;pending_since=0;reported=false;continue;}
        if(!pending) { /* first sight: busy times are measured from here */
            pending=reason;pending_since=now;seen_n=guard_snapshot(seen,guard_thread_max+1);
            char line[200];std::snprintf(line,sizeof(line),"GUARD %s frame=%u phase=%u\n",reason,unsigned(watch_frame),unsigned(watch_phase));
            ring_try_put(line);
            continue;
        }
        if(now-pending_since<OSTime(OSSecondsToTicks(2)))continue;
        if(reported)continue; /* OSFatal returned (Cemu): once per stall */
        guard_report(pending,seen,seen_n,uint64_t(OSTicksToMilliseconds(now-pending_since)));
        reported=true;
        /* the writer, if it still runs, gets the report into the log first */
        if(ring_try_put("GUARD REPORT\n")) {ring_try_put(guard_text);ring_try_put("\n");OSSleepTicks(OSMillisecondsToTicks(1500));}
        OSFatal(guard_text);
    }
    return 0;
}
void guard_start() {
    if(guard_live)return;
    guard_main=OSGetCurrentThread();guard_stop=false;
    /* exceptions of any thread on any core (0.5.1, round 103), logged by the
       writer or shown by this thread */
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES,OS_EXCEPTION_TYPE_DSI,crash_dsi);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES,OS_EXCEPTION_TYPE_ISI,crash_isi);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES,OS_EXCEPTION_TYPE_PROGRAM,crash_program);
    const unsigned core=OSGetCoreId()==0?2u:0u;
    const int priority=OSGetThreadPriority(OSGetCurrentThread());
    if(!OSCreateThread(&guard,guard_entry,0,nullptr,guard_stack+sizeof(guard_stack),sizeof(guard_stack),
                       priority>1?priority-2:0,static_cast<OSThreadAttributes>(1u<<core)))return;
    OSSetThreadName(&guard,"MercuryGX2 guard");
    OSResumeThread(&guard);guard_live=true;
}
void guard_halt() {
    if(!guard_live)return;
    guard_stop=true;int r=0;OSJoinThread(&guard,&r);guard_live=false;
}
} // namespace
#ifdef MERCURYGX2_AUTOTEST
void storage_test_hang(unsigned ms) {test_hang_ms=ms;}
#endif
extern "C" void mgx_guard_thread(void *thread) {
    if(!thread)return;
    const unsigned count=std::min(unsigned(guard_thread_count),guard_thread_max);
    for(unsigned k=0;k<count;++k)if(guard_threads[k]==thread)return;
    if(count<guard_thread_max) {guard_threads[count]=static_cast<OSThread *>(thread);guard_thread_count=count+1;}
}
namespace {
#endif
void log_handler(const char* line) {
#ifdef MERCURYGX2_LOG_WORKER
    if(writer_live) {
        const unsigned n=unsigned(std::strlen(line));
        const bool own=OSGetCurrentThread()==&writer;
        OSTime full_since=0;
        for(;;) {
            OSLockMutex(&ring_mutex);
            if(ring_fill[ring_cur]+n+1<=ring_bytes) {
                std::memcpy(ring[ring_cur]+ring_fill[ring_cur],line,n);ring[ring_cur][ring_fill[ring_cur]+n]='\n';ring_fill[ring_cur]+=n+1;
                OSUnlockMutex(&ring_mutex);
                return;
            }
            /* 0.4.1: a full ring (the report at a game's stop, thousands of
               lines) waits for the writer instead of dropping lines: physical
               85 lost the error message of a stop that way. 0.5.1 (round
               104): the writer writes it, not this thread (see writer_wake);
               lines are dropped after 2 s or while the writer is stuck. */
            const OSTime now=OSGetSystemTime();
            if(!full_since)full_since=now;
            if(n+1>ring_bytes || (!own && (writer_stuck(now) || now-full_since>=OSTime(OSSecondsToTicks(2))))) {
                ++ring_dropped;OSUnlockMutex(&ring_mutex);return;
            }
            OSUnlockMutex(&ring_mutex);
            if(own) {drain(false);continue;} /* the writer's own lines (thread dumps) */
            writer_wake=1;
            OSSleepTicks(OSMillisecondsToTicks(1));
        }
    }
#endif
    if (!logfile) return;
    bool failed=std::fprintf(logfile, "%s\n", line) < 0;
#ifdef MERCURYGX2_LOG_BATCH
    if(!failed && !log_batch)failed=std::fflush(logfile)!=0;
#else
    if(!failed)failed=std::fflush(logfile)!=0;
#endif
    if (failed) {
        // Desabilita gravação depois da primeira falha (ex.: SD removido).
        std::fclose(logfile);
        logfile = nullptr;
    }
}
}
bool storage_init(bool log) {
    // O CRT wut já monta o SD via devoptab; caminho libc validado no ScummVM.
    // Não montar/desmontar uma segunda vez um recurso pertencente ao runtime.
    const std::string root = MERCURYGX2_STORAGE_ROOT;
    if (!directory(root)) return false;
    for (const auto* name : {"bios", "games", "saves", "config", "logs", "covers"}) {
        if (!directory(root + "/" + name)) return false;
    }
#ifdef MERCURYGX2_LOG_WORKER
    guard_start(); /* 0.5.1 (round 104): with or without the log */
#endif
    if (!log) return true; /* 71: the diagnostic log is an option (off by default in the menu builds) */
#ifdef MERCURYGX2_LOG_ROTATE
    // Keep this run and the previous one only: diagnostic.log is the run in
    // progress, diagnostic.prev.log the one before it. If the rename fails for
    // any reason other than a missing file, keep appending as before.
    {
        const std::string current = root + "/logs/diagnostic.log", previous = root + "/logs/diagnostic.prev.log";
        struct stat existing{};
        if (stat(current.c_str(), &existing) == 0) {
            std::remove(previous.c_str());
            std::rename(current.c_str(), previous.c_str());
        }
    }
#endif
    logfile = open_log((root + "/logs/diagnostic.log").c_str());
    if (!logfile) return false;
    if (!WHBAddLogHandler(log_handler)) {
        std::fclose(logfile);
        logfile = nullptr;
        return false;
    }
#ifdef MERCURYGX2_LOG_WORKER
    writer_start();
#endif
    return true;
}
bool storage_log_ready() { return logfile != nullptr; }
bool storage_checkpoint() {
#ifdef MERCURYGX2_LOG_WORKER
    if(writer_live) {
        /* the writer owns the file. 0.5.1 (round 104): it syncs on request;
           this thread waits at most 2 s, and not at all while the writer is
           stuck on the SD card (the game thread never waits on the card) */
        if(OSGetCurrentThread()==&writer) {drain(true);return logfile!=nullptr;}
        const uint32_t ticket=__atomic_add_fetch(&sync_wanted,1u,__ATOMIC_ACQ_REL);
        writer_wake=1;
        const OSTime start=OSGetSystemTime();
        for(;;) {
            if(int32_t(__atomic_load_n(&sync_done,__ATOMIC_ACQUIRE)-ticket)>=0)break;
            const OSTime now=OSGetSystemTime();
            if(writer_stuck(now) || now-start>=OSTime(OSSecondsToTicks(2)))return false;
            OSSleepTicks(OSMillisecondsToTicks(1));
        }
        return logfile!=nullptr;
    }
#endif
    if(!logfile)return false;
    const bool flushed=std::fflush(logfile)==0 && fsync(fileno(logfile))==0;
    const bool closed=std::fclose(logfile)==0;
    logfile=nullptr;
    if(!flushed || !closed)return false;
    logfile=open_log(MERCURYGX2_STORAGE_ROOT "/logs/diagnostic.log");
    return logfile!=nullptr;
}
#ifdef MERCURYGX2_LOG_BATCH
void storage_log_batch(bool enabled) {log_batch=enabled;}
#endif
void storage_shutdown() {
#ifdef MERCURYGX2_LOG_WORKER
    guard_halt();
    writer_halt();
#endif
    WHBRemoveLogHandler(log_handler);
    if (logfile) { std::fclose(logfile); logfile = nullptr; }
}
}
#ifdef MERCURYGX2_USB_FAT
#include <fat.h>
#include <mocha/mocha.h>
#include <mocha/disc_interface.h>
#include <mocha/fsa.h>
#include <coreinit/ios.h>
#include <sys/iosupport.h>
namespace mercury {
namespace {
/* 0.5.1 (round 102): one raw device per USB port. libmocha's
   Mocha_usb_disc_interface opens only the first of /dev/usb01 and
   /dev/usb02 that exists, so a second drive was never seen. These two
   interfaces are the same calls (sdk/sources/libmocha/source/disc_interface.c:
   an unlocked /dev/fsa handle per device, FSAEx_Raw*Ex with 512-byte
   sectors), each bound to its own port. */
struct UsbPort {const char *device;IOSHandle fsa;int32_t fd;};
UsbPort usb_port[2]={{"/dev/usb01",-1,-1},{"/dev/usb02",-1,-1}};
template<int N> bool usb_startup() {
    UsbPort &p=usb_port[N];
    if(p.fd >= 0)return true;
    if(p.fsa < 0) {
        p.fsa=IOS_Open("/dev/fsa",IOS_OPEN_READWRITE);
        if(p.fsa < 0)return false;
        if(Mocha_UnlockFSClientEx(p.fsa)!=MOCHA_RESULT_SUCCESS) {IOS_Close(p.fsa);p.fsa=-1;return false;}
    }
    int32_t fd=-1;
    if(FSAEx_RawOpenEx(p.fsa,p.device,&fd)<0 || fd<0) {IOS_Close(p.fsa);p.fsa=-1;return false;}
    p.fd=fd;
    return true;
}
template<int N> bool usb_inserted() {return usb_port[N].fsa >= 0 && usb_port[N].fd >= 0;}
template<int N> bool usb_read(uint32_t sector,uint32_t count,void *buffer) {
    return usb_inserted<N>() && FSAEx_RawReadEx(usb_port[N].fsa,buffer,512,count,sector,usb_port[N].fd) >= 0;
}
template<int N> bool usb_write(uint32_t sector,uint32_t count,const void *buffer) {
    return usb_inserted<N>() && FSAEx_RawWriteEx(usb_port[N].fsa,buffer,512,count,sector,usb_port[N].fd) >= 0;
}
bool usb_clear() {return true;}
template<int N> bool usb_shutdown() {
    UsbPort &p=usb_port[N];
    if(p.fd >= 0 && p.fsa >= 0)FSAEx_RawCloseEx(p.fsa,p.fd);
    if(p.fsa >= 0)IOS_Close(p.fsa);
    p.fd=-1;p.fsa=-1;
    return true;
}
const DISC_INTERFACE usb_interface[2]={
    {DEVICE_TYPE_WII_U_USB,FEATURE_MEDIUM_CANREAD|FEATURE_MEDIUM_CANWRITE|FEATURE_WII_U_USB,
     usb_startup<0>,usb_inserted<0>,usb_read<0>,usb_write<0>,usb_clear,usb_shutdown<0>},
    {DEVICE_TYPE_WII_U_USB,FEATURE_MEDIUM_CANREAD|FEATURE_MEDIUM_CANWRITE|FEATURE_WII_U_USB,
     usb_startup<1>,usb_inserted<1>,usb_read<1>,usb_write<1>,usb_clear,usb_shutdown<1>}};
/* devoptab names in mount order: the first drive found keeps "usb:" (the
   0.4.0 name, whatever its port), a second one is "usb2:" */
const char *const usb_name[2]={"usb","usb2"};
const char *const usb_root_name[2]={"usb:/","usb2:/"};
bool usb_attempted,usb_library;
int usb_count;
int usb_port_of[2]={-1,-1};       // port mounted under usb_name[k]
char usb_status[96]="not attempted";
}
int storage_usb_mount(const char *roots[2]) {
    roots[0]=roots[1]=nullptr;
    if(usb_attempted) {for(int k=0;k<usb_count;++k)roots[k]=usb_root_name[k];return usb_count;}
    usb_attempted=true;
    /* fatMount takes an existing name as success: never claim a device a
       loader or plugin already registered. */
    if(FindDevice("usb:")>=0 || FindDevice("usb2:")>=0) {std::snprintf(usb_status,sizeof(usb_status),"usb: already owned by another driver");return 0;}
    if(Mocha_InitLibrary()!=MOCHA_RESULT_SUCCESS) {std::snprintf(usb_status,sizeof(usb_status),"Mocha unavailable");return 0;}
    usb_library=true;
    char ports[2][24];
    for(int port=0;port<2;++port) {
        /* first valid FAT partition, 4 cache pages of 64 sectors (128 KiB);
           never fatInitDefault: it would also try to take the SD card */
        const bool opened=usb_interface[port].startup();
        bool mounted=false;
        if(opened) {
            mounted=fatMount(usb_name[usb_count],&usb_interface[port],0,4,64);
            if(!mounted)usb_interface[port].shutdown(); /* fatMount can fail after opening the device */
        }
        std::snprintf(ports[port],sizeof(ports[port]),"%s",!opened?"none":mounted?usb_name[usb_count]:"no FAT32");
        if(mounted) {usb_port_of[usb_count]=port;roots[usb_count]=usb_root_name[usb_count];++usb_count;}
    }
    std::snprintf(usb_status,sizeof(usb_status),"drives=%d port1=%s port2=%s",usb_count,ports[0],ports[1]);
    if(!usb_count) {Mocha_DeInitLibrary();usb_library=false;}
    return usb_count;
}
const char *storage_usb_status() {return usb_status;}
void storage_usb_unmount() {
    for(int k=usb_count-1;k>=0;--k) {
        char name[8];
        std::snprintf(name,sizeof(name),"%s:",usb_name[k]);
        fatUnmount(name);
        usb_interface[usb_port_of[k]].shutdown();
        usb_port_of[k]=-1;
    }
    if(usb_count)std::snprintf(usb_status,sizeof(usb_status),"unmounted");
    usb_count=0;
    if(usb_library) {Mocha_DeInitLibrary();usb_library=false;}
}
} // namespace mercury
#endif
