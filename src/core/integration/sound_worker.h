// SPDX-License-Identifier: GPL-2.0-only
/* One background thread for the Saturn sound side (SCSP + 68000), on a core
 * the emulation thread does not use. The owner posts one job at a time and
 * waits for it before touching any sound state; jobs never call back into the
 * owner's state. Hand-over by sequence counters (spin, then sleep when idle). */
#ifndef MERCURYGX2_SOUND_WORKER_H
#define MERCURYGX2_SOUND_WORKER_H
#ifdef __cplusplus
extern "C" {
#endif
typedef void (*MgxSoundWorkerJob)(void);
/* Returns 1 when the thread runs; 0: the caller runs its jobs inline. */
int mgx_sound_worker_start(MgxSoundWorkerJob job);
void mgx_sound_worker_stop(void);
void mgx_sound_worker_post(void);
void mgx_sound_worker_wait(void);
#ifdef MERCURYGX2_SOUND_PIPELINE
/* 110: several posted jobs may be pending; they run one at a time, in order.
 * wait() waits for all of them; wait_room(n) until fewer than n are pending.
 * mgx_sound_job_seq is the number (1, 2, ...) of the job being run. */
void mgx_sound_worker_wait_room(unsigned depth);
extern volatile unsigned mgx_sound_job_seq;
#endif
typedef struct {
   unsigned long long jobs, waits, sleeps; /* waits: the owner found the job unfinished */
   unsigned long long wait_us; /* owner time spent spinning in those waits */
   unsigned long long stolen;  /* 79 (SOUND_STEAL): jobs the owner ran itself because the worker had not started them */
   unsigned long long yielded; /* 108 (SOUND_YIELD): VDP1 lane commands that let a posted job run first */
   unsigned long long helper_ran; /* 109 (SOUND_HELPER): jobs run by the second worker */
   unsigned core, helper_core;
} MgxSoundWorkerStats;
void mgx_sound_worker_stats(MgxSoundWorkerStats *out);
#ifdef __cplusplus
}
#endif
#endif
