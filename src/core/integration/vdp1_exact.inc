// SPDX-License-Identifier: GPL-2.0-or-later
/* Saturn VDP1 quad stepping for scaled/distorted sprites and polygons.
 *
 * The VDP1 draws a quad as dmax+1 lines between its left (A->D) and right
 * (B->C) edges, stepped with integer error terms, with an extra "anti-alias"
 * pixel whenever a line steps on its minor axis (no holes). Texture rows and
 * columns advance with their own error terms, so a shrunk sprite keeps a
 * specific set of texels: the old Yabause path picked columns by
 * (int)(i*w/len) and dropped other ones (the 1-pixel outlines of the
 * DoDonPachi hit-counter digits, 16x32 drawn at 12x25).
 *
 * Geometry, edge/line/texel stepping, pre-clip, endcode counting and HSS
 * follow Mednafen's ss/vdp1.c, vdp1_sprite.c and vdp1_common.h
 * (beetle-saturn-libretro 7126d65b83b65b4316736434ecca2f5ff4f1a3dd,
 * GPL-2.0-or-later, (C) 2015-2020 Mednafen Team), rewritten with plain ints.
 * Texel decode and framebuffer writes stay with Yabause's getpixel/putpixel
 * (color modes, SPD, MSB, mesh, color calculation, clip windows), so this
 * file changes only which texel goes to which pixel. Gouraud keeps the
 * Yabause float model, interpolated along the new edges and lines. */

#if defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_GPU_BATCHED)
static const int mgx_vdp1_exact_fast = 0; /* stores must go through MGX_STORE16 */
#else
int mgx_vdp1_exact_fast = 1; /* 0: every pixel through getpixel/putpixel (tests) */
#endif

#ifdef MERCURYGX2_VDP1_MID
int mgx_vdp1_mid = -1; /* tests: MGX_VDP1_MID=0 putpixel as before, 1 mid plot with getpixel, else mid plot + fast texel decode */
#endif
typedef struct { int t, tinc, error, error_inc, error_adj; } MgxVTex;

static INLINE void mgx_vtex_setup(MgxVTex *s, unsigned length, int tstart, int tend, int sf, int tfudge)
{
   const int dt = tend - tstart;
   const int abs_dt = abs(dt);
   s->t = (tstart * sf) | tfudge;
   s->tinc = dt >= 0 ? sf : -sf;
   if((int)length <= abs_dt) {
      s->error_inc = (abs_dt + 1) * 2;
      s->error_adj = (int)length * 2;
      s->error = abs_dt + 1 - ((int)length * 2 + (dt < 0 ? 1 : 0));
   } else {
      s->error_inc = abs_dt * 2;
      s->error_adj = ((int)length - 1) * 2;
      s->error = (int)length - ((int)length * 2 - (dt < 0 ? 1 : 0));
   }
}

static INLINE int mgx_vtex_prestep(MgxVTex *s)
{
   while(s->error >= 0) { s->t += s->tinc; s->error -= s->error_adj; }
   s->error += s->error_inc;
   return s->t;
}

typedef struct {
   int d_error, d_error_inc, d_error_adj, d_error_cmp;
   int x, x_inc, x_error, x_error_inc, x_error_adj, x_error_cmp;
   int y, y_inc, y_error, y_error_inc, y_error_adj, y_error_cmp;
} MgxEdge;

static INLINE int mgx_sx13(int v) { return (int)((unsigned)v << 19) >> 19; }
#ifdef MERCURYGX2_VDP1_FIELD_SKIP
#ifdef MERCURYGX2_VDP1_FIELD_SKIP_SWITCH
static int mgx_vdp1_field_skip(void) { /* test builds: MGX_VDP1_FIELD_SKIP=0 keeps the old path */
   static int on = -1;
   if (on < 0) { const char *e = getenv("MGX_VDP1_FIELD_SKIP"); on = e ? atoi(e) : 1; }
   return on;
}
#else
#define mgx_vdp1_field_skip() 1
#endif
#endif

static void mgx_edge_setup(MgxEdge *e, int x0, int y0, int x1, int y1, int dmax)
{
   const int dx = mgx_sx13(x1 - x0), dy = mgx_sx13(y1 - y0);
   const int adx = abs(dx), ady = abs(dy);
   const int m = adx > ady ? adx : ady;
   e->x = x0; e->x_inc = dx >= 0 ? 1 : -1;
   e->x_error_inc = 2 * adx; e->x_error_adj = -2 * m; e->x_error = -m - 1;
   e->x_error_cmp = dy < 0 ? -1 : 0;
   e->y = y0; e->y_inc = dy >= 0 ? 1 : -1;
   e->y_error_inc = 2 * ady; e->y_error_adj = -2 * m; e->y_error = -m - 1;
   e->y_error_cmp = dx < 0 ? -1 : 0;
   e->d_error = -dmax - 1; e->d_error_inc = 2 * m; e->d_error_adj = -2 * dmax;
   e->d_error_cmp = ((ady > adx) ? dy : dx) < 0 ? -1 : 0;
}

static INLINE void mgx_edge_step(MgxEdge *e)
{
   e->d_error += e->d_error_inc;
   if(e->d_error >= e->d_error_cmp) {
      e->d_error += e->d_error_adj;
      e->x_error += e->x_error_inc;
      if(e->x_error >= e->x_error_cmp) { e->x += e->x_inc; e->x_error += e->x_error_adj; }
      e->y_error += e->y_error_inc;
      if(e->y_error >= e->y_error_cmp) { e->y += e->y_inc; e->y_error += e->y_error_adj; }
   }
}

typedef struct {
   Vdp1 *regs; vdp1cmd_struct *cmd; u8 *ram; u8 *fb;
   int textured, gouraud, ecd, hss_eos, flip;
   int cx0, cy0, cx1, cy1;       /* per-pixel "left the clip area" window */
   int pix, vis, transparent;    /* last fetched texel */
   int row;                      /* getpixel row for this line */
   int ec_count;
   int big_line;                 /* lines longer than this are not drawn */
   /* Fast path (replace mode, 16-bit framebuffer, no MSB/mesh/user clip/
    * color calculation): texels decoded and stored here, with the same
    * results as getpixel + putpixel. */
   int enc, spd, ec, bank;
   int ffetch;                   /* 112: mid path decodes texels as the fast path */
   u32 src, rowbytes, rowaddr;
   u16 *fb16; int fbwords;
} MgxQuad;

