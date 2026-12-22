/* SPDX-License-Identifier: GPL-2.0-or-later
 * VDP2 on the GPU: per-pixel work, written once for two compilers.
 *
 * This file is both C (host reference model, vdp2gpu_model.c) and GLSL 3.30
 * (Wii U shaders, assembled by tools/build_vdp2_shaders.py). It is a port of
 * the per-pixel parts of Yabause's vidsoft.c / vidshared.h / titan.c
 * (GPL-2.0-or-later, Yabause team): Vdp2DrawScroll, Vdp2DrawRotationFP,
 * VidsoftDrawSprite and TitanDigPixel. The per-line setup stays in vidsoft and
 * reaches this code through the descriptor table (vdp2gpu_layout.h).
 *
 * Dialect (the intersection of C and GLSL 3.30):
 *  - types U32/S32/BOOL, casts TOU()/TOI(), functions declared with FN,
 *    structs declared with STRUCT(name) { ... };
 *  - no implicit int<->uint mixing (GLSL rejects it), conditions are bool,
 *    uint literals carry the u suffix;
 *  - no pointers, no out parameters, no switch, no recursion;
 *  - memory through VRAM_W/CRAM_W/DESC_W/FB_W/MASK_B (u32 word tables).
 * Colors use the little-endian Titan pixel value (alpha<<24 | B<<16 | G<<8 |
 * R): its bytes in memory order are R,G,B,A on every host, as vidsoft's. */

/* ------------------------------------------------------------------ memory */
/* HD(k): word k of the header of the layer being drawn; LN(k): word k of the
 * line row being drawn (uniforms and flat varyings on the GPU, the descriptor
 * table on the host); DESC_W(i): any word of the table. */
#define DI(i) TOI(DESC_W(i))
#define HDI(k) TOI(HD(k))
#define LNI(k) TOI(LN(k))

FN U32 vram_byte(S32 a) {
   a &= 0x7FFFF;
   return (VRAM_W(a >> 2) >> TOU((3 - (a & 3)) * 8)) & 0xFFu;
}
FN U32 vram_word(S32 a) {
   a &= 0x7FFFF;
   if ((a & 3) == 0) return VRAM_W(a >> 2) >> 16u;
   if ((a & 3) == 2) return VRAM_W(a >> 2) & 0xFFFFu;
   return (vram_byte(a) << 8u) | vram_byte(a + 1);
}
FN U32 vram_long(S32 a) {
   a &= 0x7FFFF;
   if ((a & 3) == 0) return VRAM_W(a >> 2);
   return (vram_word(a) << 16u) | vram_word(a + 2);
}
/* T2ReadWord/T2ReadLong of the color RAM */
FN U32 cram_word(S32 a) {
   a &= 0xFFF;
   U32 w = CRAM_W(a >> 2);
   return ((a & 2) != 0) ? (w & 0xFFFFu) : (w >> 16u);
}
FN U32 color_ram_get_color(S32 mode, S32 addr) {
   /* modes 0 and 1 (the color RAM mode is 0..3); written as a signed
      compare: the compiler turns "== 0 || == 1" into an unsigned predicate
      (PRED_SETGE_UINT), which Cemu 2.6 does not translate */
   if (mode < 2) {
      U32 tmp = cram_word((addr << 1) & 0xFFF);
      return ((tmp & 0x1Fu) << 3u) | ((tmp & 0x3E0u) << 6u) | ((tmp & 0x7C00u) << 9u) | ((tmp & 0x8000u) << 16u);
   }
   if (mode == 2) return CRAM_W(((addr << 2) & 0xFFF) >> 2);
   return 0u;
}
FN U32 fb_half(S32 k) {
   U32 w = FB_W((k >> 1) & (VG_FB_WORDS - 1));
   return ((k & 1) != 0) ? (w & 0xFFFFu) : (w >> 16u);
}
FN U32 fb_byte(S32 k) {
   return (FB_W((k >> 2) & (VG_FB_WORDS - 1)) >> TOU((3 - (k & 3)) * 8)) & 0xFFu;
}

/* -------------------------------------------------------------- division
 * No integer division in the shaders: the R700 has none (the compiler emits
 * MULHI/RECIP_UINT sequences, which Cemu 2.6 also mistranslates, MULHI being
 * missing from its transcendental-unit list). Exact replacements, checked
 * over the operand ranges used here. */
FN U32 div255(U32 x) { return (x + 1u + (x >> 8u)) >> 8u; } /* x <= 255*255 */
#ifdef VG_GLSL
FN S32 udiv(S32 a, S32 b) { /* 0 <= a < 2^20, 0 < b <= 1024 */
   S32 q = int(float(a) * (1.0 / float(b)));
   if ((q + 1) * b <= a) q += 1;
   if (q * b > a) q -= 1;
   return q;
}
#else
FN S32 udiv(S32 a, S32 b) { return a / b; }
#endif

/* ------------------------------------------------------------ pixel values */
FN U32 colsat16(S32 prio, U32 t) {
   return (TOU(prio) << 24u) | ((t & 0x1Fu) << 3u) | ((t & 0x3E0u) << 6u) | ((t & 0x7C00u) << 9u);
}
FN U32 colsat32(S32 prio, U32 t) {
   return (TOU(prio) << 24u) | (t & 0xFFFFFFu);
}
FN S32 clamp255(S32 v) { return v > 0xFF ? 0xFF : (v < 0 ? 0 : v); }
FN U32 color_add(U32 l, S32 r, S32 g, S32 b) {
   return TOU(clamp255(TOI(l & 0xFFu) + r)) |
          (TOU(clamp255(TOI((l >> 8u) & 0xFFu) + g)) << 8u) |
          (TOU(clamp255(TOI((l >> 16u) & 0xFFu) + b)) << 16u) |
          (l & 0xFF000000u);
}
FN U32 line_color_offset(U32 px) {
   if (LNI(L_COFS) != 0) return color_add(px, LNI(L_COFS + 1), LNI(L_COFS + 2), LNI(L_COFS + 3));
   return px;
}

/* A Titan PixelData: pixel plus priority/linescreen/shadow_type/shadow_enabled */
STRUCT(Pix) {
   BOOL ok;
   U32 pixel;
   U32 attr;
};
FN Pix pix_none() {
   Pix r;
   r.ok = false; r.pixel = 0u; r.attr = 0u;
   return r;
}
/* TitanPutPixel: priority 0 is not written */
FN Pix pix_put(S32 priority, U32 color, S32 linescreen, S32 shadow_type, S32 shadow_en) {
   Pix r;
   r.ok = priority != 0;
   r.pixel = color;
   r.attr = TOU(priority & 0xFF) | (TOU(linescreen & 0xFF) << 8u) | (TOU(shadow_type & 0xFF) << 16u) | (TOU(shadow_en & 0xFF) << 24u);
   return r;
}

