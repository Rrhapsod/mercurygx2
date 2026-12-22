/*  Copyright 2015 Theo Berkau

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

#include "scsp.h"
#include "scspdsp.h"

struct ScspDsp
{
   u16 coef[64];
   u16 madrs[32];
   u64 mpro[128];
   s32 temp[128];
   s32 mems[32];
   s32 mixs[16];
   s16 efreg[16];
   s16 exts[2];

   u32 mdec_ct;
   s32 inputs;
   s32 b;
   s32 x;
   s16 y;
   s32 acc;
   s32 shifted;
   s32 y_reg;
   u16 frc_reg;
   u16 adrs_reg;

   s32 mul_out;

   u32 mrd_value;

   int rbl;
   int rbp;

   int need_read;
   int need_nofl;
   u32 io_addr;
   int need_write;
   u16 write_data;
} scsp_dsp;

struct ScspDspInterface dsp_inf;

//saturate 24 bit signed integer
static INLINE s32 saturate_24(s32 value)
{
   if (value > 8388607)
      value = 8388607;

   if (value < (-8388608))
      value = (-8388608);

   return value;
}

#ifdef MERCURYGX2_SCSP_DSP
/* 78: the steps after the last non-zero instruction write nothing; one
 * more step completes its pending memory access and leaves ACC as all the
 * remaining zero steps would (they compute the same value). */
static int mgx_dsp_steps = 0; /* number of live steps in mgx_dsp_live */
/* Decoded program and Mednafen's liveness pass (SS_SCSP_DecodeMPROG): a step
 * whose only effect is SFT_REG/INPUTS that the next step does not observe is
 * skipped; the step after a RAM access always runs (it commits it). */
enum { MF_NXADDR = 1 << 0, MF_ADRGB = 1 << 1, MF_NOFL = 1 << 2, MF_BSEL = 1 << 3, MF_ZERO = 1 << 4, MF_NEGB = 1 << 5,
       MF_YRL = 1 << 6, MF_SHFT0 = 1 << 7, MF_SHFT1 = 1 << 8, MF_FRCL = 1 << 9, MF_ADRL = 1 << 10, MF_EWT = 1 << 11,
       MF_MRT = 1 << 12, MF_MWT = 1 << 13, MF_TABLE = 1 << 14, MF_IWT = 1 << 15, MF_XSEL = 1 << 16, MF_TWT = 1 << 17 };
struct MgxDspStep { u32 flags; u8 masa, cra, ewa, iwa, ira, ysel, twa, tra; };
static struct MgxDspStep mgx_dsp_dec[128];
static u8 mgx_dsp_live[128];
static void mgx_dsp_recount(void)
{
   int i; u8 live[128];
   for (i = 0; i < 128; ++i)
   {
      const u64 v = scsp_dsp.mpro[i];
      struct MgxDspStep *d = &mgx_dsp_dec[i];
      u32 f = 0;
      d->masa = (u8)((v >> 2) & 0x1F); d->cra = (u8)((v >> 9) & 0x3F); d->ewa = (u8)((v >> 24) & 0xF); d->iwa = (u8)((v >> 32) & 0x1F);
      d->ira = (u8)((v >> 38) & 0x3F); d->ysel = (u8)((v >> 45) & 3); d->twa = (u8)((v >> 48) & 0x7F); d->tra = (u8)((v >> 56) & 0x7F);
      if (v & 1) f |= MF_NXADDR;
      if ((v >> 1) & 1) f |= MF_ADRGB;
      if ((v >> 8) & 1) f |= MF_NOFL;
      if ((v >> 16) & 1) f |= MF_BSEL;
      if ((v >> 17) & 1) f |= MF_ZERO;
      if ((v >> 18) & 1) f |= MF_NEGB;
      if ((v >> 19) & 1) f |= MF_YRL;
      if ((v >> 20) & 1) f |= MF_SHFT0;
      if ((v >> 21) & 1) f |= MF_SHFT1;
      if ((v >> 22) & 1) f |= MF_FRCL;
      if ((v >> 23) & 1) f |= MF_ADRL;
      if ((v >> 28) & 1) f |= MF_EWT;
      if ((v >> 29) & 1) f |= MF_MRT;
      if ((v >> 30) & 1) f |= MF_MWT;
      if ((v >> 31) & 1) f |= MF_TABLE;
      if ((v >> 37) & 1) f |= MF_IWT;
      if ((v >> 47) & 1) f |= MF_XSEL;
      if ((v >> 55) & 1) f |= MF_TWT;
      d->flags = f;
   }
   for (i = 0; i < 128; ++i)
   {
      const struct MgxDspStep *c = &mgx_dsp_dec[i], *n = &mgx_dsp_dec[(i + 1) & 0x7F];
      const u32 nf = n->flags;
      const int other_writes = (c->flags & (MF_FRCL | MF_YRL | MF_ADRL | MF_TWT | MF_IWT | MF_EWT | MF_MRT | MF_MWT)) != 0;
      const int sft_observed = (nf & (MF_EWT | MF_TWT | MF_FRCL | MF_ADRL | MF_MWT | MF_BSEL)) != 0;
      const int cur_writes_inputs = !((c->ira & 0x30) == 0x30 && (c->ira & 0x0E) != 0);
      const int nxt_preserves_inputs = (n->ira & 0x30) == 0x30 && (n->ira & 0x0E) != 0;
      const int nxt_uses_inputs = (nf & MF_YRL) || (nf & MF_XSEL) || ((nf & MF_ADRL) && !((nf & MF_SHFT0) && (nf & MF_SHFT1)));
      live[i] = (u8)(other_writes || sft_observed || (cur_writes_inputs && nxt_preserves_inputs && nxt_uses_inputs));
   }
   for (i = 0; i < 128; ++i) if (mgx_dsp_dec[i].flags & (MF_MRT | MF_MWT)) live[(i + 1) & 0x7F] = 1;
   mgx_dsp_steps = 0;
   for (i = 0; i < 128; ++i) if (live[i]) mgx_dsp_live[mgx_dsp_steps++] = (u8)i;
}
#endif
#ifdef MERCURYGX2_SCSP_DSP
/* MercuryGX2 78: one DSP step with Mednafen's semantics (ss/scsp.inc,
 * SS_SCSP_RunDSPStep; GPL-2.0-or-later): 26-bit SFT_REG saturated to 24 bits
 * by the shifter, 13-bit signed Y, 16-bit ring-buffer address with a signed
 * ADRS_REG, sign-extended NOFL reads and Mednafen's DSP float conversions.
 * State reuse: acc = SFT_REG, temp/mems/mrd_value hold sign-extended 24-bit
 * values, need_read = 0/1 (float)/2 (NOFL), io_addr = RWAddr (words). */
