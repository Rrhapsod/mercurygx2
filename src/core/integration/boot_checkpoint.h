// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef MERCURYGX2_BOOT_CHECKPOINTS
#ifdef __cplusplus
extern "C" {
#endif
/* Owning thread, ordinary executable code, never an audio/generated callback. */
void mgx_boot_checkpoint(const char *stage,uint32_t value);
#ifdef __cplusplus
}
#endif
#define MGX_BOOT_CHECKPOINT(stage,value) mgx_boot_checkpoint(stage,value)
#else
#define MGX_BOOT_CHECKPOINT(stage,value) ((void)0)
#endif
