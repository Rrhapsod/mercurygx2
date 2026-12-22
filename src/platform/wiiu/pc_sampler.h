// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* PC_SAMPLE (0.3.1): periodic alarm sampling the code the emulation core
 * runs (pc_sampler.cpp). start from the thread whose core is to be sampled;
 * report writes the totals and the busiest code buckets through out(). */
void mgx_pc_sampler_start(unsigned period_us);
void mgx_pc_sampler_stop(void);
void mgx_pc_sampler_report(void (*out)(const char *),const char *when);
/* samples taken (never reset), last sampled pc and lr */
void mgx_pc_sampler_last(uint32_t out[3]);
#ifdef __cplusplus
}
#endif
