#include "core/integration/gpu_compositor.h"
#ifdef MERCURYGX2_GPU_COMPOSITOR
extern int MercuryComposeEligible(void);
#endif
/*  Copyright 2003-2004 Guillaume Duhamel
    Copyright 2004-2008 Theo Berkau
    Copyright 2006 Fabien Coulon
    Copyright 2015 R. Danbrook

    This file is part of Yabause.

    Yabause is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    Yabause is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Yabause; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
*/

/*! \file vidsoft.c
    \brief Software video renderer interface.
*/

#include "core/integration/perf.h"
#if defined(MERCURYGX2_VG_ASYNC) && !defined(MERCURYGX2_PARALLEL_VIDEO)
#include "core/integration/video_workers.h"
#endif
#ifdef MERCURYGX2_PARALLEL_VIDEO
#include "core/integration/video_workers.h"
/* Initialized on the owning thread before publishing any renderer jobs. */
static int mercury_mosaic_table[16][1024];
#endif
#include "vidsoft.h"
#include "core/integration/video_cost.h"
#include "ygl.h"
#include "vidshared.h"
#include "debug.h"
#include "vdp2.h"
#include "titan/titan.h"

#ifdef HAVE_LIBGL
#define USE_OPENGL
#endif

#ifdef USE_OPENGL
#include "ygl.h"
#endif

#include "yui.h"
#include "threads.h"

#include <stdlib.h>
#include <limits.h>

#if defined WORDS_BIGENDIAN
static INLINE u32 COLSAT2YAB16(int priority,u32 temp)            { return (priority | (temp & 0x7C00) << 1 | (temp & 0x3E0) << 14 | (temp & 0x1F) << 27); }
static INLINE u32 COLSAT2YAB32(int priority,u32 temp)            { return (((temp & 0xFF) << 24) | ((temp & 0xFF00) << 8) | ((temp & 0xFF0000) >> 8) | priority); }
static INLINE u32 COLSAT2YAB32_2(int priority,u32 temp1,u32 temp2)   { return (((temp2 & 0xFF) << 24) | ((temp2 & 0xFF00) << 8) | ((temp1 & 0xFF) << 8) | priority); }
static INLINE u32 COLSATSTRIPPRIORITY(u32 pixel)              { return (pixel | 0xFF); }
#else
static INLINE u32 COLSAT2YAB16(int priority,u32 temp) { return (priority << 24 | (temp & 0x1F) << 3 | (temp & 0x3E0) << 6 | (temp & 0x7C00) << 9); }
static INLINE u32 COLSAT2YAB32(int priority, u32 temp) { return (priority << 24 | (temp & 0xFF0000) | (temp & 0xFF00) | (temp & 0xFF)); }
static INLINE u32 COLSAT2YAB32_2(int priority,u32 temp1,u32 temp2)   { return (priority << 24 | ((temp1 & 0xFF) << 16) | (temp2 & 0xFF00) | (temp2 & 0xFF)); }
static INLINE u32 COLSATSTRIPPRIORITY(u32 pixel) { return (0xFF000000 | pixel); }
#endif

#define COLOR_ADDt(b)		(b>0xFF?0xFF:(b<0?0:b))
#define COLOR_ADDb(b1,b2)	COLOR_ADDt((signed) (b1) + (b2))
#ifdef WORDS_BIGENDIAN
#define COLOR_ADD(l,r,g,b)      (l & 0xFF) | \
                                (COLOR_ADDb((l >> 8) & 0xFF, b) << 8) | \
                                (COLOR_ADDb((l >> 16) & 0xFF, g) << 16) | \
                                (COLOR_ADDb((l >> 24), r) << 24)
#else
#define COLOR_ADD(l,r,g,b)	COLOR_ADDb((l & 0xFF), r) | \
                                (COLOR_ADDb((l >> 8) & 0xFF, g) << 8) | \
                                (COLOR_ADDb((l >> 16) & 0xFF, b) << 16) | \
				(l & 0xFF000000)
#endif


int VIDSoftInit(void);
int VIDSoftSetupGL(void);
void VIDSoftDeInit(void);
void VIDSoftResize(unsigned int, unsigned int, int);
int VIDSoftIsFullscreen(void);
int VIDSoftVdp1Reset(void);
void VIDSoftVdp1DrawStart(void);
void VIDSoftVdp1DrawEnd(void);
void VIDSoftVdp1NormalSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDSoftVdp1ScaledSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDSoftVdp1DistortedSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDSoftVdp1PolygonDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDSoftVdp1PolylineDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDSoftVdp1LineDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDSoftVdp1UserClipping(u8 * ram, Vdp1 * regs);
void VIDSoftVdp1SystemClipping(u8 * ram, Vdp1 * regs);
void VIDSoftVdp1LocalCoordinate(u8 * ram, Vdp1 * regs);
void VIDSoftVdp1ReadFrameBuffer(u32 type, u32 addr, void * out);
void VIDSoftVdp1WriteFrameBuffer(u32 type, u32 addr, u32 val);
int VIDSoftVdp2Reset(void);
void VIDSoftVdp2DrawStart(void);
void VIDSoftVdp2DrawEnd(void);

void VIDSoftVdp2DrawScreens(void);
void VIDSoftVdp2SetResolution(u16 TVMD);
void VIDSoftGetGlSize(int *width, int *height);
void VIDSoftVdp1SwapFrameBuffer(void);
void VIDSoftVdp1EraseFrameBuffer(Vdp1* regs, u8 * back_framebuffer);

/* Erase window bounds. Yabause erased 16-bit rows up to X3*8+8 (eight
 * pixels past the window) and took the 8-bit left edge in 8-pixel units.
 * MERCURYGX2_VDP1_ERASE_EXACT (round 107) takes them as Mednafen's
 * EraseParams: x from X1*8 words to X3*8 words (exclusive), at least eight
 * words and one line (its loops are do/while). Sexy Parodius keeps its
 * character data at x 320..511 of the 16-bit framebuffer with the window
 * ending at 320; the extra eight pixels broke its checksum and it waited
 * forever after the player select. */
#ifdef MERCURYGX2_VDP1_ERASE_EXACT
#define MGX_ERASE_H(r) ((((r)->EWRR & 0x1FF) + 1) > (((r)->EWLR & 0x1FF) + 1) ? (((r)->EWRR & 0x1FF) + 1) : (((r)->EWLR & 0x1FF) + 1))
#define MGX_ERASE_X16(r) (((r)->EWLR >> 6) & 0x1F8)
#define MGX_ERASE_W16(r) ((((r)->EWRR >> 6) & 0x3F8) > MGX_ERASE_X16(r) ? (((r)->EWRR >> 6) & 0x3F8) : MGX_ERASE_X16(r) + 8)
#define MGX_ERASE_X8(r) (((r)->EWLR >> 5) & 0x3F0)
#define MGX_ERASE_W8(r) ((((r)->EWRR >> 9) * 16) > MGX_ERASE_X8(r) ? (((r)->EWRR >> 9) * 16) : MGX_ERASE_X8(r) + 16)
#else
#define MGX_ERASE_H(r) (((r)->EWRR & 0x1FF) + 1)
#define MGX_ERASE_X16(r) (((r)->EWLR >> 6) & 0x1F8)
#define MGX_ERASE_W16(r) ((((r)->EWRR >> 6) & 0x3F8) + 8)
#define MGX_ERASE_X8(r) (((r)->EWLR >> 6) & 0x1F8)
#define MGX_ERASE_W8(r) (((r)->EWRR >> 9) * 16)
#endif
void VidsoftDrawSprite(Vdp2 * vdp2_regs, u8 * sprite_window_mask, u8* vdp1_front_framebuffer, u8 * vdp2_ram, Vdp1* vdp1_regs, Vdp2* vdp2_lines, u8*color_ram);
void VIDSoftGetNativeResolution(int *width, int *height, int*interlace);
void VIDSoftVdp2DispOff(void);

VideoInterface_struct VIDSoft = {
VIDCORE_SOFT,
"Software Video Interface",
VIDSoftInit,
VIDSoftDeInit,
VIDSoftResize,
VIDSoftIsFullscreen,
VIDSoftVdp1Reset,
VIDSoftVdp1DrawStart,
VIDSoftVdp1DrawEnd,
VIDSoftVdp1NormalSpriteDraw,
VIDSoftVdp1ScaledSpriteDraw,
VIDSoftVdp1DistortedSpriteDraw,
//for the actual hardware, polygons are essentially identical to distorted sprites
//the actual hardware draws using diagonal lines, which is why using half-transparent processing
//on distorted sprites and polygons is not recommended since the hardware overdraws to prevent gaps
//thus, with half-transparent processing some pixels will be processed more than once, producing moire patterns in the drawn shapes
VIDSoftVdp1DistortedSpriteDraw,
VIDSoftVdp1PolylineDraw,
VIDSoftVdp1LineDraw,
VIDSoftVdp1UserClipping,
VIDSoftVdp1SystemClipping,
VIDSoftVdp1LocalCoordinate,
VIDSoftVdp1ReadFrameBuffer,
VIDSoftVdp1WriteFrameBuffer,
VIDSoftVdp2Reset,
VIDSoftVdp2DrawStart,
VIDSoftVdp2DrawEnd,
VIDSoftVdp2DrawScreens,
VIDSoftGetGlSize,
VIDSoftGetNativeResolution,
VIDSoftVdp2DispOff
};

pixel_t *dispbuffer=NULL;
u8 *vdp1framebuffer[2]= { NULL, NULL };
u8 *vdp1frontframebuffer;
u8 *vdp1backframebuffer;
u8 sprite_window_mask[704 * 512];

static int vdp1width;
static int vdp1height;
static int vdp1interlace;
static int vdp1pixelsize;
#ifdef MERCURYGX2_VDP1_LANES
static void MercuryVdp1DrawOwner(u8 *ram, Vdp1 *regs, u8 *fb); /* after the lane type */
#endif
#ifdef MERCURYGX2_VDP1_ASYNC
#if !defined(MERCURYGX2_PARALLEL_VIDEO) || (defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_GPU_BATCHED))
#error VDP1_ASYNC needs the video workers and a CPU-only VDP1 (no GX2 on the worker)
#endif
/* VDP1 commands are drawn on a background worker. The owner takes every
 * decision that reads or changes emulated state (draw geometry, erase and its
 * manual-erase flag, the register walk with its clipping/local coordinates)
 * and gives the worker a private copy of VDP1 RAM and registers. The worker
 * owns only the target framebuffer until the join, which precedes every other
 * user of the VDP1 framebuffers: next draw, swap, CPU framebuffer IO, reset,
 * deinit. */
static struct {
   u8 ram[0x80000];
   Vdp1 regs;
   u8 *target;
   int erase,pending,ram_valid;
} mercury_vdp1_job;
/* The job copy of VDP1 RAM is kept between draws; only 1 KiB pages written
 * since the previous snapshot are copied again (vdp1.c marks them). The first
 * snapshot after init/reset/deinit copies everything. */
extern u32 mercury_vdp1_dirty[16];
int mercury_vdp1_parallel = 1; /* frontend switch (VDP1_DIRTY builds), set between boots */
u64 mercury_vdp1_copied_kib; /* VDP1 RAM copied into draw snapshots (log only) */
static void MercuryVdp1Snapshot(void) {
   unsigned w;
#ifndef MERCURYGX2_VDP1_DIRTY
   mercury_vdp1_job.ram_valid = 0; /* candidate57: full copy every draw */
#endif
   if (!mercury_vdp1_job.ram_valid) {
      memcpy(mercury_vdp1_job.ram, Vdp1Ram, 0x80000);
      mercury_vdp1_copied_kib += 512;
      memset(mercury_vdp1_dirty, 0, sizeof(mercury_vdp1_dirty));
      mercury_vdp1_job.ram_valid = 1;
      return;
   }
   for (w = 0; w < 16; ++w) {
      u32 bits = mercury_vdp1_dirty[w];
      unsigned b = 0;
      mercury_vdp1_dirty[w] = 0;
      while (b < 32) {
         unsigned n;
         if (!(bits & (1u << b))) { ++b; continue; }
         n = b;
         while (n < 32 && (bits & (1u << n))) ++n; /* contiguous run of pages */
         memcpy(mercury_vdp1_job.ram + (w * 32 + b) * 1024, Vdp1Ram + (w * 32 + b) * 1024, (n - b) * 1024);
         mercury_vdp1_copied_kib += n - b;
         b = n;
      }
   }
}
static void MercuryVdp1EraseBody(Vdp1 *regs,u8 *back_framebuffer);
#ifdef MERCURYGX2_VDP1_LANES
static void MercuryVdp1LaneJob(void *lane);       /* after the lane type */
static int MercuryVdp1LanesSetup(int split_ok);   /* lanes of this draw (1 or 2) */
static void MercuryVdp1LanesJoined(void);
static int mercury_vdp1_lane_count;
#endif
static void MercuryVdp1Job(void *unused) {
   (void)unused;
#ifdef MERCURYGX2_VDP1_LANES
   MercuryVdp1LaneJob((void *)0);
#else
   if (mercury_vdp1_job.erase) MercuryVdp1EraseBody(&mercury_vdp1_job.regs,mercury_vdp1_job.target);
   Vdp1DrawCommands(mercury_vdp1_job.ram,&mercury_vdp1_job.regs,mercury_vdp1_job.target);
#endif
}
static void MercuryVdp1Join(void) {
   if (!mercury_vdp1_job.pending) return;
   MGX_PROFILE_BEGIN(MGX_PERF_VDP1);
   mgx_async_join();
#ifdef MERCURYGX2_VDP1_LANES
   if (mercury_vdp1_lane_count == 2) mgx_async_join_slot(1);
   MercuryVdp1LanesJoined();
#endif
   mercury_vdp1_job.pending=0;
   MGX_PROFILE_END(MGX_PERF_VDP1);
}
#define VidsoftWaitForVdp1Thread() do{MercuryVdp1Join();VidsoftWaitForVdp1ThreadUpstream();}while(0)
#endif
#ifdef MERCURYGX2_VDP2_ASYNC
#ifndef MERCURYGX2_VDP1_ASYNC
#error VDP2_ASYNC uses the VDP1_ASYNC worker slots
#endif
/* VDP2 row work (CPU layers, sprite layer, rotation/serial tail) runs on two
 * background slots from VBLANK-OUT to VBLANK-IN, while the emulation runs the
 * active display. The owner keeps the GX2 plan, the compositor and Titan.
 * The rows read a snapshot taken at dispatch, the same moment at which the
 * serial renderer reads the live state: VDP2 RAM (dirty 1 KiB pages), CRAM,
 * registers, per-line registers and cell scroll, VDP1 registers and the
 * internal colour mode. In this file, between dispatch and join, the VDP2
 * names below resolve to the snapshot; the owner runs no VDP2 renderer code in
 * that interval (only VDP1 entry points, which do not use those names). */
typedef struct {
   u8 ram[0x80000];
   u8 cram[0x1000];
   Vdp2 regs;
   Vdp2 lines[270];
   struct CellScrollData cells[270];
   Vdp1 vdp1regs;
   Vdp2Internal_struct internal;
   int ram_valid;
} MercuryVdp2Snap;
static MercuryVdp2Snap mercury_vdp2_snap;
static int mercury_vdp2_snap_on,mercury_vdp2_pending;
u64 mercury_vdp2_copied_kib; /* log only */
extern u32 mercury_vdp2_dirty[16];
static void MercuryVdp2Snapshot(void) {
   unsigned w;
   if (!mercury_vdp2_snap.ram_valid) {
      memcpy(mercury_vdp2_snap.ram, Vdp2Ram, 0x80000);
      memset(mercury_vdp2_dirty, 0, sizeof(mercury_vdp2_dirty));
      mercury_vdp2_snap.ram_valid = 1;
      mercury_vdp2_copied_kib += 512;
   } else for (w = 0; w < 16; ++w) {
      u32 bits = mercury_vdp2_dirty[w];
      unsigned b = 0;
      mercury_vdp2_dirty[w] = 0;
      while (b < 32) {
         unsigned n;
         if (!(bits & (1u << b))) { ++b; continue; }
         n = b;
         while (n < 32 && (bits & (1u << n))) ++n;
         memcpy(mercury_vdp2_snap.ram + (w * 32 + b) * 1024, Vdp2Ram + (w * 32 + b) * 1024, (n - b) * 1024);
         mercury_vdp2_copied_kib += n - b;
         b = n;
      }
   }
   memcpy(mercury_vdp2_snap.cram, Vdp2ColorRam, 0x1000);
   memcpy(&mercury_vdp2_snap.regs, Vdp2Regs, sizeof(Vdp2));
   memcpy(mercury_vdp2_snap.lines, Vdp2Lines, sizeof(Vdp2) * 270);
   memcpy(mercury_vdp2_snap.cells, cell_scroll_data, sizeof(struct CellScrollData) * 270);
   memcpy(&mercury_vdp2_snap.vdp1regs, Vdp1Regs, sizeof(Vdp1));
   mercury_vdp2_snap.internal = Vdp2Internal;
}
#define Vdp2Regs (mercury_vdp2_snap_on ? &mercury_vdp2_snap.regs : Vdp2Regs)
#define Vdp2Ram (mercury_vdp2_snap_on ? mercury_vdp2_snap.ram : Vdp2Ram)
#define Vdp2ColorRam (mercury_vdp2_snap_on ? mercury_vdp2_snap.cram : Vdp2ColorRam)
#define Vdp2Lines (mercury_vdp2_snap_on ? mercury_vdp2_snap.lines : Vdp2Lines)
#define Vdp2Internal (*(mercury_vdp2_snap_on ? &mercury_vdp2_snap.internal : &Vdp2Internal))
#define MGX_ROWS_CELLS (mercury_vdp2_snap_on ? mercury_vdp2_snap.cells : cell_scroll_data)
#define MGX_ROWS_VDP1REGS (mercury_vdp2_snap_on ? &mercury_vdp2_snap.vdp1regs : Vdp1Regs)
static void MercuryVdp2Join(void);
static void MercuryVdp2WaitRows(void) {
   if (!mercury_vdp2_pending) return;
   /* Slot 2 first: in the host lazy mode jobs run inside the join, and slot 1
      waits for slot 2's composition (barrier). */
   mgx_async_join_slot(2);
   mgx_async_join_slot(1);
}
#ifdef MERCURYGX2_VIDEO_PIPE
extern int mercury_compose_enabled;
int MercuryComposePending(void);
int MercuryComposeHeight(void);
int MercuryComposeDispatched(void);
u16 MercuryComposeTvmd(void);
void MercuryComposeMarkDispatched(void);
void MercuryComposeHalf(void);
void MercuryComposeFinish(void);
void MercuryComposeFlush(void);
void MercuryComposeDrop(void);
static int mercury_pipe_image,mercury_backline_pending,mercury_last_tvmd=-1;
extern int mercury_vdp2_parallel;
#endif
static struct {int rows,compose,backline;} mercury_jobs;
#elif defined(MERCURYGX2_VG_ASYNC)
#ifndef MERCURYGX2_VG
#error VG_ASYNC moves the describe pass of VDP2_GPU (or of the host VG model check)
#endif
#ifdef MERCURYGX2_VG_CHECK
#error VG_ASYNC: the VG_CHECK bench also draws with the CPU renderer at VBLANK-OUT
#endif
/* (The Wii U build requires VDP1_ASYNC, whose workers own the slots; the
 * Linux/PPC check links tests/vdp2gpu/async_lazy.c instead.) */
/* VDP2 on the GPU, describe pass on a background slot (core 2) from
 * VBLANK-OUT to VBLANK-IN, while the emulation runs the active display.
 * At VBLANK-OUT the owner copies, at the moment the serial renderer reads
 * them: VDP2 RAM (into the packet, dirty 1 KiB pages) and CRAM, registers,
 * per-line registers and cell scroll, VDP1 registers and the internal colour
 * mode. The job draws the back and line screens (deferred from DrawStart,
 * with that moment's geometry), copies the VDP1 front framebuffer (no writer
 * until the swap at VBLANK-IN) and describes the layers. Between dispatch and
 * join the VDP2 names below resolve to the snapshot; in that interval the
 * owner runs no VDP2 renderer code (only VDP1 entry points, which do not use
 * these names). */
typedef struct {
   u8 *ram, *cram;
   Vdp2 regs;
   Vdp2 lines[270];
   struct CellScrollData cells[270];
   Vdp1 vdp1regs;
   Vdp2Internal_struct internal;
} MercuryVgSnap;
static MercuryVgSnap mercury_vg_snap;
static int mercury_vg_snap_on, mercury_vg_pending;
#define Vdp2Regs (mercury_vg_snap_on ? &mercury_vg_snap.regs : Vdp2Regs)
#define Vdp2Ram (mercury_vg_snap_on ? mercury_vg_snap.ram : Vdp2Ram)
#define Vdp2ColorRam (mercury_vg_snap_on ? mercury_vg_snap.cram : Vdp2ColorRam)
#define Vdp2Lines (mercury_vg_snap_on ? mercury_vg_snap.lines : Vdp2Lines)
#define Vdp2Internal (*(mercury_vg_snap_on ? &mercury_vg_snap.internal : &Vdp2Internal))
#define MGX_ROWS_CELLS (mercury_vg_snap_on ? mercury_vg_snap.cells : cell_scroll_data)
#define MGX_ROWS_VDP1REGS (mercury_vg_snap_on ? &mercury_vg_snap.vdp1regs : Vdp1Regs)
static void MercuryVgJoin(void);
#else
#define MGX_ROWS_CELLS cell_scroll_data
#define MGX_ROWS_VDP1REGS Vdp1Regs
#endif
int vdp2width;
int rbg0width = 0;
int vdp2height;

#ifdef USE_OPENGL
static int outputwidth;
static int outputheight;
GLuint vao = 0;
GLuint vbo = 0;
GLuint vshader = 0;
GLuint fshader = 0;
GLuint gl_shader_prog = 0;
GLuint gl_texture_id = 0;
#endif
extern int VideoUseGL;
int vdp2_x_hires = 0;
int vdp2_interlace = 0;
static int rbg0height = 0;
int bilinear = 0;
int vidsoft_num_layer_threads = 0;
int bad_cycle_setting[6] = { 0 };

struct VidsoftVdp1ThreadContext
{
   volatile int draw_finished;
   volatile int need_draw;
   Vdp1 regs;
   u8 ram[0x80000];
   u8 back_framebuffer[0x40000];
}vidsoft_vdp1_thread_context;

int vidsoft_vdp1_thread_enabled = 0;

typedef struct { s16 x; s16 y; } vdp1vertex;

typedef struct
{
   int pagepixelwh, pagepixelwh_bits, pagepixelwh_mask;
   int planepixelwidth, planepixelwidth_bits, planepixelwidth_mask;
   int planepixelheight, planepixelheight_bits, planepixelheight_mask;
   int screenwidth;
   int screenheight;
   int oldcellx, oldcelly, oldcellcheck;
   int xmask, ymask;
   u32 planetbl[16];
} screeninfo_struct;

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_ACCELERATED
#include "core/integration/vdp_gpu.h"
#ifdef MERCURYGX2_GPU_BATCHED
#define MercuryGpuVdp1Flush() ((void)0)
#else
static void MercuryGpuVdp1Flush(void);
static void MercuryGpuMarkXY(int x,int y);
#endif
#endif

