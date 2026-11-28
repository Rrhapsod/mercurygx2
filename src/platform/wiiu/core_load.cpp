// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2: how busy each Wii U core is with this app's work.
 * 68 summed coreTimeConsumedNs of the app's threads: the console does not
 * keep it for them (always 0). 69: every worker times its own jobs and adds
 * the microseconds to a counter of its core (one counter per thread, written
 * only by that thread; 32-bit, the reader takes differences modulo 2^32).
 * The owner thread's core is reported by the caller (wall time minus waits).
 * Nothing spins: an earlier lowest-priority "idle meter" thread per core
 * stalled the Cemu bench. System threads are not counted. */
#include "core_load.h"
namespace {
struct Counter {volatile uint32_t us;unsigned core;bool used;};
Counter counters[16];
volatile unsigned count;
}
extern "C" int mgx_core_load_start() {return 1;}
extern "C" void mgx_core_load_stop() {}
/* Kept for the 68 call sites: registration alone measures nothing now. */
extern "C" void mgx_core_load_register(void *,unsigned) {}
extern "C" void mgx_core_load_unregister(void *) {}
extern "C" volatile uint32_t *mgx_core_load_counter(unsigned core) {
    if(core>2 || count>=16)return nullptr;
    Counter &c=counters[count];c.us=0;c.core=core;c.used=true;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    ++count;
    return &c.us;
}
extern "C" void mgx_core_load_work_us(uint32_t out[3]) {
    out[0]=out[1]=out[2]=0;
    const unsigned n=count;
    for(unsigned k=0;k<n;++k)out[counters[k].core]+=counters[k].us;
}
