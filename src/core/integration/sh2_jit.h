// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MgxJitStats {
    unsigned ready,opcodes,bytes,core,error;
    uint64_t sampled_native,sampled_fallback;
} MgxJitStats;
void mgx_sh2_jit_configure(void);
void mgx_sh2_jit_stats(MgxJitStats *out);
/* Account only sampled execution; no IO/allocations or executable writes. */
void mgx_sh2_jit_account(unsigned opcode);
extern int mgx_sh2_jit_sampling;
#ifdef __cplusplus
}
#endif
