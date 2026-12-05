/* SPDX-License-Identifier: GPL-2.0-or-later
 * VDP2 on the GPU: host reference backend. Runs vdp2gpu_pixel.inc - the same
 * source the Wii U shaders are built from - over every pixel of each packet,
 * in the order of the GPU passes (sprite window mask, six layers, compositor),
 * and compares the result with the CPU renderer's image of the same frame
 * (and, with MGX_VG_LAYERS=1, with Titan's layer planes). On the host, and
 * embedded in the Wii U build (VG_MODEL_EMBED): there mgx_vg_model_image()
 * gives the image the GPU must produce for a packet (image checks of
 * vdp2_gpu.cpp, owner thread) and, in the VG_CHECK bench build only, the
 * core thread compares it with the CPU renderer. */
#include "core/integration/saturn_core.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vdp2gpu_layout.h"
#include "vdp2gpu.h"
#ifdef VG_MODEL_EMBED
/* Embedded in the Wii U VG_CHECK build: entry points renamed, log through
 * the app's diagnostic log. */
#include <whb/log.h>
#define mgx_vg_packet_begin mgx_vg_model_begin
#define mgx_vg_packet_submit mgx_vg_model_submit
#define VG_LOG(...) WHBLogPrintf(__VA_ARGS__)
#else
#define VG_LOG(...) fprintf(stderr, __VA_ARGS__)
#endif

#define U32 uint32_t
#define S32 int32_t
#define BOOL bool
#define TOU(x) ((uint32_t)(x))
#define TOI(x) ((int32_t)(x))
#define FN static inline
#define STRUCT(n) typedef struct n n; struct n
#ifndef VG_MODEL_EMULATED_S64
#define VG_HAVE_S64 1
#endif
static const uint32_t *m_vram, *m_cram, *m_desc, *m_fb;
static uint8_t m_mask[VG_MASK_BYTES];
#define VRAM_W(i) m_vram[(i) & (VG_VRAM_WORDS - 1)]
#define CRAM_W(i) m_cram[(i) & (VG_CRAM_WORDS - 1)]
#define DESC_W(i) m_desc[(i)]
#define FB_W(i) m_fb[(i)]
#define MASK_B(i) ((uint32_t)m_mask[(i)])
static int vg_hb, vg_lb; /* header and line row being drawn */
#define HD(k) m_desc[vg_hb + (k)]
#define LN(k) m_desc[vg_lb + (k)]
#include "vdp2gpu_pixel.inc"

static MgxVgPacket packets[2];
static unsigned next_packet;
static uint32_t lpix[6][704 * 256], lattr[6][704 * 256];
static uint32_t out[704 * 512];
static unsigned long long frames, exact, differing, layer_frames, layer_diffs;
static unsigned reported;
#ifndef VG_MODEL_EMBED
static int dump_packet;
static unsigned long long dump_frame;
#endif

unsigned long long mgx_vg_model_kept; /* 76: layers kept (not redrawn) */
static void report(void)
{
   VG_LOG("VG MODEL frames=%llu exact=%llu differing=%llu layer_checked=%llu layer_differing=%llu layers_kept=%llu\n",
           frames, exact, differing, layer_frames, layer_diffs, mgx_vg_model_kept);
}

#ifndef VG_MODEL_EMBED
void mgx_vg_cpu_flush(const void *address, unsigned bytes) { (void)address; (void)bytes; }
#endif
MgxVgPacket *mgx_vg_packet_begin(void)
{
   MgxVgPacket *p = &packets[next_packet++ & 1];
   if (!p->desc) {
      p->desc = calloc(VG_DESC_WORDS, 4);
      p->vram = calloc(VG_VRAM_WORDS, 4);
      p->cram = calloc(VG_CRAM_WORDS, 4);
      p->fb = calloc(VG_FB_WORDS, 4);
      if (!p->desc || !p->vram || !p->cram || !p->fb) abort();
   }
   p->described = 0;
   return p;
}

/* 76: the image each model layer buffer holds (MgxVgPacket::layer_base), as
 * the GX2 backend keeps them; MGX_VG_NOKEEP=1 redraws every layer. */
