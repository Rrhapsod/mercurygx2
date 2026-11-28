// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Emulated microseconds, not host execution time. No I/O in SMPC callbacks. */
typedef struct {
    uint32_t requests, status_reports, peripheral_reports;
    uint32_t max_wait_us, last_report_line;
} MgxSmpcTiming;
MgxSmpcTiming mercury_smpc_timing(void);
#ifdef __cplusplus
}
#endif
