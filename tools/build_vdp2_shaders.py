#!/usr/bin/env python3
"""Builds the VDP2-on-GPU shaders: GLSL 3.30 = prelude + vdp2gpu_layout.h +
vdp2gpu_pixel.inc (the source the host reference model also compiles) + one
main per pass, compiled by the shared SDK's CafeGLSL glslcompiler into GFD
(.gsh), embedded in a C header. Passes: layer (scroll), rot, sprite, mask
(points), compose."""
import argparse, os, re, subprocess, sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('out', type=Path, help='output header (.h)')
p.add_argument('--compiler', type=Path, default=root.parent / 'sdk/tools/cafeglsl/glslcompiler')
p.add_argument('--work', type=Path, help='directory for the generated GLSL/.gsh (default: next to out)')
p.add_argument('--disasm', action='store_true', help='keep the R600 disassembly (-v) next to each .gsh')
p.add_argument('--debug-paths', action='store_true', help='keep the AUTOTEST diagnostic outputs (u_dbg); 78: left out of\n'
               'console builds, they made the layer shader 3.6x larger (22 instead of 10 GPRs)')
a = p.parse_args()
work = (a.work or a.out.parent / 'vdp2gpu-shaders').resolve()
work.mkdir(parents=True, exist_ok=True)
layout = (root / 'src/core/vdp2gpu/vdp2gpu_layout.h').read_text()
pixel = (root / 'src/core/vdp2gpu/vdp2gpu_pixel.inc').read_text()

PRELUDE = r"""#version 330
#define VG_GLSL 1
#define U32 uint
#define S32 int
#define BOOL bool
#define TOU(x) uint(x)
#define TOI(x) int(x)
#define FN
#define STRUCT(n) struct n
uniform usampler2D t_vram;
uniform usampler2D t_cram;
uniform usampler2D t_desc;
uniform usampler2D t_fb;
uniform usampler2D t_mask;
uniform uvec4 u_hdr[64];
/* Every table is an RGBA32UI view, 4 words per texel, 1024 words per row.
   The CPU writes the words big-endian. GX2 sets no endian swap for texture
   formats, so the console GPU reads them byte-reversed unless the texture's
   ENDIAN_SWAP is 8IN32 (set by the backend) or the shader swaps (VG_BSWAP
   variant). The backend picks one by a self-test at start-up (physical 61:
   tables read reversed; Cemu 2.6 reads RGBA32UI words in CPU order). */
uint vg_bswap(uint v) { return (v >> 24u) | ((v >> 8u) & 0xFF00u) | ((v & 0xFF00u) << 8u) | (v << 24u); }
uvec4 vg_bswap4(uvec4 v) { return (v >> 24u) | ((v >> 8u) & 0xFF00u) | ((v & 0xFF00u) << 8u) | (v << 24u); }
#ifdef VG_BSWAP
#define VG_TF(s, i) vg_bswap(texelFetch(s, ivec2(((i) >> 2) & 255, (i) >> 10), 0)[(i) & 3])
#define VG_TF4(s, at) vg_bswap4(texelFetch(s, at, 0))
#else
#define VG_TF(s, i) texelFetch(s, ivec2(((i) >> 2) & 255, (i) >> 10), 0)[(i) & 3]
#define VG_TF4(s, at) texelFetch(s, at, 0)
#endif
#define VRAM_W(i) VG_TF(t_vram, (i) & 131071)
#define CRAM_W(i) VG_TF(t_cram, (i) & 1023)
#define DESC_W(i) VG_TF(t_desc, (i))
#define FB_W(i) VG_TF(t_fb, (i))
#define MASK_B(i) texelFetch(t_mask, ivec2((i) & 1023, (i) >> 10), 0).r
#define HD(k) u_hdr[(k) >> 2][(k) & 3]
"""