/* Fetch texel t (already in Saturn direction, flips included) into the
 * context. Returns 1 when the line must stop on its second endcode. */
static INLINE int mgx_quad_fetch(MgxQuad *q, int t)
{
   MGX_LANE_DECL(q->regs);
   int col = t;
   if(q->flip & 1) col = characterWidth - 1 - col; /* getpixel flips back */
   if(getpixel(q->row, col, q->cmd, q->ram, q->regs)) {
      q->transparent = 1;
      return --q->ec_count <= 0;
   }
   q->pix = currentPixel; q->vis = currentPixelIsVisible; q->transparent = 0;
   return 0;
}

static INLINE void mgx_quad_plot(MgxQuad *q, int x, int y)
{
   MGX_LANE_DECL(q->regs);
   if(q->transparent) return;
   currentPixel = q->pix; currentPixelIsVisible = q->vis;
   if(vdp1pixelsize == 2) putpixel(x, y, q->regs, q->cmd, q->fb);
   else putpixel8(x, y, q->regs, q->cmd, q->fb);
}

static INLINE int mgx_fast_fetch(MgxQuad *q, int t)
{
   u32 v; int dot;
   switch(q->enc) {
   case 0:
   case 1:
      dot = T1ReadByte(q->ram, (q->rowaddr + ((u32)t >> 1)) & 0x7FFFF);
      dot = (t & 1) ? (dot & 0xF) : (dot >> 4);
      if(q->ec && dot == 0xF) { q->transparent = 1; return --q->ec_count <= 0; }
      if(!dot && !q->spd) { q->transparent = 1; return 0; }
      if(q->enc == 0) v = (u32)((q->bank & 0xfff0) | dot);
      else {
         v = T1ReadWord(q->ram, ((u32)dot * 2 + ((u32)q->bank << 3)) & 0x7FFFF);
         if(!v && !q->spd) { q->transparent = 1; return 0; }
      }
      break;
   case 2:
      dot = T1ReadByte(q->ram, (q->rowaddr + (u32)t) & 0x7FFFF) & 0x3F;
      if(q->ec && dot == 63) dot = 0;
      if(!dot && !q->spd) { q->transparent = 1; return 0; }
      v = (u32)((q->bank & 0xffc0) | dot);
      break;
   case 3:
      dot = T1ReadByte(q->ram, (q->rowaddr + (u32)t) & 0x7FFFF) & 0x7F;
      if(!dot && !q->spd) { q->transparent = 1; return 0; }
      v = (u32)((q->bank & 0xff80) | dot);
      break;
   case 4:
      dot = T1ReadByte(q->ram, (q->rowaddr + (u32)t) & 0x7FFFF);
      if(q->ec && dot == 0xFF) { q->transparent = 1; return --q->ec_count <= 0; }
      if(!dot && !q->spd) { q->transparent = 1; return 0; }
      v = (u32)((q->bank & 0xff00) | dot);
      break;
   default: /* 5, 6: 16bpp */
      v = T1ReadWord(q->ram, (q->rowaddr + 2 * (u32)t) & 0x7FFFF);
      if(q->ec && v == 0x7fff) { q->transparent = 1; return --q->ec_count <= 0; }
      if(!(v & 0x8000) && !q->spd) { q->transparent = 1; return 0; }
      break;
   }
   q->pix = (int)v; q->transparent = 0;
   return 0;
}

#ifdef MERCURYGX2_VDP1_MID
/* 112: getpixel for a textured line (color modes 0-6), decoded as
 * mgx_fast_fetch, with getpixel's side effects on the lane: currentPixel
 * gets the texel value as getpixel computes it (the end code itself on an
 * end code, which leaves currentPixelIsVisible alone), currentPixelIsVisible
 * the mode's mask. A later command in color mode 7 reads them. A texel is
 * transparent when nothing can be drawn: !SPD and value 0 (then
 * value & mask is 0 too, and the MSB-on path needs a nonzero value). */
static INLINE int mgx_mid_fetch(MgxQuad *q, int t)
{
   MGX_LANE_DECL(q->regs);
   int dot, cp;
   switch(q->enc) {
   case 0:
   case 1:
      dot = T1ReadByte(q->ram, (q->rowaddr + ((u32)t >> 1)) & 0x7FFFF);
      dot = (t & 1) ? (dot & 0xF) : (dot >> 4);
      if(q->ec && dot == 0xF) { currentPixel = 0xF; q->transparent = 1; return --q->ec_count <= 0; }
      cp = dot;
      if(!(dot == 0 && !q->spd))
         cp = q->enc == 0 ? ((q->bank & 0xfff0) | dot) : (int)T1ReadWord(q->ram, ((u32)dot * 2 + ((u32)q->bank << 3)) & 0x7FFFF);
      break;
   case 2:
      dot = T1ReadByte(q->ram, (q->rowaddr + (u32)t) & 0x7FFFF) & 0x3F;
      if(q->ec && dot == 63) dot = 0;
      cp = dot;
      if(!(dot == 0 && !q->spd)) cp = (q->bank & 0xffc0) | dot;
      break;
   case 3:
      dot = T1ReadByte(q->ram, (q->rowaddr + (u32)t) & 0x7FFFF) & 0x7F;
      cp = dot;
      if(!(dot == 0 && !q->spd)) cp = (q->bank & 0xff80) | dot;
      break;
   case 4:
      dot = T1ReadByte(q->ram, (q->rowaddr + (u32)t) & 0x7FFFF);
      if(q->ec && dot == 0xFF) { currentPixel = 0xFF; q->transparent = 1; return --q->ec_count <= 0; }
      cp = dot;
      if(!(dot == 0 && !q->spd)) cp = (q->bank & 0xff00) | dot;
      break;
   default: /* 5, 6 */
      cp = T1ReadWord(q->ram, (q->rowaddr + 2 * (u32)t) & 0x7FFFF);
      if(q->ec && cp == 0x7fff) { currentPixel = 0x7fff; q->transparent = 1; return --q->ec_count <= 0; }
      if(!(cp & 0x8000) && !q->spd) cp = 0;
      break;
   }
   currentPixel = cp; currentPixelIsVisible = q->vis;
   q->pix = cp; q->transparent = !q->spd && cp == 0;
   return 0;
}
#endif

