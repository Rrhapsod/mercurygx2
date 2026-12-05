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
 * (the link register: these are leaf routines), reported as "caller" lines. */
#include "pc_sampler.h"
#include <coreinit/alarm.h>
#include <coreinit/codegen.h>
#include <coreinit/context.h>
#include <coreinit/time.h>
#include <cstdio>
#include <cstring>

extern "C" void __rpx_start();

namespace {
constexpr unsigned bucket_shift=5,buckets=1u<<16; /* 2 MiB of code */
uint32_t hist[buckets],callers[buckets];
uint32_t leaf_lo[4],leaf_hi[4]; /* the copy routines (first 1 KiB of each) */
volatile uint32_t total,in_code,in_jit,other;
uint32_t code_base,jit_base,jit_end;
OSAlarm alarm;
bool running;

void sample(OSAlarm *,OSContext *ctx) {
    if(!ctx)return;
    const uint32_t pc=ctx->srr0;
    ++total;
    if(pc>=code_base) {
        const uint32_t k=(pc-code_base)>>bucket_shift;
        if(k<buckets) {
            ++hist[k];++in_code;
            for(unsigned f=0;f<4;++f)
                if(pc>=leaf_lo[f] && pc<leaf_hi[f]) {
                    const uint32_t lr=ctx->lr,c=(lr-code_base)>>bucket_shift;
                    if(lr>=code_base && c<buckets)++callers[c];
                    break;
                }
            return;
        }
    }
    if(pc>=jit_base && pc<jit_end) {++in_jit;return;}
    ++other;
}
}

extern "C" void mgx_pc_sampler_start(unsigned period_us) {
    /* every game starts from zero (quitting to the menu does not stop the alarm) */
    std::memset(hist,0,sizeof(hist));std::memset(callers,0,sizeof(callers));total=in_code=in_jit=other=0;
    if(running)return;
    code_base=(uint32_t)(uintptr_t)&__rpx_start & ~0xFFFFu;
    {
        const uintptr_t f[4]={(uintptr_t)&std::memcpy,(uintptr_t)&std::memset,(uintptr_t)&std::memmove,(uintptr_t)&std::memcmp};
        for(unsigned k=0;k<4;++k) {leaf_lo[k]=(uint32_t)f[k];leaf_hi[k]=(uint32_t)f[k]+1024;}
    }
    void *base=nullptr;uint32_t size=0;OSGetCodegenVirtAddrRange(&base,&size);jit_base=(uint32_t)(uintptr_t)base;jit_end=jit_base+size;
    std::memset(hist,0,sizeof(hist));total=in_code=in_jit=other=0;
    OSCreateAlarm(&alarm);
    const OSTime period=OSMicrosecondsToTicks(period_us?period_us:250);
    running=OSSetPeriodicAlarm(&alarm,OSGetTime()+period,period,sample)!=0;
}

extern "C" void mgx_pc_sampler_stop(void) {
    if(!running)return;
    OSCancelAlarm(&alarm);running=false;
}

extern "C" void mgx_pc_sampler_report(void (*out)(const char *),const char *when) {
    if(!out || !total)return;
    char line[256];
    std::snprintf(line,sizeof(line),"PC SAMPLE %s samples=%u code=%u jit=%u other=%u code_base=%08x jit=%08x-%08x",
                  when,(unsigned)total,(unsigned)in_code,(unsigned)in_jit,(unsigned)other,(unsigned)code_base,(unsigned)jit_base,(unsigned)jit_end);
    out(line);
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
}