# Layer passes draw one quad per line row. The vertex shader reads the row
# (RGBA32 view of the descriptor table, 4 words per texel) once and hands it
# to the pixel shader as flat varyings; a_pos = (x corner, row, y corner).
# 78 (row pairs): a line of the layer is stored as a strip 2 texels high and
# half as wide: pixel i of line r at (i >> 1, 2 * r + (i & 1)). The GPU shades
# 2x2 quads; a quad 1 row high left half of every 2x2 quad idle (helper
# pixels). u_size = (target width, height, drawn width / 2, layer).
def line_vs(vecs, swap):
    return (r"""#version 330
#define VG_BSWAP 1
""" if swap else r"""#version 330
""") + r"""uvec4 vg_bswap4(uvec4 v) { return (v >> 24u) | ((v >> 8u) & 0xFF00u) | ((v & 0xFF00u) << 8u) | (v << 24u); }
#ifdef VG_BSWAP
#define VG_TF4(s, at) vg_bswap4(texelFetch(s, at, 0))
#else
#define VG_TF4(s, at) texelFetch(s, at, 0)
#endif
uniform usampler2D t_desc4;
layout(location = 0) in vec4 a_pos;
uniform vec4 u_size;   /* target width, height; drawn width; layer */
flat out uvec4 v_ln[%d];
out vec2 v_pix;
void main() {
   int row = int(a_pos.y);
   int base = (8 * 256 + (int(u_size.w) * 512 + row) * 128) >> 2;
   for (int k = 0; k < %d; ++k) v_ln[k] = VG_TF4(t_desc4, ivec2((base + k) & 255, (base + k) >> 8));
   v_pix = vec2(a_pos.x * u_size.z, 2.0 * (float(row) + a_pos.z));
   gl_Position = vec4(v_pix.x / u_size.x * 2.0 - 1.0, 1.0 - v_pix.y / u_size.y * 2.0, 0.0, 1.0);
}
""" % (vecs, vecs)

QUAD_VS = r"""#version 330
layout(location = 0) in vec4 a_pos;
uniform vec4 u_size;
out vec2 v_pix;
void main() {
   v_pix = vec2(a_pos.x * u_size.z, a_pos.y + a_pos.z);
   gl_Position = vec4(v_pix.x / u_size.x * 2.0 - 1.0, 1.0 - v_pix.y / u_size.y * 2.0, 0.0, 1.0);
}
"""

# 79: the compositor draws only the rows of the current field. u_size.w =
# first row + 1024 * row step (step 2 in double-density interlace): a_pos.y is
# the n-th drawn row, at first + n * step. Before, every row was drawn and the
# other field's rows discarded in the pixel shader, which on the GPU still
# costs the whole shader for them (half of the compositor's time in interlace).
COMPOSE_VS = r"""#version 330
layout(location = 0) in vec4 a_pos;
uniform vec4 u_size;
out vec2 v_pix;
void main() {
   int code = int(u_size.w);
   int inc = code >> 10;
   float row = a_pos.y * float(inc < 1 ? 1 : inc) + float(code & 1023);
   v_pix = vec2(a_pos.x * u_size.z, row + a_pos.z);
   gl_Position = vec4(v_pix.x / u_size.x * 2.0 - 1.0, 1.0 - v_pix.y / u_size.y * 2.0, 0.0, 1.0);
}
"""