static INLINE void mgx_fast_plot(MgxQuad *q, int x, int y)
{
   MGX_LANE_DECL(q->regs);
   if(MGX_LANE_ROW_OUT(y)) return; /* the fast path runs without interlace: the row is y */
   if(q->transparent || (unsigned)x > (unsigned)q->cx1 || (unsigned)y > (unsigned)q->cy1) return;
   const int idx = y * vdp1width + x;
   if(idx < q->fbwords) q->fb16[idx] = (u16)q->pix;
}

#ifdef MERCURYGX2_VDP1_MODE_LOG
/* test only (round 112): line pixels per command mode, printed at exit */
#include <stdio.h>
#include <stdlib.h>
static unsigned mgx_mode_key;
static struct { unsigned key; unsigned long long quads, lines, pixels; } mgx_mode_tab[512];
static unsigned long long mgx_mode_total;
static int mgx_mode_cmp(const void *a, const void *b)
{ const unsigned long long x = ((const unsigned long long *)a)[3], y = ((const unsigned long long *)b)[3]; return x < y ? 1 : x > y ? -1 : 0; }
static void mgx_mode_dump(void)
{
   unsigned i;
   qsort(mgx_mode_tab, 512, sizeof(mgx_mode_tab[0]), mgx_mode_cmp);
   fprintf(stderr, "VDP1 MODE total_pixels=%llu\n", mgx_mode_total);
   for(i = 0; i < 24 && mgx_mode_tab[i].pixels; ++i)
      fprintf(stderr, "VDP1 MODE pmod=%04x fast=%u tex=%u gour=%u il=%u px=%u quads=%llu lines=%llu pixels=%llu pct=%.1f\n",
         mgx_mode_tab[i].key & 0xFFFF, (mgx_mode_tab[i].key >> 16) & 1, (mgx_mode_tab[i].key >> 17) & 1, (mgx_mode_tab[i].key >> 18) & 1,
         (mgx_mode_tab[i].key >> 19) & 3, (mgx_mode_tab[i].key >> 21) & 3,
         mgx_mode_tab[i].quads, mgx_mode_tab[i].lines, mgx_mode_tab[i].pixels, 100.0 * mgx_mode_tab[i].pixels / (mgx_mode_total ? mgx_mode_total : 1));
}
static unsigned mgx_mode_slot(unsigned key)
{
   static int reg; unsigned h = (key * 2654435761u) >> 23, n;
   if(!reg) { reg = 1; atexit(mgx_mode_dump); }
   for(n = 0; n < 512; ++n, h = (h + 1) & 511)
      if(mgx_mode_tab[h].key == key || !mgx_mode_tab[h].quads) { mgx_mode_tab[h].key = key; return h; }
   return 0;
}
static int mgx_mode_on(void) { extern unsigned long long mercury_saturn_frames(void); static int f = -1; if(f < 0) { const char *e = getenv("MGX_MODE_FROM"); f = e ? atoi(e) : 0; } return mercury_saturn_frames() >= (unsigned long long)f; }
#endif
#ifdef MERCURYGX2_VDP1_MID
/* 112: putpixel for the 16-bit framebuffer with the command's constants
 * taken once per line, the Gouraud color in locals (the caller's
 * COLOR_PARAMS) and the same tests in the same order: DIL field, row
 * (interlace halves it), lane rows, framebuffer bound, mesh, IsClipped
 * (user window inside/outside, then the system window), MSB on, SPD /
 * visibility, then the color calculation of CMDPMOD bits 0-2. The lane's
 * currentPixel/currentPixelIsVisible get what putpixel leaves there. */
typedef struct {
   u16 *fb; int width, r0, r1, il2, dil, mode, mesh, spd, msb, uce, ucout, chrome;
   int ux1, ux2, uy1, uy2, sx2, sy2;
} MgxMid;
static INLINE void mgx_mid_setup(MgxMid *m, const MgxQuad *q)
{
   MGX_LANE_DECL(q->regs);
   const u16 pm = q->cmd->CMDPMOD;
   const Vdp1 *r = q->regs;
   m->fb = (u16 *)q->fb; m->width = vdp1width;
#ifdef MERCURYGX2_VDP1_LANES
   m->r0 = mgx_lane->row0; m->r1 = mgx_lane->row1;
#else
   m->r0 = 0; m->r1 = 1 << 30;
#endif
   m->il2 = vdp1interlace == 2; m->dil = (r->FBCR >> 2) & 1;
   m->mode = pm & 7; m->mesh = (pm & 0x0100) != 0; m->spd = (pm & 0x40) != 0; m->msb = (pm & 0x8000) != 0;
   m->uce = (pm & 0x0400) != 0; m->ucout = ((pm >> 9) & 3) == 3;
   m->chrome = (((pm >> 3) & 7) != 5) && (((pm >> 3) & 7) != 1);
   m->ux1 = r->userclipX1; m->ux2 = r->userclipX2; m->uy1 = r->userclipY1; m->uy2 = r->userclipY2;
   m->sx2 = r->systemclipX2; m->sy2 = r->systemclipY2;
}
#define MGX_MID_COLOR(r,g,b) (((r)&0x1F)|(((g)&0x1F)<<5)|(((b)&0x1F)<<10) |0x8000 )
/* The Gouraud color as putpixel converts it, (int) of each double of
 * leftColumnColor, kept per channel and converted again only when the
 * double leaves the range that truncates to the kept value (on the PPC each
 * conversion goes through memory: fctiwz, stfiwx, lwz). Along a line the
 * double only moves by adding the same step, so only one end is tested:
 * upward the range of i >= 0 ends at i + 1 (reached), that of i < 0 at i
 * (passed); downward, symmetrically. */
