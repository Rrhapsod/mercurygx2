/*  Copyright 2003-2006 Guillaume Duhamel
    Copyright 2005-2006 Theo Berkau
    Copyright 2015 Shinya Miyamoto(devmiyax)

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

/*! \file scu.c
    \brief SCU emulation functions.
*/

#include <stdlib.h>
#include "scu.h"
#include "core/integration/perf.h"
#include "debug.h"
#include "memory.h"
#include "sh2core.h"
#include "yabause.h"
#include "cs0.h"
#include "cs1.h"
#include "cs2.h"
#include "scsp.h"
#include "vdp1.h"
#include "vdp2.h"
#include "ygr.h"
#include "assert.h"
#include <stdarg.h>
#include "scu_dsp_jit.h"

#ifdef OPTIMIZED_DMA
# include "cs2.h"
# include "scsp.h"
# include "vdp1.h"
# include "vdp2.h"
#endif

Scu * ScuRegs;
scudspregs_struct * ScuDsp;
scubp_struct * ScuBP;
static int incFlg[4] = { 0 };
static void ScuTestInterruptMask(void);
struct ScuDspInterface scu_dsp_inf;
void scu_dsp_init();
//////////////////////////////////////////////////////////////////////////////

int ScuInit(void) {
   int i;

   if ((ScuRegs = (Scu *) calloc(1, sizeof(Scu))) == NULL)
      return -1;

   if ((ScuDsp = (scudspregs_struct *) calloc(1, sizeof(scudspregs_struct))) == NULL)
      return -1;

   if ((ScuBP = (scubp_struct *) calloc(1, sizeof(scubp_struct))) == NULL)
      return -1;

   ScuDsp->jmpaddr = 0xFFFFFFFF;

   for (i = 0; i < MAX_BREAKPOINTS; i++)
      ScuBP->codebreakpoint[i].addr = 0xFFFFFFFF;
   ScuBP->numcodebreakpoints = 0;
   ScuBP->BreakpointCallBack=NULL;
   ScuBP->inbreakpoint=0;

#ifdef HAVE_PLAY_JIT
   if (yabsys.use_scu_dsp_jit)
      scu_dsp_jit_init();
   else
      scu_dsp_init();
#else
   scu_dsp_init();
#endif
   
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void ScuDeInit(void) {
   if (ScuRegs)
      free(ScuRegs);
   ScuRegs = NULL;

   if (ScuDsp)
      free(ScuDsp);
   ScuDsp = NULL;

   if (ScuBP)
      free(ScuBP);
   ScuBP = NULL;
}

//////////////////////////////////////////////////////////////////////////////

void ScuReset(void) {
   ScuRegs->D0AD = ScuRegs->D1AD = ScuRegs->D2AD = 0x101;
   ScuRegs->D0EN = ScuRegs->D1EN = ScuRegs->D2EN = 0x0;
   ScuRegs->D0MD = ScuRegs->D1MD = ScuRegs->D2MD = 0x7;
   ScuRegs->DSTP = 0x0;
   ScuRegs->DSTA = 0x0;

   ScuDsp->ProgControlPort.all = 0;
   ScuRegs->PDA = 0x0;

   ScuRegs->T1MD = 0x0;

   ScuRegs->IMS = 0xBFFF;
   ScuRegs->IST = 0x0;

   ScuRegs->AIACK = 0x0;
   ScuRegs->ASR0 = ScuRegs->ASR1 = 0x0;
   ScuRegs->AREF = 0x0;

   ScuRegs->RSEL = 0x0;
   ScuRegs->VER = 0x04; // Looks like all consumer saturn's used at least version 4

   ScuRegs->timer0 = 0;
   ScuRegs->timer1 = 0;

   memset((void *)ScuRegs->interrupts, 0, sizeof(scuinterrupt_struct) * 30);
   ScuRegs->NumberOfInterrupts = 0;
}

//////////////////////////////////////////////////////////////////////////////

#ifdef OPTIMIZED_DMA

// Table of memory types for DMA optimization, in 512k (1<<19 byte) units:
//    0x00 = no special handling
//    0x12 = VDP1/2 RAM (8-bit organized, 16-bit copy unit)
//    0x22 = M68K RAM (16-bit organized, 16-bit copy unit)
//    0x23 = VDP2 color RAM (16-bit organized, 16-bit copy unit)
//    0x24 = SH-2 RAM (16-bit organized, 32-bit copy unit)
static const u8 DMAMemoryType[0x20000000>>19] = {
   [0x00200000>>19] = 0x24,
   [0x00280000>>19] = 0x24,
   [0x05A00000>>19] = 0x22,
   [0x05A80000>>19] = 0x22,
   [0x05C00000>>19] = 0x12,
   [0x05C00000>>19] = 0x12,
   [0x05E00000>>19] = 0x12,
   [0x05E80000>>19] = 0x12,
   [0x05F00000>>19] = 0x23,
   [0x06000000>>19] = 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
                      0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
                      0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
                      0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
                      0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
                      0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
                      0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
                      0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
};

// Function to return the native pointer for an optimized address
#ifdef __GNUC__
__attribute__((always_inline))  // Force it inline for better performance
#endif
static INLINE void *DMAMemoryPointer(u32 address) {
   u32 page = (address & 0x1FF80000) >> 19;
   switch (DMAMemoryType[page]) {
      case 0x12:
         switch (page) {
            case 0x05C00000>>19: return &Vdp1Ram[address & 0x7FFFF];
            case 0x05E00000>>19: // fall through
            case 0x05E80000>>19: return &Vdp2Ram[address & 0x7FFFF];
            default: return NULL;
         }
      case 0x22:
         return &SoundRam[address & 0x7FFFF];
      case 0x23:
         return &Vdp2ColorRam[address & 0xFFF];
      case 0x24:
         if (page == 0x00200000>>19) {
            return &LowWram[address & 0xFFFFF];
         } else {
            return &HighWram[address & 0xFFFFF];
         }
      default:
         return NULL;
   }
}

#endif  // OPTIMIZED_DMA

#ifdef MERCURYGX2_PROBE_PC_TRACE
extern void mgx_probe_dma(int kind, u32 src, u32 dst, u32 count, u32 mode);
#endif
static void DoDMA(u32 ReadAddress, unsigned int ReadAdd,
                  u32 WriteAddress, unsigned int WriteAdd,
                  u32 TransferSize)
{
#ifdef MERCURYGX2_PROBE_PC_TRACE
   mgx_probe_dma(0, ReadAddress, WriteAddress, TransferSize, (ReadAdd << 8) | WriteAdd);
#endif
	LOG("DoDMA src=%08X,dst=%08X,size=%d\n", ReadAddress, WriteAddress, TransferSize);
   if (ReadAdd == 0) {
      // DMA fill

#ifdef OPTIMIZED_DMA
      if (ReadAddress == 0x25818000 && WriteAdd == 4) {
         // Reading from the CD buffer, so optimize if possible.
         if ((WriteAddress & 0x1E000000) == 0x06000000) {
            Cs2RapidCopyT2(&HighWram[WriteAddress & 0xFFFFF], TransferSize/4);
            SH2WriteNotify(WriteAddress, TransferSize);
            return;
         }
         else if ((WriteAddress & 0x1FF00000) == 0x00200000) {
            Cs2RapidCopyT2(&LowWram[WriteAddress & 0xFFFFF], TransferSize/4);
            SH2WriteNotify(WriteAddress, TransferSize);
            return;
         }
      }
#endif

      // Is it a constant source or a register whose value can change from
      // read to read?
      int constant_source = ((ReadAddress & 0x1FF00000) == 0x00200000)
                         || ((ReadAddress & 0x1E000000) == 0x06000000)
                         || ((ReadAddress & 0x1FF00000) == 0x05A00000)
                         || ((ReadAddress & 0x1DF00000) == 0x05C00000);

      if ((WriteAddress & 0x1FFFFFFF) >= 0x5A00000
            && (WriteAddress & 0x1FFFFFFF) < 0x5FF0000) {
         // Fill a 32-bit value in 16-bit units.  We have to be careful to
         // avoid misaligned 32-bit accesses, because some hardware (e.g.
         // PSP) crashes on such accesses.
         if (constant_source) {
            u32 counter = 0;
            u32 val;
            if (ReadAddress & 2) {  // Avoid misaligned access
               val = MappedMemoryReadWordNocache(MSH2, ReadAddress) << 16
                   | MappedMemoryReadWordNocache(MSH2, ReadAddress+2);
            } else {
               val = MappedMemoryReadLongNocache(MSH2, ReadAddress);
            }
            while (counter < TransferSize) {
               MappedMemoryWriteWordNocache(MSH2, WriteAddress, (u16)(val >> 16));
               WriteAddress += WriteAdd;
               MappedMemoryWriteWordNocache(MSH2, WriteAddress, (u16)val);
               WriteAddress += WriteAdd;
               counter += 4;
            }
         } else {
            u32 counter = 0;
            while (counter < TransferSize) {
               u32 tmp = MappedMemoryReadLongNocache(MSH2, ReadAddress);
               MappedMemoryWriteWordNocache(MSH2, WriteAddress, (u16)(tmp >> 16));
               WriteAddress += WriteAdd;
               MappedMemoryWriteWordNocache(MSH2, WriteAddress, (u16)tmp);
               WriteAddress += WriteAdd;
               ReadAddress += ReadAdd;
               counter += 4;
            }
         }
      }
      else {
         // Fill in 32-bit units (always aligned).
         u32 start = WriteAddress;
         if (constant_source) {
            u32 val = MappedMemoryReadLongNocache(MSH2, ReadAddress);
            u32 counter = 0;
            while (counter < TransferSize) {
               MappedMemoryWriteLongNocache(MSH2, WriteAddress, val);
               ReadAddress += ReadAdd;
               WriteAddress += WriteAdd;
               counter += 4;
            }
         } else {
            u32 counter = 0;
            while (counter < TransferSize) {
               MappedMemoryWriteLongNocache(MSH2, WriteAddress,
                                     MappedMemoryReadLongNocache(MSH2, ReadAddress));
               ReadAddress += ReadAdd;
               WriteAddress += WriteAdd;
               counter += 4;
            }
         }
         // Inform the SH-2 core in case it was a write to main RAM.
         SH2WriteNotify(start, WriteAddress - start);
      }

   }

   else {
      // DMA copy

#ifdef OPTIMIZED_DMA
      int source_type = DMAMemoryType[(ReadAddress  & 0x1FF80000) >> 19];
      int dest_type   = DMAMemoryType[(WriteAddress & 0x1FF80000) >> 19];
      if (WriteAdd == ((dest_type & 0x2) ? 2 : 4)) {
         // Writes don't skip any bytes, so use an optimized copy algorithm
         // if possible.
         const u8 *source_ptr = DMAMemoryPointer(ReadAddress);
         u8 *dest_ptr = DMAMemoryPointer(WriteAddress);
# ifdef WORDS_BIGENDIAN
         if ((source_type & 0x30) && (dest_type & 0x30)) {
            // Source and destination are both directly accessible.
            MGX_MEMORY_WRITE(dest_ptr, TransferSize);
            memcpy(dest_ptr, source_ptr, TransferSize);
            if (dest_type == 0x24) {
               SH2WriteNotify(WriteAddress, TransferSize);
            } else if (dest_type == 0x22) {
               M68KWriteNotify(WriteAddress & 0x7FFFF, TransferSize);
            }
            return;
         }
# else  // !WORDS_BIGENDIAN
         if (source_type & dest_type & 0x10) {
            // Source and destination are both 8-bit organized.
            MGX_MEMORY_WRITE(dest_ptr, TransferSize);
            memcpy(dest_ptr, source_ptr, TransferSize);
            return;
         }
         else if (source_type & dest_type & 0x20) {
            // Source and destination are both 16-bit organized.
            MGX_MEMORY_WRITE(dest_ptr, TransferSize);
            memcpy(dest_ptr, source_ptr, TransferSize);
            if (dest_type == 0x24) {
               SH2WriteNotify(WriteAddress, TransferSize);
            } else if (dest_type == 0x22) {
               M68KWriteNotify(WriteAddress & 0x7FFFF, TransferSize);
            }
            return;
         }
         else if ((source_type | dest_type) >> 4 == 0x3) {
            MGX_MEMORY_WRITE(dest_ptr, TransferSize);
            // Need to convert between 8-bit and 16-bit organization.
            if ((ReadAddress | WriteAddress) & 2) {  // Avoid misaligned access
               const u16 *source_16 = (u16 *)source_ptr;
               u16 *dest_16 = (u16 *)dest_ptr;
               u32 counter;
               for (counter = 0; counter < TransferSize-6;
                     counter += 8, source_16 += 4, dest_16 += 4) {
                  // Use "unsigned int" rather than "u16" because some
                  // compilers try too hard to keep the high bits zero,
                  // thus wasting cycles on every iteration.
                  unsigned int val0 = BSWAP16(source_16[0]);
                  unsigned int val1 = BSWAP16(source_16[1]);
                  unsigned int val2 = BSWAP16(source_16[2]);
                  unsigned int val3 = BSWAP16(source_16[3]);
                  dest_16[0] = val0;
                  dest_16[1] = val1;
                  dest_16[2] = val2;
                  dest_16[3] = val3;
               }
               for (; counter < TransferSize;
                     counter += 2, source_16++, dest_16++) {
                  *dest_16 = BSWAP16(*source_16);
               }
            }
            else {  // 32-bit aligned accesses possible
               const u32 *source_32 = (u32 *)source_ptr;
               u32 *dest_32 = (u32 *)dest_ptr;
               u32 counter;
               for (counter = 0; counter < TransferSize-12;
                     counter += 16, source_32 += 4, dest_32 += 4) {
                  u32 val0 = BSWAP16(source_32[0]);
                  u32 val1 = BSWAP16(source_32[1]);
                  u32 val2 = BSWAP16(source_32[2]);
                  u32 val3 = BSWAP16(source_32[3]);
                  dest_32[0] = val0;
                  dest_32[1] = val1;
                  dest_32[2] = val2;
                  dest_32[3] = val3;
               }
               for (; counter < TransferSize;
                     counter += 4, source_32++, dest_32++) {
                  *dest_32 = BSWAP16(*source_32);
               }
            }
            return;
         }
# endif  // WORDS_BIGENDIAN
      }
#endif  // OPTIMIZED_DMA

      if ((WriteAddress & 0x1FFFFFFF) >= 0x5A00000
          && (WriteAddress & 0x1FFFFFFF) < 0x5FF0000) {
         // Copy in 16-bit units, avoiding misaligned accesses.
         u32 counter = 0;
         if (ReadAddress & 2) {  // Avoid misaligned access
            u16 tmp = MappedMemoryReadWordNocache(MSH2, ReadAddress);
            MappedMemoryWriteWordNocache(MSH2, WriteAddress, tmp);
            WriteAddress += WriteAdd;
            ReadAddress += 2;
            counter += 2;
         }
         if (TransferSize >= 3)
         {
            while (counter < TransferSize-2) {
               u32 tmp = MappedMemoryReadLongNocache(MSH2, ReadAddress);
               MappedMemoryWriteWordNocache(MSH2, WriteAddress, (u16)(tmp >> 16));
               WriteAddress += WriteAdd;
               MappedMemoryWriteWordNocache(MSH2, WriteAddress, (u16)tmp);
               WriteAddress += WriteAdd;
               ReadAddress += 4;
               counter += 4;
            }
         }
         if (counter < TransferSize) {
            u16 tmp = MappedMemoryReadWordNocache(MSH2, ReadAddress);
            MappedMemoryWriteWordNocache(MSH2, WriteAddress, tmp);
            WriteAddress += WriteAdd;
            ReadAddress += 2;
            counter += 2;
         }
      }
      else {
         u32 counter = 0;
         u32 start = WriteAddress;
         while (counter < TransferSize) {
            MappedMemoryWriteLongNocache(MSH2, WriteAddress, MappedMemoryReadLongNocache(MSH2, ReadAddress));
            ReadAddress += 4;
            WriteAddress += WriteAdd;
            counter += 4;
         }
         /* Inform the SH-2 core in case it was a write to main RAM */
         SH2WriteNotify(start, WriteAddress - start);
      }

   }  // Fill / copy
}

//////////////////////////////////////

#define DMA_FINISHED 0
#define DMA_WAITING_FACTOR 1
#define DMA_QUEUED 2
#define DMA_ACTIVE 3

#define DMA_TRANSFER_A_TO_B 1
#define DMA_TRANSFER_CPU_TO_B 2
#define DMA_TRANSFER_A_TO_CPU 3
#define DMA_TRANSFER_B_TO_CPU 4
#define DMA_TRANSFER_CPU_TO_A 5
#define DMA_TRANSFER_B_TO_A 6

#define DSP_CPU_BUS 1
#define DSP_B_BUS 2
#define DSP_A_BUS 3

void scu_sort_dma();

struct QueuedDma
{
   u32 read_address;
   u32 write_address;
   u32 count;
   u32 original_count;
   int count_mod_4;
   int status;
   int second_word;
   u32 buffer;
   u32 read_add;
   int add_setting;
   u32 write_add;
   int bus_type;
   int is_indirect;
   int read_addr_update;
   int write_addr_update;
   int starting_factor;
   int level;
   u32 indirect_address;
   int is_last_indirect;
   int is_dsp;
   int dsp_dma_type;
   int dsp_bank;
   int dsp_add;
   u32 dsp_address;
   u8 program_ram_counter;
   u8 dsp_add_setting;
   u32 dsp_orig_count;
   u8 ct;
   int num_written;
   int dsp_bus;
}scu_dma_queue[16] = { 0 };
#ifdef MERCURYGX2_SCU_DMA_DIRECT
const volatile int *const mgx_scu_slot0_status = &scu_dma_queue[0].status; /* memory.c bus-wait wrappers */
#endif

int get_write_add_value(u32 reg_val)
{
   switch (reg_val & 0x7)
   {
   case 0:
      return 0;
   case 1:
      return 2;
   case 2:
      return 4;
   case 3:
      return 8;
   case 4:
      return 16;
   case 5:
      return 32;
   case 6:
      return 64;
   case 7:
      return 128;
   }

   return 0;
}

int scu_active_dma_exists()
{
   int i = 0;
   for (i = 0; i < 16; i++)
   {
      if (scu_dma_queue[i].status == DMA_ACTIVE)
         return 1;
   }

   return 0;
}

#if defined(MERCURYGX2_SCU_BUS_WAIT) || defined(MERCURYGX2_SCU_CBUS_HALT) || defined(MERCURYGX2_SCU_DSP_SYNC)
#define MGX_SCU_OWN_ACCESS 1
static unsigned mgx_scu_dma_finishes; /* DMAs (and DSP DMAs) finished so far */
static int mgx_scu_own_access;        /* the SCU itself (DSP, DMA) is accessing the buses */
#endif
#ifdef MGX_SCU_OWN_ACCESS
static u32 scu_finish_slot0(void);
#endif
#ifdef MERCURYGX2_SCU_CBUS_HALT
int ScuCBusHalt(void);
extern void (*mgx_scu_halt_hook)(void);
extern void (*mgx_scu_charge_hook)(u32 cycles);
extern unsigned long long mgx_scu_cbus_now;
#endif
void dma_finish(struct QueuedDma * dma)
{
#ifdef MGX_SCU_OWN_ACCESS
   ++mgx_scu_dma_finishes;
#endif
   memset(dma, 0, sizeof(struct QueuedDma));

   dma->status = DMA_FINISHED;

   scu_sort_dma();

   if (!scu_active_dma_exists())
   {
      if (scu_dma_queue[0].status == DMA_QUEUED)
         scu_dma_queue[0].status = DMA_ACTIVE;
   }
}

#ifdef MERCURYGX2_SCU_DSTA_LEVELS
/* MercuryGX2 round 99: DSTA level bits as Mednafen (ss/scu.inc, read of
 * 0x7C): bit 4/8/12 is set while a level 0/1/2 DMA is started and not yet
 * finished, bit 16 when level 0 runs together with level 1 or 2, bit 17 when
 * levels 1 and 2 both run. Yabause set the level bit only when the DMA became
 * active at its start; a DMA that waited in the queue behind another one and
 * was activated later by dma_finish ran with the bit clear. Fighters
 * Megamix polls DSTA & 0x10030 after starting the 16 KiB CD data DMA of its
 * intro video, saw it clear, ended the CD transfer early and decoded the
 * rest of each 8-sector block from garbage. The other DSTA bits (DSP, bus
 * access) stay as Yabause keeps them. */
u32 scu_dsta_read(void)
{
   u32 v = ScuRegs->DSTA & ~0x31110u, run = 0;
   int i;
   for (i = 0; i < 16; i++)
   {
      const struct QueuedDma *q = &scu_dma_queue[i];
      if (!q->is_dsp && q->level < 3 && (q->status == DMA_QUEUED || q->status == DMA_ACTIVE))
         run |= 1u << q->level;
   }
   v |= ((run & 1) << 4) | ((run & 2) << 7) | ((run & 4) << 10);
   if ((run & 1) && (run & 6)) v |= 1u << 16;
   if ((run & 6) == 6) v |= 1u << 17;
   return v;
}
#endif

void dma_finished(struct QueuedDma * dma)
{
   if (dma->bus_type == DMA_TRANSFER_A_TO_B)
      ScuRegs->DSTA &= ~0x300000;

   //complete
   switch (dma->level)
   {
   case 0:
      ScuRegs->DSTA &= ~(1 << 4);//clear dma operation flag
      ScuSendLevel0DMAEnd();
      break;
   case 1:
      ScuRegs->DSTA &= ~(1 << 8);
      ScuSendLevel1DMAEnd();
      break;
   case 2:
      ScuRegs->DSTA &= ~(1 << 12);
      ScuSendLevel2DMAEnd();
      break;
   }

   dma_finish(dma);
}

void dma_read_indirect(struct QueuedDma * dma)
{
   u32 address = MappedMemoryReadLongNocache(MSH2, dma->indirect_address + 8);
   dma->original_count = dma->count = MappedMemoryReadLongNocache(MSH2, dma->indirect_address);
   dma->write_address = MappedMemoryReadLongNocache(MSH2, dma->indirect_address + 4);
   dma->read_address = address & (~0x80000000);
   dma->second_word = 0;

   if (address & 0x80000000)
      dma->is_last_indirect = 1;
}

int get_bus_type(u32 src, u32 dst);

void check_dma_finished(struct QueuedDma *dma)
{
   if (dma->count == 0)
   {
      if (dma->is_indirect)
      {
         if (dma->is_last_indirect)
         {
            dma->status = DMA_FINISHED;
            dma_finished(dma);
         }
         else
         {
            dma_read_indirect(dma);
            dma->bus_type = get_bus_type(dma->read_address, dma->write_address);
            dma->indirect_address += 0xC;
         }
      }
      else
      {
         dma_finished(dma);
      }
   }
}

void get_write_add_b(struct QueuedDma * dma)
{
   switch (dma->add_setting)
   {
   case 0:
      break;
   case 1:
         dma->write_address += 2;
      break;
   case 2:
         dma->write_address += 4;
      break;
   case 3:
         dma->write_address += 8;
      break;
   case 4:
         dma->write_address += 16;
      break;
   case 5:
         dma->write_address += 32;
      break;
   case 6:
         dma->write_address += 64;
      break;
   case 7:
         dma->write_address += 128;
      break;
   }
}

void get_write_add_a_to_cpu(struct QueuedDma * dma)
{
   switch (dma->add_setting)
   {
   case 0:
      break;
   case 1:
      if ((dma->num_written % 8) == 0)
         dma->write_address += 4;
      break;
   case 2:
      dma->write_address += 4;
      break;
   case 3:
      dma->write_address += 8;
      break;
   case 4:
      dma->write_address += 16;
      break;
   case 5:
      dma->write_address += 32;
      break;
   case 6:
      dma->write_address += 64;
      break;
   case 7:
      dma->write_address += 128;
      break;
   }
}

int sh2_check_wait(SH2_struct * sh, u32 addr, int size);
void get_add(struct QueuedDma * dma);

void do_writes_b(struct QueuedDma* dma)
{
   if (!dma->second_word)
   {
      dma->buffer = MappedMemoryReadLongNocache(MSH2, dma->read_address);
      MappedMemoryWriteWordNocache(MSH2, dma->write_address, dma->buffer >> 16);
      dma->second_word = 1;
      dma->count -= 2;
      dma->num_written += 2;
      get_write_add_b(dma);
   }
   else
   {
      MappedMemoryWriteWordNocache(MSH2, dma->write_address, dma->buffer & 0xffff);
      dma->read_address += dma->read_add;
      dma->count -= 2;
      dma->num_written += 2;
      dma->second_word = 0;
      get_write_add_b(dma);
   }
}

/* 70 (log only): [0] DSP instructions, [1] ScuExec calls with the DSP
   running, [2] ScuExec calls, [3] DMA slot-0 ticks. */
unsigned long long mgx_scu_counts[4];
/* 70 (log only): fast CPU-to-B DMA words by destination ((address >> 20) & 15:
   0xC VDP1 RAM, 0xE VDP2 RAM, 0xF VDP2 CRAM/regs, 0xA/0xB SCSP...) */
unsigned long long mgx_scu_dma_dst[16];
/* 71 (log only): DSP DMA [0] instructions moved at once, [1] their longs,
   [2] queued (wait state), [3] slot-0 ticks of a DSP DMA, [4] of other DMA,
   [5] slot-0 DSP ticks by source bus: A-bus */
unsigned long long mgx_scu_dsp_dma[6];
void scu_dma_tick_to_b(struct QueuedDma *dma)
{
   if (sh2_check_wait(NULL, dma->read_address, 2))
      return;

   if (dma->count_mod_4 == 0)
   {
      do_writes_b(dma);
   }
   else if (dma->count_mod_4 == 1)
   {
      //this mode will write 0x90 at the end of a dma for some reason
      if ((dma->original_count >= 0x5 ) 
         && (dma->add_setting >= 2 ) && dma->count == 1)
      {
         MappedMemoryWriteByteNocache(MSH2, dma->write_address, (dma->buffer >> 8) & 0xff);
         MappedMemoryWriteByteNocache(MSH2, dma->write_address + 2, 0x90);
         dma->count = 0;
      }
      else if (dma->count == 1 && dma->original_count > 1 && dma->add_setting == 0)
      {
         u8 byte = MappedMemoryReadByteNocache(MSH2, dma->read_address);
         MappedMemoryWriteByteNocache(MSH2, dma->write_address + 2, 0x90);
         dma->count = 0;
      }
      else if (dma->count == 1)
      {
         u8 byte = MappedMemoryReadByteNocache(MSH2, dma->read_address);
         MappedMemoryWriteByteNocache(MSH2, dma->write_address, byte);
         dma->count = 0;
      }
      else
      {
         do_writes_b(dma);
      }
   }
   else if (dma->count_mod_4 == 2)
   {
      if (dma->count == 2)
      {
         u16 word = MappedMemoryReadWordNocache(MSH2, dma->read_address);
         MappedMemoryWriteWordNocache(MSH2, dma->write_address, word);
         dma->count = 0;
      }
      else 
         do_writes_b(dma);
   }
   else if (dma->count_mod_4 == 3)
   {
      if (dma->count == 3 && dma->original_count > 3)
      {
         dma->buffer = MappedMemoryReadLongNocache(MSH2, dma->read_address);
         MappedMemoryWriteWordNocache(MSH2, dma->write_address, dma->buffer >> 16);

         get_write_add_b(dma);

         MappedMemoryWriteByteNocache(MSH2, dma->write_address, (dma->buffer >> 8) & 0xFF);
         dma->count = 0;
      }
      else if (dma->count == 3)
      {
         dma->buffer = MappedMemoryReadLongNocache(MSH2, dma->read_address);
         MappedMemoryWriteWordNocache(MSH2, dma->write_address, dma->buffer >> 16);

         get_write_add_b(dma);

         MappedMemoryWriteByteNocache(MSH2, dma->write_address, (dma->buffer >> 8) & 0xFF);
         dma->count = 0;
      }
      else
      {
         do_writes_b(dma);
      }
   }

   check_dma_finished(dma);
}

void do_writes_a_to_cpu(struct QueuedDma * dma)
{
   if (!dma->second_word)
   {
      dma->buffer = MappedMemoryReadWordNocache(MSH2, dma->read_address) << 16;
      dma->second_word = 1;
      dma->count -= 2;
      dma->num_written += 2;
   }
   else
   {
      dma->buffer |= MappedMemoryReadWordNocache(MSH2, dma->read_address + 2);
      MappedMemoryWriteLongNocache(MSH2, dma->write_address, dma->buffer);
      dma->read_address += dma->read_add;
      dma->count -= 2;
      dma->num_written += 2;
      dma->second_word = 0;
      get_write_add_a_to_cpu(dma);
   }
}

void scu_dma_tick_a_to_cpu(struct QueuedDma *dma)
{
   if (sh2_check_wait(NULL, dma->read_address, 2))
      return;

   if (dma->count_mod_4 == 0)
   {
      do_writes_a_to_cpu(dma);
   }
   else if (dma->count_mod_4 == 1)
   {
      if (dma->count == 1)
      {
         u8 byte = MappedMemoryReadByteNocache(MSH2, dma->read_address);
         MappedMemoryWriteByteNocache(MSH2, dma->write_address, byte);
         dma->count = 0;
      }
      else
      {
         do_writes_a_to_cpu(dma);
      }
   }
   else if (dma->count_mod_4 == 2)
   {
      if (dma->count == 2)
      {
         u16 word = MappedMemoryReadWordNocache(MSH2, dma->read_address);
         MappedMemoryWriteWordNocache(MSH2, dma->write_address, word);
         dma->count = 0;
      }
      else  do_writes_a_to_cpu(dma);
   }
   else if (dma->count_mod_4 == 3)
   {
      if (dma->count == 3)
      {
         dma->buffer = MappedMemoryReadWordNocache(MSH2, dma->read_address) << 16;
         MappedMemoryWriteWordNocache(MSH2, dma->write_address, dma->buffer >> 16);
         dma->buffer |= MappedMemoryReadWordNocache(MSH2, dma->read_address + 2);

         MappedMemoryWriteByteNocache(MSH2, dma->write_address + 2, (dma->buffer >> 8) & 0xFF);
         dma->count = 0;
      }
      else
      {
         do_writes_a_to_cpu(dma);
      }
   }

   check_dma_finished(dma);
}

void swap_dma_queue(int i, int j)
{
   struct QueuedDma temp = scu_dma_queue[i];
   scu_dma_queue[i] = scu_dma_queue[j];
   scu_dma_queue[j] = temp;
}

void scu_sort_dma()
{
   int i = 0;

   //sort active, queued, starting factor, finished
   //statuses are defined in numerical order
   for (i = 0; i < 16; i++)
   {
      int j = 0;
      for (j = 0; j < 16; j++)
      {
         if (scu_dma_queue[i].status > scu_dma_queue[j].status)
         {
            swap_dma_queue(i, j);
         }
      }
   }
}

void scu_dma_tick_32(struct QueuedDma * dma)
{
   u32 src_val = 0;

   if (sh2_check_wait(NULL, dma->read_address, 2))
      return;
   
   src_val = MappedMemoryReadLongNocache(MSH2, dma->read_address);
   MappedMemoryWriteLongNocache(MSH2, dma->write_address, src_val);

   dma->read_address += dma->read_add;
   dma->write_address += dma->write_add;
   dma->count-=4;

   check_dma_finished(dma);
}

int is_a_bus(u32 addr)
{
   addr &= 0xFFFFFFF;

   if (addr >= 0x2000000 && addr <= 0x58FFFFF)
      return 1;

   return 0;
}

int is_b_bus(u32 addr)
{
   addr &= 0xFFFFFFF;

   if (addr >= 0x5A00000 && addr <= 0x5F8011F)
      return 1;

   return 0;
}

int is_cpu_bus(u32 addr)
{
   addr &= 0xFFFFFFF;

   if (is_a_bus(addr))
      return 0;
   if (is_b_bus(addr))
      return 0;

   return 1;
}

int get_bus_type(u32 src, u32 dst)
{
   u8 src_type_a = is_a_bus(src);
   u8 src_type_b = is_b_bus(src);
   u8 src_type_cpu = (src_type_a == 0) && (src_type_b == 0);

   u8 dst_type_a = is_a_bus(dst);
   u8 dst_type_b = is_b_bus(dst);
   u8 dst_type_cpu = (dst_type_a == 0) && (dst_type_b == 0);

   if (src_type_a && dst_type_b)
      return DMA_TRANSFER_A_TO_B;

   if (src_type_cpu && dst_type_b)
      return DMA_TRANSFER_CPU_TO_B;

   if (src_type_a && dst_type_cpu)
      return DMA_TRANSFER_A_TO_CPU;

   if (src_type_b && dst_type_cpu)
      return DMA_TRANSFER_B_TO_CPU;

   if (src_type_cpu && dst_type_a)
      return DMA_TRANSFER_CPU_TO_A;

   if (src_type_b && dst_type_a)
      return DMA_TRANSFER_B_TO_A;

   return 0;
}

void scu_dma_sort_activate(struct QueuedDma *dma)
{
   scu_sort_dma();

   if (!scu_active_dma_exists())
   {
      if (scu_dma_queue[0].status == DMA_QUEUED)
      {
         scu_dma_queue[0].status = DMA_ACTIVE;

         if (scu_dma_queue[0].level == 0)
            ScuRegs->DSTA |= (1 << 4);//set dma operation flag
         else if (scu_dma_queue[0].level == 1)
            ScuRegs->DSTA |= (1 << 8);
         else if (scu_dma_queue[0].level == 2)
            ScuRegs->DSTA |= (1 << 12);

         if (dma->bus_type == DMA_TRANSFER_A_TO_B)
            ScuRegs->DSTA |= 0x300000;
      }
   }
}


void scu_enqueue_dma(struct QueuedDma *dma, 
   u32 read_reg, u32 write_reg, u32 count_reg, u32 add_reg, u32 mode_reg, int level)
{
   memset(dma, 0, sizeof(struct QueuedDma));

   dma->read_address = read_reg;
   dma->indirect_address = dma->write_address = write_reg;
   dma->add_setting = add_reg & 0x7;
   dma->write_add = get_write_add_value(add_reg & 0x7);
   dma->is_indirect = (mode_reg >> 24) & 1;
   dma->read_addr_update = (mode_reg >> 16) & 1;
   dma->write_addr_update = (mode_reg >> 8) & 1;
   dma->starting_factor = mode_reg & 7;
   dma->original_count = dma->count = count_reg;
   dma->level = level;

   if (dma->is_indirect)
      dma_read_indirect(dma);

   dma->count_mod_4 = dma->count % 4;

   if (dma->starting_factor != 7)
      dma->status = DMA_WAITING_FACTOR;//wait for an event
   else
      dma->status = DMA_QUEUED;

   if ((add_reg >> 8) & 1)
      dma->read_add = 4;

   dma->bus_type = get_bus_type(dma->read_address, dma->write_address);

   if (!dma->is_indirect)
   {
      if (dma->level > 0) {
         dma->count &= 0xFFF;

         if (dma->count == 0)
            dma->count = 0x1000;
      }
      else {
         if (dma->count == 0)
            dma->count = 0x100000;
      }
   }

   //sort dmas, if there are queued dmas but none are active
   //then activate one

   scu_dma_sort_activate(dma);
}

#ifdef MERCURYGX2_PROBE_PC_TRACE
extern void mgx_probe_dma(int kind, u32 src, u32 dst, u32 count, u32 mode);
#endif
#ifdef MERCURYGX2_SCU_DMA_BUS_CHECK
/* 108: the SCU reaches only the A-bus (0x02000000-0x058FFFFF), the B-bus
 * (0x05A00000-0x05FBFFFF) and the CPU bus work RAM (0x06000000 up), and a
 * transfer moves data from one bus to another. A start with a source or
 * destination elsewhere (BIOS, SMPC, low work RAM, SCU registers) or both on
 * the same bus transfers nothing and raises the illegal DMA interrupt
 * (Mednafen ss/scu.inc AddressToBus, StartDMATransfer). An indirect start
 * whose table has no bus, or whose first entry is illegal, does nothing
 * (NextIndirect). Deep Fear's movie player starts a level 0 DMA from address
 * 0 to VDP1 RAM: Yabause copied the BIOS reset vectors over the first VDP1
 * command, which then called into an END, and the movies stayed black. */
static int ScuDmaBus(u32 a)
{
   a &= 0x07FFFFFF;
   if (a >= 0x02000000 && a <= 0x058FFFFF) return 0;
   if (a >= 0x05A00000 && a <= 0x05FBFFFF) return 1;
   if (a >= 0x06000000) return 2;
   return -1;
}
static int ScuDmaIllegal(u32 read, u32 write)
{
   const int rb = ScuDmaBus(read), wb = ScuDmaBus(write);
   return rb < 0 || wb < 0 || rb == wb;
}
/* 1: the start transfers nothing (the illegal interrupt is already sent) */
static int ScuDmaStartRefused(u32 read, u32 write, u32 mode)
{
   if (mode & 0x1000000)
   {
      if (ScuDmaBus(write) < 0) return 1;
      return ScuDmaIllegal(MappedMemoryReadLongNocache(MSH2, write + 8) & 0x07FFFFFF, MappedMemoryReadLongNocache(MSH2, write + 4));
   }
   if (ScuDmaIllegal(read, write))
   {
      ScuSendDMAIllegal();
      return 1;
   }
   return 0;
}
#endif
void scu_insert_dma(u32 read_reg, u32 write_reg, u32 count_reg, u32 add_reg, u32 mode_reg, int level)
{
   int i = 0;
#ifdef MERCURYGX2_SCSP_KEYLOG
   { /* diagnosis (round 105): MGX_DMA_LOG=<frame>: SCU DMA starts from that frame on */
     extern unsigned long long mercury_saturn_frames(void); static long from = -2;
     if (from == -2) { const char *e = getenv("MGX_DMA_LOG"); from = e ? atol(e) : -1; }
     if (from >= 0 && (long)mercury_saturn_frames() >= from)
        fprintf(stderr, "SCUDMA f=%llu level=%d read=%08x write=%08x count=%08x add=%08x mode=%08x msh2=%08x\n", mercury_saturn_frames(), level,
           (unsigned)read_reg, (unsigned)write_reg, (unsigned)count_reg, (unsigned)add_reg, (unsigned)mode_reg, (unsigned)MSH2->regs.PC);
   }
#endif
#ifdef MERCURYGX2_PROBE_PC_TRACE
   mgx_probe_dma(3 + level, read_reg, write_reg, count_reg, (add_reg << 8) | (mode_reg & 0xff));
#endif
#ifdef MERCURYGX2_SCU_DMA_BUS_CHECK
   if (ScuDmaStartRefused(read_reg, write_reg, mode_reg))
      return;
#endif
   for (i = 0; i < 16; i++)
   {
      if (scu_dma_queue[i].status == DMA_FINISHED)
      {
         scu_enqueue_dma(&scu_dma_queue[i], read_reg, write_reg, count_reg, add_reg, mode_reg, level);
         break;
      }
   }

   scu_sort_dma();
#ifdef MERCURYGX2_SCU_CBUS_HALT
   if (ScuCBusHalt() && !mgx_scu_own_access)
   {
      if ((scu_dma_queue[0].write_address & 0x0FFFFFFF) < 0x06000000)
      {
         /* it only reads the CPU bus: the SH-2s are halted until it ends, so
            it ends before the next instruction; its time goes to the CPU */
         const u32 n = scu_finish_slot0();
         ++mgx_scu_cbus_now;
         if (mgx_scu_charge_hook)
            mgx_scu_charge_hook(n);
      }
      else if (mgx_scu_halt_hook)
         mgx_scu_halt_hook(); /* it writes work RAM: run by time, the SH-2 stops at the end of its block */
   }
#endif
}

void adjust_ra0_wa0(struct QueuedDma * dma)
{
   scudspregs_struct * sc = ScuDsp;
#ifdef MERCURYGX2_DSP_DMA_REGS
   /* MercuryGX2 79: RA0/WA0 after a DSP DMA as Mednafen (ss/scu.inc DMAInstr):
    * the register holds the address after the last transfer. Data RAM ->
    * external: (1 << add) & ~1 bytes per long (per halfword on the B-bus),
    * WA0 = (end + 2) >> 2; external -> data RAM: 0 or 4 bytes per long on the
    * A-bus/work RAM (add bit 1), 4 on the B-bus, RA0 = end >> 2. Yabause's
    * table added 1 for add 0 (the destination crept 4 bytes per DMA) and
    * fell short for adds of 8 and up. The data moves the same either way.
    * Physical 74/replay: Marvel's DSP wrote past its output area onto the
    * VDP1 command queue pointer (sprite holes, then Seta error 5). */
   {
      const u32 mode = dma->dsp_add_setting & 7, count = dma->dsp_orig_count ? dma->dsp_orig_count : 256;
      const u32 addr = dma->dsp_address & 0x07FFFFFF;
      const int wram = addr >= 0x06000000, bbus = addr >= 0x05A00000 && addr < 0x06000000;
      if (addr < 0x02000000) return; /* no bus: Mednafen leaves the register */
      if (dma->dsp_dma_type == 1 || dma->dsp_dma_type == 3) {
         const u32 amount = bbus ? 4 : ((1u << (mode & 2)) & ~1u);
         sc->RA0 = (addr + count * amount) >> 2;
      } else if (dma->dsp_dma_type == 2 || dma->dsp_dma_type == 4) {
         const u32 amount = (1u << mode) & ~1u;
         sc->WA0 = (addr + count * amount * (bbus ? 2u : 1u) + 2) >> 2;
      }
      (void)wram;
      return;
   }
#endif

   int is_a_bus = ((dma->dsp_address & 0x0F000000) >= 0x02000000 &&
      (dma->dsp_address & 0x0FF00000) <= 0x05800000);

   int is_c_bus = (dma->dsp_address & 0x0F000000) == 0x06000000;

   if (dma->dsp_dma_type == 1 || dma->dsp_dma_type == 3)
   {
      switch (dma->dsp_add_setting)
      {
      case 0:
      case 1:
      case 4:
      case 5:
         sc->RA0 += 1;
         break;
      case 2:
      case 3:
      case 6:
      case 7:
         sc->RA0 += dma->dsp_orig_count;
      default:
         break;
      }
   }
   else if (dma->dsp_dma_type == 2 || dma->dsp_dma_type == 4)
   {
      if (is_c_bus || is_a_bus)
      {
         switch (dma->dsp_add_setting)
         {
         case 0:
            sc->WA0 += 1;
            break;
         case 1:
            if (dma->dsp_orig_count == 1 || dma->dsp_orig_count == 2)
               sc->WA0 += 1;
            else
               sc->WA0 += (dma->dsp_orig_count >> 1) + 1;
            break;
         case 2:
            sc->WA0 += dma->dsp_orig_count;
            break;
         case 3:
            sc->WA0 += (dma->dsp_orig_count * 2) - 1;
            break;
         case 4:
            sc->WA0 += (dma->dsp_orig_count * 4) - 3;
            break;
         case 5:
            sc->WA0 += (dma->dsp_orig_count * 8) - 7;
            break;
         case 6:
            sc->WA0 += (dma->dsp_orig_count * 16) - 15;
            break;
         case 7:
            sc->WA0 += (dma->dsp_orig_count * 32) - 31;
            break;
         default:
            break;
         }
      }
      else
      {
         //b-bus

         switch (dma->dsp_add_setting)
         {
         case 0:
            sc->WA0 += 1;
            break;
         case 1:
            sc->WA0 += dma->dsp_orig_count;
            break;
         case 2:
            sc->WA0 += (dma->dsp_orig_count * 2) - 1;
            break;
         case 3:
            sc->WA0 += (dma->dsp_orig_count * 4) - 3;
            break;
         case 4:
            sc->WA0 += (dma->dsp_orig_count * 8) - 7;
            break;
         case 5:
            sc->WA0 += (dma->dsp_orig_count * 16) - 15;
            break;
         case 6:
            sc->WA0 += (dma->dsp_orig_count * 32) - 31;
            break;
         case 7:
            sc->WA0 += (dma->dsp_orig_count * 64) - 63;
            break;
         default:
            break;
         }
      }
   }
}

void scu_dma_tick_dsp(struct QueuedDma * dma)
{
   scudspregs_struct * sc = ScuDsp;

   if (dma->dsp_dma_type == 1)
   {
      if (sh2_check_wait(NULL, dma->dsp_address, 2))
         return;

      sc->MD[dma->dsp_bank][dma->ct] = MappedMemoryReadLongNocache(MSH2, dma->dsp_address);
      dma->ct++;
      dma->ct &= 0x3F;

      if (dma->dsp_bus == DSP_CPU_BUS || dma->dsp_bus == DSP_A_BUS)
      {
         switch (dma->dsp_add_setting)
         {
         case 0:
         case 1:
         case 4:
         case 5:
            break;
         case 2:
         case 3:
         case 6:
         case 7:
            dma->dsp_address += 4;
            break;
         default:
            break;
         }
      }
      else
         dma->dsp_address += 4;

      dma->count--;
   }
   else if (dma->dsp_dma_type == 2 || dma->dsp_dma_type == 4)
   {
      if (dma->dsp_bus == DSP_A_BUS || dma->dsp_bus == DSP_CPU_BUS)
      {
         u32 Val = sc->MD[dma->dsp_bank][dma->ct];
         MappedMemoryWriteLongNocache(MSH2, dma->dsp_address, Val);

         switch (dma->dsp_add_setting)
         {
         case 0:
            break;
         case 1:
            if (dma->num_written & 1)
               dma->dsp_address += 4;

            dma->num_written++;
            break;
         case 2:
            dma->dsp_address += 4;
            break;
         case 3:
            dma->dsp_address += 8;
            break;
         case 4:
            dma->dsp_address += 16;
            break;
         case 5:
            dma->dsp_address += 32;
            break;
         case 6:
            dma->dsp_address += 64;
            break;
         case 7:
            dma->dsp_address += 128;
            break;
         default:
            break;
         }
      }
      else
      {
         u32 Val = sc->MD[dma->dsp_bank][dma->ct];
         MappedMemoryWriteWordNocache(MSH2, dma->dsp_address, Val >> 16);
         dma->dsp_address += dma->dsp_add << 1;
         MappedMemoryWriteWordNocache(MSH2, dma->dsp_address, Val & 0xffff);
         dma->dsp_address += dma->dsp_add << 1;
      }

      dma->ct++;
      dma->ct &= 0x3F;
      dma->count--;
   }
   else if (dma->dsp_dma_type == 3)
   {
      if (dma->dsp_bank > 3)
      {
         sc->ProgramRam[dma->program_ram_counter++] = MappedMemoryReadLongNocache(MSH2, dma->dsp_address);
         dma->dsp_address += dma->dsp_add << 1;
         dma->count--;
      }
      else
      {
         if (sh2_check_wait(NULL, dma->dsp_address, 2))
            return;

         sc->MD[dma->dsp_bank][dma->ct] = MappedMemoryReadLongNocache(MSH2, dma->dsp_address);
         dma->ct++;
         dma->ct &= 0x3F;

         if (dma->dsp_bus == DSP_CPU_BUS || dma->dsp_bus == DSP_A_BUS)
         {
            switch (dma->dsp_add_setting)
            {
            case 0:
            case 1:
            case 4:
            case 5:
               break;
            case 2:
            case 3:
            case 6:
            case 7:
               dma->dsp_address += 4;
               break;
            default:
               break;
            }
         }
         else
            dma->dsp_address += dma->dsp_add;

         dma->count--;
      }
   }

   if (dma->count == 0)
   {
      ScuRegs->DSTA &= ~1;

      ScuRegs->DSTA &= ~0x700000;

      sc->ProgControlPort.part.T0 = 0;

      dma_finish(dma);
   }
}

void get_write_add_from_b(struct QueuedDma * dma)
{
   switch (dma->add_setting)
   {
   case 0:
      break;
   case 1:
      if ((dma->num_written % 8) == 0)
         dma->write_address += 4;
      break;
   case 2:
      if ((dma->num_written % 4) == 0)
         dma->write_address += 4;
      break;
   case 3:
      if ((dma->num_written % 4) == 0)
         dma->write_address += 8;
      break;
   case 4:
      if ((dma->num_written % 4) == 0)
         dma->write_address += 16;
      break;
   case 5:
      if ((dma->num_written % 4) == 0)
         dma->write_address += 32;
      break;
   case 6:
      if ((dma->num_written % 4) == 0)
         dma->write_address += 64;
      break;
   case 7:
      if ((dma->num_written % 4) == 0)
         dma->write_address += 128;
      break;
   }
}

void do_write_from_b(struct QueuedDma * dma)
{
   if (!dma->second_word)
   {
      dma->buffer = MappedMemoryReadWordNocache(MSH2, dma->read_address) << 16;
      dma->second_word = 1;
      dma->count -= 2;
      dma->num_written += 2;
   }
   else
   {
      dma->buffer |= MappedMemoryReadWordNocache(MSH2, dma->read_address + 2);
      MappedMemoryWriteLongNocache(MSH2, dma->write_address, dma->buffer);
      dma->read_address += 4;
      dma->count -= 2;
      dma->num_written += 2;
      dma->second_word = 0;

      get_write_add_a_to_cpu(dma);
   }
}

void scu_dma_tick_from_b(struct QueuedDma * dma)
{
   if (sh2_check_wait(NULL, dma->read_address, 1))
      return;

   if(dma->count_mod_4 == 0)
   {
      do_write_from_b(dma);
   }
   else if (dma->count_mod_4 == 1)
   {
      if (dma->count == 1)
      {
         u8 byte = MappedMemoryReadByteNocache(MSH2, dma->read_address);
         MappedMemoryWriteByteNocache(MSH2, dma->write_address, byte);
         dma->count = 0;
      }
      else
      {
         do_write_from_b(dma);
      }
   }
   else if (dma->count_mod_4 == 2)
   {
      if (dma->count == 2)
      {
         u16 word = MappedMemoryReadWordNocache(MSH2, dma->read_address);
         MappedMemoryWriteWordNocache(MSH2, dma->write_address, word);
         dma->count = 0;
      }
      else 
         do_write_from_b(dma);
   }
   else if (dma->count_mod_4 == 3)
   {
      if (dma->count == 3)
      {
         u8 byte;
         u16 word = MappedMemoryReadWordNocache(MSH2, dma->read_address);
         MappedMemoryWriteWordNocache(MSH2, dma->write_address, word);

         byte = MappedMemoryReadByteNocache(MSH2, dma->read_address + 2);
         MappedMemoryWriteByteNocache(MSH2, dma->write_address + 2, byte);
         dma->count = 0;
      }
      else
      {
         do_write_from_b(dma);
      }
   }

   check_dma_finished(dma);
}

void scu_dma_tick(struct QueuedDma * dma)
{
   ++mgx_scu_counts[3];
   if (dma->is_dsp) { ++mgx_scu_dsp_dma[3]; if (is_a_bus(dma->read_address) || is_a_bus(dma->write_address)) ++mgx_scu_dsp_dma[5]; }
   else ++mgx_scu_dsp_dma[4];
   if (dma->is_dsp)
      scu_dma_tick_dsp(dma);

   //destination is b-bus
   else if (dma->bus_type == DMA_TRANSFER_CPU_TO_B || dma->bus_type == DMA_TRANSFER_A_TO_B)
      scu_dma_tick_to_b(dma);

   //a -> c , c -> a
   else if (dma->bus_type == DMA_TRANSFER_A_TO_CPU || dma->bus_type == DMA_TRANSFER_CPU_TO_A)
      scu_dma_tick_a_to_cpu(dma);

   //from b-bus
   else if (dma->bus_type == DMA_TRANSFER_B_TO_CPU || dma->bus_type == DMA_TRANSFER_B_TO_A)
      scu_dma_tick_from_b(dma);
   else
      //should not happen
      scu_dma_tick_32(dma);
}

#ifdef MERCURYGX2_SCU_DMA_FAST
/* MercuryGX2: consecutive ticks of a CPU (work RAM/BIOS area) -> B-bus
 * transfer with a count multiple of 4, in one loop. Each iteration is one
 * tick of scu_dma_tick -> scu_dma_tick_to_b -> do_writes_b ->
 * get_write_add_b -> check_dma_finished with the same reads and writes in
 * the same order, through the same per-64KiB handlers that
 * MappedMemory*Nocache uses for areas 0, 1 and 5. Stops before anything
 * else (A-bus read wait, other areas) and at the end of the count, where
 * check_dma_finished runs as before. Returns the ticks done. */
#ifdef MERCURYGX2_SCU_DMA_DIRECT
/* Round 112: the write handler behind the bus-wait wrapper, used while the
 * wrapper's ScuBusWait would return at once (the SCU's own access, or this
 * active non-DSP DMA on the CPU bus: ScuCBusHalt), cached per 64 KiB page. */
extern writewordfunc MgxBwInnerWriteWord(SH2_struct *sh, u32 a);
#define MGX_DMA_WW(sh, w, v) do { \
      if (mgx_scu_own_access || scu_dma_on_cbus(dma)) { \
         if (((w) >> 16) != ww_page) { ww_page = (w) >> 16; ww_func = MgxBwInnerWriteWord((sh), (w)); } \
         ww_func((sh), (w), (v)); \
      } else (sh)->WriteWordList[((w) >> 16) & 0xFFF]((sh), (w), (v)); \
   } while (0)