static INLINE u32 FASTCALL Vdp2ColorRamGetColor(u32 addr, u8* vdp2_color_ram)
{
   switch(Vdp2Internal.ColorMode)
   {
      case 0:
      {
         u32 tmp;
         addr <<= 1;
         tmp = T2ReadWord(vdp2_color_ram, addr & 0xFFF);
         /* we preserve MSB for special color calculation mode 3 (see Vdp2 user's manual 3.4 and 12.3) */
         return (((tmp & 0x1F) << 3) | ((tmp & 0x03E0) << 6) | ((tmp & 0x7C00) << 9)) | ((tmp & 0x8000) << 16);
      }
      case 1:
      {
         u32 tmp;
         addr <<= 1;
         tmp = T2ReadWord(vdp2_color_ram, addr & 0xFFF);
         /* we preserve MSB for special color calculation mode 3 (see Vdp2 user's manual 3.4 and 12.3) */
         return (((tmp & 0x1F) << 3) | ((tmp & 0x03E0) << 6) | ((tmp & 0x7C00) << 9)) | ((tmp & 0x8000) << 16);
      }
      case 2:
      {
         addr <<= 2;   
         return T2ReadLong(vdp2_color_ram, addr & 0xFFF);
      }
      default: break;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

static INLINE void Vdp2PatternAddr(vdp2draw_struct *info, Vdp2* regs, u8* ram)
{
   switch(info->patterndatasize)
   {
      case 1:
      {
         u16 tmp = T1ReadWord(ram, info->addr);         

         info->addr += 2;
         info->specialfunction = (info->supplementdata >> 9) & 0x1;
         info->specialcolorfunction = (info->supplementdata >> 8) & 0x1;

         switch(info->colornumber)
         {
            case 0: // in 16 colors
               info->paladdr = ((tmp & 0xF000) >> 8) | ((info->supplementdata & 0xE0) << 3);
               break;
            default: // not in 16 colors
               info->paladdr = (tmp & 0x7000) >> 4;
               break;
         }

         switch(info->auxmode)
         {
            case 0:
               info->flipfunction = (tmp & 0xC00) >> 10;

               switch(info->patternwh)
               {
                  case 1:
                     info->charaddr = (tmp & 0x3FF) | ((info->supplementdata & 0x1F) << 10);
                     break;
                  case 2:
                     info->charaddr = ((tmp & 0x3FF) << 2) | (info->supplementdata & 0x3) | ((info->supplementdata & 0x1C) << 10);
                     break;
               }
               break;
            case 1:
               info->flipfunction = 0;

               switch(info->patternwh)
               {
                  case 1:
                     info->charaddr = (tmp & 0xFFF) | ((info->supplementdata & 0x1C) << 10);
                     break;
                  case 2:
                     info->charaddr = ((tmp & 0xFFF) << 2) | (info->supplementdata & 0x3) | ((info->supplementdata & 0x10) << 10);
                     break;
               }
               break;
         }

         break;
      }
      case 2: {
         u16 tmp1 = T1ReadWord(ram, info->addr);
         u16 tmp2 = T1ReadWord(ram, info->addr+2);
         info->addr += 4;
         info->charaddr = tmp2 & 0x7FFF;
         info->flipfunction = (tmp1 & 0xC000) >> 14;
         switch(info->colornumber) {
            case 0:
               info->paladdr = (tmp1 & 0x7F) << 4;
               break;
            default:
               info->paladdr = ((tmp1 & 0x70) << 4);
               break;
         }
         info->specialfunction = (tmp1 & 0x2000) >> 13;
         info->specialcolorfunction = (tmp1 & 0x1000) >> 12;
         break;
      }
   }

   if (!(regs->VRSIZE & 0x8000))
      info->charaddr &= 0x3FFF;

   info->charaddr *= 0x20; // selon Runik
   if (info->specialprimode == 1) {
      info->priority = (info->priority & 0xE) | (info->specialfunction & 1);
   }
}

//////////////////////////////////////////////////////////////////////////////

static INLINE u32 FASTCALL DoNothing(UNUSED void *info, u32 pixel)
{
   return pixel;
}

//////////////////////////////////////////////////////////////////////////////

static INLINE u32 FASTCALL DoColorOffset(void *info, u32 pixel)
{
    return COLOR_ADD(pixel, ((vdp2draw_struct *)info)->cor,
                     ((vdp2draw_struct *)info)->cog,
                     ((vdp2draw_struct *)info)->cob);
}

//////////////////////////////////////////////////////////////////////////////

static INLINE void ReadVdp2ColorOffset(Vdp2 * regs, vdp2draw_struct *info, int clofmask, int ccmask)
{
   if (regs->CLOFEN & clofmask)
   {
      // color offset enable
      if (regs->CLOFSL & clofmask)
      {
         // color offset B
         info->cor = regs->COBR & 0xFF;
         if (regs->COBR & 0x100)
            info->cor |= 0xFFFFFF00;

         info->cog = regs->COBG & 0xFF;
         if (regs->COBG & 0x100)
            info->cog |= 0xFFFFFF00;

         info->cob = regs->COBB & 0xFF;
         if (regs->COBB & 0x100)
            info->cob |= 0xFFFFFF00;
      }
      else
      {
         // color offset A
         info->cor = regs->COAR & 0xFF;
         if (regs->COAR & 0x100)
            info->cor |= 0xFFFFFF00;

         info->cog = regs->COAG & 0xFF;
         if (regs->COAG & 0x100)
            info->cog |= 0xFFFFFF00;

         info->cob = regs->COAB & 0xFF;
         if (regs->COAB & 0x100)
            info->cob |= 0xFFFFFF00;
      }

      info->PostPixelFetchCalc = &DoColorOffset;
   }
   else // color offset disable
      info->PostPixelFetchCalc = &DoNothing;

}

//////////////////////////////////////////////////////////////////////////////

static INLINE int Vdp2FetchPixel(vdp2draw_struct *info, int x, int y, u32 *color, u32 *dot, u8 * ram, int charaddr, int paladdr, u8* vdp2_color_ram)
{
   switch(info->colornumber)
   {
      case 0: // 4 BPP
         *dot = T1ReadByte(ram, ((charaddr + ((y * info->cellw) + x) / 2) & 0x7FFFF));
         if (!(x & 0x1)) *dot >>= 4;
         if (!(*dot & 0xF) && info->transparencyenable) return 0;
         else
         {
            *color = Vdp2ColorRamGetColor(info->coloroffset + (paladdr | (*dot & 0xF)),vdp2_color_ram);
            return 1;
         }
      case 1: // 8 BPP
         *dot = T1ReadByte(ram, ((charaddr + (y * info->cellw) + x) & 0x7FFFF));
         if (!(*dot & 0xFF) && info->transparencyenable) return 0;
         else
         {
            *color = Vdp2ColorRamGetColor(info->coloroffset + (paladdr | (*dot & 0xFF)), vdp2_color_ram);
            return 1;
         }
      case 2: // 16 BPP(palette)
         *dot = T1ReadWord(ram, ((charaddr + ((y * info->cellw) + x) * 2) & 0x7FFFF));
         if ((*dot == 0) && info->transparencyenable) return 0;
         else
         {
            *color = Vdp2ColorRamGetColor(info->coloroffset + *dot, vdp2_color_ram);
            return 1;
         }
      case 3: // 16 BPP(RGB)      
         *dot = T1ReadWord(ram, ((charaddr + ((y * info->cellw) + x) * 2) & 0x7FFFF));
         if (!(*dot & 0x8000) && info->transparencyenable) return 0;
         else
         {
            /* MercuryGX2 76: the callers convert with COLSAT2YAB32, so the
               color is the Saturn 0xBBGGRR value, as from color RAM (the
               big-endian COLSAT2YAB16/32 forms converted twice) */
            *color = ((*dot & 0x1F) << 3) | ((*dot & 0x3E0) << 6) | ((*dot & 0x7C00) << 9);
            return 1;
         }
      case 4: // 32 BPP
         *dot = T1ReadLong(ram, ((charaddr + ((y * info->cellw) + x) * 4) & 0x7FFFF));
         if (!(*dot & 0x80000000) && info->transparencyenable) return 0;
         else
         {
            *color = *dot & 0xFFFFFF;
            return 1;
         }
      default:
         return 0;
   }
}

//////////////////////////////////////////////////////////////////////////////

static INLINE int TestWindow(int wctl, int enablemask, int inoutmask, clipping_struct *clip, int x, int y)
{
   if (wctl & enablemask) 
   {
      if (wctl & inoutmask)
      {
         // Draw inside of window
         if (x < clip->xstart || x > clip->xend ||
             y < clip->ystart || y > clip->yend)
            return 0;
      }
      else
      {
         // Draw outside of window
         if (x >= clip->xstart && x <= clip->xend &&
             y >= clip->ystart && y <= clip->yend)
            return 0;

		 //it seems to overflow vertically on hardware
		 if(clip->yend > vdp2height && (x >= clip->xstart && x <= clip->xend ))
			 return 0;
      }
      return 1; // return inactive;
   }
   return 3; // return disabled | inactive;
}

//////////////////////////////////////////////////////////////////////////////

int TestSpriteWindow(int wctl, int x, int y)
{
   int mask;
   int addr = (y*vdp2width) + x;

   if (addr >= (704 * 512))
      return 0;

   mask = sprite_window_mask[addr];

   if (wctl & 0x20)//sprite window enabled on layer
   {
      if (wctl & 0x10)//inside or outside
      {
         if (mask == 0)
            return 0;
      }
      else
      {
         if (mask)
            return 0;
      }

      return 1;
   }
   return 3;
}

//////////////////////////////////////////////////////////////////////////////

int WindowLogic(int wctl, int w0, int w1)
{
   if (((wctl & 0x80) == 0x80))
      /* AND logic, returns 0 only if both the windows are active */
      return w0 || w1;
   else
      /* OR logic, returns 0 if one of the windows is active */
      return w0 && w1;
}

//////////////////////////////////////////////////////////////////////////////

static INLINE int TestBothWindow(int wctl, clipping_struct *clip, int x, int y)
{
    int w0 = TestWindow(wctl, 0x2, 0x1, &clip[0], x, y);
    int w1 = TestWindow(wctl, 0x8, 0x4, &clip[1], x, y);
    int spr = TestSpriteWindow(wctl, x,y);

    //all windows disabled
    if ((wctl & 0x2a) == 0)
    {
       if ((wctl & 0x80) == 0x80)
          return 0;
       else
          return 1;
    }

    //if only window 0 is enabled
    if ((w1 & 2) && (spr & 2)) return w0 & 1;
    //if only window 1 is enabled
    if ((w0 & 2) && (spr & 2)) return w1 & 1;

    //window 0 and 1, sprite disabled
    if ((spr & 2))
       return WindowLogic(wctl, w0, w1);

    //if only sprite window is enabled
    if ((w1 & 2) && (w0 & 2)) return spr & 1;

    //window 0 and sprite enabled
    if ((wctl & 0x2a) == 0x22)
       return WindowLogic(wctl, w0, spr);

    //window 1 and sprite enabled
    if ((wctl & 0x2a) == 0x28)
       return WindowLogic(wctl, w1, spr);

    //all three windows enabled
    if ((wctl & 0x2a) == 0x2a)
    {
       if ((wctl & 0x80) == 0x80)
          return w0 || w1 || spr;//and logic
       else
          return w0 && w1 && spr;//or logic
    }

    return 1;

}

//////////////////////////////////////////////////////////////////////////////

static INLINE void GeneratePlaneAddrTable(vdp2draw_struct *info, u32 *planetbl, void FASTCALL (* PlaneAddr)(void *, int, Vdp2* ), Vdp2* regs)
{
   int i;

   for (i = 0; i < (info->mapwh*info->mapwh); i++)
   {
      PlaneAddr(info, i, regs);
      planetbl[i] = info->addr;
   }
}

//////////////////////////////////////////////////////////////////////////////

static INLINE void FASTCALL Vdp2MapCalcXY(vdp2draw_struct *info, int *x, int *y,
                                 screeninfo_struct *sinfo, Vdp2* regs, u8 * ram, int bad_cycle)
{
   int planenum;
   int flipfunction;
   const int pagesize_bits=info->pagewh_bits*2;
   const int cellwh=(2 + info->patternwh);

   const int check = ((y[0] >> cellwh) << 16) | (x[0] >> cellwh);
   //if ((x[0] >> cellwh) != sinfo->oldcellx || (y[0] >> cellwh) != sinfo->oldcelly)
   if(check != sinfo->oldcellcheck)
   {
      sinfo->oldcellx = x[0] >> cellwh;
      sinfo->oldcelly = y[0] >> cellwh;
	  sinfo->oldcellcheck = (sinfo->oldcelly << 16) | sinfo->oldcellx;

      // Calculate which plane we're dealing with
      planenum = ((y[0] >> sinfo->planepixelheight_bits) * info->mapwh) + (x[0] >> sinfo->planepixelwidth_bits);
      x[0] = (x[0] & sinfo->planepixelwidth_mask);
      y[0] = (y[0] & sinfo->planepixelheight_mask);

      // Fetch and decode pattern name data
      info->addr = sinfo->planetbl[planenum];

      // Figure out which page it's on(if plane size is not 1x1)
      info->addr += ((  ((y[0] >> sinfo->pagepixelwh_bits) << pagesize_bits) << info->planew_bits) +
                     (   (x[0] >> sinfo->pagepixelwh_bits) << pagesize_bits) +
                     (((y[0] & sinfo->pagepixelwh_mask) >> cellwh) << info->pagewh_bits) +
                     ((x[0] & sinfo->pagepixelwh_mask) >> cellwh)) << (info->patterndatasize_bits+1);

      Vdp2PatternAddr(info, regs, ram); // Heh, this could be optimized

      //pipeline the tiles so that they shift over by 1
      info->pipe[0] = info->pipe[1];

      info->pipe[1].paladdr = info->paladdr;
      info->pipe[1].charaddr = info->charaddr;
      info->pipe[1].flipfunction = info->flipfunction;
   }

   if (bad_cycle)
   {
      flipfunction = info->pipe[0].flipfunction;
   }
   else
   {
      flipfunction = info->flipfunction;
   }

   // Figure out which pixel in the tile we want
   if (info->patternwh == 1)
   {
      x[0] &= 8-1;
      y[0] &= 8-1;

	  switch(flipfunction & 0x3)
	  {
	  case 0: //none
		  break;
	  case 1: //horizontal flip
		  x[0] = 8 - 1 - x[0];
		  break;
	  case 2: // vertical flip
         y[0] = 8 - 1 - y[0];
		 break;
	  case 3: //flip both
         x[0] = 8 - 1 - x[0];
		 y[0] = 8 - 1 - y[0];
		 break;
	  }
   }
   else
   {
      if (flipfunction)
      {
         y[0] &= 16 - 1;
         if (flipfunction & 0x2)
         {
            if (!(y[0] & 8))
               y[0] = 8 - 1 - y[0] + 16;
            else
               y[0] = 16 - 1 - y[0];
         }
         else if (y[0] & 8)
            y[0] += 8;

         if (flipfunction & 0x1)
         {
            if (!(x[0] & 8))
               y[0] += 8;

            x[0] &= 8-1;
            x[0] = 8 - 1 - x[0];
         }
         else if (x[0] & 8)
         {
            y[0] += 8;
            x[0] &= 8-1;
         }
         else
            x[0] &= 8-1;
      }
      else
      {
         y[0] &= 16 - 1;

         if (y[0] & 8)
            y[0] += 8;
         if (x[0] & 8)
            y[0] += 8;
         x[0] &= 8-1;
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

static INLINE void SetupScreenVars(vdp2draw_struct *info, screeninfo_struct *sinfo, void FASTCALL (* PlaneAddr)(void *, int, Vdp2*), Vdp2* regs)
{
   if (!info->isbitmap)
   {
      sinfo->pagepixelwh=64*8;
	  sinfo->pagepixelwh_bits = 9;
	  sinfo->pagepixelwh_mask = 511;

      sinfo->planepixelwidth=info->planew*sinfo->pagepixelwh;
	  sinfo->planepixelwidth_bits = 8+info->planew;
	  sinfo->planepixelwidth_mask = (1<<(sinfo->planepixelwidth_bits))-1;

      sinfo->planepixelheight=info->planeh*sinfo->pagepixelwh;
	  sinfo->planepixelheight_bits = 8+info->planeh;
	  sinfo->planepixelheight_mask = (1<<(sinfo->planepixelheight_bits))-1;

      sinfo->screenwidth=info->mapwh*sinfo->planepixelwidth;
      sinfo->screenheight=info->mapwh*sinfo->planepixelheight;
      sinfo->oldcellx=-1;
      sinfo->oldcelly=-1;
      sinfo->oldcellcheck=-1;
      sinfo->xmask = sinfo->screenwidth-1;
      sinfo->ymask = sinfo->screenheight-1;
      GeneratePlaneAddrTable(info, sinfo->planetbl, PlaneAddr, regs);
   }
   else
   {
      sinfo->pagepixelwh = 0;
	  sinfo->pagepixelwh_bits = 0;
	  sinfo->pagepixelwh_mask = 0;
      sinfo->planepixelwidth=0;
	  sinfo->planepixelwidth_bits=0;
	  sinfo->planepixelwidth_mask=0;
      sinfo->planepixelheight=0;
	  sinfo->planepixelheight_bits=0;
	  sinfo->planepixelheight_mask=0;
      sinfo->screenwidth=0;
      sinfo->screenheight=0;
      sinfo->oldcellx=0;
      sinfo->oldcelly=0;
      sinfo->oldcellcheck=0;
      sinfo->xmask = info->cellw-1;
      sinfo->ymask = info->cellh-1;
   }
}

//////////////////////////////////////////////////////////////////////////////

static u8 FASTCALL GetAlpha(vdp2draw_struct * info, u32 color, u32 dot)
{
   if (((info->specialcolormode == 1) || (info->specialcolormode == 2)) && ((info->specialcolorfunction & 1) == 0)) {
      /* special color calculation mode 1 and 2 enables color calculation only when special color function = 1 */
      return 0x3F;
   } else if (info->specialcolormode == 2) {
      /* special color calculation 2 enables color calculation according to lower bits of the color code */
      if ((info->specialcode & (1 << ((dot & 0xF) >> 1))) == 0) {
         return 0x3F;
      }
   } else if ((info->specialcolormode == 3) && ((color & 0x80000000) == 0)) {
      /* special color calculation mode 3 enables color calculation only for dots with MSB = 1 */
      return 0x3F;
   }
   return info->alpha;
}

//////////////////////////////////////////////////////////////////////////////

int PixelIsSpecialPriority(int specialcode, int dot)
{
   dot &= 0xf;

   if (specialcode & 0x01)
   {
      if (dot == 0 || dot == 1)
         return 1;
   }
   if (specialcode & 0x02)
   {
      if (dot == 2 || dot == 3)
         return 1;
   }
   if (specialcode & 0x04)
   {
      if (dot == 4 || dot == 5)
         return 1;
   }
   if (specialcode & 0x08)
   {
      if (dot == 6 || dot == 7)
         return 1;
   }
   if (specialcode & 0x10)
   {
      if (dot == 8 || dot == 9)
         return 1;
   }
   if (specialcode & 0x20)
   {
      if (dot == 0xa || dot == 0xb)
         return 1;
   }
   if (specialcode & 0x40)
   {
      if (dot == 0xc || dot == 0xd)
         return 1;
   }
   if (specialcode & 0x80)
   {
      if (dot == 0xe || dot == 0xf)
         return 1;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void Vdp2GetInterlaceInfo(int * start_line, int * line_increment)
{
   if (vdp2_interlace)
   {
#ifdef MERCURYGX2_INTERLACE_FIELD
      /* 111: the field with TVSTAT ODD = 1 shows the even lines (Mednafen
       * vdp2.c: line (VCounter << 1) | !Odd, SurfInterlaceField = !Odd).
       * Yabause showed the odd ones: games pick the VDP1 field (FBCR DIL)
       * from ODD, so their double-interlace sprites landed on the lines of
       * the other field, one line off the VDP2 layers (Cotton Boomerang's
       * title and character-select portraits woven from two shifted
       * fields, blurred on the console by the deinterlace pass). */
      *start_line = vdp2_is_odd_frame ? 0 : 1;
#else
      if (vdp2_is_odd_frame)
      {
         *start_line = 1;
      }
      else
      {
         *start_line = 0;
      }
#endif

      *line_increment = 2;
   }
   else
   {
      *start_line = 0;
      *line_increment = 1;
   }
}

//////////////////////////////////////////////////////////////////////////////

#include "core/integration/vdp_gpu_scroll.inc"
#ifdef MERCURYGX2_VG
#include "core/vdp2gpu/vdp2gpu_desc.inc"
#endif

static void FASTCALL Vdp2DrawScroll(vdp2draw_struct *info, Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
#ifdef MERCURYGX2_ACCELERATED
   if(mercury_gpu_attempt) {
      int ok=MercuryGpuScroll(info,lines,regs,ram,color_ram);
      mgx_vdp_gpu_account(2,ok);
      if(ok)mercury_gpu_layers|=1u<<info->titan_which_layer;
      return;
   }
   if(mercury_gpu_layers&(1u<<info->titan_which_layer))return;
#endif
   int i, j;
#ifdef MERCURYGX2_PARALLEL_VIDEO
   unsigned row_begin,row_end;
   mgx_video_row_range(vdp2height,&row_begin,&row_end);
#endif
   int x, y;
   clipping_struct clip[2];
   u32 linewnd0addr, linewnd1addr;
   u32 line_window_base[2] = { 0 };
   screeninfo_struct sinfo;
   int scrolly;
   int *mosaic_y, *mosaic_x;
   clipping_struct colorcalcwindow[2];
   int start_line = 0, line_increment = 0;
   int bad_cycle = bad_cycle_setting[info->titan_which_layer];
   int charaddr, paladdr;
   int output_y = 0;
   u32 linescrollx_table[512] = { 0 };
   u32 linescrolly_table[512] = { 0 };
   float lineszoom_table[512] = { 0 };
   int num_vertical_cell_scroll_enabled = 0;

   SetupScreenVars(info, &sinfo, info->PlaneAddr, regs);

   scrolly = info->y;

   clip[0].xstart = clip[0].ystart = clip[0].xend = clip[0].yend = 0;
   clip[1].xstart = clip[1].ystart = clip[1].xend = clip[1].yend = 0;
   ReadWindowData(info->wctl, clip, regs);
   linewnd0addr = linewnd1addr = 0;
   ReadLineWindowData(&info->islinewindow, info->wctl, &linewnd0addr, &linewnd1addr,regs);
   line_window_base[0] = linewnd0addr;
   line_window_base[1] = linewnd1addr;
   /* color calculation window: in => no color calc, out => color calc */
   ReadWindowData(regs->WCTLD >> 8, colorcalcwindow, regs);
#ifdef MERCURYGX2_PARALLEL_VIDEO
   mosaic_x=mercury_mosaic_table[info->mosaicxmask-1];
   mosaic_y=mercury_mosaic_table[info->mosaicymask-1];
#else
   {
	   static int tables_initialized = 0;
	   static int mosaic_table[16][1024];
	   if(!tables_initialized)
	   {
		   tables_initialized = 1;
			for(i=0;i<16;i++)
			{
				int m = i+1;
				for(j=0;j<1024;j++)
					mosaic_table[i][j] = j/m*m;
			}
	   }
	   mosaic_x = mosaic_table[info->mosaicxmask-1];
	   mosaic_y = mosaic_table[info->mosaicymask-1];
   }

#endif

   Vdp2GetInterlaceInfo(&start_line, &line_increment);
#ifdef MERCURYGX2_VG
   if (mercury_vg_desc) {
      VgHeaderScreen(info->titan_which_layer, VG_KIND_SCROLL, info, &sinfo, regs);
      VgWs(VG_HDR(info->titan_which_layer) + H_ROWS, VgLayerRows());
      VgClearRows(info->titan_which_layer, VgLayerRows());
   }
#endif

   if (regs->SCRCTL & 1)
      num_vertical_cell_scroll_enabled++;
   if (regs->SCRCTL & 0x100)
      num_vertical_cell_scroll_enabled++;

   //pre-generate line scroll tables
#ifdef MERCURYGX2_VDP2_LINE_SCROLL
   /* 101: the table holds one group per interval (LSS) of the enabled values
    * in order X, Y, X zoom, 4 bytes each; image line j uses group j / LSS
    * (Mednafen reads a group at the interval's first line, the other field's
    * group skipped in double interlace). Yabause did not advance after line 0
    * with LSS 1: every line used the previous line's group, and with more
    * than one value enabled the lines between advances read Y and zoom at
    * the X address (Rayman: a one-line gap between VDP1 and NBG1 parts). */
   if (info->islinescroll && info->lineinc)
   {
      const u32 base = info->linescrolltbl;
      const u32 bound = 4u * (u32)(((info->islinescroll & 1) != 0) + ((info->islinescroll & 2) != 0) + ((info->islinescroll & 4) != 0));
      for (j = start_line; j < vdp2height; j++)
      {
         u32 a = (base + (u32)(j / info->lineinc) * bound) & 0x7FFFF; /* VDP2 VRAM */
         if (info->islinescroll & 0x1) { linescrollx_table[j] = (T1ReadLong(ram, a) >> 16) & 0x7FF; a += 4; }
         if (info->islinescroll & 0x2) { linescrolly_table[j] = ((T1ReadWord(ram, a) & 0x7FF)) + scrolly; a += 4; y = info->y; }
         if (info->islinescroll & 0x4) { lineszoom_table[j] = (T1ReadLong(ram, a) & 0x7FF00) / (float)65536.0; }
      }
   }
   else
#endif
   for (j = start_line; j < vdp2height; j++)
   {
      if (info->islinescroll)
      {
         //line scroll interval bit
         int need_increment = ((j != 0) && (((j + 1) % info->lineinc) == 0));

         //horizontal line scroll
         if (info->islinescroll & 0x1)
         {
            linescrollx_table[j] = (T1ReadLong(ram, info->linescrolltbl) >> 16) & 0x7FF;
            if (need_increment)
               info->linescrolltbl += 4;
         }

         //vertical line scroll
         if (info->islinescroll & 0x2)
         {
            linescrolly_table[j] = ((T1ReadWord(ram, info->linescrolltbl) & 0x7FF)) + scrolly;
            if (need_increment)
               info->linescrolltbl += 4;
            y = info->y;
         }

         //line zoom
         if (info->islinescroll & 0x4)
         {
            lineszoom_table[j] = (T1ReadLong(ram, info->linescrolltbl) & 0x7FF00) / (float)65536.0;
            if (need_increment)
               info->linescrolltbl += 4;
         }
      }
   }

   for (j = start_line; j < vdp2height; j += line_increment)
   {
      int Y;
      int linescrollx = 0;
      // precalculate the coordinate for the line(it's faster) and do line
      // scroll
      if (info->islinescroll)
      {
         //horizontal line scroll
         if (info->islinescroll & 0x1)
         {
            linescrollx = linescrollx_table[j];
         }

         //vertical line scroll
         if (info->islinescroll & 0x2)
         {
            info->y = linescrolly_table[j];
            y = info->y;
         }
         else
            //y = info->y+((int)(info->coordincy *(float)(info->mosaicymask > 1 ? (j / info->mosaicymask * info->mosaicymask) : j)));
			y = info->y + info->coordincy*mosaic_y[j];

         //line zoom
         if (info->islinescroll & 0x4)
         {
            info->coordincx = lineszoom_table[j];
         }
      }
      else
         //y = info->y+((int)(info->coordincy *(float)(info->mosaicymask > 1 ? (j / info->mosaicymask * info->mosaicymask) : j)));
		 y = info->y + info->coordincy*mosaic_y[j];

      if (vdp2_interlace)
      {
         linewnd0addr = line_window_base[0] + (j * 4);
         linewnd1addr = line_window_base[1] + (j * 4);
      }

      // if line window is enabled, adjust clipping values
      ReadLineWindowClip(info->islinewindow, clip, &linewnd0addr, &linewnd1addr, ram, regs);
      y &= sinfo.ymask;

      if (info->isverticalscroll && (!vdp2_x_hires))//seems to be ignored in hi res
      {
         // this is *wrong*, vertical scroll use a different value per cell
         // info->verticalscrolltbl should be incremented by info->verticalscrollinc
         // each time there's a cell change and reseted at the end of the line...
         // or something like that :)
         u32 scroll_value = 0;
         int y_value = 0;
         
         if (vdp2_interlace)
            y_value = j / 2;
         else
            y_value = j;

         if (num_vertical_cell_scroll_enabled == 1)
         {
            scroll_value = cell_data[y_value].data[0] >> 16;
         }
         else
         {
            if (info->titan_which_layer == TITAN_NBG0)
               scroll_value = cell_data[y_value].data[0] >> 16;//reload cell data per line for sonic 2, 2 player mode
            else if (info->titan_which_layer == TITAN_NBG1)
               scroll_value = cell_data[y_value].data[1] >> 16;
         }

         y += scroll_value;
         y &= 0x1FF;
      }

      Y=y;

      if (vdp2_interlace)
         info->LoadLineParams(info, &sinfo, j / 2, lines);
      else
         info->LoadLineParams(info, &sinfo, j, lines);

      if (!info->enable)
         continue;

#ifdef MERCURYGX2_PARALLEL_VIDEO
      if((unsigned)j<row_begin || (unsigned)j>=row_end) {++output_y;continue;}
#endif
#ifdef MERCURYGX2_VG
      if (mercury_vg_desc) {
         if (output_y < VG_LINES) {
            const int lb = VG_LINE(info->titan_which_layer, output_y);
            VgLineCommon(lb, j, clip, info);
            VgWs(lb + L_Y, Y);
            VgWs(lb + L_ZOOMK, VgZoomK(info->coordincx));
            VgWs(lb + L_LSX, linescrollx);
            VgPlaneTable(lb + L_PLANETBL, sinfo.planetbl);
         }
      } else
#endif
      for (i = 0; i < vdp2width; i++)
      {
         u32 color, dot;
         /* I'm really not sure about this... but I think the way we handle
         high resolution gets in the way with window process. I may be wrong...
         This was added for Cotton Boomerang */
			int priority;

         // See if screen position is clipped, if it isn't, continue
         if (!TestBothWindow(info->wctl, clip, i, j))
         {
            continue;
         }

         //x = info->x+((int)(info->coordincx*(float)((info->mosaicxmask > 1) ? (i / info->mosaicxmask * info->mosaicxmask) : i)));
		 x = info->x + mosaic_x[i]*info->coordincx;
         x &= sinfo.xmask;
		 
         if (linescrollx) {
            x += linescrollx;
            x &= 0x3FF;
         }

         // Fetch Pixel, if it isn't transparent, continue
         if (!info->isbitmap)
         {
            // Tile
            y=Y;
            Vdp2MapCalcXY(info, &x, &y, &sinfo, regs, ram, bad_cycle);
         }

         if (!bad_cycle)
         {
            charaddr = info->charaddr;
            paladdr = info->paladdr;
         }
         else
         {
            charaddr = info->pipe[0].charaddr;
            paladdr = info->pipe[0].paladdr;
         }

         if (!Vdp2FetchPixel(info, x, y, &color, &dot, ram, charaddr, paladdr,color_ram))
         {
            continue;
         }

         priority = info->priority;

         //per-pixel priority is on
         if (info->specialprimode == 2)
         {
            priority = info->priority & 0xE;

            if (info->specialfunction & 1)
            {
               if (PixelIsSpecialPriority(info->specialcode,dot))
               {
                  priority |= 1;
               }
            }
         }

         // Apply color offset and color calculation/special color calculation
         // and then continue.
         // We almost need to know well ahead of time what the top
         // and second pixel is in order to work this.

         {
            u8 alpha;
            /* if we're in the valid area of the color calculation window, don't do color calculation */
            if (!TestBothWindow(regs->WCTLD >> 8, colorcalcwindow, i, j))
               alpha = 0x3F;
            else
               alpha = GetAlpha(info, color, dot);

            TitanPutPixel(priority, i, output_y, info->PostPixelFetchCalc(info, COLSAT2YAB32(alpha, color)), info->linescreen, info);
         }
      }
      output_y++;
   }    
}

//////////////////////////////////////////////////////////////////////////////

void Rbg0PutHiresPixel(vdp2draw_struct *info, u32 color, u32 dot, int i, int j)
{
   u32 pixel = info->PostPixelFetchCalc(info, COLSAT2YAB32(GetAlpha(info, color, dot), color));
   int x_pos = i * 2;
   TitanPutPixel(info->priority, x_pos, j, pixel, info->linescreen, info);
   TitanPutPixel(info->priority, x_pos + 1, j, pixel, info->linescreen, info);
}

//////////////////////////////////////////////////////////////////////////////

void Rbg0PutPixel(vdp2draw_struct *info, u32 color, u32 dot, int i, int j)
{
   if (vdp2_x_hires)
   {
      Rbg0PutHiresPixel(info, color, dot, i, j);
   }
   else
      TitanPutPixel(info->priority, i, j, info->PostPixelFetchCalc(info, COLSAT2YAB32(GetAlpha(info, color, dot), color)), info->linescreen, info);
}

//////////////////////////////////////////////////////////////////////////////

int CheckBanks(Vdp2* regs, int compare_value)
{
   if (((regs->RAMCTL >> 0) & 3) == compare_value)//a0
      return 0;
   if (((regs->RAMCTL >> 2) & 3) == compare_value)//a1
      return 0;
   if (((regs->RAMCTL >> 4) & 3) == compare_value)//b0
      return 0;
   if (((regs->RAMCTL >> 6) & 3) == compare_value)//b1
      return 0;

   return 1;//no setting present
}

int Rbg0CheckRam(Vdp2* regs)
{
   if (((regs->RAMCTL >> 8) & 3) == 3)//both banks are divided
   {
      //ignore delta kax if the coefficient table
      //bank is unspecified
      if (CheckBanks(regs, 1))
         return 1;
   }

   return 0;
}

static void FASTCALL Vdp2DrawRotationFP(vdp2draw_struct *info, vdp2rotationparameterfp_struct *parameter, Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
   int i, j;
   int x, y;
   screeninfo_struct sinfo;
   vdp2rotationparameterfp_struct *p=&parameter[info->rotatenum];
   clipping_struct clip[2];
   u32 linewnd0addr, linewnd1addr;

   clip[0].xstart = clip[0].ystart = clip[0].xend = clip[0].yend = 0;
   clip[1].xstart = clip[1].ystart = clip[1].xend = clip[1].yend = 0;
   ReadWindowData(info->wctl, clip, regs);
   linewnd0addr = linewnd1addr = 0;
   ReadLineWindowData(&info->islinewindow, info->wctl, &linewnd0addr, &linewnd1addr, regs);

   Vdp2ReadRotationTableFP(info->rotatenum, p, regs, ram);
#ifdef MERCURYGX2_VDP2_COEF_CRAM
   p->coefcram = (regs->RAMCTL >> 15) & 1;
   p->coefcramptr = color_ram;
#endif

   if (!p->coefenab)
   {
      fixed32 xmul, ymul, C, F;

      // Since coefficients aren't being used, we can simplify the drawing process
      if (IsScreenRotatedFP(p))
      {
         // No rotation
         info->x = touint(mulfixed(p->kx, (p->Xst - p->Px)) + p->Px + p->Mx);
         info->y = touint(mulfixed(p->ky, (p->Yst - p->Py)) + p->Py + p->My);
         info->coordincx = tofloat(p->kx);
         info->coordincy = tofloat(p->ky);
      }
      else
      {
         GenerateRotatedVarFP(p, &xmul, &ymul, &C, &F);

         // Do simple rotation
         CalculateRotationValuesFP(p);

         SetupScreenVars(info, &sinfo, info->PlaneAddr, regs);
#ifdef MERCURYGX2_VG
         if (mercury_vg_desc) {
            const int hb = VG_HDR(info->titan_which_layer);
            VgHeaderScreen(info->titan_which_layer, VG_KIND_ROT, info, &sinfo, regs);
            VgWs(hb + H_ROWS, vdp2height < VgLayerRows() ? vdp2height : VgLayerRows());
            VgWs(hb + H_R_SIMPLE, 1);
            VgWs(hb + H_HIRES, vdp2_x_hires);
            VgWs(hb + H_R_USERPW, 0);
            VgWs(hb + H_R_HASP2, 0);
            VgClearRows(info->titan_which_layer, VgLayerRows());
         }
#endif

         for (j = 0; j < vdp2height; j++)
         {
            info->LoadLineParams(info, &sinfo, j, lines);
            ReadLineWindowClip(info->islinewindow, clip, &linewnd0addr, &linewnd1addr, ram, regs);

#ifdef MERCURYGX2_VG
            if (mercury_vg_desc) {
               if (j < VgLayerRows()) {
                  const int lb = VG_LINE(info->titan_which_layer, j);
                  VgLineCommon(lb, j, clip, info);
                  VgPlaneTable(lb + L_PLANETBL, sinfo.planetbl);
                  VgRotParam(lb + L_P, p, xmul, ymul, C, F, 0, 0);
               }
            } else
#endif
            for (i = 0; i < rbg0width; i++)
            {
               u32 color, dot;

               if (!TestBothWindow(info->wctl, clip, i, j))
                  continue;

               x = GenerateRotatedXPosFP(p, i, xmul, ymul, C) & sinfo.xmask;
               y = GenerateRotatedYPosFP(p, i, xmul, ymul, F) & sinfo.ymask;

               // Convert coordinates into graphics
               if (!info->isbitmap)
               {
                  // Tile
                  Vdp2MapCalcXY(info, &x, &y, &sinfo, regs, ram,0);
               }
 
               // Fetch pixel
               if (!Vdp2FetchPixel(info, x, y, &color, &dot, ram, info->charaddr,info->paladdr, color_ram))
               {
                  continue;
               }

               Rbg0PutPixel(info, color, dot, i, j);
            }
            xmul += p->deltaXst;
            ymul += p->deltaYst;
         }

         return;
      }
   }
   else
   {
      fixed32 xmul, ymul, C, F;
      u32 coefx, coefy;
      u32 rcoefx, rcoefy;
      u32 lineAddr, lineColor, lineInc;
      u16 lineColorAddr;

      fixed32 xmul2, ymul2, C2, F2;
      u32 coefx2, coefy2;
      u32 rcoefx2, rcoefy2;
      screeninfo_struct sinfo2;
      vdp2rotationparameterfp_struct *p2 = NULL;

      clipping_struct rpwindow[2];
      int userpwindow = 0;
      int isrplinewindow = 0;
      u32 rplinewnd0addr, rplinewnd1addr;

      if ((regs->RPMD & 3) == 2)
         p2 = &parameter[1 - info->rotatenum];
      else if ((regs->RPMD & 3) == 3)
      {
         ReadWindowData(regs->WCTLD, rpwindow, regs);
         rplinewnd0addr = rplinewnd1addr = 0;
         ReadLineWindowData(&isrplinewindow, regs->WCTLD, &rplinewnd0addr, &rplinewnd1addr, regs);
         userpwindow = 1;
         p2 = &parameter[1 - info->rotatenum];
      }

      GenerateRotatedVarFP(p, &xmul, &ymul, &C, &F);

      // Rotation using Coefficient Tables(now this stuff just gets wacky. It
      // has to be done in software, no exceptions)
      CalculateRotationValuesFP(p);

      SetupScreenVars(info, &sinfo, p->PlaneAddr, regs);
      coefx = coefy = 0;
      rcoefx = rcoefy = 0;

      if (p2 != NULL)
      {
         Vdp2ReadRotationTableFP(1 - info->rotatenum, p2, regs, ram);
#ifdef MERCURYGX2_VDP2_COEF_CRAM
         p2->coefcram = (regs->RAMCTL >> 15) & 1;
         p2->coefcramptr = color_ram;
#endif
         GenerateRotatedVarFP(p2, &xmul2, &ymul2, &C2, &F2);
         CalculateRotationValuesFP(p2);
         SetupScreenVars(info, &sinfo2, p2->PlaneAddr, regs);
         coefx2 = coefy2 = 0;
         rcoefx2 = rcoefy2 = 0;
      }

#ifdef MERCURYGX2_VDP2_COEF_CRAM
      /* Mednafen: CRKTE alone enables the per-dot coefficients */
      if (!(regs->RAMCTL & 0x8000) && Rbg0CheckRam(regs))//sonic r / all star baseball 97
#else
      if (Rbg0CheckRam(regs))//sonic r / all star baseball 97
#endif
      {
         if (p->coefenab && p->coefmode == 0)
         {
            p->deltaKAx = 0;
         }

         if (p2 && p2->coefenab && p2->coefmode == 0)
         {
            p2->deltaKAx = 0;
         }
      }

      if (info->linescreen)
      {
         if ((info->rotatenum == 0) && (regs->KTCTL & 0x10))
            info->linescreen = 2;
         else if (regs->KTCTL & 0x1000)
            info->linescreen = 3;
         if (regs->VRSIZE & 0x8000)
            lineAddr = (regs->LCTA.all & 0x7FFFF) << 1;
         else
            lineAddr = (regs->LCTA.all & 0x3FFFF) << 1;

         lineInc = regs->LCTA.part.U & 0x8000 ? 2 : 0;
      }
#ifdef MERCURYGX2_VG
      if (mercury_vg_desc) {
         const int hb = VG_HDR(info->titan_which_layer);
         VgHeaderScreen(info->titan_which_layer, VG_KIND_ROT, info, &sinfo, regs);
         VgWs(hb + H_ROWS, rbg0height < VgLayerRows() ? rbg0height : VgLayerRows());
         VgWs(hb + H_R_SIMPLE, 0);
         VgWs(hb + H_HIRES, vdp2_x_hires);
         VgWs(hb + H_R_USERPW, userpwindow);
         VgWs(hb + H_R_RPWCTL, regs->WCTLD);
         VgWs(hb + H_R_HASP2, p2 != NULL);
         if (p2 != NULL) VgPlaneTable(hb + H_R_P2TBL, sinfo2.planetbl);
         VgClearRows(info->titan_which_layer, VgLayerRows());
      }
#endif

      for (j = 0; j < rbg0height; j++)
      {
         if (p->deltaKAx == 0)
         {
            Vdp2ReadCoefficientFP(p,
                                  p->coeftbladdr +
                                  (coefy + touint(rcoefy)) *
                                  p->coefdatasize, ram);
         }
         if ((p2 != NULL) && p2->coefenab && (p2->deltaKAx == 0))
         {
            Vdp2ReadCoefficientFP(p2,
                                  p2->coeftbladdr +
                                  (coefy2 + touint(rcoefy2)) *
                                  p2->coefdatasize, ram);
         }

         if (info->linescreen > 1)
         {
            lineColorAddr = (T1ReadWord(ram, lineAddr) & 0x780) | p->linescreen;
            lineColor = Vdp2ColorRamGetColor(lineColorAddr, color_ram);
            lineAddr += lineInc;
            TitanPutLineHLine(info->linescreen, j, COLSAT2YAB32(0x3F, lineColor));
         }

         info->LoadLineParams(info, &sinfo, j, lines);
         ReadLineWindowClip(info->islinewindow, clip, &linewnd0addr, &linewnd1addr, ram, regs);

         if (userpwindow)
            ReadLineWindowClip(isrplinewindow, rpwindow, &rplinewnd0addr, &rplinewnd1addr, ram, regs);

#ifdef MERCURYGX2_VG
         if (mercury_vg_desc) {
            if (j < VgLayerRows()) {
               const int lb = VG_LINE(info->titan_which_layer, j);
               VgLineCommon(lb, j, clip, info);
               VgPlaneTable(lb + L_PLANETBL, sinfo.planetbl);
               if (userpwindow) VgClip(lb + L_RPCLIP, rpwindow);
               VgRotParam(lb + L_P, p, xmul, ymul, C, F, coefy, rcoefy);
               if (p2 != NULL) VgRotParam(lb + L_P2, p2, xmul2, ymul2, C2, F2, coefy2, rcoefy2);
            }
            VgRotAdvance(p, coefy, rcoefy, ram);
            if (p2 != NULL && p2->coefenab) VgRotAdvance(p2, coefy2, rcoefy2, ram);
         } else
#endif
         for (i = 0; i < rbg0width; i++)
         {
            u32 color, dot;

            if (p->deltaKAx != 0)
            {
               Vdp2ReadCoefficientFP(p,
                                     p->coeftbladdr +
                                     (coefy + coefx + toint(rcoefx + rcoefy)) *
                                     p->coefdatasize, ram);
               coefx += toint(p->deltaKAx);
               rcoefx += decipart(p->deltaKAx);
            }
            if ((p2 != NULL) && p2->coefenab && (p2->deltaKAx != 0))
            {
               Vdp2ReadCoefficientFP(p2,
                                     p2->coeftbladdr +
                                     (coefy2 + coefx2 + toint(rcoefx2 + rcoefy2)) *
                                     p2->coefdatasize, ram);
               coefx2 += toint(p2->deltaKAx);
               rcoefx2 += decipart(p2->deltaKAx);
            }

            if (!TestBothWindow(info->wctl, clip, i, j))
               continue;

            if (((! userpwindow) && p->msb) || (userpwindow && (! TestBothWindow(regs->WCTLD, rpwindow, i, j))))
            {
               if ((p2 == NULL) || (p2->coefenab && p2->msb)) continue;

               x = GenerateRotatedXPosFP(p2, i, xmul2, ymul2, C2);
               y = GenerateRotatedYPosFP(p2, i, xmul2, ymul2, F2);

               switch(p2->screenover) {
                  case 0:
                     x &= sinfo2.xmask;
                     y &= sinfo2.ymask;
                     break;
                  case 1:
                     VDP2LOG("Screen-over mode 1 not implemented");
                     x &= sinfo2.xmask;
                     y &= sinfo2.ymask;
                     break;
                  case 2:
                     if ((x > sinfo2.xmask) || (y > sinfo2.ymask)) continue;
                     break;
                  case 3:
                     if ((x > 512) || (y > 512)) continue;
               }

               // Convert coordinates into graphics
               if (!info->isbitmap)
               {
                  // Tile
                  Vdp2MapCalcXY(info, &x, &y, &sinfo2, regs, ram, 0);
               }
            }
            else if (p->msb) continue;
            else
            {
               x = GenerateRotatedXPosFP(p, i, xmul, ymul, C);
               y = GenerateRotatedYPosFP(p, i, xmul, ymul, F);

               switch(p->screenover) {
                  case 0:
                     x &= sinfo.xmask;
                     y &= sinfo.ymask;
                     break;
                  case 1:
                     VDP2LOG("Screen-over mode 1 not implemented");
                     x &= sinfo.xmask;
                     y &= sinfo.ymask;
                     break;
                  case 2:
                     if ((x > sinfo.xmask) || (y > sinfo.ymask)) continue;
                     break;
                  case 3:
                     if ((x > 512) || (y > 512)) continue;
               }

               // Convert coordinates into graphics
               if (!info->isbitmap)
               {
                  // Tile
                  Vdp2MapCalcXY(info, &x, &y, &sinfo, regs, ram, 0);
               }
            }

            // Fetch pixel
            if (!Vdp2FetchPixel(info, x, y, &color, &dot, ram, info->charaddr, info->paladdr, color_ram))
            {
               continue;
            }

            Rbg0PutPixel(info, color, dot, i, j);
         }
         xmul += p->deltaXst;
         ymul += p->deltaYst;
         coefx = 0;
         rcoefx = 0;
         coefy += toint(p->deltaKAst);
         rcoefy += decipart(p->deltaKAst);

         if (p2 != NULL)
         {
            xmul2 += p2->deltaXst;
            ymul2 += p2->deltaYst;
            if (p2->coefenab)
            {
               coefx2 = 0;
               rcoefx2 = 0;
               coefy2 += toint(p2->deltaKAst);
               rcoefy2 += decipart(p2->deltaKAst);
            }
         }
      }
      return;
   }

   Vdp2DrawScroll(info, lines, regs, ram, color_ram, cell_data);
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_VG_ASYNC
/* Back and line screens drawn by the describe job with the geometry of
 * DrawStart's moment (before VBLANK-OUT's resolution update), as serially. */
static int mercury_vg_bl_lines, mercury_vg_bl_width, mercury_vg_bl_pending;
#if defined(MERCURYGX2_VG_SPLIT) && defined(MERCURYGX2_VDP2_GPU) && !defined(MERCURYGX2_VG_CHECK)
/* 78: drawn for the GPU compositor, which reads the first pixel of each back
   screen line (C_BACK): the rest of the line only matters to the CPU renderer */
static int mercury_vg_bl_first;
/* 0.4.1: the owner draws the deferred back screen the same way (when no job
   took it: Fighters Megamix spent ~6% of the emulation core filling whole
   704-pixel lines); a CPU-rendered image (no packet) makes the lines whole
   first. The back screen has one color per line, so it is the same image. */
static int mercury_vg_bl_partial;
void TitanPutBackFirst(s32 y, u32 color, int width);
void TitanExpandBackLine(s32 y, int width);
#define MGX_BL_PUT(y,c) (mercury_vg_bl_first ? TitanPutBackFirst((y),(c),mercury_vg_bl_width) : TitanPutBackHLineW((y),(c),mercury_vg_bl_width))
#else
#define MGX_BL_PUT(y,c) TitanPutBackHLineW((y),(c),mercury_vg_bl_width)
#endif
#define MGX_BL_LINES mercury_vg_bl_lines
#else
#define MGX_BL_LINES vdp2height
#define MGX_BL_PUT(y,c) TitanPutBackHLine((y),(c))
#endif
static void Vdp2DrawBackScreen(void)
{
   int i, j;

   // Only draw black if TVMD's DISP and BDCLMD bits are cleared
   if ((Vdp2Regs->TVMD & 0x8000) == 0 && (Vdp2Regs->TVMD & 0x100) == 0)
   {
      // Draw Black
      for (j = 0; j < MGX_BL_LINES; j++)
         MGX_BL_PUT(j, COLSAT2YAB32(0x3F, 0));
   }
   else
   {
      // Draw Back Screen
      u32 scrAddr;
      u16 dot;
      vdp2draw_struct info = { 0 };

      ReadVdp2ColorOffset(Vdp2Regs, &info, (1 << 5), 0);

      if (Vdp2Regs->VRSIZE & 0x8000)
         scrAddr = (((Vdp2Regs->BKTAU & 0x7) << 16) | Vdp2Regs->BKTAL) * 2;
      else
         scrAddr = (((Vdp2Regs->BKTAU & 0x3) << 16) | Vdp2Regs->BKTAL) * 2;

      if (Vdp2Regs->BKTAU & 0x8000)
      {
         // Per Line
         for (i = 0; i < MGX_BL_LINES; i++)
         {
            dot = T1ReadWord(Vdp2Ram, scrAddr);
            scrAddr += 2;

            MGX_BL_PUT(i, info.PostPixelFetchCalc(&info, COLSAT2YAB16(0x3f, dot)));
         }
      }
      else
      {
         // Single Color
         dot = T1ReadWord(Vdp2Ram, scrAddr);

         for (j = 0; j < MGX_BL_LINES; j++)
            MGX_BL_PUT(j, info.PostPixelFetchCalc(&info, COLSAT2YAB16(0x3f, dot)));
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

static void Vdp2DrawLineScreen(void)
{
   u32 scrAddr;
   u16 color;
   u32 dot;
   int i;
	int alpha;

   /* no need to go further if no screen is using the line screen */
   if (Vdp2Regs->LNCLEN == 0)
      return;

   if (Vdp2Regs->VRSIZE & 0x8000)
      scrAddr = (Vdp2Regs->LCTA.all & 0x7FFFF) << 1;
   else
      scrAddr = (Vdp2Regs->LCTA.all & 0x3FFFF) << 1;

   alpha = (Vdp2Regs->CCRLB & 0x1f) << 1;

   if (Vdp2Regs->LCTA.part.U & 0x8000)
   {
      /* per line */
      for (i = 0; i < MGX_BL_LINES; i++)
      {
         color = T1ReadWord(Vdp2Ram, scrAddr) & 0x7FF;
         dot = Vdp2ColorRamGetColor(color, Vdp2ColorRam);
         scrAddr += 2;

         TitanPutLineHLine(1, i, COLSAT2YAB32(alpha, dot));
      }
   }
   else
   {
      /* single color, implemented but not tested... */
      color = T1ReadWord(Vdp2Ram, scrAddr) & 0x7FF;
      dot = Vdp2ColorRamGetColor(color, Vdp2ColorRam);
      for (i = 0; i < MGX_BL_LINES; i++)
         TitanPutLineHLine(1, i, COLSAT2YAB32(alpha, dot));
   }
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsNBG0(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   ReadVdp2ColorOffset(regs, info, 0x1, 0x1);
   info->specialprimode = regs->SFPRMD & 0x3;
   info->enable = regs->BGON & 0x1 || regs->BGON & 0x20;//nbg0 or rbg1
   GeneratePlaneAddrTable(info, sinfo->planetbl, info->PlaneAddr, regs);//sonic 2, 2 player mode
}

//////////////////////////////////////////////////////////////////////////////

static void Vdp2DrawNBG0(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
   vdp2draw_struct info = { 0 };
   vdp2rotationparameterfp_struct parameter[2];

   info.titan_which_layer = TITAN_NBG0;
   info.titan_shadow_enabled = (regs->SDCTL >> 0) & 1;

   parameter[0].PlaneAddr = (void FASTCALL (*)(void *, int, Vdp2*))&Vdp2ParameterAPlaneAddr;
   parameter[1].PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterBPlaneAddr;

   if (regs->BGON & 0x20)
   {
      // RBG1 mode
      info.enable = regs->BGON & 0x20;

      // Read in Parameter B
      Vdp2ReadRotationTableFP(1, &parameter[1], regs, ram);

      if((info.isbitmap = regs->CHCTLA & 0x2) != 0)
      {
         // Bitmap Mode
         ReadBitmapSize(&info, regs->CHCTLA >> 2, 0x3);

         info.charaddr = (regs->MPOFR & 0x70) * 0x2000;
         info.paladdr = (regs->BMPNA & 0x7) << 8;
         info.flipfunction = 0;
         info.specialfunction = 0;
         info.specialcolorfunction = (regs->BMPNA & 0x10) >> 4;
      }
      else
      {
         // Tile Mode
         info.mapwh = 4;
         ReadPlaneSize(&info, regs->PLSZ >> 12);
         ReadPatternData(&info, regs->PNCN0, regs->CHCTLA & 0x1);
      }

      info.rotatenum = 1;
      info.rotatemode = 0;
      info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterBPlaneAddr;
   }
   else if (regs->BGON & 0x1)
   {
      // NBG0 mode
      info.enable = regs->BGON & 0x1;

      if((info.isbitmap = regs->CHCTLA & 0x2) != 0)
      {
         // Bitmap Mode
         ReadBitmapSize(&info, regs->CHCTLA >> 2, 0x3);

         info.x = regs->SCXIN0 & 0x7FF;
         info.y = regs->SCYIN0 & 0x7FF;

         info.charaddr = (regs->MPOFN & 0x7) * 0x20000;
         info.paladdr = (regs->BMPNA & 0x7) << 8;
         info.flipfunction = 0;
         info.specialfunction = 0;
         info.specialcolorfunction = (regs->BMPNA & 0x10) >> 4;
      }
      else
      {
         // Tile Mode
         info.mapwh = 2;

         ReadPlaneSize(&info, regs->PLSZ);

         info.x = regs->SCXIN0 & 0x7FF;
         info.y = regs->SCYIN0 & 0x7FF;
         ReadPatternData(&info, regs->PNCN0, regs->CHCTLA & 0x1);
      }

      info.coordincx = (regs->ZMXN0.all & 0x7FF00) / (float) 65536;
      info.coordincy = (regs->ZMYN0.all & 0x7FF00) / (float) 65536;
      info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2NBG0PlaneAddr;
   }

   info.transparencyenable = !(regs->BGON & 0x100);
   info.specialprimode = regs->SFPRMD & 0x3;

   info.colornumber = (regs->CHCTLA & 0x70) >> 4;

   if (regs->CCCTL & 0x201)
      info.alpha = ((~regs->CCRNA & 0x1F) << 1) + 1;
   else
      info.alpha = 0x3F;
   if ((regs->CCCTL & 0x201) == 0x201) info.alpha |= 0x80;
   else if ((regs->CCCTL & 0x101) == 0x101) info.alpha |= 0x80;
   info.specialcolormode = regs->SFCCMD & 0x3;
   if (regs->SFSEL & 0x1)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x1)
      info.linescreen = 1;

   info.coloroffset = (regs->CRAOFA & 0x7) << 8;
   ReadVdp2ColorOffset(regs, &info, 0x1, 0x1);
   info.priority = regs->PRINA & 0x7;

   if (!(info.enable & Vdp2External.disptoggle))
      return;

   ReadMosaicData(&info, 0x1, regs);
   ReadLineScrollData(&info, regs->SCRCTL & 0xFF, regs->LSTA0.all);
   if (regs->SCRCTL & 1)
   {
      info.isverticalscroll = 1;
      info.verticalscrolltbl = (regs->VCSTA.all & 0x7FFFE) << 1;
      if (regs->SCRCTL & 0x100)
         info.verticalscrollinc = 8;
      else
         info.verticalscrollinc = 4;
   }
   else
      info.isverticalscroll = 0;
   info.wctl = regs->WCTLA;

   info.LoadLineParams = (void (*)(void *, void *,int ,Vdp2*)) LoadLineParamsNBG0;

   if (info.enable == 1)
   {
      // NBG0 draw
      Vdp2DrawScroll(&info, lines, regs, ram, color_ram, cell_data);
   }
   else
   {
      // RBG1 draw
      Vdp2DrawRotationFP(&info, parameter, lines, regs, ram, color_ram, cell_data);
   }
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsNBG1(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   ReadVdp2ColorOffset(regs, info, 0x2, 0x2);
   info->specialprimode = (regs->SFPRMD >> 2) & 0x3;
   info->enable = regs->BGON & 0x2;//f1 challenge map when zoomed out
   GeneratePlaneAddrTable(info, sinfo->planetbl, info->PlaneAddr, regs);
}

//////////////////////////////////////////////////////////////////////////////

static void Vdp2DrawNBG1(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
   vdp2draw_struct info = { 0 };

   info.titan_which_layer = TITAN_NBG1;
   info.titan_shadow_enabled = (regs->SDCTL >> 1) & 1;

   info.enable = regs->BGON & 0x2;
   info.transparencyenable = !(regs->BGON & 0x200);
   info.specialprimode = (regs->SFPRMD >> 2) & 0x3;

   info.colornumber = (regs->CHCTLA & 0x3000) >> 12;

   if((info.isbitmap = regs->CHCTLA & 0x200) != 0)
   {
      ReadBitmapSize(&info, regs->CHCTLA >> 10, 0x3);

      info.x = regs->SCXIN1 & 0x7FF;
      info.y = regs->SCYIN1 & 0x7FF;

      info.charaddr = ((regs->MPOFN & 0x70) >> 4) * 0x20000;
      info.paladdr = regs->BMPNA & 0x700;
      info.flipfunction = 0;
      info.specialfunction = 0;
      info.specialcolorfunction = (regs->BMPNA & 0x1000) >> 12;
   }
   else
   {
      info.mapwh = 2;

      ReadPlaneSize(&info, regs->PLSZ >> 2);

      info.x = regs->SCXIN1 & 0x7FF;
      info.y = regs->SCYIN1 & 0x7FF;

      ReadPatternData(&info, regs->PNCN1, regs->CHCTLA & 0x100);
   }

   if (regs->CCCTL & 0x202)
      info.alpha = ((~regs->CCRNA & 0x1F00) >> 7) + 1;
   else
      info.alpha = 0x3F;
   if ((regs->CCCTL & 0x202) == 0x202) info.alpha |= 0x80;
   else if ((regs->CCCTL & 0x102) == 0x102) info.alpha |= 0x80;
   info.specialcolormode = (regs->SFCCMD >> 2) & 0x3;
   if (regs->SFSEL & 0x2)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x2)
      info.linescreen = 1;

   info.coloroffset = (regs->CRAOFA & 0x70) << 4;
   ReadVdp2ColorOffset(regs, &info, 0x2, 0x2);
   info.coordincx = (regs->ZMXN1.all & 0x7FF00) / (float) 65536;
   info.coordincy = (regs->ZMYN1.all & 0x7FF00) / (float) 65536;

   info.priority = (regs->PRINA >> 8) & 0x7;
   info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2NBG1PlaneAddr;

   if (!(info.enable & Vdp2External.disptoggle) ||
       (regs->BGON & 0x1 && (regs->CHCTLA & 0x70) >> 4 == 4)) // If NBG0 16M mode is enabled, don't draw
      return;

   ReadMosaicData(&info, 0x2, regs);
   ReadLineScrollData(&info, regs->SCRCTL >> 8, regs->LSTA1.all);
   if (regs->SCRCTL & 0x100)
   {
      info.isverticalscroll = 1;
      if (regs->SCRCTL & 0x1)
      {
         info.verticalscrolltbl = 4 + ((regs->VCSTA.all & 0x7FFFE) << 1);
         info.verticalscrollinc = 8;
      }
      else
      {
         info.verticalscrolltbl = (regs->VCSTA.all & 0x7FFFE) << 1;
         info.verticalscrollinc = 4;
      }
   }
   else
      info.isverticalscroll = 0;
   info.wctl = regs->WCTLA >> 8;

   info.LoadLineParams = (void(*)(void *, void*, int, Vdp2*)) LoadLineParamsNBG1;

   Vdp2DrawScroll(&info, lines, regs, ram, color_ram, cell_data);
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsNBG2(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   ReadVdp2ColorOffset(regs, info, 0x4, 0x4);
   info->specialprimode = (regs->SFPRMD >> 4) & 0x3;
   info->enable = regs->BGON & 0x4;
   GeneratePlaneAddrTable(info, sinfo->planetbl, info->PlaneAddr, regs);
}

//////////////////////////////////////////////////////////////////////////////

static void Vdp2DrawNBG2(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
   vdp2draw_struct info = { 0 };

   info.titan_which_layer = TITAN_NBG2;
   info.titan_shadow_enabled = (regs->SDCTL >> 2) & 1;

   info.enable = regs->BGON & 0x4;
   info.transparencyenable = !(regs->BGON & 0x400);
   info.specialprimode = (regs->SFPRMD >> 4) & 0x3;

   info.colornumber = (regs->CHCTLB & 0x2) >> 1;	
   info.mapwh = 2;

   ReadPlaneSize(&info, regs->PLSZ >> 4);
   info.x = regs->SCXN2 & 0x7FF;
   info.y = regs->SCYN2 & 0x7FF;
   ReadPatternData(&info, regs->PNCN2, regs->CHCTLB & 0x1);
    
   if (regs->CCCTL & 0x204)
      info.alpha = ((~regs->CCRNB & 0x1F) << 1) + 1;
   else
      info.alpha = 0x3F;
   if ((regs->CCCTL & 0x204) == 0x204) info.alpha |= 0x80;
   else if ((regs->CCCTL & 0x104) == 0x104) info.alpha |= 0x80;
   info.specialcolormode = (regs->SFCCMD >> 4) & 0x3;
   if (regs->SFSEL & 0x4)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x4)
      info.linescreen = 1;

   info.coloroffset = regs->CRAOFA & 0x700;
   ReadVdp2ColorOffset(regs, &info, 0x4, 0x4);
   info.coordincx = info.coordincy = 1;

   info.priority = regs->PRINB & 0x7;
   info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2NBG2PlaneAddr;

   if (!(info.enable & Vdp2External.disptoggle) ||
      (regs->BGON & 0x1 && (regs->CHCTLA & 0x70) >> 4 >= 2)) // If NBG0 2048/32786/16M mode is enabled, don't draw
      return;

   ReadMosaicData(&info, 0x4, regs);
   info.islinescroll = 0;
   info.isverticalscroll = 0;
   info.wctl = regs->WCTLB;
   info.isbitmap = 0;

   info.LoadLineParams = (void(*)(void *,void*, int, Vdp2*)) LoadLineParamsNBG2;

   Vdp2DrawScroll(&info, lines, regs, ram, color_ram, cell_data);
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsNBG3(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   ReadVdp2ColorOffset(regs, info, 0x8, 0x8);
   info->specialprimode = (regs->SFPRMD >> 6) & 0x3;
   info->enable = regs->BGON & 0x8;
   GeneratePlaneAddrTable(info, sinfo->planetbl, info->PlaneAddr, regs);
}

//////////////////////////////////////////////////////////////////////////////

static void Vdp2DrawNBG3(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
   vdp2draw_struct info = { 0 };

   info.titan_which_layer = TITAN_NBG3;
   info.titan_shadow_enabled = (regs->SDCTL >> 3) & 1;

   info.enable = regs->BGON & 0x8;
   info.transparencyenable = !(regs->BGON & 0x800);
   info.specialprimode = (regs->SFPRMD >> 6) & 0x3;

   info.colornumber = (regs->CHCTLB & 0x20) >> 5;
	
   info.mapwh = 2;

   ReadPlaneSize(&info, regs->PLSZ >> 6);
   info.x = regs->SCXN3 & 0x7FF;
   info.y = regs->SCYN3 & 0x7FF;
   ReadPatternData(&info, regs->PNCN3, regs->CHCTLB & 0x10);

   if (regs->CCCTL & 0x208)
      info.alpha = ((~regs->CCRNB & 0x1F00) >> 7) + 1;
   else
      info.alpha = 0x3F;
   if ((regs->CCCTL & 0x208) == 0x208) info.alpha |= 0x80;
   else if ((regs->CCCTL & 0x108) == 0x108) info.alpha |= 0x80;
   info.specialcolormode = (regs->SFCCMD >> 6) & 0x3;
   if (regs->SFSEL & 0x8)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x8)
      info.linescreen = 1;

   info.coloroffset = (regs->CRAOFA & 0x7000) >> 4;
   ReadVdp2ColorOffset(regs, &info, 0x8, 0x8);
   info.coordincx = info.coordincy = 1;

   info.priority = (regs->PRINB >> 8) & 0x7;
   info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2NBG3PlaneAddr;

   if (!(info.enable & Vdp2External.disptoggle) ||
      (regs->BGON & 0x1 && (regs->CHCTLA & 0x70) >> 4 == 4) || // If NBG0 16M mode is enabled, don't draw
      (regs->BGON & 0x2 && (regs->CHCTLA & 0x3000) >> 12 >= 2)) // If NBG1 2048/32786 is enabled, don't draw
      return;

   ReadMosaicData(&info, 0x8, regs);
   info.islinescroll = 0;
   info.isverticalscroll = 0;
   info.wctl = regs->WCTLB >> 8;
   info.isbitmap = 0;

   info.LoadLineParams = (void(*)(void *, void*, int, Vdp2*)) LoadLineParamsNBG3;

   Vdp2DrawScroll(&info, lines, regs, ram, color_ram, cell_data);
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsRBG0(vdp2draw_struct * info, screeninfo_struct * sinfo, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   ReadVdp2ColorOffset(regs, info, 0x10, 0x10);
   info->specialprimode = (regs->SFPRMD >> 8) & 0x3;
}

//////////////////////////////////////////////////////////////////////////////

static void Vdp2DrawRBG0(Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data)
{
   vdp2draw_struct info = { 0 };
   vdp2rotationparameterfp_struct parameter[2];

   info.titan_which_layer = TITAN_RBG0;
   info.titan_shadow_enabled = (regs->SDCTL >> 4) & 1;

   parameter[0].PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterAPlaneAddr;
   parameter[1].PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterBPlaneAddr;

   info.enable = regs->BGON & 0x10;
   info.priority = regs->PRIR & 0x7;
   if (!(info.enable & Vdp2External.disptoggle))
      return;
   info.transparencyenable = !(regs->BGON & 0x1000);
   info.specialprimode = (regs->SFPRMD >> 8) & 0x3;

   info.colornumber = (regs->CHCTLB & 0x7000) >> 12;

   // Figure out which Rotation Parameter we're using
   switch (regs->RPMD & 0x3)
   {
      case 0:
         // Parameter A
         info.rotatenum = 0;
         info.rotatemode = 0;
         info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterAPlaneAddr;
         break;
      case 1:
         // Parameter B
         info.rotatenum = 1;
         info.rotatemode = 0;
         info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterBPlaneAddr;
         break;
      case 2:
         // Parameter A+B switched via coefficients
      case 3:
         // Parameter A+B switched via rotation parameter window
      default:
         info.rotatenum = 0;
         info.rotatemode = 1 + (regs->RPMD & 0x1);
         info.PlaneAddr = (void FASTCALL(*)(void *, int, Vdp2*))&Vdp2ParameterAPlaneAddr;
         break;
   }

   Vdp2ReadRotationTableFP(info.rotatenum, &parameter[info.rotatenum], regs, ram);

   if((info.isbitmap = regs->CHCTLB & 0x200) != 0)
   {
      // Bitmap Mode
      ReadBitmapSize(&info, regs->CHCTLB >> 10, 0x1);

      if (info.rotatenum == 0)
         // Parameter A
         info.charaddr = (regs->MPOFR & 0x7) * 0x20000;
      else
         // Parameter B
         info.charaddr = (regs->MPOFR & 0x70) * 0x2000;

      info.paladdr = (regs->BMPNB & 0x7) << 8;
      info.flipfunction = 0;
      info.specialfunction = 0;
      info.specialcolorfunction = (regs->BMPNB & 0x10) >> 4;
   }
   else
   {
      // Tile Mode
      info.mapwh = 4;

      if (info.rotatenum == 0)
         // Parameter A
         ReadPlaneSize(&info, regs->PLSZ >> 8);
      else
         // Parameter B
         ReadPlaneSize(&info, regs->PLSZ >> 12);

      ReadPatternData(&info, regs->PNCR, regs->CHCTLB & 0x100);
   }

   if (regs->CCCTL & 0x210)
      info.alpha = ((~regs->CCRR & 0x1F) << 1) + 1;
   else
      info.alpha = 0x3F;
   if ((regs->CCCTL & 0x210) == 0x210) info.alpha |= 0x80;
   else if ((regs->CCCTL & 0x110) == 0x110) info.alpha |= 0x80;
   info.specialcolormode = (regs->SFCCMD >> 8) & 0x3;
   if (regs->SFSEL & 0x10)
      info.specialcode = regs->SFCODE >> 8;
   else
      info.specialcode = regs->SFCODE & 0xFF;
   info.linescreen = 0;
   if (regs->LNCLEN & 0x10)
      info.linescreen = 1;

   info.coloroffset = (regs->CRAOFB & 0x7) << 8;

   ReadVdp2ColorOffset(regs, &info, 0x10, 0x10);
   info.coordincx = info.coordincy = 1;

   ReadMosaicData(&info, 0x10, regs);
   info.islinescroll = 0;
   info.isverticalscroll = 0;
   info.wctl = regs->WCTLC;

   info.LoadLineParams = (void(*)(void *, void*, int, Vdp2*)) LoadLineParamsRBG0;

   Vdp2DrawRotationFP(&info, parameter, lines, regs, ram, color_ram, cell_data);
}

//////////////////////////////////////////////////////////////////////////////

static void LoadLineParamsSprite(vdp2draw_struct * info, int line, Vdp2* lines)
{
   Vdp2 * regs;

   regs = Vdp2RestoreRegs(line, lines);
   if (regs == NULL) return;
   ReadVdp2ColorOffset(regs, info, 0x40, 0x40);
}

//////////////////////////////////////////////////////////////////////////////

struct {
   volatile int need_draw[6];
   volatile int draw_finished[6];
   Vdp2 lines[270];
   Vdp2 regs;
   u8 ram[0x80000];
   u8 color_ram[0x1000];
   struct CellScrollData cell_scroll_data[270];
}vidsoft_thread_context;

#define DECLARE_THREAD(NAME, LAYER, FUNC) \
void NAME(void * data) \
{ \
   for (;;) \
   { \
      if (vidsoft_thread_context.need_draw[LAYER]) \
      { \
         vidsoft_thread_context.need_draw[LAYER] = 0; \
         FUNC(vidsoft_thread_context.lines, &vidsoft_thread_context.regs, vidsoft_thread_context.ram, vidsoft_thread_context.color_ram, vidsoft_thread_context.cell_scroll_data); \
         vidsoft_thread_context.draw_finished[LAYER] = 1; \
      } \
      YabThreadSleep(); \
   } \
}

DECLARE_THREAD(VidsoftRbg0Thread, TITAN_RBG0, Vdp2DrawRBG0)
DECLARE_THREAD(VidsoftNbg0Thread, TITAN_NBG0, Vdp2DrawNBG0)
DECLARE_THREAD(VidsoftNbg1Thread, TITAN_NBG1, Vdp2DrawNBG1)
DECLARE_THREAD(VidsoftNbg2Thread, TITAN_NBG2, Vdp2DrawNBG2)
DECLARE_THREAD(VidsoftNbg3Thread, TITAN_NBG3, Vdp2DrawNBG3)

//////////////////////////////////////////////////////////////////////////////

void VIDSoftSetNumLayerThreads(int num)
{
   vidsoft_num_layer_threads = num;
}

//////////////////////////////////////////////////////////////////////////////

void VidsoftVdp1Thread(void* data)
{
   for (;;)
   {
      if (vidsoft_vdp1_thread_context.need_draw)
      {
         vidsoft_vdp1_thread_context.need_draw = 0;
#ifdef MERCURYGX2_VDP1_LANES
         MercuryVdp1DrawOwner(vidsoft_vdp1_thread_context.ram, &vidsoft_vdp1_thread_context.regs, vidsoft_vdp1_thread_context.back_framebuffer);
#else
         Vdp1DrawCommands(vidsoft_vdp1_thread_context.ram, &vidsoft_vdp1_thread_context.regs, vidsoft_vdp1_thread_context.back_framebuffer);
#endif
         memcpy(vdp1backframebuffer, vidsoft_vdp1_thread_context.back_framebuffer, 0x40000);
         vidsoft_vdp1_thread_context.draw_finished = 1;
      }

      YabThreadSleep();
   }
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_VDP1_ASYNC
void VidsoftWaitForVdp1ThreadUpstream()
#else
void VidsoftWaitForVdp1Thread()
#endif
{
   if (vidsoft_vdp1_thread_enabled)
   {
      while (!vidsoft_vdp1_thread_context.draw_finished){}
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftSetVdp1ThreadEnable(int b)
{
   vidsoft_vdp1_thread_enabled = b;

}

void VidsoftSpriteThread(void * data)
{
   for (;;)
   {
      if (vidsoft_thread_context.need_draw[TITAN_SPRITE])
      {
         vidsoft_thread_context.need_draw[TITAN_SPRITE] = 0;
         VidsoftDrawSprite(&vidsoft_thread_context.regs, sprite_window_mask, vdp1frontframebuffer, vidsoft_thread_context.ram, Vdp1Regs,vidsoft_thread_context.lines, vidsoft_thread_context.color_ram);
         vidsoft_thread_context.draw_finished[TITAN_SPRITE] = 1;
      }
      YabThreadSleep();
   }
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_VDP2_GPU
static void VgSessionReset(void);
#endif
int VIDSoftInit(void)
{
#ifdef MERCURYGX2_VDP2_GPU
   VgSessionReset();
#endif
#ifdef MERCURYGX2_ACCELERATED
   mercury_gpu_layers=mercury_gpu_attempt=0;
#endif
#ifdef MERCURYGX2_TILE_CACHE
   MercuryTileReset();
#endif

   int i;
#ifdef MERCURYGX2_PARALLEL_VIDEO
   int j;
   for(i=0;i<16;++i)for(j=0;j<1024;++j)
      mercury_mosaic_table[i][j]=j/(i+1)*(i+1);
#endif

   if (TitanInit() == -1)
      return -1;

   if ((dispbuffer = (pixel_t *)calloc(sizeof(pixel_t), 704 * 512)) == NULL)
      return -1;

   // Initialize VDP1 framebuffer 1
   if ((vdp1framebuffer[0] = (u8 *)calloc(sizeof(u8), 0x40000)) == NULL)
      return -1;

   // Initialize VDP1 framebuffer 2
   if ((vdp1framebuffer[1] = (u8 *)calloc(sizeof(u8), 0x40000)) == NULL)
      return -1;

   vdp1backframebuffer = vdp1framebuffer[0];
   vdp1frontframebuffer = vdp1framebuffer[1];
   rbg0width = vdp2width = 320;
   vdp2height = 224;

#ifdef USE_OPENGL
   if (VideoUseGL)
      if (VIDSoftSetupGL() != 0)
         return -1;
#endif

   for (i = 0; i < 6; i++)
   {
      vidsoft_thread_context.draw_finished[i] = 1;
      vidsoft_thread_context.need_draw[i] = 0;
   }

   vidsoft_vdp1_thread_context.need_draw = 0;
   vidsoft_vdp1_thread_context.draw_finished = 1;
   YabThreadStart(YAB_THREAD_VIDSOFT_VDP1, VidsoftVdp1Thread, 0);

   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_RBG0, VidsoftRbg0Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_NBG0, VidsoftNbg0Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_NBG1, VidsoftNbg1Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_NBG2, VidsoftNbg2Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_NBG3, VidsoftNbg3Thread, 0);
   YabThreadStart(YAB_THREAD_VIDSOFT_LAYER_SPRITE, VidsoftSpriteThread, 0);

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftSetBilinear(int b)
{
   bilinear = b;
}

//////////////////////////////////////////////////////////////////////////////

int VIDSoftSetupGL(void)
{
#ifdef USE_OPENGL
   GLint status;
   GLint texAttrib;
   GLint posAttrib;

   // Shader sources
   const GLchar* vshader_src =
      "#version 330 core\n"
      "in vec2 position;"
      "in vec2 texcoord;"
      "out vec2 outcoord;"
      "void main() {"
      "   outcoord = texcoord;"
      "   gl_Position = vec4(position, 0.0, 1.0);"
      "}";

   const GLchar* fshader_src =
      "#version 330 core\n"
      "in vec2 outcoord;"
      "out vec4 fragcolor;"
      "uniform sampler2D sattex;"
      "void main() {"
      "   fragcolor = texture(sattex, outcoord);"
      "}";

   const float vertices[16] = {
      -1.0f, -1.0f, // Vertex 1 (X, Y)
      -1.0f, 1.0f,  // Vertex 2 (X, Y)
      1.0f, -1.0f,  // Vertex 3 (X, Y)
      1.0f, 1.0f,   // Vertex 4 (X, Y)
      0.0, 1.0,     // Texture 1 (X, Y)
      0.0, 0.0,     // Texture 2 (X, Y)
      1.0, 1.0,     // Texture 3 (X, Y)
      1.0, 0.0      // Texture 4 (X, Y)
   };

   outputwidth = vdp2width;
   outputheight = vdp2height;

   glewInit();

   glGenVertexArrays(1, &vao);
   glBindVertexArray(vao);

   glGenBuffers(1, &vbo);
   glBindBuffer(GL_ARRAY_BUFFER, vbo);
   glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

   vshader = glCreateShader(GL_VERTEX_SHADER);
   glShaderSource(vshader, 1, &vshader_src, NULL);
   glCompileShader(vshader);

   glGetShaderiv(vshader, GL_COMPILE_STATUS, &status);
   if (status == GL_FALSE)
   {
      YGLLOG("Failed to compile vertex shader\n");
      return -1;
   }

   fshader = glCreateShader(GL_FRAGMENT_SHADER);
   glShaderSource(fshader, 1, &fshader_src, NULL);
   glCompileShader(fshader);

   glGetShaderiv(fshader, GL_COMPILE_STATUS, &status);
   if (status == GL_FALSE)
   {
      YGLLOG("Failed to compile fragment shader\n");
      return -1;
   }
	
   gl_shader_prog = glCreateProgram();
   glAttachShader(gl_shader_prog, vshader);
   glAttachShader(gl_shader_prog, fshader);

   glLinkProgram(gl_shader_prog);

   glValidateProgram(gl_shader_prog);
   glGetProgramiv(gl_shader_prog, GL_LINK_STATUS, &status);
   if (status == GL_FALSE)
   {
      YGLLOG("Failed to link shader program\n");
      return -1;
   }

   glUseProgram(gl_shader_prog);
	
   posAttrib = glGetAttribLocation(gl_shader_prog, "position");
   glEnableVertexAttribArray(posAttrib);
   glVertexAttribPointer(posAttrib, 2, GL_FLOAT, GL_FALSE, 0, 0);

   texAttrib = glGetAttribLocation(gl_shader_prog, "texcoord");
   glEnableVertexAttribArray(texAttrib);
   glVertexAttribPointer(texAttrib, 2, GL_FLOAT, GL_FALSE, 0, (void*)(8 * sizeof(GLfloat)));

   glGenTextures(1, &gl_texture_id);
   glActiveTexture(GL_TEXTURE0);
   glBindTexture(GL_TEXTURE_2D, gl_texture_id);

   if (bilinear) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); }
   else { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); }
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

   glViewport(0, 0, outputwidth, outputheight);

   glUniform1i(glGetUniformLocation(gl_shader_prog, "sattex"), 0);
#endif
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftDeInit(void)
{
#ifdef MERCURYGX2_VDP2_ASYNC
   MercuryVdp2Join();
#endif
#ifdef MERCURYGX2_VG_ASYNC
   MercuryVgJoin();
#endif
#ifdef MERCURYGX2_VIDEO_PIPE
   MercuryComposeDrop();mercury_last_tvmd=-1;mercury_pipe_image=mercury_compose_enabled=mercury_backline_pending=0;
#endif
#ifdef MERCURYGX2_VDP2_ASYNC
   mercury_vdp2_snap.ram_valid = 0;
#endif
#ifdef MERCURYGX2_VDP1_ASYNC
   MercuryVdp1Join();
   mercury_vdp1_job.ram_valid = 0;
#endif
#ifdef MERCURYGX2_ACCELERATED
   MercuryGpuVdp1Flush();
#endif

   if (dispbuffer)
   {
      free(dispbuffer);
      dispbuffer = NULL;
   }

   if (vdp1framebuffer[0])
      free(vdp1framebuffer[0]);

   if (vdp1framebuffer[1])
      free(vdp1framebuffer[1]);
   vdp1framebuffer[0] = vdp1framebuffer[1] = NULL;
   vdp1backframebuffer = vdp1frontframebuffer = NULL;
   TitanDeInit();
#ifdef USE_OPENGL
   if (VideoUseGL)
   {
      if (gl_texture_id) { glDeleteTextures(1, &gl_texture_id); }
      if (gl_shader_prog) { glDeleteProgram(gl_shader_prog); }
      if (vshader) { glDeleteShader(vshader); }
      if (fshader) { glDeleteShader(fshader); }
      if (vao) { glDeleteVertexArrays(1, &vao); }
      if (vbo) { glDeleteBuffers(1, &vbo); }
   }
#endif
}

//////////////////////////////////////////////////////////////////////////////

static int IsFullscreen = 0;

void VIDSoftResize(unsigned int w, unsigned int h, int on)
{
#ifdef USE_OPENGL
   if (VideoUseGL)
   {
      IsFullscreen = on;
      glClear(GL_COLOR_BUFFER_BIT);
      glViewport(0, 0, w, h);
      outputwidth = w;
      outputheight = h;
   }
#endif
}

//////////////////////////////////////////////////////////////////////////////

int VIDSoftIsFullscreen(void) {
   return IsFullscreen;
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_VDP1_DRAW_ON_SWAP
extern int mercury_vdp1_swapped;
#endif
int VIDSoftVdp1Reset(void)
{
#ifdef MERCURYGX2_VDP1_DRAW_ON_SWAP
   mercury_vdp1_swapped = 1;
#endif
#ifdef MERCURYGX2_VDP1_ASYNC
   MercuryVdp1Join();
   mercury_vdp1_job.ram_valid = 0;
#endif
#ifdef MERCURYGX2_ACCELERATED
   MercuryGpuVdp1Flush();
#endif

   Vdp1Regs->userclipX1 = Vdp1Regs->systemclipX1 = 0;
   Vdp1Regs->userclipY1 = Vdp1Regs->systemclipY1 = 0;
   Vdp1Regs->userclipX2 = Vdp1Regs->systemclipX2 = 512;
   Vdp1Regs->userclipY2 = Vdp1Regs->systemclipY2 = 256;
   
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_VDP1_ASYNC
static void VIDSoftVdp1DrawStartBodyGeometry(Vdp1* regs);
#endif
void VIDSoftVdp1DrawStartBody(Vdp1* regs, u8 * back_framebuffer)
{
#ifdef MERCURYGX2_ACCELERATED
   MercuryGpuVdp1Flush();
#endif
#ifdef MERCURYGX2_VDP1_ASYNC
   VIDSoftVdp1DrawStartBodyGeometry(regs);
   VIDSoftVdp1EraseFrameBuffer(regs, back_framebuffer);
}
static void VIDSoftVdp1DrawStartBodyGeometry(Vdp1* regs)
{
#endif
#ifdef MERCURYGX2_VDP2_ASYNC
   {
      /* The VDP2 rows read the front framebuffer with the current geometry:
         a change waits for them (rare; the serial order draws them first). */
      int il=(regs->FBCR & 8)?2:1,w=512,h=256,ps=2;
      if (regs->TVMR & 1) {ps=1; if (regs->TVMR & 2) {w=512;h=512;} else {w=1024;h=256;}}
      if (il!=vdp1interlace || w!=vdp1width || h!=vdp1height || ps!=vdp1pixelsize) MercuryVdp2WaitRows();
   }
#endif
#ifdef MERCURYGX2_VG_ASYNC
   {
      /* The describe job reads the VDP1 geometry: a change waits for it. */
      int il=(regs->FBCR & 8)?2:1,w=512,h=256,ps=2;
      if (regs->TVMR & 1) {ps=1; if (regs->TVMR & 2) {w=512;h=512;} else {w=1024;h=256;}}
      if (il!=vdp1interlace || w!=vdp1width || h!=vdp1height || ps!=vdp1pixelsize) MercuryVgJoin();
   }
#endif

   if (regs->FBCR & 8)
      vdp1interlace = 2;
   else
      vdp1interlace = 1;
   if (regs->TVMR & 0x1)
   {
      if (regs->TVMR & 0x2)
      {
         // Rotation 8-bit
         vdp1width = 512;
         vdp1height = 512;
      }
      else
      {
         // Normal 8-bit
         vdp1width = 1024;
         vdp1height = 256;
      }

      vdp1pixelsize = 1;
   }
   else
   {
      // Rotation/Normal 16-bit
      vdp1width = 512;
      vdp1height = 256;
      vdp1pixelsize = 2;
   }

#ifndef MERCURYGX2_VDP1_ASYNC
   VIDSoftVdp1EraseFrameBuffer(regs, back_framebuffer);
#endif

   //night warriors doesn't set clipping most frames and uses
   //the last part of the vdp1 framebuffer as scratch ram
   //the previously set clipping values need to be reused
}
//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1DrawStart()
{
#ifdef MERCURYGX2_VDP1_ASYNC
   MercuryVdp1Join();
   if (!vidsoft_vdp1_thread_enabled && mercury_vdp1_parallel && mgx_async_available())
   {
      /* Geometry and erase decision exactly as VIDSoftVdp1DrawStartBody and
       * VIDSoftVdp1EraseFrameBuffer take them, on the owner. */
      VIDSoftVdp1DrawStartBodyGeometry(Vdp1Regs);
      mercury_vdp1_job.erase=((Vdp1Regs->FBCR & 2) == 0) || Vdp1External.manualerase;
      if (mercury_vdp1_job.erase) Vdp1External.manualerase = 0;
      MercuryVdp1Snapshot();
      memcpy(&mercury_vdp1_job.regs, Vdp1Regs, sizeof(Vdp1));
      mercury_vdp1_job.target=vdp1backframebuffer;
      mercury_vdp1_job.pending=1;
#ifdef MERCURYGX2_VDP1_LANES
      /* two lanes when the second slot (core 0) exists: rows split */
      if (MercuryVdp1LanesSetup(mgx_async_available_slot(1)) == 2) {
         mgx_async_submit_slot(0, MercuryVdp1LaneJob, (void *)0);
         mgx_async_submit_slot(1, MercuryVdp1LaneJob, (void *)1);
      } else
#endif
      mgx_async_submit(MercuryVdp1Job,NULL);
      /* Same register results as the real walk (end/abort, LOPR/COPR, EDSR,
       * clipping and local coordinates), from the same RAM. */
      Vdp1FakeDrawCommands(Vdp1Ram, Vdp1Regs);
      return;
   }
#endif
   if (vidsoft_vdp1_thread_enabled)
   {
      VidsoftWaitForVdp1Thread();

      //take a snapshot of the vdp1 state, to be used by the thread
      memcpy(vidsoft_vdp1_thread_context.ram, Vdp1Ram, 0x80000);
      memcpy(&vidsoft_vdp1_thread_context.regs, Vdp1Regs, sizeof(Vdp1));
      memcpy(vidsoft_vdp1_thread_context.back_framebuffer, vdp1backframebuffer, 0x40000);

      VIDSoftVdp1DrawStartBody(&vidsoft_vdp1_thread_context.regs, vidsoft_vdp1_thread_context.back_framebuffer);

      //start thread
      vidsoft_vdp1_thread_context.draw_finished = 0;
      vidsoft_vdp1_thread_context.need_draw = 1;
      YabThreadWake(YAB_THREAD_VIDSOFT_VDP1);

      Vdp1FakeDrawCommands(Vdp1Ram, Vdp1Regs);
   }
   else
   {
      VIDSoftVdp1DrawStartBody(Vdp1Regs, vdp1backframebuffer);
#ifdef MERCURYGX2_VDP1_LANES
      MercuryVdp1DrawOwner(Vdp1Ram, Vdp1Regs, vdp1backframebuffer);
#else
      Vdp1DrawCommands(Vdp1Ram, Vdp1Regs, vdp1backframebuffer);
#endif
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1DrawEnd(void)
{
#ifdef MERCURYGX2_ACCELERATED
   MercuryGpuVdp1Flush();
#endif

}

//////////////////////////////////////////////////////////////////////////////

static INLINE u16  Vdp1ReadPattern16( u32 base, u32 offset , u8 * ram) {

   u16 dot = T1ReadByte(ram, (base + (offset >> 1)) & 0x7FFFF);
  if ((offset & 0x1) == 0) dot >>= 4; // Even pixel
  else dot &= 0xF; // Odd pixel
  return dot;
}

static INLINE u16  Vdp1ReadPattern64(u32 base, u32 offset, u8 * ram) {

   return T1ReadByte(ram, (base + offset) & 0x7FFFF) & 0x3F;
}

static INLINE u16  Vdp1ReadPattern128(u32 base, u32 offset, u8 * ram) {

   return T1ReadByte(ram, (base + offset) & 0x7FFFF) & 0x7F;
}

static INLINE u16  Vdp1ReadPattern256(u32 base, u32 offset, u8 * ram) {

   return T1ReadByte(ram, (base + offset) & 0x7FFFF) & 0xFF;
}

static INLINE u16  Vdp1ReadPattern64k(u32 base, u32 offset, u8 * ram) {

  return T1ReadWord(ram, ( base + 2*offset) & 0x7FFFF);
}

////////////////////////////////////////////////////////////////////////////////

static INLINE u32 alphablend16(u32 d, u32 s, u32 level)
{
	int r,g,b,sr,sg,sb,dr,dg,db;

	int invlevel = 256-level;
	sr = s & 0x001f; dr = d & 0x001f; 
	r = (sr*level + dr*invlevel)>>8; r&= 0x1f;
	sg = s & 0x03e0; dg = d & 0x03e0;
	g = (sg*level + dg*invlevel)>>8; g&= 0x03e0;
	sb = s & 0x7c00; db = d & 0x7c00;
	b = (sb*level + db*invlevel)>>8; b&= 0x7c00;
	return r|g|b;
}

typedef struct _COLOR_PARAMS
{
	double r,g,b;
} COLOR_PARAMS;

typedef union _COLOR { // xbgr x555
	struct {
#ifdef WORDS_BIGENDIAN
	u16 x:1;
	u16 b:5;
	u16 g:5;
	u16 r:5;
#else
     u16 r:5;
     u16 g:5;
     u16 b:5;
     u16 x:1;
#endif
	};
	u16 value;
} COLOR;

#ifdef MERCURYGX2_VDP1_LANES
/* MercuryGX2 76+: the VDP1 drawing can run as two lanes at once, each walking
 * every command and writing only its framebuffer rows [row0, row1). The
 * drawing state upstream kept in globals lives in the lane; the draw
 * functions find it from their regs pointer (the lane's private register
 * copy is its first member). Every drawing call goes through a lane. */
typedef struct MercuryVdp1Lane {
   Vdp1 regs;                 /* first member */
   int row0, row1;
   COLOR_PARAMS leftColumnColor;
   int currentPixel, currentPixelIsVisible, characterWidth, characterHeight;
   COLOR gouraudA, gouraudB, gouraudC, gouraudD;
} MercuryVdp1Lane;
#define MGX_LANE_OF(r) ((MercuryVdp1Lane *)(void *)(r))
#define MGX_LANE_DECL(r) MercuryVdp1Lane *const mgx_lane = MGX_LANE_OF(r)
#define MGX_LANE_ROW_OUT(row) ((row) < mgx_lane->row0 || (row) >= mgx_lane->row1)
#define leftColumnColor (mgx_lane->leftColumnColor)
#define currentPixel (mgx_lane->currentPixel)
#define currentPixelIsVisible (mgx_lane->currentPixelIsVisible)
#define characterWidth (mgx_lane->characterWidth)
#define characterHeight (mgx_lane->characterHeight)
#define gouraudA (mgx_lane->gouraudA)
#define gouraudB (mgx_lane->gouraudB)
#define gouraudC (mgx_lane->gouraudC)
#define gouraudD (mgx_lane->gouraudD)
#else
#define MGX_LANE_DECL(r) (void)0
#define MGX_LANE_ROW_OUT(row) 0
COLOR_PARAMS leftColumnColor;
int currentPixel;
int currentPixelIsVisible;
int characterWidth;
int characterHeight;
#endif
#ifdef MERCURYGX2_VDP1_BUDGET
/* 98: Vdp1DrawCommands counts a draw's statistics in one lane only (the one
 * with row 0: lane 0, or the only lane). */
int MercuryVdp1LaneIsFirst(Vdp1 *regs)
{
#ifdef MERCURYGX2_VDP1_LANES
   return MGX_LANE_OF(regs)->row0 == 0;
#else
   (void)regs;
   return 1;
#endif
}
#endif
#ifdef MERCURYGX2_VDP1_LANES
static MercuryVdp1Lane mercury_vdp1_lane[3]; /* [2]: VDP1_LANES_VERIFY reference */
#ifdef MERCURYGX2_VDP1_LANES_VERIFY
/* Test-only: the framebuffer before a two-lane draw and the registers it
   started from; after the join the owner draws the same list as one lane
   on a copy and compares (log "VDP1 LANES VERIFY"). */
static u8 mercury_vdp1_verify_before[0x40000], mercury_vdp1_verify_ref[0x40000];
static Vdp1 mercury_vdp1_verify_regs;
static int mercury_vdp1_verify_armed;
unsigned long long mercury_vdp1_verify_draws, mercury_vdp1_verify_bad, mercury_vdp1_verify_bytes;
#endif
int mercury_vdp1_lanes = 1;              /* frontend/test switch: 0 = one lane */
int mercury_vdp1_split = -1;             /* first row of lane 1 (adaptive; log) */
unsigned long long mercury_vdp1_lane_draws[2]; /* log: draws with 1 / 2 lanes */
static int MercuryVdp1Rows(void) { return vdp1height < 512 ? vdp1height : 512; }
#if !defined(__WIIU__)
/* PPC/host replays (no VDP1 worker): MGX_VDP1_LANES=<row> draws on the owner
   as two lanes, one after the other, split at that row (exactness check) */
static int MercuryVdp1TestSplit(void) { static int v = -2; if (v == -2) { const char *e = getenv("MGX_VDP1_LANES"); v = e ? atoi(e) : -1; } return v; }
#else
static int MercuryVdp1TestSplit(void) { return -1; }
#endif
static void MercuryVdp1LaneRows(MercuryVdp1Lane *l, int r0, int r1) { l->row0 = r0; l->row1 = r1; }
/* 1 when the list, walked as Vdp1DrawCommands walks it, has a draw command
 * in color mode 7 (invalid): it shows the texel left by earlier commands,
 * which a lane that skipped their lines would not have. Such lists are drawn
 * as one lane. */
static int MercuryVdp1ListHasMode7(u8 *ram, u32 addr)
{
   u32 ret = 0xFFFFFFFF;
   unsigned n = 0;
   u16 c = T1ReadWord(ram, addr & 0x7FFFF);
   while (!(c & 0x8000) && n < 2000) {
      if (!(c & 0x4000) && (c & 0xF) < 8 && ((T1ReadWord(ram, (addr + 4) & 0x7FFFF) >> 3) & 7) == 7) return 1;
      if ((c & 0xF) > 11 && !(c & 0x4000)) return 0; /* the walk aborts here */
      switch ((c >> 12) & 3) {
      case 0: addr += 0x20; break;
      case 1: addr = T1ReadWord(ram, (addr + 2) & 0x7FFFF) * 8; break;
      case 2: if (ret == 0xFFFFFFFF) ret = addr + 0x20; addr = T1ReadWord(ram, (addr + 2) & 0x7FFFF) * 8; break;
      default: if (ret != 0xFFFFFFFF) { addr = ret; ret = 0xFFFFFFFF; } else addr += 0x20; break;
      }
      c = T1ReadWord(ram, addr & 0x7FFFF);
      ++n;
   }
   return 0;
}
#ifdef MERCURYGX2_VDP1_ASYNC
#ifdef MERCURYGX2_VDP2_ASYNC
#error VDP1_LANES uses async slot 1, which VDP2_ASYNC also uses
#endif
/* The lanes of one draw (16- and, since 78, 8-bit pixels). */
static int MercuryVdp1LanesSetup(int split_ok)
{
   const int rows = MercuryVdp1Rows();
   int n = 1;
   memcpy(&mercury_vdp1_lane[0].regs, &mercury_vdp1_job.regs, sizeof(Vdp1));
   MercuryVdp1LaneRows(&mercury_vdp1_lane[0], 0, 1 << 20);
   if (split_ok && mercury_vdp1_lanes && rows > 16 &&
       !MercuryVdp1ListHasMode7(mercury_vdp1_job.ram, mercury_vdp1_job.regs.addr)) {
      if (mercury_vdp1_split < 8 || mercury_vdp1_split > rows - 8) mercury_vdp1_split = rows / 2;
      memcpy(&mercury_vdp1_lane[1].regs, &mercury_vdp1_job.regs, sizeof(Vdp1));
      MercuryVdp1LaneRows(&mercury_vdp1_lane[0], 0, mercury_vdp1_split);
      MercuryVdp1LaneRows(&mercury_vdp1_lane[1], mercury_vdp1_split, 1 << 20);
      n = 2;
   }
   mercury_vdp1_lane_count = n;
   ++mercury_vdp1_lane_draws[n - 1];
#ifdef MERCURYGX2_VDP1_LANES_VERIFY
   mercury_vdp1_verify_armed = n == 2;
   if (n == 2) {
      memcpy(mercury_vdp1_verify_before, mercury_vdp1_job.target, 0x40000);
      memcpy(&mercury_vdp1_verify_regs, &mercury_vdp1_job.regs, sizeof(Vdp1));
   }
#endif
   return n;
}
/* Erase rows [r0, r1) of the erase window (MercuryVdp1EraseBody's loops). */
static void MercuryVdp1EraseRows(Vdp1 *regs, u8 *fb, int r0, int r1)
{
   int i, i2, w, h = MGX_ERASE_H(regs);
   if (vdp1pixelsize != 2)
   {  /* 78: 8-bit erase: its width (EWRR >> 9) * 16 is not clamped, so a
         row's erase runs on into the next rows. Each lane writes the
         positions that fall in its own rows; the union is the whole erase. */
      const int W = vdp1width, x0 = MGX_ERASE_X8(regs), xw = MGX_ERASE_W8(regs);
      const long lo = (long)r0 * W, hi = (long)r1 * W < 0x3FFFF ? (long)r1 * W : 0x3FFFF; /* erase writes pos < 0x3FFFF */
      if (h > vdp1height) h = vdp1height;
      for (i2 = regs->EWLR & 0x1FF; i2 < h; i2++)
      {
         long a = (long)i2 * W + x0, b = (long)i2 * W + xw;
         if (a < lo) a = lo;
         if (b > hi) b = hi;
         if (a < b) memset(fb + a, regs->EWDR & 0xFF, (size_t)(b - a));
      }
      return;
   }
   if (h > vdp1height) h = vdp1height;
   if (h > r1) h = r1;
   w = MGX_ERASE_W16(regs);
   if (w > vdp1width) w = vdp1width;
   i2 = regs->EWLR & 0x1FF;
   if (i2 < r0) i2 = r0;
   for (; i2 < h; i2++)
      for (i = MGX_ERASE_X16(regs); i < w; i++)
         ((u16 *)fb)[(i2 * vdp1width) + i] = regs->EWDR;
}
static void MercuryVdp1LaneJob(void *lane)
{
   MercuryVdp1Lane *l = &mercury_vdp1_lane[(int)(intptr_t)lane];
   if (mercury_vdp1_job.erase) {
      if (mercury_vdp1_lane_count == 2) MercuryVdp1EraseRows(&l->regs, mercury_vdp1_job.target, l->row0, l->row1);
      else MercuryVdp1EraseBody(&l->regs, mercury_vdp1_job.target);
   }
   Vdp1DrawCommands(mercury_vdp1_job.ram, &l->regs, mercury_vdp1_job.target);
}
/* Balance: move the split toward the lane that finished first (working time
   of each slot's last job, barrier waits excluded). */
static void MercuryVdp1LanesJoined(void)
{
#ifdef MERCURYGX2_VDP1_LANES_VERIFY
   if (mercury_vdp1_verify_armed) {
      MercuryVdp1Lane *l = &mercury_vdp1_lane[2];
      unsigned k, bad = 0;
      mercury_vdp1_verify_armed = 0;
      memcpy(mercury_vdp1_verify_ref, mercury_vdp1_verify_before, 0x40000);
      memcpy(&l->regs, &mercury_vdp1_verify_regs, sizeof(Vdp1));
      MercuryVdp1LaneRows(l, 0, 1 << 20);
      if (mercury_vdp1_job.erase) MercuryVdp1EraseBody(&l->regs, mercury_vdp1_verify_ref);
      Vdp1DrawCommands(mercury_vdp1_job.ram, &l->regs, mercury_vdp1_verify_ref);
      for (k = 0; k < 0x40000; ++k) bad += mercury_vdp1_verify_ref[k] != mercury_vdp1_job.target[k];
      ++mercury_vdp1_verify_draws;
      if (bad) { ++mercury_vdp1_verify_bad; mercury_vdp1_verify_bytes += bad; }
   }
#endif
   if (mercury_vdp1_lane_count == 2) {
#ifdef MERCURYGX2_VDP1_LANE_SPAN
      /* 108: balance when each lane ends, measured from the owner's
         submission (video_workers.cpp), not the lanes' working time. Lane 1
         shares core 0 with the sound worker: in Burning Rangers it started
         late and ended late with the same working time as lane 0, so the
         rows never moved to core 2 (25-40 % busy) and the owner waited for
         lane 1 while core 0 ran at ~100 %. Rows only; drawing unchanged. */
      const unsigned a = mgx_async_last_span_us(0), b = mgx_async_last_span_us(1), rows = (unsigned)MercuryVdp1Rows();
#else
      const unsigned a = mgx_async_last_us(0), b = mgx_async_last_us(1), rows = (unsigned)MercuryVdp1Rows();
#endif
      const int step = rows / 32 > 1 ? (int)rows / 32 : 1;
      if (a > b + b / 8 && mercury_vdp1_split > 8) mercury_vdp1_split -= step;
      else if (b > a + a / 8 && mercury_vdp1_split < (int)rows - 8) mercury_vdp1_split += step;
   }
}
#endif /* VDP1_ASYNC */
/* Owner-side drawing (no worker): one lane over the live registers, or two
   one after the other (test split). The walk's register results are kept. */
#ifdef MERCURYGX2_VDP1_MID_AB
/* Test only (round 112): every owner-side draw runs twice from the same
 * state, putpixel/getpixel (MGX_VDP1_MID=0) then the mid path, timed in
 * thread CPU time; framebuffer, VDP1 RAM, registers and lane state of the
 * two runs are compared. Printed at exit as "VDP1 AB". */
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
extern int mgx_vdp1_mid;
static void MercuryVdp1DrawOwnerBody(u8 *ram, Vdp1 *regs, u8 *fb);
static unsigned long long mgx_ab_draws, mgx_ab_bad_fb, mgx_ab_bad_ram, mgx_ab_bad_regs, mgx_ab_bad_lane, mgx_ab_ns[2];
static u8 *mgx_ab_buf;
static unsigned long long mgx_ab_now(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (unsigned long long)t.tv_sec * 1000000000ull + (unsigned long long)t.tv_nsec; }
static void mgx_ab_dump(void)
{
   fprintf(stderr, "VDP1 AB draws=%llu old_ms=%.1f mid_ms=%.1f ratio=%.3f bad_fb=%llu bad_ram=%llu bad_regs=%llu bad_lane=%llu\n",
      mgx_ab_draws, mgx_ab_ns[0] / 1e6, mgx_ab_ns[1] / 1e6, mgx_ab_ns[0] ? (double)mgx_ab_ns[1] / (double)mgx_ab_ns[0] : 0.0,
      mgx_ab_bad_fb, mgx_ab_bad_ram, mgx_ab_bad_regs, mgx_ab_bad_lane);
}
static void MercuryVdp1DrawOwner(u8 *ram, Vdp1 *regs, u8 *fb)
{
   enum { FB = 0x40000, RAM = 0x80000 };
   u8 *b;
   Vdp1 regs0, regsA;
   MercuryVdp1Lane lanes0[2], lanesA[2];
   unsigned long long t;
   int mid;
   if (!mgx_ab_buf) { mgx_ab_buf = malloc(2 * FB + 2 * RAM); atexit(mgx_ab_dump); }
   b = mgx_ab_buf;
   if (mgx_vdp1_mid < 0) { const char *e = getenv("MGX_VDP1_MID"); mgx_vdp1_mid = (e && (e[0] == '0' || e[0] == '1')) ? e[0] - '0' : 2; }
   mid = mgx_vdp1_mid;
   memcpy(b, fb, FB); memcpy(b + 2 * FB, ram, RAM); regs0 = *regs; memcpy(lanes0, mercury_vdp1_lane, sizeof(lanes0));
   mgx_vdp1_mid = 0;
   t = mgx_ab_now(); MercuryVdp1DrawOwnerBody(ram, regs, fb); mgx_ab_ns[0] += mgx_ab_now() - t;
   memcpy(b + FB, fb, FB); memcpy(b + 2 * FB + RAM, ram, RAM); regsA = *regs; memcpy(lanesA, mercury_vdp1_lane, sizeof(lanesA));
   memcpy(fb, b, FB); memcpy(ram, b + 2 * FB, RAM); *regs = regs0; memcpy(mercury_vdp1_lane, lanes0, sizeof(lanes0));
   mgx_vdp1_mid = mid;
   t = mgx_ab_now(); MercuryVdp1DrawOwnerBody(ram, regs, fb); mgx_ab_ns[1] += mgx_ab_now() - t;
   ++mgx_ab_draws;
   if (memcmp(b + FB, fb, FB)) ++mgx_ab_bad_fb;
   if (memcmp(b + 2 * FB + RAM, ram, RAM)) ++mgx_ab_bad_ram;
   if (memcmp(&regsA, regs, sizeof(Vdp1))) ++mgx_ab_bad_regs;
   {
      int k, bad = 0;
      for (k = 0; k < 2; ++k) {
         /* the lane state after the rows (the field names are macros here) */
         const u8 *x = (const u8 *)(&lanesA[k].row1 + 1), *y = (const u8 *)(&mercury_vdp1_lane[k].row1 + 1);
         bad |= memcmp(x, y, (size_t)((const u8 *)(&lanesA[k] + 1) - x)) != 0;
      }
      if (bad) ++mgx_ab_bad_lane;
   }
}
static void MercuryVdp1DrawOwnerBody(u8 *ram, Vdp1 *regs, u8 *fb)
#else
static void MercuryVdp1DrawOwner(u8 *ram, Vdp1 *regs, u8 *fb)
#endif
{
   const int split = MercuryVdp1TestSplit();
   MercuryVdp1Lane *l = &mercury_vdp1_lane[0];
   const int two = split > 0 && !MercuryVdp1ListHasMode7(ram, regs->addr);
   if (two) {
      memcpy(&mercury_vdp1_lane[1].regs, regs, sizeof(Vdp1));
      MercuryVdp1LaneRows(&mercury_vdp1_lane[1], split, 1 << 20);
      Vdp1DrawCommands(ram, &mercury_vdp1_lane[1].regs, fb);
      ++mercury_vdp1_lane_draws[1];
   } else ++mercury_vdp1_lane_draws[0];
   memcpy(&l->regs, regs, sizeof(Vdp1));
   MercuryVdp1LaneRows(l, 0, two ? split : 1 << 20);
   Vdp1DrawCommands(ram, &l->regs, fb);
   memcpy(regs, &l->regs, sizeof(Vdp1));
}
#endif

static int getpixel(int linenumber, int currentlineindex, vdp1cmd_struct *cmd, u8 * ram, Vdp1 *regs) {
   MGX_LANE_DECL(regs);

	u32 characterAddress;
	u32 colorlut;
	u16 colorbank;
	u8 SPD;
	int endcode;
	int endcodesEnabled;
	int untexturedColor = 0;
	int isTextured = 1;
	int currentShape = cmd->CMDCTRL & 0x7;
	int flip;

   characterAddress = cmd->CMDSRCA << 3;
   colorbank = cmd->CMDCOLR;
	colorlut = (u32)colorbank << 3;
   SPD = ((cmd->CMDPMOD & 0x40) != 0);//show the actual color of transparent pixels if 1 (they won't be drawn transparent)
   endcodesEnabled = ((cmd->CMDPMOD & 0x80) == 0) ? 1 : 0;
   flip = (cmd->CMDCTRL & 0x30) >> 4;

	//4 polygon, 5 polyline or 6 line
	if(currentShape == 4 || currentShape == 5 || currentShape == 6) {
		isTextured = 0;
      untexturedColor = cmd->CMDCOLR;
#ifdef MERCURYGX2_FAST_SPRITES
      /* Solid primitives don't consume the fetched pattern/LUT value. Keep
       * the encoding's visibility mask and the later framebuffer rules. */
      {
         static const int visibility[7]={0xf,0xffff,0x3f,0x7f,0xff,0xffff,0xffff};
         unsigned encoding=(cmd->CMDPMOD>>3)&7;
         currentPixel=untexturedColor;
         if(encoding<7)currentPixelIsVisible=visibility[encoding];
         return 0;
      }
#endif
	}

	switch( flip ) {
		case 1:
			// Horizontal flipping
			currentlineindex = characterWidth - currentlineindex-1;
			break;
		case 2:
			// Vertical flipping
			linenumber = characterHeight - linenumber-1;

			break;
		case 3:
			// Horizontal/Vertical flipping
			linenumber = characterHeight - linenumber-1;
			currentlineindex = characterWidth - currentlineindex-1;
			break;
	}

   switch ((cmd->CMDPMOD >> 3) & 0x7)
	{
		case 0x0: //4bpp bank
			endcode = 0xf;
			currentPixel = Vdp1ReadPattern16( characterAddress + (linenumber*(characterWidth>>1)), currentlineindex , ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;
			if (!((currentPixel == 0) && !SPD)) 
				currentPixel = (colorbank &0xfff0)| currentPixel;
			currentPixelIsVisible = 0xf;
			break;

		case 0x1://4bpp lut
			endcode = 0xf;
         currentPixel = Vdp1ReadPattern16(characterAddress + (linenumber*(characterWidth >> 1)), currentlineindex, ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;
			if (!(currentPixel == 0 && !SPD))
				currentPixel = T1ReadWord(ram, (currentPixel * 2 + colorlut) & 0x7FFFF);
			currentPixelIsVisible = 0xffff;
			break;
		case 0x2://8pp bank (64 color)
			//is there a hardware bug with endcodes in this color mode?
			//there are white lines around some characters in scud
			//using an endcode of 63 eliminates the white lines
			//but also causes some dropout due to endcodes being triggered that aren't triggered on hardware
			//the closest thing i can do to match the hardware is make all pixels with color index 63 transparent
			//this needs more hardware testing

			endcode = 63;
         currentPixel = Vdp1ReadPattern64(characterAddress + (linenumber*(characterWidth)), currentlineindex, ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				currentPixel = 0;
		//		return 1;
			if (!((currentPixel == 0) && !SPD)) 
				currentPixel = (colorbank&0xffc0) | currentPixel;
			currentPixelIsVisible = 0x3f;
			break;
		case 0x3://128 color
			endcode = 0xff;
         currentPixel = Vdp1ReadPattern128(characterAddress + (linenumber*characterWidth), currentlineindex, ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;
			if (!((currentPixel == 0) && !SPD)) 
				currentPixel = (colorbank&0xff80) | currentPixel;//dead or alive needs colorbank to be masked
			currentPixelIsVisible = 0x7f;
			break;
		case 0x4://256 color
			endcode = 0xff;
         currentPixel = Vdp1ReadPattern256(characterAddress + (linenumber*characterWidth), currentlineindex, ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;
			currentPixelIsVisible = 0xff;
			if (!((currentPixel == 0) && !SPD)) 
				currentPixel = (colorbank&0xff00) | currentPixel;
			break;
		case 0x5://16bpp bank
		case 0x6://prohibited, used by (at least) Beach de Reach and seems to behave like 0x5
			endcode = 0x7fff;
         currentPixel = Vdp1ReadPattern64k(characterAddress + (linenumber*characterWidth * 2), currentlineindex, ram);
			if(isTextured && endcodesEnabled && currentPixel == endcode)
				return 1;

			/* the transparent pixel in 16bpp is supposed to be 0x0000
			but some games use pixels with invalid values and expect
			them to be transparent (see vdp1 doc p. 92) */
			if (!(currentPixel & 0x8000) && !SPD)
				currentPixel = 0;

			currentPixelIsVisible = 0xffff;
			break;
	}

	if(!isTextured)
		currentPixel = untexturedColor;

	//force the MSB to be on if MSBON is set
	//currentPixel |= cmd.CMDPMOD & (1 << 15);

	return 0;
}

static int gouraudAdjust( int color, int tableValue )
{
	color += (tableValue - 0x10);

	if ( color < 0 ) color = 0;
	if ( color > 0x1f ) color = 0x1f;

	return color;
}


static int CheckDil(int y, Vdp1 * regs)
{
   int dil = (regs->FBCR >> 2) & 1;

   if (vdp1interlace == 2)
   {
      if (dil)
      {
         if ((y & 1) == 0)
            return 1;
      }
      else
      {
         if ((y & 1))
            return 1;
      }
   }

   return 0;
}

static INLINE int IsUserClipped(int x, int y, Vdp1* regs)
{
   return !(x >= regs->userclipX1 &&
      x <= regs->userclipX2 &&
      y >= regs->userclipY1 &&
      y <= regs->userclipY2);
}

static INLINE int IsSystemClipped(int x, int y, Vdp1* regs)
{
   return !(x >= 0 &&
      x <= regs->systemclipX2 &&
      y >= 0 &&
      y <= regs->systemclipY2);
}

int IsClipped(int x, int y, Vdp1* regs, vdp1cmd_struct * cmd)
{
   if (cmd->CMDPMOD & 0x0400)//user clipping enabled
   {
      int is_user_clipped = IsUserClipped(x, y, regs);

      if (((cmd->CMDPMOD >> 9) & 0x3) == 0x3)//outside clipping mode
         is_user_clipped = !is_user_clipped;

      return is_user_clipped || IsSystemClipped(x, y, regs);
   }
   else
   {
      return IsSystemClipped(x, y, regs);
   }
}

#if defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_GPU_BATCHED)
#define MGX_STORE8(value) do{*iPix=(value);MercuryGpuMarkXY(x,y2);}while(0)
#define MGX_STORE16(value) do{*iPix=(value);MercuryGpuMarkXY(x,y);}while(0)
#else
#define MGX_STORE8(value) (*iPix=(value))
#define MGX_STORE16(value) (*iPix=(value))
#endif
static void putpixel8(int x, int y, Vdp1 * regs, vdp1cmd_struct *cmd, u8 * back_framebuffer) {
   MGX_LANE_DECL(regs);

    int y2 = y / vdp1interlace;
    u8 * iPix = &back_framebuffer[(y2 * vdp1width) + x];
    if (MGX_LANE_ROW_OUT(y2)) return; /* another lane's row */
    int mesh = cmd->CMDPMOD & 0x0100;
    int SPD = ((cmd->CMDPMOD & 0x40) != 0);//show the actual color of transparent pixels if 1 (they won't be drawn transparent)

    if (iPix >= (back_framebuffer + 0x40000))
        return;

    if (CheckDil(y, regs))
       return;

    currentPixel &= 0xFF;

    if (mesh && ((x ^ y2) & 1)) {
       return;
    }

    if (IsClipped(x, y, regs, cmd))
       return;

    if ( SPD || (currentPixel & currentPixelIsVisible))
    {
        switch( cmd->CMDPMOD & 0x7 )//we want bits 0,1,2
        {
        default:
        case 0:	// replace
            if (!((currentPixel == 0) && !SPD))
                MGX_STORE8(currentPixel);
            break;
        }
    }
}

static void putpixel(int x, int y, Vdp1* regs, vdp1cmd_struct * cmd, u8 * back_framebuffer) {
   MGX_LANE_DECL(regs);

	u16* iPix;
	int mesh = cmd->CMDPMOD & 0x0100;
	int SPD = ((cmd->CMDPMOD & 0x40) != 0);//show the actual color of transparent pixels if 1 (they won't be drawn transparent)
   int original_y = y;

   if (CheckDil(y, regs))
      return;

	y /= vdp1interlace;
   if (MGX_LANE_ROW_OUT(y)) return; /* another lane's row */
   iPix = &((u16 *)back_framebuffer)[(y * vdp1width) + x];

   if (iPix >= (u16*)(back_framebuffer + 0x40000))
		return;

	if(mesh && (x^y)&1)
		return;

   if (IsClipped(x, original_y, regs, cmd))
      return;

	if (cmd->CMDPMOD & (1 << 15))
	{
		if (currentPixel) {
			*iPix |= 0x8000;
			return;
		}
	}

	if ( SPD || (currentPixel & currentPixelIsVisible))
	{
		switch( cmd->CMDPMOD & 0x7 )//we want bits 0,1,2
		{
		case 0:	// replace
			if (!((currentPixel == 0) && !SPD)) 
				MGX_STORE16(currentPixel);
			break;
		case 1: // shadow
			if (*(iPix) & (1 << 15)) // only if MSB of framebuffer data is set
				MGX_STORE16(alphablend16(*(iPix), 0, (1 << 7)) | (1 << 15));
			break;
		case 2: // half luminance
			MGX_STORE16(((currentPixel & ~0x8421) >> 1) | (1 << 15));
			break;
		case 3: // half transparent
			if ( *(iPix) & (1 << 15) )//only if MSB of framebuffer data is set 
				MGX_STORE16(alphablend16( *(iPix), currentPixel, (1 << 7) ) | (1 << 15));
			else
				MGX_STORE16(currentPixel);
			break;
		case 4: //gouraud
			#define COLOR(r,g,b)    (((r)&0x1F)|(((g)&0x1F)<<5)|(((b)&0x1F)<<10) |0x8000 )

			//handle the special case demonstrated in the sgl chrome demo
			//if we are in a paletted bank mode and the other two colors are unused, adjust the index value instead of rgb
			if(
				(((cmd->CMDPMOD >> 3) & 0x7) != 5) &&
				(((cmd->CMDPMOD >> 3) & 0x7) != 1) && 
				(int)leftColumnColor.g == 16 && 
				(int)leftColumnColor.b == 16) 
			{
				int c = (int)(leftColumnColor.r-0x10);
				if(c < 0) c = 0;
				currentPixel = currentPixel+c;
				MGX_STORE16(currentPixel);
				break;
			}
			MGX_STORE16(COLOR(
				gouraudAdjust(
				currentPixel&0x001F,
				(int)leftColumnColor.r),

				gouraudAdjust(
				(currentPixel&0x03e0) >> 5,
				(int)leftColumnColor.g),

				gouraudAdjust(
				(currentPixel&0x7c00) >> 10,
				(int)leftColumnColor.b)
				));
			break;
		default:
			MGX_STORE16(alphablend16( COLOR((int)leftColumnColor.r,(int)leftColumnColor.g, (int)leftColumnColor.b), currentPixel, (1 << 7) ) | (1 << 15));
			break;
		}
	}
}

#undef MGX_STORE8
#undef MGX_STORE16

#ifdef MERCURYGX2_VDP1_LINES
#include "core/integration/vdp1_lines.h"
static uint64_t mercury_line_counts,mercury_line_steps;
void mgx_vdp1_lines_reset(void) {mercury_line_counts=mercury_line_steps=0;}
void mgx_vdp1_lines_stats(uint64_t *calls,uint64_t *steps) {
   if(calls)*calls=mercury_line_counts;
   if(steps)*steps=mercury_line_steps;
}
#endif
static int iterateOverLine(int x1, int y1, int x2, int y2, int greedy, void *data,
   int(*line_callback)(int x, int y, int i, void *data, Vdp1* regs, vdp1cmd_struct * cmd, u8* ram, u8* back_framebuffer), Vdp1* regs, vdp1cmd_struct * cmd, u8 * ram, u8* back_framebuffer) {
	int i, a, ax, ay, dx, dy;

	a = i = 0;
	dx = x2 - x1;
	dy = y2 - y1;
	ax = (dx >= 0) ? 1 : -1;
	ay = (dy >= 0) ? 1 : -1;

	//burning rangers tries to draw huge shapes
	//this will at least let it run
	if(abs(dx) > 999 || abs(dy) > 999)
		return INT_MAX;

#ifdef MERCURYGX2_VDP1_LINES
   /* No callback means no pixels, endcode state or Gouraud state are touched.
    * Keep the bounded rejection above and the actual draw traversal below. */
   if(!line_callback) {
      ++mercury_line_counts;
      mercury_line_steps+=abs(dx)>abs(dy)?abs(dx):abs(dy);
      return mgx_vdp1_line_length(dx,dy,greedy);
   }
#endif

	if (abs(dx) > abs(dy)) {
		if (ax != ay) dx = -dx;

		for (; x1 != x2; x1 += ax, i++) {
         if (line_callback && line_callback(x1, y1, i, data, regs, cmd, ram, back_framebuffer) != 0) return i + 1;

			a += dy;
			if (abs(a) >= abs(dx)) {
				a -= dx;
				y1 += ay;

				// Make sure we 'fill holes' the same as the Saturn
				if (greedy) {
					i ++;
					if (ax == ay) {
						if (line_callback &&
                     line_callback(x1 + ax, y1 - ay, i, data, regs, cmd, ram, back_framebuffer) != 0)
							return i + 1;
					} else {
						if (line_callback &&
                     line_callback(x1, y1, i, data, regs, cmd, ram, back_framebuffer) != 0)
							return i + 1;
					}
				}
			}
		}

		// If the line isn't greedy here, we end up with gaps that don't occur on the Saturn
		if (/*(i == 0) || (y1 != y2)*/1) {
         if (line_callback) line_callback(x2, y2, i, data, regs, cmd, ram, back_framebuffer);
			i ++;
		}
	} else {
		if (ax != ay) dy = -dy;

		for (; y1 != y2; y1 += ay, i++) {
         if (line_callback && line_callback(x1, y1, i, data, regs, cmd, ram, back_framebuffer) != 0) return i + 1;

			a += dx;
			if (abs(a) >= abs(dy)) {
				a -= dy;
				x1 += ax;

				if (greedy) {
					i ++;
					if (ay == ax) {
						if (line_callback &&
                     line_callback(x1, y1, i, data, regs, cmd, ram, back_framebuffer) != 0)
							return i + 1;
					} else {
						if (line_callback &&
                     line_callback(x1 - ax, y1 + ay, i, data, regs, cmd, ram, back_framebuffer) != 0)
							return i + 1;
					}
				}
			}
		}

		if (/*(i == 0) || (y1 != y2)*/1) {
         if (line_callback) line_callback(x2, y2, i, data, regs, cmd, ram, back_framebuffer);
			i ++;
		}
	}

	return i;
}

#include "core/integration/vdp_gpu_vdp1.inc"

typedef struct {
	double linenumber;
	double texturestep;
	double xredstep;
	double xgreenstep;
	double xbluestep;
	int endcodesdetected;
	int previousStep;
} DrawLineData;

static int DrawLineCallback(int x, int y, int i, void *data, Vdp1* regs, vdp1cmd_struct * cmd, u8* ram, u8* back_framebuffer)
{
   MGX_LANE_DECL(regs);
	int currentStep;
	DrawLineData *linedata = data;

#ifdef MERCURYGX2_FAST_SPRITES
   if(cmd->CMDPMOD & 4)
#endif
   {
	leftColumnColor.r += linedata->xredstep;
	leftColumnColor.g += linedata->xgreenstep;
	leftColumnColor.b += linedata->xbluestep;
   }
#ifdef MERCURYGX2_FAST_SPRITES
   /* No double-to-int texture coordinate conversion for solid geometry. */
   if((cmd->CMDCTRL&7)>=4 && (cmd->CMDCTRL&7)<=6) {
      getpixel(0,0,cmd,ram,regs);
      if(vdp1pixelsize==2)putpixel(x,y,regs,cmd,back_framebuffer);
      else putpixel8(x,y,regs,cmd,back_framebuffer);
      return 0;
   }
#endif

	currentStep = (int)i * linedata->texturestep;
	if (getpixel(linedata->linenumber, currentStep, cmd, ram, regs)) {
		if (currentStep != linedata->previousStep) {
			linedata->previousStep = currentStep;
			linedata->endcodesdetected ++;
		}
	} else if (vdp1pixelsize == 2) {
		putpixel(x, y, regs, cmd, back_framebuffer);
	} else {
      putpixel8(x, y, regs, cmd, back_framebuffer);
    }

	if (linedata->endcodesdetected == 2) return -1;

	return 0;
}

#ifdef MERCURYGX2_VDP1_SPANS
#include "core/integration/vdp1_spans.inc"
#endif
static int DrawLine(int x1, int y1, int x2, int y2, int greedy, double linenumber, double texturestep, double xredstep, double xgreenstep, double xbluestep, Vdp1* regs, vdp1cmd_struct *cmd, u8 * ram, u8* back_framebuffer)
{
#if defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_GPU_BATCHED)
   int gpu_result;
   if(MercuryGpuSolidLine(x1,y1,x2,y2,greedy,regs,cmd,ram,back_framebuffer,&gpu_result))return gpu_result;
   MercuryGpuCpuBarrier(regs,cmd);mgx_vdp_gpu_account(1,0);
#endif
#ifdef MERCURYGX2_VDP1_SPANS
   if(MercuryReplaceSpan(x1,y1,x2,y2,linenumber,texturestep,regs,cmd,ram,back_framebuffer))return abs(x2-x1)+1;
#endif
	DrawLineData data;

	data.linenumber = linenumber;
	data.texturestep = texturestep;
	data.xredstep = xredstep;
	data.xgreenstep = xgreenstep;
	data.xbluestep = xbluestep;
	data.endcodesdetected = 0;
	data.previousStep = 123456789;

   return iterateOverLine(x1, y1, x2, y2, greedy, &data, DrawLineCallback, regs, cmd, ram, back_framebuffer);
}

static INLINE double interpolate(double start, double end, int numberofsteps) {

	double stepvalue = 0;

	if(numberofsteps == 0)
		return 1;

	stepvalue = (end - start) / numberofsteps;

	return stepvalue;
}

#ifndef MERCURYGX2_VDP1_LANES
COLOR gouraudA;
COLOR gouraudB;
COLOR gouraudC;
COLOR gouraudD;
#endif

static void gouraudTable(u8* ram, Vdp1* regs, vdp1cmd_struct * cmd)
{
   MGX_LANE_DECL(regs);
	int gouraudTableAddress;



	gouraudTableAddress = (((unsigned int)cmd->CMDGRDA) << 3);

   gouraudA.value = T1ReadWord(ram, gouraudTableAddress);
   gouraudB.value = T1ReadWord(ram, gouraudTableAddress + 2);
   gouraudC.value = T1ReadWord(ram, gouraudTableAddress + 4);
   gouraudD.value = T1ReadWord(ram, gouraudTableAddress + 6);
}

int xleft[1000];
int yleft[1000];
int xright[1000];
int yright[1000];

static int
storeLineCoords(int x, int y, int i, void *arrays, Vdp1* regs, vdp1cmd_struct * cmd, u8* ram, u8* back_framebuffer) {
	int **intArrays = arrays;

	intArrays[0][i] = x;
	intArrays[1][i] = y;

	return 0;
}

//skip objects that are completely outside of system clipping
int is_pre_clipped(s16 tl_x, s16 tl_y, s16 bl_x, s16 bl_y, s16 tr_x, s16 tr_y, s16 br_x, s16 br_y, Vdp1* regs)
{
   int y_val = regs->systemclipY2;

   if (vdp1interlace)
      y_val *= 2;

   //if all x values are to the left of the screen
   if ((tl_x < 0) &&
      (bl_x < 0) &&
      (tr_x < 0) &&
      (br_x < 0))
      return 1;

   //to the right
   if ((tl_x > regs->systemclipX2) &&
      (bl_x > regs->systemclipX2) &&
      (tr_x > regs->systemclipX2) &&
      (br_x > regs->systemclipX2))
      return 1;

   //above
   if ((tl_y < 0) &&
      (bl_y < 0) &&
      (tr_y < 0) &&
      (br_y < 0))
      return 1;

   //below
   if ((tl_y > y_val) &&
      (bl_y > y_val) &&
      (tr_y > y_val) &&
      (br_y > y_val))
      return 1;

   return 0;
}

#if defined(MERCURYGX2_VDP1_BUDGET) || defined(MERCURYGX2_VDP1_LATE_READ)
/* 98: work of one draw command, in pixel steps, from the command table and
 * the registers only (so every lane gets the same number, see
 * Vdp1DrawCommands). An upper bound: a quad is dmax + 1 lines, each line
 * as long as the mean of its first and last lines (the length of a linearly
 * moving line is convex), clipping inside the lines not counted. */
static u32 MercuryVdp1LineCost(int x0, int y0, int x1, int y1)
{
   const int dx = abs(x1 - x0), dy = abs(y1 - y0);
   if (dx > 999 || dy > 999) return 1; /* iterateOverLine refuses it */
   return 2u * (u32)((dx > dy ? dx : dy) + 1); /* length walk + draw walk */
}
static int MercuryVdp1Sx13(int v) { return (int)((unsigned)v << 19) >> 19; }
static int MercuryVdp1Span(int x0, int y0, int x1, int y1)
{
   const int dx = abs(MercuryVdp1Sx13(x1 - x0)), dy = abs(MercuryVdp1Sx13(y1 - y0));
   return dx > dy ? dx : dy;
}
static u32 MercuryVdp1QuadCost(int ax, int ay, int bx, int by, int cx, int cy, int dx, int dy, Vdp1 *regs)
{
   int dmax = MercuryVdp1Span(ax, ay, dx, dy);
   const int b = MercuryVdp1Span(bx, by, cx, cy);
   if (b > dmax) dmax = b;
   dmax &= 0xFFF;
   /* is_pre_clipped's corner order: tl, bl, tr, br = A, D, B, C */
   if (is_pre_clipped((s16)ax, (s16)ay, (s16)dx, (s16)dy, (s16)bx, (s16)by, (s16)cx, (s16)cy, regs)) return 1;
   return (u32)(dmax + 1) * (u32)((MercuryVdp1Span(ax, ay, bx, by) + MercuryVdp1Span(dx, dy, cx, cy)) / 2 + 2);
}
u32 MercuryVdp1CommandCost(u8 *ram, Vdp1 *regs, u16 command)
{
   vdp1cmd_struct cmd;
   const int lx = regs->localX, ly = regs->localY;
   Vdp1ReadCommand(&cmd, regs->addr, ram);
   switch (command & 0xF) {
   case 0: {
      const int x = (s16)(cmd.CMDXA + regs->localX), y = (s16)(cmd.CMDYA + regs->localY);
      const int w = ((cmd.CMDSIZE >> 8) & 0x3F) * 8, h = cmd.CMDSIZE & 0xFF;
      if (is_pre_clipped((s16)x, (s16)y, (s16)x, (s16)(y + h - 1), (s16)(x + w - 1), (s16)y,
                         (s16)(x + w - 1), (s16)(y + h - 1), regs)) return 1;
      return (u32)(h + 1) * (u32)(w + 2);
   }
   case 1: { /* corners as mgx_exact_scaled */
      const unsigned zp = (cmd.CMDCTRL >> 8) & 0xF;
      const int zx = MercuryVdp1Sx13(cmd.CMDXA), zy = MercuryVdp1Sx13(cmd.CMDYA);
      const int dw = MercuryVdp1Sx13(cmd.CMDXB), dh = MercuryVdp1Sx13(cmd.CMDYB);
      const int altx = MercuryVdp1Sx13(cmd.CMDXC), alty = MercuryVdp1Sx13(cmd.CMDYC);
      int px[4], py[4], i;
      for (i = 0; i < 4; ++i) { px[i] = zx; py[i] = zy; }
      switch (zp >> 2) {
      case 0: py[2] = alty; py[3] = alty; break;
      case 1: py[2] += dh; py[3] += dh; break;
      case 2: py[0] -= dh >> 1; py[1] -= dh >> 1; py[2] += (dh + 1) >> 1; py[3] += (dh + 1) >> 1; break;
      case 3: py[0] -= dh; py[1] -= dh; break;
      }
      switch (zp & 3) {
      case 0: px[1] = altx; px[2] = altx; break;
      case 1: px[1] += dw; px[2] += dw; break;
      case 2: px[0] -= dw >> 1; px[1] += (dw + 1) >> 1; px[2] += (dw + 1) >> 1; px[3] -= dw >> 1; break;
      case 3: px[0] -= dw; px[3] -= dw; break;
      }
      for (i = 0; i < 4; ++i) { px[i] += lx; py[i] += ly; }
      return MercuryVdp1QuadCost(px[0], py[0], px[1], py[1], px[2], py[2], px[3], py[3], regs);
   }
   case 2: case 3: case 4:
      return MercuryVdp1QuadCost((s16)(cmd.CMDXA + lx), (s16)(cmd.CMDYA + ly), (s16)(cmd.CMDXB + lx), (s16)(cmd.CMDYB + ly),
                                 (s16)(cmd.CMDXC + lx), (s16)(cmd.CMDYC + ly), (s16)(cmd.CMDXD + lx), (s16)(cmd.CMDYD + ly), regs);
   case 5: case 7: {
      const int xa = lx + (s16)cmd.CMDXA, ya = ly + (s16)cmd.CMDYA, xb = lx + (s16)cmd.CMDXB, yb = ly + (s16)cmd.CMDYB;
      const int xc = lx + (s16)cmd.CMDXC, yc = ly + (s16)cmd.CMDYC, xd = lx + (s16)cmd.CMDXD, yd = ly + (s16)cmd.CMDYD;
      return MercuryVdp1LineCost(xa, ya, xb, yb) + MercuryVdp1LineCost(xb, yb, xc, yc) +
             MercuryVdp1LineCost(xc, yc, xd, yd) + MercuryVdp1LineCost(xd, yd, xa, ya);
   }
   case 6:
      return MercuryVdp1LineCost(lx + (s16)cmd.CMDXA, ly + (s16)cmd.CMDYA, lx + (s16)cmd.CMDXB, ly + (s16)cmd.CMDYB);
   default:
      return 1;
   }
}
#endif

//a real vdp1 draws with arbitrary lines
//this is why endcodes are possible
//this is also the reason why half-transparent shading causes moire patterns
//and the reason why gouraud shading can be applied to a single line draw command
#ifdef MERCURYGX2_FAST_SPRITES
u64 MercuryFastSprites=0,MercuryGeneralQuads=0;
#endif
#ifdef MERCURYGX2_VDP1_EXACT
int mercury_vdp1_exact = 1; /* Saturn quad stepping; 0 = original Yabause path (A/B tests) */
#include "core/integration/vdp1_exact.inc"
#endif
static void drawQuad(s16 tl_x, s16 tl_y, s16 bl_x, s16 bl_y, s16 tr_x, s16 tr_y, s16 br_x, s16 br_y, u8 * ram, Vdp1* regs, vdp1cmd_struct * cmd, u8* back_framebuffer){
   MGX_LANE_DECL(regs);
#ifdef MERCURYGX2_FAST_SPRITES
   ++MercuryGeneralQuads;
#endif
#ifdef MERCURYGX2_VDP1_EXACT
   if(mercury_vdp1_exact) {
      if(!is_pre_clipped(tl_x, tl_y, bl_x, bl_y, tr_x, tr_y, br_x, br_y, regs))
         mgx_exact_quad(tl_x, tl_y, tr_x, tr_y, br_x, br_y, bl_x, bl_y, ram, regs, cmd, back_framebuffer);
      return;
   }
#endif
	int totalleft;
	int totalright;
	int total;
	int i;
	int *intarrays[2];

	COLOR_PARAMS topLeftToBottomLeftColorStep = {0,0,0}, topRightToBottomRightColorStep = {0,0,0};
		
	//how quickly we step through the line arrays
	double leftLineStep = 1;
	double rightLineStep = 1; 

	//a lookup table for the gouraud colors
	COLOR colors[4];

   if (is_pre_clipped(tl_x, tl_y, bl_x, bl_y, tr_x, tr_y, br_x, br_y, regs))
      return;

	characterWidth = ((cmd->CMDSIZE >> 8) & 0x3F) * 8;
   characterHeight = cmd->CMDSIZE & 0xFF;

	intarrays[0] = xleft; intarrays[1] = yleft;
   totalleft = iterateOverLine(tl_x, tl_y, bl_x, bl_y, 0, intarrays, storeLineCoords, regs, cmd, ram, back_framebuffer);
	intarrays[0] = xright; intarrays[1] = yright;
   totalright = iterateOverLine(tr_x, tr_y, br_x, br_y, 0, intarrays, storeLineCoords, regs, cmd, ram, back_framebuffer);

	//just for now since burning rangers will freeze up trying to draw huge shapes
	if(totalleft == INT_MAX || totalright == INT_MAX)
		return;

	total = totalleft > totalright ? totalleft : totalright;


   if (cmd->CMDPMOD & (1 << 2)) {

		gouraudTable(ram, regs, cmd);

		{ colors[0] = gouraudA; colors[1] = gouraudD; colors[2] = gouraudB; colors[3] = gouraudC; }

		topLeftToBottomLeftColorStep.r = interpolate(colors[0].r,colors[1].r,total);
		topLeftToBottomLeftColorStep.g = interpolate(colors[0].g,colors[1].g,total);
		topLeftToBottomLeftColorStep.b = interpolate(colors[0].b,colors[1].b,total);

		topRightToBottomRightColorStep.r = interpolate(colors[2].r,colors[3].r,total);
		topRightToBottomRightColorStep.g = interpolate(colors[2].g,colors[3].g,total);
		topRightToBottomRightColorStep.b = interpolate(colors[2].b,colors[3].b,total);
	}

	//we have to step the equivalent of less than one pixel on the shorter side
	//to make sure textures stretch properly and the shape is correct
	if(total == totalleft && totalleft != totalright) {
		//left side is larger
		leftLineStep = 1;
		rightLineStep = (double)totalright / totalleft;
	}
	else if(totalleft != totalright){
		//right side is larger
		rightLineStep = 1;
		leftLineStep = (double)totalleft / totalright;
	}

	for(i = 0; i < total; i++) {

		int xlinelength;

		double xtexturestep;
		double ytexturestep;

		COLOR_PARAMS rightColumnColor;

		COLOR_PARAMS leftToRightStep = {0,0,0};

		//get the length of the line we are about to draw
		xlinelength = iterateOverLine(
			xleft[(int)(i*leftLineStep)],
			yleft[(int)(i*leftLineStep)],
			xright[(int)(i*rightLineStep)],
			yright[(int)(i*rightLineStep)],
         1, NULL, NULL, regs, cmd, ram, back_framebuffer);

		//so from 0 to the width of the texture / the length of the line is how far we need to step
		xtexturestep=interpolate(0,characterWidth,xlinelength);

		//now we need to interpolate the y texture coordinate across multiple lines
		ytexturestep=interpolate(0,characterHeight,total);

		//gouraud interpolation
		if(cmd->CMDPMOD & (1 << 2)) {

			//for each new line we need to step once more through each column
			//and add the orignal color + the number of steps taken times the step value to the bottom of the shape
			//to get the current colors to use to interpolate across the line

			leftColumnColor.r = colors[0].r +(topLeftToBottomLeftColorStep.r*i);
			leftColumnColor.g = colors[0].g +(topLeftToBottomLeftColorStep.g*i);
			leftColumnColor.b = colors[0].b +(topLeftToBottomLeftColorStep.b*i);

			rightColumnColor.r = colors[2].r +(topRightToBottomRightColorStep.r*i);
			rightColumnColor.g = colors[2].g +(topRightToBottomRightColorStep.g*i);
			rightColumnColor.b = colors[2].b +(topRightToBottomRightColorStep.b*i);

			//interpolate colors across to get the right step values
			leftToRightStep.r = interpolate(leftColumnColor.r,rightColumnColor.r,xlinelength);
			leftToRightStep.g = interpolate(leftColumnColor.g,rightColumnColor.g,xlinelength);
			leftToRightStep.b = interpolate(leftColumnColor.b,rightColumnColor.b,xlinelength);
		}

		DrawLine(
			xleft[(int)(i*leftLineStep)],
			yleft[(int)(i*leftLineStep)],
			xright[(int)(i*rightLineStep)],
			yright[(int)(i*rightLineStep)],
			1,
			ytexturestep*i, 
			xtexturestep,
			leftToRightStep.r,
			leftToRightStep.g,
			leftToRightStep.b,
         regs,
         cmd,
         ram, back_framebuffer
			);
	}
}

void VIDSoftVdp1NormalSpriteDraw(u8 * ram, Vdp1 * regs, u8 * back_framebuffer) {
   MGX_LANE_DECL(regs);

	s16 topLeftx,topLefty,topRightx,topRighty,bottomRightx,bottomRighty,bottomLeftx,bottomLefty;
	int spriteWidth;
	int spriteHeight;
   vdp1cmd_struct cmd;
	Vdp1ReadCommand(&cmd, regs->addr, ram);

	topLeftx = cmd.CMDXA + regs->localX;
	topLefty = cmd.CMDYA + regs->localY;
	spriteWidth = ((cmd.CMDSIZE >> 8) & 0x3F) * 8;
	spriteHeight = cmd.CMDSIZE & 0xFF;

	topRightx = topLeftx + (spriteWidth - 1);
	topRighty = topLefty;
	bottomRightx = topLeftx + (spriteWidth - 1);
	bottomRighty = topLefty + (spriteHeight - 1);
	bottomLeftx = topLeftx;
	bottomLefty = topLefty + (spriteHeight - 1);

#if defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_GPU_BATCHED)
   if(MercuryGpuNormal(topLeftx,topLefty,spriteWidth,spriteHeight,regs,&cmd,ram,back_framebuffer))return;
   MercuryGpuCpuBarrier(regs,&cmd);mgx_vdp_gpu_account(1,0);
#endif
#ifdef MERCURYGX2_FAST_SPRITES
   /* A normal sprite is an unscaled axis-aligned rectangle. Reuse the exact
    * texel and framebuffer rules, bypassing generic edge/Bresenham/double
    * interpolation. Gouraud/degenerate/wrapped coordinates retain drawQuad. */
   if(!(cmd.CMDPMOD & 4) && spriteWidth>0 && spriteHeight>0 &&
      (int)topLeftx+spriteWidth-1<=32767 &&
      (int)topLefty+spriteHeight-1<=32767)
   {
      int row,col;
      ++MercuryFastSprites;
      if(is_pre_clipped(topLeftx,topLefty,bottomLeftx,bottomLefty,
          topRightx,topRighty,bottomRightx,bottomRighty,regs))return;
      characterWidth=spriteWidth;characterHeight=spriteHeight;
      for(row=0;row<spriteHeight;++row)
      {
         int endcodes=0;
         if(MGX_LANE_ROW_OUT((topLefty+row)/vdp1interlace))continue; /* each row starts over (end codes) */
         for(col=0;col<spriteWidth;++col)
         {
            if(getpixel(row,col,&cmd,ram,regs)) {if(++endcodes==2)break;}
            else if(vdp1pixelsize==2)
               putpixel(topLeftx+col,topLefty+row,regs,&cmd,back_framebuffer);
            else putpixel8(topLeftx+col,topLefty+row,regs,&cmd,back_framebuffer);
         }
      }
      return;
   }
#endif
   drawQuad(topLeftx, topLefty, bottomLeftx, bottomLefty, topRightx, topRighty, bottomRightx, bottomRighty, ram, regs, &cmd, back_framebuffer);
}

void VIDSoftVdp1ScaledSpriteDraw(u8* ram, Vdp1*regs, u8 * back_framebuffer){

	s32 topLeftx,topLefty,topRightx,topRighty,bottomRightx,bottomRighty,bottomLeftx,bottomLefty;
	int x0,y0,x1,y1;
   vdp1cmd_struct cmd;
   Vdp1ReadCommand(&cmd, regs->addr, ram);
#ifdef MERCURYGX2_VDP1_EXACT
   if(mercury_vdp1_exact) {
#ifdef MERCURYGX2_FAST_SPRITES
      ++MercuryGeneralQuads;
#endif
      mgx_exact_scaled(ram, regs, &cmd, back_framebuffer);
      return;
   }
#endif

	x0 = cmd.CMDXA + regs->localX;
	y0 = cmd.CMDYA + regs->localY;

	switch ((cmd.CMDCTRL >> 8) & 0xF)
	{
	case 0x0: // Only two coordinates
	default:
		x1 = ((int)cmd.CMDXC) - x0 + regs->localX + 1;
		y1 = ((int)cmd.CMDYC) - y0 + regs->localY + 1;
		break;
	case 0x5: // Upper-left
		x1 = ((int)cmd.CMDXB) + 1;
		y1 = ((int)cmd.CMDYB) + 1;
		break;
	case 0x6: // Upper-Center
		x1 = ((int)cmd.CMDXB);
		y1 = ((int)cmd.CMDYB);
		x0 = x0 - x1/2;
		x1++;
		y1++;
		break;
	case 0x7: // Upper-Right
		x1 = ((int)cmd.CMDXB);
		y1 = ((int)cmd.CMDYB);
		x0 = x0 - x1;
		x1++;
		y1++;
		break;
	case 0x9: // Center-left
		x1 = ((int)cmd.CMDXB);
		y1 = ((int)cmd.CMDYB);
		y0 = y0 - y1/2;
		x1++;
		y1++;
		break;
	case 0xA: // Center-center
		x1 = ((int)cmd.CMDXB);
		y1 = ((int)cmd.CMDYB);
		x0 = x0 - x1/2;
		y0 = y0 - y1/2;
		x1++;
		y1++;
		break;
	case 0xB: // Center-right
		x1 = ((int)cmd.CMDXB);
		y1 = ((int)cmd.CMDYB);
		x0 = x0 - x1;
		y0 = y0 - y1/2;
		x1++;
		y1++;
		break;
	case 0xD: // Lower-left
		x1 = ((int)cmd.CMDXB);
		y1 = ((int)cmd.CMDYB);
		y0 = y0 - y1;
		x1++;
		y1++;
		break;
	case 0xE: // Lower-center
		x1 = ((int)cmd.CMDXB);
		y1 = ((int)cmd.CMDYB);
		x0 = x0 - x1/2;
		y0 = y0 - y1;
		x1++;
		y1++;
		break;
	case 0xF: // Lower-right
		x1 = ((int)cmd.CMDXB);
		y1 = ((int)cmd.CMDYB);
		x0 = x0 - x1;
		y0 = y0 - y1;
		x1++;
		y1++;
		break;
	}

	topLeftx = x0;
	topLefty = y0;

	topRightx = x1+x0 - 1;
	topRighty = topLefty;

	bottomRightx = x1+x0 - 1;
	bottomRighty = y1+y0 - 1;

	bottomLeftx = topLeftx;
	bottomLefty = y1+y0 - 1;

   drawQuad(topLeftx, topLefty, bottomLeftx, bottomLefty, topRightx, topRighty, bottomRightx, bottomRighty, ram, regs, &cmd, back_framebuffer);
}

void VIDSoftVdp1DistortedSpriteDraw(u8* ram, Vdp1*regs, u8 * back_framebuffer) {

	s32 xa,ya,xb,yb,xc,yc,xd,yd;
   vdp1cmd_struct cmd;

   Vdp1ReadCommand(&cmd, regs->addr, ram);

    xa = (s32)(cmd.CMDXA + regs->localX);
    ya = (s32)(cmd.CMDYA + regs->localY);

    xb = (s32)(cmd.CMDXB + regs->localX);
    yb = (s32)(cmd.CMDYB + regs->localY);

    xc = (s32)(cmd.CMDXC + regs->localX);
    yc = (s32)(cmd.CMDYC + regs->localY);

    xd = (s32)(cmd.CMDXD + regs->localX);
    yd = (s32)(cmd.CMDYD + regs->localY);

    drawQuad(xa, ya, xd, yd, xb, yb, xc, yc, ram, regs, &cmd, back_framebuffer);
}

static void gouraudLineSetup(double * redstep, double * greenstep, double * bluestep, int length, COLOR table1, COLOR table2, u8* ram, Vdp1* regs, vdp1cmd_struct * cmd, u8 * back_framebuffer) {
   MGX_LANE_DECL(regs);

	gouraudTable(ram ,regs, cmd);

	*redstep =interpolate(table1.r,table2.r,length);
	*greenstep =interpolate(table1.g,table2.g,length);
	*bluestep =interpolate(table1.b,table2.b,length);

	leftColumnColor.r = table1.r;
	leftColumnColor.g = table1.g;
	leftColumnColor.b = table1.b;
}

void VIDSoftVdp1PolylineDraw(u8* ram, Vdp1*regs, u8 * back_framebuffer)
{
   MGX_LANE_DECL(regs);
	int X[4];
	int Y[4];
	double redstep = 0, greenstep = 0, bluestep = 0;
	int length;
   vdp1cmd_struct cmd;

   Vdp1ReadCommand(&cmd, regs->addr, ram);

	X[0] = (int)regs->localX + (int)((s16)T1ReadWord(ram, regs->addr + 0x0C));
	Y[0] = (int)regs->localY + (int)((s16)T1ReadWord(ram, regs->addr + 0x0E));
	X[1] = (int)regs->localX + (int)((s16)T1ReadWord(ram, regs->addr + 0x10));
	Y[1] = (int)regs->localY + (int)((s16)T1ReadWord(ram, regs->addr + 0x12));
	X[2] = (int)regs->localX + (int)((s16)T1ReadWord(ram, regs->addr + 0x14));
	Y[2] = (int)regs->localY + (int)((s16)T1ReadWord(ram, regs->addr + 0x16));
	X[3] = (int)regs->localX + (int)((s16)T1ReadWord(ram, regs->addr + 0x18));
	Y[3] = (int)regs->localY + (int)((s16)T1ReadWord(ram, regs->addr + 0x1A));

   length = iterateOverLine(X[0], Y[0], X[1], Y[1], 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &greenstep, &bluestep, length, gouraudA, gouraudB, ram, regs, &cmd, back_framebuffer);
   DrawLine(X[0], Y[0], X[1], Y[1], 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);

   length = iterateOverLine(X[1], Y[1], X[2], Y[2], 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &greenstep, &bluestep, length, gouraudB, gouraudC, ram, regs, &cmd, back_framebuffer);
   DrawLine(X[1], Y[1], X[2], Y[2], 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);

   length = iterateOverLine(X[2], Y[2], X[3], Y[3], 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &greenstep, &bluestep, length, gouraudD, gouraudC, ram, regs, &cmd, back_framebuffer);
   DrawLine(X[3], Y[3], X[2], Y[2], 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);

   length = iterateOverLine(X[3], Y[3], X[0], Y[0], 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &greenstep, &bluestep, length, gouraudA, gouraudD, ram, regs, &cmd, back_framebuffer);
   DrawLine(X[0], Y[0], X[3], Y[3], 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);
}

void VIDSoftVdp1LineDraw(u8* ram, Vdp1*regs, u8* back_framebuffer)
{
   MGX_LANE_DECL(regs);
	int x1, y1, x2, y2;
	double redstep = 0, greenstep = 0, bluestep = 0;
	int length;
   vdp1cmd_struct cmd;

   Vdp1ReadCommand(&cmd, regs->addr, ram);

	x1 = (int)regs->localX + (int)((s16)T1ReadWord(ram, regs->addr + 0x0C));
	y1 = (int)regs->localY + (int)((s16)T1ReadWord(ram, regs->addr + 0x0E));
	x2 = (int)regs->localX + (int)((s16)T1ReadWord(ram, regs->addr + 0x10));
	y2 = (int)regs->localY + (int)((s16)T1ReadWord(ram, regs->addr + 0x12));

   length = iterateOverLine(x1, y1, x2, y2, 1, NULL, NULL, regs, &cmd, ram, back_framebuffer);
   gouraudLineSetup(&redstep, &bluestep, &greenstep, length, gouraudA, gouraudB, ram, regs, &cmd, back_framebuffer);
   DrawLine(x1, y1, x2, y2, 0, 0, 0, redstep, greenstep, bluestep, regs, &cmd, ram, back_framebuffer);
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1UserClipping(u8* ram, Vdp1*regs)
{
   regs->userclipX1 = T1ReadWord(ram, regs->addr + 0xC);
   regs->userclipY1 = T1ReadWord(ram, regs->addr + 0xE);
   regs->userclipX2 = T1ReadWord(ram, regs->addr + 0x14);
   regs->userclipY2 = T1ReadWord(ram, regs->addr + 0x16);
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1SystemClipping(u8* ram, Vdp1*regs)
{
   regs->systemclipX1 = 0;
   regs->systemclipY1 = 0;
   regs->systemclipX2 = T1ReadWord(ram, regs->addr + 0x14);
   regs->systemclipY2 = T1ReadWord(ram, regs->addr + 0x16);
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1LocalCoordinate(u8* ram, Vdp1*regs)
{
   regs->localX = T1ReadWord(ram, regs->addr + 0xC);
   regs->localY = T1ReadWord(ram, regs->addr + 0xE);
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1ReadFrameBuffer(u32 type, u32 addr, void * out)
{
#ifdef MERCURYGX2_ACCELERATED
   MercuryGpuVdp1Flush();
#endif

   u32 val;

   VidsoftWaitForVdp1Thread();

   switch (type)
   {
   case 0:
      val = T1ReadByte(vdp1backframebuffer, addr);
      *(u8*)out = val;
      break;
   case 1:
      val = T1ReadWord(vdp1backframebuffer, addr);
#ifndef WORDS_BIGENDIAN
      val = BSWAP16L(val);
#endif
      *(u16*)out = val;
      break;
   case 2:
#if 0 //enable when burning rangers is fixed
      val = T1ReadLong(vdp1backframebuffer, addr);
#ifndef WORDS_BIGENDIAN
      val = BSWAP32(val);
#endif
      val = (val & 0xffff) << 16 | (val & 0xffff0000) >> 16;
      *(u32*)out = val;
#else
      *(u32*)out = 0;
#endif
      break;
   default:
      break;
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1WriteFrameBuffer(u32 type, u32 addr, u32 val)
{
#ifdef MERCURYGX2_ACCELERATED
   MercuryGpuVdp1Flush();
#endif

   VidsoftWaitForVdp1Thread();

   switch (type)
   {
   case 0:
      T1WriteByte(vdp1backframebuffer, addr, val);
      break;
   case 1:
#ifndef WORDS_BIGENDIAN
      val = BSWAP16L(val);
#endif
      T1WriteWord(vdp1backframebuffer, addr, val);
      break;
   case 2:
      /* The framebuffer holds native u16 pixels (putpixel); the long's high
         half is the pixel at addr. Little-endian: byte-swap each half. Big-
         endian (Wii U): the long as is - the upstream half swap applied there
         too put each pixel pair in reverse order. */
#ifdef WORDS_BIGENDIAN
      T1WriteLong(vdp1backframebuffer, addr, val);
#else
      val = BSWAP32(val);
      val = (val & 0xffff) << 16 | (val & 0xffff0000) >> 16;
      T1WriteLong(vdp1backframebuffer, addr, val);
#endif
      break;
   default:
      break;
   }
}

//////////////////////////////////////////////////////////////////////////////

int VIDSoftVdp2Reset(void)
{
#ifdef MERCURYGX2_VG
   mercury_vg_full = 1;
#endif
#ifdef MERCURYGX2_VDP2_ASYNC
   MercuryVdp2Join();
#endif
#ifdef MERCURYGX2_VG_ASYNC
   MercuryVgJoin();
#endif
#ifdef MERCURYGX2_VIDEO_PIPE
   MercuryComposeDrop();mercury_last_tvmd=-1;mercury_pipe_image=mercury_compose_enabled=mercury_backline_pending=0;
#endif
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_SPRITE_DIRECT
static int mercury_sprite_direct,mercury_sprite_titan;
#endif
#ifdef MERCURYGX2_FRAME_SKIP
/* One image is prepared at VBLANK-OUT (DrawStart/DrawScreens) and completed at
 * the following VBLANK-IN (DrawEnd), which belongs to the NEXT core frame call.
 * The request is therefore latched per image here; a half-skipped image would
 * compose layers that were never prepared. */
int mercury_video_skip;          /* request for images started from now on */
int mercury_video_skip_image;    /* decision of the image in progress */
int mercury_video_image_drawn=1; /* last completed image was composed */
#endif
void VIDSoftVdp2DrawStart(void)
{
#ifdef MERCURYGX2_VDP2_ASYNC
   MercuryVdp2Join();
#endif
#ifdef MERCURYGX2_VG_ASYNC
   MercuryVgJoin();
#endif
#ifdef MERCURYGX2_FRAME_SKIP
   mercury_video_skip_image=mercury_video_skip;
   if(mercury_video_skip_image)return; /* back/line screen are display-only */
#endif
#ifdef MERCURYGX2_SPRITE_DIRECT
   /* Every image starts with Titan authoritative: DrawScreens may not run
      (display off) and must not leave an older plane to be restored. */
   mercury_sprite_direct=0;mercury_sprite_titan=1;
#endif
   MGX_PROFILE_BEGIN(MGX_PERF_VDP2);
#ifdef MERCURYGX2_VIDEO_PIPE
   /* Pipelined images: non-interlaced, same TVMD as the previous image (the
      serial order draws the back screen before a resolution change), display
      on, workers available. Anything else is composed serially, after the
      pending composition is completed. */
   mercury_pipe_image=mercury_vdp2_parallel && mgx_async_available_slot(1) && mgx_async_available_slot(2) && !mgx_async_lazy() &&
      ((Vdp2Regs->TVMD>>6)&3)!=3 && (Vdp2Regs->TVMD&0x8000) && mercury_last_tvmd==(int)Vdp2Regs->TVMD;
   mercury_last_tvmd=Vdp2Regs->TVMD;
   if(!mercury_pipe_image)MercuryComposeFlush();
   mercury_compose_enabled=mercury_pipe_image;
   mercury_backline_pending=mercury_pipe_image;
   if(!mercury_pipe_image)
#endif
   {
   int titanblendmode = TITAN_BLEND_TOP;
   if (Vdp2Regs->CCCTL & 0x100) titanblendmode = TITAN_BLEND_ADD;
   else if (Vdp2Regs->CCCTL & 0x200) titanblendmode = TITAN_BLEND_BOTTOM;
   TitanSetBlendingMode(titanblendmode);

#ifdef MERCURYGX2_VG_ASYNC
   /* Drawn by the describe job, else before anything else draws (VgBackLine). */
   mercury_vg_bl_lines = vdp2height;
   TitanGetResolution(&mercury_vg_bl_width, &titanblendmode);
   mercury_vg_bl_pending = 1;
#else
   Vdp2DrawBackScreen();
   Vdp2DrawLineScreen();
#endif
   }

   //dracula x bad cycle setting
   if (Vdp2Regs->CYCA0L == 0x5566 &&
      Vdp2Regs->CYCA0U == 0x47ff &&
      Vdp2Regs->CYCA1L == 0xffff &&
      Vdp2Regs->CYCA1U == 0xffff &&
      Vdp2Regs->CYCB0L == 0x12ff &&
      Vdp2Regs->CYCB0U == 0x03ff &&
      Vdp2Regs->CYCB1L == 0xffff &&
      Vdp2Regs->CYCB1U == 0xffff)
   {
      bad_cycle_setting[TITAN_NBG3] = 1;
   }
   else
      bad_cycle_setting[TITAN_NBG3] = 0;

   MGX_PROFILE_END(MGX_PERF_VDP2);
}

//////////////////////////////////////////////////////////////////////////////


void VidsoftDrawSprite(Vdp2 * vdp2_regs, u8 * spr_window_mask, u8* vdp1_front_framebuffer, u8 * vdp2_ram, Vdp1* vdp1_regs, Vdp2* vdp2_lines, u8*color_ram)
{
   int i, i2;
#ifdef MERCURYGX2_PARALLEL_VIDEO
   unsigned row_begin,row_end;
   mgx_video_row_range(vdp2height,&row_begin,&row_end);
#endif
   u16 pixel;
   u8 prioritytable[8];
   u32 vdp1coloroffset;
   int colormode = vdp2_regs->SPCTL & 0x20;
   vdp2draw_struct info = { 0 };
   int islinewindow;
   clipping_struct clip[2];
   u32 linewnd0addr, linewnd1addr;
   int wctl;
   clipping_struct colorcalcwindow[2];
   int framebuffer_readout_y = 0;
   int start_line = 0, line_increment = 0;
   int sprite_window_enabled = vdp2_regs->SPCTL & 0x10;
   int vdp1spritetype = 0;

   if (sprite_window_enabled)
   {
#ifdef MERCURYGX2_PARALLEL_VIDEO
      if(!mgx_video_parallel_active())
#endif
      memset(spr_window_mask, 0, 704 * 512);
   }

   // Figure out whether to draw vdp1 framebuffer or vdp2 framebuffer pixels
   // based on priority
   if (Vdp1External.disptoggle && (vdp2_regs->TVMD & 0x8000))
   {
      int SPCCCS = (vdp2_regs->SPCTL >> 12) & 0x3;
      int SPCCN = (vdp2_regs->SPCTL >> 8) & 0x7;
      u8 colorcalctable[8];
      vdp2rotationparameterfp_struct p;
      int x, y;
      int output_y = 0;

      prioritytable[0] = vdp2_regs->PRISA & 0x7;
      prioritytable[1] = (vdp2_regs->PRISA >> 8) & 0x7;
      prioritytable[2] = vdp2_regs->PRISB & 0x7;
      prioritytable[3] = (vdp2_regs->PRISB >> 8) & 0x7;
      prioritytable[4] = vdp2_regs->PRISC & 0x7;
      prioritytable[5] = (vdp2_regs->PRISC >> 8) & 0x7;
      prioritytable[6] = vdp2_regs->PRISD & 0x7;
      prioritytable[7] = (vdp2_regs->PRISD >> 8) & 0x7;
      colorcalctable[0] = ((~vdp2_regs->CCRSA & 0x1F) << 1) + 1;
      colorcalctable[1] = ((~vdp2_regs->CCRSA >> 7) & 0x3E) + 1;
      colorcalctable[2] = ((~vdp2_regs->CCRSB & 0x1F) << 1) + 1;
      colorcalctable[3] = ((~vdp2_regs->CCRSB >> 7) & 0x3E) + 1;
      colorcalctable[4] = ((~vdp2_regs->CCRSC & 0x1F) << 1) + 1;
      colorcalctable[5] = ((~vdp2_regs->CCRSC >> 7) & 0x3E) + 1;
      colorcalctable[6] = ((~vdp2_regs->CCRSD & 0x1F) << 1) + 1;
      colorcalctable[7] = ((~vdp2_regs->CCRSD >> 7) & 0x3E) + 1;

      vdp1coloroffset = (vdp2_regs->CRAOFB & 0x70) << 4;
      vdp1spritetype = vdp2_regs->SPCTL & 0xF;

      ReadVdp2ColorOffset(vdp2_regs, &info, 0x40, 0x40);

      wctl = vdp2_regs->WCTLC >> 8;
      clip[0].xstart = clip[0].ystart = clip[0].xend = clip[0].yend = 0;
      clip[1].xstart = clip[1].ystart = clip[1].xend = clip[1].yend = 0;
      ReadWindowData(wctl, clip, vdp2_regs);
      linewnd0addr = linewnd1addr = 0;
      ReadLineWindowData(&islinewindow, wctl, &linewnd0addr, &linewnd1addr, vdp2_regs);

      /* color calculation window: in => no color calc, out => color calc */
      ReadWindowData(vdp2_regs->WCTLD >> 8, colorcalcwindow, vdp2_regs);

      if (vdp1_regs->TVMR & 2)
         Vdp2ReadRotationTableFP(0, &p, vdp2_regs, vdp2_ram);

      info.titan_which_layer = TITAN_SPRITE;

      info.linescreen = (vdp2_regs->LNCLEN >> 5) & 1;

      Vdp2GetInterlaceInfo(&start_line, &line_increment);
#ifdef MERCURYGX2_VG
      if (mercury_vg_desc) {
         const int hb = VG_HDR(TITAN_SPRITE);
         int k;
         VgWs(hb + H_KIND, VG_KIND_SPRITE);
         VgWs(hb + H_ROWS, VgLayerRows());
         VgWs(hb + H_WIDTH, vdp2width);
         VgWs(hb + H_WCTL, wctl);
         VgWs(hb + H_VDP2W, vdp2width);
         VgWs(hb + H_VDP2H, vdp2height);
         VgWs(hb + H_CCWCTL, vdp2_regs->WCTLD >> 8);
         VgClip(hb + H_CCCLIP, colorcalcwindow);
         VgWs(hb + H_LINESCREEN, info.linescreen);
         VgWs(hb + H_CRAMMODE, Vdp2Internal.ColorMode);
         VgWs(hb + H_SP_COLORMODE, colormode != 0);
         VgWs(hb + H_SP_TYPE, vdp1spritetype);
         VgWs(hb + H_SP_SWE, sprite_window_enabled != 0);
         VgWs(hb + H_SP_SPCCCS, SPCCCS);
         VgWs(hb + H_SP_SPCCN, SPCCN);
         VgWs(hb + H_SP_CCCTL, vdp2_regs->CCCTL);
         VgWs(hb + H_SP_VDP1OFS, vdp1coloroffset);
         VgWs(hb + H_SP_PIXSIZE, vdp1pixelsize);
         VgWs(hb + H_SP_VDP1W, vdp1width);
         VgWs(hb + H_SP_VDP1H, vdp1height);
         if (vdp1_regs->TVMR & 2) VgWs(hb + H_SP_READOUT, 1);
         else if (vdp1width == 1024 && vdp2_x_hires) VgWs(hb + H_SP_READOUT, 2);
         else if (vdp1width == 512 && vdp2_x_hires) VgWs(hb + H_SP_READOUT, 3);
         else if (vdp1width == 1024 && !vdp2_x_hires) VgWs(hb + H_SP_READOUT, 4);
         else VgWs(hb + H_SP_READOUT, 0);
         for (k = 0; k < 8; ++k) {
            VgWs(hb + H_SP_PRIO + k, prioritytable[k]);
            VgWs(hb + H_SP_CCT + k, colorcalctable[k]);
         }
         if (vdp1_regs->TVMR & 2) {
            VgWs(hb + H_SP_XST, p.Xst); VgWs(hb + H_SP_DX, p.deltaX); VgWs(hb + H_SP_DXST, p.deltaXst);
            VgWs(hb + H_SP_YST, p.Yst); VgWs(hb + H_SP_DY, p.deltaY); VgWs(hb + H_SP_DYST, p.deltaYst);
         }
         VgClearRows(TITAN_SPRITE, VgLayerRows());
      }
#endif

      for (i2 = start_line; i2 < vdp2height; i2 += line_increment)
      {
         float framebuffer_readout_pos = 0;

         ReadLineWindowClip(islinewindow, clip, &linewnd0addr, &linewnd1addr, vdp2_ram, vdp2_regs);

         if (vdp2_interlace)
            LoadLineParamsSprite(&info, i2 / 2, vdp2_lines);
         else
            LoadLineParamsSprite(&info, i2, vdp2_lines);
#ifdef MERCURYGX2_SPRITE_LINE_PRIO
         {  /* MercuryGX2 76: sprite priorities and color calculation ratios
               of this line (Resident Evil's menu raises S0PRIN on the text
               lines only); upstream used the registers of the frame. */
            const Vdp2 *lr = Vdp2RestoreRegs(vdp2_interlace ? i2 / 2 : i2, vdp2_lines);
            if (lr) {
               prioritytable[0] = lr->PRISA & 0x7; prioritytable[1] = (lr->PRISA >> 8) & 0x7;
               prioritytable[2] = lr->PRISB & 0x7; prioritytable[3] = (lr->PRISB >> 8) & 0x7;
               prioritytable[4] = lr->PRISC & 0x7; prioritytable[5] = (lr->PRISC >> 8) & 0x7;
               prioritytable[6] = lr->PRISD & 0x7; prioritytable[7] = (lr->PRISD >> 8) & 0x7;
               colorcalctable[0] = ((~lr->CCRSA & 0x1F) << 1) + 1; colorcalctable[1] = ((~lr->CCRSA >> 7) & 0x3E) + 1;
               colorcalctable[2] = ((~lr->CCRSB & 0x1F) << 1) + 1; colorcalctable[3] = ((~lr->CCRSB >> 7) & 0x3E) + 1;
               colorcalctable[4] = ((~lr->CCRSC & 0x1F) << 1) + 1; colorcalctable[5] = ((~lr->CCRSC >> 7) & 0x3E) + 1;
               colorcalctable[6] = ((~lr->CCRSD & 0x1F) << 1) + 1; colorcalctable[7] = ((~lr->CCRSD >> 7) & 0x3E) + 1;
            }
         }
#endif

         if (vdp2_interlace)
         {
            y = framebuffer_readout_y;
            framebuffer_readout_y += 1;
         }
         else
         {
            y = i2;
         }

#ifdef MERCURYGX2_PARALLEL_VIDEO
         if((unsigned)i2<row_begin || (unsigned)i2>=row_end) {++output_y;continue;}
#endif
#ifdef MERCURYGX2_VG
         if (mercury_vg_desc) {
            if (output_y < VG_LINES) {
               const int lb = VG_LINE(TITAN_SPRITE, output_y);
               int k;
               VgLineCommon(lb, i2, clip, &info);
               VgWs(lb + L_Y, y);
               for (k = 0; k < 8; ++k) { /* 76: per line (SPRITE_LINE_PRIO) */
                  VgWs(lb + L_SP_PRIO + k, prioritytable[k]);
                  VgWs(lb + L_SP_CCT + k, colorcalctable[k]);
               }
            }
         } else
#endif
         for (i = 0; i < vdp2width; i++)
         {

            info.titan_shadow_type = 0;

            // See if screen position is clipped, if it isn't, continue
            if (!(vdp2_regs->SPCTL & 0x10))
            {
               if (!TestBothWindow(wctl, clip, i, i2))
               {
                  continue;
               }
            }

            if (vdp1_regs->TVMR & 2) {
               x = (touint(p.Xst + i * p.deltaX + i2 * p.deltaXst)) & (vdp1width - 1);
               y = (touint(p.Yst + i * p.deltaY + i2 * p.deltaYst)) & (vdp1height - 1);
            }
            else
            {
               if (vdp1width == 1024 && vdp2_x_hires)
               {
                  //hi res vdp1 and hi res vdp2
                  //pixels 1:1
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += 1;
               }
               else if (vdp1width == 512 && vdp2_x_hires)
               {
                  //low res vdp1,hi res vdp2
                  //vdp1 pixel doubling
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += .5;
               }
               else if (vdp1width == 1024 && (!vdp2_x_hires))
               {
                  //hi res vdp1, low res vdp2
                  //the vdp1 framebuffer is read out at half-res
                  x = (int)framebuffer_readout_pos;
                  framebuffer_readout_pos += 2;
               }
               else
                  x = i;
            }

            if (vdp1pixelsize == 2)
            {
               // 16-bit pixel size
               pixel = ((u16 *)vdp1_front_framebuffer)[(y * vdp1width) + x];

               if (pixel == 0)
                  ;
               else if (pixel & 0x8000 && colormode)
               {
                  // 16 BPP               
                  u8 alpha = 0x3F;
                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[0] <= SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 1:
                        if (prioritytable[0] == SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 2:
                        if (prioritytable[0] >= SPCCN)
                        {
                           alpha = colorcalctable[0];
                           if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        }
                        break;
                     case 3:
                        alpha = colorcalctable[0];
                        if (vdp2_regs->CCCTL & 0x300) alpha |= 0x80;
                        break;
                     }
                  }

                  // if pixel is 0x8000, only draw pixel if sprite window
                  // is disabled/sprite type 2-7. sprite types 0 and 1 are
                  // -always- drawn and sprite types 8-F are always
                  // transparent.
                  if (pixel != 0x8000 || vdp1spritetype < 2 || (vdp1spritetype < 8 && !(vdp2_regs->SPCTL & 0x10)))
                     TitanPutPixel(prioritytable[0], i, output_y, info.PostPixelFetchCalc(&info, COLSAT2YAB16(alpha, pixel)), info.linescreen, &info);
               }
               else
               {
                  // Color bank
                  spritepixelinfo_struct spi;
                  u8 alpha = 0x3F;
                  u32 dot;

                  Vdp1GetSpritePixelInfo(vdp1spritetype, &pixel, &spi);
                  if (spi.normalshadow)
                  {
                     info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                     TitanPutPixel(prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info);
                     continue;
                  }

                  dot = Vdp2ColorRamGetColor(vdp1coloroffset + pixel,color_ram);

                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     int transparent = 0;

                     /* Sprite color calculation */
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[spi.priority] <= SPCCN)
                           transparent = 1;
                        break;
                     case 1:
                        if (prioritytable[spi.priority] == SPCCN)
                           transparent = 1;
                        break;
                     case 2:
                        if (prioritytable[spi.priority] >= SPCCN)
                           transparent = 1;
                        break;
                     case 3:
                        if (dot & 0x80000000)
                           transparent = 1;
                        break;
                     }

                     if (vdp2_regs->CCCTL & 0x200) {
                        /* "bottom" mode, the alpha channel will be used by another layer,
                        so we set it regardless of whether sprites are transparent or not.
                        The highest priority bit is only set if the sprite is transparent
                        (in this case, it's the alpha channel of the lower priority layer
                        that will be used. */
                        alpha = colorcalctable[spi.colorcalc];
                        if (transparent) alpha |= 0x80;
                     }
                     else if (transparent) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (vdp2_regs->CCCTL & 0x100) alpha |= 0x80;
                     }
                  }
                  if (spi.msbshadow)
                  {
                     if (sprite_window_enabled) {
                        spr_window_mask[(y*vdp2width) + x] = 1;
                        info.titan_shadow_type = TITAN_MSB_SHADOW;
                     }
                     else
                     {
                        info.titan_shadow_type = TITAN_MSB_SHADOW;
                     }

                     if (pixel == 0)
                     {
                        TitanPutPixel(prioritytable[spi.priority], i, output_y, info.PostPixelFetchCalc(&info, COLSAT2YAB32(alpha, 0)), info.linescreen, &info);
                        continue;
                     }
                  }

                  if ((sprite_window_enabled))
                  {
                     if (!TestBothWindow(wctl, clip, i, i2))
                     {
                        continue;
                     }
                  }

                  TitanPutPixel(prioritytable[spi.priority], i, output_y, info.PostPixelFetchCalc(&info, COLSAT2YAB32(alpha, dot)), info.linescreen, &info);
               }
            }
            else
            {
               // 8-bit pixel size
               pixel = vdp1_front_framebuffer[(y * vdp1width) + x];

               if (pixel != 0)
               {
                  // Color bank(fix me)
                  spritepixelinfo_struct spi;
                  u8 alpha = 0x3F;
                  u32 dot;

                  Vdp1GetSpritePixelInfo(vdp1spritetype, &pixel, &spi);
                  if (spi.normalshadow)
                  {
                     info.titan_shadow_type = TITAN_NORMAL_SHADOW;
                     TitanPutPixel(prioritytable[spi.priority], i, output_y, COLSAT2YAB16(0x3f, 0), info.linescreen, &info);
                     continue;
                  }

                  dot = Vdp2ColorRamGetColor(vdp1coloroffset + pixel, color_ram);

                  if (TestBothWindow(vdp2_regs->WCTLD >> 8, colorcalcwindow, i, i2) && (vdp2_regs->CCCTL & 0x40))
                  {
                     int transparent = 0;

                     /* Sprite color calculation */
                     switch (SPCCCS) {
                     case 0:
                        if (prioritytable[spi.priority] <= SPCCN)
                           transparent = 1;
                        break;
                     case 1:
                        if (prioritytable[spi.priority] == SPCCN)
                           transparent = 1;
                        break;
                     case 2:
                        if (prioritytable[spi.priority] >= SPCCN)
                           transparent = 1;
                        break;
                     case 3:
                        if (dot & 0x80000000)
                           transparent = 1;
                        break;
                     }

                     if (vdp2_regs->CCCTL & 0x200) {
                        /* "bottom" mode, the alpha channel will be used by another layer,
                        so we set it regardless of whether sprites are transparent or not.
                        The highest priority bit is only set if the sprite is transparent
                        (in this case, it's the alpha channel of the lower priority layer
                        that will be used. */
                        alpha = colorcalctable[spi.colorcalc];
                        if (transparent) alpha |= 0x80;
                     }
                     else if (transparent) {
                        alpha = colorcalctable[spi.colorcalc];
                        if (vdp2_regs->CCCTL & 0x100) alpha |= 0x80;
                     }
                  }

                  TitanPutPixel(prioritytable[spi.priority], i, output_y, info.PostPixelFetchCalc(&info, COLSAT2YAB32(alpha, dot)), info.linescreen, &info);
               }
            }
         }

         output_y++;
      }
   }
}

#ifdef MERCURYGX2_VG
extern void TitanVgCompose(u32 *desc);
static MgxVgPacket *mercury_vg_packet;
static int mercury_vg_erase;
/* A new session (boot of another game): the GPU keeps the layer buffers and
 * the composed image of the previous one. Clear the layers with the first
 * image and stop presenting the old image until then (a frame of the
 * previous game flashed before the next game's logo). */
extern void mgx_vg_session_reset(void) __attribute__((weak));
static void VgSessionReset(void)
{
   mercury_vg_erase = 1;
   if (mgx_vg_session_reset) mgx_vg_session_reset();
}
/* VDP2 RAM: each packet copies only the 1 KiB pages written since its own
 * last copy (dirty masks of the last VG_HIST snapshots); a packet older than
 * that, a reset, and every 64th snapshot copy everything. */
/* VG_ASYNC: each core writes back from its CPU cache what it wrote into the
 * packet (only that), so the backend skips the CPU flush of whole tables. */
#ifdef MERCURYGX2_VG_ASYNC
#define VG_FLUSH(address, bytes) mgx_vg_cpu_flush((address), (unsigned)(bytes))
#else
#define VG_FLUSH(address, bytes) ((void)0)
#endif
#ifdef WORDS_BIGENDIAN
extern u32 mercury_vdp2_dirty[16];
#define VG_HIST 8
static u32 mercury_vg_hist[VG_HIST][16];
static unsigned mercury_vg_serial = 0;
unsigned long long mercury_vg_copied_kib;
/* Returns nonzero when VDP2 RAM may differ from the previous snapshot (pages
 * written since, or a full copy: the full copies also bound how long a layer
 * buffer is reused). */
static int VgCopyVram(MgxVgPacket *pk)
{
   unsigned w, k;
   int changed = 0;
   const unsigned n = ++mercury_vg_serial;
   memcpy(mercury_vg_hist[n % VG_HIST], mercury_vdp2_dirty, sizeof(mercury_vdp2_dirty));
   memset(mercury_vdp2_dirty, 0, sizeof(mercury_vdp2_dirty));
   for (w = 0; w < 16; ++w) changed |= mercury_vg_hist[n % VG_HIST][w] != 0;
   if (mercury_vg_full || pk->vram_serial == 0 || n - pk->vram_serial >= VG_HIST || (n & 63) == 0) {
      changed = 1;
      memcpy(pk->vram, Vdp2Ram, 0x80000);
      VG_FLUSH(pk->vram, 0x80000);
      mercury_vg_copied_kib += 512;
      mercury_vg_full = 0;
   } else for (w = 0; w < 16; ++w) {
      u32 bits = 0;
      unsigned b = 0;
      for (k = pk->vram_serial + 1; k <= n; ++k) bits |= mercury_vg_hist[k % VG_HIST][w];
      while (b < 32) {
         unsigned e;
         if (!(bits & (1u << b))) { ++b; continue; }
         e = b;
         while (e < 32 && (bits & (1u << e))) ++e;
         memcpy((u8 *)pk->vram + (w * 32 + b) * 1024, Vdp2Ram + (w * 32 + b) * 1024, (e - b) * 1024);
         VG_FLUSH((u8 *)pk->vram + (w * 32 + b) * 1024, (e - b) * 1024);
         mercury_vg_copied_kib += e - b;
         b = e;
      }
   }
   pk->vram_serial = n;
   return changed;
}
#endif
/* Word copies of the memories the per-pixel work reads, as of VBLANK-OUT.
 * VG_ASYNC: the owner copies VDP2 RAM and CRAM (written during the active
 * display), the describe job the VDP1 front framebuffer (no writer before
 * the swap at VBLANK-IN, which joins first). */
static void VgSnapshotFb(MgxVgPacket *pk)
{
#ifdef WORDS_BIGENDIAN
   memcpy(pk->fb, vdp1frontframebuffer, 0x40000);
   VG_FLUSH(pk->fb, 0x40000);
#else
   unsigned k;
   if (vdp1pixelsize == 2) {
      const u16 *fb = (const u16 *)vdp1frontframebuffer;
      for (k = 0; k < VG_FB_WORDS; ++k) pk->fb[k] = ((u32)fb[k * 2] << 16) | fb[k * 2 + 1];
   } else
      for (k = 0; k < VG_FB_WORDS; ++k) pk->fb[k] = T1ReadLong(vdp1frontframebuffer, k * 4);
#endif
}
static unsigned mercury_vg_content_gen;
static void VgSnapshotVdp2(MgxVgPacket *pk)
{
#ifdef WORDS_BIGENDIAN
   static u8 last_cram[0x1000];
   int changed = VgCopyVram(pk);
   if (memcmp(last_cram, Vdp2ColorRam, 0x1000) != 0) { memcpy(last_cram, Vdp2ColorRam, 0x1000); changed = 1; }
   memcpy(pk->cram, Vdp2ColorRam, 0x1000);
   VG_FLUSH(pk->cram, 0x1000);
   if (changed) ++mercury_vg_content_gen;
#else
   unsigned k;
   for (k = 0; k < VG_VRAM_WORDS; ++k) pk->vram[k] = T1ReadLong(Vdp2Ram, k * 4);
   for (k = 0; k < VG_CRAM_WORDS; ++k) pk->cram[k] = T2ReadLong(Vdp2ColorRam, k * 4);
   ++mercury_vg_content_gen; /* no write tracking here: never reused */
#endif
   pk->content_gen = mercury_vg_content_gen;
}
/* 76: layer reuse. The last described words of each layer (header and rows,
 * the words the per-pixel work can read) and the image that first had them;
 * a layer whose words and memory are unchanged points at that image. Not for
 * sprites (framebuffer) nor while the sprite window mask is rebuilt. */
typedef char mercury_vg_used_check[(H_SP_DYST < VG_HDR_USED && L_P2 + R_LINESCREEN < VG_LINE_USED) ? 1 : -1];
static u32 mercury_vg_last[6][VG_HDR_USED + 256 * VG_LINE_USED];
static unsigned mercury_vg_last_gen[6], mercury_vg_last_base[6], mercury_vg_describe_id;
/* 0.4.1: the reuse test of each layer runs in the part that described it,
 * right after its rows were written (still in that core's cache), instead of
 * on the owner after both parts: physical 84 showed VgDescribeEnd's copies at
 * 9% of the emulation core (Marvel), reading rows the parts had flushed. The
 * layers are independent (each has its own last words, image and buffer);
 * the image id and the sprite window flag are set by the owner in
 * VgDescribeBegin, before the parts start. Same result as before. */
static unsigned mercury_vg_cur_id;
static int mercury_vg_cur_swe;
unsigned long long mercury_vg_layers_same[2]; /* log/test, per part */
static void VgLayerBase(MgxVgPacket *pk, int L, int part)
{
   const u32 *hdr = pk->desc + VG_HDR(L);
   const u32 kind = hdr[H_KIND];
   u32 *last = mercury_vg_last[L];
   int rows, same, y;
   pk->layer_base[L] = 0;
   if ((kind != VG_KIND_SCROLL && kind != VG_KIND_ROT) || mercury_vg_cur_swe) { mercury_vg_last_base[L] = 0; return; }
   rows = (int)hdr[H_ROWS] < 256 ? (int)hdr[H_ROWS] : 256;
   same = mercury_vg_last_base[L] != 0 && mercury_vg_last_gen[L] == pk->content_gen &&
          memcmp(last, hdr, VG_HDR_USED * 4) == 0;
   for (y = 0; same && y < rows; ++y)
      same = memcmp(last + VG_HDR_USED + y * VG_LINE_USED, pk->desc + VG_LINE(L, y), VG_LINE_USED * 4) == 0;
   if (same) { pk->layer_base[L] = mercury_vg_last_base[L]; ++mercury_vg_layers_same[part]; return; }
   memcpy(last, hdr, VG_HDR_USED * 4);
   for (y = 0; y < rows; ++y) memcpy(last + VG_HDR_USED + y * VG_LINE_USED, pk->desc + VG_LINE(L, y), VG_LINE_USED * 4);
   mercury_vg_last_gen[L] = pk->content_gen;
   mercury_vg_last_base[L] = mercury_vg_cur_id;
   pk->layer_base[L] = mercury_vg_cur_id;
}
#ifdef MERCURYGX2_VG_TIMING
/* Test-only (PPC replay): time of each part of the VDP2 GPU job, in ns:
 * [0] back/line screens, [1] VDP1 framebuffer copy, [2] sprites, [3..6]
 * NBG0..3, [7] RBG0. The harness prints them per frame. */
#include <time.h>
unsigned long long mgx_vg_timing[9]; /* [8] VDP1 drawing (vdp1.c) */
static unsigned long long vg_now(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (unsigned long long)t.tv_sec*1000000000ull+(unsigned long long)t.tv_nsec;}
#define VG_T(i, call) do { const unsigned long long t0_ = vg_now(); call; mgx_vg_timing[i] += vg_now() - t0_; } while (0)
#else
#define VG_T(i, call) call
#endif
/* The layer functions describe the image instead of drawing it. */
/* 78 (VG_SPLIT): the describe in parts. Begin (owner): the packet's layer
 * kinds; part 0: sprites, NBG0, NBG1; part 1: NBG2, NBG3, RBG0 (each layer
 * writes only its own header and rows, so the parts can run on two cores);
 * end (owner, after both): rows, layer reuse, described. A part flushes what
 * it wrote (VG_ASYNC). */
static void VgFlushLayer(MgxVgPacket *pk, int L)
{
#ifdef MERCURYGX2_VG_ASYNC
   const int rows = pk->desc[VG_HDR(L) + H_KIND] != VG_KIND_NONE ? (int)pk->desc[VG_HDR(L) + H_ROWS] : 0;
   VG_FLUSH(pk->desc + VG_HDR(L), VG_HDR_WORDS * 4);
   if (rows > 0) VG_FLUSH(pk->desc + VG_LINE(L, 0), (unsigned)rows * VG_LINE_WORDS * 4);
#else
   (void)pk; (void)L;
#endif
}
static void VgDescribeBegin(MgxVgPacket *pk)
{
   int L;
   /* direct writes: mercury_vg_desc turns the layer functions into describes,
      so it is set only inside the parts (the owner may still draw with the
      CPU renderer before they run) */
   for (L = 0; L < 6; ++L) pk->desc[VG_HDR(L) + H_KIND] = VG_KIND_NONE;
   pk->desc[VG_HDR(TITAN_SPRITE) + H_SP_SWE] = (u32)((Vdp2Regs->SPCTL & 0x10) != 0);
   /* layer reuse (VgLayerBase): this image's id (never 0) */
   mercury_vg_cur_id = ++mercury_vg_describe_id ? mercury_vg_describe_id : ++mercury_vg_describe_id;
   mercury_vg_cur_swe = (Vdp2Regs->SPCTL & 0x10) != 0;
#ifdef MERCURYGX2_VG_ASYNC
   VG_FLUSH(pk->desc, 8 * VG_HDR_WORDS * 4);
#endif
}
static void VgDescribePart(MgxVgPacket *pk, int part)
{
   mercury_vg_desc = pk->desc;
   if (part == 0) {
      VG_T(2, VidsoftDrawSprite(Vdp2Regs, sprite_window_mask, vdp1frontframebuffer, Vdp2Ram, MGX_ROWS_VDP1REGS, Vdp2Lines, Vdp2ColorRam));
      VG_T(3, Vdp2DrawNBG0(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, MGX_ROWS_CELLS));
      VG_T(4, Vdp2DrawNBG1(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, MGX_ROWS_CELLS));
      VgLayerBase(pk, TITAN_SPRITE, 0); VgLayerBase(pk, TITAN_NBG0, 0); VgLayerBase(pk, TITAN_NBG1, 0);
      VgFlushLayer(pk, TITAN_SPRITE); VgFlushLayer(pk, TITAN_NBG0); VgFlushLayer(pk, TITAN_NBG1);
   } else {
      VG_T(5, Vdp2DrawNBG2(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, MGX_ROWS_CELLS));
      VG_T(6, Vdp2DrawNBG3(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, MGX_ROWS_CELLS));
      VG_T(7, Vdp2DrawRBG0(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, MGX_ROWS_CELLS));
      VgLayerBase(pk, TITAN_NBG2, 1); VgLayerBase(pk, TITAN_NBG3, 1); VgLayerBase(pk, TITAN_RBG0, 1);
      VgFlushLayer(pk, TITAN_NBG2); VgFlushLayer(pk, TITAN_NBG3); VgFlushLayer(pk, TITAN_RBG0);
   }
}
static void VgDescribeEnd(MgxVgPacket *pk)
{
   int L;
   mercury_vg_desc = NULL;
   for (L = 0; L < 6; ++L) pk->desc_rows[L] = pk->desc[VG_HDR(L) + H_KIND] != VG_KIND_NONE ? (int)pk->desc[VG_HDR(L) + H_ROWS] : 0;
   pk->width = vdp2width;
   pk->height = vdp2height;
   pk->layer_rows = VgLayerRows();
   pk->mask_clear = (Vdp2Regs->SPCTL & 0x10) != 0;
   pk->described = 1; /* layer_base: set by the parts (VgLayerBase) */
}
static void VgDescribeLayers(MgxVgPacket *pk)
{
   VgDescribeBegin(pk);
   VgDescribePart(pk, 0);
   VgDescribePart(pk, 1);
   VgDescribeEnd(pk);
}
#ifdef MERCURYGX2_VG_ASYNC
static void VgBackLine(void)
{
   if (!mercury_vg_bl_pending) return;
   mercury_vg_bl_pending = 0;
#if defined(MERCURYGX2_VG_SPLIT) && defined(MERCURYGX2_VDP2_GPU) && !defined(MERCURYGX2_VG_CHECK)
   mercury_vg_bl_first = 1;
   Vdp2DrawBackScreen();
   mercury_vg_bl_first = 0;
   mercury_vg_bl_partial = 1;
#else
   Vdp2DrawBackScreen();
#endif
   Vdp2DrawLineScreen();
}
/* The back screen as the CPU renderer reads it (whole lines). */
static void VgBackWhole(void)
{
#if defined(MERCURYGX2_VG_SPLIT) && defined(MERCURYGX2_VDP2_GPU) && !defined(MERCURYGX2_VG_CHECK)
   int y;
   if (!mercury_vg_bl_partial) return;
   mercury_vg_bl_partial = 0;
   for (y = 0; y < mercury_vg_bl_lines; y++) TitanExpandBackLine(y, mercury_vg_bl_width);
#endif
}
unsigned long long mercury_vg_async_jobs, mercury_vg_async_sync; /* log only */
extern int mgx_vg_pick_slot(void) __attribute__((weak)); /* video_workers.cpp (VG_CORE0) */
#ifdef MERCURYGX2_VG_SOUND_DRAIN
extern void MgxSoundDrain(void); /* scsp.c */
#endif
static unsigned mercury_vg_slot = 2;
#ifdef MERCURYGX2_VG_SPLIT
static MgxVgPacket *mercury_vg_split_pk;
#endif
#ifdef MERCURYGX2_VG_SPLIT
/* 78: part 0 (with the back/line screens and the VDP1 framebuffer copy) on
   slot 2 (core 0), part 1 on slot 3 (core 2); the owner ends the describe
   after joining both (MercuryVgJoin). */
static void MercuryVgJob(void *context)
{
   MgxVgPacket *pk = (MgxVgPacket *)context;
   VgBackLine(); /* first pixels only with the GPU (VgBackLine) */
   VgSnapshotFb(pk);
   VgDescribePart(pk, 0);
}
static void MercuryVgJobB(void *context)
{
   VgDescribePart((MgxVgPacket *)context, 1);
}
#else
static void MercuryVgJob(void *context)
{
   MgxVgPacket *pk = (MgxVgPacket *)context;
   VgBackLine();
   VgSnapshotFb(pk);
   VgDescribeLayers(pk);
}
#endif
static void MercuryVgSnapshot(void)
{
   unsigned k;
#ifdef WORDS_BIGENDIAN
   mercury_vg_snap.ram = (u8 *)mercury_vg_packet->vram;  /* raw copies (big-endian words) */
   mercury_vg_snap.cram = (u8 *)mercury_vg_packet->cram;
#else
   static u8 ram[0x80000], cram[0x1000];
   memcpy(ram, Vdp2Ram, sizeof(ram));
   memcpy(cram, Vdp2ColorRam, sizeof(cram));
   mercury_vg_snap.ram = ram;
   mercury_vg_snap.cram = cram;
#endif
   memcpy(&mercury_vg_snap.regs, Vdp2Regs, sizeof(Vdp2));
   memcpy(mercury_vg_snap.lines, Vdp2Lines, sizeof(Vdp2) * 270);
   for (k = 0; k < 270; ++k) { /* the renderers read the first two words (NBG0/NBG1) */
      mercury_vg_snap.cells[k].data[0] = cell_scroll_data[k].data[0];
      mercury_vg_snap.cells[k].data[1] = cell_scroll_data[k].data[1];
   }
   memcpy(&mercury_vg_snap.vdp1regs, Vdp1Regs, sizeof(Vdp1));
   mercury_vg_snap.internal = Vdp2Internal;
}
/* Owner: the describe job is complete; the VDP2 names resolve to the live
 * state again. Also the deferred back/line screen when no job drew it. */
static void MercuryVgJoin(void)
{
   if (mercury_vg_pending) {
      MGX_PROFILE_BEGIN(MGX_PERF_VG_WAIT);
#ifdef MERCURYGX2_VG_SPLIT
      mgx_async_join_slot(2);
      mgx_async_join_slot(3);
      VgDescribeEnd(mercury_vg_split_pk);
#else
      mgx_async_join_slot(mercury_vg_slot);
#endif
      mercury_vg_snap_on = 0;
      mercury_vg_pending = 0;
      MGX_PROFILE_END(MGX_PERF_VG_WAIT);
   }
   VgBackLine();
}
#endif
/* VBLANK-OUT: the packet of this image. */
static void VgDescribe(void)
{
   MgxVgPacket *pk = mercury_vg_packet ? mercury_vg_packet : mgx_vg_packet_begin();
   mercury_vg_packet = pk;
#ifdef MERCURYGX2_VG_ASYNC
   if (!pk) { VgBackLine(); VgBackWhole(); return; } /* the CPU renderer draws this image */
#else
   if (!pk) return;
#endif
   MGX_PROFILE_BEGIN(MGX_PERF_VG_SNAPSHOT);
   VIDSoftVdp2SetResolution(Vdp2Regs->TVMD);
   VgSnapshotVdp2(pk);
#ifdef MERCURYGX2_ACCELERATED
   mercury_gpu_attempt = 0; mercury_gpu_layers = 0;
#endif
   mercury_vg_erase = 0;
#ifdef MERCURYGX2_VG_ASYNC
#ifdef MERCURYGX2_VDP2_GPU
   if (mgx_async_available_slot(2)) {
#else
   /* Host model check: the CPU renderer runs on the owner right after this,
      so the job may only run inside the join (lazy mode, a frame later). */
   if (mgx_async_available_slot(2) && mgx_async_lazy()) {
#endif
      MercuryVgSnapshot();
      mercury_vg_snap_on = 1;
      mercury_vg_pending = 1;
      ++mercury_vg_async_jobs;
      MGX_PROFILE_END(MGX_PERF_VG_SNAPSHOT);
      /* 76: slot 2 (the sound core) or slot 3 (behind VDP1 on core 2), picked
         from the VDP1 load; only where the job runs changes */
#ifdef MERCURYGX2_VG_SOUND_DRAIN
      MgxSoundDrain(); /* no sound job frozen behind the parts */
#endif
#ifdef MERCURYGX2_VG_SPLIT
      mercury_vg_split_pk = pk;
      VgDescribeBegin(pk);
      /* Part 0 (with the VDP1 framebuffer copy) always on slot 2. 0.4.1
         candidate 84 moved it to core 2 when the VDP1 was light there:
         Fighters Megamix then shook (sprites against the backgrounds, menus,
         energy bars), likely the copy running late behind the VDP1 lane on
         core 2. Back to the fixed split of 0.4.0. */
      mgx_async_submit_slot(2, MercuryVgJob, pk);
      mgx_async_submit_slot(3, MercuryVgJobB, pk); /* runs here if slot 3 is missing */
#else
      mercury_vg_slot = mgx_vg_pick_slot ? mgx_vg_pick_slot() : 2;
      mgx_async_submit_slot(mercury_vg_slot, MercuryVgJob, pk);
#endif
      return;
   }
   ++mercury_vg_async_sync;
   MGX_PROFILE_END(MGX_PERF_VG_SNAPSHOT);
   MGX_PROFILE_BEGIN(MGX_PERF_VG_DESCRIBE);
   VG_T(0, VgBackLine());
#else
   MGX_PROFILE_END(MGX_PERF_VG_SNAPSHOT);
   MGX_PROFILE_BEGIN(MGX_PERF_VG_DESCRIBE);
#endif
   VG_T(1, VgSnapshotFb(pk));
   VgDescribeLayers(pk);
   MGX_PROFILE_END(MGX_PERF_VG_DESCRIBE);
}
/* VBLANK-IN: compositor state, then the backend draws the packet. */
#ifdef MERCURYGX2_VG_CHECK
void mgx_vg_model_submit(MgxVgPacket *packet, const void *cpu_image);
#endif
static void VgFinish(const void *cpu_image)
{
   MgxVgPacket *pk = mercury_vg_packet;
   if (!pk) return;
   MGX_PROFILE_BEGIN(MGX_PERF_VG_FINISH);
   mercury_vg_packet = NULL;
   TitanVgCompose(pk->desc);
   pk->desc_rows[6] = vdp2height < VG_LINES ? vdp2height : VG_LINES;
#ifdef MERCURYGX2_VG_ASYNC
   VG_FLUSH(pk->desc, 8 * VG_HDR_WORDS * 4);
   VG_FLUSH(pk->desc + VG_LINE(VG_COMPOSE, 0), (unsigned)pk->desc_rows[6] * VG_LINE_WORDS * 4);
   pk->cpu_flushed = 1;
#endif
#ifdef MERCURYGX2_VG_CHECK
   { /* the C reference model against this build's CPU renderer, every 3rd image (log) */
      static unsigned n;
      extern unsigned long long mercury_saturn_frames(void);
      extern int mgx_vg_model_samples;
      const unsigned long long f = mercury_saturn_frames();
      if (pk->described == 1 && f >= 1797 && f <= 1801) mgx_vg_model_samples = (int)f;
      if (pk->described == 1 && (++n % 50 == 0 || mgx_vg_model_samples)) mgx_vg_model_submit(pk, dispbuffer);
   }
#endif
   mgx_vg_packet_submit(pk, cpu_image);
   MGX_PROFILE_END(MGX_PERF_VG_FINISH);
}
#endif
void VIDSoftVdp2DrawEnd(void)
{
#ifdef MERCURYGX2_VDP2_ASYNC
   MercuryVdp2Join();
#endif
#ifdef MERCURYGX2_VG_ASYNC
   MercuryVgJoin();
#endif
#ifdef MERCURYGX2_FRAME_SKIP
   /* Emulated state still advances exactly: the VDP1 framebuffers swap. */
   mercury_video_image_drawn=!mercury_video_skip_image;
   if(mercury_video_skip_image) {VIDSoftVdp1SwapFrameBuffer();return;}
#endif
   MGX_PROFILE_BEGIN(MGX_PERF_VDP2);
   if (vidsoft_num_layer_threads > 0)
   {
      while (!vidsoft_thread_context.draw_finished[TITAN_NBG0]){}
      while (!vidsoft_thread_context.draw_finished[TITAN_NBG1]){}
      while (!vidsoft_thread_context.draw_finished[TITAN_NBG2]){}
      while (!vidsoft_thread_context.draw_finished[TITAN_NBG3]){}
      while (!vidsoft_thread_context.draw_finished[TITAN_RBG0]){}
      while (!vidsoft_thread_context.draw_finished[TITAN_SPRITE]){}
   }

   MGX_PROFILE_BEGIN(MGX_PERF_TITAN);
#if defined(MERCURYGX2_VDP2_GPU) && !defined(MERCURYGX2_VG_CHECK)
   /* No describe this image (display off): compose the previous layers, as
      Titan would with its buffers not erased. */
   if (!mercury_vg_packet && (mercury_vg_packet = mgx_vg_packet_begin()) != NULL) {
      mercury_vg_packet->described = mercury_vg_erase ? 2 : 0;
      mercury_vg_erase = 0;
   }
   if (mercury_vg_packet) VgFinish(NULL);
   else
#endif
   TitanRender(dispbuffer);
   MGX_PROFILE_END(MGX_PERF_TITAN);
#if defined(MERCURYGX2_VG) && !defined(MERCURYGX2_VDP2_GPU)
   VgFinish(dispbuffer);
#endif
#ifdef MERCURYGX2_VG_CHECK
   /* AUTOTEST check: the CPU renderer drew this image; the GPU draws it too. */
   if (!mercury_vg_packet && (mercury_vg_packet = mgx_vg_packet_begin()) != NULL) {
      mercury_vg_packet->described = mercury_vg_erase ? 2 : 0;
      mercury_vg_erase = 0;
   }
   VgFinish(NULL);
#endif

   VIDSoftVdp1SwapFrameBuffer();

   if (OSDUseBuffer())
      OSDDisplayMessages(dispbuffer, vdp2width, vdp2height);

#ifdef USE_OPENGL	
   if (VideoUseGL)
   {
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vdp2width, vdp2height, 0, GL_RGBA, GL_UNSIGNED_BYTE, dispbuffer);
      glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

      if (! OSDUseBuffer())
         OSDDisplayMessages(NULL, -1, -1);
   }
#endif

   YuiSwapBuffers();

   MGX_PROFILE_END(MGX_PERF_VDP2);
}

//////////////////////////////////////////////////////////////////////////////

void VidsoftStartLayerThread(int * layer_priority, int * draw_priority_0, int * num_threads_dispatched, int which_layer, void(*layer_func) (Vdp2* lines, Vdp2* regs, u8* ram, u8* color_ram, struct CellScrollData * cell_data))
{
   if (layer_priority[which_layer] > 0 || draw_priority_0[which_layer])
   {
      if (*num_threads_dispatched < vidsoft_num_layer_threads)
      {
         vidsoft_thread_context.need_draw[which_layer] = 1;
         vidsoft_thread_context.draw_finished[which_layer] = 0;
         YabThreadWake(YAB_THREAD_VIDSOFT_LAYER_NBG3 + which_layer);
         *num_threads_dispatched = *num_threads_dispatched + 1;
      }
      else
      {
        (*layer_func) (Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

int IsSpriteWindowEnabled(u16 wtcl)
{
   if (((wtcl& (1 << 13)) == 0) &&
      ((wtcl & (1 << 5)) == 0))
      return 0;

   return 1;
}

int CanUseSpriteThread()
{
   //check if sprite window is enabled
   if ((Vdp2Regs->SPCTL & (1 << 4)) == 0)
      return 1;

   //check if any layers are using it
   if (IsSpriteWindowEnabled(Vdp2Regs->WCTLA) ||
      IsSpriteWindowEnabled(Vdp2Regs->WCTLB) ||
      IsSpriteWindowEnabled(Vdp2Regs->WCTLC) ||
      IsSpriteWindowEnabled(Vdp2Regs->WCTLD))
   {
      //thread cannot be used
      return 0;
   }
   
   return 1;
}

#ifdef MERCURYGX2_SPRITE_DIRECT
/* Sprite plane written straight into the compositor's CPU plane.
 *
 * The ordinary path stores every VDP1 framebuffer pixel in an 8-byte Titan
 * record, and the compositor then scans and repacks the whole plane into the
 * 4-byte tagged format (RGB + priority+1). Here the same per-pixel decisions
 * of VidsoftDrawSprite produce that tagged pixel directly.
 *
 * Only the configuration below is handled; anything else, and any frame in
 * which a single pixel needs what the tagged format cannot carry (shadow,
 * alpha other than opaque), uses the ordinary path for the whole plane.
 * When the CPU resolver needs the sprites after all (composition refused, or
 * the guard's reference image), the Titan records are rebuilt from the plane
 * itself, never by drawing again with registers that may have moved on. */
static int mercury_sprite_direct,mercury_sprite_titan=1;
static u8 *mercury_sprite_plane;static unsigned mercury_sprite_pitch;
static unsigned mercury_sprite_lane_mask[8],mercury_sprite_lane_reject[8];
static u64 mercury_sprite_frames,mercury_sprite_rejects,mercury_sprite_restores;
void mgx_sprite_direct_stats(u64 *frames,u64 *rejects,u64 *restores) {
   *frames=mercury_sprite_frames;*rejects=mercury_sprite_rejects;*restores=mercury_sprite_restores;
}
static int MercurySpriteDirectEligible(void)
{
   int start_line=0,line_increment=0;
   if(!mgx_comp_active())return 0;
   if(!(Vdp1External.disptoggle && (Vdp2Regs->TVMD&0x8000)))return 0; /* plane stays empty */
   if(Vdp2Regs->SPCTL&0x10)return 0;                 /* sprite window */
   if(Vdp1Regs->TVMR&2)return 0;                     /* rotated framebuffer readout */
   if(vdp1pixelsize!=2 || vdp1width==1024 || vdp2_x_hires || vdp2_interlace)return 0; /* 1:1 readout only */
   if(vdp2width>vdp1width || vdp2height>vdp1height || vdp2height>256)return 0;
   if((Vdp2Regs->WCTLC>>8)&0x20)return 0;            /* sprite window used as a window */
   if(Vdp2Regs->CCCTL&0x40)return 0;                 /* sprite color calculation */
   if((Vdp2Regs->LNCLEN>>5)&1)return 0;              /* line color screen insertion */
#ifdef MERCURYGX2_SPRITE_LINE_PRIO
   {  /* 76: one priority table per image here; lines with other ones take the ordinary path */
      int k;
      for(k=0;k<vdp2height && k<270;++k)
         if(Vdp2Lines[k].PRISA!=Vdp2Regs->PRISA || Vdp2Lines[k].PRISB!=Vdp2Regs->PRISB ||
            Vdp2Lines[k].PRISC!=Vdp2Regs->PRISC || Vdp2Lines[k].PRISD!=Vdp2Regs->PRISD)return 0;
   }
#endif
   Vdp2GetInterlaceInfo(&start_line,&line_increment);
   return start_line==0 && line_increment==1;
}
static void MercurySpriteDirectRows(unsigned lane)
{
   unsigned row_begin,row_end,mask=0,reject=0;
   u8 prioritytable[8];
   vdp2draw_struct info={0};
   clipping_struct clip[2];
   u32 linewnd0addr=0,linewnd1addr=0;
   int islinewindow=0;
   const int wctl=Vdp2Regs->WCTLC>>8;
   const int colormode=Vdp2Regs->SPCTL&0x20,type=Vdp2Regs->SPCTL&0xF;
   const u32 coloroffset=(Vdp2Regs->CRAOFB&0x70)<<4;
   int x,y;
   mgx_video_row_range(vdp2height,&row_begin,&row_end);
   prioritytable[0]=Vdp2Regs->PRISA&0x7;prioritytable[1]=(Vdp2Regs->PRISA>>8)&0x7;
   prioritytable[2]=Vdp2Regs->PRISB&0x7;prioritytable[3]=(Vdp2Regs->PRISB>>8)&0x7;
   prioritytable[4]=Vdp2Regs->PRISC&0x7;prioritytable[5]=(Vdp2Regs->PRISC>>8)&0x7;
   prioritytable[6]=Vdp2Regs->PRISD&0x7;prioritytable[7]=(Vdp2Regs->PRISD>>8)&0x7;
   ReadVdp2ColorOffset(Vdp2Regs,&info,0x40,0x40);
   clip[0].xstart=clip[0].ystart=clip[0].xend=clip[0].yend=0;
   clip[1].xstart=clip[1].ystart=clip[1].xend=clip[1].yend=0;
   ReadWindowData(wctl,clip,Vdp2Regs);
   ReadLineWindowData(&islinewindow,wctl,&linewnd0addr,&linewnd1addr,Vdp2Regs);
   info.titan_which_layer=TITAN_SPRITE;
   for(y=0;y<vdp2height;++y) {
      const u16 *source=((const u16 *)vdp1frontframebuffer)+y*vdp1width;
      u8 *dest;
      int edge[6],edges=0,k;
      /* Per-line state advances for every line, in the ordinary path's order. */
      ReadLineWindowClip(islinewindow,clip,&linewnd0addr,&linewnd1addr,Vdp2Ram,Vdp2Regs);
      LoadLineParamsSprite(&info,y,Vdp2Lines);
      if((unsigned)y<row_begin || (unsigned)y>=row_end)continue;
      dest=mercury_sprite_plane+(size_t)y*mercury_sprite_pitch;
      /* TestWindow compares x only with xstart and xend: on one line the
         window result is constant between these edges. */
      edge[edges++]=0;
      for(k=0;k<2;++k) {
         const int e[2]={clip[k].xstart,clip[k].xend+1};int n;
         for(n=0;n<2;++n)if(e[n]>0 && e[n]<vdp2width)edge[edges++]=e[n];
      }
      edge[edges++]=vdp2width;
      for(k=1;k<edges;++k) {int n=k,t;while(n>0 && edge[n]<edge[n-1]) {t=edge[n];edge[n]=edge[n-1];edge[n-1]=t;--n;}}
      for(k=0;k+1<edges;++k) {
         const int first=edge[k],last=edge[k+1];
         if(first>=last)continue;
         if(!TestBothWindow(wctl,clip,first,y)) {memset(dest+first*4,0,(size_t)(last-first)*4);continue;}
         for(x=first;x<last;++x) {
            u16 pixel=source[x];u32 color=0;unsigned priority=0;u8 out[4]={0,0,0,0};
            if(pixel) {
               if((pixel&0x8000) && colormode) {
                  /* 0x8000 is drawn by sprite types 0-7 here (sprite window is off). */
                  if(pixel!=0x8000 || type<8) {
                     priority=prioritytable[0];
                     color=info.PostPixelFetchCalc(&info,COLSAT2YAB16(0x3f,pixel));
                  }
               } else {
                  spritepixelinfo_struct spi;
                  Vdp1GetSpritePixelInfo(type,&pixel,&spi);
                  if(spi.normalshadow || spi.msbshadow) {reject=1;goto done;}
                  priority=prioritytable[spi.priority];
                  color=info.PostPixelFetchCalc(&info,COLSAT2YAB32(0x3f,Vdp2ColorRamGetColor(coloroffset+pixel,Vdp2ColorRam)));
               }
               /* TitanPutPixel drops priority 0; the packer drops a zero color. */
               if(priority && color) {
                  memcpy(out,&color,4);
                  if(out[3]!=63) {reject=1;goto done;}
                  out[3]=(u8)(priority+1);mask|=1u<<priority;
#ifdef MERCURYGX2_SPRITE_DIRECT_MUTANT
                  out[1]^=0x20; /* test-only wrong colour on every sprite pixel: the replay must catch it */
#endif
               }
            }
            memcpy(dest+x*4,out,4);
         }
      }
   }
done:
   mercury_sprite_lane_mask[lane&7]|=mask;mercury_sprite_lane_reject[lane&7]|=reject;
}
static void MercurySpriteTitanRows(void *unused,unsigned lane)
{
   (void)unused;(void)lane;
   VidsoftDrawSprite(Vdp2Regs,sprite_window_mask,vdp1frontframebuffer,Vdp2Ram,MGX_ROWS_VDP1REGS,Vdp2Lines,Vdp2ColorRam);
}
void MercurySpriteRestore(void)
{
   vdp2draw_struct info={0};
   if(mercury_sprite_titan)return;
   info.titan_which_layer=TITAN_SPRITE;
   if(!TitanPutLayerPriorityRGBA(mercury_sprite_plane,mercury_sprite_pitch,vdp2width,vdp2height,&info))
      YuiErrorMsg("Direct sprite plane could not be restored");
   mercury_sprite_titan=1;++mercury_sprite_restores;
}
#ifdef MERCURYGX2_SPRITE_DIRECT_VERIFY
/* Host-only differential check at the moment of the draw: the records rebuilt
 * from the direct plane against the records of the ordinary path. */
extern const void *mgx_test_titan_plane(unsigned layer);
static void MercurySpriteVerify(void)
{
   static u8 rebuilt[704*256*8];
   u8 *titan=(u8 *)mgx_test_titan_plane(TITAN_SPRITE);
   const size_t bytes=(size_t)vdp2width*vdp2height*8;
   MercurySpriteRestore();memcpy(rebuilt,titan,bytes);memset(titan,0,bytes);
   mgx_video_parallel(MercurySpriteTitanRows,NULL);
   if(memcmp(rebuilt,titan,bytes)) {
      size_t at=0;while(rebuilt[at]==titan[at])++at;
      fprintf(stderr,"SPRITE DIRECT VERIFY mismatch x=%u y=%u byte=%u direct=%02x ordinary=%02x\n",
         (unsigned)(at/8%vdp2width),(unsigned)(at/8/vdp2width),(unsigned)(at%8),rebuilt[at],titan[at]);
      abort();
   }
}
#endif
#endif

#ifdef MERCURYGX2_PARALLEL_VIDEO
static void MercuryDrawRows(void *unused,unsigned lane)
{
   (void)unused;(void)lane;
#ifdef MERCURYGX2_SPRITE_DIRECT
   if(mercury_sprite_direct)MercurySpriteDirectRows(lane);
   else
#endif
   if(!(Vdp2Regs->SPCTL & 0x10))
      VidsoftDrawSprite(Vdp2Regs,sprite_window_mask,vdp1frontframebuffer,Vdp2Ram,MGX_ROWS_VDP1REGS,Vdp2Lines,Vdp2ColorRam);
   /* RBG1 and RBG0 keep the serial rotation/coefficients path. */
   if(!(Vdp2Regs->BGON & 0x20))
      Vdp2DrawNBG0(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,MGX_ROWS_CELLS);
   Vdp2DrawNBG1(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,MGX_ROWS_CELLS);
   Vdp2DrawNBG2(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,MGX_ROWS_CELLS);
   if(!bad_cycle_setting[TITAN_NBG3])
      Vdp2DrawNBG3(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,MGX_ROWS_CELLS);
}
/* Serial layers drawn after the row groups: NBG3 with a bad cycle setting
 * (fetch pipeline across lines), NBG0 as RBG1, and RBG0. */
static void MercuryDrawTail(void)
{
   if(bad_cycle_setting[TITAN_NBG3])
      Vdp2DrawNBG3(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,MGX_ROWS_CELLS);
   if(Vdp2Regs->BGON & 0x20)
      Vdp2DrawNBG0(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,MGX_ROWS_CELLS);
   Vdp2DrawRBG0(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,MGX_ROWS_CELLS);
}
#ifdef MERCURYGX2_SPRITE_DIRECT
static void MercurySpriteDirectFinish(void);
#endif
#ifdef MERCURYGX2_VDP2_ASYNC
int mercury_vdp2_parallel = 1; /* frontend switch, set between boots */
#ifdef MERCURYGX2_VIDEO_PIPE
/* DrawStart's back screen, line screen and blending mode, moved after the
   previous image's composition (both halves) in pipelined images. */
static void MercuryDrawBackLine(void) {
   int titanblendmode = TITAN_BLEND_TOP;
   if (Vdp2Regs->CCCTL & 0x100) titanblendmode = TITAN_BLEND_ADD;
   else if (Vdp2Regs->CCCTL & 0x200) titanblendmode = TITAN_BLEND_BOTTOM;
   TitanSetBlendingMode(titanblendmode);
   Vdp2DrawBackScreen();
   Vdp2DrawLineScreen();
}
#endif
static void MercuryVdp2JobA(void *unused) {
   (void)unused;
   mgx_async_set_lane(0);
#ifdef MERCURYGX2_VIDEO_PIPE
   if(mercury_jobs.compose)MercuryComposeHalf();
   /* No row of the new image before both halves composed the old one: row
      drawing may touch rows next to its range, and the back/line screens are
      read by the other half's composition. */
   if(mercury_jobs.compose) {mgx_async_barrier_signal(1);mgx_async_barrier_wait(0);}
   mgx_async_set_lane(-1);
   if(mercury_jobs.backline)MercuryDrawBackLine();
   mgx_async_set_lane(0);
#endif
   if(mercury_jobs.rows) {
      MercuryDrawRows(NULL,0);
      mgx_async_set_lane(-1);MercuryDrawTail();
   }
   mgx_async_set_lane(-1);
}
static void MercuryVdp2JobB(void *unused) {
   (void)unused;
   mgx_async_set_lane(1);
#ifdef MERCURYGX2_VIDEO_PIPE
   if(mercury_jobs.compose)MercuryComposeHalf();
   if(mercury_jobs.compose) {mgx_async_barrier_signal(0);mgx_async_barrier_wait(1);}
#endif
   if(mercury_jobs.rows)MercuryDrawRows(NULL,1);
   mgx_async_set_lane(-1);
}
#ifdef MERCURYGX2_VIDEO_PIPE
/* Pipelined dispatch: a shared work queue instead of fixed halves. Phase 1:
   composition chunks (each composes and erases its rows); both slots then
   pass the two-way barrier (no new row before every old row is composed).
   Phase 2: item 0 is the serial tail, items 1..CHUNKS are row chunks. The
   owner takes phase-2 items left at VBLANK-IN instead of only waiting. */
#define MGX_ROW_CHUNKS 8
static int mercury_q_compose,mercury_q_rows,mercury_q_open,mercury_q_pipe;
static void MercuryChunkRange(int k,unsigned h,unsigned *b,unsigned *e) {
   *b=(h*k/MGX_ROW_CHUNKS)&~1u;
   *e=k+1==MGX_ROW_CHUNKS?h:(h*(k+1)/MGX_ROW_CHUNKS)&~1u;
}
static void MercuryRowsHelp(void) {
   int k;
   if(!mercury_jobs.rows)return;
   while((k=__atomic_fetch_add(&mercury_q_rows,1,__ATOMIC_ACQ_REL))<=MGX_ROW_CHUNKS) {
      if(k==0) {mgx_async_set_rows(0,0,0);MercuryDrawTail();}
      else {
         unsigned b,e;MercuryChunkRange(k-1,vdp2height,&b,&e);
         mgx_async_set_rows(1,b,e);MercuryDrawRows(NULL,0);mgx_async_set_rows(0,0,0);
      }
   }
}
static void MercuryVdp2JobPipe(void *arg) {
   const int self=(int)(intptr_t)arg; /* 0: slot 1, 1: slot 2 */
   int k;
   if(mercury_jobs.compose) {
      const unsigned h=(unsigned)MercuryComposeHeight();
      while((k=__atomic_fetch_add(&mercury_q_compose,1,__ATOMIC_ACQ_REL))<MGX_ROW_CHUNKS) {
         unsigned b,e;MercuryChunkRange(k,h,&b,&e);
         mgx_async_set_rows(1,b,e);MercuryComposeHalf();mgx_async_set_rows(0,0,0);
      }
      if(self==0) {mgx_async_barrier_signal(1);mgx_async_barrier_wait(0);}
      else {mgx_async_barrier_signal(0);mgx_async_barrier_wait(1);}
   }
   if(self==0 && mercury_jobs.backline)MercuryDrawBackLine();
   __atomic_store_n(&mercury_q_open,1,__ATOMIC_RELEASE);
   MercuryRowsHelp();
}
#endif
/* Owner: send the two jobs (rows of this image, and in pipelined builds the
   pending composition of the previous one). */
static void MercuryVdp2Dispatch(int rows) {
   if(rows) {MercuryVdp2Snapshot();mercury_vdp2_snap_on=1;}
   mercury_jobs.rows=rows;mercury_jobs.compose=0;mercury_jobs.backline=0;
#ifdef MERCURYGX2_VIDEO_PIPE
   mercury_jobs.compose=MercuryComposePending() && !MercuryComposeDispatched();
   mercury_jobs.backline=rows && mercury_backline_pending;mercury_backline_pending=0;
   MercuryComposeMarkDispatched();
   mgx_async_barrier_reset();
#endif
#ifdef MERCURYGX2_VIDEO_PIPE
   {  /* Balance the two slots: slot 2 shares its core with the VDP1 worker and
         slot 1 also runs the serial tail. Moves the split toward the slot that
         finished its last job first; the output does not depend on it. */
      static unsigned split=128;
      const unsigned a=mgx_async_last_us(1),b=mgx_async_last_us(2);
      if(a && b) {
         if(a>b+b/8 && split>32)split-=4;
         else if(b>a+a/8 && split<224)split+=4;
      }
      mgx_async_set_split(split);
   }
#endif
   mercury_vdp2_pending=1;
#ifdef MERCURYGX2_VIDEO_PIPE
   mercury_q_pipe=mercury_jobs.compose || mercury_jobs.backline || !rows;
   if(mercury_q_pipe) {
      mercury_q_compose=mercury_q_rows=mercury_q_open=0;
      mgx_async_submit_slot(1,MercuryVdp2JobPipe,(void *)(intptr_t)0);
      mgx_async_submit_slot(2,MercuryVdp2JobPipe,(void *)(intptr_t)1);
      return;
   }
#endif
   mgx_async_submit_slot(1,MercuryVdp2JobA,NULL);
   mgx_async_submit_slot(2,MercuryVdp2JobB,NULL);
}
/* Owner: wait for the row work and finish what the serial renderer does right
 * after it (sprite plane completion), still on the snapshot; then the VDP2
 * names resolve to the live state again. */
static void MercuryVdp2Join(void) {
   if (!mercury_vdp2_pending) return;
   MGX_PROFILE_BEGIN(MGX_PERF_VDP2);
#ifdef MERCURYGX2_VIDEO_PIPE
   /* Help with what is left instead of only waiting (lazy jobs have not run). */
   if(mercury_q_pipe && !mgx_async_lazy() && __atomic_load_n(&mercury_q_open,__ATOMIC_ACQUIRE))MercuryRowsHelp();
#endif
   MercuryVdp2WaitRows();
#ifdef MERCURYGX2_SPRITE_DIRECT
   MercurySpriteDirectFinish();
#endif
   mercury_vdp2_snap_on = 0;
   mercury_vdp2_pending = 0;
#ifdef MERCURYGX2_VIDEO_PIPE
   MercuryComposeFinish();
#endif
   MGX_PROFILE_END(MGX_PERF_VDP2);
}
#endif
#endif

#ifdef MERCURYGX2_GPU_COMPOSITOR
/* Restore the CAPTURED plane and metadata, never redraw with registers which
   may have changed after the draw phase. GPU failure is a visible core error. */
void MercuryRestoreDeferred(unsigned mask)
{
   unsigned layer,stride;
#ifdef MERCURYGX2_SPRITE_DIRECT
   MercurySpriteRestore(); /* the CPU resolver is about to run */
#endif
   for(layer=0;layer<5;++layer)if(mask&(1u<<layer)) {
      const u8 *pixels=mgx_comp_read_layer(layer,&stride);
      if(!pixels || !
#ifdef MERCURYGX2_VDP2_PRIORITY
         (mgx_comp_layer_tagged(layer)?TitanPutLayerPriorityRGBA(pixels,stride,vdp2width,vdp2height,&mercury_deferred_info[layer]):
#endif
         TitanPutLayerRGBA(pixels,stride,vdp2width,vdp2height,&mercury_deferred_info[layer])
#ifdef MERCURYGX2_VDP2_PRIORITY
         )
#endif
         )
         YuiErrorMsg("GPU deferred layer could not be restored");
   }
   mercury_gpu_layers &= ~mask;
}
#endif

#ifdef MERCURYGX2_SPRITE_DIRECT
static void MercurySpriteDirectFinish(void)
{
   if(mercury_sprite_direct) {
      unsigned lane,mask=0,reject=0;
      for(lane=0;lane<8;++lane) {mask|=mercury_sprite_lane_mask[lane];reject|=mercury_sprite_lane_reject[lane];}
      if(reject) {
         /* One pixel the tagged plane cannot carry: the whole plane takes the
            ordinary path now, with the registers of this same moment. */
         mercury_sprite_direct=0;mercury_sprite_titan=1;mgx_comp_sprite_end(0,0);++mercury_sprite_rejects;
         mgx_video_parallel(MercurySpriteTitanRows,NULL);
      } else {
         mgx_comp_sprite_end(mask,1);++mercury_sprite_frames;
#ifdef MERCURYGX2_SPRITE_DIRECT_VERIFY
         MercurySpriteVerify();
#endif
      }
   }
}
#endif
void VIDSoftVdp2DrawScreens(void)
{
#ifdef MERCURYGX2_FRAME_SKIP
   if(mercury_video_skip_image) {
#ifdef MERCURYGX2_VIDEO_PIPE
      if(MercuryComposePending() && MercuryComposeTvmd()!=Vdp2Regs->TVMD)MercuryComposeFlush();
#endif
      VIDSoftVdp2SetResolution(Vdp2Regs->TVMD);
#if defined(MERCURYGX2_GPU_COMPOSITOR) && defined(MERCURYGX2_RENDERER26)
      mgx_comp_frame_skip(vdp2width,vdp2height);
#endif
#ifdef MERCURYGX2_VIDEO_PIPE
      /* The previous image is still composed, by the workers, without rows. */
      if(MercuryComposePending() && !MercuryComposeDispatched())MercuryVdp2Dispatch(0);
#endif
      return;
   }
#endif
#ifdef MERCURYGX2_VG
   VgDescribe();
#if defined(MERCURYGX2_VDP2_GPU) && !defined(MERCURYGX2_VG_CHECK)
   if (mercury_vg_packet) return;
#endif
#endif
   MGX_PROFILE_BEGIN(MGX_PERF_VDP2);
   int draw_priority_0[6] = { 0 };
   int layer_priority[6] = { 0 };
   int num_threads_dispatched = 0;
#ifdef MERCURYGX2_VIDEO_PIPE
   if(mercury_pipe_image) {
      /* Pipelined image: no GPU plan, no sprite plane; the workers compose the
         previous image, erase, draw this image's back/line screen and rows. */
      VIDSoftVdp2SetResolution(Vdp2Regs->TVMD);
      if(!MercuryComposePending())TitanErase();
      if(Vdp2Regs->SPCTL & 0x10)
         VidsoftDrawSprite(Vdp2Regs,sprite_window_mask,vdp1frontframebuffer,Vdp2Ram,Vdp1Regs,Vdp2Lines,Vdp2ColorRam);
#ifdef MERCURYGX2_GPU_COMPOSITOR
      mgx_comp_frame_begin(vdp2width,vdp2height,0);
#endif
#ifdef MERCURYGX2_SPRITE_DIRECT
      mercury_sprite_direct=0;mercury_sprite_titan=1;
#endif
      mercury_gpu_layers=0;
      MercuryVdp2Dispatch(1);
      MGX_PROFILE_END(MGX_PERF_VDP2);
      return;
   }
#endif
#ifdef MERCURYGX2_PARALLEL_VIDEO
   VIDSoftVdp2SetResolution(Vdp2Regs->TVMD);
   TitanErase();
   /* Sprite windows use framebuffer coordinates (including rotation/readout),
    * so produce the whole mask before any background worker reads it. */
   if(Vdp2Regs->SPCTL & 0x10)
      VidsoftDrawSprite(Vdp2Regs,sprite_window_mask,vdp1frontframebuffer,Vdp2Ram,Vdp1Regs,Vdp2Lines,Vdp2ColorRam);
#if defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_VDP2_GPU) /* VDP2_GPU: pure CPU path when the CPU draws (VG_CHECK reference, GPU self-test failed) */
#ifdef MERCURYGX2_GPU_COMPOSITOR
   MGX_VIDEO_START(frame_begin_start);
   mgx_comp_frame_begin(vdp2width,vdp2height,
#ifdef MERCURYGX2_VDP2_PRIORITY
      MercuryComposeEligible()?(1|((Vdp2Regs->SFPRMD&0x3ff)?6:0)):0
#else
      MercuryComposeEligible()
#endif
   );
   MGX_VIDEO_END(MGX_VIDEO_FRAME_BEGIN,frame_begin_start);
#endif
   MGX_VIDEO_START(plan_start);
#ifdef MERCURYGX2_GRAPHICS36
   MercuryMemoryPass(1);
#endif
   MercuryGpuVdp1Flush();mercury_gpu_layers=0;mercury_gpu_attempt=1;
   if(!(Vdp2Regs->BGON&0x20))Vdp2DrawNBG0(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,cell_scroll_data);
   Vdp2DrawNBG1(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,cell_scroll_data);
   Vdp2DrawNBG2(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,cell_scroll_data);
   Vdp2DrawNBG3(Vdp2Lines,Vdp2Regs,Vdp2Ram,Vdp2ColorRam,cell_scroll_data);
   mercury_gpu_attempt=0;
#ifdef MERCURYGX2_GRAPHICS36
   MercuryMemoryPass(0);
#endif
   MGX_VIDEO_END(MGX_VIDEO_PLAN,plan_start);
#endif
   MGX_VIDEO_START(rows_start);
#ifdef MERCURYGX2_SPRITE_DIRECT
   mercury_sprite_direct=0;mercury_sprite_titan=1;
   if(MercurySpriteDirectEligible() && (mercury_sprite_plane=mgx_comp_sprite_begin(&mercury_sprite_pitch))!=NULL) {
      mercury_sprite_direct=1;mercury_sprite_titan=0;
      memset(mercury_sprite_lane_mask,0,sizeof(mercury_sprite_lane_mask));
      memset(mercury_sprite_lane_reject,0,sizeof(mercury_sprite_lane_reject));
   }
#endif
#ifdef MERCURYGX2_VDP2_ASYNC
   if(mercury_vdp2_parallel && mgx_async_available_slot(1) && mgx_async_available_slot(2)) {
      MercuryVdp2Dispatch(1);
      MGX_VIDEO_END(MGX_VIDEO_ROWS,rows_start);
      MGX_PROFILE_END(MGX_PERF_VDP2);
      return;
   }
#endif
   mgx_video_parallel(MercuryDrawRows,NULL);
#ifdef MERCURYGX2_SPRITE_DIRECT
   MercurySpriteDirectFinish();
#endif
   MercuryDrawTail();
   MGX_VIDEO_END(MGX_VIDEO_ROWS,rows_start);
   MGX_PROFILE_END(MGX_PERF_VDP2);
   return;
#endif

   VIDSoftVdp2SetResolution(Vdp2Regs->TVMD);
   layer_priority[TITAN_NBG0] = Vdp2Regs->PRINA & 0x7;
   layer_priority[TITAN_NBG1] = ((Vdp2Regs->PRINA >> 8) & 0x7);
   layer_priority[TITAN_NBG2] = (Vdp2Regs->PRINB & 0x7);
   layer_priority[TITAN_NBG3] = ((Vdp2Regs->PRINB >> 8) & 0x7);
   layer_priority[TITAN_RBG0] = (Vdp2Regs->PRIR & 0x7);

   TitanErase();

   if (Vdp2Regs->SFPRMD & 0x3FF)
   {
      draw_priority_0[TITAN_NBG0] = (Vdp2Regs->SFPRMD >> 0) & 0x3;
      draw_priority_0[TITAN_NBG1] = (Vdp2Regs->SFPRMD >> 2) & 0x3;
      draw_priority_0[TITAN_NBG2] = (Vdp2Regs->SFPRMD >> 4) & 0x3;
      draw_priority_0[TITAN_NBG3] = (Vdp2Regs->SFPRMD >> 6) & 0x3;
      draw_priority_0[TITAN_RBG0] = (Vdp2Regs->SFPRMD >> 8) & 0x3;
   }

   if (vidsoft_num_layer_threads > 0)
   {
      memcpy(vidsoft_thread_context.lines, Vdp2Lines, sizeof(Vdp2) * 270);
      memcpy(&vidsoft_thread_context.regs, Vdp2Regs, sizeof(Vdp2));
      memcpy(vidsoft_thread_context.ram, Vdp2Ram, 0x80000);
      memcpy(vidsoft_thread_context.color_ram, Vdp2ColorRam, 0x1000);
      memcpy(vidsoft_thread_context.cell_scroll_data, cell_scroll_data, sizeof(struct CellScrollData) * 270);
   }

   //draw vdp2 sprite layer on a thread if sprite window is not enabled
   if (CanUseSpriteThread() && vidsoft_num_layer_threads > 0)
   {
      vidsoft_thread_context.need_draw[TITAN_SPRITE] = 1;
      vidsoft_thread_context.draw_finished[TITAN_SPRITE] = 0;
      YabThreadWake(YAB_THREAD_VIDSOFT_LAYER_SPRITE);
      num_threads_dispatched++;
   }
   else
   {
      VidsoftDrawSprite(Vdp2Regs, sprite_window_mask, vdp1frontframebuffer, Vdp2Ram, Vdp1Regs, Vdp2Lines, Vdp2ColorRam);
   }

   if (vidsoft_num_layer_threads > 0)
   {
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_NBG0, Vdp2DrawNBG0);
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_RBG0, Vdp2DrawRBG0);
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_NBG1, Vdp2DrawNBG1);
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_NBG2, Vdp2DrawNBG2);
      VidsoftStartLayerThread(layer_priority, draw_priority_0, &num_threads_dispatched, TITAN_NBG3, Vdp2DrawNBG3);
   }
   else
   {
      Vdp2DrawNBG0(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      Vdp2DrawNBG1(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      Vdp2DrawNBG2(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      Vdp2DrawNBG3(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
      Vdp2DrawRBG0(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
   }

   MGX_PROFILE_END(MGX_PERF_VDP2);
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp2DrawScreen(int screen)
{
   VIDSoftVdp2SetResolution(Vdp2Regs->TVMD);

   switch(screen)
   {
      case 0:
         Vdp2DrawNBG0(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
         break;
      case 1:
         Vdp2DrawNBG1(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
         break;
      case 2:
         Vdp2DrawNBG2(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
         break;
      case 3:
         Vdp2DrawNBG3(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
         break;
      case 4:
         Vdp2DrawRBG0(Vdp2Lines, Vdp2Regs, Vdp2Ram, Vdp2ColorRam, cell_scroll_data);
         break;
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp2SetResolution(u16 TVMD)
{
   // This needs some work

   // Horizontal Resolution
   switch (TVMD & 0x7)
   {
      case 0:
         rbg0width = vdp2width = 320;
         break;
      case 1:
         rbg0width = vdp2width = 352;
         break;
      case 2:
         vdp2width = 640;
         rbg0width = 320;
         break;
      case 3:
         vdp2width = 704;
         rbg0width = 352;
         break;
      case 4:
         rbg0width = vdp2width = 320;
         break;
      case 5:
         rbg0width = vdp2width = 352;
         break;
      case 6:
         vdp2width = 640;
         rbg0width = 320;
         break;
      case 7:
         vdp2width = 704;
         rbg0width = 352;
         break;
   }

   if ((vdp2width == 704) || (vdp2width == 640))
      vdp2_x_hires = 1;
   else
      vdp2_x_hires = 0;

   // Vertical Resolution
   switch ((TVMD >> 4) & 0x3)
   {
      case 0:
         rbg0height = vdp2height = 224;
         break;
      case 1:
         rbg0height = vdp2height = 240;
         break;
      case 2:
         rbg0height = vdp2height = 256;
         break;
      default: break;
   }

   // Check for interlace
   switch ((TVMD >> 6) & 0x3)
   {
      case 3: // Double-density Interlace
         vdp2height *= 2;
         vdp2_interlace=1;
         break;
      case 2: // Single-density Interlace
      case 0: // Non-interlace
      default: 
         vdp2_interlace = 0;
         break;
   }

   TitanSetResolution(vdp2width, vdp2height);
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_VDP1_DRAW_ON_SWAP
int mercury_vdp1_swapped = 1; /* a frame change happened since the last automatic draw (vdp2.c) */
#endif
void VIDSoftVdp1SwapFrameBuffer(void)
{
#ifdef MERCURYGX2_ACCELERATED
   MercuryGpuVdp1Flush();
#endif
#if defined(MERCURYGX2_VDP1_ASYNC) && !defined(MERCURYGX2_VDP1_SWAP_JOIN)
   MercuryVdp1Join();
#endif

   if (((Vdp1Regs->FBCR & 2) == 0) || Vdp1External.manualchange)
   {
		u8 *temp;
#if defined(MERCURYGX2_VDP1_ASYNC) && defined(MERCURYGX2_VDP1_SWAP_JOIN)
      /* 81: the draw in flight ends before the buffers change, and only
       * then. A VBLANK without a frame change (manual change not requested:
       * games that draw every other frame, NiGHTS into Dreams) leaves it
       * running on the back buffer, which nothing reads before the change
       * (CPU framebuffer accesses and the next draw join it themselves).
       * Before, every VBLANK waited for it: such a draw had one frame, not
       * two. */
      MercuryVdp1Join();
#endif
      if (vidsoft_vdp1_thread_enabled)
      {
         VidsoftWaitForVdp1Thread();
      }
#ifdef MERCURYGX2_VG_ASYNC
      /* 0.4.1: the VDP2 describe job reads the front buffer (sprite layer
         and its copy for the GPU): it ends before the buffers change. A job
         that ran after the change described the next frame's sprites over
         this frame's backgrounds (candidate 84, Fighters Megamix shaking,
         with that job behind the VDP1 on core 2). Waits only when late. */
      MercuryVgJoin();
#endif

      temp = vdp1frontframebuffer;
      vdp1frontframebuffer = vdp1backframebuffer;
      vdp1backframebuffer = temp;
      Vdp1External.manualchange = 0;
#ifdef MERCURYGX2_VDP1_DRAW_ON_SWAP
      mercury_vdp1_swapped = 1;
#endif
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftVdp1EraseFrameBuffer(Vdp1* regs, u8 * back_framebuffer)
{
#ifdef MERCURYGX2_ACCELERATED
   MercuryGpuVdp1Flush();
#endif

#ifdef MERCURYGX2_VDP1_ASYNC
   if (((regs->FBCR & 2) == 0) || Vdp1External.manualerase)
   {
      MercuryVdp1EraseBody(regs, back_framebuffer);
      Vdp1External.manualerase = 0;
   }
}
static void MercuryVdp1EraseBody(Vdp1 *regs,u8 *back_framebuffer)
{
   int i,i2;
   int w,h;
   {
#else
   int i,i2;
   int w,h;

   if (((regs->FBCR & 2) == 0) || Vdp1External.manualerase)
   {
#endif
      h = MGX_ERASE_H(regs);
      if (h > vdp1height) h = vdp1height;
      w = MGX_ERASE_W16(regs);
      if (w > vdp1width) w = vdp1width;

      if (vdp1pixelsize == 2)
      {
         for (i2 = (regs->EWLR & 0x1FF); i2 < h; i2++)
         {
            for (i = MGX_ERASE_X16(regs); i < w; i++)
               ((u16 *)back_framebuffer)[(i2 * vdp1width) + i] = regs->EWDR;
         }
      }
      else
      {
         w = MGX_ERASE_W8(regs);

         for (i2 = (regs->EWLR & 0x1FF); i2 < h; i2++)
         {
            for (i = MGX_ERASE_X8(regs); i < w; i++)
            {
               int pos = (i2 * vdp1width) + i;

               if (pos < 0x3FFFF)
                  back_framebuffer[pos] = regs->EWDR & 0xFF;
            }
         }
      }
#ifndef MERCURYGX2_VDP1_ASYNC
      Vdp1External.manualerase = 0;
#endif
   }
}

//////////////////////////////////////////////////////////////////////////////

void VIDSoftGetGlSize(int *width, int *height)
{
#ifdef USE_OPENGL
   int usegl = 0;

   if (VideoUseGL)
      usegl = 1;

   if (usegl)
   {
      *width = outputwidth;
      *height = outputheight;
   }
   else
#endif
   {
      *width = vdp2width;
      *height = vdp2height;
   }
}

void VIDSoftGetNativeResolution(int *width, int *height, int* interlace)
{
   *width = vdp2width;
   *height = vdp2height;
   *interlace = vdp2_interlace;
}

void VIDSoftVdp2DispOff()
{
#ifdef MERCURYGX2_VDP2_ASYNC
   MercuryVdp2Join();
#endif
#ifdef MERCURYGX2_VG_ASYNC
   MercuryVgJoin();
#endif
#ifdef MERCURYGX2_VIDEO_PIPE
   MercuryComposeFlush();
   if(mercury_backline_pending) {mercury_backline_pending=0;MercuryDrawBackLine();}
   mercury_compose_enabled=mercury_pipe_image=0;
#endif
#ifdef MERCURYGX2_FRAME_SKIP
   if(mercury_video_skip_image)return;
#endif
   TitanErase();
#ifdef MERCURYGX2_VDP2_GPU
   mercury_vg_erase = 1; /* the GPU layer buffers are cleared with the next image */
#endif
#if defined(MERCURYGX2_FRAME_SKIP) && defined(MERCURYGX2_GPU_COMPOSITOR)
   /* DrawScreens does not run while the display is off, so no layer is
    * prepared for this image. Without a frame begin the compositor would
    * compose the planes of the last displayed image again (a frozen picture
    * instead of the back screen). Ineligible begin: CPU resolver, no planes. */
   mgx_comp_frame_begin(vdp2width,vdp2height,0);
#endif
}