static unsigned model_base[6];
static void draw_layers(const MgxVgPacket *pk)
{
   int L, oy, x;
   static int nokeep = -1;
#ifdef VG_MODEL_EMBED
   nokeep = 0;
#else
   if (nokeep < 0) nokeep = getenv("MGX_VG_NOKEEP") != NULL;
#endif
   vg_hb = VG_HDR(5);
   if (HDI(H_SP_SWE) != 0) {
      memset(m_mask, 0, sizeof(m_mask));
      if (HDI(H_KIND) == VG_KIND_SPRITE)
         for (oy = 0; oy < HDI(H_ROWS); ++oy) {
            vg_lb = VG_LINE(5, oy);
            for (x = 0; x < HDI(H_WIDTH); ++x) {
               const int at = sprite_mask_index(x);
               if (at >= 0) m_mask[at] = 1;
            }
         }
   }
   for (L = 0; L < 6; ++L) {
      int kind;
      vg_hb = VG_HDR(L);
      kind = HDI(H_KIND);
      if (pk->described == 1 && !nokeep && kind != VG_KIND_SPRITE && pk->layer_base[L] && pk->layer_base[L] == model_base[L]) {
         ++mgx_vg_model_kept;
         continue;
      }
      model_base[L] = pk->described == 1 && kind != VG_KIND_NONE && kind != VG_KIND_SPRITE ? pk->layer_base[L] : 0;
      memset(lpix[L], 0, sizeof(lpix[L]));
      memset(lattr[L], 0, sizeof(lattr[L]));
      if (kind == VG_KIND_NONE) continue;
      {
         const int rows = HDI(H_ROWS), width = HDI(H_WIDTH);
         for (oy = 0; oy < rows && oy < 256; ++oy)
            for (vg_lb = VG_LINE(L, oy), x = 0; x < width; ++x) {
               Pix p = kind == VG_KIND_SCROLL ? scroll_pixel(x) :
                       kind == VG_KIND_ROT ? rot_pixel(x) : sprite_pixel(x);
               if (p.ok) {
                  lpix[L][oy * width + x] = p.pixel;
                  lattr[L][oy * width + x] = p.attr;
               }
            }
      }
   }
}

/* Titan's planes hold host-order values: on a big-endian host the pixel is
 * the byte swap of the little-endian value used here, and the four attribute
 * bytes read as a word are swapped too. */
static uint32_t host_le(uint32_t v)
{
#if defined(__BIG_ENDIAN__) || defined(WORDS_BIGENDIAN)
   return (v >> 24) | ((v >> 8) & 0xFF00) | ((v & 0xFF00) << 8) | (v << 24);
#else
   return v;
#endif
}
extern const void *TitanVgLayer(int layer);
static void compare_layers(int width, int rows)
{
   int L, n, bad = 0;
   ++layer_frames;
   for (L = 0; L < 6; ++L) {
      const uint32_t *t = TitanVgLayer(L);
      for (n = 0; n < width * rows; ++n)
         if (host_le(t[n * 2]) != lpix[L][n] || host_le(t[n * 2 + 1]) != lattr[L][n]) {
            if (reported < 40) {
               ++reported;
               VG_LOG("VG LAYER frame=%llu layer=%d x=%d y=%d model=%08x/%08x cpu=%08x/%08x\n", frames, L,
                       n % width, n / width, (unsigned)lpix[L][n], (unsigned)lattr[L][n], (unsigned)host_le(t[n * 2]), (unsigned)host_le(t[n * 2 + 1]));
            }
            bad = 1;
            break;
         }
   }
   layer_diffs += bad;
}

#ifdef VG_MODEL_EMBED
static int mgx_vg_model_samples_frame;
/* Fixed sample points (x, layer row) of each layer and of the image, logged
 * for one image to compare with the GPU's layer views. */
