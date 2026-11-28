// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "types.h"
/* Kept out of runtime.h so compiler.o, which includes it, stays byte-identical. */
void seta_fastpath_stats(u64 out[3]); /* accesses still served by C: lookups, reads, writes */
#ifdef MERCURYGX2_SETA_DEVICE_READ
/* Optional shorter route for aligned reads the assembly did not serve: the
 * integration reads the bus directly instead of going through SetaBus.read.
 * Each hook must return exactly what the bus read of that width returns. */
void seta_fastpath_device_reads(u8 (*read8)(u32),u16 (*read16)(u32),u32 (*read32)(u32));
#endif
#ifdef MERCURYGX2_SETA_LINKS
#ifndef MERCURYGX2_SETA_DEVICE_READ
#error SETA_LINKS routes device reads exactly as SETA_DEVICE_READ does
#endif
/* jit_code.S reads this at fixed offsets; index 0/1/2 = byte/word/long.
 * While ctx is set (only around seta_run), an aligned area 0/1/5 read the
 * RAM path did not serve goes straight to list[w][(a>>16)&0xFFF](ctx,a) if the
 * installed read (*full[w], read at every access) is nocache[w]: the same test
 * and call as the integration's device read. Otherwise the C route. */
typedef struct {u32 ctx,full[3],nocache[3],list[3],direct_reads;} SetaDeviceRoute;
extern SetaDeviceRoute seta_route;
/* Generated code reads work RAM through this table: per 1MiB page of the SH2
 * address space, host base minus page address, 0 = not plain work RAM (BIOS,
 * devices, unbound views) -> the ordinary sh2_Read entries. */
extern u32 seta_read_base[4096];
void seta_links_stats(u64 out[3]); /* direct branches, veneer branches, device reads routed in assembly */
#endif
