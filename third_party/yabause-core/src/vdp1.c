/*  Copyright 2003-2005 Guillaume Duhamel
    Copyright 2004 Lawrence Sebald
    Copyright 2004-2006 Theo Berkau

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

/*! \file vdp1.c
    \brief VDP1 emulation functions.
*/


#include "core/integration/perf.h"
#include <stdlib.h>
#include "vdp1.h"
#include "debug.h"
#include "scu.h"
#include "vdp2.h"
#include "vidsoft.h"
#include "threads.h"
#include "sh2core.h"

u8 * Vdp1Ram;
u8 * Vdp1FrameBuffer;

VideoInterface_struct *VIDCore=NULL;
extern VideoInterface_struct *VIDCoreList[];
int VideoUseGL = 1;

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL Vdp1RamReadByte(u32 addr) {
   addr &= 0x7FFFF;
   return T1ReadByte(Vdp1Ram, addr);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL Vdp1RamReadWord(u32 addr) {
   addr &= 0x7FFFF;
   return T1ReadWord(Vdp1Ram, addr);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL Vdp1RamReadLong(u32 addr) {
   addr &= 0x7FFFF;
   return T1ReadLong(Vdp1Ram, addr);
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_PROBE_PC_TRACE
extern void mgx_probe_vdp1_write(u32 addr, unsigned size); /* probe builds: VDP1 RAM writes after a draw start */
#define MGX_PROBE_V1W(a, n) mgx_probe_vdp1_write((a), (n))
#else
#define MGX_PROBE_V1W(a, n) ((void)0)
#endif
#ifdef MERCURYGX2_VDP1_ASYNC
/* 1 KiB pages of VDP1 RAM written since the last draw snapshot. These three
 * handlers are the only writers (OPTIMIZED_DMA is excluded by VRAM_TRACK). */
u32 mercury_vdp1_dirty[16];
#define MGX_VDP1_DIRTY(a) (mercury_vdp1_dirty[(a)>>15] |= 1u<<(((a)>>10)&31))
#else
#define MGX_VDP1_DIRTY(a) ((void)0)
#endif
#ifdef MERCURYGX2_VDP1_LATE_READ
/* 98: a draw start waits (see MercuryVdp1LateStart); writes in that time
 * reach the list unless the VDP1 had already read the bytes. */
int mgx_vdp1_late_pending;
static void MercuryVdp1LateWrite(u32 addr, unsigned n);
void MercuryVdp1LateRun(void);
#define MGX_V1LATE_WRITE(a, n) do { if (mgx_vdp1_late_pending) MercuryVdp1LateWrite((a), (n)); } while (0)
/* what can see the draw's result or change how it draws: draw it first */
#define MGX_V1LATE_FORCE() do { if (mgx_vdp1_late_pending) MercuryVdp1LateRun(); } while (0)
#else
#define MGX_V1LATE_WRITE(a, n) ((void)0)
#define MGX_V1LATE_FORCE() ((void)0)
#endif
#ifdef MERCURYGX2_VDP2_REGLOG
/* test-only (MGX_VDP2_REGLOG=a:b): VDP1 RAM writes per line in 2 KiB pages,
   the command 0 words exactly, draw start/finish lines */
#include "yabause.h"
extern unsigned long long mercury_saturn_frames(void);
static long mgx_v1v_a = -2, mgx_v1v_b = -1;
static int MgxV1vOn(void) {
   if (mgx_v1v_a == -2) { const char *e = getenv("MGX_VDP2_REGLOG"); mgx_v1v_a = -1; if (e) sscanf(e, "%ld:%ld", &mgx_v1v_a, &mgx_v1v_b); }
   { const long f = (long)mercury_saturn_frames(); return f >= mgx_v1v_a && f <= mgx_v1v_b; }
}
static void MgxVdp1VramLog(u32 addr, unsigned n, u32 val) {
   static long lf = -1; static int ll = -1; static unsigned cnt[256];
   const long f = (long)mercury_saturn_frames(); const int l = (int)yabsys.LineCount;
   if (f != lf || l != ll) {
      if (lf >= 0) { int any = 0; for (int k = 0; k < 256; ++k) if (cnt[k]) { if (!any) fprintf(stderr, "V1V f=%ld line=%d", lf, ll); any = 1; fprintf(stderr, " %05x:%u", k << 11, cnt[k]); cnt[k] = 0; } if (any) fputc('\n', stderr); }
      lf = MgxV1vOn() ? f : -1; ll = l;
   }
   if (lf >= 0) { ++cnt[(addr >> 11) & 0xFF]; if (addr < 0x20) fprintf(stderr, "V1C f=%ld line=%d a=%02x/%u v=%08x\n", f, l, (unsigned)addr, n, (unsigned)val); }
}
#define MGX_V1V_LOG(a, n, v) MgxVdp1VramLog((a), (n), (v))
#else
#define MGX_V1V_LOG(a, n, v) ((void)0)
#endif
void FASTCALL Vdp1RamWriteByte(u32 addr, u8 val) {
   addr &= 0x7FFFF;
   MGX_V1LATE_WRITE(addr, 1);
   MGX_VDP1_DIRTY(addr);
   MGX_PROBE_V1W(addr, 1);
   MGX_V1V_LOG(addr, 1, val);
   T1WriteByte(Vdp1Ram, addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Vdp1RamWriteWord(u32 addr, u16 val) {
   addr &= 0x7FFFF;
   MGX_V1LATE_WRITE(addr, 2);
   MGX_VDP1_DIRTY(addr);
   MGX_PROBE_V1W(addr, 2);
   MGX_V1V_LOG(addr, 2, val);
   T1WriteWord(Vdp1Ram, addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Vdp1RamWriteLong(u32 addr, u32 val) {
   addr &= 0x7FFFF;
   MGX_V1LATE_WRITE(addr, 4);
   MGX_VDP1_DIRTY(addr);
   MGX_PROBE_V1W(addr, 4);
   MGX_V1V_LOG(addr, 4, val);
   T1WriteLong(Vdp1Ram, addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL Vdp1FrameBufferReadByte(u32 addr) {
   addr &= 0x3FFFF;
   MGX_V1LATE_FORCE();
   if (VIDCore->Vdp1ReadFrameBuffer){
     u8 val;
     VIDCore->Vdp1ReadFrameBuffer(0, addr, &val);
     return val;
   }
   return T1ReadByte(Vdp1FrameBuffer, addr);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL Vdp1FrameBufferReadWord(u32 addr) {
   addr &= 0x3FFFF;
   MGX_V1LATE_FORCE();
   if (VIDCore->Vdp1ReadFrameBuffer){
     u16 val;
     VIDCore->Vdp1ReadFrameBuffer(1, addr, &val);
     return val;
   }
   return T1ReadWord(Vdp1FrameBuffer, addr);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL Vdp1FrameBufferReadLong(u32 addr) {
   addr &= 0x3FFFF;
   MGX_V1LATE_FORCE();
   if (VIDCore->Vdp1ReadFrameBuffer){
     u32 val;
     VIDCore->Vdp1ReadFrameBuffer(2, addr, &val);
     return val;
   }
   return T1ReadLong(Vdp1FrameBuffer, addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Vdp1FrameBufferWriteByte(u32 addr, u8 val) {
   addr &= 0x3FFFF;
   MGX_V1LATE_FORCE();

   if (VIDCore->Vdp1WriteFrameBuffer)
   {
      VIDCore->Vdp1WriteFrameBuffer(0, addr, val);
      return;
   }

   T1WriteByte(Vdp1FrameBuffer, addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Vdp1FrameBufferWriteWord(u32 addr, u16 val) {
   addr &= 0x3FFFF;
   MGX_V1LATE_FORCE();

   if (VIDCore->Vdp1WriteFrameBuffer)
   {
      VIDCore->Vdp1WriteFrameBuffer(1, addr, val);
      return;
   }

   T1WriteWord(Vdp1FrameBuffer, addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Vdp1FrameBufferWriteLong(u32 addr, u32 val) {
   addr &= 0x3FFFF;
   MGX_V1LATE_FORCE();

   if (VIDCore->Vdp1WriteFrameBuffer)
   {
      VIDCore->Vdp1WriteFrameBuffer(2, addr, val);
      return;
   }

   T1WriteLong(Vdp1FrameBuffer, addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL Sh2Vdp1RamReadByte(SH2_struct *sh, u32 addr) {
   return Vdp1RamReadByte(addr);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL Sh2Vdp1RamReadWord(SH2_struct *sh, u32 addr) {
   return Vdp1RamReadWord(addr);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL Sh2Vdp1RamReadLong(SH2_struct *sh, u32 addr) {
   return Vdp1RamReadLong(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1RamWriteByte(SH2_struct *sh, u32 addr, u8 val) {
   Vdp1RamWriteByte(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1RamWriteWord(SH2_struct *sh, u32 addr, u16 val) {
   Vdp1RamWriteWord(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1RamWriteLong(SH2_struct *sh, u32 addr, u32 val) {
   Vdp1RamWriteLong(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL Sh2Vdp1FrameBufferReadByte(SH2_struct *sh, u32 addr) {
   return Vdp1FrameBufferReadByte(addr);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL Sh2Vdp1FrameBufferReadWord(SH2_struct *sh, u32 addr) {
   return Vdp1FrameBufferReadWord(addr);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL Sh2Vdp1FrameBufferReadLong(SH2_struct *sh, u32 addr) {
   return Vdp1FrameBufferReadLong(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1FrameBufferWriteByte(SH2_struct *sh, u32 addr, u8 val) {
   Vdp1FrameBufferWriteByte(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1FrameBufferWriteWord(SH2_struct *sh, u32 addr, u16 val) {
   Vdp1FrameBufferWriteWord(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1FrameBufferWriteLong(SH2_struct *sh, u32 addr, u32 val) {
   Vdp1FrameBufferWriteLong(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

Vdp1 * Vdp1Regs;
Vdp1External_struct Vdp1External;

//////////////////////////////////////////////////////////////////////////////

int Vdp1Init(void) {
   if ((Vdp1Regs = (Vdp1 *) malloc(sizeof(Vdp1))) == NULL)
      return -1;

   if ((Vdp1Ram = T1MemoryInit(0x80000)) == NULL)
      return -1;

   // Allocate enough memory for two frames
   if ((Vdp1FrameBuffer = T1MemoryInit(0x80000)) == NULL)
      return -1;

   Vdp1External.disptoggle = 1;

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void Vdp1DeInit(void) {
   if (Vdp1Regs)
      free(Vdp1Regs);
   Vdp1Regs = NULL;

   if (Vdp1Ram)
      T1MemoryDeInit(Vdp1Ram);
   Vdp1Ram = NULL;

   if (Vdp1FrameBuffer)
      T1MemoryDeInit(Vdp1FrameBuffer);
   Vdp1FrameBuffer = NULL;
}

//////////////////////////////////////////////////////////////////////////////

int VideoInit(int coreid) {
   return VideoChangeCore(coreid);
}

//////////////////////////////////////////////////////////////////////////////

int VideoChangeCore(int coreid)
{
   int i;

   // Make sure the old core is freed
   VideoDeInit();

   // So which core do we want?
   if (coreid == VIDCORE_DEFAULT)
      coreid = 0; // Assume we want the first one

   // Go through core list and find the id
   for (i = 0; VIDCoreList[i] != NULL; i++)
   {
      if (VIDCoreList[i]->id == coreid)
      {
         // Set to current core
         VIDCore = VIDCoreList[i];
         break;
      }
   }

   if (VIDCore == NULL)
      return -1;

   if (VIDCore->Init() != 0)
      return -1;

   // Reset resolution/priority variables
   if (Vdp2Regs)
   {
      VIDCore->Vdp1Reset();
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void VideoDeInit(void) {
   if (VIDCore)
      VIDCore->DeInit();
   VIDCore = NULL;
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_VDP1_LATE_READ
static void MercuryVdp1LateDrop(void);
#endif
void Vdp1Reset(void) {
#ifdef MERCURYGX2_VDP1_LATE_READ
   MercuryVdp1LateDrop();
#endif
   Vdp1Regs->PTMR = 0;
   Vdp1Regs->MODR = 0x1000; // VDP1 Version 1
   VIDCore->Vdp1Reset();
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL Vdp1ReadByte(u32 addr) {
   addr &= 0xFF;
   LOG("trying to byte-read a Vdp1 register\n");
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL Vdp1ReadWord(u32 addr) {
   addr &= 0xFF;
   if (addr >= 0x10 && addr <= 0x14) MGX_V1LATE_FORCE(); /* EDSR, LOPR, COPR: where the draw is */
   switch(addr) {
      case 0x10:
		  LOG("Read EDSR %X\n", Vdp1Regs->EDSR );
         return Vdp1Regs->EDSR;
      case 0x12:
         return Vdp1Regs->LOPR;
      case 0x14:
         return Vdp1Regs->COPR;
      case 0x16:
         return 0x1000 | ((Vdp1Regs->PTMR & 2) << 7) | ((Vdp1Regs->FBCR & 0x1E) << 3) | (Vdp1Regs->TVMR & 0xF);
      default:
         LOG("trying to read a Vdp1 write-only register\n");
   }
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL Vdp1ReadLong(u32 addr) {
   addr &= 0xFF;
   LOG("trying to long-read a Vdp1 register - %08X\n", addr);
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Vdp1WriteByte(u32 addr, UNUSED u8 val) {
   addr &= 0xFF;
   LOG("trying to byte-write a Vdp1 register - %08X\n", addr);
}



//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_VDP2_REGLOG
extern unsigned long long mercury_saturn_frames(void);
#endif
void FASTCALL Vdp1WriteWord(u32 addr, u16 val) {
   addr &= 0xFF;
#ifdef MERCURYGX2_VDP2_REGLOG
   {  static long a = -2, b = -1; /* test-only: MGX_VDP2_REGLOG=a:b also logs VDP1 register writes */
      if (a == -2) { const char *e = getenv("MGX_VDP2_REGLOG"); a = -1; if (e) sscanf(e, "%ld:%ld", &a, &b); }
      { const long f = (long)mercury_saturn_frames(); if (f >= a && f <= b) fprintf(stderr, "V1W f=%ld a=%02x v=%04x\n", f, (unsigned)addr, (unsigned)val); }
   }
#endif
   if (addr == 0x0 || addr == 0xC) MGX_V1LATE_FORCE(); /* TVMR changes the drawing, ENDR ends it */
   switch(addr) {
      case 0x0:
         Vdp1Regs->TVMR = val;
         break;
      case 0x2:
         Vdp1Regs->FBCR = val;
         if ((Vdp1Regs->FBCR & 3) == 3)
         {
            Vdp1External.manualchange = 1;
         }
         else if ((Vdp1Regs->FBCR & 3) == 2)
            Vdp1External.manualerase = 1;
         break;
      case 0x4:
         Vdp1Regs->COPR = 0;
         Vdp1Regs->PTMR = val;
         if (val == 1) Vdp1Draw();
         break;
      case 0x6:
         Vdp1Regs->EWDR = val;
         break;
      case 0x8:
         Vdp1Regs->EWLR = val;
         break;
      case 0xA:
         Vdp1Regs->EWRR = val;
         break;
      case 0xC:
         Vdp1Regs->ENDR = val;
         break;
      default:
         LOG("trying to write a Vdp1 read-only register - %08X\n", addr);
   }
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Vdp1WriteLong(u32 addr, UNUSED u32 val) {
   addr &= 0xFF;
   LOG("trying to long-write a Vdp1 register - %08X\n", addr);
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL Sh2Vdp1ReadByte(SH2_struct *sh, u32 addr) {
   return Vdp1ReadByte(addr);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL Sh2Vdp1ReadWord(SH2_struct *sh, u32 addr) {
   return Vdp1ReadWord(addr);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL Sh2Vdp1ReadLong(SH2_struct *sh, u32 addr) {
   return Vdp1ReadLong(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1WriteByte(SH2_struct *sh, u32 addr, UNUSED u8 val) {
   Vdp1WriteByte(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1WriteWord(SH2_struct *sh, u32 addr, u16 val) {
   Vdp1WriteWord(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2Vdp1WriteLong(SH2_struct *sh, u32 addr, UNUSED u32 val) {
   Vdp1WriteLong(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

/* MercuryGX2: address of the command table entry Vdp1DrawCommands is drawing
 * (bit 0 set), 0 when it is not drawing; read by the app's watchdog. */
volatile u32 mgx_vdp1_drawing;
#ifdef MERCURYGX2_VDP1_BUDGET
/* 98: a draw's work limit, in the pixel steps of MercuryVdp1CommandCost
 * (vidsoft.c). The VDP1 draws while the frame goes on, and the next frame's
 * automatic draw start (PTMR=2) cuts off what is left, so a list cannot
 * take longer than about a frame on the console. Here the whole list is
 * drawn at once: a list of garbage made of huge polygons (Sonic Jam at the
 * end of a load) took 10 s per draw. The limit is about 16 frames of VDP1
 * time (a frame is ~0.48 million cycles, a pixel at least a cycle), so a
 * list the console can draw in one frame is never cut. The commands after
 * the limit are not drawn. The cost depends only on the command table and
 * the registers, so both lanes stop at the same command. The register
 * results come from Vdp1FakeDrawCommands, which this does not change. */
u32 mgx_vdp1_budget = 8u << 20;
unsigned long long mgx_vdp1_budget_cuts, mgx_vdp1_budget_cut_commands;
u32 mgx_vdp1_budget_max; /* largest cost of a draw that was not cut */
u32 MercuryVdp1CommandCost(u8 *ram, Vdp1 *regs, u16 command);
int MercuryVdp1LaneIsFirst(Vdp1 *regs);
#if !defined(__WIIU__)
/* PPC/host replays: MGX_VDP1_BUDGET=<steps> changes the limit,
   MGX_VDP1_COST_LOG=<steps> prints every draw that costs at least that. */
static u32 mgx_vdp1_cost_log = 0xFFFFFFFFu;
static unsigned long long mgx_vdp1_cost_draws;
static void MercuryVdp1BudgetReport(void)
{
   fprintf(stderr, "VDP1 BUDGET limit=%u cuts=%llu cut_commands=%llu max_uncut=%u draws=%llu\n", mgx_vdp1_budget,
           mgx_vdp1_budget_cuts, mgx_vdp1_budget_cut_commands, mgx_vdp1_budget_max, mgx_vdp1_cost_draws);
}
static void MercuryVdp1BudgetInit(void)
{
   static int done;
   const char *e;
   if (done) return;
   done = 1;
   if ((e = getenv("MGX_VDP1_BUDGET")) != NULL) mgx_vdp1_budget = (u32)strtoul(e, NULL, 0);
   if ((e = getenv("MGX_VDP1_COST_LOG")) != NULL) mgx_vdp1_cost_log = (u32)strtoul(e, NULL, 0);
   atexit(MercuryVdp1BudgetReport);
}
#endif
#endif
#ifdef MERCURYGX2_SOUND_YIELD
/* MercuryGX2 (round 108): sound_worker.c (Wii U). A VDP1 lane that shares its
 * core with the sound worker at the same priority lets a posted sound job run
 * between two commands; elsewhere it returns at once. Timing only. */
extern void mgx_sound_yield_point(void) __attribute__((weak));
#endif
void Vdp1DrawCommands(u8 * ram, Vdp1 * regs, u8* back_framebuffer)
{
   u16 command = T1ReadWord(ram, regs->addr);
   u32 commandCounter = 0;
   u32 returnAddr = 0xffffffff;
#ifdef MERCURYGX2_VDP1_BUDGET
   u32 spent = 0;
   int cut = 0;
#if !defined(__WIIU__)
   MercuryVdp1BudgetInit();
#endif
#endif

   while (!(command & 0x8000) && commandCounter < 2000) { // fix me
      mgx_vdp1_drawing = regs->addr | 1;
#ifdef MERCURYGX2_VDP1_BUDGET
      if (!(command & 0x4000) && (command & 0xF) < 8) {
         const u32 cost = MercuryVdp1CommandCost(ram, regs, command);
         if (cost > mgx_vdp1_budget - spent) {
            if (MercuryVdp1LaneIsFirst(regs)) {
               ++mgx_vdp1_budget_cuts;
               mgx_vdp1_budget_cut_commands += commandCounter;
            }
            cut = 1;
            break;
         }
         spent += cost;
      }
#endif
      // First, process the command
      if (!(command & 0x4000)) { // if (!skip)
         switch (command & 0x000F) {
         case 0: // normal sprite draw
            VIDCore->Vdp1NormalSpriteDraw(ram, regs, back_framebuffer);
            break;
         case 1: // scaled sprite draw
            VIDCore->Vdp1ScaledSpriteDraw(ram, regs, back_framebuffer);
            break;
         case 2: // distorted sprite draw
         case 3: /* this one should be invalid, but some games
                 (Hardcore 4x4 for instance) use it instead of 2 */
            VIDCore->Vdp1DistortedSpriteDraw(ram, regs, back_framebuffer);
            break;
         case 4: // polygon draw
            VIDCore->Vdp1PolygonDraw(ram, regs, back_framebuffer);
            break;
         case 5: // polyline draw
         case 7: // undocumented mirror
            VIDCore->Vdp1PolylineDraw(ram, regs, back_framebuffer);
            break;
         case 6: // line draw
            VIDCore->Vdp1LineDraw(ram, regs, back_framebuffer);
            break;
         case 8: // user clipping coordinates
         case 11: // undocumented mirror
            VIDCore->Vdp1UserClipping(ram, regs);
            break;
         case 9: // system clipping coordinates
            VIDCore->Vdp1SystemClipping(ram, regs);
            break;
         case 10: // local coordinate
            VIDCore->Vdp1LocalCoordinate(ram, regs);
            break;
         default: // Abort
            VDP1LOG("vdp1\t: Bad command: %x\n", command);
            regs->EDSR |= 2;
            VIDCore->Vdp1DrawEnd();
            regs->LOPR = regs->addr >> 3;
            regs->COPR = regs->addr >> 3;
            mgx_vdp1_drawing = 0;
            return;
         }
      }

      // Next, determine where to go next
      switch ((command & 0x3000) >> 12) {
      case 0: // NEXT, jump to following table
         regs->addr += 0x20;
         break;
      case 1: // ASSIGN, jump to CMDLINK
         regs->addr = T1ReadWord(ram, regs->addr + 2) * 8;
         break;
      case 2: // CALL, call a subroutine
         if (returnAddr == 0xFFFFFFFF)
            returnAddr = regs->addr + 0x20;

         regs->addr = T1ReadWord(ram, regs->addr + 2) * 8;
         break;
      case 3: // RETURN, return from subroutine
         if (returnAddr != 0xFFFFFFFF) {
            regs->addr = returnAddr;
            returnAddr = 0xFFFFFFFF;
         }
         else
            regs->addr += 0x20;
         break;
      }

      command = T1ReadWord(ram, regs->addr);
      commandCounter++;
#ifdef MERCURYGX2_SOUND_YIELD
      if (mgx_sound_yield_point) mgx_sound_yield_point();
#endif
   }
#ifdef MERCURYGX2_VDP1_BUDGET
   if (!cut && spent > mgx_vdp1_budget_max && MercuryVdp1LaneIsFirst(regs)) mgx_vdp1_budget_max = spent;
#if !defined(__WIIU__)
   if (MercuryVdp1LaneIsFirst(regs)) {
      ++mgx_vdp1_cost_draws;
      if (cut || spent >= mgx_vdp1_cost_log)
         fprintf(stderr, "VDP1COST draw=%llu cost=%u commands=%u cut=%d\n", mgx_vdp1_cost_draws, spent, commandCounter, cut);
   }
#endif
#endif
   mgx_vdp1_drawing = 0;
}

//ensure that registers are set correctly 
void Vdp1FakeDrawCommands(u8 * ram, Vdp1 * regs)
{
   u16 command = T1ReadWord(ram, regs->addr);
   u32 commandCounter = 0;
   u32 returnAddr = 0xffffffff;

   while (!(command & 0x8000) && commandCounter < 2000) { // fix me
      // First, process the command
      if (!(command & 0x4000)) { // if (!skip)
         switch (command & 0x000F) {
         case 0: // normal sprite draw
         case 1: // scaled sprite draw
         case 2: // distorted sprite draw
         case 3: /* this one should be invalid, but some games
                 (Hardcore 4x4 for instance) use it instead of 2 */
         case 4: // polygon draw
         case 5: // polyline draw
         case 6: // line draw
         case 7: // undocumented polyline draw mirror
            break;
         case 8: // user clipping coordinates
         case 11: // undocumented mirror
            VIDCore->Vdp1UserClipping(ram, regs);
            break;
         case 9: // system clipping coordinates
            VIDCore->Vdp1SystemClipping(ram, regs);
            break;
         case 10: // local coordinate
            VIDCore->Vdp1LocalCoordinate(ram, regs);
            break;
         default: // Abort
            VDP1LOG("vdp1\t: Bad command: %x\n", command);
            regs->EDSR |= 2;
            VIDCore->Vdp1DrawEnd();
            regs->LOPR = regs->addr >> 3;
            regs->COPR = regs->addr >> 3;
            return;
         }
      }

      // Next, determine where to go next
      switch ((command & 0x3000) >> 12) {
      case 0: // NEXT, jump to following table
         regs->addr += 0x20;
         break;
      case 1: // ASSIGN, jump to CMDLINK
         regs->addr = T1ReadWord(ram, regs->addr + 2) * 8;
         break;
      case 2: // CALL, call a subroutine
         if (returnAddr == 0xFFFFFFFF)
            returnAddr = regs->addr + 0x20;

         regs->addr = T1ReadWord(ram, regs->addr + 2) * 8;
         break;
      case 3: // RETURN, return from subroutine
         if (returnAddr != 0xFFFFFFFF) {
            regs->addr = returnAddr;
            returnAddr = 0xFFFFFFFF;
         }
         else
            regs->addr += 0x20;
         break;
      }

      command = T1ReadWord(ram, regs->addr);
      commandCounter++;
   }
}

#ifdef MERCURYGX2_PROBE_PC_TRACE
extern void mgx_probe_vdp1_draw(void); /* host probe only: command table at draw time */
#endif
/* The command walk and its results, after the draw-start state was set
 * (Vdp1Draw). */
static void Vdp1DrawBody(void)
{
#ifdef MERCURYGX2_PROBE_PC_TRACE
   mgx_probe_vdp1_draw();
#endif
   VIDCore->Vdp1DrawStart();

#ifdef MERCURYGX2_PROBE_PC_TRACE
   { /* probe builds only: MGX_VDP1_END_LINES=n delays the draw-end flag/IRQ by n lines */
      static int lines=-1;if(lines<0) {const char *e=getenv("MGX_VDP1_END_LINES");lines=e?atoi(e):0;}
      if(lines>0) {
         extern int mgx_vdp1_end_pending;
         Vdp1Regs->COPR = Vdp1Regs->addr >> 3;
         VIDCore->Vdp1DrawEnd();
         mgx_vdp1_end_pending=lines;
         return;
      }
   }
#endif
   // we set two bits to 1
   Vdp1Regs->EDSR |= 2;
   Vdp1Regs->COPR = Vdp1Regs->addr >> 3;
   ScuSendDrawEnd();
   VIDCore->Vdp1DrawEnd();
}

#ifdef MERCURYGX2_VDP1_LATE_READ
/* 98: the VDP1 reads its command table while it draws: a command when it
 * gets to it, the texture of a sprite while it draws the sprite. Here the
 * whole list is drawn at once, so a draw start at VBlank-OUT used the table
 * as it was at that instant. Mortal Kombat Trilogy writes the frame's table
 * in its VBlank-OUT interrupt, right after the draw start, while the real
 * VDP1 is still erasing with the first polygon (Mednafen: "we need drawing
 * to start ASAP before silly games overwrite the beginning of the command
 * table"); its sprite textures for the next frame arrive at VBlank-IN. The
 * old table with the new textures gave the streaks behind the fighters.
 *
 * Now a draw start computes when the VDP1 reaches each command (16 cycles
 * per command plus MercuryVdp1CommandCost, the pixel steps, about a cycle
 * each) and waits: the list is drawn when the VDP1 would have finished it,
 * at most mgx_vdp1_late_cap cycles later, or as soon as something could see
 * the result or change the drawing (EDSR/LOPR/COPR read, TVMR or ENDR
 * write, frame buffer access, next draw, VBlank-IN, save state). A write
 * in that time to bytes the VDP1 had already read (the command slot, the
 * texture, colour table or Gouraud table of a command it had reached) keeps
 * the old byte for the draw (undo log); other writes are drawn, as on the
 * console. */
#define MGX_V1LATE_RANGES 6144
#define MGX_V1LATE_LOG 16384
u32 mgx_vdp1_late_cap = 16 * 1708; /* SH-2 cycles: 16 lines */
int mgx_vdp1_late_on = 1;
/* draws started; drawn at their time; drawn early (register, frame buffer,
   next draw, VBlank-IN, save state); drawn early by a full undo log; undo
   bytes; draws with undo bytes */
unsigned long long mgx_vdp1_late_stats[6];
static struct {
   u32 clock, until;             /* SH-2 cycles since the start; draw time */
   unsigned n, passed;           /* ranges; ranges the VDP1 has reached */
   u32 lo[MGX_V1LATE_RANGES], hi[MGX_V1LATE_RANGES], t[MGX_V1LATE_RANGES];
   u32 pages[16];                /* 1 KiB pages holding reached ranges */
   unsigned nlog;
   u32 log_a[MGX_V1LATE_LOG];
   u8 log_v[MGX_V1LATE_LOG];
   u8 logged[0x80000 / 8];
} mgx_v1late;

static void MercuryVdp1LateRange(u32 lo, u32 hi, u32 t)
{
   if (mgx_v1late.n >= MGX_V1LATE_RANGES || lo >= 0x80000) return;
   if (hi > 0x80000) hi = 0x80000;
   if (hi <= lo) return; /* nothing read (a texture of size 0): its page walk (hi - 1) must not wrap */
   mgx_v1late.lo[mgx_v1late.n] = lo;
   mgx_v1late.hi[mgx_v1late.n] = hi;
   mgx_v1late.t[mgx_v1late.n] = t;
   ++mgx_v1late.n;
}

/* The command walk of Vdp1DrawCommands on the table as it is now, with the
 * time each command is read; returns the time of the whole list. */
static u32 MercuryVdp1LateSchedule(void)
{
   u8 *ram = Vdp1Ram;
   Vdp1 r = *Vdp1Regs;
   u32 t = 0, returnAddr = 0xFFFFFFFF, commandCounter = 0;
   u16 command;
   mgx_v1late.n = 0;
   r.addr = 0;
   command = T1ReadWord(ram, 0);
   while (!(command & 0x8000) && commandCounter < 2000) {
      const u32 a = r.addr;
      MercuryVdp1LateRange(a, a + 0x20, t);
      if (!(command & 0x4000)) {
         const unsigned c = command & 0xF;
         if (c < 8) {
            const u16 pmod = T1ReadWord(ram, a + 4);
            if (c <= 3) {
               const u32 srca = (u32)T1ReadWord(ram, a + 8) * 8, size = T1ReadWord(ram, a + 0xA);
               const u32 px = ((size >> 8) & 0x3F) * 8 * (size & 0xFF);
               const unsigned mode = (pmod >> 3) & 7;
               MercuryVdp1LateRange(srca, srca + (mode <= 1 ? px / 2 : mode <= 4 ? px : px * 2), t);
               if (mode == 1) { const u32 clut = (u32)T1ReadWord(ram, a + 6) * 8; MercuryVdp1LateRange(clut, clut + 32, t); }
            }
            if (pmod & 4) { const u32 g = (u32)T1ReadWord(ram, a + 0x1C) * 8; MercuryVdp1LateRange(g, g + 8, t); }
            t += MercuryVdp1CommandCost(ram, &r, command);
         }
         else if (c == 8 || c == 11) VIDCore->Vdp1UserClipping(ram, &r);
         else if (c == 9) VIDCore->Vdp1SystemClipping(ram, &r);
         else if (c == 10) VIDCore->Vdp1LocalCoordinate(ram, &r);
         else break;
      }
      t += 16;
      switch ((command & 0x3000) >> 12) {
      case 0: r.addr += 0x20; break;
      case 1: r.addr = T1ReadWord(ram, r.addr + 2) * 8; break;
      case 2: if (returnAddr == 0xFFFFFFFF) returnAddr = r.addr + 0x20; r.addr = T1ReadWord(ram, r.addr + 2) * 8; break;
      case 3: if (returnAddr != 0xFFFFFFFF) { r.addr = returnAddr; returnAddr = 0xFFFFFFFF; } else r.addr += 0x20; break;
      }
      r.addr &= 0x7FFFF;
      command = T1ReadWord(ram, r.addr);
      commandCounter++;
   }
   return t;
}

static void MercuryVdp1LateReach(void)
{
   while (mgx_v1late.passed < mgx_v1late.n && mgx_v1late.t[mgx_v1late.passed] <= mgx_v1late.clock) {
      const unsigned i = mgx_v1late.passed++;
      u32 p;
      for (p = mgx_v1late.lo[i] >> 10; p <= (mgx_v1late.hi[i] - 1) >> 10; ++p)
         mgx_v1late.pages[p >> 5] |= 1u << (p & 31);
   }
}

static void MercuryVdp1LateStart(void)
{
   {
      const u32 total = MercuryVdp1LateSchedule();
      mgx_v1late.until = total < mgx_vdp1_late_cap ? total : mgx_vdp1_late_cap;
   }
   mgx_v1late.clock = 0;
   mgx_v1late.passed = 0;
   memset(mgx_v1late.pages, 0, sizeof(mgx_v1late.pages));
   ++mgx_vdp1_late_stats[0];
   mgx_vdp1_late_pending = 1;
   MercuryVdp1LateReach();
}

static void MercuryVdp1LateFinish(int reason)
{
   unsigned i;
   if (!mgx_vdp1_late_pending) return;
   mgx_vdp1_late_pending = 0;
   ++mgx_vdp1_late_stats[reason];
   if (mgx_v1late.nlog) {
      ++mgx_vdp1_late_stats[5];
      mgx_vdp1_late_stats[4] += mgx_v1late.nlog;
   }
   /* the bytes the VDP1 read before they were written, for the draw only */
   for (i = 0; i < mgx_v1late.nlog; ++i) {
      const u32 a = mgx_v1late.log_a[i];
      const u8 now = T1ReadByte(Vdp1Ram, a);
      T1WriteByte(Vdp1Ram, a, mgx_v1late.log_v[i]);
      mgx_v1late.log_v[i] = now;
      MGX_VDP1_DIRTY(a);
   }
#ifdef MERCURYGX2_VDP2_REGLOG
   if (MgxV1vOn()) fprintf(stderr, "V1D finish f=%ld line=%d reason=%d clock=%u until=%u undo=%u link=%04x\n", (long)mercury_saturn_frames(), (int)yabsys.LineCount, reason,
                           (unsigned)mgx_v1late.clock, (unsigned)mgx_v1late.until, mgx_v1late.nlog, (unsigned)T1ReadWord(Vdp1Ram, 2));
#endif
   Vdp1DrawBody(); /* the draw (or its snapshot) is done when this returns */
   for (i = mgx_v1late.nlog; i-- > 0;) {
      const u32 a = mgx_v1late.log_a[i];
      T1WriteByte(Vdp1Ram, a, mgx_v1late.log_v[i]);
      mgx_v1late.logged[a >> 3] = 0;
      MGX_VDP1_DIRTY(a);
   }
   mgx_v1late.nlog = 0;
}

/* SH-2 cycles of an emulation slice (yabause.c) */
void MercuryVdp1LateTick(u32 cycles)
{
   mgx_v1late.clock += cycles;
   MercuryVdp1LateReach();
   if (mgx_v1late.clock >= mgx_v1late.until) MercuryVdp1LateFinish(1);
}

void MercuryVdp1LateRun(void)
{
   MercuryVdp1LateFinish(2);
}

static void MercuryVdp1LateWrite(u32 addr, unsigned n)
{
   u32 a;
   for (a = addr; a < addr + n; ++a) {
      unsigned i;
      if (!(mgx_v1late.pages[a >> 15] & (1u << ((a >> 10) & 31)))) continue;
      if (mgx_v1late.logged[a >> 3] & (1u << (a & 7))) continue;
      for (i = 0; i < mgx_v1late.passed; ++i)
         if (a >= mgx_v1late.lo[i] && a < mgx_v1late.hi[i]) break;
      if (i == mgx_v1late.passed) continue;
      if (mgx_v1late.nlog >= MGX_V1LATE_LOG) {
         MercuryVdp1LateFinish(3); /* before this write */
         return;
      }
      mgx_v1late.logged[a >> 3] |= (u8)(1u << (a & 7));
      mgx_v1late.log_a[mgx_v1late.nlog] = a;
      mgx_v1late.log_v[mgx_v1late.nlog] = T1ReadByte(Vdp1Ram, a);
      ++mgx_v1late.nlog;
   }
}

static void MercuryVdp1LateDrop(void)
{
   unsigned i;
   for (i = 0; i < mgx_v1late.nlog; ++i) mgx_v1late.logged[mgx_v1late.log_a[i] >> 3] = 0;
   mgx_v1late.nlog = 0;
   mgx_vdp1_late_pending = 0;
}
#if !defined(__WIIU__)
static void MercuryVdp1LateReport(void)
{
   fprintf(stderr, "VDP1 LATE on=%d cap=%u draws=%llu at_time=%llu early=%llu log_full=%llu undo_bytes=%llu undo_draws=%llu\n",
           mgx_vdp1_late_on, mgx_vdp1_late_cap, mgx_vdp1_late_stats[0], mgx_vdp1_late_stats[1], mgx_vdp1_late_stats[2],
           mgx_vdp1_late_stats[3], mgx_vdp1_late_stats[4], mgx_vdp1_late_stats[5]);
}
#endif
#endif

void Vdp1Draw(void) 
{
   MGX_PROFILE_BEGIN(MGX_PERF_VDP1);
#ifdef MERCURYGX2_VDP1_LATE_READ
   MGX_V1LATE_FORCE(); /* the previous draw first */
#endif
   if (!Vdp1External.disptoggle)
   {
      Vdp1NoDraw();
      MGX_PROFILE_END(MGX_PERF_VDP1);
      return;
   }

   Vdp1Regs->addr = 0;

   // beginning of a frame
   // BEF <- CEF
   // CEF <- 0
   Vdp1Regs->EDSR >>= 1;
   /* this should be done after a frame change or a plot trigger */
   Vdp1Regs->COPR = 0;

#ifdef MERCURYGX2_VDP1_LATE_READ
#if !defined(__WIIU__)
   { /* PPC/host replays: MGX_VDP1_LATE=0 draws at the start, MGX_VDP1_LATE_CAP=<lines> */
      static int init;
      if (!init) {
         const char *e;
         init = 1;
         if ((e = getenv("MGX_VDP1_LATE")) != NULL) mgx_vdp1_late_on = atoi(e);
         if ((e = getenv("MGX_VDP1_LATE_CAP")) != NULL) mgx_vdp1_late_cap = (u32)strtoul(e, NULL, 0) * 1708;
         atexit(MercuryVdp1LateReport);
      }
   }
#endif
#ifdef MERCURYGX2_VDP2_REGLOG
   if (MgxV1vOn()) fprintf(stderr, "V1D start f=%ld line=%d link=%04x\n", (long)mercury_saturn_frames(), (int)yabsys.LineCount, (unsigned)T1ReadWord(Vdp1Ram, 2));
#endif
   if (mgx_vdp1_late_on) {
      MercuryVdp1LateStart();
      MGX_PROFILE_END(MGX_PERF_VDP1);
      return;
   }
#endif
   Vdp1DrawBody();

   MGX_PROFILE_END(MGX_PERF_VDP1);
}
#ifdef MERCURYGX2_VG_TIMING
#undef Vdp1Draw
#endif
#ifdef MERCURYGX2_PROBE_PC_TRACE
int mgx_vdp1_end_pending;
void mgx_vdp1_end_line(void) {
   if(mgx_vdp1_end_pending && !--mgx_vdp1_end_pending) {Vdp1Regs->EDSR |= 2;ScuSendDrawEnd();}
}
#endif

//////////////////////////////////////////////////////////////////////////////

void Vdp1NoDraw(void) {
   // beginning of a frame (ST-013-R3-061694 page 53)
   // BEF <- CEF
   // CEF <- 0
   Vdp1Regs->EDSR >>= 1;
   /* this should be done after a frame change or a plot trigger */
   Vdp1Regs->COPR = 0;

   Vdp1FakeDrawCommands(Vdp1Ram, Vdp1Regs);

   // we set two bits to 1
   Vdp1Regs->EDSR |= 2;
   ScuSendDrawEnd();
   Vdp1External.manualchange = 0;
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Vdp1ReadCommand(vdp1cmd_struct *cmd, u32 addr, u8* ram) {
   cmd->CMDCTRL = T1ReadWord(ram, addr);
   cmd->CMDLINK = T1ReadWord(ram, addr + 0x2);
   cmd->CMDPMOD = T1ReadWord(ram, addr + 0x4);
   cmd->CMDCOLR = T1ReadWord(ram, addr + 0x6);
   cmd->CMDSRCA = T1ReadWord(ram, addr + 0x8);
   cmd->CMDSIZE = T1ReadWord(ram, addr + 0xA);
   cmd->CMDXA = T1ReadWord(ram, addr + 0xC);
   cmd->CMDYA = T1ReadWord(ram, addr + 0xE);
   cmd->CMDXB = T1ReadWord(ram, addr + 0x10);
   cmd->CMDYB = T1ReadWord(ram, addr + 0x12);
   cmd->CMDXC = T1ReadWord(ram, addr + 0x14);
   cmd->CMDYC = T1ReadWord(ram, addr + 0x16);
   cmd->CMDXD = T1ReadWord(ram, addr + 0x18);
   cmd->CMDYD = T1ReadWord(ram, addr + 0x1A);
   cmd->CMDGRDA = T1ReadWord(ram, addr + 0x1C);
}

//////////////////////////////////////////////////////////////////////////////

int Vdp1SaveState(FILE *fp)
{
   int offset;
   IOCheck_struct check = { 0, 0 };
   MGX_V1LATE_FORCE();
#ifdef IMPROVED_SAVESTATES
   int i = 0;
   u8 back_framebuffer[0x40000] = { 0 };
#endif

   offset = StateWriteHeader(fp, "VDP1", 1);

   // Write registers
   ywrite(&check, (void *)Vdp1Regs, sizeof(Vdp1), 1, fp);

   // Write VDP1 ram
   ywrite(&check, (void *)Vdp1Ram, 0x80000, 1, fp);

#ifdef IMPROVED_SAVESTATES
   for (i = 0; i < 0x40000; i++)
      back_framebuffer[i] = Vdp1FrameBufferReadByte(i);

   ywrite(&check, (void *)back_framebuffer, 0x40000, 1, fp);
#endif
   return StateFinishHeader(fp, offset);
}

//////////////////////////////////////////////////////////////////////////////

int Vdp1LoadState(FILE *fp, UNUSED int version, int size)
{
   IOCheck_struct check = { 0, 0 };
#ifdef MERCURYGX2_VDP1_LATE_READ
   MercuryVdp1LateDrop();
#endif
#ifdef IMPROVED_SAVESTATES
   int i = 0;
   u8 back_framebuffer[0x40000] = { 0 };
#endif

   // Read registers
   yread(&check, (void *)Vdp1Regs, sizeof(Vdp1), 1, fp);

   // Read VDP1 ram
   yread(&check, (void *)Vdp1Ram, 0x80000, 1, fp);

#ifdef IMPROVED_SAVESTATES
   yread(&check, (void *)back_framebuffer, 0x40000, 1, fp);

   for (i = 0; i < 0x40000; i++)
      Vdp1FrameBufferWriteByte(i, back_framebuffer[i]);
#endif
   return size;
}

//////////////////////////////////////////////////////////////////////////////

static u32 Vdp1DebugGetCommandNumberAddr(u32 number)
{
   u32 addr = 0;
   u32 returnAddr = 0xFFFFFFFF;
   u32 commandCounter = 0;
   u16 command;

   command = T1ReadWord(Vdp1Ram, addr);

   while (!(command & 0x8000) && commandCounter != number)
   {
      // Make sure we're still dealing with a valid command
      if ((command & 0x000C) == 0x000C)
         // Invalid, abort
         return 0xFFFFFFFF;

      // Determine where to go next
      switch ((command & 0x3000) >> 12)
      {
         case 0: // NEXT, jump to following table
            addr += 0x20;
            break;
         case 1: // ASSIGN, jump to CMDLINK
            addr = T1ReadWord(Vdp1Ram, addr + 2) * 8;
            break;
         case 2: // CALL, call a subroutine
            if (returnAddr == 0xFFFFFFFF)
               returnAddr = addr + 0x20;
	
            addr = T1ReadWord(Vdp1Ram, addr + 2) * 8;
            break;
         case 3: // RETURN, return from subroutine
            if (returnAddr != 0xFFFFFFFF) {
               addr = returnAddr;
               returnAddr = 0xFFFFFFFF;
            }
            else
               addr += 0x20;
            break;
      }

      if (addr > 0x7FFE0)
         return 0xFFFFFFFF;
      command = T1ReadWord(Vdp1Ram, addr);
      commandCounter++;    
   }

   if (commandCounter == number)
      return addr;
   else
      return 0xFFFFFFFF;
}

//////////////////////////////////////////////////////////////////////////////

void Vdp1DebugGetCommandNumberName(u32 number, char *outstring)
{
   u32 addr;
   u16 command;
   char *command_name;

   *outstring = '\0';

   if ((addr = Vdp1DebugGetCommandNumberAddr(number)) != 0xFFFFFFFF)
   {
      command = T1ReadWord(Vdp1Ram, addr);

      if (command & 0x8000) {
         outstring = "Draw End";
         return;
      }

      // Figure out command name
      switch (command & 0x000F)
      {
         case 0:
            command_name = "Normal Sprite";
            break;
         case 1:
            command_name = "Scaled Sprite";
            break;
         case 2:
            command_name = "Distorted Sprite";
            break;
         case 3:
            command_name = "Distorted Sprite *";
            break;
         case 4:
            command_name = "Polygon";
            break;
         case 5:
            command_name = "Polyline";
            break;
         case 6:
            command_name = "Line";
            break;
         case 7:
            command_name = "Polyline *";
            break;
         case 8:
            command_name = "User Clipping Coordinates";
            break;
         case 9:
            command_name = "System Clipping Coordinates";
            break;
         case 10:
            command_name = "Local Coordinates";
            break;
         case 11:
            command_name = "User Clipping Coordinates *";
            break;
         default:
            outstring = "Bad command";
            return;
      }

      sprintf(outstring, "%03u %s", number, command_name);
   }
}

//////////////////////////////////////////////////////////////////////////////

void Vdp1DebugCommand(u32 number, char *outstring)
{
   u16 command;
   vdp1cmd_struct cmd;
   u32 addr;

   if ((addr = Vdp1DebugGetCommandNumberAddr(number)) == 0xFFFFFFFF)
      return;

   command = T1ReadWord(Vdp1Ram, addr);

   if (command & 0x8000)
   {
      // Draw End
      outstring[0] = 0x00;
      return;
   }

   if (command & 0x4000)
   {
      AddString(outstring, "Command is skipped\r\n");
      return;
   }

   Vdp1ReadCommand(&cmd, addr, Vdp1Ram);

   switch (cmd.CMDCTRL & 0x000F)
   {
      case 0:
         AddString(outstring, "Normal Sprite\r\n");
         AddString(outstring, "x = %d, y = %d\r\n", cmd.CMDXA, cmd.CMDYA);
         break;
      case 1:
         AddString(outstring, "Scaled Sprite\r\n");

         AddString(outstring, "Zoom Point: ");

         switch ((cmd.CMDCTRL >> 8) & 0xF)
         {
            case 0x0:
               AddString(outstring, "Only two coordinates\r\n");
               break;
            case 0x5:
               AddString(outstring, "Upper-left\r\n");
               break;
            case 0x6:
               AddString(outstring, "Upper-center\r\n");
               break;
            case 0x7:
               AddString(outstring, "Upper-right\r\n");
               break;
            case 0x9:
               AddString(outstring, "Center-left\r\n");
               break;
            case 0xA:
               AddString(outstring, "Center-center\r\n");
               break;
            case 0xB:
               AddString(outstring, "Center-right\r\n");
               break;
            case 0xC:
               AddString(outstring, "Lower-left\r\n");
               break;
            case 0xE:
               AddString(outstring, "Lower-center\r\n");
               break;
            case 0xF:
               AddString(outstring, "Lower-right\r\n");
               break;
            default: break;
         }

         if (((cmd.CMDCTRL >> 8) & 0xF) == 0)
         {
            AddString(outstring, "xa = %d, ya = %d, xc = %d, yc = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXC, cmd.CMDYC);
         }
         else
         {
            AddString(outstring, "xa = %d, ya = %d, xb = %d, yb = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXB, cmd.CMDYB);
         }

         break;
      case 2:
         AddString(outstring, "Distorted Sprite\r\n");
         AddString(outstring, "x1 = %d, y1 = %d, x2 = %d, y2 = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXB, cmd.CMDYB);
         AddString(outstring, "x3 = %d, y3 = %d, x4 = %d, y4 = %d\r\n", cmd.CMDXC, cmd.CMDYC, cmd.CMDXD, cmd.CMDYD);
         break;
      case 3:
         AddString(outstring, "Distorted Sprite *\r\n");
         AddString(outstring, "x1 = %d, y1 = %d, x2 = %d, y2 = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXB, cmd.CMDYB);
         AddString(outstring, "x3 = %d, y3 = %d, x4 = %d, y4 = %d\r\n", cmd.CMDXC, cmd.CMDYC, cmd.CMDXD, cmd.CMDYD);
         break;
      case 4:
         AddString(outstring, "Polygon\r\n");
         AddString(outstring, "x1 = %d, y1 = %d, x2 = %d, y2 = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXB, cmd.CMDYB);
         AddString(outstring, "x3 = %d, y3 = %d, x4 = %d, y4 = %d\r\n", cmd.CMDXC, cmd.CMDYC, cmd.CMDXD, cmd.CMDYD);
         break;
      case 5:
         AddString(outstring, "Polyline\r\n");
         AddString(outstring, "x1 = %d, y1 = %d, x2 = %d, y2 = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXB, cmd.CMDYB);
         AddString(outstring, "x3 = %d, y3 = %d, x4 = %d, y4 = %d\r\n", cmd.CMDXC, cmd.CMDYC, cmd.CMDXD, cmd.CMDYD);
         break;
      case 6:
         AddString(outstring, "Line\r\n");
         AddString(outstring, "x1 = %d, y1 = %d, x2 = %d, y2 = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXB, cmd.CMDYB);
         break;
      case 7:
         AddString(outstring, "Polyline *\r\n");
         AddString(outstring, "x1 = %d, y1 = %d, x2 = %d, y2 = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXB, cmd.CMDYB);
         AddString(outstring, "x3 = %d, y3 = %d, x4 = %d, y4 = %d\r\n", cmd.CMDXC, cmd.CMDYC, cmd.CMDXD, cmd.CMDYD);
         break;
      case 8:
         AddString(outstring, "User Clipping\r\n");
         AddString(outstring, "x1 = %d, y1 = %d, x2 = %d, y2 = %d\r\n", cmd.CMDXA, cmd.CMDYA, cmd.CMDXC, cmd.CMDYC);
         break;
      case 9:
         AddString(outstring, "System Clipping\r\n");
         AddString(outstring, "x1 = 0, y1 = 0, x2 = %d, y2 = %d\r\n", cmd.CMDXC, cmd.CMDYC);
         break;
      case 10:
         AddString(outstring, "Local Coordinates\r\n");
         AddString(outstring, "x = %d, y = %d\r\n", cmd.CMDXA, cmd.CMDYA);
         break;
      default:
         AddString(outstring, "Invalid command\r\n");
         return;
   }

   // Only Sprite commands use CMDSRCA, CMDSIZE
   if (!(cmd.CMDCTRL & 0x000C))
   {
      AddString(outstring, "Texture address = %08X\r\n", ((unsigned int)cmd.CMDSRCA) << 3);
      AddString(outstring, "Texture width = %d, height = %d\r\n", (cmd.CMDSIZE & 0x3F00) >> 5, cmd.CMDSIZE & 0xFF);
      AddString(outstring, "Texture read direction: ");

      switch ((cmd.CMDCTRL >> 4) & 0x3)
      {
         case 0:
            AddString(outstring, "Normal\r\n");
            break;
         case 1:
            AddString(outstring, "Reversed horizontal\r\n");
            break;
         case 2:
            AddString(outstring, "Reversed vertical\r\n");
            break;
         case 3:
            AddString(outstring, "Reversed horizontal and vertical\r\n");
            break;
         default: break;
      }      
   }

   // Only draw commands use CMDPMOD
   if (!(cmd.CMDCTRL & 0x0008))
   {
      if (cmd.CMDPMOD & 0x8000)
      {
         AddString(outstring, "MSB set\r\n");
      }

      if (cmd.CMDPMOD & 0x1000)
      {
         AddString(outstring, "High Speed Shrink Enabled\r\n");
      }

      if (!(cmd.CMDPMOD & 0x0800))
      {
         AddString(outstring, "Pre-clipping Enabled\r\n");
      }

      if (cmd.CMDPMOD & 0x0400)
      {
         AddString(outstring, "User Clipping Enabled\r\n");
         AddString(outstring, "Clipping Mode = %d\r\n", (cmd.CMDPMOD >> 9) & 0x1);
      }

      if (cmd.CMDPMOD & 0x0100)
      {
         AddString(outstring, "Mesh Enabled\r\n");
      }

      if (!(cmd.CMDPMOD & 0x0080))
      {
         AddString(outstring, "End Code Enabled\r\n");
      }

      if (!(cmd.CMDPMOD & 0x0040))
      {
         AddString(outstring, "Transparent Pixel Enabled\r\n");
      }

      AddString(outstring, "Color mode: ");

      switch ((cmd.CMDPMOD >> 3) & 0x7)
      {
         case 0:
            AddString(outstring, "4 BPP(16 color bank)\r\n");
            AddString(outstring, "Color bank: %08X\r\n", (cmd.CMDCOLR << 3));
            break;
         case 1:
            AddString(outstring, "4 BPP(16 color LUT)\r\n");
            AddString(outstring, "Color lookup table: %08X\r\n", (cmd.CMDCOLR << 3));
            break;
         case 2:
            AddString(outstring, "8 BPP(64 color bank)\r\n");
            AddString(outstring, "Color bank: %08X\r\n", (cmd.CMDCOLR << 3));
            break;
         case 3:
            AddString(outstring, "8 BPP(128 color bank)\r\n");
            AddString(outstring, "Color bank: %08X\r\n", (cmd.CMDCOLR << 3));
            break;
         case 4:
            AddString(outstring, "8 BPP(256 color bank)\r\n");
            AddString(outstring, "Color bank: %08X\r\n", (cmd.CMDCOLR << 3));
            break;
         case 5:
            AddString(outstring, "15 BPP(RGB)\r\n");

            // Only non-textured commands
            if (cmd.CMDCTRL & 0x0004)
            {
               AddString(outstring, "Non-textured color: %04X\r\n", cmd.CMDCOLR);
            }
            break;
         default: break;
      }

      AddString(outstring, "Color Calc. mode: ");

      switch (cmd.CMDPMOD & 0x7)
      {
         case 0:
            AddString(outstring, "Replace\r\n");
            break;
         case 1:
            AddString(outstring, "Cannot overwrite/Shadow\r\n");
            break;
         case 2:
            AddString(outstring, "Half-luminance\r\n");
            break;
         case 3:
            AddString(outstring, "Replace/Half-transparent\r\n");
            break;
         case 4:
            AddString(outstring, "Gouraud Shading\r\n");
            AddString(outstring, "Gouraud Shading Table = %08X\r\n", ((unsigned int)cmd.CMDGRDA) << 3);
            break;
         case 6:
            AddString(outstring, "Gouraud Shading + Half-luminance\r\n");
            AddString(outstring, "Gouraud Shading Table = %08X\r\n", ((unsigned int)cmd.CMDGRDA) << 3);
            break;
         case 7:
            AddString(outstring, "Gouraud Shading/Gouraud Shading + Half-transparent\r\n");
            AddString(outstring, "Gouraud Shading Table = %08X\r\n", ((unsigned int)cmd.CMDGRDA) << 3);
            break;
         default: break;
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

#if defined WORDS_BIGENDIAN
#define SAT2YAB1(alpha,temp)		(alpha | (temp & 0x7C00) << 1 | (temp & 0x3E0) << 14 | (temp & 0x1F) << 27)
#else
#define SAT2YAB1(alpha,temp)		(alpha << 24 | (temp & 0x1F) << 3 | (temp & 0x3E0) << 6 | (temp & 0x7C00) << 9)
#endif

#if defined WORDS_BIGENDIAN
#define SAT2YAB2(alpha,dot1,dot2)       (((dot2 & 0xFF) << 24) | ((dot2 & 0xFF00) << 8) | ((dot1 & 0xFF) << 8) | alpha)
#else
#define SAT2YAB2(alpha,dot1,dot2)       (alpha << 24 | ((dot1 & 0xFF) << 16) | (dot2 & 0xFF00) | (dot2 & 0xFF))
#endif

static u32 ColorRamGetColor(u32 colorindex)
{
   switch(Vdp2Internal.ColorMode)
   {
      case 0:
      case 1:
      {
         u32 tmp;
         colorindex <<= 1;
         tmp = T2ReadWord(Vdp2ColorRam, colorindex & 0xFFF);
         return SAT2YAB1(0xFF, tmp);
      }
      case 2:
      {
         u32 tmp1, tmp2;
         colorindex <<= 2;
         colorindex &= 0xFFF;
         tmp1 = T2ReadWord(Vdp2ColorRam, colorindex);
         tmp2 = T2ReadWord(Vdp2ColorRam, colorindex+2);
         return SAT2YAB2(0xFF, tmp1, tmp2);
      }
      default: break;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

static INLINE int CheckEndcode(int dot, int endcode, int *code)
{
   if (dot == endcode)
   {
      code[0]++;
      if (code[0] == 2)
      {
         code[0] = 0;
         return 2;
      }
      return 1;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

static INLINE int DoEndcode(int count, u32 *charAddr, u32 **textdata, int width, int xoff, int oddpixel, int pixelsize)
{
   if (count > 1)
   {
      float divisor = (float)(8 / pixelsize);

      if(divisor != 0)
         charAddr[0] += (int)((float)(width - xoff + oddpixel) / divisor);
      memset(textdata[0], 0, sizeof(u32) * (width - xoff));
      textdata[0] += (width - xoff);
      return 1;
   }
   else
      *textdata[0]++ = 0;

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

u32 *Vdp1DebugTexture(u32 number, int *w, int *h)
{
   u16 command;
   vdp1cmd_struct cmd;
   u32 addr;
   u32 *texture;
   u32 charAddr;
   u32 dot;
   u8 SPD;
   u32 alpha;
   u32 *textdata;   
   int isendcode=0;
   int code=0;
   int ret;

   if ((addr = Vdp1DebugGetCommandNumberAddr(number)) == 0xFFFFFFFF)
      return NULL;

   command = T1ReadWord(Vdp1Ram, addr);

   if (command & 0x8000)
      // Draw End
      return NULL;

   if (command & 0x4000)
      // Command Skipped
      return NULL;

   Vdp1ReadCommand(&cmd, addr, Vdp1Ram);

   switch (cmd.CMDCTRL & 0x000F)
   {
      case 0: // Normal Sprite
      case 1: // Scaled Sprite
      case 2: // Distorted Sprite
      case 3: // Distorted Sprite *
         w[0] = (cmd.CMDSIZE & 0x3F00) >> 5;
         h[0] = cmd.CMDSIZE & 0xFF;

         if ((texture = (u32 *)malloc(sizeof(u32) * w[0] * h[0])) == NULL)
            return NULL;

         if (!(cmd.CMDPMOD & 0x80))
         {
            isendcode = 1;
            code = 0;
         }
         else
            isendcode = 0;
         break;
      case 4: // Polygon
      case 5: // Polyline
      case 6: // Line
      case 7: // Polyline *
         // Do 1x1 pixel
         w[0] = 1;
         h[0] = 1;
         if ((texture = (u32 *)malloc(sizeof(u32))) == NULL)
            return NULL;

         if (cmd.CMDCOLR & 0x8000)
            texture[0] = SAT2YAB1(0xFF, cmd.CMDCOLR);
         else
            texture[0] = ColorRamGetColor(cmd.CMDCOLR);

         return texture;
      case 8: // User Clipping
      case 9: // System Clipping
      case 10: // Local Coordinates
      case 11: // User Clipping *
         return NULL;
      default: // Invalid command
         return NULL;
   }

   charAddr = cmd.CMDSRCA * 8;
   SPD = ((cmd.CMDPMOD & 0x40) != 0);
   alpha = 0xFF;
   textdata = texture;

   switch((cmd.CMDPMOD >> 3) & 0x7)
   {
      case 0:
      {
         // 4 bpp Bank mode
         u32 colorBank = cmd.CMDCOLR;
         u32 colorOffset = (Vdp2Regs->CRAOFB & 0x70) << 4;
         u16 i;

         for(i = 0;i < h[0];i++)
         {
            u16 j;
            j = 0;
            while(j < w[0])
            {
               dot = T1ReadByte(Vdp1Ram, charAddr & 0x7FFFF);

               // Pixel 1
               if (isendcode && (ret = CheckEndcode(dot >> 4, 0xF, &code)) > 0)
               {
                  if (DoEndcode(ret, &charAddr, &textdata, w[0], j, 0, 4))
                     break;
               }
               else
               {
                  if (((dot >> 4) == 0) && !SPD) *textdata++ = 0;
                  else *textdata++ = ColorRamGetColor(((dot >> 4) | colorBank) + colorOffset);
               }

               j += 1;

               // Pixel 2
               if (isendcode && (ret = CheckEndcode(dot & 0xF, 0xF, &code)) > 0)
               {
                  if (DoEndcode(ret, &charAddr, &textdata, w[0], j, 1, 4))
                     break;
               }
               else
               {
                  if (((dot & 0xF) == 0) && !SPD) *textdata++ = 0;
                  else *textdata++ = ColorRamGetColor(((dot & 0xF) | colorBank) + colorOffset);
               }

               j += 1;
               charAddr += 1;
            }
         }
         break;
      }
      case 1:
      {
         // 4 bpp LUT mode
         u32 temp;
         u32 colorLut = cmd.CMDCOLR * 8;
         u16 i;

         for(i = 0;i < h[0];i++)
         {
            u16 j;
            j = 0;
            while(j < w[0])
            {
               dot = T1ReadByte(Vdp1Ram, charAddr & 0x7FFFF);

               if (isendcode && (ret = CheckEndcode(dot >> 4, 0xF, &code)) > 0)
               {
                  if (DoEndcode(ret, &charAddr, &textdata, w[0], j, 0, 4))
                     break;
               }
               else
               {
                  if (((dot >> 4) == 0) && !SPD)
                     *textdata++ = 0;
                  else
                  {
                     temp = T1ReadWord(Vdp1Ram, ((dot >> 4) * 2 + colorLut) & 0x7FFFF);
                     if (temp & 0x8000)
                        *textdata++ = SAT2YAB1(0xFF, temp);
                     else
                        *textdata++ = ColorRamGetColor(temp);
                  }
               }

               j += 1;

               if (isendcode && (ret = CheckEndcode(dot & 0xF, 0xF, &code)) > 0)
               {
                  if (DoEndcode(ret, &charAddr, &textdata, w[0], j, 1, 4))
                     break;
               }
               else
               {
                  if (((dot & 0xF) == 0) && !SPD)
                     *textdata++ = 0;
                  else
                  {
                     temp = T1ReadWord(Vdp1Ram, ((dot & 0xF) * 2 + colorLut) & 0x7FFFF);
                     if (temp & 0x8000)
                        *textdata++ = SAT2YAB1(0xFF, temp);
                     else
                        *textdata++ = ColorRamGetColor(temp);
                  }
               }

               j += 1;

               charAddr += 1;
            }
         }
         break;
      }
      case 2:
      {
         // 8 bpp(64 color) Bank mode
         u32 colorBank = cmd.CMDCOLR;
         u32 colorOffset = (Vdp2Regs->CRAOFB & 0x70) << 4;

         u16 i, j;

         for(i = 0;i < h[0];i++)
         {
            for(j = 0;j < w[0];j++)
            {
               dot = T1ReadByte(Vdp1Ram, charAddr & 0x7FFFF) & 0x3F;
               charAddr++;

               if ((dot == 0) && !SPD) *textdata++ = 0;
               else *textdata++ = ColorRamGetColor((dot | colorBank) + colorOffset);
            }
         }
         break;
      }
      case 3:
      {
         // 8 bpp(128 color) Bank mode
         u32 colorBank = cmd.CMDCOLR;
         u32 colorOffset = (Vdp2Regs->CRAOFB & 0x70) << 4;
         u16 i, j;

         for(i = 0;i < h[0];i++)
         {
            for(j = 0;j < w[0];j++)
            {
               dot = T1ReadByte(Vdp1Ram, charAddr & 0x7FFFF) & 0x7F;
               charAddr++;

               if ((dot == 0) && !SPD) *textdata++ = 0;
               else *textdata++ = ColorRamGetColor((dot | colorBank) + colorOffset);
            }
         }
         break;
      }
      case 4:
      {
         // 8 bpp(256 color) Bank mode
         u32 colorBank = cmd.CMDCOLR;
         u32 colorOffset = (Vdp2Regs->CRAOFB & 0x70) << 4;
         u16 i, j;

         for(i = 0;i < h[0];i++)
         {
            for(j = 0;j < w[0];j++)
            {
               dot = T1ReadByte(Vdp1Ram, charAddr & 0x7FFFF);
               charAddr++;

               if ((dot == 0) && !SPD) *textdata++ = 0;
               else *textdata++ = ColorRamGetColor((dot | colorBank) + colorOffset);
            }
         }
         break;
      }
      case 5:
      {
         // 16 bpp Bank mode
         u16 i, j;

         for(i = 0;i < h[0];i++)
         {
            for(j = 0;j < w[0];j++)
            {
               dot = T1ReadWord(Vdp1Ram, charAddr & 0x7FFFF);

               if (isendcode && (ret = CheckEndcode(dot, 0x7FFF, &code)) > 0)
               {
                  if (DoEndcode(ret, &charAddr, &textdata, w[0], j, 0, 16))
                     break;
               }
               else
               {
                  //if (!(dot & 0x8000) && (Vdp2Regs->SPCTL & 0x20)) printf("mixed mode\n");
                  if (!(dot & 0x8000) && !SPD) *textdata++ = 0;
                  else *textdata++ = SAT2YAB1(0xFF, dot);
               }

               charAddr += 2;
            }
         }
         break;
      }
      default:
         break;
   }

   return texture;
}

//////////////////////////////////////////////////////////////////////////////

void ToggleVDP1(void)
{
   Vdp1External.disptoggle ^= 1;
}

//////////////////////////////////////////////////////////////////////////////
// Dummy Video Interface
//////////////////////////////////////////////////////////////////////////////
int VIDDummyInit(void);
void VIDDummyDeInit(void);
void VIDDummyResize(unsigned int, unsigned int, int);
int VIDDummyIsFullscreen(void);
int VIDDummyVdp1Reset(void);
void VIDDummyVdp1DrawStart(void);
void VIDDummyVdp1DrawEnd(void);
void VIDDummyVdp1NormalSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDDummyVdp1ScaledSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDDummyVdp1DistortedSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDDummyVdp1PolygonDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDDummyVdp1PolylineDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDDummyVdp1LineDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer);
void VIDDummyVdp1UserClipping(u8 * ram, Vdp1 * regs);
void VIDDummyVdp1SystemClipping(u8 * ram, Vdp1 * regs);
void VIDDummyVdp1LocalCoordinate(u8 * ram, Vdp1 * regs);
int VIDDummyVdp2Reset(void);
void VIDDummyVdp2DrawStart(void);
void VIDDummyVdp2DrawEnd(void);
void VIDDummyVdp2DrawScreens(void);
void VIDDummyGetGlSize(int *width, int *height);
void VIDDummVdp1ReadFrameBuffer(u32 type, u32 addr, void * out);
void VIDDummVdp1WriteFrameBuffer(u32 type, u32 addr, u32 val);
void VIDDummyGetNativeResolution(int *width, int * height, int *interlace);
void VIDDummyVdp2DispOff(void);

VideoInterface_struct VIDDummy = {
VIDCORE_DUMMY,
"Dummy Video Interface",
VIDDummyInit,
VIDDummyDeInit,
VIDDummyResize,
VIDDummyIsFullscreen,
VIDDummyVdp1Reset,
VIDDummyVdp1DrawStart,
VIDDummyVdp1DrawEnd,
VIDDummyVdp1NormalSpriteDraw,
VIDDummyVdp1ScaledSpriteDraw,
VIDDummyVdp1DistortedSpriteDraw,
VIDDummyVdp1PolygonDraw,
VIDDummyVdp1PolylineDraw,
VIDDummyVdp1LineDraw,
VIDDummyVdp1UserClipping,
VIDDummyVdp1SystemClipping,
VIDDummyVdp1LocalCoordinate,
VIDDummVdp1ReadFrameBuffer,
VIDDummVdp1WriteFrameBuffer,
VIDDummyVdp2Reset,
VIDDummyVdp2DrawStart,
VIDDummyVdp2DrawEnd,
VIDDummyVdp2DrawScreens,
VIDDummyGetGlSize,
VIDDummyGetNativeResolution,
VIDDummyVdp2DispOff,
};

//////////////////////////////////////////////////////////////////////////////

int VIDDummyInit(void)
{
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyDeInit(void)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyResize(UNUSED unsigned int i, UNUSED unsigned int j, UNUSED int on)
{
}

//////////////////////////////////////////////////////////////////////////////

int VIDDummyIsFullscreen(void)
{
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

int VIDDummyVdp1Reset(void)
{
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1DrawStart(void)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1DrawEnd(void)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1NormalSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1ScaledSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1DistortedSpriteDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1PolygonDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1PolylineDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1LineDraw(u8 * ram, Vdp1 * regs, u8* back_framebuffer)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1UserClipping(u8 * ram, Vdp1 * regs)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1SystemClipping(u8 * ram, Vdp1 * regs)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp1LocalCoordinate(u8 * ram, Vdp1 * regs)
{
}

//////////////////////////////////////////////////////////////////////////////

int VIDDummyVdp2Reset(void)
{
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp2DrawStart(void)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp2DrawEnd(void)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp2DrawScreens(void)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyGetGlSize(int *width, int *height)
{
   *width = 0;
   *height = 0;
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummVdp1ReadFrameBuffer(u32 type, u32 addr, void * out)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummVdp1WriteFrameBuffer(u32 type, u32 addr, u32 val)
{
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyGetNativeResolution(int *width, int * height, int * interlace)
{
   *width = 0;
   *height = 0;
   *interlace = 0;
}

//////////////////////////////////////////////////////////////////////////////

void VIDDummyVdp2DispOff(void)
{
}

//////////////////////////////////////////////////////////////////////////////

void VideoDisableGL(void)
{
   VideoUseGL = 0;
}
