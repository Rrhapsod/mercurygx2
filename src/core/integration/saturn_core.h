// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* A private single-instance, synchronous adapter for the pinned portable core.
 * BIOS bytes are external, in file order; start copies them, never retains them.
 * Region: 1=Japan, 4=North America, 12=Europe. RAM: 0/1/4 MiB.
 * CPU pixels are packed RGBA, borrowed until next frame/stop. In the resident
 * GPU profile the presenter uses mgx_comp_texture() when non-null; the CPU
 * pixel buffer is authoritative only on fallback/host-readback frames. */
int mercury_saturn_start(const uint8_t *bios, size_t size, unsigned region, unsigned ram_mib);
/* Optional raw CUE drive, copied/opened synchronously during start. */
int mercury_saturn_start_disc(const uint8_t *bios, size_t size, unsigned region, unsigned ram_mib,const char *disc_path);
#ifdef MERCURYGX2_VDP1_ASYNC
/* VDP1 command drawing on the worker core (1) or on the emulation thread (0). */
void mercury_saturn_set_vdp1_parallel(int enabled);
#endif
#ifdef MERCURYGX2_SLICE_DIVISOR
/* Scheduler slices per scanline (2..10, upstream 10), set before boot. */
void mercury_saturn_set_slices(int per_line);
#endif
#ifdef MERCURYGX2_LINE_SLICES
/* Scheduler granularity, set before boot: 1 = per scanline, 0 = ten per line. */
void mercury_saturn_set_line_slices(int enabled);
#endif
#ifdef MERCURYGX2_SH2_BOOST
/* Master SH-2 clock in percent (100..200), applied from the next deciline. */
void mercury_saturn_set_sh2_boost(unsigned pct);
void mercury_saturn_set_sh2_cache(int enabled); /* 0.4.1: SH-2 cache model with Seta (next boot) */
#endif
int mercury_saturn_frame(uint16_t pad_buttons);
/* 0.4.1: port 1 is a 3D Control Pad in analog mode from the next boot
 * (otherwise the standard pad). Axes, packed 0xXXYYRRLL: thumb X and Y
 * (0x80 centre, 0 = left/up), right and left trigger (0 released); applied
 * to the next frame's packet. Ignored with the standard pad. */
void mercury_saturn_set_pad_analog(int enabled);
int mercury_saturn_pad_analog(void);
void mercury_saturn_set_axes(uint32_t axes);
#define MGX_AXES_CENTRE 0x80800000u
#ifdef MERCURYGX2_INPUT37
typedef struct {
    uint32_t packet_reads, start_reads, direct_reads;
    uint16_t packet, oreg_packet;
} MgxInputStats;
void mercury_saturn_input_stats(MgxInputStats *out);
#endif
const uint8_t *mercury_saturn_pixels(unsigned *width, unsigned *height);
#ifdef MERCURYGX2_RENDERER26
/* Display-only CPU view: when a completed GPU texture exists this pointer may
 * hold older pixels. The native presenter must use the guarded GPU transfer
 * or explicitly stage the current frame before reading/uploading these bytes. */
const uint8_t *mercury_saturn_present_pixels(unsigned *width,unsigned *height);
#endif
uint32_t mercury_saturn_pc(void);
uint16_t mercury_saturn_tvmd(void);
uint64_t mercury_saturn_frames(void);
uint64_t mercury_saturn_swaps(void);
#ifdef MERCURYGX2_FRAME_SKIP
void mercury_saturn_video_skip(int skip);
int mercury_saturn_image_drawn(void);
unsigned mercury_saturn_frame_us(void); /* emulated field period: NTSC 16683, PAL 20000 */
#endif
const char *mercury_saturn_error(void);
uint64_t mercury_saturn_fast_sprites(void);
uint64_t mercury_saturn_general_quads(void);
void mercury_saturn_stop(void);
/* 71: Saturn internal backup RAM (game saves) in a file, raw 64 KiB, the
 * same layout as Yabause's .bup files. Set before start (NULL/"" = none:
 * formatted at every start, as before). The file is read at start and
 * written (temporary file + rename) by flush and by stop, only when the game
 * wrote to the backup RAM. flush returns 1 written, 0 nothing to do, -1 error. */
void mercury_saturn_set_backup_path(const char *path);
int mercury_saturn_flush_backup(void);
#ifdef MERCURYGX2_SAVE_PER_GAME
/* 102: a game's own backup RAM file starts as a byte copy of the shared one
 * (seed). Nothing is done when path (or its .tmp) exists or seed is missing
 * (the core then formats the memory). 1 copied, 0 nothing to do, -1 error.
 * The seed file is only read. */
int mercury_saturn_seed_backup(const char *path, const char *seed);
#endif
#ifdef MERCURYGX2_BACKUP_CART
/* 102: 4 Mbit backup RAM cartridge (Yabause CART_BACKUPRAM4MBIT, raw 1 MiB
 * file, data on odd bytes) for games that run without a RAM cartridge. Set
 * before start (NULL/"" = no cartridge). Formatted when the file is missing;
 * written by flush/stop (temporary file + rename) when its contents changed. */
void mercury_saturn_set_cart_backup_path(const char *path);
#endif
#ifdef MERCURYGX2_DISC_M3U
/* 102: disc change, owner thread between frames: open the lid (the CD block
 * reports the tray open), then insert another image (lid closed, disc
 * changed). change_disc returns 0, or -1 when the image cannot be opened
 * (the drive is then empty). */
int mercury_saturn_tray_open(void);
int mercury_saturn_change_disc(const char *path);
#endif
#ifdef MERCURYGX2_PAUSE_DUMP
/* 81: VDP1 registers, RAM and front framebuffer at a pause (diagnosis) */
int mercury_saturn_dump_vdp1(const char *path);
int mercury_saturn_dump_wram(const char *path); /* 0.4.1 */
int mgx_vg_dump_last(const char *prefix); /* vdp2_gpu.cpp */
#endif
#ifdef MERCURYGX2_SCSP_TRACE
/* 80: sound trace lines (scsp.c), called while the game is paused */
void mgx_scsp_trace_dump(void (*out)(const char *line));
#endif
#ifdef MERCURYGX2_CPU_COST
/* Same-process checkpoint: regs, RAMs and CD registers. No GPU readback.
 * Host endianness dependent; compare between passes on the same machine only. */
uint64_t mercury_saturn_checkpoint(void);
#endif
#ifdef __cplusplus
}
#endif