typedef struct { double b; int i, dir, strict; } MgxGi;
static INLINE void mgx_gi_bound(MgxGi *g)
{
   if(g->dir > 0) { if(g->i >= 0) { g->b = g->i + 1.0; g->strict = 0; } else { g->b = (double)g->i; g->strict = 1; } }
   else if(g->dir < 0) { if(g->i <= 0) { g->b = g->i - 1.0; g->strict = 0; } else { g->b = (double)g->i; g->strict = 1; } }
}
static INLINE void mgx_gi_init(MgxGi *g, double x, double step)
{
   g->i = (int)x; g->dir = step > 0 ? 1 : step < 0 ? -1 : 0; g->b = 0; g->strict = 0;
   mgx_gi_bound(g);
}
static INLINE __attribute__((always_inline)) void mgx_gi_step(MgxGi *g, double x)
{
   const int out = g->dir > 0 ? (g->strict ? x > g->b : x >= g->b) : g->dir < 0 ? (g->strict ? x < g->b : x <= g->b) : 0;
   if(out) { g->i = (int)x; mgx_gi_bound(g); }
}
static INLINE __attribute__((always_inline)) void mgx_mid_plot(const MgxMid *m, MgxQuad *q, int x, int y, const MgxGi *gi)
{
   MGX_LANE_DECL(q->regs);
   int cp = q->pix, row, idx;
   u16 *ip;
   currentPixel = cp; currentPixelIsVisible = q->vis; /* as mgx_quad_plot, before putpixel's tests */
   if(m->il2 && (m->dil ? !(y & 1) : (y & 1))) return;   /* CheckDil */
   row = m->il2 ? y >> 1 : y;                           /* y >= 0 (11-bit) */
   if(row < m->r0 || row >= m->r1) return;
   idx = row * m->width + x;
   if(idx >= 0x20000) return;
   if(m->mesh && ((x ^ row) & 1)) return;
   if(m->uce) {
      int uc = !(x >= m->ux1 && x <= m->ux2 && y >= m->uy1 && y <= m->uy2);
      if(m->ucout) uc = !uc;
      if(uc) return;
   }
   if(!(x >= 0 && x <= m->sx2 && y >= 0 && y <= m->sy2)) return;
   ip = m->fb + idx;
   if(m->msb && cp) { *ip |= 0x8000; return; }
   if(!(m->spd || (cp & q->vis))) return;
   switch(m->mode) {
   default:
   case 0: if(!((cp == 0) && !m->spd)) *ip = (u16)cp; break;
   case 1: if(*ip & 0x8000) *ip = (u16)(alphablend16(*ip, 0, 1 << 7) | 0x8000); break;
   case 2: *ip = (u16)(((cp & ~0x8421) >> 1) | 0x8000); break;
   case 3: if(*ip & 0x8000) *ip = (u16)(alphablend16(*ip, (u32)cp, 1 << 7) | 0x8000); else *ip = (u16)cp; break;
   case 4:
      if(m->chrome && gi[1].i == 16 && gi[2].i == 16) {
         /* (int)(r - 16): r - 16 is exact, and below 16 both it and
            (int)r - 16 clamp to 0 */
         int c = gi[0].i - 0x10;
         if(c < 0) c = 0;
         cp = cp + c; currentPixel = cp;
         *ip = (u16)cp;
         break;
      }
      *ip = (u16)MGX_MID_COLOR(gouraudAdjust(cp & 0x001F, gi[0].i), gouraudAdjust((cp & 0x03e0) >> 5, gi[1].i),
                               gouraudAdjust((cp & 0x7c00) >> 10, gi[2].i));
      break;
   case 5: case 6: case 7:
      *ip = (u16)(alphablend16(MGX_MID_COLOR(gi[0].i, gi[1].i, gi[2].i), (u32)cp, 1 << 7) | 0x8000);
      break;
   }
}
#endif
/* One line, Mednafen VDP1_SetupDrawLine + DrawLine with AA=1. */
#ifdef MERCURYGX2_VDP1_MID
#define MGX_FFETCH(mid) ((mid) && q->ffetch)
#define MGX_MID_FETCH(q, t) mgx_mid_fetch(q, t)
#else
#define MGX_FFETCH(mid) 0
#define MGX_MID_FETCH(q, t) 0
#endif
static INLINE __attribute__((always_inline)) void mgx_quad_line_t(MgxQuad *q, int x0, int y0, int x1, int y1, int t0, int t1,
                          const COLOR_PARAMS *c0, const COLOR_PARAMS *c1, const int fast, const int mid, COLOR_PARAMS *lcp)
{
   MGX_LANE_DECL(q->regs);
   const u16 mode = q->cmd->CMDPMOD;
   const int pcd = mode & 0x800, uce = mode & 0x400, ucm = mode & 0x200;
#ifdef MERCURYGX2_VDP1_FIELD_SKIP
   /* 73: double-density interlace draws one field per frame and putpixel
    * drops the pixels of the other one (CheckDil). A horizontal line (the
    * minor axis never steps: every pixel is on row y0, no AA pixel) of that
    * field would be dropped whole: skip it. Texel fetches, end codes and
    * Gouraud start over at each line, so nothing carries to the next one.
    * Sprites drawn in high-resolution interlaced screens (Cotton Boomerang's
    * character select, Sonic Jam's menu) cost half. */
   if(vdp1interlace == 2 && mgx_sx13(y1 - y0) == 0 && mgx_vdp1_field_skip() && CheckDil(y0 & 0x7FF, q->regs)) return;
#endif
   if(!pcd) {
      int clipped, swapped;
      if(uce && !ucm) {
         const Vdp1 *r = q->regs;
         clipped = (x0 > r->userclipX2 && x1 > r->userclipX2) || (x0 < r->userclipX1 && x1 < r->userclipX1) ||
                   (y0 > r->userclipY2 && y1 > r->userclipY2) || (y0 < r->userclipY1 && y1 < r->userclipY1);
         swapped = y0 == y1 && (x0 < r->userclipX1 || x0 > r->userclipX2);
      } else {
         clipped = (x0 > q->regs->systemclipX2 && x1 > q->regs->systemclipX2) || (x0 < 0 && x1 < 0) ||
                   (y0 > q->regs->systemclipY2 && y1 > q->regs->systemclipY2) || (y0 < 0 && y1 < 0);
         swapped = y0 == y1 && x0 > q->regs->systemclipX2;
      }
      if(clipped) return; /* reduced to a clipped point: nothing drawn */
      if(swapped) {
         int k;
         k = x0; x0 = x1; x1 = k; k = y0; y0 = y1; y1 = k; k = t0; t0 = t1; t1 = k;
         { const COLOR_PARAMS *c = c0; c0 = c1; c1 = c; }
      }
   }
   const int dx = mgx_sx13(x1 - x0), dy = mgx_sx13(y1 - y0);
   const int adx = abs(dx), ady = abs(dy);
   const int len = adx > ady ? adx : ady;
   if(len > q->big_line) return;
#ifdef MERCURYGX2_VDP1_LANES
   /* A line whose rows (the AA pixel included) are all outside this lane's
    * framebuffer rows draws nothing here: like the field skip above, nothing
    * carries to the next line (texels, end codes and Gouraud start over). */
   {
      const int ya = y0 < y0 + dy ? y0 : y0 + dy, yb = y0 < y0 + dy ? y0 + dy : y0;
      /* plotted rows are 11-bit (wy & 0x7FF): only when no row can wrap */
      if(ya > -2047 && yb < 2046 &&
         ((yb + 1) / vdp1interlace < mgx_lane->row0 || (ya - 1) / vdp1interlace >= mgx_lane->row1)) return;
   }
#endif
#ifdef MERCURYGX2_VDP1_MODE_LOG
   if(mgx_mode_on()) { const unsigned k = mgx_mode_slot(mgx_mode_key); mgx_mode_tab[k].lines++; mgx_mode_tab[k].pixels += (unsigned)len + 1; mgx_mode_total += (unsigned)len + 1; }
#endif
   const int xi = dx >= 0 ? 1 : -1, yi = dy >= 0 ? 1 : -1;
   MgxVTex tex;
   if(q->textured) {
      q->ec_count = 2;
      if(len < abs(t1 - t0) && (mode & 0x1000)) {
         q->ec_count = 0x7fffffff;
         mgx_vtex_setup(&tex, (unsigned)len + 1, t0 >> 1, t1 >> 1, 2, q->hss_eos);
      } else mgx_vtex_setup(&tex, (unsigned)len + 1, t0, t1, 1, 0);
      if(fast) (void)mgx_fast_fetch(q, tex.t);
      else if(MGX_FFETCH(mid)) (void)MGX_MID_FETCH(q, tex.t);
      else (void)mgx_quad_fetch(q, tex.t);
   } else {
      /* Solid primitive: one fetch gives the color for the whole line. */
      getpixel(0, 0, q->cmd, q->ram, q->regs);
      q->pix = currentPixel; q->vis = currentPixelIsVisible; q->transparent = 0;
   }
   int aax, aay;
   if(ady > adx) {
      if(yi < 0) { aax = xi < 0 ? -1 : 0; aay = xi < 0 ? 1 : 0; }
      else { aax = xi > 0 ? 1 : 0; aay = xi > 0 ? -1 : 0; }
   } else {
      if(xi < 0) { aax = yi > 0 ? 1 : 0; aay = yi > 0 ? 1 : 0; }
      else { aax = yi < 0 ? -1 : 0; aay = yi < 0 ? -1 : 0; }
   }
   int err, err_inc, err_adj, x = x0, y = y0, mx, my, nx, ny;
   if(ady > adx) {
      err_inc = 2 * adx; err_adj = -2 * ady; err = -ady - 1;
      y -= yi; mx = 0; my = yi; nx = xi; ny = 0;
   } else {
      err_inc = 2 * ady; err_adj = -2 * adx; err = -adx - 1;
      x -= xi; mx = xi; my = 0; nx = 0; ny = yi;
   }
   err -= err_inc;
   /* AA: error + 1 and compare + 1 (compare starts at 0 for AA lines). */
   err++;
   const int err_cmp = 1;
   double gr = 0, gg = 0, gb = 0;
   if(q->gouraud) {
      *lcp = *c0;
      gr = interpolate(c0->r, c1->r, len + 1);
      gg = interpolate(c0->g, c1->g, len + 1);
      gb = interpolate(c0->b, c1->b, len + 1);
   }
   int drawn_ac = 1;
#ifdef MERCURYGX2_VDP1_MID
   MgxMid mm;
   MgxGi gi[3];
   if(mid) {
      mgx_mid_setup(&mm, q);
      mgx_gi_init(&gi[0], lcp->r, gr); mgx_gi_init(&gi[1], lcp->g, gg); mgx_gi_init(&gi[2], lcp->b, gb);
   }
#define MGX_MID_PLOT(x, y) do { if(mid) { if(!q->transparent) mgx_mid_plot(&mm, q, x, y, gi); } else mgx_quad_plot(q, x, y); } while(0)
#define MGX_MID_GSTEP() do { if(mid) { mgx_gi_step(&gi[0], lcp->r); mgx_gi_step(&gi[1], lcp->g); mgx_gi_step(&gi[2], lcp->b); } } while(0)
#else
#define MGX_MID_PLOT(x, y) mgx_quad_plot(q, x, y)
#define MGX_MID_GSTEP() ((void)0)
#endif
   /* Mednafen keeps the line position in 11 bits per axis (xy & 0x07FF07FF):
    * plotted coordinates wrap, and the line ends when the wrapped position
    * equals the wrapped end point. The difference is 13-bit sign-extended,
    * so with unwrapped ints the end point may never be met (endless line). */
#define MGX_QPIX(px, py) do { \
      const int wx_ = (px) & 0x7FF, wy_ = (py) & 0x7FF; \
      const int out_ = wx_ < q->cx0 || wx_ > q->cx1 || wy_ < q->cy0 || wy_ > q->cy1; \
      if(out_ && !drawn_ac) return; \
      drawn_ac &= out_; \
      if(fast) mgx_fast_plot(q, wx_, wy_); \
      else MGX_MID_PLOT(wx_, wy_); \
   } while(0)
   for(;;) {
      if(q->textured) {
         while(tex.error >= 0) {
            tex.t += tex.tinc; tex.error -= tex.error_adj;
            if((fast ? mgx_fast_fetch(q, tex.t) : MGX_FFETCH(mid) ? MGX_MID_FETCH(q, tex.t) : mgx_quad_fetch(q, tex.t)) && !q->ecd) return;
         }
         tex.error += tex.error_inc;
      }
      x += mx; y += my;
      err += err_inc;
      if(err >= err_cmp) {
         err += err_adj;
         MGX_QPIX(x + aax, y + aay);
         x += nx; y += ny;
      }
      if(q->gouraud) { lcp->r += gr; lcp->g += gg; lcp->b += gb; MGX_MID_GSTEP(); }
      MGX_QPIX(x, y);
      if(!((x - x1) & 0x7FF) && !((y - y1) & 0x7FF)) break;
   }
