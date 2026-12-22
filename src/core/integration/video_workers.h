// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Synchronous group: main lane0 and two workers. Core/OS/GX2 ownership stays
 * on main. Calls return only after all lanes finish; no nested dispatch. */
typedef void (*MgxVideoJob)(void *context,unsigned lane);
typedef struct MgxVideoWorkersStats {
    uint64_t batches,worker_jobs;
    unsigned cores[3],workers;
} MgxVideoWorkersStats;
int mgx_video_workers_init(void);
void mgx_video_workers_shutdown(void);
/* 0.5.1: end the jobs in flight (core stop, before anything is freed). */
void mgx_video_workers_quiesce(void);
void mgx_video_parallel(MgxVideoJob job,void *context);
/* Physical scanline ranges have even boundaries, preserving both fields. */
void mgx_video_row_range(unsigned height,unsigned *begin,unsigned *end);
int mgx_video_parallel_active(void);
void mgx_video_workers_stats(MgxVideoWorkersStats *out);
#if defined(MERCURYGX2_VDP1_ASYNC) || defined(MERCURYGX2_VG_ASYNC)
/* One background job at a time (VDP1 command drawing), on its own thread at a
 * lower priority than the row workers, so a synchronous group is never held
 * behind it. Owner thread only. available() is false when there is no worker
 * (the caller then draws itself). join() returns once the job is complete and
 * reports whether it had to wait. Host only: MGX_VDP1_ASYNC=lazy runs the job
 * inside join(), the latest legal point, to prove every join site;
 * MGX_VDP1_ASYNC=jitter delays each job 0-20 ms so it overlaps the emulation. */
typedef void (*MgxAsyncJob)(void *context);
int mgx_async_available(void);
void mgx_async_submit(MgxAsyncJob job,void *context);
int mgx_async_join(void);
typedef struct MgxAsyncStats {uint64_t jobs,waited,lazy,busy_us;unsigned core;} MgxAsyncStats;
void mgx_async_stats(MgxAsyncStats *out);
/* Slot form (slot 0 = the calls above). VDP2_ASYNC adds slots 1 and 2 for the
 * two row halves; set_lane() is called by a job on its own thread. */
int mgx_async_available_slot(unsigned slot);
void mgx_async_submit_slot(unsigned slot,MgxAsyncJob job,void *context);
int mgx_async_join_slot(unsigned slot);
void mgx_async_set_lane(int lane);
void mgx_async_stats_slot(unsigned slot,MgxAsyncStats *out);
/* Two one-shot signals between the two VDP2 slots of a dispatch (VIDEO_PIPE),
 * reset by the owner before submitting: [0] = slot 2 finished composing,
 * [1] = slot 1 finished composing. lazy() is the host test mode, in which jobs
 * run one after the other inside joins (no cross-slot waits possible). */
/* Row split between the two VDP2 slots (1/256 of the height, owner, before a
 * dispatch) and the last job's working time of a slot (barrier waits excluded). */
void mgx_async_set_split(unsigned split);
/* Explicit row range for the calling slot or the owner (work chunks): while
 * on, row_range() returns it and parallel_active() is true. */
void mgx_async_set_rows(int on,unsigned begin,unsigned end);
unsigned mgx_async_last_us(unsigned slot);
/* 108 (VDP1_LANE_SPAN): last job's time from the owner's submission to its end. */
unsigned mgx_async_last_span_us(unsigned slot);
void mgx_async_barrier_reset(void);
void mgx_async_barrier_signal(int which);
void mgx_async_barrier_wait(int which);
int mgx_async_lazy(void);
/* Owner time blocked in async joins (microseconds, cumulative; CORE_LOAD). */
uint64_t mgx_async_owner_wait_us(void);
#endif
#ifdef __cplusplus
}
#endif