/* ------------------------------------------------------------------ windows */
STRUCT(Clip2) {
   S32 xs0; S32 xe0; S32 ys0; S32 ye0;
   S32 xs1; S32 xe1; S32 ys1; S32 ye1;
};
FN Clip2 clip_hd(S32 k) {
   Clip2 c;
   c.xs0 = HDI(k + 0); c.xe0 = HDI(k + 1); c.ys0 = HDI(k + 2); c.ye0 = HDI(k + 3);
   c.xs1 = HDI(k + 4); c.xe1 = HDI(k + 5); c.ys1 = HDI(k + 6); c.ye1 = HDI(k + 7);
   return c;
}
FN Clip2 clip_ln(S32 k) {
   Clip2 c;
   c.xs0 = LNI(k + 0); c.xe0 = LNI(k + 1); c.ys0 = LNI(k + 2); c.ye0 = LNI(k + 3);
   c.xs1 = LNI(k + 4); c.xe1 = LNI(k + 5); c.ys1 = LNI(k + 6); c.ye1 = LNI(k + 7);
   return c;
}
FN S32 test_window(S32 wctl, S32 enablemask, S32 inoutmask, S32 xs, S32 xe, S32 ys, S32 ye, S32 x, S32 y, S32 vh) {
   if ((wctl & enablemask) != 0) {
      if ((wctl & inoutmask) != 0) {
         if (x < xs || x > xe || y < ys || y > ye) return 0;
      } else {
         if (x >= xs && x <= xe && y >= ys && y <= ye) return 0;
         if (ye > vh && (x >= xs && x <= xe)) return 0;
      }
      return 1;
   }
   return 3;
}
FN S32 test_sprite_window(S32 wctl, S32 x, S32 y, S32 vw) {
   if ((wctl & 0x20) == 0) return 3; /* (the mask is only read when used) */
   S32 addr = (y * vw) + x;
   if (addr >= VG_MASK_BYTES) return 0;
   U32 mask = MASK_B(addr);
   {
      if ((wctl & 0x10) != 0) {
         if (mask == 0u) return 0;
      } else {
         if (mask != 0u) return 0;
      }
      return 1;
   }
   return 3;
}
FN S32 window_logic(S32 wctl, S32 w0, S32 w1) {
   if ((wctl & 0x80) == 0x80) return (w0 != 0 || w1 != 0) ? 1 : 0;
   return (w0 != 0 && w1 != 0) ? 1 : 0;
}
FN S32 test_both_window(S32 wctl, Clip2 c, S32 x, S32 y, S32 vw, S32 vh) {
   /* no window enabled (the usual case): decided before any test */
   if ((wctl & 0x2a) == 0) return ((wctl & 0x80) == 0x80) ? 0 : 1;
   S32 w0 = test_window(wctl, 0x2, 0x1, c.xs0, c.xe0, c.ys0, c.ye0, x, y, vh);
   S32 w1 = test_window(wctl, 0x8, 0x4, c.xs1, c.xe1, c.ys1, c.ye1, x, y, vh);
   S32 spr = test_sprite_window(wctl, x, y, vw);
   if ((w1 & 2) != 0 && (spr & 2) != 0) return w0 & 1;
   if ((w0 & 2) != 0 && (spr & 2) != 0) return w1 & 1;
   if ((spr & 2) != 0) return window_logic(wctl, w0, w1);
   if ((w1 & 2) != 0 && (w0 & 2) != 0) return spr & 1;
   if ((wctl & 0x2a) == 0x22) return window_logic(wctl, w0, spr);
   if ((wctl & 0x2a) == 0x28) return window_logic(wctl, w1, spr);
   if ((wctl & 0x2a) == 0x2a) {
      if ((wctl & 0x80) == 0x80) return (w0 != 0 || w1 != 0 || spr != 0) ? 1 : 0;
      return (w0 != 0 && w1 != 0 && spr != 0) ? 1 : 0;
   }
   return 1;
}

/* ------------------------------------------------------------ 64-bit helpers */
#ifdef VG_HAVE_S64
FN S32 mulfixed(S32 a, S32 b) { return (S32)(((long long)a * (long long)b) >> 16); }
/* trunc((x0 * 65536 + m * k) / 65536) as float(x0) + float(m) * (k / 65536) */
FN S32 zoom_coord(S32 x0, S32 m, S32 k) {
   if (k == 65536) return x0 + m; /* no zoom: exact, without the 64-bit product */
   long long v = (long long)x0 * 65536 + (long long)m * k;
   return (S32)(v >= 0 ? (v >> 16) : -((-v) >> 16));
}
#else
STRUCT(U64) { U32 hi; U32 lo; };
FN U64 umul64(U32 a, U32 b) {
   U32 a0 = a & 0xFFFFu; U32 a1 = a >> 16u;
   U32 b0 = b & 0xFFFFu; U32 b1 = b >> 16u;
   U32 lo = a0 * b0;
   U32 m1 = a1 * b0;
   U32 m2 = a0 * b1;
   U32 hi = a1 * b1;
   U32 t = lo + (m1 << 16u);
   U32 c1 = (t < lo) ? 1u : 0u;
   U32 t2 = t + (m2 << 16u);
   U32 c2 = (t2 < t) ? 1u : 0u;
   U64 r;
   r.hi = hi + (m1 >> 16u) + (m2 >> 16u) + c1 + c2;
   r.lo = t2;
   return r;
}
FN U64 neg64(U64 v) {
   U64 r;
   r.lo = (~v.lo) + 1u;
   r.hi = (~v.hi) + ((r.lo == 0u) ? 1u : 0u);
   return r;
}
FN U64 smul64(S32 a, S32 b) {
   U64 r = umul64(a < 0 ? TOU(-a) : TOU(a), b < 0 ? TOU(-b) : TOU(b));
   if ((a < 0) != (b < 0)) r = neg64(r);
   return r;
}
FN U64 add64(U64 x, U64 y) {
   U64 r;
   r.lo = x.lo + y.lo;
   r.hi = x.hi + y.hi + ((r.lo < x.lo) ? 1u : 0u);
   return r;
}
FN S32 mulfixed(S32 a, S32 b) {
   U64 p = smul64(a, b);
   return TOI((p.hi << 16u) | (p.lo >> 16u));
}
FN S32 zoom_coord(S32 x0, S32 m, S32 k) {
   if (k == 65536) return x0 + m; /* no zoom: exact, without the 64-bit product */
   U64 v = add64(smul64(x0, 65536), smul64(m, k));
   BOOL negative = (v.hi & 0x80000000u) != 0u;
   if (negative) v = neg64(v);
   S32 q = TOI((v.hi << 16u) | (v.lo >> 16u));
   return negative ? -q : q;
}
#endif

/* ------------------------------------------------------------ pattern / tile */
STRUCT(Cell) {
   S32 x; S32 y;
   S32 charaddr; S32 paladdr;
   S32 sfunc; S32 scfunc;
   S32 priority;
};
/* Plane table entry n of the line (or, for the second rotation parameter,
 * of the header). Constant indices only: a register array indexed at run time
 * needs the address register (serialising) and Cemu mistranslates it. */