def line_ps(vecs, call):
    return r"""
flat in uvec4 v_ln[%d];
uvec4 g_ln[%d];
#define LN(k) g_ln[((k) >> 2) < %d ? ((k) >> 2) : %d][(k) & 3]
in vec2 v_pix;
layout(location = 0) out uvec4 o_px;
""" % (vecs, vecs, vecs, vecs - 1), r"""
#ifdef VG_DEBUG_PATHS
uniform ivec4 u_dbg;
#endif
void main() {
   for (int k = 0; k < %d; ++k) g_ln[k] = v_ln[k];
   /* row pairs: the Saturn pixel (column, line) of this texel */
   vec2 lpix = vec2(float(2 * int(floor(v_pix.x)) + (int(floor(v_pix.y)) & 1)) + 0.5, floor(v_pix.y * 0.5) + 0.5);
#ifdef VG_DEBUG_PATHS
   if (u_dbg.x == 20) { /* AUTOTEST: x after zoom/mask (R), line Y (G), line j (B) */
      int i = int(floor(lpix.x));
      int m = HDI(H_MOSX);
      int x = zoom_coord(HDI(H_X), udiv(i, m) * m, LNI(L_ZOOMK)) & HDI(H_XMASK);
      o_px = uvec4(uint(x & 255) | (uint(LNI(L_Y) & 255) << 8u) | (uint(LNI(L_J) & 255) << 16u), 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 23) { /* line word (band k: vec4 k, rows 0-55 .x, 56-111 .y, 112-167 .z, 168- .w) */
      int k = udiv(int(floor(lpix.x)), 32);
      int c = udiv(int(floor(lpix.y)), 56);
      uvec4 w4 = g_ln[k < %d ? k : 0];
      uint v = c == 0 ? w4.x : c == 1 ? w4.y : c == 2 ? w4.z : w4.w;
      o_px = uvec4((v & 0xFFu) | (((v >> 8u) & 0xFFu) << 8u) | (((v >> 16u) & 0xFFu) << 16u), 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 39) { /* raw VRAM word (i + 1024 * (row & 127)), low 24 bits */
      uint v = VRAM_W(int(floor(lpix.x)) + 1024 * (int(floor(lpix.y)) & 127));
      o_px = uvec4(v & 0xFFFFFFu, 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 40) { /* raw VRAM word, high 8 bits */
      uint v = VRAM_W(int(floor(lpix.x)) + 1024 * (int(floor(lpix.y)) & 127));
      o_px = uvec4(v >> 24u, 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 43) { /* plane table: constant-index selection vs dynamic read, band n = x / 40 */
      int n = udiv(int(floor(lpix.x)), 40) & 15;
      int k = 18 + n;
      int a = plane_line(n);
      int b = int(g_ln[k >> 2][k & 3]);
      o_px = uvec4(a == b ? 0x00FF00u : (0x0000FFu | (uint(n) << 16u)), 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 44) { /* plane_line(n) value, band n = x / 40 */
      int n = udiv(int(floor(lpix.x)), 40) & 15;
      o_px = uvec4(uint(plane_line(n)) & 0xFFFFFFu, 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 41) { /* scroll_trace of pixel x=20 of this row, stage = x / 80 */
      uint v = scroll_trace(20, udiv(int(floor(lpix.x)), 80));
      o_px = uvec4(v & 0xFFFFFFu, 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 38) { /* scroll_trace, stage = row / 28 */
      uint v = scroll_trace(int(floor(lpix.x)), udiv(int(floor(lpix.y)), 28));
      o_px = uvec4(v & 0xFFFFFFu, 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 24) { /* alpha-related header fields in 32-pixel bands */
      int band = udiv(int(floor(lpix.x)), 32);
      int v = band == 0 ? HDI(H_KIND) : band == 1 ? HDI(H_ALPHA) : band == 2 ? HDI(H_SCMODE) : band == 3 ? HDI(H_SPECIALCODE) :
              band == 4 ? HDI(H_CCWCTL) : band == 5 ? HDI(H_R_SIMPLE) : band == 6 ? HDI(H_SCFUNC) : band == 7 ? HDI(H_ISBITMAP) :
              band == 8 ? HDI(H_COLORNUMBER) : HDI(H_PRIORITY);
      o_px = uvec4(uint(v & 255) | (uint((v >> 8) & 255) << 8u) | (uint((v >> 16) & 255) << 16u), 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 22) { /* fields in 32-pixel bands: value bytes in R,G,B */
      int band = udiv(int(floor(lpix.x)), 32);
      int v = band == 0 ? HDI(H_PPW_BITS) : band == 1 ? HDI(H_PPH_BITS) : band == 2 ? HDI(H_PAGEWH_BITS) : band == 3 ? HDI(H_PLANEW_BITS) :
              band == 4 ? HDI(H_MAPWH) : band == 5 ? HDI(H_PDS_BITS) : band == 6 ? HDI(H_SUPP) : band == 7 ? HDI(H_PATTERNWH) :
              band == 8 ? LNI(L_PLANETBL) : LNI(L_PLANETBL + 1);
      o_px = uvec4(uint(v & 255) | (uint((v >> 8) & 255) << 8u) | (uint((v >> 16) & 255) << 16u), 1u, 0u, 0u);
      return;
   }
   if (u_dbg.x == 21) { /* header and line words: X (R), ZOOMK>>8 (G), PLANETBL[0]>>8 (B) */
      o_px = uvec4(uint(HDI(H_X) & 255) | (uint((LNI(L_ZOOMK) >> 8) & 255) << 8u) | (uint((LNI(L_PLANETBL) >> 8) & 255) << 16u), 1u, 0u, 0u);
      return;
   }
#endif
   Pix p = %s;
   o_px = p.ok ? uvec4(p.pixel, p.attr, 0u, 0u) : uvec4(0u);
}
""" % (vecs, vecs, call)

