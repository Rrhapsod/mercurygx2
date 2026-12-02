// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
/* PC_SAMPLE (0.3.1): periodic alarm sampling the code the emulation core
 * runs (pc_sampler.cpp). start from the thread whose core is to be sampled;
 * report writes the totals and the busiest code buckets through out(). */
void mgx_pc_sampler_start(unsigned period_us);
void mgx_pc_sampler_stop(void);
void mgx_pc_sampler_report(void (*out)(const char *),const char *when);
#ifdef __cplusplus
}
#endif
