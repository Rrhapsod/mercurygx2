// SPDX-License-Identifier: GPL-2.0-only
#pragma once
/* MercuryGX2: size of the Seta code arena in 32-bit words (compiler.c
 * DRC_CODE_SIZE, runtime.c code[], seta_core.c codegen arena). Upstream: 1M
 * words (4 MiB). MERCURYGX2_SETA_ARENA16 (round 107): 4M words (16 MiB) of
 * the console's 32 MiB codegen area. Burning Rangers published ~128 KiB of
 * blocks per frame and filled 4 MiB every ~30 frames; each fill clears every
 * table (HashClearAll, ~13 MiB of stores) and recompiles the working set. */
#ifdef MERCURYGX2_SETA_ARENA16
#define SETA_ARENA_WORDS (4u*1024u*1024u)
#else
#define SETA_ARENA_WORDS (1024u*1024u)
#endif