static INLINE s32 mgx_sx(u32 v, unsigned bits) { return (s32)(v << (32 - bits)) >> (32 - bits); }
static INLINE u32 mgx_dspfloat_to_int(u16 inv)
{
   const u32 sign_xor = (u32)((s32)((u32)(inv & 0x8000) << 16) >> 1);
   const u32 e = (inv >> 11) & 0xF;
   u32 ret = inv & 0x7FF;
   if (e < 12) ret |= 0x800;
   ret <<= 11 + 8;
   ret ^= sign_xor;
   return (u32)((s32)ret >> (8 + (e > 11 ? 11 : e)));
}
static INLINE u32 mgx_int_to_dspfloat(u32 inv)
{
   const u32 invsl8 = inv << 8;
   const u32 sign_xor = (u32)((s32)invsl8 >> 31);
   const u32 e = (u32)__builtin_clz(((invsl8 ^ sign_xor) << 1) | (1u << 19));
   const u32 shift = e - (e == 12);
   u32 ret = (u32)((s32)invsl8 >> (19 - shift));
   ret &= 0x87FF;
   ret |= e << 11;
   return ret;
}
static void mgx_dsp_step(struct ScspDsp *dsp, int step, u8 *sound_ram)
{
   u16 *ram = (u16 *)sound_ram;
   const struct MgxDspStep *d = &mgx_dsp_dec[step];
   const u32 f = d->flags;
   const unsigned shft0 = (f & MF_SHFT0) != 0, shft1 = (f & MF_SHFT1) != 0;
   const unsigned ira = d->ira, ysel = d->ysel, cra = d->cra;
   const unsigned twaddr = (d->twa + dsp->mdec_ct) & 0x7F, traddr = (d->tra + dsp->mdec_ct) & 0x7F;
   s32 inputs, shifter, temp, x;
   u16 y, addr;

   if (ira & 0x20) {
      if (ira & 0x10) { if (!(ira & 0xE)) dsp->inputs = (s32)((u32)(s32)dsp->exts[ira & 1] << 8); }
      else dsp->inputs = (s32)((u32)mgx_sx((u32)dsp->mixs[ira & 0xF], 20) << 4);
   } else dsp->inputs = dsp->mems[ira & 0x1F];
   inputs = dsp->inputs;

   if (ysel == 0) y = dsp->frc_reg;
   else if (ysel == 1) y = dsp->coef[cra];
   else if (ysel == 2) y = (u16)((dsp->y_reg >> 11) & 0x1FFF);
   else y = (u16)((dsp->y_reg >> 4) & 0xFFF);

   if (f & MF_YRL) dsp->y_reg = inputs & 0xFFFFFF;

   shifter = (s32)((u32)mgx_sx((u32)dsp->acc, 26) << (shft0 ^ shft1));
   if (!shft1) { if (shifter > 0x7FFFFF) shifter = 0x7FFFFF; else if (shifter < -0x800000) shifter = 0x800000; }
   shifter = mgx_sx((u32)shifter, 24);

   if (f & MF_FRCL) dsp->frc_reg = (shft0 & shft1) ? (u16)(shifter & 0xFFF) : (u16)((shifter >> 11) & 0x1FFF);

   temp = dsp->temp[traddr];
   x = (f & MF_XSEL) ? inputs : temp;
   {  const u32 product = (u32)(((s64)mgx_sx(y, 13) * x) >> 12);
      u32 sga = (f & MF_BSEL) ? (u32)dsp->acc : (u32)temp;
      if (f & MF_NEGB) sga = 0u - sga;
      if (f & MF_ZERO) sga = 0;
      dsp->acc = (s32)((product + sga) & 0x3FFFFFF); }

   if (f & MF_EWT) dsp->efreg[d->ewa] = (s16)(shifter >> 8);
   if (f & MF_TWT) dsp->temp[twaddr] = shifter;
   if (f & MF_IWT) dsp->mems[d->iwa] = (s32)dsp->mrd_value;

   if (dsp->need_read) {
      const u16 t = ram[dsp->io_addr & 0x3FFFF];
      dsp->mrd_value = (dsp->need_read == 2) ? (u32)((s32)(s16)t << 8) : mgx_dspfloat_to_int(t);
      dsp->need_read = 0;
   } else if (dsp->need_write) {
      if (!(dsp->io_addr & 0x40000)) ram[dsp->io_addr & 0x3FFFF] = dsp->write_data;
      dsp->need_write = 0;
   }

   addr = (u16)dsp->madrs[d->masa];
   addr = (u16)(addr + ((f & MF_NXADDR) ? 1 : 0));
   if (f & MF_ADRGB) addr = (u16)(addr + mgx_sx(dsp->adrs_reg, 12));
   if (!(f & MF_TABLE)) { addr = (u16)(addr + dsp->mdec_ct); addr &= (u16)((0x2000u << dsp->rbl) - 1); }
   dsp->io_addr = ((u32)addr + ((u32)dsp->rbp << 12)) & 0x7FFFF;
   if (f & MF_MRT) dsp->need_read = (f & MF_NOFL) ? 2 : 1;
   if (f & MF_MWT) { dsp->need_write = 1; dsp->write_data = (f & MF_NOFL) ? (u16)(shifter >> 8) : (u16)mgx_int_to_dspfloat((u32)shifter); }

   if (f & MF_ADRL) dsp->adrs_reg = (shft0 & shft1) ? (u16)((shifter >> 12) & 0xFFF) : (u16)((inputs >> 16) & 0xFFF);
}
#endif
#ifdef MERCURYGX2_SCSP_DSP_FAST
/* 111: the live steps of one sample in one function, with the registers
 * carried between steps (INPUTS, SFT_REG/ACC, FRC_REG, Y_REG, ADRS_REG,
 * MRD value and the pending RAM access) in locals and stored back once.
 * Same operations in the same order as mgx_dsp_step; Burning Rangers spent
 * more of its sound time in the per-step calls and state loads/stores than
 * in the 68000. */