static int scu_dma_on_cbus(const struct QueuedDma *q);
#else
#define MGX_DMA_WW(sh, w, v) (sh)->WriteWordList[((w) >> 16) & 0xFFF]((sh), (w), (v))
#endif
static u32 scu_dma_fast_b(struct QueuedDma *dma, u32 left)
{
   SH2_struct *sh = MSH2;
   const u32 step = dma->add_setting ? (1u << dma->add_setting) : 0;
   u32 done = 0;
#ifdef MERCURYGX2_SCU_DMA_DIRECT
   u32 ww_page = 0xFFFFFFFFu;
   writewordfunc ww_func = NULL;
#endif
   if (dma->is_dsp || dma->bus_type != DMA_TRANSFER_CPU_TO_B || dma->count_mod_4 != 0)
      return 0;
   while (done < left && dma->count)
   {
      const u32 w = dma->write_address, wa = w >> 29;
      if (!(wa == 0 || wa == 1 || wa == 5)) break;
      if (!dma->second_word)
      {
         const u32 r = dma->read_address, ra = r >> 29;
         if ((r & 0xff00000) == 0x05800000 || !(ra == 0 || ra == 1 || ra == 5)) break;
         dma->buffer = sh->ReadLongList[(r >> 16) & 0xFFF](sh, r);
         MGX_DMA_WW(sh, w, (u16)(dma->buffer >> 16));
         dma->second_word = 1;
      }
      else
      {
         if ((dma->read_address & 0xff00000) == 0x05800000) break; /* tick would wait */
         MGX_DMA_WW(sh, w, (u16)(dma->buffer & 0xffff));
         dma->read_address += dma->read_add;
         dma->second_word = 0;
      }
      ++mgx_scu_dma_dst[(w >> 20) & 15];
      dma->count -= 2;
      dma->num_written += 2;
      dma->write_address += step;
      ++done;
      if (!dma->count) { check_dma_finished(dma); break; }
   }
   return done;
}
#endif
void scu_dma_tick_all(u32 cycles)
{
   int i = 0;
#ifdef MERCURYGX2_SCU_DMA_FAST
   while (i < (int)cycles)
   {
      u32 done;
      if (scu_dma_queue[0].status != DMA_ACTIVE)
         break;
      done = scu_dma_fast_b(&scu_dma_queue[0], cycles - i);
      if (done) { i += done; continue; }
      scu_dma_tick(&scu_dma_queue[0]);
      ++i;
   }
   return;
#endif
   for (i = 0; i < cycles; i++)
   {
#ifdef MERCURYGX2_SCU_DMA_IDLE
      /* Only scu_dma_tick changes the queue. Once slot0 is not active the
         remaining iterations do nothing: stop instead of counting them. */
      if (scu_dma_queue[0].status != DMA_ACTIVE)
         break;
      scu_dma_tick(&scu_dma_queue[0]);
#else
      if (scu_dma_queue[0].status == DMA_ACTIVE)
         scu_dma_tick(&scu_dma_queue[0]);
#endif
   }
}