FN S32 plane_line(S32 n) {
   U32 a = LN(L_PLANETBL + 0);
   if (n == 1) a = LN(L_PLANETBL + 1);
   if (n == 2) a = LN(L_PLANETBL + 2);
   if (n == 3) a = LN(L_PLANETBL + 3);
   if (n == 4) a = LN(L_PLANETBL + 4);
   if (n == 5) a = LN(L_PLANETBL + 5);
   if (n == 6) a = LN(L_PLANETBL + 6);
   if (n == 7) a = LN(L_PLANETBL + 7);
   if (n == 8) a = LN(L_PLANETBL + 8);
   if (n == 9) a = LN(L_PLANETBL + 9);
   if (n == 10) a = LN(L_PLANETBL + 10);
   if (n == 11) a = LN(L_PLANETBL + 11);
   if (n == 12) a = LN(L_PLANETBL + 12);
   if (n == 13) a = LN(L_PLANETBL + 13);
   if (n == 14) a = LN(L_PLANETBL + 14);
   if (n == 15) a = LN(L_PLANETBL + 15);
   return TOI(a);
}
FN S32 plane_addr(BOOL p2tbl, S32 n) {
   return p2tbl ? HDI(H_R_P2TBL + n) : plane_line(n);
}
/* Vdp2PatternAddr + Vdp2MapCalcXY. */
FN Cell map_calc_xy(BOOL p2tbl, S32 x, S32 y, S32 sprimode) {
   Cell c;
   S32 patternwh = HDI(H_PATTERNWH);
   S32 cellwh = 2 + patternwh;
   S32 pagesize_bits = HDI(H_PAGEWH_BITS) * 2;
   S32 ppw = HDI(H_PPW_BITS);
   S32 pph = HDI(H_PPH_BITS);
   S32 planenum = ((y >> pph) * HDI(H_MAPWH)) + (x >> ppw);
   x = x & ((1 << ppw) - 1);
   y = y & ((1 << pph) - 1);
   S32 addr = plane_addr(p2tbl, planenum & 15);
   addr += ((((y >> 9) << pagesize_bits) << HDI(H_PLANEW_BITS)) +
            ((x >> 9) << pagesize_bits) +
            (((y & 511) >> cellwh) << HDI(H_PAGEWH_BITS)) +
            ((x & 511) >> cellwh)) << (HDI(H_PDS_BITS) + 1);
   S32 colornumber = HDI(H_COLORNUMBER);
   S32 supp = HDI(H_SUPP);
   S32 flip;
   if (HDI(H_PDS) == 1) {
      S32 tmp = TOI(vram_word(addr));
      c.sfunc = (supp >> 9) & 1;
      c.scfunc = (supp >> 8) & 1;
      if (colornumber == 0) c.paladdr = ((tmp & 0xF000) >> 8) | ((supp & 0xE0) << 3);
      else c.paladdr = (tmp & 0x7000) >> 4;
      if (HDI(H_AUXMODE) == 0) {
         flip = (tmp & 0xC00) >> 10;
         if (patternwh == 1) c.charaddr = (tmp & 0x3FF) | ((supp & 0x1F) << 10);
         else c.charaddr = ((tmp & 0x3FF) << 2) | (supp & 0x3) | ((supp & 0x1C) << 10);
      } else {
         flip = 0;
         if (patternwh == 1) c.charaddr = (tmp & 0xFFF) | ((supp & 0x1C) << 10);
         else c.charaddr = ((tmp & 0xFFF) << 2) | (supp & 0x3) | ((supp & 0x10) << 10);
      }
   } else {
      S32 tmp1 = TOI(vram_word(addr));
      S32 tmp2 = TOI(vram_word(addr + 2));
      c.charaddr = tmp2 & 0x7FFF;
      flip = (tmp1 & 0xC000) >> 14;
      if (colornumber == 0) c.paladdr = (tmp1 & 0x7F) << 4;
      else c.paladdr = (tmp1 & 0x70) << 4;
      c.sfunc = (tmp1 & 0x2000) >> 13;
      c.scfunc = (tmp1 & 0x1000) >> 12;
   }
   if (HDI(H_VRSIZE) == 0) c.charaddr &= 0x3FFF;
   c.charaddr *= 0x20;
   c.priority = HDI(H_PRIORITY);
   if (sprimode == 1) c.priority = (c.priority & 0xE) | (c.sfunc & 1);
   if (patternwh == 1) {
      x &= 7;
      y &= 7;
      if ((flip & 1) != 0) x = 7 - x;
      if ((flip & 2) != 0) y = 7 - y;
   } else {
      if (flip != 0) {
         y &= 15;
         if ((flip & 2) != 0) {
            if ((y & 8) == 0) y = 8 - 1 - y + 16;
            else y = 16 - 1 - y;
         } else if ((y & 8) != 0) y += 8;
         if ((flip & 1) != 0) {
            if ((x & 8) == 0) y += 8;
            x &= 7;
            x = 7 - x;
         } else if ((x & 8) != 0) {
            y += 8;
            x &= 7;
         } else x &= 7;
      } else {
         y &= 15;
         if ((y & 8) != 0) y += 8;
         if ((x & 8) != 0) y += 8;
         x &= 7;
      }
   }
   c.x = x;
   c.y = y;
   return c;
}

STRUCT(Fetch) { BOOL ok; U32 color; U32 dot; };
FN Fetch fetch_pixel(S32 x, S32 y, S32 charaddr, S32 paladdr) {
   Fetch f;
   S32 cn = HDI(H_COLORNUMBER);
   S32 cellw = HDI(H_CELLW);
   BOOL transp = HDI(H_TRANSP) != 0;
   S32 cofs = HDI(H_COLOROFFSET);
   S32 mode = HDI(H_CRAMMODE);
   f.ok = false; f.color = 0u; f.dot = 0u;
   if (cn == 0) {
      f.dot = vram_byte((charaddr + (((y * cellw) + x) >> 1)) & 0x7FFFF);
      if ((x & 1) == 0) f.dot >>= 4u;
      if ((f.dot & 0xFu) == 0u && transp) return f;
      f.color = color_ram_get_color(mode, cofs + (paladdr | TOI(f.dot & 0xFu)));
   } else if (cn == 1) {
      f.dot = vram_byte((charaddr + (y * cellw) + x) & 0x7FFFF);
      if ((f.dot & 0xFFu) == 0u && transp) return f;
      f.color = color_ram_get_color(mode, cofs + (paladdr | TOI(f.dot & 0xFFu)));
   } else if (cn == 2) {
      f.dot = vram_word((charaddr + ((y * cellw) + x) * 2) & 0x7FFFF);
      if (f.dot == 0u && transp) return f;
      f.color = color_ram_get_color(mode, cofs + TOI(f.dot));
   } else if (cn == 3) {
      f.dot = vram_word((charaddr + ((y * cellw) + x) * 2) & 0x7FFFF);
      if ((f.dot & 0x8000u) == 0u && transp) return f;
      f.color = colsat16(0, f.dot);
   } else if (cn == 4) {
      f.dot = vram_long((charaddr + ((y * cellw) + x) * 4) & 0x7FFFF);
      if ((f.dot & 0x80000000u) == 0u && transp) return f;
      f.color = colsat32(0, f.dot);
   } else return f;
   f.ok = true;
   return f;
}