static void mgx_dsp_run(struct ScspDsp *dsp, u8 *sound_ram)
{
   u16 *ram = (u16 *)sound_ram;
   const u32 mdec = dsp->mdec_ct, rbmask = (0x2000u << dsp->rbl) - 1, rbbase = (u32)dsp->rbp << 12;
   s32 inputs = dsp->inputs, acc = dsp->acc, y_reg = dsp->y_reg;
   u16 frc_reg = dsp->frc_reg, adrs_reg = dsp->adrs_reg, write_data = dsp->write_data;
   u32 mrd_value = dsp->mrd_value, io_addr = dsp->io_addr;
   int need_read = dsp->need_read, need_write = dsp->need_write;
   int i;
   for (i = 0; i < mgx_dsp_steps; ++i)
   {
      const struct MgxDspStep *d = &mgx_dsp_dec[mgx_dsp_live[i]];
      const u32 f = d->flags;
      const unsigned shft0 = (f & MF_SHFT0) != 0, shft1 = (f & MF_SHFT1) != 0;
      const unsigned ira = d->ira, ysel = d->ysel;
      s32 shifter, temp, x;
      u16 y, addr;

      if (ira & 0x20) {
         if (ira & 0x10) { if (!(ira & 0xE)) inputs = (s32)((u32)(s32)dsp->exts[ira & 1] << 8); }
         else inputs = (s32)((u32)mgx_sx((u32)dsp->mixs[ira & 0xF], 20) << 4);
      } else inputs = dsp->mems[ira & 0x1F];

      if (ysel == 0) y = frc_reg;
      else if (ysel == 1) y = dsp->coef[d->cra];
      else if (ysel == 2) y = (u16)((y_reg >> 11) & 0x1FFF);
      else y = (u16)((y_reg >> 4) & 0xFFF);

      if (f & MF_YRL) y_reg = inputs & 0xFFFFFF;

      shifter = (s32)((u32)mgx_sx((u32)acc, 26) << (shft0 ^ shft1));
      if (!shft1) { if (shifter > 0x7FFFFF) shifter = 0x7FFFFF; else if (shifter < -0x800000) shifter = 0x800000; }
      shifter = mgx_sx((u32)shifter, 24);

      if (f & MF_FRCL) frc_reg = (shft0 & shft1) ? (u16)(shifter & 0xFFF) : (u16)((shifter >> 11) & 0x1FFF);

      temp = dsp->temp[(d->tra + mdec) & 0x7F];
      x = (f & MF_XSEL) ? inputs : temp;
      {  const u32 product = (u32)(((s64)mgx_sx(y, 13) * x) >> 12);
         u32 sga = (f & MF_BSEL) ? (u32)acc : (u32)temp;
         if (f & MF_NEGB) sga = 0u - sga;
         if (f & MF_ZERO) sga = 0;
         acc = (s32)((product + sga) & 0x3FFFFFF); }

      if (f & MF_EWT) dsp->efreg[d->ewa] = (s16)(shifter >> 8);
      if (f & MF_TWT) dsp->temp[(d->twa + mdec) & 0x7F] = shifter;
      if (f & MF_IWT) dsp->mems[d->iwa] = (s32)mrd_value;

      if (need_read) {
         const u16 t = ram[io_addr & 0x3FFFF];
         mrd_value = (need_read == 2) ? (u32)((s32)(s16)t << 8) : mgx_dspfloat_to_int(t);
         need_read = 0;
      } else if (need_write) {
         if (!(io_addr & 0x40000)) ram[io_addr & 0x3FFFF] = write_data;
         need_write = 0;
      }

      addr = (u16)dsp->madrs[d->masa];
      addr = (u16)(addr + ((f & MF_NXADDR) ? 1 : 0));
      if (f & MF_ADRGB) addr = (u16)(addr + mgx_sx(adrs_reg, 12));
      if (!(f & MF_TABLE)) { addr = (u16)(addr + mdec); addr &= (u16)rbmask; }
      io_addr = ((u32)addr + rbbase) & 0x7FFFF;
      if (f & MF_MRT) need_read = (f & MF_NOFL) ? 2 : 1;
      if (f & MF_MWT) { need_write = 1; write_data = (f & MF_NOFL) ? (u16)(shifter >> 8) : (u16)mgx_int_to_dspfloat((u32)shifter); }

      if (f & MF_ADRL) adrs_reg = (shft0 & shft1) ? (u16)((shifter >> 12) & 0xFFF) : (u16)((inputs >> 16) & 0xFFF);
   }
   dsp->inputs = inputs; dsp->acc = acc; dsp->y_reg = y_reg;
   dsp->frc_reg = frc_reg; dsp->adrs_reg = adrs_reg; dsp->write_data = write_data;
   dsp->mrd_value = mrd_value; dsp->io_addr = io_addr;
   dsp->need_read = need_read; dsp->need_write = need_write;
}
#endif