#ifdef MERCURYGX2_SCU_BUS_WAIT
/* MercuryGX2 round 99: an SH-2 access to the A-bus (0x02000000-0x058FFFFF)
 * or the B-bus (0x05A00000-0x05FBFFFF) while an SCU DMA runs waits for the
 * bus: the running DMA finishes first, as Mednafen does (ss/scu.inc,
 * CheckForceDMAFinish in SCU_FromSH2_BusRW_DB). memory.c installs this
 * check in front of those areas of both SH-2 maps. Accesses made by the SCU
 * itself (DMA ticks, the DSP and its DMA, inside ScuExec) do not wait. Only
 * the DMA in slot 0 is finished, as Mednafen finishes one level; a DMA queued
 * behind it starts and runs by time as before.
 * Fighters Megamix starts a 16 KiB DMA from the CD data port, clears its
 * cache for the destination and sends the CD "end data transfer" command:
 * on the Saturn that command write waits for the DMA, in Yabause it ended
 * the transfer with 2420 bytes still unread, and the intro video decoded
 * the rest of each 8-sector block from garbage. */
unsigned long long mgx_scu_bus_waits;
void ScuBusWait(void)
{
   if (scu_dma_queue[0].status != DMA_ACTIVE || scu_dma_queue[0].is_dsp || mgx_scu_own_access)
      return;
#ifdef MERCURYGX2_SCU_CBUS_HALT
   /* a DMA on the CPU bus halts the SH-2s instead (ScuCBusHalt); the one
      left active here writes work RAM, which can hold the generated code
      being executed, so it is not run inside an SH-2 access */
   if (ScuCBusHalt())
      return;
#endif
   ++mgx_scu_bus_waits;
   scu_finish_slot0();
}
#endif
#ifdef MGX_SCU_OWN_ACCESS
/* Runs the DMA in slot 0 to its end (the SCU's own accesses); returns the
 * cycles it took, one per tick as in ScuExec. */
static u32 scu_finish_slot0(void)
{
   unsigned f;
   u32 guard = 0;
   mgx_scu_own_access = 1;
   f = mgx_scu_dma_finishes;
   while (scu_dma_queue[0].status == DMA_ACTIVE && f == mgx_scu_dma_finishes && guard < 0x400000)
   {
#ifdef MERCURYGX2_SCU_DMA_FAST
      u32 k = scu_dma_fast_b(&scu_dma_queue[0], 0x400000 - guard);
      if (k) {guard += k;continue;}
#endif
      scu_dma_tick(&scu_dma_queue[0]);
      ++guard;
   }
   mgx_scu_own_access = 0;
   return guard;
}
#endif

#ifdef MERCURYGX2_SCU_CBUS_HALT
/* MercuryGX2 round 99: while the running SCU DMA reads or writes the CPU bus
 * (high work RAM, 0x06000000 and up), both SH-2s are halted until it ends,
 * as Mednafen does (ss/scu.inc RecalcDMAHalt: WriteBus == 2 or a C-bus read
 * sets SH7095_SetExtHalt on both CPUs). Since no SH-2 instruction runs
 * before such a DMA ends, a DMA that only reads the CPU bus is run to its end
 * by the SH-2 write that starts it (scu_insert_dma), its cycles charged to
 * that CPU (mgx_scu_charge_hook). One that writes work RAM is not run inside
 * an SH-2 access (work RAM can hold the generated code being executed): the
 * SH-2 core asks ScuCBusHalt() at the start of each slice and skips the
 * slice while it returns 1, the DMA runs by time in ScuExec as before, and
 * mgx_scu_halt_hook ends the starting SH-2's slice at the end of its block.
 * Marvel Super Heroes vs. Street Fighter builds each 16x16 sprite tile in a
 * work RAM buffer that overlaps the previous one by all but 8 bytes and
 * starts a 128-byte DMA of it to VDP1 RAM; in Yabause the DMA advanced only
 * after the SH-2 slice, the CPU had already written the next tile over the
 * buffer, and Zangief's chest tiles reached VDP1 RAM half empty (dark bars).
 * Fighters Megamix's CD data DMA to work RAM ended after the game had sent
 * "end data transfer" (see ScuBusWait). */
unsigned long long mgx_scu_cbus_halts, mgx_scu_cbus_now;
void (*mgx_scu_halt_hook)(void);
void (*mgx_scu_charge_hook)(u32 cycles);
static int scu_dma_on_cbus(const struct QueuedDma *q)
{
   return ((q->read_address & 0x0FFFFFFF) >= 0x06000000) || ((q->write_address & 0x0FFFFFFF) >= 0x06000000);
}
int ScuCBusHalt(void)
{
   return scu_dma_queue[0].status == DMA_ACTIVE && !scu_dma_queue[0].is_dsp && scu_dma_on_cbus(&scu_dma_queue[0]);
}
#endif