FN S32 get_alpha(U32 color, U32 dot, S32 scfunc) {
   S32 scm = HDI(H_SCMODE);
   if ((scm == 1 || scm == 2) && (scfunc & 1) == 0) return 0x3F;
   else if (scm == 2) {
      if ((HDI(H_SPECIALCODE) & (1 << TOI((dot & 0xFu) >> 1u))) == 0) return 0x3F;
   } else if (scm == 3 && (color & 0x80000000u) == 0u) return 0x3F;
   return HDI(H_ALPHA) & 0xFF;
}
FN BOOL special_priority(S32 code, U32 dot) {
   return ((code >> TOI((dot & 0xFu) >> 1u)) & 1) != 0;
}

/* ------------------------------------------------------------ scroll screens */
FN Pix scroll_pixel(S32 i) {
   if (LNI(L_ENABLE) == 0) return pix_none();
   S32 j = LNI(L_J);
   S32 vw = HDI(H_VDP2W);
   S32 vh = HDI(H_VDP2H);
   if (test_both_window(HDI(H_WCTL), clip_ln(L_CLIP), i, j, vw, vh) == 0) return pix_none();
   S32 m = HDI(H_MOSX);
   S32 x = zoom_coord(HDI(H_X), udiv(i, m) * m, LNI(L_ZOOMK));
   x &= HDI(H_XMASK);
   S32 lsx = LNI(L_LSX);
   if (lsx != 0) {
      x += lsx;
      x &= 0x3FF;
   }
   S32 y = LNI(L_Y);
   S32 sprimode = LNI(L_SPRIMODE);
   S32 charaddr = HDI(H_CHARADDR);
   S32 paladdr = HDI(H_PALADDR);
   S32 sfunc = 0;
   S32 scfunc = HDI(H_SCFUNC);
   S32 prio = HDI(H_PRIORITY);
   if (HDI(H_ISBITMAP) == 0) {
      Cell c = map_calc_xy(false, x, y, sprimode);
      x = c.x; y = c.y;
      charaddr = c.charaddr; paladdr = c.paladdr;
      sfunc = c.sfunc; scfunc = c.scfunc; prio = c.priority;
   }
   Fetch f = fetch_pixel(x, y, charaddr, paladdr);
   if (!f.ok) return pix_none();
   S32 priority = prio;
   if (sprimode == 2) {
      priority = prio & 0xE;
      if ((sfunc & 1) != 0 && special_priority(HDI(H_SPECIALCODE), f.dot)) priority |= 1;
   }
   S32 alpha;
   if (test_both_window(HDI(H_CCWCTL), clip_hd(H_CCCLIP), i, j, vw, vh) == 0) alpha = 0x3F;
   else alpha = get_alpha(f.color, f.dot, scfunc);
   return pix_put(priority, line_color_offset(colsat32(alpha, f.color)), HDI(H_LINESCREEN), 0, HDI(H_SHADOW_EN));
}

/* Diagnostics: intermediate values of scroll_pixel for pixel i (stage 0:
 * tile x/y, 1: pattern word 0, 2: pattern word 1, 3: charaddr, 4: paladdr,
 * 5: dot, 6: color, 7: fetch address of the dot). Same code on both sides. */
FN U32 scroll_trace(S32 i, S32 stage) {
   S32 m = HDI(H_MOSX);
   S32 x = zoom_coord(HDI(H_X), udiv(i, m) * m, LNI(L_ZOOMK));
   x &= HDI(H_XMASK);
   S32 lsx = LNI(L_LSX);
   if (lsx != 0) { x += lsx; x &= 0x3FF; }
   S32 y = LNI(L_Y);
   if (stage == 0) return TOU(x) | (TOU(y) << 16u);
   S32 ppw = HDI(H_PPW_BITS);
   S32 pph = HDI(H_PPH_BITS);
   S32 planenum = ((y >> pph) * HDI(H_MAPWH)) + (x >> ppw);
   S32 cellwh = 2 + HDI(H_PATTERNWH);
   S32 pagesize_bits = HDI(H_PAGEWH_BITS) * 2;
   S32 xx = x & ((1 << ppw) - 1);
   S32 yy = y & ((1 << pph) - 1);
   S32 addr = plane_addr(false, planenum & 15);
   addr += ((((yy >> 9) << pagesize_bits) << HDI(H_PLANEW_BITS)) + ((xx >> 9) << pagesize_bits) +
            (((yy & 511) >> cellwh) << HDI(H_PAGEWH_BITS)) + ((xx & 511) >> cellwh)) << (HDI(H_PDS_BITS) + 1);
   if (stage == 1) return vram_word(addr);
   if (stage == 2) return vram_word(addr + 2);
   Cell c = map_calc_xy(false, x, y, LNI(L_SPRIMODE));
   if (stage == 3) return TOU(c.charaddr);
   if (stage == 4) return TOU(c.paladdr) | (TOU(c.x) << 16u) | (TOU(c.y) << 24u);
   Fetch f = fetch_pixel(c.x, c.y, c.charaddr, c.paladdr);
   if (stage == 5) return f.dot | (f.ok ? 0x100u : 0u);
   if (stage == 6) return f.color;
   return TOU((c.charaddr + (c.y * HDI(H_CELLW)) + c.x) & 0x7FFFF);
}