static void log_samples(int width, int inc)
{
   static const int pts[6][2] = {{60, 20}, {200, 60}, {320, 100}, {480, 150}, {600, 200}, {100, 210}};
   int L, k;
   for (L = 0; L < 6; ++L) {
      char line[400];
      int n = 0;
      vg_hb = VG_HDR(L);
      n += snprintf(line + n, sizeof(line) - n, "VG SAMPLE layer=%d kind=%d", L, (int)HDI(H_KIND));
      for (k = 0; k < 6; ++k)
         n += snprintf(line + n, sizeof(line) - n, " %08x/%02x", (unsigned)lpix[L][pts[k][1] * width + pts[k][0]], (unsigned)(lattr[L][pts[k][1] * width + pts[k][0]] & 0xFF));
      VG_LOG("%s", line);
   }
   {  /* NBG0 line 100: header/line words and the trace of pixel 20 */
      int k, st;
      char line[600];
      int n;
      vg_hb = VG_HDR(3);
      vg_lb = VG_LINE(3, 100);
      n = snprintf(line, sizeof(line), "VG L3 f=%d wctl=%x x=%d xmask=%x mosx=%d hires=%d lsx=%d zoom=%d clip:", mgx_vg_model_samples_frame, (unsigned)HDI(H_WCTL), (int)HDI(H_X),
                   (unsigned)HDI(H_XMASK), (int)HDI(H_MOSX), (int)HDI(H_HIRES), (int)LNI(L_LSX), (int)LNI(L_ZOOMK));
      for (k = 0; k < 8; ++k) n += snprintf(line + n, sizeof(line) - n, " %d", (int)LNI(L_CLIP + k));
      n += snprintf(line + n, sizeof(line) - n, " trace20:");
      for (st = 0; st < 8; ++st) n += snprintf(line + n, sizeof(line) - n, " %06x", (unsigned)(scroll_trace(20, st) & 0xFFFFFFu));
      VG_LOG("%s", line);
   }
   {  /* NBG0 at every 8x8 block top-left (rows of 8 blocks per log line) */
      int bx, by;
      vg_hb = VG_HDR(3);
      for (by = 0; by < 224; by += 8) {
         char line[1200];
         int n = snprintf(line, sizeof(line), "VG BLOCK f=%d y=%d", mgx_vg_model_samples_frame, by);
         for (bx = 0; bx < width && bx < 640; bx += 8) n += snprintf(line + n, sizeof(line) - n, " %06x", (unsigned)(lpix[3][by * width + bx] & 0xFFFFFF));
         VG_LOG("%s", line);
      }
   }
   (void)inc;
}
int mgx_vg_model_samples;
#endif
#ifdef VG_MODEL_EMBED
/* The image of the layers last drawn, rows first, first+inc, ... (the
   interlaced field) into out[]; returns the compositor header's validity. */
static int compose_image(int *width, int *height, int *first, int *inc)
{
   int y, x, layer_y;
   vg_hb = VG_HDR(VG_COMPOSE);
   if (HDI(H_C_VALID) == 0) return 0;
   *width = HDI(H_VDP2W);
   *height = HDI(H_VDP2H);
   *first = HDI(H_C_ILLINE);
   *inc = HDI(H_C_ILINC);
   for (y = *first, layer_y = HDI(H_C_LAYERY); y < *height; y += *inc, ++layer_y)
      for (x = 0; x < *width; ++x) {
         U32 lp[6], la[6];
         int l;
         for (l = 0; l < 6; ++l) {
            lp[l] = lpix[l][layer_y * *width + x];
            la[l] = lattr[l][layer_y * *width + x];
         }
         out[y * *width + x] = compose_pixel(y, layer_y, lp, la);
      }
   return 1;
}
int mgx_vg_model_image(const MgxVgPacket *pk, const uint32_t **image, int *width, int *height, int *first, int *inc)
{
   m_vram = pk->vram; m_cram = pk->cram; m_desc = pk->desc; m_fb = pk->fb;
   if (pk->described == 1) draw_layers(pk);
   *image = out;
   return compose_image(width, height, first, inc);
}
#endif
void mgx_vg_packet_submit(MgxVgPacket *pk, const void *cpu_image)
{
   const int hb = VG_HDR(VG_COMPOSE);
   static int layers_env = -1;
   int width, height, y, x, layer_y, inc, diff = 0;
   m_vram = pk->vram; m_cram = pk->cram; m_desc = pk->desc; m_fb = pk->fb;
#ifndef VG_MODEL_EMBED
   {  /* MGX_VG_PACKET=frame[,frame...]: raw packet (u32 host order) and the
         mask before this image, then the model's layers and image, as files
         vgp-<frame>-*.bin (GLSL check on a host GPU, tests/vdp2gpu/gl_check.py) */
      const char *want = getenv("MGX_VG_PACKET");
      char key[32], list[256];
      /* 78: "s" first = Saturn frame numbers (mercury_saturn_frames) instead of model images */
      const int saturn = want && want[0] == 's';
      const unsigned long long number = saturn ? (unsigned long long)mercury_saturn_frames() : frames + 1;
      if (want) {
         char *c;
         snprintf(list, sizeof(list), ",%s,", want + saturn);
         for (c = list; *c; ++c) if (*c == ':') *c = ','; /* ':' also separates (runner case lists use ',') */
         snprintf(key, sizeof(key), ",%llu,", number);
      }
      dump_packet = want && pk->described == 1 && strstr(list, key);
      dump_frame = number;
      if (dump_packet) {
         char path[128];
         FILE *f;
#define VG_DUMP(name, ptr, bytes) do { snprintf(path, sizeof(path), "vgp-%llu-%s.bin", dump_frame, name); \
            if ((f = fopen(path, "wb")) != NULL) { fwrite(ptr, 1, bytes, f); fclose(f); } } while (0)
         VG_DUMP("desc", pk->desc, VG_DESC_WORDS * 4);
         VG_DUMP("vram", pk->vram, VG_VRAM_WORDS * 4);
         VG_DUMP("cram", pk->cram, VG_CRAM_WORDS * 4);
         VG_DUMP("fb", pk->fb, VG_FB_WORDS * 4);
         VG_DUMP("mask0", m_mask, sizeof(m_mask));
      }
   }