#undef MGX_QPIX
#undef MGX_MID_PLOT
#undef MGX_MID_GSTEP
}

/* Horizontal line on the fast path: no AA pixel (the minor axis never
 * steps), one row check, texel decode specialized per color mode. Same
 * texel/pixel pairs, endcode stops and clip exit as mgx_quad_line_t. */
static INLINE __attribute__((always_inline)) void mgx_hline_fast_t(MgxQuad *q, int x0, int y, int x1, int t0, int t1, const int enc)
{
   const u16 mode = q->cmd->CMDPMOD;
   y &= 0x7FF; /* 11-bit row, as mgx_quad_line_t */
   if(y > q->cy1) return; /* every pixel clipped: nothing stored either way */
#ifdef MERCURYGX2_VDP1_LANES
   {  /* another lane's row: nothing of this line is stored here (texels and
         end codes start over at each line) */
      MGX_LANE_DECL(q->regs);
      if(MGX_LANE_ROW_OUT(y)) return;
   }
#endif
   if(!(mode & 0x800)) {
      if((x0 > q->cx1 && x1 > q->cx1) || (x0 < 0 && x1 < 0)) return;
      if(x0 > q->cx1) { int k = x0; x0 = x1; x1 = k; k = t0; t0 = t1; t1 = k; }
   }
   const int dx = mgx_sx13(x1 - x0), len = abs(dx);
   if(len > q->big_line) return;
   const int xi = dx >= 0 ? 1 : -1;
   int ec_count = 2;
   MgxVTex tex;
   const int hss = len < abs(t1 - t0) && (mode & 0x1000);
   if(hss) { ec_count = 0x7fffffff; mgx_vtex_setup(&tex, (unsigned)len + 1, t0 >> 1, t1 >> 1, 2, q->hss_eos); }
   else mgx_vtex_setup(&tex, (unsigned)len + 1, t0, t1, 1, 0);
   const u8 *ram = q->ram; const u32 rowaddr = q->rowaddr;
   const int spd = q->spd, ec = q->ec, bank = q->bank, ecd = q->ecd;
   u32 pix = 0; int transparent = 1;
   /* Decode texel t into pix/transparent; evaluates to 1 on a stopping endcode. */
#define MGX_HFETCH(t_) ({ int stop_ = 0; const int tt_ = (t_); int dot_; u32 v_ = 0; transparent = 0; \
      switch(enc) { \
      case 0: case 1: \
         dot_ = T1ReadByte(ram, (rowaddr + ((u32)tt_ >> 1)) & 0x7FFFF); \
         dot_ = (tt_ & 1) ? (dot_ & 0xF) : (dot_ >> 4); \
         if(ec && dot_ == 0xF) { transparent = 1; stop_ = --ec_count <= 0; break; } \
         if(!dot_ && !spd) { transparent = 1; break; } \
         if(enc == 0) v_ = (u32)((bank & 0xfff0) | dot_); \
         else { v_ = T1ReadWord(ram, ((u32)dot_ * 2 + ((u32)bank << 3)) & 0x7FFFF); if(!v_ && !spd) transparent = 1; } \
         break; \
      case 2: \
         dot_ = T1ReadByte(ram, (rowaddr + (u32)tt_) & 0x7FFFF) & 0x3F; \
         if(ec && dot_ == 63) dot_ = 0; \
         if(!dot_ && !spd) { transparent = 1; break; } \
         v_ = (u32)((bank & 0xffc0) | dot_); break; \
      case 3: \
         dot_ = T1ReadByte(ram, (rowaddr + (u32)tt_) & 0x7FFFF) & 0x7F; \
         if(!dot_ && !spd) { transparent = 1; break; } \
         v_ = (u32)((bank & 0xff80) | dot_); break; \
      case 4: \
         dot_ = T1ReadByte(ram, (rowaddr + (u32)tt_) & 0x7FFFF); \
         if(ec && dot_ == 0xFF) { transparent = 1; stop_ = --ec_count <= 0; break; } \
         if(!dot_ && !spd) { transparent = 1; break; } \
         v_ = (u32)((bank & 0xff00) | dot_); break; \
      default: \
         v_ = T1ReadWord(ram, (rowaddr + 2 * (u32)tt_) & 0x7FFFF); \
         if(ec && v_ == 0x7fff) { transparent = 1; stop_ = --ec_count <= 0; break; } \
         if(!(v_ & 0x8000) && !spd) transparent = 1; \
         break; \
      } \
      if(!transparent) pix = v_; stop_; })
   int x = x0 - xi, drawn_ac = 1;
   if(!ec) {
      /* Pixels before the clip window store nothing and, without endcodes,
       * their texels have no effect: only step the texel counter. */
      int k = x0 <= -2048 || x0 >= 2048 ? 0 : /* only where no 11-bit wrap can bring pixels back */
              xi > 0 ? (x0 < 0 ? -x0 : 0) : (x0 > q->cx1 ? x0 - q->cx1 : 0);
      if(k > len) k = len;
      if(k > 0) {
         for(int j = 0; j < k; ++j) {
            while(tex.error >= 0) { tex.t += tex.tinc; tex.error -= tex.error_adj; }
            tex.error += tex.error_inc;
         }
         x += k * xi;
      }
   }
   (void)MGX_HFETCH(tex.t);
   u16 *const row = q->fb16 + y * vdp1width;
   const int rowlimit = q->fbwords - y * vdp1width, cx1 = q->cx1;
   for(;;) {
      if(ec) {
         while(tex.error >= 0) {
            tex.t += tex.tinc; tex.error -= tex.error_adj;
            if(MGX_HFETCH(tex.t) && !ecd) return;
         }
      } else if(tex.error >= 0) {
         /* No endcodes: skipped texels have no effect, decode the last one. */
         do { tex.t += tex.tinc; tex.error -= tex.error_adj; } while(tex.error >= 0);
         (void)MGX_HFETCH(tex.t);
      }
      tex.error += tex.error_inc;
      x += xi;
      const int wx = x & 0x7FF, out = wx > cx1; /* 11-bit position, as mgx_quad_line_t */
      if(out && !drawn_ac) return;
      drawn_ac &= out;
      if(!out && !transparent && wx < rowlimit) row[wx] = (u16)pix;
      if(!((x - x1) & 0x7FF)) break;
   }
