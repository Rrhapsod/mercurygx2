// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 0.3.1 (candidate 83): where the emulation core spends its time
 * on the console. A periodic alarm on the emulation core (set from the owner
 * thread, so it fires there) records the program counter of the code it
 * interrupted: app code in 32-byte buckets, generated SH-2 code and anything
 * else as totals. The diagnostic log gets the busiest buckets at each pause
 * and when a game stops; addresses are printed relative to the start of the
 * code, so they read directly against the ELF symbols (link base 0x02000000).
 * Only with the diagnostic log on. The callback only increments counters.
 * 0.4.1: samples inside memcpy/memset/memmove/memcmp also count their caller
 * (the link register: these are leaf routines), reported as "caller" lines.
 * 0.5.1 (round 112): cores 0 and 2 too (the sound worker, the VDP1 lanes and
 * the VDP2 describe jobs run there): an alarm is set on each from a short
 * thread pinned to that core; their lines read "PC SAMPLE <when>.core0" and
 * "<when>.core2". "other" there includes the idle time of the core.
 * 0.5.1 (round 115): the round-113 bookkeeping of "other" samples (thread,
 * return address, top address bits) is removed again: candidates 107 and
 * 108 froze in Burning Rangers with core 2 no longer taking interrupts, and
 * this alarm callback is the app's only code that runs at interrupt level.
 * The callback is back to 106's work plus the last PC per core. */
#include "pc_sampler.h"
#include <coreinit/alarm.h>
#include <coreinit/codegen.h>
#include <coreinit/context.h>
#include <coreinit/core.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdio>
#include <cstring>

extern "C" void __rpx_start();

namespace {
constexpr unsigned bucket_shift=5,buckets=1u<<16; /* 2 MiB of code */
struct Core {
    uint32_t hist[buckets],callers[buckets];
    volatile uint32_t total,in_code,in_jit,other;
    volatile uint32_t last_pc,last_ticks; /* 0.5.1 (round 114): for the guard report of every core */
    OSAlarm alarm;
    bool running;
};
Core cores[3];
unsigned owner_core=1;
uint32_t leaf_lo[4],leaf_hi[4]; /* the copy routines (first 1 KiB of each) */
volatile uint32_t last_pc,last_lr,ticks; /* 0.5.1 (round 103): read by the stop watchdog (owner core) */
uint32_t code_base,jit_base,jit_end;
OSTime period;

void sample(OSAlarm *alarm,OSContext *ctx) {
    if(!ctx)return;
    Core *const c=static_cast<Core *>(OSGetAlarmUserData(alarm));
    const uint32_t pc=ctx->srr0;
    if(c==&cores[owner_core]) {last_pc=pc;last_lr=ctx->lr;++ticks;}
    c->last_pc=pc;++c->last_ticks;
    ++c->total;
    if(pc>=code_base) {
        const uint32_t k=(pc-code_base)>>bucket_shift;
        if(k<buckets) {
            ++c->hist[k];++c->in_code;
            for(unsigned f=0;f<4;++f)
                if(pc>=leaf_lo[f] && pc<leaf_hi[f]) {
                    const uint32_t lr=ctx->lr,b=(lr-code_base)>>bucket_shift;
                    if(lr>=code_base && b<buckets)++c->callers[b];
                    break;
                }
            return;
        }
    }
    if(pc>=jit_base && pc<jit_end) {++c->in_jit;return;}
    ++c->other;
}
/* alarms fire on the core they were set on */
void set_here(Core *c) {
    OSCreateAlarm(&c->alarm);
    OSSetAlarmUserData(&c->alarm,c);
    c->running=OSSetPeriodicAlarm(&c->alarm,OSGetTime()+period,period,sample)!=0;
}
OSThread setter;
alignas(16) uint8_t setter_stack[16*1024];
int setter_entry(int core,const char **) {set_here(&cores[core]);return 0;}
}

extern "C" void mgx_pc_sampler_start(unsigned period_us) {
    /* every game starts from zero (quitting to the menu does not stop the alarms) */
    for(Core &c:cores) {
        std::memset(c.hist,0,sizeof(c.hist));std::memset(c.callers,0,sizeof(c.callers));c.total=c.in_code=c.in_jit=c.other=0;
    }
    owner_core=OSGetCoreId();
    if(owner_core>2)owner_core=1;
    if(cores[owner_core].running)return;
    code_base=(uint32_t)(uintptr_t)&__rpx_start & ~0xFFFFu;
    {
        const uintptr_t f[4]={(uintptr_t)&std::memcpy,(uintptr_t)&std::memset,(uintptr_t)&std::memmove,(uintptr_t)&std::memcmp};
        for(unsigned k=0;k<4;++k) {leaf_lo[k]=(uint32_t)f[k];leaf_hi[k]=(uint32_t)f[k]+1024;}
    }
    void *base=nullptr;uint32_t size=0;OSGetCodegenVirtAddrRange(&base,&size);jit_base=(uint32_t)(uintptr_t)base;jit_end=jit_base+size;
    period=OSMicrosecondsToTicks(period_us?period_us:250);
    set_here(&cores[owner_core]);
    for(unsigned k=0;k<3;++k) {
        if(k==owner_core || cores[k].running)continue;
        if(!OSCreateThread(&setter,reinterpret_cast<OSThreadEntryPointFn>(setter_entry),(int32_t)k,nullptr,setter_stack+sizeof(setter_stack),sizeof(setter_stack),
                           OSGetThreadPriority(OSGetCurrentThread()),static_cast<OSThreadAttributes>(1u<<k)))continue;
        OSResumeThread(&setter);
        int code=0;OSJoinThread(&setter,&code);
    }
}