# AUTOTEST check (VG_CHECK): GPU image vs the CPU renderer's image of the same
# frame. Each 4x4 block with any RGB difference becomes a magenta/green
# checkerboard (visible after any scaling of the capture); equal pixels show
# the GPU image.
DIFF_PS = r"""#version 330
#define VG_GLSL 1
uniform sampler2D t_gpu;
uniform sampler2D t_ref;
uniform ivec4 u_ref;   /* image width, height */
in vec2 v_pix;
layout(location = 0) out vec4 o_color;
void main() {
   ivec2 q = ivec2(floor(v_pix));
   ivec2 b = ivec2(q.x & ~3, q.y & ~3);
   bool diff = false;
   for (int dy = 0; dy < 4; ++dy)
      for (int dx = 0; dx < 4; ++dx) {
         ivec2 p = b + ivec2(dx, dy);
         if (p.x < u_ref.x && p.y < u_ref.y) {
            vec3 g = texelFetch(t_gpu, p, 0).rgb * 255.0;
            vec3 r = texelFetch(t_ref, p, 0).rgb * 255.0;
            if (any(greaterThan(abs(g - r), vec3(0.5)))) diff = true;
         }
      }
   if (diff) o_color = ((((q.x >> 2) + (q.y >> 2)) & 1) == 0) ? vec4(1.0, 0.0, 1.0, 1.0) : vec4(0.0, 1.0, 0.0, 1.0);
   else o_color = vec4(texelFetch(t_gpu, q, 0).rgb, 1.0);
}
"""

# 0.4.1: double-density interlace (bob) made whole again. The current field
# (rows 0.. of t_cur, display line p + 2k) gives its own lines; a line of the
# other field comes from the previous field (t_prev), as on a CRT where the
# two fields are seen together. Only where that line would show combing is it
# replaced by the mean of the current field's lines above and below:
# - the picture moves there (those two lines differ from the field before,
#   t_prev2, same parity: exact, the pictures are digital);
# - the old pixel lies outside the colours of both neighbours (a tooth);
# - and the current line is not a mesh / dither texture (pixels alternating
#   along the line): there the old line is the other half of the pattern.
# Bob alone (80-86) left thin details and meshes blinking every frame
# (Fighters Megamix energy bars, Cotton Boomerang's character select).
# u_info: x the current field's first line (0 or 1), y bit 0 t_prev usable,
# bit 1 t_prev2 usable, z the field's rows, w the image width.
DEINT_PS = r"""#version 330
uniform sampler2D t_cur;
uniform sampler2D t_prev;
uniform sampler2D t_prev2;
uniform ivec4 u_info;
in vec2 v_pix;
layout(location = 0) out vec4 o_color;
float far(vec3 x, vec3 y) { vec3 d = abs(x - y); return max(d.r, max(d.g, d.b)); }
void main() {
   ivec2 q = ivec2(floor(v_pix));
   int p = u_info.x;
   int last = u_info.z - 1;
   int d = q.y - p;
   if ((d & 1) == 0) {
      o_color = vec4(texelFetch(t_cur, ivec2(q.x, clamp(d >> 1, 0, last)), 0).rgb, 1.0);
      return;
   }
   int ka = clamp((d - 1) >> 1, 0, last);
   int kb = clamp((d + 1) >> 1, 0, last);
   vec3 a = texelFetch(t_cur, ivec2(q.x, ka), 0).rgb;
   vec3 b = texelFetch(t_cur, ivec2(q.x, kb), 0).rgb;
   vec3 mean = (a + b) * 0.5;
   if ((u_info.y & 1) == 0) { o_color = vec4(mean, 1.0); return; }
   int kp = clamp((q.y - (1 - p)) >> 1, 0, last);
   vec3 o = texelFetch(t_prev, ivec2(q.x, kp), 0).rgb;
   if (u_info.y == 3) {
      vec3 a2 = texelFetch(t_prev2, ivec2(q.x, ka), 0).rgb;
      vec3 b2 = texelFetch(t_prev2, ivec2(q.x, kb), 0).rgb;
      if (all(equal(a, a2)) && all(equal(b, b2))) { o_color = vec4(o, 1.0); return; }
   }
   const float t = 0.1;
   vec3 lo = min(a, b) - vec3(t), hi = max(a, b) + vec3(t);
   bool tooth = any(lessThan(o, lo)) || any(greaterThan(o, hi));
   int xl = max(q.x - 1, 0), xr = min(q.x + 1, u_info.w - 1);
   vec3 al = texelFetch(t_cur, ivec2(xl, ka), 0).rgb;
   vec3 ar = texelFetch(t_cur, ivec2(xr, ka), 0).rgb;
   bool mesh = far(a, al) > t && far(a, ar) > t && far(al, ar) <= t;
   o_color = vec4(tooth && !mesh ? mean : o, 1.0);
}
"""