void ScspDspExec(struct ScspDsp* dsp, int addr, u8 * sound_ram)
{
   u16* sound_ram_16 = (u16*)sound_ram;
   u64 mul_temp = 0;
   int nofl = 0;
   u32 x_temp = 0;
   s32 y_extended = 0;
#ifdef MERCURYGX2_SCSP_DSP
   /* 78: fields by shifts (Mednafen's decode). The big-endian union declares
      "u32 all" over 64-bit fields: on PowerPC every field was wrong and the
      DSP never wrote its outputs. */
   struct { struct { unsigned tra, twt, twa, xsel, ysel, ira, iwt, iwa, table, mwt, mrd, ewt, ewa,
                     adrl, frcl, shift, yrl, negb, zero, bsel, coef, masa, adreb, nxadr; } part; u64 all; } instruction;
   u32 address = 0;
   s32 shift_temp = 0;
   instruction.all = scsp_dsp.mpro[addr];
   {  const u64 v = instruction.all;
      instruction.part.nxadr = (unsigned)(v >> 0) & 1;  instruction.part.adreb = (unsigned)(v >> 1) & 1;
      instruction.part.masa = (unsigned)(v >> 2) & 0x1F; instruction.part.coef = (unsigned)(v >> 9) & 0x3F;
      instruction.part.bsel = (unsigned)(v >> 16) & 1;   instruction.part.zero = (unsigned)(v >> 17) & 1;
      instruction.part.negb = (unsigned)(v >> 18) & 1;   instruction.part.yrl = (unsigned)(v >> 19) & 1;
      instruction.part.shift = (unsigned)(v >> 20) & 3;  instruction.part.frcl = (unsigned)(v >> 22) & 1;
      instruction.part.adrl = (unsigned)(v >> 23) & 1;   instruction.part.ewa = (unsigned)(v >> 24) & 0xF;
      instruction.part.ewt = (unsigned)(v >> 28) & 1;    instruction.part.mrd = (unsigned)(v >> 29) & 1;
      instruction.part.mwt = (unsigned)(v >> 30) & 1;    instruction.part.table = (unsigned)(v >> 31) & 1;
      instruction.part.iwa = (unsigned)(v >> 32) & 0x1F; instruction.part.iwt = (unsigned)(v >> 37) & 1;
      instruction.part.ira = (unsigned)(v >> 38) & 0x3F; instruction.part.ysel = (unsigned)(v >> 45) & 3;
      instruction.part.xsel = (unsigned)(v >> 47) & 1;   instruction.part.twa = (unsigned)(v >> 48) & 0x7F;
      instruction.part.twt = (unsigned)(v >> 55) & 1;    instruction.part.tra = (unsigned)(v >> 56) & 0x7F; }
#else
   union ScspDspInstruction instruction;
   u32 address = 0;
   s32 shift_temp = 0;
   instruction.all = scsp_dsp.mpro[addr];
#endif

   nofl = (instruction.all >> 8) & 1;

   if (instruction.part.ira <= 0x1f)
      dsp->inputs = dsp->mems[instruction.part.ira & 0x1f];
   else if (instruction.part.ira >= 0x20 && instruction.part.ira <= 0x2f)
      dsp->inputs = dsp->mixs[instruction.part.ira - 0x20] << 4;
   else if (instruction.part.ira == 0x30 || instruction.part.ira == 0x31)
#ifdef MERCURYGX2_SCSP_DSP
      dsp->inputs = (s32)((u32)(s32)dsp->exts[(instruction.part.ira - 0x30) & 1] << 8); /* 78: 24-bit input (Mednafen EXTS << 8) */
#else
      dsp->inputs = dsp->exts[(instruction.part.ira - 0x30) & 1];
#endif

   if (instruction.part.iwt)
      dsp->mems[instruction.part.iwa] = dsp->mrd_value;

   if (instruction.part.bsel == 0)
   {
      s32 temp_val = dsp->temp[(instruction.part.tra + dsp->mdec_ct) & 0x7f];

      if (temp_val & 0x800000)
         temp_val |= 0x3000000;//sign extend to 26 bits

      dsp->b = temp_val;
   }
   else if (instruction.part.bsel == 1)
      dsp->b = dsp->acc;

   if (instruction.part.negb)
      dsp->b = 0 - dsp->b;

   if (instruction.part.zero)
      dsp->b = 0;

   if (instruction.part.xsel == 0)
      dsp->x = dsp->temp[(instruction.part.tra + dsp->mdec_ct) & 0x7f];
   else if (instruction.part.xsel == 1)
      dsp->x = dsp->inputs;

   if (instruction.part.ysel == 0)
      dsp->y = dsp->frc_reg;
   else if (instruction.part.ysel == 1)
   {
      dsp->y = dsp->coef[instruction.part.coef];

      if (dsp->coef[instruction.part.coef] & 0x8000)
         dsp->y |= 0xE000;
   }
   else if (instruction.part.ysel == 2)
      dsp->y = (dsp->y_reg >> 11) & 0x1FFF;
   else if (instruction.part.ysel == 3)
      dsp->y = (dsp->y_reg >> 4) & 0xFFF;

   y_extended = dsp->y;

   if (dsp->y & (1 << 12))
      y_extended |= 0xffffe000;

   if (instruction.part.yrl)
      dsp->y_reg = dsp->inputs;

   shift_temp = 0;

   if (instruction.part.shift == 0)
      shift_temp = saturate_24(dsp->acc);
   else if (instruction.part.shift == 1)
      shift_temp = saturate_24(dsp->acc * 2);
   else if (instruction.part.shift == 2)
      shift_temp = (dsp->acc * 2) & 0xffffff;
#ifdef MERCURYGX2_SCSP_DSP
   else /* 78: SHFT 3 = ACC, 24-bit, no saturation (Mednafen); was a second "== 2" */
      shift_temp = dsp->acc & 0xffffff;
#else
   else if (instruction.part.shift == 2)
      shift_temp = dsp->acc & 0xffffff;
#endif

   if (instruction.part.ewt)
      dsp->efreg[instruction.part.ewa] = (shift_temp >> 8) & 0xffff;

   x_temp = dsp->x;

   if (dsp->x & 0x800000)
      x_temp |= 0xff000000;

   mul_temp = (u64)(s32)x_temp * (u64)y_extended;//prevent clipping
   dsp->acc = (mul_temp >> 12) + dsp->b;
   dsp->mul_out = (mul_temp >> 12);

   dsp->acc &= 0xffffff;

   if (dsp->acc & 0x800000)
      dsp->acc |= 0xff000000;

   if (instruction.part.twt)
      dsp->temp[(instruction.part.twa + dsp->mdec_ct) & 0x7f] = shift_temp & 0xffffff;

   dsp->shifted = dsp->acc & 0x3ffffff;

   if (instruction.part.frcl)
   {
      if (instruction.part.shift == 3)
         dsp->frc_reg = shift_temp & 0xFFF;
      else
         dsp->frc_reg = (shift_temp >> 11) & 0x1FFF;
   }

   address = dsp->madrs[instruction.part.masa];

   if (instruction.part.table == 0)
      address += dsp->mdec_ct;

   if (instruction.part.adreb)
      address += dsp->adrs_reg & 0xfff;

   if (instruction.part.nxadr)
      address += 1;

   if (instruction.part.table == 0)
   {
      if (dsp->rbl == 0)
         address &= 0x1fff;
      else if (dsp->rbl == 1)
         address &= 0x3fff;
      else if (dsp->rbl == 2)
         address &= 0x7fff;
      else if (dsp->rbl == 3)
         address &= 0xffff;
   }
   else if (instruction.part.table == 1)
      address &= 0xffff;

   address += (dsp->rbp << 11) * 2;

   if (dsp->need_read)
   {
#ifdef MERCURYGX2_SCSP_DSP
      u16 temp = sound_ram_16[dsp->io_addr & 0x3ffff]; /* 78: 512 KiB = 0x40000 words */
#else
      u16 temp = sound_ram_16[dsp->io_addr & 0x7ffff];
#endif
      if (dsp->need_nofl)
         dsp->mrd_value = temp << 8;
      else
         dsp->mrd_value = float_to_int(temp) & 0xffffff;
      dsp->need_read = 0;
      dsp->need_nofl = 0;
   }

   if (dsp->need_write)
   {
#ifdef MERCURYGX2_SCSP_DSP
      sound_ram_16[dsp->io_addr & 0x3ffff] = dsp->write_data;
#else
      sound_ram_16[dsp->io_addr] = dsp->write_data;
#endif
      dsp->need_write = 0;
   }

   dsp->io_addr = address;

   if (instruction.part.mrd)
   {
      dsp->need_read = 1;
      dsp->need_nofl = nofl;
   }

   if (instruction.part.mwt)
   {
      dsp->need_write = 1;
      if (nofl)
         dsp->write_data = shift_temp >> 8;
      else
         dsp->write_data = int_to_float(shift_temp);
   }

   if (instruction.part.adrl)
   {
      if (instruction.part.shift == 3)
         dsp->adrs_reg = (shift_temp >> 12) & 0xFFF;
      else
         dsp->adrs_reg = dsp->inputs >> 16;
   }
}