static void FASTCALL ScuDMA(scudmainfo_struct *dmainfo) {
   u8 ReadAdd, WriteAdd;

#ifdef MERCURYGX2_SCU_DMA_BUS_CHECK
   if (ScuDmaStartRefused(dmainfo->ReadAddress, dmainfo->WriteAddress, dmainfo->ModeAddressUpdate))
      return;
#endif

   if (dmainfo->AddValue & 0x100)
      ReadAdd = 4;
   else
      ReadAdd = 0;

   switch(dmainfo->AddValue & 0x7) {
      case 0x0:
         WriteAdd = 0;
         break;
      case 0x1:
         WriteAdd = 2;
         break;
      case 0x2:
         WriteAdd = 4;
         break;
      case 0x3:
         WriteAdd = 8;
         break;
      case 0x4:
         WriteAdd = 16;
         break;
      case 0x5:
         WriteAdd = 32;
         break;
      case 0x6:
         WriteAdd = 64;
         break;
      case 0x7:
         WriteAdd = 128;
         break;
      default:
         WriteAdd = 0;
         break;
   }

   if (dmainfo->ModeAddressUpdate & 0x1000000) {
      // Indirect DMA

      for (;;) {
         u32 ThisTransferSize = MappedMemoryReadLongNocache(MSH2,dmainfo->WriteAddress);
         u32 ThisWriteAddress = MappedMemoryReadLongNocache(MSH2, dmainfo->WriteAddress + 4);
         u32 ThisReadAddress  = MappedMemoryReadLongNocache(MSH2, dmainfo->WriteAddress + 8);

         //LOG("SCU Indirect DMA: src %08x, dst %08x, size = %08x\n", ThisReadAddress, ThisWriteAddress, ThisTransferSize);
         DoDMA(ThisReadAddress & 0x7FFFFFFF, ReadAdd, ThisWriteAddress,
               WriteAdd, ThisTransferSize);

         if (ThisReadAddress & 0x80000000)
            break;

         dmainfo->WriteAddress+= 0xC;
      }

      switch(dmainfo->mode) {
         case 0:
            ScuSendLevel0DMAEnd();
            break;
         case 1:
            ScuSendLevel1DMAEnd();
            break;
         case 2:
            ScuSendLevel2DMAEnd();
            break;
      }
   }
   else {
      // Direct DMA

      if (dmainfo->mode > 0) {
         dmainfo->TransferNumber &= 0xFFF;

         if (dmainfo->TransferNumber == 0)
            dmainfo->TransferNumber = 0x1000;
      }
      else {
         if (dmainfo->TransferNumber == 0)
            dmainfo->TransferNumber = 0x100000;
      }

      DoDMA(dmainfo->ReadAddress, ReadAdd, dmainfo->WriteAddress, WriteAdd,
            dmainfo->TransferNumber);

      switch(dmainfo->mode) {
         case 0:
            ScuSendLevel0DMAEnd();
            break;
         case 1:
            ScuSendLevel1DMAEnd();
            break;
         case 2:
            ScuSendLevel2DMAEnd();
            break;
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

static u32 readgensrc(u8 num)
{
   u32 val;

   if( num <= 7  ){
	   incFlg[(num & 0x3)] |= ((num >> 2) & 0x01);
	   return ScuDsp->MD[(num & 0x3)][ScuDsp->CT[(num & 0x3)]];
   }else{
	  if( num == 0x9)  // ALL
		  return (u32)ScuDsp->ALU.part.L;
	  else if( num == 0xA ) // ALH
		  return (u32)((ScuDsp->ALU.all & (u64)(0x0000ffffffff0000))  >> 16);
   }
#if 0
   switch(num) {
      case 0x0: // M0
         return ScuDsp->MD[0][ScuDsp->CT[0]];
      case 0x1: // M1
         return ScuDsp->MD[1][ScuDsp->CT[1]];
      case 0x2: // M2
         return ScuDsp->MD[2][ScuDsp->CT[2]];
      case 0x3: // M3
         return ScuDsp->MD[3][ScuDsp->CT[3]];
      case 0x4: // MC0
         val = ScuDsp->MD[0][ScuDsp->CT[0]];
         incFlg[0] = 1;
         return val;
      case 0x5: // MC1
         val = ScuDsp->MD[1][ScuDsp->CT[1]];
         incFlg[1] = 1;
         return val;
      case 0x6: // MC2
         val = ScuDsp->MD[2][ScuDsp->CT[2]];
         incFlg[2] = 1;
         return val;
      case 0x7: // MC3
         val = ScuDsp->MD[3][ScuDsp->CT[3]];
         incFlg[3] = 1;
         return val;
      case 0x9: // ALL
         return (u32)ScuDsp->ALU.part.L;
      case 0xA: // ALH
         return (u32)((ScuDsp->ALU.all & (u64)(0x0000ffffffff0000))  >> 16);
      default: break;
   }
#endif
   return 0;
}

//////////////////////////////////////////////////////////////////////////////

#ifdef MERCURYGX2_DEBUG_WRAM_WATCH
static void mgx_dsp_wa0_debug(const char *how, u32 val)
{
   static u32 w = 1;static int dumped;
   if (w == 1) { const char *e = getenv("MGX_WRAM_WATCH"); w = e ? (u32)strtoul(e, NULL, 16) & 0x07FFFFFC : 0; }
   {  static u32 lo = 1, hi;
      if (lo == 1) { const char *r = getenv("MGX_DSP_RANGE"); lo = hi = 0; if (r) { char *e; lo = (u32)strtoul(r, &e, 16); if (*e == ':') hi = (u32)strtoul(e + 1, NULL, 16); } }
      const u32 a = (val << 2) & 0x07FFFFFF;
      if (!(hi && a >= lo && a < hi) && (!w || a + 64 < w || a > w)) return;
   }
   fprintf(stderr, "DSPWA0 %s val=%08x addr=%08x dsp_pc=%02x CT=%u,%u,%u,%u RA0=%08x\n", how, (unsigned)val, (unsigned)((val << 2) & 0x07FFFFFF),
      (unsigned)ScuDsp->PC, ScuDsp->CT[0], ScuDsp->CT[1], ScuDsp->CT[2], ScuDsp->CT[3], (unsigned)ScuDsp->RA0);
   if (!dumped++) {
      int k, b;
      for (k = 0; k < 256; k += 4) fprintf(stderr, "DSPPROG %02x %08x %08x %08x %08x\n", k, (unsigned)ScuDsp->ProgramRam[k], (unsigned)ScuDsp->ProgramRam[k+1], (unsigned)ScuDsp->ProgramRam[k+2], (unsigned)ScuDsp->ProgramRam[k+3]);
      for (b = 0; b < 4; ++b) for (k = 0; k < 64; k += 8) fprintf(stderr, "DSPMD %u %02x %08x %08x %08x %08x %08x %08x %08x %08x\n", b, k,
         (unsigned)ScuDsp->MD[b][k], (unsigned)ScuDsp->MD[b][k+1], (unsigned)ScuDsp->MD[b][k+2], (unsigned)ScuDsp->MD[b][k+3],
         (unsigned)ScuDsp->MD[b][k+4], (unsigned)ScuDsp->MD[b][k+5], (unsigned)ScuDsp->MD[b][k+6], (unsigned)ScuDsp->MD[b][k+7]);
   }
}
#define MGX_WA0_DEBUG(how, v) mgx_dsp_wa0_debug((how), (v))
#else
#define MGX_WA0_DEBUG(how, v) ((void)0)
#endif
static void writed1busdest(u8 num, u32 val)
{
   switch(num) { 
      case 0x0:
          ScuDsp->MD[0][ScuDsp->CT[0]] = val;
          ScuDsp->CT[0]++;
          ScuDsp->CT[0] &= 0x3f;
          return;
      case 0x1:
          ScuDsp->MD[1][ScuDsp->CT[1]] = val;
          ScuDsp->CT[1]++;
          ScuDsp->CT[1] &= 0x3f;
          return;
      case 0x2:
          ScuDsp->MD[2][ScuDsp->CT[2]] = val;
          ScuDsp->CT[2]++;
          ScuDsp->CT[2] &= 0x3f;
          return;
      case 0x3:
          ScuDsp->MD[3][ScuDsp->CT[3]] = val;
          ScuDsp->CT[3]++;
          ScuDsp->CT[3] &= 0x3f;
          return;
      case 0x4:
          ScuDsp->RX = val;
          return;
      case 0x5:
          ScuDsp->P.all = (signed)val;
          return;
      case 0x6:
          ScuDsp->RA0 = val;
          return;
      case 0x7:
          MGX_WA0_DEBUG("d1bus", val);ScuDsp->WA0 = val;
          return;
      case 0xA:
          ScuDsp->LOP = (u16)val;
          return;
      case 0xB:
          ScuDsp->TOP = (u8)val;
          return;
      case 0xC:
          ScuDsp->CT[0] = (u8)val;
          return;
      case 0xD:
          ScuDsp->CT[1] = (u8)val;
          return;
      case 0xE:
          ScuDsp->CT[2] = (u8)val;
          return;
      case 0xF:
          ScuDsp->CT[3] = (u8)val;
          return;
      default: break;
   }
}

//////////////////////////////////////////////////////////////////////////////

static void writeloadimdest(u8 num, u32 val)
{
   switch(num) { 
      case 0x0: // MC0
          ScuDsp->MD[0][ScuDsp->CT[0]] = val;
          ScuDsp->CT[0]++;
          ScuDsp->CT[0] &= 0x3f;
          return;
      case 0x1: // MC1
          ScuDsp->MD[1][ScuDsp->CT[1]] = val;
          ScuDsp->CT[1]++;
          ScuDsp->CT[1] &= 0x3f;
          return;
      case 0x2: // MC2
          ScuDsp->MD[2][ScuDsp->CT[2]] = val;
          ScuDsp->CT[2]++;
          ScuDsp->CT[2] &= 0x3f;
          return;
      case 0x3: // MC3
          ScuDsp->MD[3][ScuDsp->CT[3]] = val;
          ScuDsp->CT[3]++;
          ScuDsp->CT[3] &= 0x3f;
          return;
      case 0x4: // RX
          ScuDsp->RX = val;
          return;
      case 0x5: // PL
          ScuDsp->P.all = (s64)val;
          return;
      case 0x6: // RA0
          val = (val & 0x1FFFFFF);
          ScuDsp->RA0 = val;
          return;
      case 0x7: // WA0
          val = (val & 0x1FFFFFF);
          MGX_WA0_DEBUG("mvi", val);ScuDsp->WA0 = val;
          return;
      case 0xA: // LOP
          ScuDsp->LOP = (u16)val;
          return;
      case 0xC: // PC->TOP, PC
          ScuDsp->TOP = ScuDsp->PC+1;
          ScuDsp->jmpaddr = val;
          ScuDsp->delayed = 0;
          return;
      default: break;
   }
}

//////////////////////////////////////////////////////////////////////////////

static u32 readdmasrc(u8 num, u8 add)
{
   u32 val;

   switch(num) {
      case 0x0: // M0
         val = ScuDsp->MD[0][ScuDsp->CT[0]];
         ScuDsp->CT[0]+=add;
         return val;
      case 0x1: // M1
         val = ScuDsp->MD[1][ScuDsp->CT[1]];
         ScuDsp->CT[1]+=add;
         return val;
      case 0x2: // M2
         val = ScuDsp->MD[2][ScuDsp->CT[2]];
         ScuDsp->CT[2]+=add;
         return val;
      case 0x3: // M3
         val = ScuDsp->MD[3][ScuDsp->CT[3]];
         ScuDsp->CT[3]+=add;
         return val;
      default: break;
   }

   return 0;
}

int dsp_get_bus(u32 addr)
{
   if (is_a_bus(addr))
      return DSP_A_BUS;

   if (is_b_bus(addr))
      return DSP_B_BUS;

   return DSP_CPU_BUS;
}


#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
/* MercuryGX2: DSP DMA as Mednafen (ss/scu.inc DMAInstr): the data moves when
 * the DSP executes the DMA instruction, and only the T0 (DMA busy) flag
 * stays set for the transfer time, 2 DSP cycles per long. Yabause's timed
 * mode queued the transfer behind the other SCU DMA levels, so the DSP read
 * (or wrote) work RAM much later than the instruction. */
static u32 mgx_dsp_t0;
static int mgx_dsp_dma_now(void) {
#ifdef MERCURYGX2_PROBE_PC_TRACE
   static int v=-1;if(v<0) {const char *e=getenv("MGX_DSP_DMA_NOW");v=e?atoi(e):1;}return v;
#else
   return 1;
#endif
}
#define MGX_DSP_TIMED (yabsys.use_scu_dma_timing) /* immediate execution happens in scu_insert_dsp_dma */
#define MGX_DSP_T0_SET(sc,longs) do { if (mgx_dsp_dma_now() && (longs)) {(sc)->ProgControlPort.part.T0 = 1; mgx_dsp_t0 = 2u * (u32)(longs);} else (sc)->ProgControlPort.part.T0 = 0; } while (0)
static INLINE void mgx_dsp_t0_tick(u32 n) {
   if (mgx_dsp_t0) { if (mgx_dsp_t0 <= n) {mgx_dsp_t0 = 0; ScuDsp->ProgControlPort.part.T0 = 0;} else mgx_dsp_t0 -= n; }
}
/* Mednafen (ss/scu.inc): T0 follows system time whether or not the DSP runs
 * (T0_Until advances in SCU_UpdateDSP), and a DMA instruction issued while
 * T0 is set waits for it (CycleCounter = T0_Until) before moving data. */
static INLINE int mgx_dsp_is_dma(u32 instruction) {return (instruction >> 30) == 3 && ((instruction >> 28) & 0xF) == 0xC;}
#else
#define MGX_DSP_TIMED (yabsys.use_scu_dma_timing)
#endif
void scu_insert_dsp_dma(struct QueuedDma *dma)
{
   int i = 0;
   if (dma->count == 0)
      dma->count = dma->dsp_orig_count = 256;
#ifdef MERCURYGX2_DEBUG_WRAM_WATCH
   {  /* diagnosis only: DSP DMAs whose range covers MGX_WRAM_WATCH */
      static u32 w = 1;
      if (w == 1) { const char *e = getenv("MGX_WRAM_WATCH"); w = e ? (u32)strtoul(e, NULL, 16) & 0x07FFFFFC : 0; }
      const u32 a = dma->dsp_address & 0x07FFFFFF, span = dma->count * 4 * (dma->dsp_add_setting > 2 ? (1u << (dma->dsp_add_setting - 2)) : 1);
      static u32 lo = 1, hi;
      if (lo == 1) { const char *r = getenv("MGX_DSP_RANGE"); lo = hi = 0; if (r) { char *e; lo = (u32)strtoul(r, &e, 16); if (*e == ':') hi = (u32)strtoul(e + 1, NULL, 16); } }
      if ((w && w >= a && w < a + span + 4) || (hi && a >= lo && a < hi))
         fprintf(stderr, "DSPDMA type=%u bank=%u addr=%08x count=%u add=%u dsp_pc=%02x RA0=%08x WA0=%08x CT=%u,%u,%u,%u\n", (unsigned)dma->dsp_dma_type,
            (unsigned)dma->dsp_bank, (unsigned)a, (unsigned)dma->count, (unsigned)dma->dsp_add_setting, (unsigned)ScuDsp->PC,
            (unsigned)ScuDsp->RA0, (unsigned)ScuDsp->WA0, ScuDsp->CT[0], ScuDsp->CT[1], ScuDsp->CT[2], ScuDsp->CT[3]);
   }
#endif
   dma->dsp_bus = dsp_get_bus(dma->dsp_address);

   ScuRegs->DSTA |= 1;

   dma->ct = ScuDsp->CT[dma->dsp_bank];

   //count is added instantly for both reads and writes
   ScuDsp->CT[dma->dsp_bank] += dma->count;
   ScuDsp->CT[dma->dsp_bank] &= 0x3f;

#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
   if (mgx_dsp_dma_now())
   {
      /* The same timed transfer code, run to the end now (Mednafen moves the
       * data at the DMA instruction); T0 then stays busy for the transfer
       * time. An A-bus wait falls back to the queue as before. */
      struct QueuedDma d = *dma;
      const u32 longs = d.count;
      unsigned guard = 4096;
      d.status = DMA_ACTIVE;
      while (d.count && guard--)
      {
         const u32 before = d.count;
         scu_dma_tick_dsp(&d);
         if (d.count == before) break; /* wait state: queue it */
      }
      if (!d.count || d.status == DMA_FINISHED)
      {
         ++mgx_scu_dsp_dma[0]; mgx_scu_dsp_dma[1] += longs;
         ScuDsp->ProgControlPort.part.T0 = 1;
         mgx_dsp_t0 = 2u * longs;
         return;
      }
      *dma = d;
      ++mgx_scu_dsp_dma[2];
   }
#endif
   for (i = 0; i < 16; i++)
   {
      if (scu_dma_queue[i].status == DMA_FINISHED)
      {
         scu_dma_queue[i] = *dma;
         break;
      }
   }

   scu_dma_sort_activate(dma);
}

void set_dsta(u32 addr)
{
   if (is_a_bus(addr))
      ScuRegs->DSTA |= 0x500000;
   else if (is_b_bus(addr))
      ScuRegs->DSTA |= 0x600000;
}


void dsp_dma01(scudspregs_struct *sc, u32 inst)
{
    u32 imm = ((inst & 0xFF));
    u8  sel = ((inst >> 8) & 0x03);
    u8  add;
    u8  addr = sc->CT[sel];
    u32 i;
	u32 abus_check;

    switch (((inst >> 15) & 0x07))
    {
    case 0: add = 0; break;
    case 1: add = 1; break;
    case 2: add = 2; break;
    case 3: add = 4; break;
    case 4: add = 8; break;
    case 5: add = 16; break;
    case 6: add = 32; break;
    case 7: add = 64; break;
    }

    if (MGX_DSP_TIMED)
    {
       struct QueuedDma my_dma = { 0 };
       struct QueuedDma * dma = &my_dma;

       dma->is_dsp = 1;
       dma->dsp_dma_type = 1;
       dma->dsp_add = add;
       dma->dsp_add_setting = (inst >> 15) & 0x07;
       dma->dsp_bank = sel;
       dma->count = dma->dsp_orig_count = imm;
       dma->dsp_address = sc->RA0 << 2;
       dma->status = DMA_QUEUED;
       dma->level = 3;

       set_dsta(sc->RA0 << 2);

       if (((inst >> 11) & 0x0F) != 0x08)
          adjust_ra0_wa0(dma);

       scu_insert_dsp_dma(&my_dma);
       sc->ProgControlPort.part.T0 = 1;
       return;
    }

	//LOG("DSP DMA01 addr=%08X cnt= %d add = %d\n", (sc->RA0 << 2), imm, add );

	// is A-Bus?
	abus_check = ((sc->RA0 << 2) & 0x0FF00000);
	if (abus_check >= 0x02000000 && abus_check < 0x05900000){
		if (add > 1){
			add = 1;
		}

		for (i = 0; i < imm; i++)
		{
            sc->MD[sel][sc->CT[sel]] = MappedMemoryReadLongNocache(MSH2, (sc->RA0 << 2));
			sc->CT[sel]++;
			sc->CT[sel] &= 0x3F;
			sc->RA0 += add;
			
		}
	}
	else{
		for (i = 0; i < imm ; i++)
		{
            sc->MD[sel][sc->CT[sel]] = MappedMemoryReadLongNocache(MSH2, (sc->RA0 << 2));
			sc->CT[sel]++;
			sc->CT[sel] &= 0x3F;
			sc->RA0 += (add>>1);
		}
	}

    #ifdef MERCURYGX2_SCU_DSP_DMA_NOW
    MGX_DSP_T0_SET(sc, imm);
#else
    sc->ProgControlPort.part.T0 = 0;
#endif
}

void dsp_dma02(scudspregs_struct *sc, u32 inst)
{
    u32 imm = ((inst & 0xFF));      
    u8  sel = ((inst >> 8) & 0x03); 
    u8  addr = sc->CT[sel];             
    u8  add;
    u32 i;

    switch (((inst >> 15) & 0x07))
    {
    case 0: add = 0; break;
    case 1: add = 1; break;
    case 2: add = 2; break;
    case 3: add = 4; break;
    case 4: add = 8; break;
    case 5: add = 16; break;
    case 6: add = 32; break;
    case 7: add = 64; break;
    }

    if (MGX_DSP_TIMED)
    {
       struct QueuedDma dma = { 0 };

       dma.is_dsp = 1;
       dma.dsp_dma_type = 2;
       dma.dsp_add = add;
       dma.dsp_bank = sel;
       dma.dsp_add_setting = (inst >> 15) & 0x07;
       dma.count = dma.dsp_orig_count = imm;
       dma.dsp_address = sc->WA0 << 2;
       dma.status = DMA_QUEUED;
       dma.level = 3;

       if (((inst >> 10) & 0x1F) != 0x14)
          adjust_ra0_wa0(&dma);

       set_dsta(sc->WA0 << 2);

       scu_insert_dsp_dma(&dma);
       sc->ProgControlPort.part.T0 = 1;
       return;
    }

    if (add != 1)
    {
       for (i = 0; i < imm; i++)
       {
          u32 Val = sc->MD[sel][sc->CT[sel]];
          u32 Adr = (sc->WA0 << 2);
          //LOG("SCU DSP DMA02 D:%08x V:%08x", Adr, Val);
          MappedMemoryWriteLongNocache(MSH2, Adr, Val);
          sc->CT[sel]++;
          sc->WA0 += add >> 1;
          sc->CT[sel] &= 0x3F;
       }
    }
    else {

       for (i = 0; i < imm; i++)
       {
          u32 Val = sc->MD[sel][sc->CT[sel]];
          u32 Adr = (sc->WA0 << 2);

          MappedMemoryWriteLongNocache(MSH2, Adr, Val);
          sc->CT[sel]++;
          sc->CT[sel] &= 0x3F;
          sc->WA0 += 1;
       }

    }
    #ifdef MERCURYGX2_SCU_DSP_DMA_NOW
    MGX_DSP_T0_SET(sc, imm);
#else
    sc->ProgControlPort.part.T0 = 0;
#endif
}

void determine_a_bus_add(struct QueuedDma* dma, u32 inst)
{
   if ((is_a_bus(dma->dsp_address)))
   {
      if (((inst >> 15) & 0x01) == 0)
         dma->dsp_add = 0;
   }
}

void dsp_dma03(scudspregs_struct *sc, u32 inst)
{
   u32 Counter = 0;
   u32 i;
	int add;
	int sel;
	u32 abus_check;

   switch ((inst & 0x7))
   {
   case 0x00: Counter = sc->MD[0][sc->CT[0]]; break;
   case 0x01: Counter = sc->MD[1][sc->CT[1]]; break;
   case 0x02: Counter = sc->MD[2][sc->CT[2]]; break;
   case 0x03: Counter = sc->MD[3][sc->CT[3]]; break;
   case 0x04: Counter = sc->MD[0][sc->CT[0]]; ScuDsp->CT[0]++; break;
   case 0x05: Counter = sc->MD[1][sc->CT[1]]; ScuDsp->CT[1]++; break;
   case 0x06: Counter = sc->MD[2][sc->CT[2]]; ScuDsp->CT[2]++; break;
   case 0x07: Counter = sc->MD[3][sc->CT[3]]; ScuDsp->CT[3]++; break;
   }

	switch (((inst >> 15) & 0x07))
	{
	case 0: add = 0; break;
	case 1: add = 1; break;
	case 2: add = 2; break;
	case 3: add = 4; break;
	case 4: add = 8; break;
	case 5: add = 16; break;
	case 6: add = 32; break;
	case 7: add = 64; break;
	}
	
	sel = (inst >> 8) & 0x3;

	//LOG("DSP DMA03 addr=%08X cnt= %d add = %d\n", (sc->RA0 << 2), Counter, add);

	abus_check = ((sc->RA0 << 2) & 0x0FF00000);
	if (abus_check >= 0x02000000 && abus_check < 0x05900000){
		if (add > 1){
			add = 1;
		}
		for (i = 0; i < Counter; i++)
		{
			sc->MD[sel][sc->CT[sel]] = MappedMemoryReadLongNocache(MSH2,(sc->RA0 << 2));
			sc->CT[sel]++;
			sc->CT[sel] &= 0x3F;
			sc->RA0 += add;
		}
	}
	else{
		for (i = 0; i < Counter; i++)
		{
			sc->MD[sel][sc->CT[sel]] = MappedMemoryReadLongNocache(MSH2, (sc->RA0 << 2));
			sc->CT[sel]++;
			sc->CT[sel] &= 0x3F;
			sc->RA0 += (add>>1);
		}
	}


#if 0
   DestinationId = (inst >> 8) & 0x7;

   if (MGX_DSP_TIMED)
   {
      struct QueuedDma dma = { 0 };
      dma.is_dsp = 1;
      dma.dsp_dma_type = 3;
      dma.dsp_add = 4;
      dma.dsp_add_setting = (inst >> 15) & 0x7;
      dma.dsp_bank = DestinationId;
      dma.count = dma.dsp_orig_count = Counter;
      dma.dsp_address = sc->RA0 << 2;

      determine_a_bus_add(&dma, inst);

      dma.status = DMA_QUEUED;
      dma.level = 3;

      set_dsta(sc->RA0 << 2);

      if (((inst >> 11) & 0x0F) != 0x0C)
         adjust_ra0_wa0(&dma);

      scu_insert_dsp_dma(&dma);
      sc->ProgControlPort.part.T0 = 1;
      return;
   }

    if (DestinationId > 3)
    {
        int incl = 1; //((sc->inst >> 15) & 0x01);
        for (i = 0; i < Counter; i++)
        {
            u32 Adr = (sc->RA0 << 2);
            sc->ProgramRam[i] = MappedMemoryReadLongNocache(MSH2, Adr);
            sc->RA0 += incl;
        }
    }
    else{

        int incl = 1; //((sc->inst >> 15) & 0x01);
        for (i = 0; i < Counter; i++)
        {
            u32 Adr = (sc->RA0 << 2);

            sc->MD[DestinationId][sc->CT[DestinationId]] = MappedMemoryReadLongNocache(MSH2, Adr);
            sc->CT[DestinationId]++;
            sc->CT[DestinationId] &= 0x3F;
            sc->RA0 += incl;
        }
    }
#endif
    #ifdef MERCURYGX2_SCU_DSP_DMA_NOW
    MGX_DSP_T0_SET(sc, Counter);
#else
    sc->ProgControlPort.part.T0 = 0;
#endif
}

void dsp_dma04(scudspregs_struct *sc, u32 inst)
{
    u32 Counter = 0;
    u32 add = 0;
    u32 sel = ((inst >> 8) & 0x03);
    u32 i;

    switch ((inst & 0x7))
    {
    case 0x00: Counter = sc->MD[0][sc->CT[0]]; break;
    case 0x01: Counter = sc->MD[1][sc->CT[1]]; break;
    case 0x02: Counter = sc->MD[2][sc->CT[2]]; break;
    case 0x03: Counter = sc->MD[3][sc->CT[3]]; break;
    case 0x04: Counter = sc->MD[0][sc->CT[0]]; ScuDsp->CT[0]++; break;
    case 0x05: Counter = sc->MD[1][sc->CT[1]]; ScuDsp->CT[1]++; break;
    case 0x06: Counter = sc->MD[2][sc->CT[2]]; ScuDsp->CT[2]++; break;
    case 0x07: Counter = sc->MD[3][sc->CT[3]]; ScuDsp->CT[3]++; break;
    }

    switch (((inst >> 15) & 0x07))
    {
    case 0: add = 0; break;
    case 1: add = 1; break;
    case 2: add = 2; break;
    case 3: add = 4; break;
    case 4: add = 8; break;
    case 5: add = 16; break;
    case 6: add = 32; break;
    case 7: add = 64; break;
    }

    if (MGX_DSP_TIMED)
    {
       struct QueuedDma dma = { 0 };
       dma.is_dsp = 1;
       dma.dsp_dma_type = 4;
       dma.dsp_add = add;
       dma.dsp_bank = sel;
       dma.dsp_add_setting = (inst >> 15) & 0x07;
       dma.count = dma.dsp_orig_count = Counter;
       dma.dsp_address = sc->WA0 << 2;
       dma.status = DMA_QUEUED;
       dma.level = 3;

       determine_a_bus_add(&dma, inst);

       if (((inst >> 10) & 0x1F) != 0x1C)
          adjust_ra0_wa0(&dma);

       set_dsta(sc->WA0 << 2);

       scu_insert_dsp_dma(&dma);
       sc->ProgControlPort.part.T0 = 1;
       return;
    }

    for (i = 0; i < Counter; i++)
    {
        u32 Val = sc->MD[sel][sc->CT[sel]];
        u32 Adr = (sc->WA0 << 2);
        MappedMemoryWriteLongNocache(MSH2, Adr, Val);
        sc->CT[sel]++;
        sc->CT[sel] &= 0x3F;
		sc->WA0 += add;

    }
    #ifdef MERCURYGX2_SCU_DSP_DMA_NOW
    MGX_DSP_T0_SET(sc, Counter);
#else
    sc->ProgControlPort.part.T0 = 0;
#endif
}

void dsp_dma05(scudspregs_struct *sc, u32 inst)
{
    u32 saveRa0 = sc->RA0;
    dsp_dma01(sc, inst);
    sc->RA0 = saveRa0;
}

void dsp_dma06(scudspregs_struct *sc, u32 inst)
{
    u32 saveWa0 = sc->WA0;
    dsp_dma02(sc, inst);
    sc->WA0 = saveWa0;
}

void dsp_dma07(scudspregs_struct *sc, u32 inst)
{
    u32 saveRa0 = sc->RA0;
    dsp_dma03(sc, inst);
    sc->RA0 = saveRa0;

}

void dsp_dma08(scudspregs_struct *sc, u32 inst)
{
    u32 saveWa0 = sc->WA0;
    dsp_dma04(sc, inst);
    sc->WA0 = saveWa0;
}

//////////////////////////////////////////////////////////////////////////////

static void writedmadest(u8 num, u32 val, u8 add)
{
   switch(num) { 
      case 0x0: // M0
          ScuDsp->MD[0][ScuDsp->CT[0]] = val;
          ScuDsp->CT[0]+=add;
          return;
      case 0x1: // M1
          ScuDsp->MD[1][ScuDsp->CT[1]] = val;
          ScuDsp->CT[1]+=add;
          return;
      case 0x2: // M2
          ScuDsp->MD[2][ScuDsp->CT[2]] = val;
          ScuDsp->CT[2]+=add;
          return;
      case 0x3: // M3
          ScuDsp->MD[3][ScuDsp->CT[3]] = val;
          ScuDsp->CT[3]+=add;
          return;
      case 0x4: // Program Ram
          //LOG("scu\t: DMA Program writes not implemented\n");
//          ScuDsp->ProgramRam[?] = val;
//          ?? += add;
          return;
      default: break;
   }
}

//////////////////////////////////////////////////////////////////////////////


#ifdef MERCURYGX2_SCU_DSP_IDLE
/* MercuryGX2: a DSP program waiting in a loop made only of NOP (0) and
 * unconditional "JMP imm" (D00000xx) changes nothing but PC/jmpaddr/delayed,
 * ALU (NOP: ALU=AC.L) and MUL (RX*RY), all with the same values every pass.
 * With no SCU DMA active nothing else ticks per instruction, so the remaining
 * instructions of this call are applied at once: the PC state is advanced by
 * whole periods, then step by step. Marvel Super Heroes vs. Street Fighter
 * keeps its DSP in "50: NOP / 51: JMP $50" between jobs. Anything else (an
 * active DMA, a breakpoint, any other instruction in the loop) returns 0 and
 * the instruction runs on the normal path. */
u64 mgx_scu_dsp_idle[2]; /* calls folded, instructions skipped */
static int scu_dsp_idle_step(u8 *pc,s32 *jmp,int *delayed,int *nop) {
   const u32 ins=ScuDsp->ProgramRam[*pc];
   if (ins == 0) *nop = 1;
   else if ((ins & 0xFFFFFF00) == 0xD0000000) {*jmp = ins & 0xFF;*delayed = 0;}
   else return 0;
   ++*pc;
   if (*jmp != (s32)0xFFFFFFFF) {
      if (*delayed) {*pc = (u8)*jmp;*jmp = (s32)0xFFFFFFFF;}
      else *delayed = 1;
   }
   return 1;
}
static int scu_dsp_idle(u32 *timing) {
   u8 pc = ScuDsp->PC;s32 jmp = ScuDsp->jmpaddr;int delayed = ScuDsp->delayed,nop = 0;
   u8 seen_pc[64];s32 seen_jmp[64];int seen_delayed[64];
   u32 steps,period = 0,start = 0,i;
   if (ScuDsp->ProgramRam[pc] != 0 && (ScuDsp->ProgramRam[pc] & 0xFFFFFF00) != 0xD0000000) return 0;
   if (scu_dma_queue[0].status == DMA_ACTIVE || ScuBP->numcodebreakpoints) return 0;
   for (steps = 0; steps < 64 && !period; ++steps) {
      seen_pc[steps] = pc;seen_jmp[steps] = jmp;seen_delayed[steps] = delayed;
      if (!scu_dsp_idle_step(&pc,&jmp,&delayed,&nop)) return 0;
      for (i = 0; i <= steps; ++i)
         if (seen_pc[i] == pc && seen_jmp[i] == jmp && seen_delayed[i] == delayed) {start = i;period = steps + 1 - i;break;}
   }
   if (!period) return 0;
   /* closed idle loop: replay from the original state */
   {
      u32 left = *timing;
      const int loop_has_nop = nop;
      pc = ScuDsp->PC;jmp = ScuDsp->jmpaddr;delayed = ScuDsp->delayed;nop = 0;
      for (i = 0; i < start && left; ++i, --left) scu_dsp_idle_step(&pc,&jmp,&delayed,&nop);
      if (left >= period) nop |= loop_has_nop; /* a whole pass runs every loop NOP */
      left %= period;
      while (left--) scu_dsp_idle_step(&pc,&jmp,&delayed,&nop);
   }
   if (nop) ScuDsp->ALU.all = ScuDsp->AC.part.L;
   ScuDsp->MUL.all = (s64)ScuDsp->RX * (s64)ScuDsp->RY;
   ScuDsp->PC = pc;ScuDsp->jmpaddr = jmp;ScuDsp->delayed = delayed;
#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
   mgx_dsp_t0_tick(*timing);
#endif
   ++mgx_scu_dsp_idle[0];mgx_scu_dsp_idle[1] += *timing;
   *timing = 0;
   return 1;
}
#endif
#ifdef MERCURYGX2_DSP_IDLE_DMA
#ifndef MERCURYGX2_SCU_DSP_IDLE
#error DSP_IDLE_DMA extends SCU_DSP_IDLE
#endif
/* MercuryGX2 (71): the same idle loop ("50: NOP / 51: JMP $50") while a SCU
 * DMA is active. scu_dsp_idle gives up then, and the interpreter ran the loop
 * one instruction at a time, ticking queue[0] before each one: Marvel spends
 * most of its DSP time there (the DSP waits while the SH-2's DMA feeds the
 * VDP1). NOP and JMP imm touch no memory and nothing the DMA reads, so each
 * instruction is applied as scu_dsp_idle_step and the DMA gets its tick per
 * instruction in the same order, in runs (scu_dma_fast_b, the exact batch of
 * consecutive ticks, or scu_dma_tick one at a time). Stops when the DMA ends
 * (the next loop pass folds the rest without DMA, as before) or before a DMA
 * address in the SCU registers (reading the DSP data port changes DSP state).
 * T0 counts down the same; ALU/MUL/PC/jump state as the loop leaves them. */
u64 mgx_scu_dsp_idle_dma[2]; /* folds, instructions */
static INLINE int mgx_near_scu_regs(u32 a, u32 span) {
   const u32 x = a & 0x0FFFFFFF;
   return x < 0x05FF0000 && x + span >= 0x05FE0000;
}
static int scu_dsp_idle_dma(u32 *timing, int *dma_cycles) {
   struct QueuedDma *dma = &scu_dma_queue[0];
   u8 pc = ScuDsp->PC; s32 jmp = ScuDsp->jmpaddr; int delayed = ScuDsp->delayed, nop = 0;
   u8 seen_pc[64]; s32 seen_jmp[64]; int seen_delayed[64];
   u32 steps, period = 0, done = 0, i;
#ifdef MERCURYGX2_DSP_IDLE_DMA_SWITCH
   static int on = -1; /* test builds: MGX_DSP_IDLE_DMA=0 keeps the old path */
   if (on < 0) {const char *e = getenv("MGX_DSP_IDLE_DMA"); on = e ? atoi(e) : 1;}
   if (!on) return 0;
#endif
   if (dma->status != DMA_ACTIVE || dma->is_dsp || ScuBP->numcodebreakpoints) return 0;
   /* a closed loop of NOP / JMP imm from this state (scu_dsp_idle's test) */
   for (steps = 0; steps < 64 && !period; ++steps) {
      seen_pc[steps] = pc;seen_jmp[steps] = jmp;seen_delayed[steps] = delayed;
      if (!scu_dsp_idle_step(&pc,&jmp,&delayed,&nop)) return 0;
      for (i = 0; i <= steps; ++i)
         if (seen_pc[i] == pc && seen_jmp[i] == jmp && seen_delayed[i] == delayed) {period = 1;break;}
   }
   if (!period) return 0;
   pc = ScuDsp->PC;jmp = ScuDsp->jmpaddr;delayed = ScuDsp->delayed;nop = 0;
   /* the end of a DMA can start the next queued one in queue[0]: same checks */
   while (*timing && dma->status == DMA_ACTIVE && !dma->is_dsp) {
      u32 n = *timing < 64 ? *timing : 64, k = 0;
      /* 64 ticks move an address by at most 64 * 128 bytes: runs stay clear
         of the SCU registers; next to them, one checked tick at a time. */
      if (mgx_near_scu_regs(dma->read_address, 0) || mgx_near_scu_regs(dma->write_address, 0)) break;
      if (mgx_near_scu_regs(dma->read_address, 64u * 128u) || mgx_near_scu_regs(dma->write_address, 64u * 128u)) n = 1;
#ifdef MERCURYGX2_SCU_DMA_FAST
      k = scu_dma_fast_b(dma, n);
      if (k) {mgx_scu_counts[3] += k;mgx_scu_dsp_dma[4] += k;} /* as k scu_dma_tick calls */
#endif
      if (!k) {scu_dma_tick(dma);k = 1;}
      for (i = 0; i < k; ++i) scu_dsp_idle_step(&pc,&jmp,&delayed,&nop);
      *timing -= k;*dma_cycles -= 2 * (int)k;done += k;
#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
      mgx_dsp_t0_tick(k);
#endif
   }
   if (!done) return 0;
   if (nop) ScuDsp->ALU.all = ScuDsp->AC.part.L;
   ScuDsp->MUL.all = (s64)ScuDsp->RX * (s64)ScuDsp->RY;
   ScuDsp->PC = pc;ScuDsp->jmpaddr = jmp;ScuDsp->delayed = delayed;
   mgx_scu_counts[0] += done;
   ++mgx_scu_dsp_idle_dma[0];mgx_scu_dsp_idle_dma[1] += done;
   return 1;
}
#endif
#ifdef MERCURYGX2_SCU_DSP_LOOP_EXACT
/* MercuryGX2 round 102: LPS and BTM as Mednafen runs them (ss/scu_dsp_misc.c,
 * DSP_InstrPre in scu_dsp_common.inc). LPS takes one cycle and the next
 * instruction then runs LOP+1 times, one cycle each; every pass decrements
 * LOP modulo 0x1000, so LOP leaves the loop as 0xFFF. BTM decrements LOP the
 * same way whether or not it branches. Yabause branched from the looped
 * instruction back to the LPS, two cycles per pass, and stopped LOP at 0.
 * Pandemonium's DSP program is a clock made of LPS delay loops (16 x 4096
 * NOPs per tick, the count DMAd to work RAM): it ran at half speed and the
 * game, timed by it, at half speed too (menu highlight). The looped
 * instruction is kept in mgx_dsp_looped: 1 = looping, 2 = looping and run
 * at least once. A looped NOP or MOV SImm,CTn leaves the same state on every
 * pass, so after the first one the rest of the passes are counted at once
 * (LOP, T0, PC), as long as no SCU DMA needs a tick per instruction. */
static u8 mgx_dsp_lps_next, mgx_dsp_looped, mgx_dsp_loop_last;
static INLINE int mgx_dsp_loop_pure(u32 ins) {
   if (ins >> 14) return 0; /* other ALU op, X-bus or Y-bus move, or not an operation */
   switch ((ins >> 12) & 3) {
      case 0: return 1; /* D1 NOP */
      case 1: return ((ins >> 8) & 0xC) == 0xC; /* MOV SImm,CT0..CT3 */
      default: return 0;
   }
}
static INLINE void mgx_dsp_loop_reset(void) {mgx_dsp_lps_next = mgx_dsp_looped = mgx_dsp_loop_last = 0;}
#endif
#ifdef MERCURYGX2_DSP_PROFILE
/* Test-only (PPC replay): executed instructions and slice entries per DSP PC. */
unsigned long long mgx_dsp_pc_hist[256], mgx_dsp_entry_hist[256];
#endif
#ifdef MGX_SCU_OWN_ACCESS
static void ScuExecInner(u32 cycles);
void ScuExec(u32 cycles) {
   const int own = mgx_scu_own_access;
   mgx_scu_own_access = 1;
   ScuExecInner(cycles);
   mgx_scu_own_access = own;
}
#ifdef MERCURYGX2_SCU_DSP_SYNC
/* MercuryGX2 round 99: an SH-2 access to the DSP ports (PPAF, PPD, PDA, PDD)
 * first runs the DSP up to the SH-2's place in the current slice, as
 * Mednafen does (ss/scu.inc: SCU_UpdateDSP(SH7095_mem_timestamp) on the
 * program control port; its DSP otherwise advances every 32 cycles). In
 * Yabause the DSP ran only after both SH-2 slices, up to a slice behind the
 * SH-2 that starts, stops and feeds it. ScuExec then runs the DSP for the
 * rest of the slice; the DMAs keep their place (ticked at the slice end).
 * mgx_sh2_pos_hook (the SH-2 core) gives the running SH-2's cycles in its
 * slice, 0 outside a slice. Marvel Super Heroes vs. Street Fighter: its DSP
 * output loop, stopped and restarted by the SH-2, overran onto the VDP1
 * queue pointer 060cbc34 when the SH-2 timing moved (rounds 79/85, 99). */
u32 (*mgx_sh2_pos_hook)(void);
unsigned long long mgx_dsp_syncs, mgx_dsp_sync_ticks;
static u32 mgx_dsp_sync_done; /* DSP ticks (half SH-2 cycles) already run in this slice */
static void ScuExecBody(u32 timing, int scu_dma_cycles, int real_timing);
static void ScuExecInner(u32 cycles) {
   const u32 t = cycles / 2;
   const u32 rest = mgx_dsp_sync_done < t ? t - mgx_dsp_sync_done : 0;
   mgx_dsp_sync_done = 0;
   ScuExecBody(rest, (int)cycles, 1);
}
static void ScuDspSync(void) {
   u32 t;
   if (!mgx_sh2_pos_hook || mgx_scu_own_access)
      return; /* a stopped DSP is caught up too: started now, it runs from here */
   t = mgx_sh2_pos_hook() / 2;
   if (t <= mgx_dsp_sync_done)
      return;
   ++mgx_dsp_syncs;
   mgx_dsp_sync_ticks += t - mgx_dsp_sync_done;
   mgx_scu_own_access = 1;
   ScuExecBody(t - mgx_dsp_sync_done, 0, 0); /* the DSP only, no DMA ticks */
   mgx_scu_own_access = 0;
   mgx_dsp_sync_done = t;
}
static void ScuExecBody(u32 timing, int scu_dma_cycles, int real_timing) {
   int i;
   ++mgx_scu_counts[2];
#else
static void ScuExecInner(u32 cycles) {
#endif
#else
void ScuExec(u32 cycles) {
#endif
#ifndef MERCURYGX2_SCU_DSP_SYNC
   int i;
   u32 timing = cycles / 2;
   ++mgx_scu_counts[2];
   int scu_dma_cycles = cycles;
   int real_timing = 1;
#endif

#ifdef HAVE_PLAY_JIT
   if (yabsys.use_scu_dsp_jit)
   {
      scu_dsp_jit_exec(cycles);
      return;
   }
#endif

#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
   if (mgx_dsp_dma_now() && !ScuDsp->ProgControlPort.part.EX) mgx_dsp_t0_tick(timing);
#endif
   // is dsp executing?
   if (ScuDsp->ProgControlPort.part.EX) {
      ++mgx_scu_counts[1];
#ifdef MERCURYGX2_DSP_PROFILE
      ++mgx_dsp_entry_hist[ScuDsp->PC];
#endif
      MGX_PROFILE_BEGIN(MGX_PERF_SCU_DSP);
      while (timing > 0) {
         u32 instruction;
#ifdef MERCURYGX2_SCU_DSP_IDLE
         /* scu_dsp_idle returns 0 at once unless PC holds NOP or JMP imm:
          * test that here and skip the call for every other instruction. */
         {
            const u32 at = ScuDsp->ProgramRam[ScuDsp->PC];
#ifdef MERCURYGX2_SCU_DSP_LOOP_EXACT
            if (!mgx_dsp_looped && !mgx_dsp_lps_next) /* the folds step NOP/JMP without LPS */
#endif
            {
            if ((at == 0 || (at & 0xFFFFFF00) == 0xD0000000) && scu_dsp_idle(&timing)) break;
#ifdef MERCURYGX2_DSP_IDLE_DMA
            if (real_timing && (at == 0 || (at & 0xFFFFFF00) == 0xD0000000) && scu_dsp_idle_dma(&timing, &scu_dma_cycles)) continue; /* rest folds next pass */
#endif
            }
         }
#endif
#ifdef MERCURYGX2_SCU_DSP_LOOP_EXACT
         /* passes of a looped NOP / MOV SImm,CTn after the first, at once */
         if (mgx_dsp_looped == 2 && ScuDsp->jmpaddr == 0xFFFFFFFF && !ScuBP->numcodebreakpoints
             && !(real_timing && scu_dma_queue[0].status == DMA_ACTIVE)
             && mgx_dsp_loop_pure(ScuDsp->ProgramRam[ScuDsp->PC])) {
            const u32 left = (u32)ScuDsp->LOP + 1u; /* passes still to run */
            const u32 k = left < timing ? left : timing;
#ifdef MERCURYGX2_DSP_PROFILE
            mgx_dsp_pc_hist[ScuDsp->PC] += k;
#endif
#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
            mgx_dsp_t0_tick(k);
#endif
            ScuDsp->LOP = (u16)((ScuDsp->LOP - k) & 0xFFF);
            if (k == left) {mgx_dsp_loop_reset();ScuDsp->PC++;}
            timing -= k;
            mgx_scu_counts[0] += k;
            continue;
         }
#endif

         // Make sure it isn't one of our breakpoints
         for (i=0; i < ScuBP->numcodebreakpoints; i++) {
            if ((ScuDsp->PC == ScuBP->codebreakpoint[i].addr) && ScuBP->inbreakpoint == 0) {
               ScuBP->inbreakpoint = 1;
               if (ScuBP->BreakpointCallBack) ScuBP->BreakpointCallBack(ScuBP->codebreakpoint[i].addr);
                 ScuBP->inbreakpoint = 0;
            }
         }

         instruction = ScuDsp->ProgramRam[ScuDsp->PC];
#ifdef MERCURYGX2_DSP_PROFILE
         ++mgx_dsp_pc_hist[ScuDsp->PC];
#endif
#ifdef MERCURYGX2_SCU_DSP_LOOP_EXACT
         if (mgx_dsp_looped) { /* DSP_InstrPre: the last pass is the one that finds LOP 0 */
            mgx_dsp_loop_last = ScuDsp->LOP == 0;
            ScuDsp->LOP = (u16)((ScuDsp->LOP - 1) & 0xFFF);
         }
#endif
#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
         if (mgx_dsp_dma_now() && mgx_dsp_t0 && mgx_dsp_is_dma(instruction)) {
            const u32 stall = mgx_dsp_t0 < timing ? mgx_dsp_t0 : timing;
            mgx_dsp_t0_tick(stall);timing -= stall;
            if (mgx_dsp_t0 || !timing) break; /* still waiting: next ScuExec */
         }
         mgx_dsp_t0_tick(1);
#endif

         if (real_timing && (scu_dma_queue[0].status == DMA_ACTIVE))
         {
            scu_dma_tick(&scu_dma_queue[0]);
            scu_dma_cycles-=2;
         }
         
         incFlg[0] = 0;
         incFlg[1] = 0;
         incFlg[2] = 0;
         incFlg[3] = 0;

         // ALU commands
         switch (instruction >> 26)
         {
            case 0x0: // NOP
               //AC is moved as-is to the ALU
               ScuDsp->ALU.all = ScuDsp->AC.part.L;
               break;
            case 0x1: // AND
               //the upper 16 bits of AC are not modified for and, or, add, sub, rr and rl8
               ScuDsp->ALU.all = (s64)(ScuDsp->AC.part.L & ScuDsp->P.part.L) | (ScuDsp->AC.part.L & 0xffff00000000);

               if (ScuDsp->ALU.part.L == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               ScuDsp->ProgControlPort.part.C = 0;
               break;
            case 0x2: // OR
               ScuDsp->ALU.all = (s64)(ScuDsp->AC.part.L | ((u32)ScuDsp->P.part.L)) | (ScuDsp->AC.part.L & 0xffff00000000);

               if (ScuDsp->ALU.part.L == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               ScuDsp->ProgControlPort.part.C = 0;
               break;
            case 0x3: // XOR
               ScuDsp->ALU.all = (s64)(ScuDsp->AC.part.L ^ (u32)ScuDsp->P.part.L) | (ScuDsp->AC.part.L & 0xffff00000000);

               if (ScuDsp->ALU.part.L == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               ScuDsp->ProgControlPort.part.C = 0;
               break;
            case 0x4: // ADD
               ScuDsp->ALU.all = (u64)((u32)ScuDsp->AC.part.L + (u32)ScuDsp->P.part.L) | (ScuDsp->AC.part.L & 0xffff00000000);

               if (ScuDsp->ALU.part.L == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               //0x00000001 + 0xFFFFFFFF will set the carry bit, needs to be unsigned math
               if (((u64)(u32)ScuDsp->P.part.L + (u64)(u32)ScuDsp->AC.part.L) & 0x100000000)
                  ScuDsp->ProgControlPort.part.C = 1;
               else
                  ScuDsp->ProgControlPort.part.C = 0;

               //if (ScuDsp->ALU.part.L ??) // set overflow flag
               //    ScuDsp->ProgControlPort.part.V = 1;
               //else
               //   ScuDsp->ProgControlPort.part.V = 0;
               break;
            case 0x5: // SUB
               ScuDsp->ALU.all = (s64)((s32)ScuDsp->AC.part.L - (u32)ScuDsp->P.part.L) | (ScuDsp->AC.part.L & 0xffff00000000);

               if (ScuDsp->ALU.part.L == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               //0x00000001 - 0xFFFFFFFF will set the carry bit, needs to be unsigned math
               if ((((u64)(u32)ScuDsp->AC.part.L - (u64)(u32)ScuDsp->P.part.L)) & 0x100000000)
                  ScuDsp->ProgControlPort.part.C = 1;
               else
                  ScuDsp->ProgControlPort.part.C = 0;

//               if (ScuDsp->ALU.part.L ??) // set overflow flag
//                  ScuDsp->ProgControlPort.part.V = 1;
//               else
//                  ScuDsp->ProgControlPort.part.V = 0;
               break;
            case 0x6: // AD2
               ScuDsp->ALU.all = (s64)ScuDsp->AC.all + (s64)ScuDsp->P.all;
                   
               if (ScuDsp->ALU.all == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               //0x500000000000 + 0xd00000000000 will set the sign bit
               if (ScuDsp->ALU.all & 0x800000000000)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               //AC.all and P.all are sign-extended so we need to mask it off and check for a carry
               if (((ScuDsp->AC.all & 0xffffffffffff) + (ScuDsp->P.all & 0xffffffffffff)) & (0x1000000000000))
                  ScuDsp->ProgControlPort.part.C = 1;
               else
                  ScuDsp->ProgControlPort.part.C = 0;

//               if (ScuDsp->ALU.part.unused != 0)
//                  ScuDsp->ProgControlPort.part.V = 1;
//               else
//                  ScuDsp->ProgControlPort.part.V = 0;

               break;
            case 0x8: // SR
               ScuDsp->ProgControlPort.part.C = ScuDsp->AC.part.L & 0x1;

               ScuDsp->ALU.all = (s64)((ScuDsp->AC.part.L & 0x80000000) | (ScuDsp->AC.part.L >> 1)) | (ScuDsp->AC.part.L & 0xffff00000000);

               if (ScuDsp->ALU.all == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               //0x00000001 >> 1 will set the carry bit
               //ScuDsp->ProgControlPort.part.C = ScuDsp->ALU.part.L >> 31; would not handle this case

               break;
            case 0x9: // RR
               ScuDsp->ProgControlPort.part.C = ScuDsp->AC.part.L & 0x1;

               ScuDsp->ALU.all = (s64)((ScuDsp->ProgControlPort.part.C << 31) | ((u32)ScuDsp->AC.part.L >> 1) | (ScuDsp->AC.part.L & 0xffff00000000));
               
               if (ScuDsp->ALU.all == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               //rotating 0x00000001 right will produce 0x80000000 and set 
               //the sign bit.
               if (ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               break;
            case 0xA: // SL
               ScuDsp->ProgControlPort.part.C = ScuDsp->AC.part.L >> 31;

               ScuDsp->ALU.all = (s64)((u32)(ScuDsp->AC.part.L << 1)) | (ScuDsp->AC.part.L & 0xffff00000000);

               if (ScuDsp->ALU.part.L == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               break;
            case 0xB: // RL

               ScuDsp->ProgControlPort.part.C = ScuDsp->AC.part.L >> 31;

               ScuDsp->ALU.all = (s64)(((u32)ScuDsp->AC.part.L << 1) | ScuDsp->ProgControlPort.part.C) | (ScuDsp->AC.part.L & 0xffff00000000);
               
               if (ScuDsp->ALU.all == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;
			   
               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;
               
               break;
            case 0xF: // RL8

               ScuDsp->ALU.all = (s64)((u32)(ScuDsp->AC.part.L << 8) | ((ScuDsp->AC.part.L >> 24) & 0xFF)) | (ScuDsp->AC.part.L & 0xffff00000000);

               if (ScuDsp->ALU.all == 0)
                  ScuDsp->ProgControlPort.part.Z = 1;
               else
                  ScuDsp->ProgControlPort.part.Z = 0;

               //rotating 0x00ffffff left 8 will produce 0xffffff00 and
               //set the sign bit
               if ((s64)ScuDsp->ALU.part.L < 0)
                  ScuDsp->ProgControlPort.part.S = 1;
               else
                  ScuDsp->ProgControlPort.part.S = 0;

               //rotating 0xff000000 left 8 will produce 0x000000ff and set the
               //carry bit
               ScuDsp->ProgControlPort.part.C = (ScuDsp->AC.part.L >> 24) & 1;
               break;
            default: break;
         }

         switch (instruction >> 30) {
            case 0x00: // Operation Commands

               // X-bus
               if ((instruction >> 23) & 0x4)
               {
                  // MOV [s], X
                  ScuDsp->RX = readgensrc((instruction >> 20) & 0x7);
               }
               switch ((instruction >> 23) & 0x3)
               {
                  case 2: // MOV MUL, P
                     ScuDsp->P.all = ScuDsp->MUL.all;
                     break;
                  case 3: // MOV [s], P
                     //s32 cast to sign extend
                     ScuDsp->P.all = (s64)(s32)readgensrc((instruction >> 20) & 0x7);
                     break;
                  default: break;
               }


               // Y-bus
               if ((instruction >> 17) & 0x4) 
               {
                  // MOV [s], Y
                  ScuDsp->RY = readgensrc((instruction >> 14) & 0x7);
               }
               switch ((instruction >> 17) & 0x3)
               {
                  case 1: // CLR A
                     ScuDsp->AC.all = 0;
                     break;
                  case 2: // MOV ALU,A
                     ScuDsp->AC.all = ScuDsp->ALU.all;
                     break;
                  case 3: // MOV [s],A
                     //s32 cast to sign extend
                     ScuDsp->AC.all = (s64)(s32)readgensrc((instruction >> 14) & 0x7);
                     break;
                  default: break;
               }

               if (incFlg[0] != 0){ ScuDsp->CT[0]++; ScuDsp->CT[0] &= 0x3f; incFlg[0] = 0; };
               if (incFlg[1] != 0){ ScuDsp->CT[1]++; ScuDsp->CT[1] &= 0x3f; incFlg[1] = 0; };
               if (incFlg[2] != 0){ ScuDsp->CT[2]++; ScuDsp->CT[2] &= 0x3f; incFlg[2] = 0; };
               if (incFlg[3] != 0){ ScuDsp->CT[3]++; ScuDsp->CT[3] &= 0x3f; incFlg[3] = 0; };

   
               // D1-bus
               switch ((instruction >> 12) & 0x3)
               {
                  case 1: // MOV SImm,[d]
                     writed1busdest((instruction >> 8) & 0xF, (u32)(signed char)(instruction & 0xFF));
                     break;
                  case 3: // MOV [s],[d]
                     writed1busdest((instruction >> 8) & 0xF, readgensrc(instruction & 0xF));
                     if (incFlg[0] != 0){ ScuDsp->CT[0]++; ScuDsp->CT[0] &= 0x3f; incFlg[0] = 0; };
                     if (incFlg[1] != 0){ ScuDsp->CT[1]++; ScuDsp->CT[1] &= 0x3f; incFlg[1] = 0; };
                     if (incFlg[2] != 0){ ScuDsp->CT[2]++; ScuDsp->CT[2] &= 0x3f; incFlg[2] = 0; };
                     if (incFlg[3] != 0){ ScuDsp->CT[3]++; ScuDsp->CT[3] &= 0x3f; incFlg[3] = 0; };
                     break;
                  default: break;
               }

               break;
            case 0x02: // Load Immediate Commands
               if ((instruction >> 25) & 1)
               {
                  switch ((instruction >> 19) & 0x3F) {
                     case 0x01: // MVI Imm,[d]NZ
                        if (!ScuDsp->ProgControlPort.part.Z)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x02: // MVI Imm,[d]NS
                        if (!ScuDsp->ProgControlPort.part.S)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x03: // MVI Imm,[d]NZS
                        if (!ScuDsp->ProgControlPort.part.Z || !ScuDsp->ProgControlPort.part.S)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x04: // MVI Imm,[d]NC
                        if (!ScuDsp->ProgControlPort.part.C)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x08: // MVI Imm,[d]NT0
                        if (!ScuDsp->ProgControlPort.part.T0)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x21: // MVI Imm,[d]Z
                        if (ScuDsp->ProgControlPort.part.Z)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x22: // MVI Imm,[d]S
                        if (ScuDsp->ProgControlPort.part.S)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x23: // MVI Imm,[d]ZS
                        if (ScuDsp->ProgControlPort.part.Z || ScuDsp->ProgControlPort.part.S)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x24: // MVI Imm,[d]C
                        if (ScuDsp->ProgControlPort.part.C)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     case 0x28: // MVI Imm,[d]T0
                        if (ScuDsp->ProgControlPort.part.T0)
                           writeloadimdest((instruction >> 26) & 0xF, (instruction & 0x7FFFF) | ((instruction & 0x40000) ? 0xFFF80000 : 0x00000000));
                        break;
                     default: break;
                  }
               }
               else
               {
                  // MVI Imm,[d]
                  int value = (instruction & 0x1FFFFFF);
                  if (value & 0x1000000) value |= 0xfe000000;
                  writeloadimdest((instruction >> 26) & 0xF, value);
                }
   
               break;
            case 0x03: // Other
            {
               switch((instruction >> 28) & 0xF) {
                 case 0x0C: // DMA Commands
                 {
                   if (((instruction >> 10) & 0x1F) == 0x00/*0x08*/)
                   {
                       dsp_dma01(ScuDsp, instruction);
                   }
                   else if (((instruction >> 10) & 0x1F) == 0x04)
                   {
                       dsp_dma02(ScuDsp, instruction);
                   }
                   else if (((instruction >> 11) & 0x0F) == 0x04)
                   {
                       dsp_dma03(ScuDsp, instruction);
                   }
                   else if (((instruction >> 10) & 0x1F) == 0x0C)
                   {
                       dsp_dma04(ScuDsp, instruction);
                   }
                   else if (((instruction >> 11) & 0x0F) == 0x08)
                   {
                       dsp_dma05(ScuDsp, instruction);
                   }
                   else if (((instruction >> 10) & 0x1F) == 0x14)
                   {
                       dsp_dma06(ScuDsp, instruction);
                   }
                   else if (((instruction >> 11) & 0x0F) == 0x0C)
                   {
                       dsp_dma07(ScuDsp, instruction);
                   }
                   else if (((instruction >> 10) & 0x1F) == 0x1C)
                   {
                       dsp_dma08(ScuDsp, instruction);
                   }
                     break;
                  }
                  case 0x0D: // Jump Commands
                     switch ((instruction >> 19) & 0x7F) {
                        case 0x00: // JMP Imm
                           ScuDsp->jmpaddr = instruction & 0xFF;
                           ScuDsp->delayed = 0;
                           break;
                        case 0x41: // JMP NZ, Imm
                           if (!ScuDsp->ProgControlPort.part.Z)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }
                           break;
                        case 0x42: // JMP NS, Imm
                           if (!ScuDsp->ProgControlPort.part.S)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }

                           LOG("scu\t: JMP NS: S = %d, jmpaddr = %08X\n", (unsigned int)ScuDsp->ProgControlPort.part.S, (unsigned int)ScuDsp->jmpaddr);
                           break;
                        case 0x43: // JMP NZS, Imm
                           if (!ScuDsp->ProgControlPort.part.Z || !ScuDsp->ProgControlPort.part.S)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }

                           LOG("scu\t: JMP NZS: Z = %d, S = %d, jmpaddr = %08X\n", (unsigned int)ScuDsp->ProgControlPort.part.Z, (unsigned int)ScuDsp->ProgControlPort.part.S, (unsigned int)ScuDsp->jmpaddr);
                           break;
                        case 0x44: // JMP NC, Imm
                           if (!ScuDsp->ProgControlPort.part.C)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }
                           break;
                        case 0x48: // JMP NT0, Imm
                           if (!ScuDsp->ProgControlPort.part.T0)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }

                           LOG("scu\t: JMP NT0: T0 = %d, jmpaddr = %08X\n", (unsigned int)ScuDsp->ProgControlPort.part.T0, (unsigned int)ScuDsp->jmpaddr);
                           break;
                        case 0x61: // JMP Z,Imm
                           if (ScuDsp->ProgControlPort.part.Z)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }
                           break;
                        case 0x62: // JMP S, Imm
                           if (ScuDsp->ProgControlPort.part.S)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }

                           LOG("scu\t: JMP S: S = %d, jmpaddr = %08X\n", (unsigned int)ScuDsp->ProgControlPort.part.S, (unsigned int)ScuDsp->jmpaddr);
                           break;
                        case 0x63: // JMP ZS, Imm
                           if (ScuDsp->ProgControlPort.part.Z || ScuDsp->ProgControlPort.part.S)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }

                           LOG("scu\t: JMP ZS: Z = %d, S = %d, jmpaddr = %08X\n", ScuDsp->ProgControlPort.part.Z, (unsigned int)ScuDsp->ProgControlPort.part.S, (unsigned int)ScuDsp->jmpaddr);
                           break;
                        case 0x64: // JMP C, Imm
                           if (ScuDsp->ProgControlPort.part.C)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }
                           break;
                        case 0x68: // JMP T0,Imm
                           if (ScuDsp->ProgControlPort.part.T0)
                           {
                              ScuDsp->jmpaddr = instruction & 0xFF;
                              ScuDsp->delayed = 0; 
                           }
                           break;
                        default:
                           LOG("scu\t: Unknown JMP instruction not implemented\n");
                           break;
                     }
                     break;
                  case 0x0E: // Loop bottom Commands
#ifdef MERCURYGX2_SCU_DSP_LOOP_EXACT
                     if (instruction & 0x8000000)
                        mgx_dsp_lps_next = 1; /* LPS: loop the next instruction */
                     else { /* BTM */
                        if (ScuDsp->LOP != 0) {
                           ScuDsp->jmpaddr = ScuDsp->TOP;
                           ScuDsp->delayed = 0;
                        }
                        ScuDsp->LOP = (u16)((ScuDsp->LOP - 1) & 0xFFF);
                     }
                     break;
#endif
                     if (instruction & 0x8000000)
                     {
                        // LPS
                        if (ScuDsp->LOP != 0)
                        {
                           ScuDsp->jmpaddr = ScuDsp->PC;
                           ScuDsp->delayed = 0;
                           ScuDsp->LOP--;
                        }
                     }
                     else
                     {
                        // BTM
                        if (ScuDsp->LOP != 0)
                        {
                           ScuDsp->jmpaddr = ScuDsp->TOP;
                           ScuDsp->delayed = 0;
                           ScuDsp->LOP--;
                        }
                     }

                     break;
                  case 0x0F: // End Commands
                     ScuDsp->ProgControlPort.part.EX = 0;

                     if (instruction & 0x8000000) {
                        // End with Interrupt
                        ScuDsp->ProgControlPort.part.E = 1;
                        ScuSendDSPEnd();
                     }

                     LOG("dsp has ended\n");
                     //dsp_trace_log("END\n");
                     ScuDsp->ProgControlPort.part.P = ScuDsp->PC+1;
#ifdef MERCURYGX2_SCU_DSP_DMA_NOW
                     if (mgx_dsp_dma_now() && timing > 1) mgx_dsp_t0_tick(timing - 1); /* rest of the slice, DSP stopped */
#endif
                     timing = 1;
                     break;
                  default: break;
               }
               break;
            }
            default: 
               LOG("scu\t: Invalid DSP opcode %08X at offset %02X\n", instruction, ScuDsp->PC);
               break;
         }

         ScuDsp->MUL.all = (s64)ScuDsp->RX * (s64)ScuDsp->RY;
		 

		 //LOG("RX=%08X,RY=%08X,MUL=%16X\n", ScuDsp->RX, ScuDsp->RY, ScuDsp->MUL.all);
		 //LOG("RX=%08X,RY=%08X,MUL=%16X\n", ScuDsp->RX, ScuDsp->RY, ScuDsp->MUL.all);
        //dsp_trace_log("RX=%08X,RY=%08X,MUL=%16X\n", ScuDsp->RX, ScuDsp->RY, ScuDsp->MUL.all);


#ifdef MERCURYGX2_SCU_DSP_LOOP_EXACT
         if (mgx_dsp_looped) {
            if (mgx_dsp_loop_last) mgx_dsp_loop_reset();
            else {mgx_dsp_looped = 2;ScuDsp->PC--;} /* the same instruction again */
         }
         else if (mgx_dsp_lps_next) {mgx_dsp_lps_next = 0;mgx_dsp_looped = 1;}
         if (!ScuDsp->ProgControlPort.part.EX) mgx_dsp_loop_reset(); /* END in the loop */
#endif
         ScuDsp->PC++;

         // Handle delayed jumps
         if (ScuDsp->jmpaddr != 0xFFFFFFFF)
         {
            if (ScuDsp->delayed)
            {
               ScuDsp->PC = (unsigned char)ScuDsp->jmpaddr;
               ScuDsp->jmpaddr = 0xFFFFFFFF;
            }
            else
               ScuDsp->delayed = 1;
         }

         timing--;
         ++mgx_scu_counts[0];
      }
      MGX_PROFILE_END(MGX_PERF_SCU_DSP);
   }

   if (scu_dma_cycles > 0)
   {
      const int mgx_dma_active = scu_dma_queue[0].status == DMA_ACTIVE; /* profile only */
      if (mgx_dma_active) MGX_PROFILE_BEGIN(MGX_PERF_SCU_DMA);
      scu_dma_tick_all(scu_dma_cycles);
      if (mgx_dma_active) MGX_PROFILE_END(MGX_PERF_SCU_DMA);
   }
}

//////////////////////////////////////////////////////////////////////////////

static char *disd1bussrc(u8 num)
{
   switch(num) { 
      case 0x0:
         return "M0";
      case 0x1:
         return "M1";
      case 0x2:
         return "M2";
      case 0x3:
         return "M3";
      case 0x4:
         return "MC0";
      case 0x5:
         return "MC1";
      case 0x6:
         return "MC2";
      case 0x7:
         return "MC3";
      case 0x9:
         return "ALL";
      case 0xA:
         return "ALH";
      default: break;
   }

   return "??";
}

//////////////////////////////////////////////////////////////////////////////

static char *disd1busdest(u8 num)
{
   switch(num) { 
      case 0x0:
         return "MC0";
      case 0x1:
         return "MC1";
      case 0x2:
         return "MC2";
      case 0x3:
         return "MC3";
      case 0x4:
         return "RX";
      case 0x5:
         return "PL";
      case 0x6:
         return "RA0";
      case 0x7:
         return "WA0";
      case 0xA:
         return "LOP";
      case 0xB:
         return "TOP";
      case 0xC:
         return "CT0";
      case 0xD:
         return "CT1";
      case 0xE:
         return "CT2";
      case 0xF:
         return "CT3";
      default: break;
   }

   return "??";
}

//////////////////////////////////////////////////////////////////////////////

static char *disloadimdest(u8 num)
{
   switch(num) { 
      case 0x0:
         return "MC0";
      case 0x1:
         return "MC1";
      case 0x2:
         return "MC2";
      case 0x3:
         return "MC3";
      case 0x4:
         return "RX";
      case 0x5:
         return "PL";
      case 0x6:
         return "RA0";
      case 0x7:
         return "WA0";
      case 0xA:
         return "LOP";
      case 0xC:
         return "PC";
      default: break;
   }

   return "??";
}

//////////////////////////////////////////////////////////////////////////////

static char *disdmaram(u8 num)
{
   switch(num)
   {
      case 0x0: // MC0
         return "MC0";
      case 0x1: // MC1
         return "MC1";
      case 0x2: // MC2
         return "MC2";
      case 0x3: // MC3
         return "MC3";
      case 0x4: // Program Ram
         return "PRG";
      default: break;
   }

   return "??";
}

//////////////////////////////////////////////////////////////////////////////

void ScuDspDisasm(u8 addr, char *outstring) {
   u32 instruction;
   u8 counter=0;
   u8 filllength=0;

   instruction = ScuDsp->ProgramRam[addr];

   sprintf(outstring, "%02X: ", addr);
   outstring+=strlen(outstring);

   if (instruction == 0)
   {
      sprintf(outstring, "NOP");
      return;
   }

   // Handle ALU commands
   switch (instruction >> 26)
   {
      case 0x0: // NOP
         break;
      case 0x1: // AND
         sprintf(outstring, "AND");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0x2: // OR
         sprintf(outstring, "OR");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0x3: // XOR
         sprintf(outstring, "XOR");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0x4: // ADD
         sprintf(outstring, "ADD");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0x5: // SUB
         sprintf(outstring, "SUB");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0x6: // AD2
         sprintf(outstring, "AD2");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0x8: // SR
         sprintf(outstring, "SR");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0x9: // RR
         sprintf(outstring, "RR");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0xA: // SL
         sprintf(outstring, "SL");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0xB: // RL
         sprintf(outstring, "RL");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      case 0xF: // RL8
         sprintf(outstring, "RL8");
         counter = (u8)strlen(outstring);
         outstring+=(u8)strlen(outstring);
         break;
      default: break;
   }

   switch (instruction >> 30) {
      case 0x00: // Operation Commands
         filllength = 5 - counter;
         memset((void  *)outstring, 0x20, filllength);
         counter += filllength;
         outstring += filllength;

         if ((instruction >> 23) & 0x4)
         {
            sprintf(outstring, "MOV %s, X", disd1bussrc((instruction >> 20) & 0x7));
            counter+=(u8)strlen(outstring);
            outstring+=(u8)strlen(outstring);
         }

         filllength = 16 - counter;
         memset((void  *)outstring, 0x20, filllength);
         counter += filllength;
         outstring += filllength;

         switch ((instruction >> 23) & 0x3)
         {
            case 2:
               sprintf(outstring, "MOV MUL, P");
               counter+=(u8)strlen(outstring);
               outstring+=(u8)strlen(outstring);
               break;
            case 3:
               sprintf(outstring, "MOV %s, P", disd1bussrc((instruction >> 20) & 0x7));
               counter+=(u8)strlen(outstring);
               outstring+=(u8)strlen(outstring);
               break;
            default: break;
         }

         filllength = 27 - counter;
         memset((void  *)outstring, 0x20, filllength);
         counter += filllength;
         outstring += filllength;

         // Y-bus
         if ((instruction >> 17) & 0x4)
         {
            sprintf(outstring, "MOV %s, Y", disd1bussrc((instruction >> 14) & 0x7));
            counter+=(u8)strlen(outstring);
            outstring+=(u8)strlen(outstring);
         }

         filllength = 38 - counter;
         memset((void  *)outstring, 0x20, filllength);
         counter += filllength;
         outstring += filllength;

         switch ((instruction >> 17) & 0x3)
         {
            case 1:
               sprintf(outstring, "CLR A");
               counter+=(u8)strlen(outstring);
               outstring+=(u8)strlen(outstring);
               break;
            case 2:
               sprintf(outstring, "MOV ALU, A");
               counter+=(u8)strlen(outstring);
               outstring+=(u8)strlen(outstring);
               break;
            case 3:
               sprintf(outstring, "MOV %s, A", disd1bussrc((instruction >> 14) & 0x7));
               counter+=(u8)strlen(outstring);
               outstring+=(u8)strlen(outstring);
               break;
            default: break;
         }

         filllength = 50 - counter;
         memset((void  *)outstring, 0x20, filllength);
         counter += filllength;
         outstring += filllength;

         // D1-bus
         switch ((instruction >> 12) & 0x3)
         {
            case 1:
               sprintf(outstring, "MOV #$%02X, %s", (unsigned int)instruction & 0xFF, disd1busdest((instruction >> 8) & 0xF));
               outstring+=(u8)strlen(outstring);
               break;
            case 3:
               sprintf(outstring, "MOV %s, %s", disd1bussrc(instruction & 0xF), disd1busdest((instruction >> 8) & 0xF));
               outstring+=(u8)strlen(outstring);
               break;
            default:
               outstring[0] = 0x00;
               break;
         }

         break;
      case 0x02: // Load Immediate Commands
         if ((instruction >> 25) & 1)
         {
            switch ((instruction >> 19) & 0x3F) {
               case 0x01:
                  sprintf(outstring, "MVI #$%05X,%s,NZ", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x02:
                  sprintf(outstring, "MVI #$%05X,%s,NS", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x03:
                  sprintf(outstring, "MVI #$%05X,%s,NZS", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x04:
                  sprintf(outstring, "MVI #$%05X,%s,NC", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x08:
                  sprintf(outstring, "MVI #$%05X,%s,NT0", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x21:
                  sprintf(outstring, "MVI #$%05X,%s,Z", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x22:
                  sprintf(outstring, "MVI #$%05X,%s,S", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x23:
                  sprintf(outstring, "MVI #$%05X,%s,ZS", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x24:
                  sprintf(outstring, "MVI #$%05X,%s,C", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               case 0x28:
                  sprintf(outstring, "MVI #$%05X,%s,T0", (unsigned int)instruction & 0x7FFFF, disloadimdest((instruction >> 26) & 0xF));
                  break;
               default: break;
            }
         }
         else
         {
           //sprintf(outstring, "MVI #$%08X,%s", (instruction & 0xFFFFFF) | ((instruction & 0x1000000) ? 0xFF000000 : 0x00000000), disloadimdest((instruction >> 26) & 0xF));
           sprintf(outstring, "MVI #$%08X,%s", (instruction & 0x1FFFFFF) << 2,disloadimdest((instruction >> 26) & 0xF));
         }

         break;
      case 0x03: // Other
         switch((instruction >> 28) & 0x3) {
            case 0x00: // DMA Commands
            {
               int addressAdd;

               if (instruction & 0x1000)
                  addressAdd = (instruction >> 15) & 0x7;
               else
                  addressAdd = (instruction >> 15) & 0x1;

               switch(addressAdd)
               {
                  case 0: // Add 0
                     addressAdd = 0;
                     break;
                  case 1: // Add 1
                     addressAdd = 1;
                     break;
                  case 2: // Add 2
                     addressAdd = 2;
                     break;
                  case 3: // Add 4
                     addressAdd = 4;
                     break;
                  case 4: // Add 8
                     addressAdd = 8;
                     break;
                  case 5: // Add 16
                     addressAdd = 16;
                     break;
                  case 6: // Add 32
                     addressAdd = 32;
                     break;
                  case 7: // Add 64
                     addressAdd = 64;
                     break;
                  default:
                     addressAdd = 0;
                     break;
               }

               LOG("DMA Add = %X, addressAdd = %d", (instruction >> 15) & 0x7, addressAdd);

               // Write Command name
               sprintf(outstring, "DMA");
               outstring+=(u8)strlen(outstring);

               // Is h bit set?
               if (instruction & 0x4000)
               {
                  outstring[0] = 'H';
                  outstring++;
               }

               sprintf(outstring, "%d ", addressAdd);
               outstring+=(u8)strlen(outstring);

               if (instruction & 0x2000)
               {
                  // Command Format 2                 
                  if (instruction & 0x1000)
                     sprintf(outstring, "%s, D0, %s", disdmaram((instruction >> 8) & 0x7), disd1bussrc(instruction & 0x7));
                  else
                     sprintf(outstring, "D0, %s, %s", disdmaram((instruction >> 8) & 0x7), disd1bussrc(instruction & 0x7));
               }
               else
               {
                  // Command Format 1
                  if (instruction & 0x1000)
                     sprintf(outstring, "%s, D0, #$%02X", disdmaram((instruction >> 8) & 0x7), (int)(instruction & 0xFF));
                  else
                     sprintf(outstring, "D0, %s, #$%02X", disdmaram((instruction >> 8) & 0x7), (int)(instruction & 0xFF));
               }
               
               break;
            }
            case 0x01: // Jump Commands
               switch ((instruction >> 19) & 0x7F) {
                  case 0x00:
                     sprintf(outstring, "JMP $%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x41:
                     sprintf(outstring, "JMP NZ,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x42:
                     sprintf(outstring, "JMP NS,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x43:
                     sprintf(outstring, "JMP NZS,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x44:
                     sprintf(outstring, "JMP NC,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x48:
                     sprintf(outstring, "JMP NT0,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x61:
                     sprintf(outstring, "JMP Z,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x62:
                     sprintf(outstring, "JMP S,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x63:
                     sprintf(outstring, "JMP ZS,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x64:
                     sprintf(outstring, "JMP C,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  case 0x68:
                     sprintf(outstring, "JMP T0,$%02X", (unsigned int)instruction & 0xFF);
                     break;
                  default:
                     sprintf(outstring, "Unknown JMP");
                     break;
               }
               break;
            case 0x02: // Loop bottom Commands
               if (instruction & 0x8000000)
                  sprintf(outstring, "LPS");
               else
                  sprintf(outstring, "BTM");

               break;
            case 0x03: // End Commands
               if (instruction & 0x8000000)
                  sprintf(outstring, "ENDI");
               else
                  sprintf(outstring, "END");

               break;
            default: break;
         }
         break;
      default: 
         sprintf(outstring, "Invalid opcode");
         break;
   }
}

//////////////////////////////////////////////////////////////////////////////

void ScuDspStep(void) {
   if (ScuDsp)
      ScuExec(1);
}

//////////////////////////////////////////////////////////////////////////////

int ScuDspSaveProgram(const char *filename) {
   FILE *fp;
   u32 i;
   u8 *buffer;

   if (!filename)
      return -1;

   if ((fp = fopen(filename, "wb")) == NULL)
      return -1;

   if ((buffer = (u8 *)malloc(sizeof(ScuDsp->ProgramRam))) == NULL)
   {
      fclose(fp);
      return -2;
   }

   for (i = 0; i < 256; i++)
   {
      buffer[i * 4] = (u8)(ScuDsp->ProgramRam[i] >> 24);
      buffer[(i * 4)+1] = (u8)(ScuDsp->ProgramRam[i] >> 16);
      buffer[(i * 4)+2] = (u8)(ScuDsp->ProgramRam[i] >> 8);
      buffer[(i * 4)+3] = (u8)ScuDsp->ProgramRam[i];
   }

   fwrite((void *)buffer, 1, sizeof(ScuDsp->ProgramRam), fp);
   fclose(fp);
   free(buffer);

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

int ScuDspSaveMD(const char *filename, int num) {
   FILE *fp;
   u32 i;
   u8 *buffer;

   if (!filename)
      return -1;

   if ((fp = fopen(filename, "wb")) == NULL)
      return -1;

   if ((buffer = (u8 *)malloc(sizeof(ScuDsp->MD[num]))) == NULL)
   {
      fclose(fp);
      return -2;
   }

   for (i = 0; i < 64; i++)
   {
      buffer[i * 4] = (u8)(ScuDsp->MD[num][i] >> 24);
      buffer[(i * 4)+1] = (u8)(ScuDsp->MD[num][i] >> 16);
      buffer[(i * 4)+2] = (u8)(ScuDsp->MD[num][i] >> 8);
      buffer[(i * 4)+3] = (u8)ScuDsp->MD[num][i];
   }

   fwrite((void *)buffer, 1, sizeof(ScuDsp->MD[num]), fp);
   fclose(fp);
   free(buffer);

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void ScuDspGetRegisters(scudspregs_struct *regs) {
   if (regs != NULL) {
      memcpy(regs->ProgramRam, ScuDsp->ProgramRam, sizeof(u32) * 256);
      memcpy(regs->MD, ScuDsp->MD, sizeof(u32) * 64 * 4);

      regs->ProgControlPort.all = ScuDsp->ProgControlPort.all;
      regs->ProgControlPort.part.P = regs->PC = ScuDsp->PC;
      regs->TOP = ScuDsp->TOP;
      regs->LOP = ScuDsp->LOP;
      regs->jmpaddr = ScuDsp->jmpaddr;
      regs->delayed = ScuDsp->delayed;
      regs->DataRamPage = ScuDsp->DataRamPage;
      regs->DataRamReadAddress = ScuDsp->DataRamReadAddress;
      memcpy(regs->CT, ScuDsp->CT, sizeof(u8) * 4);
      regs->RX = ScuDsp->RX;
      regs->RY = ScuDsp->RY;
      regs->RA0 = ScuDsp->RA0;
      regs->WA0 = ScuDsp->WA0;

      regs->AC.all = ScuDsp->AC.all;
      regs->P.all = ScuDsp->P.all;
      regs->ALU.all = ScuDsp->ALU.all;
      regs->MUL.all = ScuDsp->MUL.all;
   }
}

//////////////////////////////////////////////////////////////////////////////

void ScuDspSetRegisters(scudspregs_struct *regs) {
   if (regs != NULL) {
      memcpy(ScuDsp->ProgramRam, regs->ProgramRam, sizeof(u32) * 256);
      memcpy(ScuDsp->MD, regs->MD, sizeof(u32) * 64 * 4);

      ScuDsp->ProgControlPort.all = regs->ProgControlPort.all;
      ScuDsp->PC = regs->ProgControlPort.part.P;
#ifdef MERCURYGX2_SCU_DSP_LOOP_EXACT
      mgx_dsp_loop_reset();
#endif
      ScuDsp->TOP = regs->TOP;
      ScuDsp->LOP = regs->LOP;
      ScuDsp->jmpaddr = regs->jmpaddr;
      ScuDsp->delayed = regs->delayed;
      ScuDsp->DataRamPage = regs->DataRamPage;
      ScuDsp->DataRamReadAddress = regs->DataRamReadAddress;
      memcpy(ScuDsp->CT, regs->CT, sizeof(u8) * 4);
      ScuDsp->RX = regs->RX;
      ScuDsp->RY = regs->RY;
      ScuDsp->RA0 = regs->RA0;
      ScuDsp->WA0 = regs->WA0;

      ScuDsp->AC.all = regs->AC.all;
      ScuDsp->P.all = regs->P.all;
      ScuDsp->ALU.all = regs->ALU.all;
      ScuDsp->MUL.all = regs->MUL.all;
   }
}

//////////////////////////////////////////////////////////////////////////////

void ScuDspSetBreakpointCallBack(void (*func)(u32)) {
   ScuBP->BreakpointCallBack = func;
}

//////////////////////////////////////////////////////////////////////////////

int ScuDspAddCodeBreakpoint(u32 addr) {
   int i;

   if (ScuBP->numcodebreakpoints < MAX_BREAKPOINTS) {
      // Make sure it isn't already on the list
      for (i = 0; i < ScuBP->numcodebreakpoints; i++)
      {
         if (addr == ScuBP->codebreakpoint[i].addr)
            return -1;
      }

      ScuBP->codebreakpoint[ScuBP->numcodebreakpoints].addr = addr;
      ScuBP->numcodebreakpoints++;

      return 0;
   }

   return -1;
}

//////////////////////////////////////////////////////////////////////////////

static void ScuDspSortCodeBreakpoints(void) {
   int i, i2;
   u32 tmp;

   for (i = 0; i < (MAX_BREAKPOINTS-1); i++)
   {
      for (i2 = i+1; i2 < MAX_BREAKPOINTS; i2++)
      {
         if (ScuBP->codebreakpoint[i].addr == 0xFFFFFFFF &&
            ScuBP->codebreakpoint[i2].addr != 0xFFFFFFFF)
         {
            tmp = ScuBP->codebreakpoint[i].addr;
            ScuBP->codebreakpoint[i].addr = ScuBP->codebreakpoint[i2].addr;
            ScuBP->codebreakpoint[i2].addr = tmp;
         }
      }
   } 
}

//////////////////////////////////////////////////////////////////////////////

int ScuDspDelCodeBreakpoint(u32 addr) {
   int i;

   if (ScuBP->numcodebreakpoints > 0) {
      for (i = 0; i < ScuBP->numcodebreakpoints; i++) {
         if (ScuBP->codebreakpoint[i].addr == addr)
         {
            ScuBP->codebreakpoint[i].addr = 0xFFFFFFFF;
            ScuDspSortCodeBreakpoints();
            ScuBP->numcodebreakpoints--;
            return 0;
         }
      }
   }
   
   return -1;
}

//////////////////////////////////////////////////////////////////////////////

scucodebreakpoint_struct *ScuDspGetBreakpointList(void) {
   return ScuBP->codebreakpoint;
}

//////////////////////////////////////////////////////////////////////////////

void ScuDspClearCodeBreakpoints(void) {
   int i;
   for (i = 0; i < MAX_BREAKPOINTS; i++)
      ScuBP->codebreakpoint[i].addr = 0xFFFFFFFF;

   ScuBP->numcodebreakpoints = 0;
}

//////////////////////////////////////////////////////////////////////////////

u8 FASTCALL ScuReadByte(u32 addr) {
   addr &= 0xFF;

   switch(addr) {
      case 0xA7:
         return (ScuRegs->IST & 0xFF);
      default:
         LOG("Unhandled SCU Register byte read %08X\n", addr);
         return 0;
   }

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL ScuReadWord(u32 addr) {
   addr &= 0xFF;
   LOG("Unhandled SCU Register word read %08X\n", addr);

   return 0;
}

//////////////////////////////////////////////////////////////////////////////

void scu_dsp_int_set_program(u32 val)
{
   ScuDsp->ProgramRam[ScuDsp->PC] = val;
   ScuDsp->PC++;
   ScuDsp->ProgControlPort.part.P = ScuDsp->PC;
}

void scu_dsp_int_set_data_address(u32 val)
{
   ScuDsp->DataRamPage = (val >> 6) & 3;
   ScuDsp->DataRamReadAddress = val & 0x3F;
}

void scu_dsp_int_set_data_ram_data(u32 val)
{
#ifdef MERCURYGX2_DEBUG_WRAM_WATCH
   if (ScuDsp->ProgControlPort.part.EX && getenv("MGX_DSP_RANGE"))
      fprintf(stderr, "DSPDROP data write while running page=%u addr=%02x val=%08x dsp_pc=%02x\n", (unsigned)ScuDsp->DataRamPage, (unsigned)ScuDsp->DataRamReadAddress, (unsigned)val, (unsigned)ScuDsp->PC);
#endif
   if (!ScuDsp->ProgControlPort.part.EX) {
      ScuDsp->MD[ScuDsp->DataRamPage][ScuDsp->DataRamReadAddress] = val;
      ScuDsp->DataRamReadAddress++;
   }
}

void scu_dsp_int_set_program_control(u32 val)
{
#ifdef MERCURYGX2_DEBUG_WRAM_WATCH
   if (getenv("MGX_DSP_RANGE") && ((val >> 16) & 1)) fprintf(stderr, "DSPSTART val=%08x was_running=%u dsp_pc=%02x\n", (unsigned)val, (unsigned)ScuDsp->ProgControlPort.part.EX, (unsigned)ScuDsp->PC);
#endif
   ScuDsp->ProgControlPort.all = (ScuDsp->ProgControlPort.all & 0x00FC0000) | (val & 0x060380FF);

   if (ScuDsp->ProgControlPort.part.LE) {
      // set pc
      ScuDsp->PC = (u8)ScuDsp->ProgControlPort.part.P;
#ifdef MERCURYGX2_SCU_DSP_LOOP_EXACT
      mgx_dsp_loop_reset(); /* Mednafen: a PC write refetches, not looped */
#endif
      LOG("scu\t: DSP set pc = %02X\n", ScuDsp->PC);
   }
}
u32 scu_dsp_int_get_program_control()
{
   return (ScuDsp->ProgControlPort.all & 0x00FD00FF);
}

u32 scu_dsp_int_get_data_ram()
{
   if (!ScuDsp->ProgControlPort.part.EX)
      return ScuDsp->MD[ScuDsp->DataRamPage][ScuDsp->DataRamReadAddress++];

   return 0;
}

void scu_dsp_init()
{
   scu_dsp_inf.get_data_ram = scu_dsp_int_get_data_ram;
   scu_dsp_inf.get_program_control = scu_dsp_int_get_program_control;
   scu_dsp_inf.set_data_address = scu_dsp_int_set_data_address;
   scu_dsp_inf.set_data_ram_data = scu_dsp_int_set_data_ram_data;
   scu_dsp_inf.set_program = scu_dsp_int_set_program;
   scu_dsp_inf.set_program_control = scu_dsp_int_set_program_control;
}

u32 FASTCALL ScuReadLong(u32 addr) {
   addr &= 0xFF;
#ifdef MERCURYGX2_SCU_DSP_SYNC
   if ((addr & 0xF0) == 0x80)
      ScuDspSync();
#endif
   //LOG("Scu read %08X:%08X\n", addr);
   switch(addr) {
      case 0:
         return ScuRegs->D0R;
      case 4:
         return ScuRegs->D0W;
      case 8:
         return ScuRegs->D0C;
      case 0x20:
         return ScuRegs->D1R;
      case 0x24:
         return ScuRegs->D1W;
      case 0x28:
         return ScuRegs->D1C;
      case 0x40:
         return ScuRegs->D2R;
      case 0x44:
         return ScuRegs->D2W;
      case 0x48:
         return ScuRegs->D2C;
      case 0x7C:
#ifdef MERCURYGX2_SCU_DSTA_LEVELS
         return scu_dsta_read();
#else
         return ScuRegs->DSTA;
#endif
      case 0x80: // DSP Program Control Port
         return scu_dsp_inf.get_program_control();
      case 0x8C: // DSP Data Ram Data Port
         return scu_dsp_inf.get_data_ram();
      case 0xA4:
         return ScuRegs->IST;
      case 0xA8:
         return ScuRegs->AIACK;
      case 0xC4:
         return ScuRegs->RSEL;
      case 0xC8:
         return ScuRegs->VER;
      default:
         LOG("Unhandled SCU Register long read %08X\n", addr);
         return 0;
   }
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL ScuWriteByte(u32 addr, u8 val) {
   addr &= 0xFF;
   switch(addr) {
      case 0xA7:
         ScuRegs->IST &= (0xFFFFFF00 | val); // double check this
         return;
      default:
         LOG("Unhandled SCU Register byte write %08X\n", addr);
         return;
   }
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL ScuWriteWord(u32 addr, UNUSED u16 val) {
   addr &= 0xFF;
   LOG("Unhandled SCU Register word write %08X\n", addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL ScuWriteLong(u32 addr, u32 val) {
   addr &= 0xFF;
#ifdef MERCURYGX2_SCU_DSP_SYNC
   if ((addr & 0xF0) == 0x80)
      ScuDspSync();
#endif
	//LOG("Scu write %08X:%08X\n", addr, val);
   switch(addr) {
      case 0:
         ScuRegs->D0R = val;
         break;
      case 4:
         ScuRegs->D0W = val;
#ifdef MERCURYGX2_SCSP_KEYLOG
         { extern unsigned long long mercury_saturn_frames(void); static long from = -2; /* diagnosis (round 105) */
           if (from == -2) { const char *e = getenv("MGX_DMA_LOG"); from = e ? atol(e) : -1; }
           if (from >= 0 && (long)mercury_saturn_frames() >= from)
              fprintf(stderr, "SCUD0W f=%llu v=%08x pc=%08x pr=%08x r=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n", mercury_saturn_frames(), (unsigned)val, (unsigned)MSH2->regs.PC, (unsigned)MSH2->regs.PR,
                 (unsigned)MSH2->regs.R[0],(unsigned)MSH2->regs.R[1],(unsigned)MSH2->regs.R[2],(unsigned)MSH2->regs.R[3],(unsigned)MSH2->regs.R[4],(unsigned)MSH2->regs.R[5],(unsigned)MSH2->regs.R[6],(unsigned)MSH2->regs.R[7]);
           if (from >= 0 && (long)mercury_saturn_frames() >= from) { int k; fprintf(stderr, "SCUD0W stack r15=%08x:", (unsigned)MSH2->regs.R[15]); for (k = 0; k < 48; k++) fprintf(stderr, " %08x", (unsigned)MappedMemoryReadLongNocache(MSH2, MSH2->regs.R[15] + 4 * k)); fprintf(stderr, " r8-14=%08x,%08x,%08x,%08x,%08x,%08x,%08x\n", (unsigned)MSH2->regs.R[8],(unsigned)MSH2->regs.R[9],(unsigned)MSH2->regs.R[10],(unsigned)MSH2->regs.R[11],(unsigned)MSH2->regs.R[12],(unsigned)MSH2->regs.R[13],(unsigned)MSH2->regs.R[14]); } }
#endif
         break;
      case 8:
         ScuRegs->D0C = val;
         break;
      case 0xC:
         ScuRegs->D0AD = val;
         break;
      case 0x10:
		  if ((val & 0x1) && ((ScuRegs->D0MD&0x7)==0x7) )
         {
            if (yabsys.use_scu_dma_timing)
               scu_insert_dma(ScuRegs->D0R, ScuRegs->D0W, ScuRegs->D0C, ScuRegs->D0AD, ScuRegs->D0MD, 0);
            else
            {
               scudmainfo_struct dmainfo;

               dmainfo.mode = 0;
               dmainfo.ReadAddress = ScuRegs->D0R;
               dmainfo.WriteAddress = ScuRegs->D0W;
               dmainfo.TransferNumber = ScuRegs->D0C;
               dmainfo.AddValue = ScuRegs->D0AD;
               dmainfo.ModeAddressUpdate = ScuRegs->D0MD;

               ScuDMA(&dmainfo);
            }
         }
         ScuRegs->D0EN = val;
         break;
      case 0x14:
         ScuRegs->D0MD = val;
         break;
      case 0x20:
         ScuRegs->D1R = val;
         break;
      case 0x24:
         ScuRegs->D1W = val;
         break;
      case 0x28:
         ScuRegs->D1C = val;
         break;
      case 0x2C:
         ScuRegs->D1AD = val;
         break;
      case 0x30:
		  if ((val & 0x1) && ((ScuRegs->D1MD&0x07) == 0x7))
         {
            if (yabsys.use_scu_dma_timing)
               scu_insert_dma(ScuRegs->D1R, ScuRegs->D1W, ScuRegs->D1C, ScuRegs->D1AD, ScuRegs->D1MD, 1);
            else
            {
               scudmainfo_struct dmainfo;

               dmainfo.mode = 1;
               dmainfo.ReadAddress = ScuRegs->D1R;
               dmainfo.WriteAddress = ScuRegs->D1W;
               dmainfo.TransferNumber = ScuRegs->D1C;
               dmainfo.AddValue = ScuRegs->D1AD;
               dmainfo.ModeAddressUpdate = ScuRegs->D1MD;

               ScuDMA(&dmainfo);
            }
         }
         ScuRegs->D1EN = val;
         break;
      case 0x34:
         ScuRegs->D1MD = val;
         break;
      case 0x40:
         ScuRegs->D2R = val;
         break;
      case 0x44:
         ScuRegs->D2W = val;
         break;
      case 0x48:
         ScuRegs->D2C = val;
         break;
      case 0x4C:
         ScuRegs->D2AD = val;
         break;
      case 0x50:
		  if ((val & 0x1) && ((ScuRegs->D2MD & 0x7) == 0x7))
         {
            if (yabsys.use_scu_dma_timing)
               scu_insert_dma(ScuRegs->D2R, ScuRegs->D2W, ScuRegs->D2C, ScuRegs->D2AD, ScuRegs->D2MD, 2);
            else
            {
               scudmainfo_struct dmainfo;

               dmainfo.mode = 2;
               dmainfo.ReadAddress = ScuRegs->D2R;
               dmainfo.WriteAddress = ScuRegs->D2W;
               dmainfo.TransferNumber = ScuRegs->D2C;
               dmainfo.AddValue = ScuRegs->D2AD;
               dmainfo.ModeAddressUpdate = ScuRegs->D2MD;

               ScuDMA(&dmainfo);
            }
         }
         ScuRegs->D2EN = val;
         break;
      case 0x54:
         ScuRegs->D2MD = val;
         break;
      case 0x60:
         ScuRegs->DSTP = val;
         break;
      case 0x80: // DSP Program Control Port
         LOG("scu\t: wrote %08X to DSP Program Control Port\n", val);
         scu_dsp_inf.set_program_control(val);
#if DEBUG
         if (ScuDsp->ProgControlPort.part.EX)
            LOG("scu\t: DSP executing: PC = %02X\n", ScuDsp->PC);
#endif
         break;
      case 0x84: // DSP Program Ram Data Port
//         LOG("scu\t: wrote %08X to DSP Program ram offset %02X\n", val, ScuDsp->PC);
         scu_dsp_inf.set_program(val);
         break;
      case 0x88: // DSP Data Ram Address Port
         scu_dsp_inf.set_data_address(val);
         break;
      case 0x8C: // DSP Data Ram Data Port
//         LOG("scu\t: wrote %08X to DSP Data Ram Data Port Page %d offset %02X\n", val, ScuDsp->DataRamPage, ScuDsp->DataRamReadAddress);
         scu_dsp_inf.set_data_ram_data(val);
         break;
      case 0x90:
         ScuRegs->T0C = val;
         break;
      case 0x94:
         ScuRegs->T1S = val;
         break;
      case 0x98:
         ScuRegs->T1MD = val;
         break;
      case 0xA0:
         ScuRegs->IMS = val;
		 //LOG("scu\t: IMS = %02X\n", val);
         ScuTestInterruptMask();
         break;
      case 0xA4:
         ScuRegs->IST &= val;
         break;
      case 0xA8:
         ScuRegs->AIACK = val;
         break;
      case 0xB0:
         ScuRegs->ASR0 = val;
         break;
      case 0xB4:
         ScuRegs->ASR1 = val;
         break;
      case 0xB8:
         ScuRegs->AREF = val;
         break;
      case 0xC4:
         ScuRegs->RSEL = val;
         break;
      default:
         LOG("Unhandled SCU Register long write %08X\n", addr);
         break;
   }
}


u8 FASTCALL Sh2ScuReadByte(SH2_struct *sh, u32 addr) {
   return ScuReadByte(addr);
}

//////////////////////////////////////////////////////////////////////////////

u16 FASTCALL Sh2ScuReadWord(SH2_struct *sh, u32 addr) {
   return ScuReadWord(addr);
}

//////////////////////////////////////////////////////////////////////////////

u32 FASTCALL Sh2ScuReadLong(SH2_struct *sh, u32 addr) {
   return ScuReadLong(addr);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2ScuWriteByte(SH2_struct *sh, u32 addr, u8 val) {
   ScuWriteByte(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2ScuWriteWord(SH2_struct *sh, u32 addr, UNUSED u16 val) {
   ScuWriteWord(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void FASTCALL Sh2ScuWriteLong(SH2_struct *sh, u32 addr, u32 val) {
   ScuWriteLong(addr, val);
}

//////////////////////////////////////////////////////////////////////////////

void ScuTestInterruptMask()
{
   unsigned int i, i2;

   // Handle SCU interrupts
   for (i = 0; i < ScuRegs->NumberOfInterrupts; i++)
   {
      if (!(ScuRegs->IMS & ScuRegs->interrupts[ScuRegs->NumberOfInterrupts-1-i].mask))
      {
         SH2SendInterrupt(MSH2, ScuRegs->interrupts[ScuRegs->NumberOfInterrupts-1-i].vector, ScuRegs->interrupts[ScuRegs->NumberOfInterrupts-1-i].level);
         ScuRegs->IST &= ~ScuRegs->interrupts[ScuRegs->NumberOfInterrupts-1-i].statusbit;

         // Shorten list
         for (i2 = ScuRegs->NumberOfInterrupts-1-i; i2 < (ScuRegs->NumberOfInterrupts-1); i2++)
            memcpy(&ScuRegs->interrupts[i2], &ScuRegs->interrupts[i2+1], sizeof(scuinterrupt_struct));

         ScuRegs->NumberOfInterrupts--;
         break;
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

static void ScuQueueInterrupt(u8 vector, u8 level, u16 mask, u32 statusbit)
{
   u32 i, i2;
   scuinterrupt_struct tmp;

   // Make sure interrupt doesn't already exist
   for (i = 0; i < ScuRegs->NumberOfInterrupts; i++)
   {
      if (ScuRegs->interrupts[i].vector == vector)
         return;
   }

   ScuRegs->interrupts[ScuRegs->NumberOfInterrupts].vector = vector;
   ScuRegs->interrupts[ScuRegs->NumberOfInterrupts].level = level;
   ScuRegs->interrupts[ScuRegs->NumberOfInterrupts].mask = mask;
   ScuRegs->interrupts[ScuRegs->NumberOfInterrupts].statusbit = statusbit;
   ScuRegs->NumberOfInterrupts++;

   // Sort interrupts
   for (i = 0; i < (ScuRegs->NumberOfInterrupts-1); i++)
   {
      for (i2 = i+1; i2 < ScuRegs->NumberOfInterrupts; i2++)
      {
         if (ScuRegs->interrupts[i].level > ScuRegs->interrupts[i2].level)
         {
            memcpy(&tmp, &ScuRegs->interrupts[i], sizeof(scuinterrupt_struct));
            memcpy(&ScuRegs->interrupts[i], &ScuRegs->interrupts[i2], sizeof(scuinterrupt_struct));
            memcpy(&ScuRegs->interrupts[i2], &tmp, sizeof(scuinterrupt_struct));
         }
      }
   }
}

//////////////////////////////////////////////////////////////////////////////

static INLINE void SendInterrupt(u8 vector, u8 level, u16 mask, u32 statusbit) {

	if (!(ScuRegs->IMS & mask)){
		//if (vector != 0x41) LOG("INT %d", vector);
		SH2SendInterrupt(MSH2, vector, level);
	}
	else
   {
      ScuQueueInterrupt(vector, level, mask, statusbit);
      ScuRegs->IST |= statusbit;
   }
}

// 3.2 DMA control register
static INLINE void ScuChekIntrruptDMA(int id){

	if ((ScuRegs->D0EN & 0x100) && (ScuRegs->D0MD & 0x07) == id){
		scudmainfo_struct dmainfo;
		dmainfo.mode = 0;
		dmainfo.ReadAddress = ScuRegs->D0R;
		dmainfo.WriteAddress = ScuRegs->D0W;
		dmainfo.TransferNumber = ScuRegs->D0C;
		dmainfo.AddValue = ScuRegs->D0AD;
		dmainfo.ModeAddressUpdate = ScuRegs->D0MD;
		ScuDMA(&dmainfo);
		ScuRegs->D0EN = 0;
	}
	if ((ScuRegs->D1EN & 0x100) && (ScuRegs->D1MD & 0x07) == id){
		scudmainfo_struct dmainfo;
		dmainfo.mode = 1;
		dmainfo.ReadAddress = ScuRegs->D1R;
		dmainfo.WriteAddress = ScuRegs->D1W;
		dmainfo.TransferNumber = ScuRegs->D1C;
		dmainfo.AddValue = ScuRegs->D1AD;
		dmainfo.ModeAddressUpdate = ScuRegs->D1MD;
		ScuDMA(&dmainfo);
		ScuRegs->D1EN = 0;
	}
	if ((ScuRegs->D2EN & 0x100) && (ScuRegs->D2MD & 0x07) == id){
		scudmainfo_struct dmainfo;
		dmainfo.mode = 2;
		dmainfo.ReadAddress = ScuRegs->D2R;
		dmainfo.WriteAddress = ScuRegs->D2W;
		dmainfo.TransferNumber = ScuRegs->D2C;
		dmainfo.AddValue = ScuRegs->D0AD;
		dmainfo.ModeAddressUpdate = ScuRegs->D2MD;
		ScuDMA(&dmainfo);
		ScuRegs->D2EN = 0;
	}
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendVBlankIN(void) {
   SendInterrupt(0x40, 0xF, 0x0001, 0x0001);
   ScuChekIntrruptDMA(0);
}


//////////////////////////////////////////////////////////////////////////////

void ScuSendVBlankOUT(void) {
   SendInterrupt(0x41, 0xE, 0x0002, 0x0002);
   ScuRegs->timer0 = 0;
   if (ScuRegs->T1MD & 0x1)
   {
      if (ScuRegs->timer0 == ScuRegs->T0C)
         ScuSendTimer0();
   }
   ScuChekIntrruptDMA(1);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendHBlankIN(void) {
   SendInterrupt(0x42, 0xD, 0x0004, 0x0004);

   ScuRegs->timer0++;
   if (ScuRegs->T1MD & 0x1)
   {
      // if timer0 equals timer 0 compare register, do an interrupt
      if (ScuRegs->timer0 == ScuRegs->T0C)
         ScuSendTimer0();

      // FIX ME - Should handle timer 1 as well
   }
   ScuChekIntrruptDMA(2);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendTimer0(void) {
   SendInterrupt(0x43, 0xC, 0x0008, 0x00000008);
   ScuChekIntrruptDMA(3);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendTimer1(void) {
   SendInterrupt(0x44, 0xB, 0x0010, 0x00000010);
   ScuChekIntrruptDMA(4);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendDSPEnd(void) {
   SendInterrupt(0x45, 0xA, 0x0020, 0x00000020);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendSoundRequest(void) {
   SendInterrupt(0x46, 0x9, 0x0040, 0x00000040);
   ScuChekIntrruptDMA(5);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendSystemManager(void) {
   SendInterrupt(0x47, 0x8, 0x0080, 0x00000080);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendPadInterrupt(void) {
   SendInterrupt(0x48, 0x8, 0x0100, 0x00000100);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendLevel2DMAEnd(void) {
   SendInterrupt(0x49, 0x6, 0x0200, 0x00000200);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendLevel1DMAEnd(void) {
   SendInterrupt(0x4A, 0x6, 0x0400, 0x00000400);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendLevel0DMAEnd(void) {
   SendInterrupt(0x4B, 0x5, 0x0800, 0x00000800);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendDMAIllegal(void) {
   SendInterrupt(0x4C, 0x3, 0x1000, 0x00001000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendDrawEnd(void) {
   SendInterrupt(0x4D, 0x2, 0x2000, 0x00002000);
   ScuChekIntrruptDMA(6);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt00(void) {
   SendInterrupt(0x50, 0x7, 0x8000, 0x00010000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt01(void) {
   SendInterrupt(0x51, 0x7, 0x8000, 0x00020000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt02(void) {
   SendInterrupt(0x52, 0x7, 0x8000, 0x00040000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt03(void) {
   SendInterrupt(0x53, 0x7, 0x8000, 0x00080000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt04(void) {
   SendInterrupt(0x54, 0x4, 0x8000, 0x00100000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt05(void) {
   SendInterrupt(0x55, 0x4, 0x8000, 0x00200000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt06(void) {
   SendInterrupt(0x56, 0x4, 0x8000, 0x00400000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt07(void) {
   SendInterrupt(0x57, 0x4, 0x8000, 0x00800000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt08(void) {
   SendInterrupt(0x58, 0x1, 0x8000, 0x01000000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt09(void) {
   SendInterrupt(0x59, 0x1, 0x8000, 0x02000000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt10(void) {
   SendInterrupt(0x5A, 0x1, 0x8000, 0x04000000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt11(void) {
   SendInterrupt(0x5B, 0x1, 0x8000, 0x08000000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt12(void) {
   SendInterrupt(0x5C, 0x1, 0x8000, 0x10000000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt13(void) {
   SendInterrupt(0x5D, 0x1, 0x8000, 0x20000000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt14(void) {
   SendInterrupt(0x5E, 0x1, 0x8000, 0x40000000);
}

//////////////////////////////////////////////////////////////////////////////

void ScuSendExternalInterrupt15(void) {
   SendInterrupt(0x5F, 0x1, 0x8000, 0x80000000);
}

//////////////////////////////////////////////////////////////////////////////

int ScuSaveState(FILE *fp)
{
   int offset;
   IOCheck_struct check = { 0, 0 };

   offset = StateWriteHeader(fp, "SCU ", 1);

   // Write registers and internal variables
   ywrite(&check, (void *)ScuRegs, sizeof(Scu), 1, fp);

   // Write DSP area
   ywrite(&check, (void *)ScuDsp, sizeof(scudspregs_struct), 1, fp);

   return StateFinishHeader(fp, offset);
}

//////////////////////////////////////////////////////////////////////////////

int ScuLoadState(FILE *fp, UNUSED int version, int size)
{
   IOCheck_struct check = { 0, 0 };

   // Read registers and internal variables
   yread(&check, (void *)ScuRegs, sizeof(Scu), 1, fp);

   // Read DSP area
   yread(&check, (void *)ScuDsp, sizeof(scudspregs_struct), 1, fp);

   return size;
}

//////////////////////////////////////////////////////////////////////////////