# Line words passed to each pass as flat varyings (4 per vec4): the highest
# word its pixel code reads must be below 4 * vecs (LN clamps to the last
# vector). 76: sprites read L_SP_PRIO / L_SP_CCT (words 18-33) -> 9.
LINE_VECS = {'layer': 9, 'rot': 23, 'sprite': 9}
# 78: a hi-res rotation layer is drawn at half width (H_C_HALF): texel k holds
# pixels 2k and 2k + 1, which rot_pixel draws the same (it uses ox >> 1).
CALLS = {'layer': 'scroll_pixel(int(floor(lpix.x)))', 'rot': 'rot_pixel(int(floor(lpix.x)) << (HDI(H_HIRES) != 0 ? 1 : 0))',
         'sprite': 'sprite_pixel(int(floor(lpix.x)))'}

COMPOSE_PS_HEAD = r"""
#define LN(k) 0u
"""
COMPOSE_PS_MAIN = r"""
uniform usampler2D t_l0;
uniform usampler2D t_l1;
uniform usampler2D t_l2;
uniform usampler2D t_l3;
uniform usampler2D t_l4;
uniform usampler2D t_l5;
in vec2 v_pix;
#ifdef VG_DEBUG_PATHS
uniform ivec4 u_dbg;
#endif
layout(location = 0) out vec4 o_color;
/* 78 row pairs: texel of layer pixel (x, row) */
ivec2 lt(ivec2 p) { return ivec2(p.x >> 1, 2 * p.y + (p.x & 1)); }
#ifdef VG_DEBUG_PATHS
/* AUTOTEST diagnostics (u_dbg.x = 1): vertical bands, each testing one link */
vec4 debug_bands(ivec2 q) {
   int band = udiv(q.x, 40);
   ivec2 at = lt(ivec2(q.x, q.y >> 1));
   if (band == 0) return vec4(1.0, 0.0, 0.0, 1.0);                                   /* compose + present */
   if (band == 1) return HDI(H_VDP2W) == 320 || HDI(H_VDP2W) == 352 ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 1.0, 1.0); /* uniforms */
   if (band == 2) return HDI(H_C_VALID) == 1 ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 1.0, 1.0);
   if (band == 3) { uint b = DESC_W(VG_LINE(VG_COMPOSE, q.y) + C_BACK); return vec4(float(b & 0xFFu), float((b >> 8u) & 0xFFu), float((b >> 16u) & 0xFFu), 255.0) / 255.0; }
   if (band == 4) { uint w = DESC_W(VG_HDR(0) + H_KIND) + DESC_W(VG_HDR(1) + H_KIND) + DESC_W(VG_HDR(2) + H_KIND) + DESC_W(VG_HDR(3) + H_KIND); return vec4(float(w) / 8.0, float(DESC_W(VG_HDR(5) + H_KIND)) / 3.0, 0.0, 1.0); }
   if (band == 5) { uint p = texelFetch(t_l3, at, 0).r; return vec4(float(p & 0xFFu), float((p >> 8u) & 0xFFu), float((p >> 16u) & 0xFFu), 255.0) / 255.0; }
   if (band == 6) { uint a = texelFetch(t_l3, at, 0).g; return vec4(float(a & 7u) / 7.0, float((a >> 8u) & 3u) / 3.0, 0.0, 1.0); }
   if (band == 7) { uint p = texelFetch(t_l5, at, 0).r; return vec4(float(p & 0xFFu), float((p >> 8u) & 0xFFu), float((p >> 16u) & 0xFFu), 255.0) / 255.0; }
   if (band == 8) { uint p = texelFetch(t_l2, at, 0).r | texelFetch(t_l1, at, 0).r | texelFetch(t_l0, at, 0).r | texelFetch(t_l4, at, 0).r; return vec4(float(p & 0xFFu), float((p >> 8u) & 0xFFu), float((p >> 16u) & 0xFFu), 255.0) / 255.0; }
   return vec4(0.0, 0.0, 0.0, 1.0);
}
#endif
void main() {
   ivec2 q = ivec2(floor(v_pix));
#ifdef VG_DEBUG_PATHS
   if (u_dbg.x == 1) { o_color = debug_bands(q); return; }
   if (u_dbg.x == 17) { /* NBG0 (layer 3) pixel of each 8x8 block's top-left, replicated over the block */
      uvec2 v = texelFetch(t_l3, lt(ivec2(q.x & ~7, q.y & ~7)), 0).rg;
      o_color = vec4(float(v.x & 0xFFu), float((v.x >> 8u) & 0xFFu), float((v.x >> 16u) & 0xFFu), 255.0) / 255.0;
      return;
   }
   if (u_dbg.x == 16) { /* RBG0 alpha byte (R), blend*64+simpl*32+RBG0 prio (G), NBG1 prio*32 + its alpha>>2 (B) */
      ivec2 a1 = lt(ivec2(q.x, q.y));
      uvec2 r = texelFetch(t_l4, a1, 0).rg;
      uvec2 n = texelFetch(t_l2, a1, 0).rg;
      o_color = vec4(float(r.x >> 24u), float(uint(HDI(H_C_BLEND)) * 64u + uint(HDI(H_C_SIMPL)) * 32u + (r.y & 7u)),
                     float(((n.y & 7u) << 5u) | ((n.x >> 26u) & 31u)), 255.0) / 255.0;
      return;
   }
   if (u_dbg.x >= 10 && u_dbg.x <= 15) { /* one layer: its pixel, magenta where it has none */
      ivec2 at1 = lt(ivec2(q.x, q.y));
      uvec2 v = u_dbg.x == 10 ? texelFetch(t_l0, at1, 0).rg : u_dbg.x == 11 ? texelFetch(t_l1, at1, 0).rg : u_dbg.x == 12 ? texelFetch(t_l2, at1, 0).rg :
                u_dbg.x == 13 ? texelFetch(t_l3, at1, 0).rg : u_dbg.x == 14 ? texelFetch(t_l4, at1, 0).rg : texelFetch(t_l5, at1, 0).rg;
      o_color = (v.y & 0xFFu) == 0u ? vec4(1.0, 0.0, 1.0, 1.0) : vec4(float(v.x & 0xFFu), float((v.x >> 8u) & 0xFFu), float((v.x >> 16u) & 0xFFu), 255.0) / 255.0;
      return;
   }
#endif
   int first = HDI(H_C_ILLINE);
   int inc = HDI(H_C_ILINC);
   int dy = q.y;  /* display line */
   int row;
   if (HDI(H_C_BOB) != 0) { /* 80: output row y = this field's line y (display line first + 2y) */
      dy = first + 2 * q.y;
      row = HDI(H_C_LAYERY) + q.y;
   } else {
      if (q.y < first || ((q.y - first) & (inc - 1)) != 0) discard; /* inc is 1 or 2 */
      row = HDI(H_C_LAYERY) + ((q.y - first) >> (inc - 1));
   }
   int hf = HDI(H_C_HALF);
   uvec2 v0 = texelFetch(t_l0, lt(ivec2(q.x >> (hf & 1), row)), 0).rg;
   uvec2 v1 = texelFetch(t_l1, lt(ivec2(q.x >> ((hf >> 1) & 1), row)), 0).rg;
   uvec2 v2 = texelFetch(t_l2, lt(ivec2(q.x >> ((hf >> 2) & 1), row)), 0).rg;
   uvec2 v3 = texelFetch(t_l3, lt(ivec2(q.x >> ((hf >> 3) & 1), row)), 0).rg;
   uvec2 v4 = texelFetch(t_l4, lt(ivec2(q.x >> ((hf >> 4) & 1), row)), 0).rg;
   uvec2 v5 = texelFetch(t_l5, lt(ivec2(q.x >> ((hf >> 5) & 1), row)), 0).rg;
   uint lp[6];
   uint la[6];
   lp[0] = v0.x; la[0] = v0.y; lp[1] = v1.x; la[1] = v1.y; lp[2] = v2.x; la[2] = v2.y;
   lp[3] = v3.x; la[3] = v3.y; lp[4] = v4.x; la[4] = v4.y; lp[5] = v5.x; la[5] = v5.y;
   uint v = compose_pixel(dy, row, lp, la);
   o_color = vec4(float(v & 0xFFu), float((v >> 8u) & 0xFFu), float((v >> 16u) & 0xFFu), float(v >> 24u)) / 255.0;
}
"""