#undef MGX_HFETCH
}

static void mgx_quad_line(MgxQuad *q, int x0, int y0, int x1, int y1, int t0, int t1,
                          const COLOR_PARAMS *c0, const COLOR_PARAMS *c1)
{ MGX_LANE_DECL(q->regs); mgx_quad_line_t(q, x0, y0, x1, y1, t0, t1, c0, c1, 0, 0, &leftColumnColor); }
#ifdef MERCURYGX2_VDP1_MID
static void mgx_quad_line_mid(MgxQuad *q, int x0, int y0, int x1, int y1, int t0, int t1,
                              const COLOR_PARAMS *c0, const COLOR_PARAMS *c1)
{
   MGX_LANE_DECL(q->regs);
   COLOR_PARAMS lc = leftColumnColor;
   mgx_quad_line_t(q, x0, y0, x1, y1, t0, t1, c0, c1, 0, 1, &lc);
   leftColumnColor = lc;
}
#endif
static void mgx_quad_line_fast(MgxQuad *q, int x0, int y0, int x1, int y1, int t0, int t1)
{
   if(y0 == y1 && mgx_vdp1_exact_fast < 2) {
      switch(q->enc) {
      case 0: mgx_hline_fast_t(q, x0, y0, x1, t0, t1, 0); return;
      case 1: mgx_hline_fast_t(q, x0, y0, x1, t0, t1, 1); return;
      case 2: mgx_hline_fast_t(q, x0, y0, x1, t0, t1, 2); return;
      case 3: mgx_hline_fast_t(q, x0, y0, x1, t0, t1, 3); return;
      case 4: mgx_hline_fast_t(q, x0, y0, x1, t0, t1, 4); return;
      default: mgx_hline_fast_t(q, x0, y0, x1, t0, t1, 5); return;
      }
   }
   {  MGX_LANE_DECL(q->regs); mgx_quad_line_t(q, x0, y0, x1, y1, t0, t1, NULL, NULL, 1, 0, &leftColumnColor); }
}