/* ------------------------------------------------------------ rotation screens */
STRUCT(RotP) {
   S32 kx; S32 ky; S32 xp; S32 msb;
};
FN RotP rot_line_state(S32 po) {
   RotP p;
   p.kx = LNI(po + R_KX); p.ky = LNI(po + R_KY); p.xp = LNI(po + R_XP); p.msb = LNI(po + R_MSB);
   return p;
}
/* Vdp2ReadCoefficientFP of pixel i (only when deltaKAx != 0) */
FN RotP rot_read_coef(S32 po, RotP p, S32 i) {
   S32 dkax = LNI(po + R_DKAX);
   S32 coefx = i * (dkax >> 16);
   S32 rcoefx = i * (dkax & 0xFFFF);
   S32 size = LNI(po + R_COEFSIZE);
   /* vidsoft keeps coefx/rcoefx/coefy/rcoefy in u32: toint() of their sum is
      a logical shift */
   S32 addr = TOI(TOU(LNI(po + R_COEFTBL)) + TOU((LNI(po + R_COEFY) + coefx + TOI(TOU(rcoefx + LNI(po + R_RCOEFY)) >> 16u)) * size));
   S32 mode = LNI(po + R_COEFMODE);
   /* 101: CRKTE, the table in the upper half of the color RAM */
   BOOL incram = LNI(po + R_COEFCRAM) != 0;
   if (mode <= 2) {
      S32 v;
      if (size == 2) {
         S32 w = TOI(incram ? cram_word(0x800 + (addr & 0x7FE)) : vram_word(addr & 0x7FFFE));
         p.msb = (w >> 15) & 1;
         v = ((w & 0x7FFF) | (((w & 0x4000) != 0) ? TOI(0xFFFFC000u) : 0)) * 64;
      } else {
         S32 w = TOI(incram ? ((cram_word(0x800 + (addr & 0x7FC)) << 16u) | cram_word(0x802 + (addr & 0x7FC))) : vram_long(addr & 0x7FFFC));
         p.msb = (w >> 31) & 1;
         v = (w & 0x00FFFFFF) | (((w & 0x00800000) != 0) ? TOI(0xFF800000u) : 0);
      }
      if (mode == 0) { p.kx = v; p.ky = v; }
      else if (mode == 1) p.kx = v;
      else p.ky = v;
   } else {
      if (size == 2) {
         S32 w = TOI(incram ? cram_word(0x800 + (addr & 0x7FE)) : vram_word(addr));
         p.msb = (w >> 15) & 1;
         p.xp = ((w & 0x7FFF) | (((w & 0x4000) != 0) ? TOI(0xFFFFC000u) : 0)) * 16384;
      } else {
         S32 w = TOI(incram ? ((cram_word(0x800 + (addr & 0x7FC)) << 16u) | cram_word(0x802 + (addr & 0x7FC))) : vram_long(addr));
         p.msb = (w >> 31) & 1;
         p.xp = ((w & 0x007FFFFF) | (((w & 0x00800000) != 0) ? TOI(0xFF800000u) : 0)) * 256;
      }
   }
   return p;
}
FN S32 rot_x(S32 po, RotP p, S32 i) {
   return (mulfixed(p.kx, LNI(po + R_XSP) + mulfixed(LNI(po + R_DX), i * 65536)) + p.xp) >> 16 & 0xFFFF;
}
FN S32 rot_y(S32 po, RotP p, S32 i) {
   return (mulfixed(p.ky, LNI(po + R_YSP) + mulfixed(LNI(po + R_DY), i * 65536)) + LNI(po + R_YP)) >> 16 & 0xFFFF;
}
/* screen-over: returns false when the pixel is transparent */
STRUCT(RotXY) { BOOL ok; S32 x; S32 y; };
FN RotXY rot_over(S32 po, S32 x, S32 y) {
   RotXY r;
   r.ok = true;
   S32 so = LNI(po + R_SCREENOVER);
   S32 xm = HDI(H_XMASK);
   S32 ym = HDI(H_YMASK);
   if (so == 0 || so == 1) { x &= xm; y &= ym; }
   else if (so == 2) { if (x > xm || y > ym) r.ok = false; }
   else { if (x > 512 || y > 512) r.ok = false; }
   r.x = x; r.y = y;
   return r;
}
FN Pix rot_pixel(S32 ox) {
   if (LNI(L_ENABLE) == 0) return pix_none();
   S32 i = (HDI(H_HIRES) != 0) ? (ox >> 1) : ox;
   S32 j = LNI(L_J);
   S32 vw = HDI(H_VDP2W);
   S32 vh = HDI(H_VDP2H);
   S32 pb = L_P;
   S32 pb2 = L_P2;
   S32 x;
   S32 y;
   BOOL p2tbl = false;
   RotP p = rot_line_state(pb);
   if (HDI(H_R_SIMPLE) != 0) {
      if (test_both_window(HDI(H_WCTL), clip_ln(L_CLIP), i, j, vw, vh) == 0) return pix_none();
      x = rot_x(pb, p, i) & HDI(H_XMASK);
      y = rot_y(pb, p, i) & HDI(H_YMASK);
   } else {
      BOOL hasp2 = HDI(H_R_HASP2) != 0;
      RotP p2 = rot_line_state(pb2);
      if (LNI(pb + R_PERPIX) != 0) p = rot_read_coef(pb, p, i);
      if (hasp2 && LNI(pb2 + R_COEFON) != 0 && LNI(pb2 + R_PERPIX) != 0) p2 = rot_read_coef(pb2, p2, i);
      if (test_both_window(HDI(H_WCTL), clip_ln(L_CLIP), i, j, vw, vh) == 0) return pix_none();
      BOOL userpw = HDI(H_R_USERPW) != 0;
      if ((!userpw && p.msb != 0) || (userpw && test_both_window(HDI(H_R_RPWCTL), clip_ln(L_RPCLIP), i, j, vw, vh) == 0)) {
         if (!hasp2 || (LNI(pb2 + R_COEFON) != 0 && p2.msb != 0)) return pix_none();
         RotXY r = rot_over(pb2, rot_x(pb2, p2, i), rot_y(pb2, p2, i));
         if (!r.ok) return pix_none();
         x = r.x; y = r.y;
         p2tbl = true;
      } else if (p.msb != 0) return pix_none();
      else {
         RotXY r = rot_over(pb, rot_x(pb, p, i), rot_y(pb, p, i));
         if (!r.ok) return pix_none();
         x = r.x; y = r.y;
      }
   }
   S32 charaddr = HDI(H_CHARADDR);
   S32 paladdr = HDI(H_PALADDR);
   S32 scfunc = HDI(H_SCFUNC);
   S32 prio = HDI(H_PRIORITY);
   if (HDI(H_ISBITMAP) == 0) {
      Cell c = map_calc_xy(p2tbl, x, y, LNI(L_SPRIMODE));
      x = c.x; y = c.y;
      charaddr = c.charaddr; paladdr = c.paladdr;
      scfunc = c.scfunc; prio = c.priority;
   }
   Fetch f = fetch_pixel(x, y, charaddr, paladdr);
   if (!f.ok) return pix_none();
   return pix_put(prio, line_color_offset(colsat32(get_alpha(f.color, f.dot, scfunc), f.color)), HDI(H_LINESCREEN), 0, HDI(H_SHADOW_EN));
}