//sign extended to 32 bits instead of 24
s32 float_to_int(u16 f_val)
{
   u32 sign = (f_val >> 15) & 1;
   u32 sign_inverse = (!sign) & 1;
   u32 exponent = (f_val >> 11) & 0xf;
   u32 mantissa = f_val & 0x7FF;

   s32 ret_val = sign << 31;

   if (exponent > 11)
   {
      exponent = 11;
      ret_val |= (sign << 30);
   }
   else
      ret_val |= (sign_inverse << 30);

   ret_val |= mantissa << 19;

   ret_val = ret_val >> (exponent + (1 << 3));

   return ret_val;
}

u32 int_to_float(u32 i_val)
{
   u32 sign = (i_val >> 23) & 1;
   u32 exponent = 0;

   if (sign != 0)
      i_val = (~i_val) & 0x7FFFFF;

   if (i_val <= 0x1FFFF)
   {
      i_val *= 64;
      exponent += 0x3000;
   }

   if (i_val <= 0xFFFFF)
   {
      i_val *= 8;
      exponent += 0x1800;
   }

   if (i_val <= 0x3FFFFF)
   {
      i_val *= 2;
      exponent += 0x800;
   }

   if (i_val <= 0x3FFFFF)
   {
      i_val *= 2;
      exponent += 0x800;
   }

   if (i_val <= 0x3FFFFF)
      exponent += 0x800;

   i_val >>= 11;
   i_val &= 0x7ff;
   i_val |= exponent;

   if (sign != 0)
      i_val ^= (0x7ff | (1 << 15));

   return i_val;
}

