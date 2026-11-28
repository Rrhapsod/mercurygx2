// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void *mgx_jit_arena_open(size_t bytes,unsigned *core);
int mgx_jit_arena_publish(void);
int mgx_jit_arena_close(void);
/* Owning codegen core, called from ordinary executable memory only, while no
 * arena function is running. Range is cache-line aligned and bounded. Failure
 * forbids further generated-code execution until cleanup/recovery. */
int mgx_jit_arena_write(size_t offset,const void *source,size_t bytes);
/* After publish, before the arena is used: runs a 3-instruction function
 * written at offset 0 on a thread of `core`, with ISI/DSI/program exception
 * handlers on that thread. 1 = it ran and returned the expected value,
 * 0 = fault or wrong value (generated code must stay on the codegen core). */
int mgx_jit_arena_xcore_probe(unsigned core);
/* Any core, while no arena write is in progress: discard this core's
 * instruction cache lines of [offset,offset+bytes) (code written since the
 * caller last ran generated code). */
void mgx_jit_arena_exec_sync(size_t offset,size_t bytes);
#ifdef __cplusplus
}
#endif