# Sprite window mask: one point per sprite pixel, placed at its mask index
# (1024-wide linear table); u_size = (unused, mask rows, sprite width, rows).
MASK_VS_HEAD = r"""
int g_lb;
#define LN(k) DESC_W(g_lb + (k))
"""
MASK_VS_MAIN = r"""
uniform vec4 u_size;
flat out uint v_on;
void main() {
   int w = int(u_size.z);
   int oy = udiv(gl_VertexID, w);
   int i = gl_VertexID - oy * w;
   g_lb = VG_LINE(5, oy);
   int at = sprite_mask_index(i);
   v_on = 1u;
   if (at < 0) gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
   else gl_Position = vec4((float(at & 1023) + 0.5) / 1024.0 * 2.0 - 1.0, 1.0 - (float(at >> 10) + 0.5) / u_size.y * 2.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
"""
MASK_PS = r"""#version 330
flat in uint v_on;
layout(location = 0) out uvec4 o_mask;
void main() { o_mask = uvec4(v_on, 0u, 0u, 0u); }
"""

# Start-up self-test (vdp2_gpu.cpp): one 8x1 RGBA32UI target, read back by
# the CPU. x=0 constant (render target byte order), x=1 table words 0-3
# (pixel shader fetch), x=2 words 4-7 (vertex shader fetch, flat varying),
# x=3 u_hdr[0] (uniform registers), x=4 two RG32UI texels written by the first
# pass (u_dbg.x = 1: integer render target round trip), x=5 words on rows 1-2.
SELFTEST_VS = r"""
uniform usampler2D t_desc4;
layout(location = 0) in vec4 a_pos;
uniform vec4 u_size;
flat out uvec4 v_t;
out vec2 v_pix;
void main() {
   v_t = VG_TF4(t_desc4, ivec2(1, 0));
   v_pix = vec2(a_pos.x * u_size.z, a_pos.y + a_pos.z);
   gl_Position = vec4(v_pix.x / u_size.x * 2.0 - 1.0, 1.0 - v_pix.y / u_size.y * 2.0, 0.0, 1.0);
}
"""
SELFTEST_PS = r"""
uniform usampler2D t_l0;
uniform ivec4 u_dbg;
flat in uvec4 v_t;
in vec2 v_pix;
layout(location = 0) out uvec4 o_px;
void main() {
   int x = int(floor(v_pix.x));
   if (u_dbg.x == 1) { o_px = x == 0 ? uvec4(0x89ABCDEFu, 0x12345678u, 0u, 0u) : uvec4(0xFEDCBA98u, 0x0F1E2D3Cu, 0u, 0u); return; }
   if (x == 0) o_px = uvec4(0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF01u);
   else if (x == 1) o_px = uvec4(DESC_W(0), DESC_W(1), DESC_W(2), DESC_W(3));
   else if (x == 2) o_px = v_t;
   else if (x == 3) o_px = u_hdr[0];
   else if (x == 4) o_px = uvec4(texelFetch(t_l0, ivec2(0, 0), 0).rg, texelFetch(t_l0, ivec2(1, 0), 0).rg);
   else if (x == 5) o_px = uvec4(DESC_W(1029), DESC_W(2050), DESC_W(1023), DESC_W(2047));
   else o_px = uvec4(uint(x), 0u, 0u, 0u);
}
"""