#ifdef MERCURYGX2_SCSP_DSP
int mgx_dsp_steps_get(void) { return mgx_dsp_steps; } /* test logs */
#endif
void int_set_mpro(u64 input, u32 addr)
{
   scsp_dsp.mpro[addr] = input;
#ifdef MERCURYGX2_SCSP_DSP
   mgx_dsp_recount();
#endif
}

void int_set_coef(u32 input, u32 addr)
{
   scsp_dsp.coef[addr] = input;
}

void int_set_madrs(u32 input, u32 addr)
{
   scsp_dsp.madrs[addr] = input;
}

int ScspDspAssembleGetValue(char* instruction)
{
   char temp[512] = { 0 };
   int value = 0;
   sscanf(instruction, "%s %d", temp, &value);
   return value;
}

u64 ScspDspAssembleLine(char* line)
{
   union ScspDspInstruction instruction = { 0 };

   char* temp = NULL;

   if ((temp = strstr(line, "tra")))
   {
      instruction.part.tra = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "twt"))
   {
      instruction.part.twt = 1;
   }

   if ((temp = strstr(line, "twa")))
   {
      instruction.part.twa = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "xsel"))
   {
      instruction.part.xsel = 1;
   }

   if ((temp = strstr(line, "ysel")))
   {
      instruction.part.ysel = ScspDspAssembleGetValue(temp);
   }

   if ((temp = strstr(line, "ira")))
   {
      instruction.part.ira = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "iwt"))
   {
      instruction.part.iwt = 1;
   }

   if ((temp = strstr(line, "iwa")))
   {
      instruction.part.iwa = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "table"))
   {
      instruction.part.table = 1;
   }

   if (strstr(line, "mwt"))
   {
      instruction.part.mwt = 1;
   }

   if (strstr(line, "mrd"))
   {
      instruction.part.mrd = 1;
   }

   if (strstr(line, "ewt"))
   {
      instruction.part.ewt = 1;
   }

   if ((temp = strstr(line, "ewa")))
   {
      instruction.part.ewa = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "adrl"))
   {
      instruction.part.adrl = 1;
   }

   if (strstr(line, "frcl"))
   {
      instruction.part.frcl = 1;
   }

   if ((temp = strstr(line, "shift")))
   {
      instruction.part.shift = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "yrl"))
   {
      instruction.part.yrl = 1;
   }

   if (strstr(line, "negb"))
   {
      instruction.part.negb = 1;
   }

   if (strstr(line, "zero"))
   {
      instruction.part.zero = 1;
   }

   if (strstr(line, "bsel"))
   {
      instruction.part.bsel = 1;
   }

   if (strstr(line, "nofl"))
   {
      instruction.part.nofl = 1;
   }

   if ((temp = strstr(line, "coef")))
   {
      instruction.part.coef = ScspDspAssembleGetValue(temp);
   }

   if ((temp = strstr(line, "masa")))
   {
      instruction.part.masa = ScspDspAssembleGetValue(temp);
   }

   if (strstr(line, "adreb"))
   {
      instruction.part.adreb = 1;
   }

   if (strstr(line, "nxadr"))
   {
      instruction.part.adreb = 1;
   }

   if (strstr(line, "nop"))
   {
      instruction.all = 0;
   }

   return instruction.all;
}