/* ------------------------------------------------------------ sprites (VDP1) */
STRUCT(SprInfo) { S32 pixel; S32 priority; S32 colorcalc; BOOL nshadow; BOOL mshadow; };
FN SprInfo sprite_info(S32 type, S32 px) {
   SprInfo s;
   s.priority = 0; s.colorcalc = 0; s.nshadow = false; s.mshadow = false;
   if (type == 0) { s.priority = px >> 14; s.colorcalc = (px >> 11) & 7; px &= 0x7FF; s.nshadow = px == 0x7FE; }
   else if (type == 1) { s.priority = px >> 13; s.colorcalc = (px >> 11) & 3; px &= 0x7FF; s.nshadow = px == 0x7FE; }
   else if (type == 2) { s.mshadow = (px >> 15) != 0; s.priority = (px >> 14) & 1; s.colorcalc = (px >> 11) & 7; px &= 0x7FF; s.nshadow = px == 0x7FE; }
   else if (type == 3) { s.mshadow = (px >> 15) != 0; s.priority = (px >> 13) & 3; s.colorcalc = (px >> 11) & 3; px &= 0x7FF; s.nshadow = px == 0x7FE; }
   else if (type == 4) { s.mshadow = (px >> 15) != 0; s.priority = (px >> 13) & 3; s.colorcalc = (px >> 10) & 7; px &= 0x3FF; s.nshadow = px == 0x3FE; }
   else if (type == 5) { s.mshadow = (px >> 15) != 0; s.priority = (px >> 12) & 7; s.colorcalc = (px >> 11) & 1; px &= 0x7FF; s.nshadow = px == 0x7FE; }
   else if (type == 6) { s.mshadow = (px >> 15) != 0; s.priority = (px >> 12) & 7; s.colorcalc = (px >> 10) & 3; px &= 0x3FF; s.nshadow = px == 0x3FE; }
   else if (type == 7) { s.mshadow = (px >> 15) != 0; s.priority = (px >> 12) & 7; s.colorcalc = (px >> 9) & 7; px &= 0x1FF; s.nshadow = px == 0x1FE; }
   else if (type == 8) { s.priority = (px >> 7) & 1; px &= 0x7F; s.nshadow = px == 0x7E; }
   else if (type == 9) { s.priority = (px >> 7) & 1; s.colorcalc = (px >> 6) & 1; px &= 0x3F; s.nshadow = px == 0x3E; }
   else if (type == 10) { s.priority = (px >> 6) & 3; px &= 0x3F; s.nshadow = px == 0x3E; }
   else if (type == 11) { s.colorcalc = (px >> 6) & 3; px &= 0x3F; s.nshadow = px == 0x3E; }
   else if (type == 12) { s.priority = (px >> 7) & 1; s.nshadow = px == 0xFE; }
   else if (type == 13) { s.priority = (px >> 7) & 1; s.colorcalc = (px >> 6) & 1; s.nshadow = px == 0xFE; }
   else if (type == 14) { s.priority = (px >> 6) & 3; s.nshadow = px == 0xFE; }
   else if (type == 15) { s.colorcalc = (px >> 6) & 3; s.nshadow = px == 0xFE; }
   s.pixel = px;
   return s;
}
/* 78: line word L_SP_PRIO + n / L_SP_CCT + n with constant indices only (as
 * plane_line): a run-time index into the line words made the sprite shader
 * keep them in indexed registers (address register, 35 GPRs). */
FN S32 sp_prio(S32 n) {
   U32 a = LN(L_SP_PRIO + 0);
   if (n == 1) a = LN(L_SP_PRIO + 1);
   if (n == 2) a = LN(L_SP_PRIO + 2);
   if (n == 3) a = LN(L_SP_PRIO + 3);
   if (n == 4) a = LN(L_SP_PRIO + 4);
   if (n == 5) a = LN(L_SP_PRIO + 5);
   if (n == 6) a = LN(L_SP_PRIO + 6);
   if (n == 7) a = LN(L_SP_PRIO + 7);
   return TOI(a);
}
FN S32 sp_cct(S32 n) {
   U32 a = LN(L_SP_CCT + 0);
   if (n == 1) a = LN(L_SP_CCT + 1);
   if (n == 2) a = LN(L_SP_CCT + 2);
   if (n == 3) a = LN(L_SP_CCT + 3);
   if (n == 4) a = LN(L_SP_CCT + 4);
   if (n == 5) a = LN(L_SP_CCT + 5);
   if (n == 6) a = LN(L_SP_CCT + 6);
   if (n == 7) a = LN(L_SP_CCT + 7);
   return TOI(a);
}
/* pixels of the line before i that passed the early window test (the
 * readout position only advances for them) */
