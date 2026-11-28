// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
/* Countdown delay loop of two instructions:
 *     L:   dt Rn        (Rn-=1, T=(Rn==0), 1 cycle)
 *          bf L         (taken while T==0: 3 cycles; no delay slot)
 * The instructions only change Rn and T, read no memory and write none, so n
 * taken iterations are Rn-=n, T=0 and 4n cycles. Both executors account these
 * cycles the same way (interpreter: 1+3; Seta block [dt,bf]: curr_cycles=4)
 * and start an iteration only while the slice budget is not yet reached.
 *
 * Only iterations which END at or before the budget are folded, and never the
 * last one (whose bf is not taken). Each such iteration would have started
 * below the budget and run completely, so the state after folding is exactly
 * the state the executor reaches at that point; it then continues from L with
 * its own rules for the remaining partial or final iteration.
 *
 * dt/bf: the opcodes at pc and pc+2. Returns the iterations folded (0: not this
 * loop or nothing fits); the caller clears T when the result is nonzero.
 */
static inline uint32_t mgx_delay_loop_fold(uint16_t dt,uint16_t bf,uint32_t registers[16],uint32_t *cycles,uint32_t budget) {
    if((dt&0xf0ffu)!=0x4010u || bf!=0x8bfdu || *cycles>=budget)return 0;
    uint32_t *rn=&registers[(dt>>8)&15u];
    /* Rn==0 wraps: 2^32 iterations in all, 2^32-1 of them taken. */
    const uint64_t taken=(*rn?(uint64_t)*rn:UINT64_C(0x100000000))-1u;
    const uint64_t fit=(budget-*cycles)/4u;
    const uint64_t n=taken<fit?taken:fit;
    if(!n)return 0;
    *rn-=(uint32_t)n;*cycles+=(uint32_t)n*4u;
    return (uint32_t)n;
}
