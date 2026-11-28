// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void mgx_seta_configure(void);
int mgx_seta_select(int enabled);
int mgx_seta_selected(void);
void mgx_seta_notify(uint32_t address,unsigned bytes);
typedef struct {
 unsigned ready,error,core,compiled,published_bytes,invalidations,faults;
 unsigned fault_pc,fault_address;
 uint64_t slices[2],cycles[2],interrupts[2],sleeps[2];
} MgxSetaStats;
void mgx_seta_stats(MgxSetaStats *);
#ifdef MERCURYGX2_SETA_FASTPATH
void mgx_seta_fastpath_stats(uint64_t out[3]); /* accesses still served by C: lookups, reads, writes */
#ifdef MERCURYGX2_SETA_LINKS
void mgx_seta_links_stats(uint64_t out[3]); /* direct branches, veneer branches, device reads routed in assembly */
#endif
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
/* Fold `dt Rn; bf` countdown loops at slice start (see delay_loop.h). Select
 * only while no core is open. Counts are per CPU: master, slave. */
int mgx_seta_delay_loops(int enabled);
int mgx_seta_delay_loops_enabled(void);
void mgx_seta_delay_stats(uint64_t folds[2],uint64_t iterations[2]);
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
/* Consume the rest of a slice that starts in an idle loop (idle_loop.h):
 * folds (checked), cached (state and read values unchanged), checks run. */
int mgx_seta_idle_loops(int enabled);
int mgx_seta_idle_loops_enabled(void);
void mgx_seta_idle_stats(uint64_t folds[2],uint64_t cached[2],uint64_t checks[2]);
#endif
#ifdef MERCURYGX2_POLL_LOOPS
/* Consume the rest of a slice that starts in a pure poll loop (seta_core.c).
 * Select only while no core is open. Folds per CPU: master, slave. */
int mgx_seta_poll_loops(int enabled);
int mgx_seta_poll_loops_enabled(void);
void mgx_seta_poll_stats(uint64_t folds[2]);
#endif
#ifdef MERCURYGX2_SETA_LDC_IRQ
/* LDC Rm,SR / LDC.L @Rm+,SR end the block and a pending interrupt the new
 * mask admits is taken there. Select only while no core is open (default on). */
int mgx_seta_ldc_irq(int enabled);
int mgx_seta_ldc_irq_enabled(void);
void mgx_seta_ldc_irq_stats(uint64_t out[2]); /* interrupts taken right after LDC ...,SR, master/slave */
#endif
#ifdef __cplusplus
}
#endif