#endif
   #ifdef VG_MODEL_EMBED
   layers_env = 1;
#else
   if (layers_env < 0) layers_env = getenv("MGX_VG_LAYERS") != NULL;
#endif
   if (pk->described) draw_layers(pk);
   ++frames;
   vg_hb = hb;
   if (HDI(H_C_VALID) == 0) return;
   width = HDI(H_VDP2W);
   height = HDI(H_VDP2H);
   inc = HDI(H_C_ILINC);
   if (layers_env && pk->described) compare_layers(width, inc == 2 ? height / 2 : height);
#ifdef VG_MODEL_EMBED
   if (mgx_vg_model_samples) { mgx_vg_model_samples_frame = mgx_vg_model_samples; mgx_vg_model_samples = 0; log_samples(width, inc); }
#endif
   for (y = HDI(H_C_ILLINE), layer_y = HDI(H_C_LAYERY); y < height; y += inc, ++layer_y)
      for (x = 0; x < width; ++x) {
         U32 lp[6], la[6];
         int l;
         for (l = 0; l < 6; ++l) {
            lp[l] = lpix[l][layer_y * width + x];
            la[l] = lattr[l][layer_y * width + x];
         }
         out[y * width + x] = compose_pixel(y, layer_y, lp, la);
         /* byte comparison (R,G,B,A in memory on every host) */
         if (cpu_image && out[y * width + x] != host_le(((const uint32_t *)cpu_image)[y * width + x])) {
            if (!diff && reported < 40) {
               ++reported;
               VG_LOG("VG MODEL frame=%llu first x=%d y=%d model=%08x cpu=%08x\n", frames, x, y,
                       (unsigned)out[y * width + x], (unsigned)host_le(((const uint32_t *)cpu_image)[y * width + x]));
            }
            ++diff;
         }
      }
   if (cpu_image) {
      if (diff) ++differing; else ++exact;
   }
#ifndef VG_MODEL_EMBED
   {  /* 97: MGX_VG_HASH=1: one line per model image (Saturn frame, FNV-1a of
         the drawn rows) on stderr; MGX_VG_PPM=from:to:step also writes them
         as <MGX_VG_PPM_PREFIX or vgimg>-<frame>.ppm. For runs where no CPU image exists (VDP2_GPU
         replays: the model image is the picture). */
      static int on = -1;
      static unsigned r0, r1, rs;
      if (on < 0) {
         const char *r = getenv("MGX_VG_PPM");
         on = getenv("MGX_VG_HASH") != NULL;
         if (!(r && sscanf(r, "%u:%u:%u", &r0, &r1, &rs) == 3 && rs)) rs = 0;
      }
      if (on) {
         const unsigned long long sf = (unsigned long long)mercury_saturn_frames();
         uint32_t h = 2166136261u;
         for (y = HDI(H_C_ILLINE); y < height; y += inc)
            for (x = 0; x < width; ++x) { h ^= out[y * width + x]; h *= 16777619u; }
         VG_LOG("VGHASH frame=%llu w=%d h=%d hash=%08x\n", sf, width, height, (unsigned)h);
         if (rs && sf >= r0 && sf <= r1 && (sf - r0) % rs == 0) {
            char path[512];
            FILE *f;
            const char *prefix = getenv("MGX_VG_PPM_PREFIX");
            snprintf(path, sizeof(path), "%s-%llu.ppm", prefix ? prefix : "vgimg", sf);
            if ((f = fopen(path, "wb")) != NULL) {
               fprintf(f, "P6\n%d %d\n255\n", width, height);
               for (y = 0; y < height; ++y)
                  for (x = 0; x < width; ++x) {
                     const uint32_t v = out[y * width + x]; /* R in the low byte (host_le) */
                     const unsigned char px[3] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16)};
                     fwrite(px, 1, 3, f);
                  }
               fclose(f);
            }
         }
      }
   }