extern "C" void mgx_pc_sampler_stop(void) {
    for(Core &c:cores)if(c.running) {OSCancelAlarm(&c.alarm);c.running=false;}
}

/* 0.5.1 (round 103): the code the sampled core ran at the last sample and
   the number of samples since the start (never reset). A wait that does not
   end shows where the emulation thread is; samples that stop counting mean
   that core no longer takes interrupts. */
extern "C" void mgx_pc_sampler_last(uint32_t out[3]) {out[0]=ticks;out[1]=last_pc;out[2]=last_lr;}
/* 0.5.1 (round 114): the same for any core (samples, code): physical 107
   froze with every thread of core 2 ready and none running, the log writer
   there included; this shows whether that core still takes interrupts and
   what it runs */
extern "C" void mgx_pc_sampler_core_last(unsigned core,uint32_t out[2]) {
    if(core>2) {out[0]=out[1]=0;return;}
    out[0]=cores[core].last_ticks;out[1]=cores[core].last_pc;
}

namespace {
void report_core(void (*out)(const char *),const char *when,Core &c) {
    if(!c.total)return;
    char line[256];
    std::snprintf(line,sizeof(line),"PC SAMPLE %s samples=%u code=%u jit=%u other=%u code_base=%08x jit=%08x-%08x",
                  when,(unsigned)c.total,(unsigned)c.in_code,(unsigned)c.in_jit,(unsigned)c.other,(unsigned)code_base,(unsigned)jit_base,(unsigned)jit_end);
    out(line);
    const uint32_t total=c.total;
    uint32_t *const hist=c.hist,*const callers=c.callers;
    /* the 40 busiest buckets, as code offsets (ELF address = 0x02000000 + offset) */
    static uint32_t taken[40],counts[40];unsigned n=0;
    for(;n<40;++n) {
        uint32_t best=0,count=0;
        for(uint32_t k=0;k<buckets;++k)if(hist[k]>count) {best=k;count=hist[k];}
        if(!count)break;
        taken[n]=best;counts[n]=count;hist[best]=0; /* restored below */
        std::snprintf(line,sizeof(line),"PC SAMPLE %s top=%u offset=%06x count=%u pct=%u.%u",when,n,
                      (unsigned)(best<<bucket_shift),(unsigned)count,(unsigned)(count*100/total),(unsigned)(count*1000/total%10));
        out(line);
    }
    for(unsigned j=0;j<n;++j)hist[taken[j]]+=counts[j];
    /* callers of the copy routines: the 20 busiest return-address buckets */
    for(n=0;n<20;++n) {
        uint32_t best=0,count=0;
        for(uint32_t k=0;k<buckets;++k)if(callers[k]>count) {best=k;count=callers[k];}
        if(!count)break;
        taken[n]=best;counts[n]=count;callers[best]=0;
        std::snprintf(line,sizeof(line),"PC SAMPLE %s caller=%u offset=%06x count=%u pct=%u.%u",when,n,
                      (unsigned)(best<<bucket_shift),(unsigned)count,(unsigned)(count*100/total),(unsigned)(count*1000/total%10));
        out(line);
    }
    for(unsigned j=0;j<n;++j)callers[taken[j]]+=counts[j];
    /* 0.5.1 (round 112): the 40 busiest 1 KiB regions (sums of 32 buckets),
       so code whose samples are spread over many buckets shows up too */
    static uint32_t region[buckets>>5];
    for(uint32_t k=0;k<(buckets>>5);++k) {uint32_t sum=0;for(uint32_t j=0;j<32;++j)sum+=hist[(k<<5)+j];region[k]=sum;}
    for(n=0;n<40;++n) {
        uint32_t best=0,count=0;
        for(uint32_t k=0;k<(buckets>>5);++k)if(region[k]>count) {best=k;count=region[k];}
        if(!count)break;
        region[best]=0;
        std::snprintf(line,sizeof(line),"PC SAMPLE %s region=%u offset=%06x count=%u pct=%u.%u",when,n,
                      (unsigned)(best<<(bucket_shift+5)),(unsigned)count,(unsigned)(count*100/total),(unsigned)(count*1000/total%10));
        out(line);
    }
}
}

extern "C" void mgx_pc_sampler_report(void (*out)(const char *),const char *when) {
    if(!out)return;
    report_core(out,when,cores[owner_core]); /* the owner's lines keep their old label */
    for(unsigned k=0;k<3;++k) {
        if(k==owner_core)continue;
        char label[48];std::snprintf(label,sizeof(label),"%s.core%u",when,k);
        report_core(out,label,cores[k]);
    }
}