FN S32 sprite_readout_count(S32 i, S32 j, S32 vw, S32 vh) {
   S32 wctl = HDI(H_WCTL);
   if (HDI(H_SP_SWE) != 0 || (wctl & 0x2a) == 0) {
      if (HDI(H_SP_SWE) == 0 && (wctl & 0x80) == 0x80) return 0;
      return i;
   }
   Clip2 c = clip_ln(L_CLIP);
   S32 count = 0;
   if ((wctl & 0x20) != 0) {
      for (S32 k = 0; k < i; ++k)
         if (test_both_window(wctl, c, k, j, vw, vh) != 0) ++count;
      return count;
   }
   /* Without the sprite window, the result only changes at the window edges:
      each distinct start point (0 or an edge) opens a segment up to the
      nearest larger edge, counted when its first pixel passes. No arrays:
      indexed register writes are slow and Cemu cannot translate them. */
   S32 b0 = c.xs0;
   S32 b1 = c.xe0 + 1;
   S32 b2 = c.xs1;
   S32 b3 = c.xe1 + 1;
   for (S32 n = 0; n < 5; ++n) {
      S32 st = n == 0 ? 0 : (n == 1 ? b0 : (n == 2 ? b1 : (n == 3 ? b2 : b3)));
      BOOL dup = (n > 1 && st == b0) || (n > 2 && st == b1) || (n > 3 && st == b2) || (n > 0 && st == 0);
      if (dup || st < 0 || st >= i) continue;
      S32 en = i;
      if (b0 > st && b0 < en) en = b0;
      if (b1 > st && b1 < en) en = b1;
      if (b2 > st && b2 < en) en = b2;
      if (b3 > st && b3 < en) en = b3;
      if (test_both_window(wctl, c, st, j, vw, vh) != 0) count += en - st;
   }
   return count;
}
FN S32 sprite_alpha_rgb(S32 i, S32 j, S32 vw, S32 vh) {
   S32 alpha = 0x3F;
   S32 ccctl = HDI(H_SP_CCCTL);
   if (test_both_window(HDI(H_CCWCTL), clip_hd(H_CCCLIP), i, j, vw, vh) != 0 && (ccctl & 0x40) != 0) {
      S32 cs = HDI(H_SP_SPCCCS);
      S32 cn = HDI(H_SP_SPCCN);
      S32 p0 = LNI(L_SP_PRIO);
      if ((cs == 0 && p0 <= cn) || (cs == 1 && p0 == cn) || (cs == 2 && p0 >= cn) || cs == 3) {
         alpha = LNI(L_SP_CCT);
         if ((ccctl & 0x300) != 0) alpha |= 0x80;
      }
   }
   return alpha;
}
FN S32 sprite_alpha_bank(S32 i, S32 j, S32 vw, S32 vh, SprInfo s, U32 dot) {
   S32 alpha = 0x3F;
   S32 ccctl = HDI(H_SP_CCCTL);
   if (test_both_window(HDI(H_CCWCTL), clip_hd(H_CCCLIP), i, j, vw, vh) != 0 && (ccctl & 0x40) != 0) {
      S32 cs = HDI(H_SP_SPCCCS);
      S32 cn = HDI(H_SP_SPCCN);
      S32 pr = sp_prio(s.priority);
      BOOL transparent = (cs == 0 && pr <= cn) || (cs == 1 && pr == cn) || (cs == 2 && pr >= cn) ||
                         (cs == 3 && (dot & 0x80000000u) != 0u);
      if ((ccctl & 0x200) != 0) {
         alpha = sp_cct(s.colorcalc);
         if (transparent) alpha |= 0x80;
      } else if (transparent) {
         alpha = sp_cct(s.colorcalc);
         if ((ccctl & 0x100) != 0) alpha |= 0x80;
      }
   }
   return alpha;
}
/* framebuffer position read by output pixel i of line row oy */
STRUCT(SprPos) { S32 x; S32 y; };
FN SprPos sprite_pos(S32 i, S32 j, S32 vw, S32 vh) {
   SprPos r;
   S32 mode = HDI(H_SP_READOUT);
   r.y = LNI(L_Y);
   if (mode == 1) {
      r.x = ((HDI(H_SP_XST) + i * HDI(H_SP_DX) + j * HDI(H_SP_DXST)) >> 16 & 0xFFFF) & (HDI(H_SP_VDP1W) - 1);
      r.y = ((HDI(H_SP_YST) + i * HDI(H_SP_DY) + j * HDI(H_SP_DYST)) >> 16 & 0xFFFF) & (HDI(H_SP_VDP1H) - 1);
   } else if (mode == 0) r.x = i;
   else {
      S32 n = sprite_readout_count(i, j, vw, vh);
      if (mode == 2) r.x = n;
      else if (mode == 3) r.x = n >> 1;
      else r.x = n * 2;
   }
   return r;
}
FN Pix sprite_pixel(S32 i) {
   if (HDI(H_KIND) != VG_KIND_SPRITE || LNI(L_ENABLE) == 0) return pix_none();
   S32 j = LNI(L_J);
   S32 vw = HDI(H_VDP2W);
   S32 vh = HDI(H_VDP2H);
   S32 wctl = HDI(H_WCTL);
   BOOL swe = HDI(H_SP_SWE) != 0;
   if (!swe && test_both_window(wctl, clip_ln(L_CLIP), i, j, vw, vh) == 0) return pix_none();
   SprPos pos = sprite_pos(i, j, vw, vh);
   S32 type = HDI(H_SP_TYPE);
   S32 ls = HDI(H_LINESCREEN);
   S32 at = pos.y * HDI(H_SP_VDP1W) + pos.x;
   if (HDI(H_SP_PIXSIZE) == 2) {
      S32 pixel = TOI(fb_half(at));
      if (pixel == 0) return pix_none();
      if ((pixel & 0x8000) != 0 && HDI(H_SP_COLORMODE) != 0) {
         S32 alpha = sprite_alpha_rgb(i, j, vw, vh);
         if (pixel != 0x8000 || type < 2 || (type < 8 && !swe))
            return pix_put(LNI(L_SP_PRIO), line_color_offset(colsat16(alpha, TOU(pixel))), ls, 0, 0);
         return pix_none();
      }
      SprInfo s = sprite_info(type, pixel);
      if (s.nshadow) return pix_put(sp_prio(s.priority), colsat16(0x3f, 0u), ls, 1, 0);
      U32 dot = color_ram_get_color(HDI(H_CRAMMODE), HDI(H_SP_VDP1OFS) + s.pixel);
      S32 alpha = sprite_alpha_bank(i, j, vw, vh, s, dot);
      S32 st = 0;
      if (s.mshadow) {
         st = 2;
         if (s.pixel == 0) return pix_put(sp_prio(s.priority), line_color_offset(colsat32(alpha, 0u)), ls, st, 0);
      }
      if (swe && test_both_window(wctl, clip_ln(L_CLIP), i, j, vw, vh) == 0) return pix_none();
      return pix_put(sp_prio(s.priority), line_color_offset(colsat32(alpha, dot)), ls, st, 0);
   }
   S32 pixel = TOI(fb_byte(at));
   if (pixel == 0) return pix_none();
   SprInfo s = sprite_info(type, pixel);
   if (s.nshadow) return pix_put(sp_prio(s.priority), colsat16(0x3f, 0u), ls, 1, 0);
   U32 dot = color_ram_get_color(HDI(H_CRAMMODE), HDI(H_SP_VDP1OFS) + s.pixel);
   S32 alpha = sprite_alpha_bank(i, j, vw, vh, s, dot);
   return pix_put(sp_prio(s.priority), line_color_offset(colsat32(alpha, dot)), ls, 0, 0);
}
/* Sprite window mask: index written by output pixel i of row oy, or -1.
 * (VidsoftDrawSprite writes spr_window_mask[y * vdp2width + x] with the
 * framebuffer position, before the window test of the same pixel.) */
FN S32 sprite_mask_index(S32 i) {
   if (HDI(H_KIND) != VG_KIND_SPRITE || LNI(L_ENABLE) == 0 || HDI(H_SP_SWE) == 0) return -1;
   if (HDI(H_SP_PIXSIZE) != 2) return -1;
   S32 j = LNI(L_J);
   S32 vw = HDI(H_VDP2W);
   S32 vh = HDI(H_VDP2H);
   SprPos pos = sprite_pos(i, j, vw, vh);
   S32 pixel = TOI(fb_half(pos.y * HDI(H_SP_VDP1W) + pos.x));
   if (pixel == 0) return -1;
   if ((pixel & 0x8000) != 0 && HDI(H_SP_COLORMODE) != 0) return -1;
   SprInfo s = sprite_info(HDI(H_SP_TYPE), pixel);
   if (s.nshadow || !s.mshadow) return -1;
   S32 at = pos.y * vw + pos.x;
   return (at >= 0 && at < VG_MASK_BYTES) ? at : -1;
}

