// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstddef>
#include <cstdint>
namespace mercury {
// RGBA bytes -> GX2 RGBA8 native words. Nearest sampling, centered 4:3 display.
// The caller owns both buffers and waits for GPU completion before rewriting.
bool scale_saturn_rgba(uint32_t *dst,unsigned width,unsigned height,unsigned pitch,
                      const uint8_t *src,unsigned sw,unsigned sh);
}
