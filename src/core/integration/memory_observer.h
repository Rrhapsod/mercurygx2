// SPDX-License-Identifier: GPL-2.0-only
#ifndef MGX_MEMORY_OBSERVER_H
#define MGX_MEMORY_OBSERVER_H
/* Disabled builds contain no calls, argument evaluation or version storage. */
#ifdef MERCURYGX2_MEMORY_OBSERVER
#include "memory_versions.h"
#ifdef __cplusplus
extern "C" {
#endif
enum MgxObservedMemory {
    MGX_MEM_BIOS, MGX_MEM_HIGH, MGX_MEM_LOW, MGX_MEM_CART,
    MGX_MEM_VDP2, MGX_MEM_CRAM, MGX_MEM_MASTER_CACHE, MGX_MEM_SLAVE_CACHE,
    MGX_MEM_MASTER_DATA, MGX_MEM_SLAVE_DATA, MGX_MEM_COUNT
};
#ifdef MERCURYGX2_SOURCE_CACHE
/* Any way in a set can become the first matching way. Invalidate the SET,
 * not just the previously selected line (address-array duplicate tags). */
typedef struct MgxCacheEpochs {
    MgxMemoryVersions *domain;
    uint32_t set[64];
    /* Process-lifetime clock: assign a fresh stamp only to affected sets.
     * Never reset on bind; exhaustion permanently withdraws this CPU source. */
    uint32_t serial;
} MgxCacheEpochs;
extern MgxCacheEpochs mgx_memory_cache_epochs[2];
#endif
void mgx_memory_observer_start(unsigned cart_mib);
void mgx_memory_observer_stop(void);
void mgx_memory_observer_write(const void *, size_t);
void mgx_memory_observer_forget(const void *);
MgxMemoryVersions *mgx_memory_observer_domain(unsigned);
#define MGX_MEMORY_WRITE(p,n) mgx_memory_observer_write((p),(n))
#define MGX_MEMORY_FORGET(p) mgx_memory_observer_forget(p)
#define MGX_MEMORY_START(cart) mgx_memory_observer_start(cart)
#define MGX_MEMORY_STOP() mgx_memory_observer_stop()
#ifdef __cplusplus
}
#endif
#else
#define MGX_MEMORY_WRITE(p,n) ((void)0)
#define MGX_MEMORY_FORGET(p) ((void)0)
#define MGX_MEMORY_START(cart) ((void)0)
#define MGX_MEMORY_STOP() ((void)0)
#endif
#endif