# 79: "plain" variants of the scroll and rotation passes: the header fields
# of effects the layer does not use are compile-time constants (window off,
# no colour-calculation window or special colour calculation, no line screen,
# no shadow, no colour offset, no mosaic, ...). The backend uses them when the
# header holds exactly these values (vdp2_gpu.cpp, plain_header). PC GPU
# (gl_check): scroll layers -11% to -17%. Keep this table and the backend's in
# the same order.
PLAIN_FIELDS = [('H_WCTL', 0), ('H_CCWCTL', 0), ('H_SPECIALCODE', 0), ('H_SCMODE', 0), ('H_SCFUNC', 0),
                ('H_LINESCREEN', 0), ('H_SHADOW_EN', 0), ('H_COLOROFFSET', 0), ('H_MOSX', 1), ('H_BADCYCLE', 0), ('H_VRSIZE', 0)]
# "nofx": the same without the two window fields (layers drawn through
# windows, as Cotton Boomerang's character select): -8% to -12% there.
NOFX_FIELDS = [f for f in PLAIN_FIELDS if f[0] not in ('H_WCTL', 'H_CCWCTL')]
def plain(ps, fields=PLAIN_FIELDS):
    expr = 'u_hdr[(k) >> 2][(k) & 3]'
    for k, v in fields: expr = f'((k) == {k} ? {v}u : {expr})'
    out = ps.replace('#define HD(k) u_hdr[(k) >> 2][(k) & 3]', '#define HD(k) ' + expr)
    assert out != ps
    return out