/* ------------------------------------------------------------ Titan compositor */
FN U32 t_alpha(U32 p) { return (p >> 24u) & 0x3Fu; }
FN U32 t_create(U32 a, U32 r, U32 g, U32 b) { return (a << 24u) | ((r & 0xFFu) << 16u) | ((g & 0xFFu) << 8u) | (b & 0xFFu); }
FN U32 blend_top(U32 top, U32 bottom) {
   U32 alpha = ((t_alpha(top) << 2u) + 3u) & 0xFFu;
   U32 ralpha = 0xFFu - alpha;
   U32 tr = div255(((top >> 16u) & 0xFFu) * alpha);
   U32 tg = div255(((top >> 8u) & 0xFFu) * alpha);
   U32 tb = div255((top & 0xFFu) * alpha);
   U32 br = div255(((bottom >> 16u) & 0xFFu) * ralpha);
   U32 bg = div255(((bottom >> 8u) & 0xFFu) * ralpha);
   U32 bb = div255((bottom & 0xFFu) * ralpha);
   return t_create(0x3Fu, tr + br, tg + bg, tb + bb);
}
FN U32 blend_bottom(U32 top, U32 bottom) {
   if ((top & 0x80000000u) == 0u) return top;
   U32 alpha = ((t_alpha(bottom) << 2u) + 3u) & 0xFFu;
   U32 ralpha = 0xFFu - alpha;
   U32 tr = div255(((top >> 16u) & 0xFFu) * alpha);
   U32 tg = div255(((top >> 8u) & 0xFFu) * alpha);
   U32 tb = div255((top & 0xFFu) * alpha);
   U32 br = div255(((bottom >> 16u) & 0xFFu) * ralpha);
   U32 bg = div255(((bottom >> 8u) & 0xFFu) * ralpha);
   U32 bb = div255((bottom & 0xFFu) * ralpha);
   return t_create(t_alpha(top), tr + br, tg + bg, tb + bb);
}
FN U32 blend_add(U32 top, U32 bottom) {
   U32 r = ((top >> 16u) & 0xFFu) + ((bottom >> 16u) & 0xFFu);
   U32 g = ((top >> 8u) & 0xFFu) + ((bottom >> 8u) & 0xFFu);
   U32 b = (top & 0xFFu) + (bottom & 0xFFu);
   return t_create(0x3Fu, r > 0xFFu ? 0xFFu : r, g > 0xFFu ? 0xFFu : g, b > 0xFFu ? 0xFFu : b);
}
FN U32 t_blend(S32 mode, U32 top, U32 bottom) {
   if (mode == 1) return blend_bottom(top, bottom);
   if (mode == 2) return blend_add(top, bottom);
   return blend_top(top, bottom);
}
FN BOOL t_trans(S32 mode, U32 p) {
   if (mode == 0) return t_alpha(p) < 0x3Fu;
   return (p & 0x80000000u) != 0u;
}
FN U32 t_fix_alpha(U32 p) { return (((p & 0x3F000000u) << 2u) + 0x03000000u) | (p & 0x00FFFFFFu); }
FN S32 a_prio(U32 a) { return TOI(a & 0xFFu); }
FN S32 a_ls(U32 a) { return TOI((a >> 8u) & 0xFFu); }
FN S32 a_stype(U32 a) { return TOI((a >> 16u) & 0xFFu); }
FN S32 a_sen(U32 a) { return TOI((a >> 24u) & 0xFFu); }
FN U32 line_screen(S32 ls, S32 y) {
   return DESC_W(VG_LINE(VG_COMPOSE, y) + C_LS + ((ls - 1) & 3));
}
/* dispbuffer value of display line y (TitanRenderLines with TitanDigPixel, or
 * TitanRenderLinesSimplified). lp/la: the six layer pixels at this position
 * (Titan order), layer_row: their row, back: back screen of layer_row. */
/* Element l of a six-word array, constant indices only (see plane_line). */
FN U32 pick6(U32 v[6], S32 l) {
   U32 r = v[0];
   if (l == 1) r = v[1];
   if (l == 2) r = v[2];
   if (l == 3) r = v[3];
   if (l == 4) r = v[4];
   if (l == 5) r = v[5];
   return r;
}
FN U32 compose_pixel(S32 y, S32 layer_row, U32 lp[6], U32 la[6]) {
   S32 mode = HDI(H_C_BLEND);
   if (HDI(H_C_SIMPL) != 0) {
      /* TitanRenderLinesSimplified: priorities 7..1, layers 4..0, each layer
         with priority > 0 visited once; the order (uniform) comes from the
         header (TitanVgCompose), so no per-pixel scan. */
      U32 sp = lp[5];
      S32 sprio = a_prio(la[5]);
      S32 norder = HDI(H_C_NORDER);
      for (S32 k = 0; k < 5; ++k) {
         if (k >= norder) break;
         S32 l = HDI(H_C_ORDER + k);
         S32 lpri = HDI(H_C_LPRIO + l);
         if (sprio >= lpri) {
            if (sp != 0u) return t_fix_alpha(sp);
         } else {
            U32 v = pick6(lp, l);
            if (v != 0u) return t_fix_alpha(v);
         }
      }
      if (sp != 0u) return t_fix_alpha(sp);
      /* backscreen[y]: element y of the back screen plane, i.e. row y/width */
      return t_fix_alpha(DESC_W(VG_LINE(VG_COMPOSE, udiv(y, HDI(H_VDP2W))) + C_BACK));
   }
   /* TitanDigPixel: the first two layer pixels in the order priority 7..1,
      layer 5..0, i.e. the two largest keys priority * 8 + layer (priority
      1..7); one pass, constant indices. */
   U32 p0 = 0u;
   U32 a0 = 0u;
   U32 p1 = 0u;
   U32 a1 = 0u;
   S32 k0 = -1;
   S32 k1 = -1;
#define VG_TOP2(l) { \
      S32 pr_ = a_prio(la[l]); \
      if (pr_ >= 1 && pr_ <= 7) { \
         S32 k_ = pr_ * 8 + (l); \
         if (k_ > k0) { k1 = k0; p1 = p0; a1 = a0; k0 = k_; p0 = lp[l]; a0 = la[l]; } \
         else if (k_ > k1) { k1 = k_; p1 = lp[l]; a1 = la[l]; } \
      } }
   VG_TOP2(0) VG_TOP2(1) VG_TOP2(2) VG_TOP2(3) VG_TOP2(4) VG_TOP2(5)
#undef VG_TOP2
   S32 n = (k0 >= 0 ? 1 : 0) + (k1 >= 0 ? 1 : 0);
   if (n < 2) {
      U32 back = DESC_W(VG_LINE(VG_COMPOSE, layer_row) + C_BACK);
      if (n == 0) { p0 = back; a0 = 0u; }
      else { p1 = back; a1 = 0u; }
   }
   if (a_ls(a0) != 0) p0 = t_blend(mode, p0, line_screen(a_ls(a0), y));
   S32 st = a_stype(a0);
   if (st == 2 && (p0 & 0xFFFFFFu) == 0u) {
      if (a_sen(a1) != 0) p0 = blend_top(0x20000000u, p1);
      else p0 = p1;
   } else if (st == 2) {
      if (t_trans(mode, p0)) p0 = t_blend(mode, p0, p1);
      if ((HDI(H_C_SPCTL) & 0x10) == 0) p0 = blend_top(0x20000000u, p0);
   } else if (st == 1) {
      if (a_sen(a1) != 0) p0 = blend_top(0x20000000u, p1);
      else p0 = p1;
   } else {
      if (t_trans(mode, p0)) p0 = t_blend(mode, p0, p1);
   }
   return (p0 != 0u) ? t_fix_alpha(p0) : 0u;
}
