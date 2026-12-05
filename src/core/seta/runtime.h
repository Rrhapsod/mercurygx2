// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "sh2.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Isolated, single-owner PPC32 experiment. Numeric big-endian guest bus values.
 * No Saturn device emulation or SH2 cache emulation is implied by this bus. */
typedef struct {
 void *opaque;
 int (*read)(void *,u32,unsigned,u32 *);
 int (*write)(void *,u32,unsigned,u32);
 int (*fetch)(void *,u32,u16 *);
} SetaBus;
typedef struct {
 u32 compiled, published_bytes, invalidations, faults, fault_pc, fault_address;
} SetaStats;
/* RX capacity >= 4 MiB; publish receives aligned offset/length and must complete
 * RW -> copy -> RX/cache before returning. No generated code runs during it. */
int seta_open(void *rx,int (*publish)(u32,const void *,u32),SetaBus bus);
void seta_close(void);
#ifdef MERCURYGX2_FAST_RAM
/* Bind only the audited uncached map, with no memory observer/trace hooks.
 * Views live until close/reset; runtime invalidates compiled sources on writes. */
void seta_bind_ram(u8 *high,u8 *low,u8 *bios);
#endif
int seta_run(SH2 *cpu,unsigned cycles);
/* 0.4.1: code outside BIOS and work RAM (The House of the Dead runs functions
 * from VDP1 RAM). A block that would start there is not compiled: generation
 * returns the exit, the slice ends at that PC with seta_foreign set, and the
 * caller runs the rest of the slice on the interpreter. */
int seta_fetchable(u32 pc);
extern int seta_foreign;
void seta_invalidate(u32 address,unsigned bytes);
void seta_flush(void);
SetaStats seta_stats(void);
u32 seta_branch(uintptr_t destination,const u32 *word,unsigned link);
u32 seta_rx(const void *word);
int seta_publish(const void *start,unsigned bytes);
u32 *seta_code_buffer(void);
u32 *seta_block_table(void);
void seta_mark_source(u32 address,unsigned bytes);
u16 seta_fetch(u32 pc);
u32 seta_lookup(u32 pc,unsigned index);
void seta_clear_sources(void);
int seta_is_store(u16 op);
extern SH2 *sh_ctx;
#ifdef __cplusplus
}
#endif
