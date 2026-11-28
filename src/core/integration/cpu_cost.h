// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum MgxCpuCostId { MGX_COST_BODY, MGX_COST_LOOKUP, MGX_COST_SOURCE,
    MGX_COST_FETCH, MGX_COST_MEMORY, MGX_COST_COMPILE, MGX_COST_RW,
    MGX_COST_COPY_DC, MGX_COST_RX, MGX_COST_IC, MGX_COST_FALLBACK, MGX_COST_COUNT };
typedef struct MgxCpuCostWindow {
    uint64_t ticks[2][MGX_COST_COUNT], calls[2][MGX_COST_COUNT];
    uint64_t root_ticks[2], reads, frames;
    unsigned invalid, aborted;
} MgxCpuCostWindow;
#ifdef MERCURYGX2_CPU_COST
extern int mgx_cpu_cost_active;
void mgx_cpu_cost_configure(uint64_t (*clock_now)(void));
int mgx_cpu_cost_enable(int enabled);
void mgx_cpu_cost_frame_begin(uint64_t frame);
void mgx_cpu_cost_frame_end(int abort_frame);
int mgx_cpu_cost_take(MgxCpuCostWindow *out);
unsigned mgx_cpu_cost_enter(unsigned id, unsigned cpu);
void mgx_cpu_cost_leave(unsigned token);
/* Empty nested scope measurement outside emulation. Raw ticks, no subtraction. */
uint64_t mgx_cpu_cost_calibrate(unsigned pairs);
typedef struct MgxCpuCostScope { unsigned token; } MgxCpuCostScope;
static inline void mgx_cpu_cost_cleanup(MgxCpuCostScope *s) {
    if(s->token)mgx_cpu_cost_leave(s->token);
}
#define MGX_COST_JOIN_(a,b) a##b
#define MGX_COST_JOIN(a,b) MGX_COST_JOIN_(a,b)
#define MGX_COST_SCOPE_(id,cpu) MgxCpuCostScope MGX_COST_JOIN(mgx_cost_,__LINE__) \
    __attribute__((cleanup(mgx_cpu_cost_cleanup))) = { \
    mgx_cpu_cost_active ? mgx_cpu_cost_enter((id),(cpu)) : 0 }
#define MGX_COST_SCOPE(id) MGX_COST_SCOPE_((id),2)
#define MGX_COST_ROOT(cpu) MGX_COST_SCOPE_(MGX_COST_BODY,(cpu))
#else
#define MGX_COST_SCOPE(id) ((void)0)
#define MGX_COST_ROOT(cpu) ((void)0)
#endif
#ifdef __cplusplus
}
#endif
