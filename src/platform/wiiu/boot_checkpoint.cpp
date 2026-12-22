// SPDX-License-Identifier: GPL-2.0-only
#include "core/integration/boot_checkpoint.h"
#include "platform/wiiu/storage.h"
#include <whb/log.h>
#include <coreinit/thread.h>
#include <coreinit/memorymap.h>
#include <cstdio>
extern "C" void mgx_boot_checkpoint(const char *stage,uint32_t value) {
    WHBLogPrintf("BOOT CHECKPOINT stage=%s value=%08lX",stage,static_cast<unsigned long>(value));
#ifdef MERCURYGX2_LOG_WORKER
    mercury::watch_step(stage); /* 0.5.1: the stop watchdog times each step */
#endif
    mercury::storage_checkpoint();
#ifdef MERCURYGX2_LOG_WORKER
    mercury::watch_step(stage); /* the sync above is part of the step before */
#endif
}
/* 0.5.1 (round 103): between mgx_stop_watch(1) and (0) the log writer
   reports a step that does not end within 2 s (STOP STALL). */
extern "C" void mgx_stop_watch(int on) {
#ifdef MERCURYGX2_LOG_WORKER
    mercury::watch_guard=on?1u:0u;
#else
    (void)on;
#endif
}
/* 94: every active thread of the process (walked from the calling thread
 * through the active links), for a wait that does not end. core_ms grows
 * only while a thread runs: two dumps show which thread holds a core and
 * which never gets one; pc/lr are the saved context (stale for a thread
 * running on another core). Diagnostics only, the list is read unlocked. */
extern "C" void mgx_thread_dump(const char *why) {
    OSThread *t=OSGetCurrentThread();OSThreadLink link;
    for(unsigned n=0;n<128;++n) {
        OSGetActiveThreadLink(t,&link);
        if(!link.prev || link.prev->tag!=OS_THREAD_TAG)break;
        t=link.prev;
    }
    WHBLogPrintf("THREADS %s",why);
    for(unsigned n=0;t && n<128 && t->tag==OS_THREAD_TAG;++n) {
        const char *name=OSGetThreadName(t);
        WHBLogPrintf("THREAD id=%u name=%s state=%u prio=%ld attr=%02X suspend=%ld core_ms=%llu wakes=%llu mutex=%08lX pc=%08lX lr=%08lX",
            unsigned(t->id),name?name:"-",unsigned(t->state),long(t->priority),unsigned(t->attr),long(t->suspendCounter),
            static_cast<unsigned long long>(t->coreTimeConsumedNs/1000000u),static_cast<unsigned long long>(t->wakeCount),
            static_cast<unsigned long>(reinterpret_cast<uintptr_t>(t->mutex)),static_cast<unsigned long>(t->context.srr0),
            static_cast<unsigned long>(t->context.lr));
        /* 0.5.1: the return addresses saved on its stack (a thread that is
           not running: the frames of the call it waits in) */
        /* only a coherent stack range of mapped memory: system threads'
           stacks are not readable by the app (Cemu died reading one) */
        const uintptr_t lo=reinterpret_cast<uintptr_t>(t->stackEnd),hi=reinterpret_cast<uintptr_t>(t->stackStart);
        if(t->state!=OS_THREAD_STATE_RUNNING && hi>lo && hi-lo<=(16u<<20)) {
            uintptr_t sp=t->context.gpr[1];char chain[128];int used=0;chain[0]=0;
            for(unsigned f=0;f<8 && sp>=lo && sp+8<=hi && !(sp&3) && used<int(sizeof(chain))-10;++f) {
                if(!OSIsAddressValid(uint32_t(sp)) || !OSIsAddressValid(uint32_t(sp+4)))break;
                const uintptr_t next=*reinterpret_cast<const uint32_t *>(sp);
                if(next<=sp || next+8>hi || (next&3) || !OSIsAddressValid(uint32_t(next+4)))break;
                used+=std::snprintf(chain+used,sizeof(chain)-size_t(used),"%s%08lX",f?",":"",
                    static_cast<unsigned long>(*reinterpret_cast<const uint32_t *>(next+4)));
                sp=next;
            }
            if(used)WHBLogPrintf("THREAD id=%u calls=%s",unsigned(t->id),chain);
        }
        OSGetActiveThreadLink(t,&link);t=link.next;
    }
    mercury::storage_checkpoint();
}
/* 0.5.1 (round 103): walk of the app heap (newlib malloc, dlmalloc 2.6.4
 * chunks over the wut sbrk region in MEM2) under the malloc lock: sizes,
 * bounds, free-chunk links and footers, no two free neighbours, the top
 * chunk at the sbrk end. Physical 93 and 95 froze inside the frees of the
 * core stop with nothing logged; a corrupted heap is reported here with the
 * chunk before it (the block that wrote past its end), when it first
 * appears. Bounded: at most 4 million chunks. */
