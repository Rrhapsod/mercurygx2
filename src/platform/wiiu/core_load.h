// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Work time per core of the app's worker threads (core_load.cpp). A worker
 * asks once for a counter of the core it is pinned to (any thread, not
 * concurrently with another request: thread start-up is serial) and adds the
 * microseconds of each job; work_us() sums them per core, cumulative modulo
 * 2^32. register/unregister remain as no-ops for older call sites. */
int mgx_core_load_start(void);
void mgx_core_load_stop(void);
void mgx_core_load_register(void *thread,unsigned core);
void mgx_core_load_unregister(void *thread);
volatile uint32_t *mgx_core_load_counter(unsigned core);
void mgx_core_load_work_us(uint32_t out[3]);
#ifdef __cplusplus
}
#endif
