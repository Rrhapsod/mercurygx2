// SPDX-License-Identifier: GPL-2.0-only
#include "core/integration/boot_checkpoint.h"
#include "platform/wiiu/storage.h"
#include <whb/log.h>
extern "C" void mgx_boot_checkpoint(const char *stage,uint32_t value) {
    WHBLogPrintf("BOOT CHECKPOINT stage=%s value=%08lX",stage,static_cast<unsigned long>(value));
    mercury::storage_checkpoint();
}