#include <reent.h>
#include <unistd.h>
#include <cstdint>
extern "C" {
extern char *__malloc_sbrk_base;
extern void *__malloc_av_[];
void __malloc_lock(struct _reent *);
void __malloc_unlock(struct _reent *);
}
namespace {
struct Chunk {uint32_t prev_size,size;uint32_t fd,bk;};
const Chunk *at(uintptr_t p) {return reinterpret_cast<const Chunk *>(p);}
unsigned heap_bad_reports;
}
extern "C" int mgx_heap_check(const char *when,int quiet) {
    struct {const char *bad;uintptr_t p,prev;uint32_t raw,prev_raw,around[8],prev_data[8];unsigned chunks,used,free_n;uint32_t used_bytes,free_bytes;
            uintptr_t first,top,top_end,brk;bool fence;} r{};
    __malloc_lock(_REENT);
    char *const base=__malloc_sbrk_base;
    if(base==reinterpret_cast<char *>(-1)) {__malloc_unlock(_REENT);return -1;}
    const uintptr_t bins_lo=reinterpret_cast<uintptr_t>(__malloc_av_)-8,bins_hi=reinterpret_cast<uintptr_t>(__malloc_av_)+258*4;
    r.brk=reinterpret_cast<uintptr_t>(sbrk(0));
    r.first=(reinterpret_cast<uintptr_t>(base)+7u)&~uintptr_t(7);
    r.top=reinterpret_cast<uintptr_t>(__malloc_av_[2]);
    auto link_ok=[&](uint32_t v) {return (v>=r.first && v<r.top && !(v&7)) || (v>=bins_lo && v<bins_hi);};
    if(r.top<r.first || r.top+16>r.brk) r.bad="top chunk outside the heap";
    else {
        r.top_end=r.top+(at(r.top)->size&~3u);
        uintptr_t p=r.first,prev=0;bool prev_free=false;
        while(p!=r.top) {
            if(++r.chunks>4000000u) {r.bad="too many chunks";break;}
            const uint32_t raw=at(p)->size,sz=raw&~3u;
            if(sz==4) {r.fence=true;break;} /* fencepost of a foreign sbrk: stop here */
            if(sz<16 || (sz&7) || p+sz>r.top) {r.bad="chunk size";r.p=p;r.raw=raw;r.prev=prev;break;}
            const uintptr_t next=p+sz;
            if(at(next)->size&1u) {++r.used;r.used_bytes+=sz;prev_free=false;}
            else {
                ++r.free_n;r.free_bytes+=sz;
                if(prev_free) {r.bad="two free neighbours";r.p=p;r.raw=raw;r.prev=prev;break;}
                if(!link_ok(at(p)->fd) || !link_ok(at(p)->bk)) {r.bad="free chunk links";r.p=p;r.raw=raw;r.prev=prev;break;}
                if(at(next)->prev_size!=sz) {r.bad="free chunk footer";r.p=p;r.raw=raw;r.prev=prev;break;}
                prev_free=true;
            }
            prev=p;p=next;
        }
        if(!r.bad && !r.fence && r.top_end!=r.brk) r.bad="top chunk does not end at the sbrk end";
    }
    if(r.bad && r.p) {
        for(unsigned k=0;k<8;++k)r.around[k]=reinterpret_cast<const uint32_t *>(r.p-16)[k];
        if(r.prev) {r.prev_raw=at(r.prev)->size;for(unsigned k=0;k<8;++k)r.prev_data[k]=reinterpret_cast<const uint32_t *>(r.prev+8)[k];}
    }
    __malloc_unlock(_REENT);
    if(!r.bad) {
        if(!quiet)WHBLogPrintf("HEAP CHECK when=%s ok chunks=%u used=%u used_kib=%u free=%u free_kib=%u top_kib=%u%s",when,r.chunks,r.used,
            unsigned(r.used_bytes>>10),r.free_n,unsigned(r.free_bytes>>10),unsigned((r.top_end-r.top)>>10),r.fence?" fence":"");
        return 1;
    }
    if(quiet && heap_bad_reports>=4)return 0;
    ++heap_bad_reports;
    WHBLogPrintf("HEAP BAD when=%s reason=%s chunk=%08lX size=%08lX prev=%08lX prev_size=%08lX chunks=%u top=%08lX brk=%08lX",when,r.bad,
        static_cast<unsigned long>(r.p),static_cast<unsigned long>(r.raw),static_cast<unsigned long>(r.prev),static_cast<unsigned long>(r.prev_raw),r.chunks,
        static_cast<unsigned long>(r.top),static_cast<unsigned long>(r.brk));
    WHBLogPrintf("HEAP BAD around chunk-16: %08lX %08lX %08lX %08lX | %08lX %08lX %08lX %08lX",
        static_cast<unsigned long>(r.around[0]),static_cast<unsigned long>(r.around[1]),static_cast<unsigned long>(r.around[2]),static_cast<unsigned long>(r.around[3]),
        static_cast<unsigned long>(r.around[4]),static_cast<unsigned long>(r.around[5]),static_cast<unsigned long>(r.around[6]),static_cast<unsigned long>(r.around[7]));
    WHBLogPrintf("HEAP BAD prev data: %08lX %08lX %08lX %08lX %08lX %08lX %08lX %08lX",
        static_cast<unsigned long>(r.prev_data[0]),static_cast<unsigned long>(r.prev_data[1]),static_cast<unsigned long>(r.prev_data[2]),static_cast<unsigned long>(r.prev_data[3]),
        static_cast<unsigned long>(r.prev_data[4]),static_cast<unsigned long>(r.prev_data[5]),static_cast<unsigned long>(r.prev_data[6]),static_cast<unsigned long>(r.prev_data[7]));
    mercury::storage_checkpoint();
    return 0;
}
