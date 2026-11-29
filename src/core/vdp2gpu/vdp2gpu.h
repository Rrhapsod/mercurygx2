/* SPDX-License-Identifier: GPL-2.0-or-later
 * VDP2 on the GPU: one image = one packet (descriptor table + word copies of
 * VDP2 VRAM, color RAM and the VDP1 front framebuffer). The core fills it at
 * VBLANK-OUT (vidsoft describe pass) and completes it at VBLANK-IN (Titan
 * compositor header); the backend (GX2 on the Wii U, the C reference model on
 * the host) draws it. Word tables hold the big-endian value of each 4 bytes,
 * which on the Wii U is the raw memory. */
#ifndef VDP2GPU_H
#define VDP2GPU_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct MgxVgPacket {
   uint32_t *desc;   /* VG_DESC_WORDS */
   uint32_t *vram;   /* VG_VRAM_WORDS */
   uint32_t *cram;   /* VG_CRAM_WORDS */
   uint32_t *fb;     /* VG_FB_WORDS */
   int width;        /* vdp2width */
   int height;       /* vdp2height (display lines) */
   int layer_rows;   /* rows of the layer buffers */
   int mask_clear;   /* sprite window enabled: mask rebuilt this image */
   int described;    /* 1: layers described at VBLANK-OUT of this image;
                        0: compose the previous layers; 2: layers erased */
   unsigned vram_serial; /* core: snapshot serial of vram (0: never copied) */
   int desc_rows[7];     /* rows written per layer (0..5) and compositor (6) */
   int cpu_flushed;      /* VG_ASYNC: the core flushed what it wrote from the
                            CPU caches (each writer core, at writing); the
                            backend only invalidates the GPU caches */
   /* 76 (layer reuse): content_gen changes whenever VDP2 RAM or color RAM
      changed since the previous snapshot. layer_base[L] (described images)
      names the first image whose layer L has the same descriptor words and
      memory as this one (0: draw it anyway). A backend that drew image
      layer_base[L] into its layer L buffer and nothing since may keep it. */
   unsigned content_gen;
   unsigned layer_base[6];
} MgxVgPacket;

/* Owner thread. NULL: no packet available (the image is not drawn). */
MgxVgPacket *mgx_vg_packet_begin(void);
/* cpu_image: the CPU renderer's image of the same frame when it ran (model
 * comparison on the host), NULL otherwise. */
void mgx_vg_packet_submit(MgxVgPacket *packet, const void *cpu_image);
/* VG_ASYNC: write CPU-written packet memory back from the CPU caches (Wii U:
 * DCFlushRange; the host model: nothing). Any thread. */
void mgx_vg_cpu_flush(const void *address, unsigned bytes);

#ifdef __cplusplus
}
#endif
#endif