void ScspDspAssembleFromFile(char * filename, u64* output)
{
   int i;
   char line[1024] = { 0 };

   FILE * fp = fopen(filename, "r");

   if (!fp)
   {
      return;
   }

   for (i = 0; i < 128; i++)
   {
      char * result = fgets(line, sizeof(line), fp);
      output[i] = ScspDspAssembleLine(line);
   }
   fclose(fp);
}

void ScspDspDisasm(u8 addr, char *outstring)
{
   union ScspDspInstruction instruction;

   instruction.all = scsp_dsp.mpro[addr];

   sprintf(outstring, "%02X: ", addr);
   outstring += strlen(outstring);

   if (instruction.all == 0)
   {
      sprintf(outstring, "nop ");
      outstring += strlen(outstring);
      return;
   }

   if (instruction.part.nofl)
   {
      sprintf(outstring, "nofl ");
      outstring += strlen(outstring);
   }

   if (instruction.part.coef)
   {
      sprintf(outstring, "coef %02X ", (unsigned int)(instruction.part.coef & 0x3F));
      outstring += strlen(outstring);
   }

   if (instruction.part.masa)
   {
      sprintf(outstring, "masa %02X ", (unsigned int)(instruction.part.masa & 0x1F));
      outstring += strlen(outstring);
   }

   if (instruction.part.adreb)
   {
      sprintf(outstring, "adreb ");
      outstring += strlen(outstring);
   }

   if (instruction.part.nxadr)
   {
      sprintf(outstring, "nxadr ");
      outstring += strlen(outstring);
   }

   if (instruction.part.table)
   {
      sprintf(outstring, "table ");
      outstring += strlen(outstring);
   }

   if (instruction.part.mwt)
   {
      sprintf(outstring, "mwt ");
      outstring += strlen(outstring);
   }

   if (instruction.part.mrd)
   {
      sprintf(outstring, "mrd ");
      outstring += strlen(outstring);
   }

   if (instruction.part.ewt)
   {
      sprintf(outstring, "ewt ");
      outstring += strlen(outstring);
   }

   if (instruction.part.ewa)
   {
      sprintf(outstring, "ewa %01X ", (unsigned int)(instruction.part.ewa & 0xf));
      outstring += strlen(outstring);
   }

   if (instruction.part.adrl)
   {
      sprintf(outstring, "adrl ");
      outstring += strlen(outstring);
   }

   if (instruction.part.frcl)
   {
      sprintf(outstring, "frcl ");
      outstring += strlen(outstring);
   }

   if (instruction.part.shift)
   {
      sprintf(outstring, "shift %d ", (int)(instruction.part.shift & 3));
      outstring += strlen(outstring);
   }

   if (instruction.part.yrl)
   {
      sprintf(outstring, "yrl ");
      outstring += strlen(outstring);
   }

   if (instruction.part.negb)
   {
      sprintf(outstring, "negb ");
      outstring += strlen(outstring);
   }

   if (instruction.part.zero)
   {
      sprintf(outstring, "zero ");
      outstring += strlen(outstring);
   }

   if (instruction.part.bsel)
   {
      sprintf(outstring, "bsel ");
      outstring += strlen(outstring);
   }

   if (instruction.part.xsel)
   {
      sprintf(outstring, "xsel ");
      outstring += strlen(outstring);
   }

   if (instruction.part.ysel)
   {
      sprintf(outstring, "ysel %d ", (int)(instruction.part.ysel & 3));
      outstring += strlen(outstring);
   }

   if (instruction.part.ira)
   {
      sprintf(outstring, "ira %02X ", (int)(instruction.part.ira & 0x3F));
      outstring += strlen(outstring);
   }

   if (instruction.part.iwt)
   {
      sprintf(outstring, "iwt ");
      outstring += strlen(outstring);
   }

   if (instruction.part.iwa)
   {
      sprintf(outstring, "iwa %02X ", (unsigned int)(instruction.part.iwa & 0x1F));
      outstring += strlen(outstring);
   }

   if (instruction.part.tra)
   {
      sprintf(outstring, "tra %02X ", (unsigned int)(instruction.part.tra & 0x7F));
      outstring += strlen(outstring);
   }

   if (instruction.part.twt)
   {
      sprintf(outstring, "twt ");
      outstring += strlen(outstring);
   }

   if (instruction.part.twa)
   {
      sprintf(outstring, "twa %02X ", (unsigned int)(instruction.part.twa & 0x7F));
      outstring += strlen(outstring);
   }

   if (instruction.part.unknown)
   {
      sprintf(outstring, "unknown ");
      outstring += strlen(outstring);
   }

   if (instruction.part.unknown2)
   {
      sprintf(outstring, "unknown2 ");
      outstring += strlen(outstring);
   }

   if (instruction.part.unknown3)
   {
      sprintf(outstring, "unknown3 %d", (int)(instruction.part.unknown3 & 3));
      outstring += strlen(outstring);
   }
}

