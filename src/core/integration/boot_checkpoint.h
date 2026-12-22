// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef MERCURYGX2_BOOT_CHECKPOINTS
#ifdef __cplusplus
extern "C" {
#endif
/* Owning thread, ordinary executable code, never an audio/generated callback. */
void mgx_boot_checkpoint(const char *stage,uint32_t value);
/* 94: log every active thread (state, priority, core time, saved pc). */
void mgx_thread_dump(const char *why);
/* 0.5.1: 1 while the core stops (or the app exits): the log writer reports a
   checkpoint step that does not end within 2 s, with every thread. */
void mgx_stop_watch(int on);
/* 0.5.1: walk the app heap; 1 ok, 0 corrupted (logged with its neighbour),
   -1 no heap yet. quiet: log only a corruption. */
int mgx_heap_check(const char *when,int quiet);
#ifdef __cplusplus
}
#endif
#define MGX_BOOT_CHECKPOINT(stage,value) mgx_boot_checkpoint(stage,value)
#define MGX_STOP_WATCH(on) mgx_stop_watch(on)
#define MGX_HEAP_CHECK(when,quiet) ((void)mgx_heap_check(when,quiet))
#else
#define MGX_BOOT_CHECKPOINT(stage,value) ((void)0)
#define MGX_STOP_WATCH(on) ((void)0)
#define MGX_HEAP_CHECK(when,quiet) ((void)0)
#endif