def strip_guard(text):
    return '\n'.join(l for l in text.splitlines() if not l.startswith(('#ifndef VDP2GPU_LAYOUT_H', '#define VDP2GPU_LAYOUT_H', '#endif')) or l.startswith('#endif /*')) + '\n'

lay = strip_guard(layout)
pairs = {}
# Two sets: plain (tables read in CPU order through the texture's endian swap)
# and _swap (the shader swaps the bytes of every table word).
for suffix, swap in (('', False), ('_swap', True)):
    pre = PRELUDE.replace('#version 330\n', '#version 330\n#define VG_BSWAP 1\n', 1) if swap else PRELUDE
    if a.debug_paths: pre = pre.replace('#version 330\n', '#version 330\n#define VG_DEBUG_PATHS 1\n', 1)
    for name, vecs in LINE_VECS.items():
        head, main = line_ps(vecs, CALLS[name])
        pairs[name + suffix] = (line_vs(vecs, swap), pre + lay + head + pixel + main)
        if name in ('layer', 'rot'):
            pairs[name + '_plain' + suffix] = (line_vs(vecs, swap), plain(pre + lay + head + pixel + main))
            pairs[name + '_nofx' + suffix] = (line_vs(vecs, swap), plain(pre + lay + head + pixel + main, NOFX_FIELDS))
    pairs['compose' + suffix] = (COMPOSE_VS, pre + lay + COMPOSE_PS_HEAD + pixel + COMPOSE_PS_MAIN)
    pairs['mask' + suffix] = (pre + lay + MASK_VS_HEAD + pixel + MASK_VS_MAIN, MASK_PS)
    pairs['selftest' + suffix] = (pre + SELFTEST_VS, pre + SELFTEST_PS)
pairs['diff'] = (QUAD_VS, DIFF_PS)
pairs['deint'] = (QUAD_VS, DEINT_PS)
header = ['/* Generated by tools/build_vdp2_shaders.py from src/core/vdp2gpu; do not edit. */', '#pragma once', '#include <stdint.h>']
for name, (vs, ps) in pairs.items():
    v = work / f'{name}.vert'; f = work / f'{name}.frag'; g = work / f'{name}.gsh'
    v.write_text(vs); f.write_text(ps)
    cmd = [str(a.compiler), '-vs', str(v), '-ps', str(f), '-o', str(g), '--uniform-mode', 'register', '-v']
    r = subprocess.run(cmd, capture_output=True, text=True, env=dict(os.environ, CAFEGLSL_NO_EXPORT_BURST='1'))
    if a.disasm: (work / f'{name}.asm').write_text(r.stdout + r.stderr)
    if r.returncode or not g.exists():
        sys.stderr.write(f'{name}: glslcompiler failed\n' + r.stdout[-6000:] + r.stderr[-6000:])
        sys.exit(1)
    # Instructions valid on the R700 but not translated by Cemu 2.6 (the GX2
    # bench): MULHI (missing from its transcendental list), RECIP_UINT,
    # PRED_SET*_UINT, indexed register writes and vertex parameter export
    # bursts (CAFEGLSL_NO_EXPORT_BURST, local patch of the SDK's CafeGLSL). Keeping them out keeps the
    # shaders verifiable off the console.
    bad = [l.strip() for l in r.stdout.splitlines()
           if re.search(r'\b(MULHI_U?INT|RECIP_UINT|PRED_SET[A-Z]+_UINT)\b', l) or re.search(r'[xyzwt]:M?\s+\S+\s+R\[\d+\+AR\]', l)
           or re.search(r'EXPORT(_DONE)?\s+PARAM\s+\d+-\d+', l)]
    if bad:
        sys.stderr.write(f'{name}: instructions the Cemu bench cannot translate:\n  ' + '\n  '.join(bad[:10]) + '\n')
        sys.exit(1)
    data = g.read_bytes()
    header.append(f'alignas(256) static const uint8_t vg_{name}_gsh[{len(data)}] = {{')
    header += ['  ' + ','.join(str(b) for b in data[i:i + 32]) + ',' for i in range(0, len(data), 32)]
    header.append('};')
    print(f'{name}: {len(data)} bytes')
a.out.write_text('\n'.join(header) + '\n')