void ScspDspDisassembleToFile(char * filename)
{
   int i;
   FILE * fp = fopen(filename, "w");

   if (!fp)
   {
      return;
   }

   for (i = 0; i < 128; i++)
   {
      char output[1024] = { 0 };
      ScspDspDisasm(i, output);
      fprintf(fp, "%s\n", output);
   }

   fclose(fp);
}

void int_set_rbl_rbp(u32 rbl, u32 rbp)
{
   scsp_dsp.rbl = rbl;
   scsp_dsp.rbp = rbp;
}

void int_set_exts(u32 l, u32 r)
{
   scsp_dsp.exts[0] = l;
   scsp_dsp.exts[1] = r;
}

void int_set_mixs(u32 i, u32 data)
{
   scsp_dsp.mixs[i] += data << 4;

}

u32 int_get_effect_out(int i)
{
   if (i < 16)
      return scsp_dsp.efreg[i];
   else if (i == 16)
      return scsp_dsp.exts[0];
   else if (i == 17)
      return scsp_dsp.exts[1];

   return 0;
}

u32 int_get_coef(u32 addr)
{
   return scsp_dsp.coef[addr];
}

u32 int_get_exts(u32 addr)
{
   return scsp_dsp.exts[addr];
}

u32 int_get_madrs(u32 addr)
{
   return scsp_dsp.madrs[addr];
}

u32 int_get_mems(u32 addr)
{
   return scsp_dsp.mems[addr];
}

u64 int_get_mpro(u32 addr)
{
   return scsp_dsp.mpro[addr];
}

void scsp_dsp_int_exec()
{
   int i;

#if defined(MERCURYGX2_SCSP_DSP) && defined(MERCURYGX2_SCSP_DSP_FAST)
   mgx_dsp_run(&scsp_dsp, SoundRam);
#elif defined(MERCURYGX2_SCSP_DSP)
   for (i = 0; i < mgx_dsp_steps; i++)
      mgx_dsp_step(&scsp_dsp, mgx_dsp_live[i], SoundRam);
#else
   for (i = 0; i < 128; i++)
      ScspDspExec(&scsp_dsp, i, SoundRam);
#endif

   scsp_dsp.mdec_ct--;

   for (i = 0; i < 16; i++)
      scsp_dsp.mixs[i] = 0;
}

#ifdef MERCURYGX2_SCSP_DSP_FAST
/* 111: one output sample for mgx_scsp_effects without the dsp_inf calls:
 * the same set_mixs (nonzero inputs only), set_rbl_rbp, set_exts, exec and
 * get_effect_out 0..17 as the calls it replaces. */
void mgx_dsp_fast_sample(const s32 *mix0, unsigned stride, u32 rbl, u32 rbp, u32 extl, u32 extr, s32 *ef)
{
   unsigned i;
   for (i = 0; i < 16; ++i) { const s32 v = mix0[i * stride]; if (v) scsp_dsp.mixs[i] += (u32)v << 4; }
   scsp_dsp.rbl = (int)rbl; scsp_dsp.rbp = (int)rbp;
   scsp_dsp.exts[0] = (s16)extl; scsp_dsp.exts[1] = (s16)extr;
   scsp_dsp_int_exec();
   for (i = 0; i < 16; ++i) ef[i] = scsp_dsp.efreg[i];
   ef[16] = scsp_dsp.exts[0]; ef[17] = scsp_dsp.exts[1];
}
#endif

void scsp_dsp_int_init()
{
   memset(&scsp_dsp, 0, sizeof(struct ScspDsp));
#ifdef MERCURYGX2_SCSP_DSP
   mgx_dsp_steps = 0;
#endif

   dsp_inf.get_effect_out = int_get_effect_out;
   dsp_inf.set_coef = int_set_coef;
   dsp_inf.set_exts = int_set_exts;
   dsp_inf.set_madrs = int_set_madrs;
   dsp_inf.set_mixs = int_set_mixs;
   dsp_inf.set_mpro = int_set_mpro;
   dsp_inf.set_rbl_rbp = int_set_rbl_rbp;
   dsp_inf.get_coef = int_get_coef;
   dsp_inf.get_exts = int_get_exts;
   dsp_inf.get_madrs = int_get_madrs;
   dsp_inf.get_mems = int_get_mems;
   dsp_inf.get_mpro = int_get_mpro;
   dsp_inf.exec = scsp_dsp_int_exec;
}