#endif
#ifndef VG_MODEL_EMBED
   if (dump_packet) {
      char path[128];
      FILE *f;
      VG_DUMP("mask", m_mask, sizeof(m_mask));
      VG_DUMP("lpix", lpix, sizeof(lpix));
      VG_DUMP("lattr", lattr, sizeof(lattr));
      VG_DUMP("out", out, sizeof(out));
      dump_packet = 0;
   }
#endif
#ifndef VG_MODEL_EMBED
   {  /* MGX_VG_DUMP=frame[,frame...] (packet count): each layer as PPM (magenta: no pixel), headers on stdout */
      const char *dump = getenv("MGX_VG_DUMP");
      char key[32], list[256];
      if (dump) {
         char *c;
         snprintf(list, sizeof(list), ",%s,", dump);
         for (c = list; *c; ++c) if (*c == ':') *c = ','; /* ':' too (runner case lists use ',') */
         snprintf(key, sizeof(key), ",%llu,", frames);
      }
      if (dump && strstr(list, key)) {
         int L;
         for (L = 0; L < 6; ++L) {
            char path[256];
            FILE *f;
            const int rows = inc == 2 ? height / 2 : height;
            vg_hb = VG_HDR(L);
            fprintf(stderr, "VG DUMP frame=%llu layer=%d kind=%d rows=%d w=%d bitmap=%d cn=%d pds=%d pwh=%d prio=%d cram=%d\n", frames, L,
                    HDI(H_KIND), HDI(H_ROWS), HDI(H_WIDTH), HDI(H_ISBITMAP), HDI(H_COLORNUMBER), HDI(H_PDS), HDI(H_PATTERNWH), HDI(H_PRIORITY), HDI(H_CRAMMODE));
            vg_lb = VG_LINE(L, 100);
            fprintf(stderr, "VG DUMP fields L%d ppw=%d pph=%d pagewh=%d planew=%d mapwh=%d pdsbits=%d supp=%d pwh=%d tbl0=%d tbl1=%d\n", L,
                    HDI(H_PPW_BITS), HDI(H_PPH_BITS), HDI(H_PAGEWH_BITS), HDI(H_PLANEW_BITS), HDI(H_MAPWH), HDI(H_PDS_BITS), HDI(H_SUPP),
                    HDI(H_PATTERNWH), LNI(L_PLANETBL), LNI(L_PLANETBL + 1));
            if (L == 0) { int r, c; for (r = 14; r < 224; r += 28) { fprintf(stderr, "VG VRAM row%d:", r); for (c = 40; c < 320; c += 111) fprintf(stderr, " %08x", (unsigned)m_vram[c + 1024 * (r & 127)]); fprintf(stderr, "\n"); } }
            if (HDI(H_KIND) == VG_KIND_SCROLL) { int st; fprintf(stderr, "VG TRACE L%d x=151 (stage k at row 28k+14):", L);
               for (st = 0; st < 8; ++st) { vg_lb = VG_LINE(L, 28 * st + 14); fprintf(stderr, " %u", (unsigned)(scroll_trace(151, st) & 0xFFFFFFu)); }
               fprintf(stderr, "\n"); vg_lb = VG_LINE(L, 100); }
            { int k; fprintf(stderr, "VG DUMP line L%d row100:", L); for (k = 0; k < 36; ++k) fprintf(stderr, " %u", (unsigned)LN(k)); fprintf(stderr, "\n"); }
            snprintf(path, sizeof(path), "vg-%llu-L%d.ppm", frames, L);
            if ((f = fopen(path, "wb")) != NULL) {
               fprintf(f, "P6\n%d %d\n255\n", width, rows);
               for (y = 0; y < rows; ++y)
                  for (x = 0; x < width; ++x) {
                     const uint32_t v = lpix[L][y * width + x], a = lattr[L][y * width + x];
                     unsigned char px[3] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16)};
                     if ((a & 0xFF) == 0) { px[0] = 255; px[1] = 0; px[2] = 255; }
                     fwrite(px, 1, 3, f);
                  }
               fclose(f);
            }
         }
         vg_hb = hb;
      }
   }
#endif
   if (frames % 300 == 0) report();
}
