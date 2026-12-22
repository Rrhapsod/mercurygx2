/* SPDX-License-Identifier: GPL-2.0-or-later
 * VDP2 on the GPU: descriptor writer, included by vidsoft.c (before
 * Vdp2DrawScroll). While mercury_vg_desc is set, the vidsoft layer functions
 * run their own per-line setup unchanged and, in place of their pixel loops,
 * write the header/line rows of vdp2gpu_layout.h; the per-pixel work is in
 * vdp2gpu_pixel.inc. Owner thread only. */
#include "core/vdp2gpu/vdp2gpu_layout.h"
#include "core/vdp2gpu/vdp2gpu.h"

u32 *mercury_vg_desc;
static unsigned mercury_vg_full = 1; /* next VRAM snapshot copies everything */
static void VgW(int i, u32 v) { mercury_vg_desc[i] = v; }
static void VgWs(int i, int v) { mercury_vg_desc[i] = (u32)v; }
static void VgClip(int base, const clipping_struct *c)
{
   int k;
   for (k = 0; k < 2; ++k) {
      VgWs(base + k * 4 + 0, c[k].xstart);
      VgWs(base + k * 4 + 1, c[k].xend);
      VgWs(base + k * 4 + 2, c[k].ystart);
      VgWs(base + k * 4 + 3, c[k].yend);
   }
}
static void VgClearRows(int L, int rows)
{
   int y;
   if (rows > VG_LINES) rows = VG_LINES;
   for (y = 0; y < rows; ++y) VgW(VG_LINE(L, y) + L_ENABLE, 0);
}
static int VgLayerRows(void) { return vdp2_interlace ? vdp2height / 2 : vdp2height; }
/* Fields shared by scroll and rotation screens. */
static void VgHeaderScreen(int L, int kind, vdp2draw_struct *info, screeninfo_struct *sinfo, Vdp2 *regs)
{
   int hb = VG_HDR(L);
   clipping_struct ccw[2];
   ccw[0].xstart = ccw[0].ystart = ccw[0].xend = ccw[0].yend = 0;
   ccw[1].xstart = ccw[1].ystart = ccw[1].xend = ccw[1].yend = 0;
   ReadWindowData(regs->WCTLD >> 8, ccw, regs);
   VgWs(hb + H_KIND, kind);
   VgWs(hb + H_WIDTH, vdp2width);
   VgWs(hb + H_WCTL, info->wctl);
   VgWs(hb + H_VDP2W, vdp2width);
   VgWs(hb + H_VDP2H, vdp2height);
   VgWs(hb + H_CCWCTL, regs->WCTLD >> 8);
   VgClip(hb + H_CCCLIP, ccw);
   VgWs(hb + H_PRIORITY, info->priority);
   VgWs(hb + H_SPECIALCODE, info->specialcode);
   VgWs(hb + H_SCMODE, info->specialcolormode);
   VgWs(hb + H_SCFUNC, info->specialcolorfunction);
   VgWs(hb + H_ALPHA, info->alpha & 0xFF);
   VgWs(hb + H_LINESCREEN, info->linescreen);
   VgWs(hb + H_SHADOW_EN, info->titan_shadow_enabled);
   VgWs(hb + H_CRAMMODE, Vdp2Internal.ColorMode);
   VgWs(hb + H_TRANSP, info->transparencyenable);
   VgWs(hb + H_COLORNUMBER, info->colornumber);
   VgWs(hb + H_CELLW, info->cellw);
   VgWs(hb + H_COLOROFFSET, info->coloroffset);
   VgW(hb + H_CHARADDR, info->charaddr);
   VgW(hb + H_PALADDR, info->paladdr);
   VgWs(hb + H_ISBITMAP, info->isbitmap != 0);
   VgWs(hb + H_PATTERNWH, info->patternwh);
   VgWs(hb + H_PAGEWH_BITS, info->pagewh_bits);
   VgWs(hb + H_PLANEW_BITS, info->planew_bits);
   VgWs(hb + H_PPW_BITS, sinfo->planepixelwidth_bits);
   VgWs(hb + H_PPH_BITS, sinfo->planepixelheight_bits);
   VgWs(hb + H_MAPWH, info->mapwh);
   VgWs(hb + H_PDS, info->patterndatasize);
   VgWs(hb + H_PDS_BITS, info->patterndatasize_bits);
   VgWs(hb + H_AUXMODE, info->auxmode);
   VgWs(hb + H_SUPP, info->supplementdata);
   VgWs(hb + H_VRSIZE, (regs->VRSIZE & 0x8000) != 0);
   VgWs(hb + H_X, info->x);
   VgWs(hb + H_XMASK, sinfo->xmask);
   VgWs(hb + H_YMASK, sinfo->ymask);
   VgWs(hb + H_MOSX, info->mosaicxmask > 0 ? info->mosaicxmask : 1);
   VgWs(hb + H_BADCYCLE, bad_cycle_setting[info->titan_which_layer]);
   VgWs(hb + H_HIRES, 0);
}
static void VgLineCommon(int lb, int j, const clipping_struct *clip, vdp2draw_struct *info)
{
   VgW(lb + L_ENABLE, 1);
   VgWs(lb + L_J, j);
   VgClip(lb + L_CLIP, clip);
   VgWs(lb + L_COFS, info->PostPixelFetchCalc == &DoColorOffset);
   VgWs(lb + L_COFS + 1, info->cor);
   VgWs(lb + L_COFS + 2, info->cog);
   VgWs(lb + L_COFS + 3, info->cob);
   VgWs(lb + L_SPRIMODE, info->specialprimode);
}
static void VgPlaneTable(int base, const u32 *tbl)
{
   int k;
   for (k = 0; k < 16; ++k) VgW(base + k, tbl[k]);
}
/* horizontal step * 65536; the float product of vidsoft is exact for it */
static int VgZoomK(float coordinc) { return (int)(coordinc * 65536.0f); }
static void VgRotParam(int pb, vdp2rotationparameterfp_struct *p, fixed32 xmul, fixed32 ymul, fixed32 C, fixed32 F,
                       u32 coefy, u32 rcoefy)
{
   VgWs(pb + R_XSP, mulfixed(p->A, xmul) + mulfixed(p->B, ymul) + C);
   VgWs(pb + R_YSP, mulfixed(p->D, xmul) + mulfixed(p->E, ymul) + F);
   VgWs(pb + R_DX, p->dX);
   VgWs(pb + R_DY, p->dY);
   VgWs(pb + R_KX, p->kx);
   VgWs(pb + R_KY, p->ky);
   VgWs(pb + R_XP, p->Xp);
   VgWs(pb + R_YP, p->Yp);
   VgWs(pb + R_MSB, p->msb);
   VgWs(pb + R_COEFON, p->coefenab);
   VgWs(pb + R_COEFMODE, p->coefmode);
   VgWs(pb + R_COEFSIZE, p->coefdatasize);
   VgW(pb + R_COEFTBL, p->coeftbladdr);
   VgW(pb + R_COEFY, coefy);
   VgW(pb + R_RCOEFY, rcoefy);
   VgWs(pb + R_DKAX, p->deltaKAx);
   VgWs(pb + R_PERPIX, p->deltaKAx != 0);
   VgWs(pb + R_SCREENOVER, p->screenover);
   VgWs(pb + R_LINESCREEN, p->linescreen);
#ifdef MERCURYGX2_VDP2_COEF_CRAM
   VgWs(pb + R_COEFCRAM, p->coefcram);
#else
   VgWs(pb + R_COEFCRAM, 0);
#endif
}
/* The parameter state after the last pixel of a line, as the pixel loop would
 * leave it (each pixel reads its own coefficient when deltaKAx != 0). */
static void VgRotAdvance(vdp2rotationparameterfp_struct *p, u32 coefy, u32 rcoefy, u8 *ram)
{
   const int last = rbg0width - 1;
   u32 coefx, rcoefx;
   if (p->deltaKAx == 0 || last < 0) return;
   coefx = (u32)(last * toint(p->deltaKAx));
   rcoefx = (u32)(last * decipart(p->deltaKAx));
   Vdp2ReadCoefficientFP(p, p->coeftbladdr + (coefy + coefx + toint(rcoefx + rcoefy)) * p->coefdatasize, ram);
}