/* A=(ax,ay) B C D clockwise from the top left, as in the command table. */
static void mgx_exact_quad(int ax, int ay, int bx, int by, int cx, int cy, int dx_, int dy_,
                           u8 *ram, Vdp1 *regs, vdp1cmd_struct *cmd, u8 *fb)
{
   MgxQuad q;
   MGX_LANE_DECL(regs);
#ifdef MERCURYGX2_VDP1_LANES
   {  /* whole quad outside this lane's rows: its lines lie between the
         vertices (+1 for the AA pixel); not when coordinates could wrap */
      int lo = ay, hi = ay;
      if(by < lo) lo = by; if(by > hi) hi = by;
      if(cy < lo) lo = cy; if(cy > hi) hi = cy;
      if(dy_ < lo) lo = dy_; if(dy_ > hi) hi = dy_;
      if(lo > -2047 && hi < 2046 && ((hi + 1) / vdp1interlace < mgx_lane->row0 || (lo - 1) / vdp1interlace >= mgx_lane->row1)) return;
   }
#endif
   const int shape = cmd->CMDCTRL & 7;
   const unsigned w = ((cmd->CMDSIZE >> 8) & 0x3F) * 8, h = cmd->CMDSIZE & 0xFF;
   const unsigned cm = (cmd->CMDPMOD >> 3) & 7;
   q.regs = regs; q.cmd = cmd; q.ram = ram; q.fb = fb;
   q.textured = !(shape >= 4 && shape <= 6);
   q.gouraud = (cmd->CMDPMOD & 0x8004) == 0x4;
   q.ecd = (cmd->CMDPMOD & 0x80) != 0;
   q.hss_eos = (regs->FBCR & 0x10) ? 1 : 0;
   q.flip = (cmd->CMDCTRL >> 4) & 3;
   q.big_line = 0xFFF;
   if((cmd->CMDPMOD & 0x400) && !(cmd->CMDPMOD & 0x200)) {
      q.cx0 = regs->userclipX1; q.cy0 = regs->userclipY1;
      q.cx1 = regs->userclipX2; q.cy1 = regs->userclipY2;
   } else {
      q.cx0 = 0; q.cy0 = 0; q.cx1 = regs->systemclipX2; q.cy1 = regs->systemclipY2;
   }
   characterWidth = (int)w; characterHeight = (int)h;
   q.transparent = 0; q.pix = 0; q.vis = 0; q.row = 0; q.ec_count = 2;
   q.enc = (int)cm; q.spd = (cmd->CMDPMOD & 0x40) != 0; q.ec = !q.ecd; q.bank = cmd->CMDCOLR;
   q.src = (u32)cmd->CMDSRCA << 3;
   q.rowbytes = cm <= 1 ? w >> 1 : cm <= 4 ? w : w * 2;
   q.rowaddr = q.src;
   q.fb16 = (u16 *)fb; q.fbwords = 0x40000 / 2;
   int fast = mgx_vdp1_exact_fast && q.textured && cm != 7 && !(cmd->CMDPMOD & 0x8507) &&
              vdp1pixelsize == 2 && vdp1interlace == 1 && q.cx0 == 0 && q.cy0 == 0 &&
              q.cx1 >= 0 && q.cy1 >= 0;

#ifdef MERCURYGX2_VDP1_MODE_LOG
   mgx_mode_key = (cmd->CMDPMOD & 0xFFFF) | ((unsigned)fast << 16) | ((unsigned)q.textured << 17) | ((unsigned)q.gouraud << 18) | ((unsigned)(vdp1interlace & 3) << 19) | ((unsigned)(vdp1pixelsize & 3) << 21);
   if(mgx_mode_on()) mgx_mode_tab[mgx_mode_slot(mgx_mode_key)].quads++;
#endif
#ifdef MERCURYGX2_VDP1_MID
   /* 112: the 16-bit framebuffer without the fast path's limits */
   if(mgx_vdp1_mid < 0) { const char *e = getenv("MGX_VDP1_MID"); mgx_vdp1_mid = (e && (e[0] == '0' || e[0] == '1')) ? e[0] - '0' : 2; }
   const int mid = !fast && vdp1pixelsize == 2 && mgx_vdp1_mid;
   /* textured, not the undefined color mode 7: getpixel's decode as in
      mgx_fast_fetch (transparent texels draw nothing in any mode), with
      the encoding's visibility mask */
   q.ffetch = mid && mgx_vdp1_mid == 2 && q.textured && cm != 7;
   if(q.ffetch) { static const int vis[7] = {0xf, 0xffff, 0x3f, 0x7f, 0xff, 0xffff, 0xffff}; q.vis = vis[cm]; }
#endif
   int dmax = abs(mgx_sx13(dx_ - ax));
   { const int v = abs(mgx_sx13(dy_ - ay)); if(v > dmax) dmax = v; }
   { const int v = abs(mgx_sx13(cx - bx)); if(v > dmax) dmax = v; }
   { const int v = abs(mgx_sx13(cy - by)); if(v > dmax) dmax = v; }
   dmax &= 0xFFF;

   MgxEdge e0, e1;
   mgx_edge_setup(&e0, ax, ay, dx_, dy_, dmax);
   mgx_edge_setup(&e1, bx, by, cx, cy, dmax);

   /* Columns: the texel run of each line goes 0..w-1 (reversed for H flip),
    * in units of the color mode's texel addressing (always 1 here: getpixel
    * addresses texels, not bytes). Rows: 0..h-1 over dmax+1 lines. */
   const int hflip = q.flip & 1, vflip = (q.flip >> 1) & 1;
   const int tl = hflip ? (w ? (int)w - 1 : 0) : 0;
   const int tr = hflip ? 0 : (w ? (int)w - 1 : 0);
   MgxVTex big_t;
   {
      const int v0 = vflip ? (h ? (int)h - 1 : 0) : 0;
      const int v1 = vflip ? 0 : (h ? (int)h - 1 : 0);
      mgx_vtex_setup(&big_t, (unsigned)dmax + 1, v0, v1, 1, 0);
   }
   (void)cm;

   COLOR_PARAMS ga = {0,0,0}, gbc = {0,0,0}, gc = {0,0,0}, gd = {0,0,0};
   if(q.gouraud) {
      gouraudTable(ram, regs, cmd);
      ga.r = gouraudA.r; ga.g = gouraudA.g; ga.b = gouraudA.b;
      gbc.r = gouraudB.r; gbc.g = gouraudB.g; gbc.b = gouraudB.b;
      gc.r = gouraudC.r; gc.g = gouraudC.g; gc.b = gouraudC.b;
      gd.r = gouraudD.r; gd.g = gouraudD.g; gd.b = gouraudD.b;
   }

   for(int i = 0; i <= dmax; ++i) {
      const int v = mgx_vtex_prestep(&big_t);
      /* getpixel flips rows itself: hand it the unflipped row. */
      q.row = vflip ? (int)h - 1 - v : v;
      COLOR_PARAMS c0, c1;
      if(q.gouraud) {
         const double f = dmax ? (double)i / dmax : 0.0;
         c0.r = ga.r + (gd.r - ga.r) * f; c0.g = ga.g + (gd.g - ga.g) * f; c0.b = ga.b + (gd.b - ga.b) * f;
         c1.r = gbc.r + (gc.r - gbc.r) * f; c1.g = gbc.g + (gc.g - gbc.g) * f; c1.b = gbc.b + (gc.b - gbc.b) * f;
      }
#ifdef MERCURYGX2_VDP1_MID
      if(q.ffetch) q.rowaddr = q.src + (u32)v * q.rowbytes;
#endif
      if(fast) {
         q.rowaddr = q.src + (u32)v * q.rowbytes;
         mgx_quad_line_fast(&q, e0.x, e0.y, e1.x, e1.y, tl, tr);
      }
#ifdef MERCURYGX2_VDP1_MID
      else if(mid) mgx_quad_line_mid(&q, e0.x, e0.y, e1.x, e1.y, tl, tr, &c0, &c1);
#endif
      else mgx_quad_line(&q, e0.x, e0.y, e1.x, e1.y, tl, tr, &c0, &c1);
      mgx_edge_step(&e0);
      mgx_edge_step(&e1);
   }
}

/* Scaled sprite corners as the VDP1 derives them from the zoom point
 * (Mednafen SpriteBase FORMAT_SCALED). */
static void mgx_exact_scaled(u8 *ram, Vdp1 *regs, vdp1cmd_struct *cmd, u8 *fb)
{
   const unsigned zp = (cmd->CMDCTRL >> 8) & 0xF;
   const int zx = mgx_sx13(cmd->CMDXA), zy = mgx_sx13(cmd->CMDYA);
   const int dw = mgx_sx13(cmd->CMDXB), dh = mgx_sx13(cmd->CMDYB);
   const int altx = mgx_sx13(cmd->CMDXC), alty = mgx_sx13(cmd->CMDYC);
   int px[4], py[4];
   for(int i = 0; i < 4; ++i) { px[i] = zx; py[i] = zy; }
   switch(zp >> 2) {
   case 0: py[2] = alty; py[3] = alty; break;
   case 1: py[2] += dh; py[3] += dh; break;
   case 2: py[0] -= dh >> 1; py[1] -= dh >> 1; py[2] += (dh + 1) >> 1; py[3] += (dh + 1) >> 1; break;
   case 3: py[0] -= dh; py[1] -= dh; break;
   }
   switch(zp & 3) {
   case 0: px[1] = altx; px[2] = altx; break;
   case 1: px[1] += dw; px[2] += dw; break;
   case 2: px[0] -= dw >> 1; px[1] += (dw + 1) >> 1; px[2] += (dw + 1) >> 1; px[3] -= dw >> 1; break;
   case 3: px[0] -= dw; px[3] -= dw; break;
   }
   for(int i = 0; i < 4; ++i) { px[i] += regs->localX; py[i] += regs->localY; }
   if(is_pre_clipped(px[0], py[0], px[3], py[3], px[1], py[1], px[2], py[2], regs)) return;
   mgx_exact_quad(px[0], py[0], px[1], py[1], px[2], py[2], px[3], py[3], ram, regs, cmd, fb);
}
