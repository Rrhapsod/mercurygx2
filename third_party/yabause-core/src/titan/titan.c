#ifdef MERCURYGX2_GPU_COMPOSITOR
#include "core/integration/gpu_compositor.h"
extern void MercuryRestoreDeferred(unsigned);
#endif
/*  Copyright 2012 Guillaume Duhamel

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

#include "titan.h"
#include "core/integration/video_cost.h"
#ifdef MERCURYGX2_PARALLEL_VIDEO
#include "core/integration/video_workers.h"
#endif
#include "../vidshared.h"
#include "../vidsoft.h"
#include "../threads.h"

#include <stdlib.h>

/* private */
typedef u32 (*TitanBlendFunc)(u32 top, u32 bottom);
typedef int FASTCALL (*TitanTransFunc)(u32 pixel);
void TitanRenderLines(pixel_t * dispbuffer, int start_line, int end_line);
extern int vdp2_interlace;

int vidsoft_num_priority_threads = 0;

struct PixelData
{
   u32 pixel;
   u8 priority;
   u8 linescreen;
   u8 shadow_type;
   u8 shadow_enabled;
};

#ifdef MERCURYGX2_GPU_COMPOSITOR
#include <stddef.h>
typedef char MercuryPixelLayoutCheck[(sizeof(struct PixelData)==8 && offsetof(struct PixelData,priority)==4)?1:-1];
#endif

static struct TitanContext {
   int inited;
   struct PixelData * vdp2framebuffer[6];
   u32 * linescreen[4];
   int vdp2width;
   int vdp2height;
   TitanBlendFunc blend;
   TitanTransFunc trans;
   struct PixelData * backscreen;
   int layer_priority[6];
} tt_context = {
   0,
   { NULL, NULL, NULL, NULL, NULL, NULL },
   { NULL, NULL, NULL, NULL },
   320,
   224,
   NULL,NULL,NULL
};

#ifdef MERCURYGX2_GRAPHICS36
#include "core/integration/titan_rows.inc"
#endif
#ifdef MERCURYGX2_VIDEO_PIPE
#ifndef MERCURYGX2_GRAPHICS36
#error VIDEO_PIPE erases composed rows with the GRAPHICS36 row marks
#endif
/* Pipelined composition. Image N is composed by the two VDP2 workers at the
 * start of frame N+1, before they draw N+1's rows; each half erases the rows
 * it composed. The registers and per-line registers are captured at
 * VBLANK-IN, where the serial resolver reads them, and between capture and
 * the join of those jobs the two names below resolve to the capture in this
 * file (the owner runs no Titan code in that interval). Images alternate
 * between two buffers: the one being composed is never the one presented. */
#include "core/integration/video_workers.h"
extern pixel_t *dispbuffer;
static Vdp2 mercury_compose_regs,mercury_compose_lines[270];
static int mercury_compose_snap_on;
static struct {int pending,dispatched,simplified,width,height;u16 tvmd;pixel_t *target;} mercury_compose;
static pixel_t *mercury_compose_extra;
static int mercury_compose_next=1,mercury_compose_done=-1,mercury_compose_done_w,mercury_compose_done_h;
int mercury_compose_enabled; /* set by vidsoft per image at VBLANK-OUT */
static pixel_t *MercuryComposeBuffer(int i) {return i?mercury_compose_extra:dispbuffer;}
static void MercuryComposeCapture(void) {
   memcpy(&mercury_compose_regs,Vdp2Regs,sizeof(Vdp2));
   memcpy(mercury_compose_lines,Vdp2Lines,sizeof(Vdp2)*270);
}
#define Vdp2Regs (mercury_compose_snap_on ? &mercury_compose_regs : Vdp2Regs)
#define Vdp2Lines (mercury_compose_snap_on ? mercury_compose_lines : Vdp2Lines)
#endif
struct
{
   volatile int need_draw[5];
   volatile int draw_finished[5];
   struct
   {
      volatile int start;
      volatile int end;
   }lines[5];

   pixel_t * dispbuffer;
   int use_simplified;
}priority_thread_context;

#if defined WORDS_BIGENDIAN
#ifdef USE_RGB_555
static INLINE u32 TitanFixAlpha(u32 pixel) { return (((pixel >> 27) & 0x1F) | ((pixel >> 14) & 0x7C0) | (pixel >> 1) & 0xF8); }
#elif USE_RGB_565
static INLINE u32 TitanFixAlpha(u32 pixel) { return (((pixel >> 27) & 0x1F) | ((pixel >> 13) & 0x7E0) | (pixel & 0xF8)); }
#else
static INLINE u32 TitanFixAlpha(u32 pixel) { return ((((pixel & 0x3F) << 2) + 0x03) | (pixel & 0xFFFFFF00)); }
#endif

static INLINE u8 TitanGetAlpha(u32 pixel) { return pixel & 0x3F; }
static INLINE u8 TitanGetRed(u32 pixel) { return (pixel >> 8) & 0xFF; }
static INLINE u8 TitanGetGreen(u32 pixel) { return (pixel >> 16) & 0xFF; }
static INLINE u8 TitanGetBlue(u32 pixel) { return (pixel >> 24) & 0xFF; }
static INLINE u32 TitanCreatePixel(u8 alpha, u8 red, u8 green, u8 blue) { return alpha | (red << 8) | (green << 16) | (blue << 24); }
#else
#ifdef USE_RGB_555
static INLINE u32 TitanFixAlpha(u32 pixel) { return (((pixel << 7) & 0x7C00) | ((pixel >> 6) & 0x3C0) | ((pixel >> 19) & 0x1F)); }
#elif USE_RGB_565
static INLINE u32 TitanFixAlpha(u32 pixel) { return (((pixel << 8) & 0xF800) | ((pixel >> 5) & 0x7C0) | ((pixel >> 19) & 0x1F)); }
#else
static INLINE u32 TitanFixAlpha(u32 pixel) { return ((((pixel & 0x3F000000) << 2) + 0x03000000) | (pixel & 0x00FFFFFF)); }
#endif

static INLINE u8 TitanGetAlpha(u32 pixel) { return (pixel >> 24) & 0x3F; }
static INLINE u8 TitanGetRed(u32 pixel) { return (pixel >> 16) & 0xFF; }
static INLINE u8 TitanGetGreen(u32 pixel) { return (pixel >> 8) & 0xFF; }
static INLINE u8 TitanGetBlue(u32 pixel) { return pixel & 0xFF; }
static INLINE u32 TitanCreatePixel(u8 alpha, u8 red, u8 green, u8 blue) { return (alpha << 24) | (red << 16) | (green << 8) | blue; }
#endif


void set_layer_y(const int start_line, int * layer_y)
{
   if (vdp2_interlace)
      *layer_y = start_line / 2;
   else
      *layer_y = start_line;
}

void TitanRenderLinesSimplified(pixel_t * dispbuffer, int start_line, int end_line)
{
   int x, y, i, layer, j, layer_y;
   int line_increment, interlace_line;
   int sorted_layers[8] = { 0 };
   int num_layers = 0;

   if (!tt_context.inited || (!tt_context.trans))
   {
      return;
   }

   Vdp2GetInterlaceInfo(&interlace_line, &line_increment);

   //pre-sort the layers so it doesn't have to be done per-pixel
   for (i = 7; i >= 0; i--)
   {
      for (layer = TITAN_RBG0; layer >= 0; layer--)
      {
         if (tt_context.layer_priority[layer] > 0 && tt_context.layer_priority[layer] == i)
            sorted_layers[num_layers++] = layer;
      }
   }

   //last layer is always the back screen
   sorted_layers[num_layers++] = TITAN_BACK;

   set_layer_y(start_line, &layer_y);

   for (y = start_line + interlace_line; y < end_line; y += line_increment)
   {
      for (x = 0; x < tt_context.vdp2width; x++)
      {
         int layer_pos = (layer_y * tt_context.vdp2width) + x;
         i = (y * tt_context.vdp2width) + x;

         dispbuffer[i] = 0;

         for (j = 0; j < num_layers; j++)
         {
            struct PixelData sprite = tt_context.vdp2framebuffer[TITAN_SPRITE][layer_pos];

            int bg_layer = sorted_layers[j];

            //if the top layer is the back screen
            if (bg_layer == TITAN_BACK)
            {
               //use a sprite pixel if it is not transparent
               if (sprite.pixel)
               {
                  dispbuffer[i] = TitanFixAlpha(sprite.pixel);
                  break;
               }
               else
               {
                  //otherwise use the back screen pixel
                  dispbuffer[i] = TitanFixAlpha(tt_context.backscreen[y].pixel);
                  break;
               }
            }
            //if the top layer is a sprite pixel
            else if (sprite.priority >= tt_context.layer_priority[bg_layer])
            {
               //use the sprite pixel if it is not transparent
               if (sprite.pixel)
               {
                  dispbuffer[i] = TitanFixAlpha(sprite.pixel);
                  break;
               }
            }
            else
            {
               //use the bg layer if it is not covered with a sprite pixel and not transparent
               if (tt_context.vdp2framebuffer[bg_layer][layer_pos].pixel)
               {
                  dispbuffer[i] = TitanFixAlpha(tt_context.vdp2framebuffer[bg_layer][layer_pos].pixel);
                  break;
               }
            }
         }
      }
      layer_y++;
   }
}

void TitanRenderSimplifiedCheck(pixel_t * buf, int start, int end, int can_use_simplified_rendering)
{
   if (can_use_simplified_rendering)
      TitanRenderLinesSimplified(buf, start, end);
   else
      TitanRenderLines(buf, start, end);
}

#define DECLARE_PRIORITY_THREAD(FUNC_NAME, THREAD_NUMBER) \
void FUNC_NAME(void* data) \
{ \
   for (;;) \
   { \
      if (priority_thread_context.need_draw[THREAD_NUMBER]) \
      { \
         priority_thread_context.need_draw[THREAD_NUMBER] = 0; \
         TitanRenderSimplifiedCheck(priority_thread_context.dispbuffer, priority_thread_context.lines[THREAD_NUMBER].start, priority_thread_context.lines[THREAD_NUMBER].end, priority_thread_context.use_simplified); \
         priority_thread_context.draw_finished[THREAD_NUMBER] = 1; \
      } \
      YabThreadSleep(); \
   } \
}

DECLARE_PRIORITY_THREAD(VidsoftPriorityThread0, 0);
DECLARE_PRIORITY_THREAD(VidsoftPriorityThread1, 1);
DECLARE_PRIORITY_THREAD(VidsoftPriorityThread2, 2);
DECLARE_PRIORITY_THREAD(VidsoftPriorityThread3, 3);
DECLARE_PRIORITY_THREAD(VidsoftPriorityThread4, 4);

static u32 TitanBlendPixelsTop(u32 top, u32 bottom)
{
   u8 alpha, ralpha, tr, tg, tb, br, bg, bb;

   alpha = (TitanGetAlpha(top) << 2) + 3;
   ralpha = 0xFF - alpha;

   tr = (TitanGetRed(top) * alpha) / 0xFF;
   tg = (TitanGetGreen(top) * alpha) / 0xFF;
   tb = (TitanGetBlue(top) * alpha) / 0xFF;

   br = (TitanGetRed(bottom) * ralpha) / 0xFF;
   bg = (TitanGetGreen(bottom) * ralpha) / 0xFF;
   bb = (TitanGetBlue(bottom) * ralpha) / 0xFF;

   return TitanCreatePixel(0x3F, tr + br, tg + bg, tb + bb);
}

static INLINE int FASTCALL TitanTransBit(u32 pixel)
{
#if defined WORDS_BIGENDIAN
   /* MercuryGX2 76: the alpha byte (color calculation flag 0x80) is the low
      byte here; bit 31 is the top bit of blue (add/bottom modes then blended
      by blue >= 0x80: NiGHTS' sky stayed black under the cloud layer) */
   return pixel & 0x80;
#else
   return pixel & 0x80000000;
#endif
}

static u32 TitanBlendPixelsBottom(u32 top, u32 bottom)
{
   u8 alpha, ralpha, tr, tg, tb, br, bg, bb;

   if (!TitanTransBit(top)) return top; /* MercuryGX2 76: flag of either byte order */

   alpha = (TitanGetAlpha(bottom) << 2) + 3;
   ralpha = 0xFF - alpha;

   tr = (TitanGetRed(top) * alpha) / 0xFF;
   tg = (TitanGetGreen(top) * alpha) / 0xFF;
   tb = (TitanGetBlue(top) * alpha) / 0xFF;

   br = (TitanGetRed(bottom) * ralpha) / 0xFF;
   bg = (TitanGetGreen(bottom) * ralpha) / 0xFF;
   bb = (TitanGetBlue(bottom) * ralpha) / 0xFF;

   return TitanCreatePixel(TitanGetAlpha(top), tr + br, tg + bg, tb + bb);
}

static u32 TitanBlendPixelsAdd(u32 top, u32 bottom)
{
   u32 r, g, b;

   r = TitanGetRed(top) + TitanGetRed(bottom);
   if (r > 0xFF) r = 0xFF;

   g = TitanGetGreen(top) + TitanGetGreen(bottom);
   if (g > 0xFF) g = 0xFF;

   b = TitanGetBlue(top) + TitanGetBlue(bottom);
   if (b > 0xFF) b = 0xFF;

   return TitanCreatePixel(0x3F, r, g, b);
}

static INLINE int FASTCALL TitanTransAlpha(u32 pixel)
{
   return TitanGetAlpha(pixel) < 0x3F;
}


static u32 TitanDigPixel(int pos, int y)
{
   struct PixelData pixel_stack[2] = { 0 };

   int pixel_stack_pos = 0;

   int priority;

   //sort the pixels from highest to lowest priority
   for (priority = 7; priority > 0; priority--)
   {
      int which_layer;

      for (which_layer = TITAN_SPRITE; which_layer >= 0; which_layer--)
      {
         if (tt_context.vdp2framebuffer[which_layer][pos].priority == priority)
         {
            pixel_stack[pixel_stack_pos] = tt_context.vdp2framebuffer[which_layer][pos];
            pixel_stack_pos++;

            if (pixel_stack_pos == 2)
               goto finished;//backscreen is unnecessary in this case
         }
      }
   }

   pixel_stack[pixel_stack_pos] = tt_context.backscreen[pos];

finished:

   if (pixel_stack[0].linescreen)
   {
      pixel_stack[0].pixel = tt_context.blend(pixel_stack[0].pixel, tt_context.linescreen[pixel_stack[0].linescreen][y]);
   }

   if ((pixel_stack[0].shadow_type == TITAN_MSB_SHADOW) && ((pixel_stack[0].pixel & 0xFFFFFF) == 0))
   {
      //transparent sprite shadow
      if (pixel_stack[1].shadow_enabled)
      {
         pixel_stack[0].pixel = TitanBlendPixelsTop(0x20000000, pixel_stack[1].pixel);
      }
      else
      {
         pixel_stack[0].pixel = pixel_stack[1].pixel;
      }
   }
   else if (pixel_stack[0].shadow_type == TITAN_MSB_SHADOW && ((pixel_stack[0].pixel & 0xFFFFFF) != 0))
   {
      if (tt_context.trans(pixel_stack[0].pixel))
      {
         u32 bottom = pixel_stack[1].pixel;
         pixel_stack[0].pixel = tt_context.blend(pixel_stack[0].pixel, bottom);
      }

      //sprite self-shadowing, only if sprite window is not enabled
      if (!(Vdp2Regs->SPCTL & 0x10))
         pixel_stack[0].pixel = TitanBlendPixelsTop(0x20000000, pixel_stack[0].pixel);
   }
   else if (pixel_stack[0].shadow_type == TITAN_NORMAL_SHADOW)
   {
      if (pixel_stack[1].shadow_enabled)
      {
         pixel_stack[0].pixel = TitanBlendPixelsTop(0x20000000, pixel_stack[1].pixel);
      }
      else
      {
         pixel_stack[0].pixel = pixel_stack[1].pixel;
      }
   }
   else
   {
      if (tt_context.trans(pixel_stack[0].pixel))
      {
         u32 bottom = pixel_stack[1].pixel;
         pixel_stack[0].pixel = tt_context.blend(pixel_stack[0].pixel, bottom);
      }
   }

   return pixel_stack[0].pixel;
}

/* public */
int TitanInit()
{
#ifdef MERCURYGX2_GRAPHICS36
   mercury_titan_valid=0;mercury_titan_clear_bytes=mercury_titan_dense_bytes=0;
#endif
   int i;

   if (! tt_context.inited)
   {
      for(i = 0;i < 6;i++)
      {
         if ((tt_context.vdp2framebuffer[i] = (struct PixelData *)calloc(sizeof(struct PixelData), 704 * 256)) == NULL)
            return -1;
      }

      /* linescreen 0 is not initialized as it's not used... */
      for(i = 1;i < 4;i++)
      {
         if ((tt_context.linescreen[i] = (u32 *)calloc(sizeof(u32), 512)) == NULL)
            return -1;
      }

      if ((tt_context.backscreen = (struct PixelData  *)calloc(sizeof(struct PixelData), 704 * 512)) == NULL)
         return -1;

      for (i = 0; i < 5; i++)
      {
         priority_thread_context.draw_finished[i] = 1;
         priority_thread_context.need_draw[i] = 0;
      }

      YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_0, VidsoftPriorityThread0, NULL);
      YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_1, VidsoftPriorityThread1, NULL);
      YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_2, VidsoftPriorityThread2, NULL);
      YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_3, VidsoftPriorityThread3, NULL);
      YabThreadStart(YAB_THREAD_VIDSOFT_PRIORITY_4, VidsoftPriorityThread4, NULL);

      tt_context.inited = 1;
   }

   for(i = 0;i < 6;i++)
      memset(tt_context.vdp2framebuffer[i], 0, sizeof(u32) * 704 * 256);

   for(i = 1;i < 4;i++)
      memset(tt_context.linescreen[i], 0, sizeof(u32) * 512);

   return 0;
}

void TitanErase()
{
   int i = 0;

   int height = tt_context.vdp2height;

   if (vdp2_interlace)
      height /= 2;

   #ifdef MERCURYGX2_GRAPHICS36
   (void)i;MercuryTitanErase(height);
#else
   for (i = 0; i < 6; i++)
      memset(tt_context.vdp2framebuffer[i], 0, sizeof(struct PixelData) * tt_context.vdp2width * height);
#endif
}

int TitanDeInit()
{
   int i;

   for(i = 0;i < 6;i++) {
      free(tt_context.vdp2framebuffer[i]);
      tt_context.vdp2framebuffer[i] = NULL;
   }
   for(i = 1;i < 4;i++) {
      free(tt_context.linescreen[i]);
      tt_context.linescreen[i] = NULL;
   }
   free(tt_context.backscreen);
   tt_context.backscreen = NULL;
   /* A new core must have the same compositor state as the first process boot.
    * In particular trans/blend must remain unset until the new VDP configures
    * them; retaining the previous game changes the initial BIOS framebuffer. */
   memset(&tt_context, 0, sizeof(tt_context));
   tt_context.vdp2width = 320;
   tt_context.vdp2height = 224;
   return 0;
}

void TitanSetResolution(int width, int height)
{
#ifdef MERCURYGX2_GRAPHICS36
   if(width!=tt_context.vdp2width || height!=tt_context.vdp2height)mercury_titan_valid=0;
#endif
   tt_context.vdp2width = width;
   tt_context.vdp2height = height;
}

void TitanGetResolution(int * width, int * height)
{
   *width = tt_context.vdp2width;
   *height = tt_context.vdp2height;
}

void TitanSetBlendingMode(int blend_mode)
{
   if (blend_mode == TITAN_BLEND_BOTTOM)
   {
      tt_context.blend = TitanBlendPixelsBottom;
      tt_context.trans = TitanTransBit;
   }
   else if (blend_mode == TITAN_BLEND_ADD)
   {
      tt_context.blend = TitanBlendPixelsAdd;
      tt_context.trans = TitanTransBit;
   }
   else
   {
      tt_context.blend = TitanBlendPixelsTop;
      tt_context.trans = TitanTransAlpha;
   }
}

void TitanPutBackHLine(s32 y, u32 color)
{
   struct PixelData* buffer = &tt_context.backscreen[(y * tt_context.vdp2width)];
   int i;

   for (i = 0; i < tt_context.vdp2width; i++)
      buffer[i].pixel = color;
}

#ifdef MERCURYGX2_VG_ASYNC
/* Same line with the width of an earlier moment (deferred back screen). */
/* MercuryGX2 78 (VG_SPLIT): the first pixel of a back screen line only (the
   GPU compositor's C_BACK); the CPU renderer is not used for that image. */
void TitanPutBackFirst(s32 y, u32 color, int width)
{
   tt_context.backscreen[(y * width)].pixel = color;
}
/* 0.4.1: a line drawn with TitanPutBackFirst made whole (one color per line). */
void TitanExpandBackLine(s32 y, int width)
{
   struct PixelData* buffer = &tt_context.backscreen[(y * width)];
   const u32 color = buffer[0].pixel;
   int i;

   for (i = 1; i < width; i++)
      buffer[i].pixel = color;
}
void TitanPutBackHLineW(s32 y, u32 color, int width)
{
   struct PixelData* buffer = &tt_context.backscreen[(y * width)];
   int i;

   for (i = 0; i < width; i++)
      buffer[i].pixel = color;
}
#endif

void TitanPutLineHLine(int linescreen, s32 y, u32 color)
{
   if (linescreen == 0) return;

   {
      u32 * buffer = tt_context.linescreen[linescreen] + y;
      *buffer = color;
   }
}

void TitanPutPixel(int priority, s32 x, s32 y, u32 color, int linescreen, vdp2draw_struct* info)
{
   if (priority == 0) return;

   {
#ifdef MERCURYGX2_GRAPHICS36
      MercuryTitanMark(info->titan_which_layer,y);
#endif
      int pos = (y * tt_context.vdp2width) + x;
      tt_context.vdp2framebuffer[info->titan_which_layer][pos].pixel = color;
      tt_context.vdp2framebuffer[info->titan_which_layer][pos].priority = priority;
      tt_context.vdp2framebuffer[info->titan_which_layer][pos].linescreen = linescreen;
      tt_context.vdp2framebuffer[info->titan_which_layer][pos].shadow_enabled = info->titan_shadow_enabled;
      tt_context.vdp2framebuffer[info->titan_which_layer][pos].shadow_type = info->titan_shadow_type;
   }
}

#ifdef MERCURYGX2_TILE_CACHE
/* Same PixelData/transparent-hole contract as TitanPutPixel, one layer at a
 * time. Do not reinterpret RGBA as a portable packed integer or change alpha. */
int TitanPutLayerRGBA(const u8 *pixels,unsigned stride,unsigned width,unsigned height,const vdp2draw_struct *info)
{
   unsigned x,y;struct PixelData value={0};
   if(!tt_context.inited || !pixels || !info || info->titan_which_layer<0 ||
      info->titan_which_layer>=6 || width!=(unsigned)tt_context.vdp2width ||
      height!=(unsigned)tt_context.vdp2height || height>256 || stride<width*4 || vdp2_interlace)return 0;
   if(!info->priority)return 1;
   value.priority=info->priority;value.linescreen=info->linescreen;
   value.shadow_enabled=info->titan_shadow_enabled;value.shadow_type=info->titan_shadow_type;
   for(y=0;y<height;++y) {
      struct PixelData *dst=tt_context.vdp2framebuffer[info->titan_which_layer]+y*width;
      for(x=0;x<width;++x) {
         u32 color;memcpy(&color,pixels+(size_t)y*stride+x*4,4);
         if(color) {
#ifdef MERCURYGX2_GRAPHICS36
            MercuryTitanMark(info->titan_which_layer,y);
#endif
            value.pixel=color;dst[x]=value;}
      }
   }
   return 1;
}
#endif

void TitanPutHLine(int priority, s32 x, s32 y, s32 width, u32 color)
{
   if (priority == 0) return;

   {
      struct PixelData * buffer = &tt_context.vdp2framebuffer[priority][ (y * tt_context.vdp2width) + x];
      int i;

      for (i = 0; i < width; i++) {
#ifdef MERCURYGX2_GRAPHICS36
         MercuryTitanMark(priority,((y*tt_context.vdp2width)+x+i)/tt_context.vdp2width);
#endif
         buffer[i].pixel = color;
      }
   }
}

void TitanRenderLines(pixel_t * dispbuffer, int start_line, int end_line)
{
   int x, y, layer_y;
   u32 dot;
   int line_increment, interlace_line;

   if (!tt_context.inited || (!tt_context.trans))
   {
      return;
   }

   Vdp2GetInterlaceInfo(&interlace_line, &line_increment);

   set_layer_y(start_line, &layer_y);
   
   for (y = start_line + interlace_line; y < end_line; y += line_increment)
   {
      for (x = 0; x < tt_context.vdp2width; x++)
      {
         int i = (y * tt_context.vdp2width) + x;
         int layer_pos = (layer_y * tt_context.vdp2width) + x;

         dispbuffer[i] = 0;

         dot = TitanDigPixel(layer_pos, y);

         if (dot)
         {
            dispbuffer[i] = TitanFixAlpha(dot);
         }
      }

      layer_y++;
   }
}

//num + 1 needs to be an even number to avoid issues with interlace modes
void VIDSoftSetNumPriorityThreads(int num)
{
   vidsoft_num_priority_threads = num > 5 ? 5 : num;

   if (num == 2)
      vidsoft_num_priority_threads = 1;

   if (num == 4)
      vidsoft_num_priority_threads = 3;
}

void TitanStartPriorityThread(int which)
{
   priority_thread_context.need_draw[which] = 1;
   priority_thread_context.draw_finished[which] = 0;
   YabThreadWake(YAB_THREAD_VIDSOFT_PRIORITY_0 + which);
}

void TitanWaitForPriorityThread(int which)
{
   while (!priority_thread_context.draw_finished[which]){}
}

void TitanRenderThreads(pixel_t * dispbuffer, int can_use_simplified)
{
   int i;
   int total_jobs = vidsoft_num_priority_threads + 1;//main thread runs a job
   int num_lines_per_job = tt_context.vdp2height / total_jobs;
   int remainder = tt_context.vdp2height % total_jobs;
   int starts[6] = { 0 }; 
   int ends[6] = { 0 };

   priority_thread_context.dispbuffer = dispbuffer;
   priority_thread_context.use_simplified = can_use_simplified;

   for (i = 0; i < total_jobs; i++)
   {
      starts[i] = num_lines_per_job * i;
      ends[i] = ((i + 1) * num_lines_per_job);
   }

   for (i = 0; i < vidsoft_num_priority_threads; i++)
   {
      priority_thread_context.lines[i].start = starts[i+1];
      priority_thread_context.lines[i].end = ends[i+1];
   }

   //put any remaining lines on the last thread
   priority_thread_context.lines[vidsoft_num_priority_threads - 1].end += remainder;

   for (i = 0; i < vidsoft_num_priority_threads; i++)
   {
      TitanStartPriorityThread(i);
   }

   TitanRenderSimplifiedCheck(dispbuffer, starts[0], ends[0], can_use_simplified);

   for (i = 0; i < vidsoft_num_priority_threads; i++)
   {
      TitanWaitForPriorityThread(i);
   }
}

#ifdef MERCURYGX2_PARALLEL_VIDEO
struct MercuryTitanJob {pixel_t *pixels;int simplified;};
static void MercuryTitanRows(void *data,unsigned lane)
{
   struct MercuryTitanJob *job=data;
   unsigned begin,end;
   (void)lane;
   mgx_video_row_range(tt_context.vdp2height,&begin,&end);
   TitanRenderSimplifiedCheck(job->pixels,begin,end,job->simplified);
}
#endif

#ifdef MERCURYGX2_VDP2_PRIORITY
#include "core/integration/titan_priority.inc"
#endif
#ifdef MERCURYGX2_VIDEO_PIPE
int MercuryComposePending(void) {return mercury_compose.pending;}
int MercuryComposeHeight(void) {return mercury_compose.height;}
int MercuryComposeDispatched(void) {return mercury_compose.dispatched;}
u16 MercuryComposeTvmd(void) {return mercury_compose.tvmd;}
/* Owner, DrawEnd: the image is composed later by the workers. */
static int MercuryComposePrepare(int simplified) {
   if (!mercury_compose_extra && !(mercury_compose_extra=(pixel_t *)calloc(sizeof(pixel_t),704*512))) return 0;
   mercury_compose.target=MercuryComposeBuffer(mercury_compose_next);
   mercury_compose.simplified=simplified;
   mercury_compose.width=tt_context.vdp2width;mercury_compose.height=tt_context.vdp2height;
   mercury_compose.tvmd=Vdp2Regs->TVMD;
   MercuryComposeCapture();
   mercury_compose_snap_on=1;mercury_compose.pending=1;mercury_compose.dispatched=0;
   return 1;
}
/* Owner, when the jobs carrying the composition are sent. */
void MercuryComposeMarkDispatched(void) {if(mercury_compose.pending)mercury_compose.dispatched=1;}
/* Worker (lane set): compose this half, then erase its rows of every layer. */
void MercuryComposeHalf(void) {
   unsigned begin,end,layer,y,width=tt_context.vdp2width;
   if(!mercury_compose.pending)return;
   mgx_video_row_range(mercury_compose.height,&begin,&end);
   TitanRenderSimplifiedCheck(mercury_compose.target,begin,end,mercury_compose.simplified);
   if(mercury_titan_valid && mercury_titan_width==(int)width)
      for(layer=0;layer<6;++layer)for(y=begin;y<end && y<256;++y)if(mercury_titan_rows[layer][y]) {
         memset(tt_context.vdp2framebuffer[layer]+y*width,0,sizeof(struct PixelData)*width);
         mercury_titan_rows[layer][y]=0;
      }
}
/* Owner, after the join of the jobs that composed. */
void MercuryComposeFinish(void) {
   if(!mercury_compose.pending || !mercury_compose.dispatched)return;
   mercury_compose_snap_on=0;
   mercury_compose_done=mercury_compose_next;mercury_compose_next^=1;
   mercury_compose_done_w=mercury_compose.width;mercury_compose_done_h=mercury_compose.height;
   mercury_compose.pending=mercury_compose.dispatched=0;
}
/* Owner: compose a pending image now (row workers), with the serial erase. */
void MercuryComposeFlush(void) {
   if(!mercury_compose.pending)return;
   if(!mercury_compose.dispatched) {
      struct MercuryTitanJob job={mercury_compose.target,mercury_compose.simplified};
      mgx_video_parallel(MercuryTitanRows,&job);
      TitanErase();
      mercury_compose.dispatched=1;
   }
   MercuryComposeFinish();
}
/* Owner: drop without composing (deinit/reset). */
void MercuryComposeDrop(void) {mercury_compose_snap_on=0;mercury_compose.pending=mercury_compose.dispatched=0;mercury_compose_done=-1;mercury_compose_next=1;}
/* The latest completed image (serial or pipelined), for presentation. */
const pixel_t *MercuryComposePresent(int *width,int *height) {
   if(mercury_compose_done<0)return NULL;
   *width=mercury_compose_done_w;*height=mercury_compose_done_h;
   return MercuryComposeBuffer(mercury_compose_done);
}
#endif
#ifdef MERCURYGX2_GPU_COMPOSITOR
int MercuryComposeEligible(void)
{
   int y;
   if(vdp2_interlace || tt_context.vdp2height>256 ||
      (Vdp2Regs->CCCTL&0x807f) ||
#ifndef MERCURYGX2_VDP2_PRIORITY
      (Vdp2Regs->SFPRMD&0x3ff) ||
#endif
      (Vdp2Regs->LNCLEN&0x3f) || (Vdp2Regs->SDCTL&0x13f))return 0;
   if(Vdp2Lines[0].CCCTL!=Vdp2Regs->CCCTL)return 0;
#ifdef MERCURYGX2_VDP2_PRIORITY
   for(y=0;y<tt_context.vdp2height;++y)
      if((Vdp2Lines[y].CCCTL&0x807f) || (Vdp2Lines[y].LNCLEN&0x3f) || (Vdp2Lines[y].SDCTL&0x13f))return 0;
#else
   for(y=1;y<tt_context.vdp2height;++y)
      if(memcmp(&Vdp2Lines[0],&Vdp2Lines[y],sizeof(Vdp2)))return 0;
#endif
   return 1;
}
#endif

void TitanRender(pixel_t * dispbuffer)
{
   int can_use_simplified_rendering = 1;
#ifdef MERCURYGX2_VIDEO_PIPE
   /* A serially composed image is presented from dispbuffer; the next
      pipelined one goes to the other buffer. */
   if(!mercury_compose_enabled) {mercury_compose_done=-1;mercury_compose_next=1;}
#endif

   if (!tt_context.inited || (!tt_context.trans))
   {
      return;
   }

   //using color calculation
   if ((Vdp2Regs->CCCTL & 0x807f) != 0)
      can_use_simplified_rendering = 0;

   //using special priority
   if ((Vdp2Regs->SFPRMD & 0x3ff) != 0)
      can_use_simplified_rendering = 0;

   //using line screen
   if ((Vdp2Regs->LNCLEN & 0x1f) != 0)
      can_use_simplified_rendering = 0;

   //using shadow
   if ((Vdp2Regs->SDCTL & 0x13F) != 0)
      can_use_simplified_rendering = 0;

   tt_context.layer_priority[TITAN_NBG0] = Vdp2Regs->PRINA & 0x7;
   tt_context.layer_priority[TITAN_NBG1] = ((Vdp2Regs->PRINA >> 8) & 0x7);
   tt_context.layer_priority[TITAN_NBG2] = (Vdp2Regs->PRINB & 0x7);
   tt_context.layer_priority[TITAN_NBG3] = ((Vdp2Regs->PRINB >> 8) & 0x7);
   tt_context.layer_priority[TITAN_RBG0] = (Vdp2Regs->PRIR & 0x7);

/* VDP2_GPU builds: the CPU renderer (VG_CHECK reference, or the VDP2 back on
   the CPU after a failed GPU self-test) is the pure CPU path. */
#if defined(MERCURYGX2_GPU_COMPOSITOR) && !defined(MERCURYGX2_VDP2_GPU)
   if(mgx_comp_active() || mgx_comp_mask()) {
      const void *views[6];int layer;
      for(layer=0;layer<6;++layer)views[layer]=tt_context.vdp2framebuffer[layer];
      if(
#ifndef MERCURYGX2_VDP2_PRIORITY
         can_use_simplified_rendering &&
#endif
#ifdef MERCURYGX2_GRAPHICS36
         mgx_comp_render_rows(views,tt_context.backscreen,tt_context.layer_priority,dispbuffer,
             mercury_titan_valid && !vdp2_interlace && mercury_titan_width==tt_context.vdp2width && mercury_titan_height==tt_context.vdp2height?mercury_titan_rows:NULL)) {
#else
         mgx_comp_render(views,tt_context.backscreen,tt_context.layer_priority,dispbuffer)) {
#endif
#ifdef MERCURYGX2_COMPOSITOR_GUARD
         if(mgx_comp_verify_needed()) {
            MGX_VIDEO_START(reference_start);
            /* Compose the captured pixels with the original CPU resolver. No
               redraw with newer registers; output is also the same-frame
               recovery image if the completed GPU result differs. */
            MercuryRestoreDeferred(mgx_comp_mask());
#ifdef MERCURYGX2_PARALLEL_VIDEO
            {struct MercuryTitanJob job={dispbuffer,can_use_simplified_rendering};
             mgx_video_parallel(MercuryTitanRows,&job);}
#else
            TitanRenderSimplifiedCheck(dispbuffer,0,tt_context.vdp2height,can_use_simplified_rendering);
#endif
            mgx_comp_verify_pixels(dispbuffer);
            MGX_VIDEO_END(MGX_VIDEO_REFERENCE,reference_start);
         }
#endif
         return;
      }
      MercuryRestoreDeferred(mgx_comp_mask());mgx_comp_cancel();
   }
#endif
#ifdef MERCURYGX2_SPRITE_DIRECT
   {extern void MercurySpriteRestore(void);MercurySpriteRestore();} /* CPU resolver from here on */
#endif
#ifdef MERCURYGX2_VIDEO_PIPE
   if(mercury_compose_enabled && MercuryComposePrepare(can_use_simplified_rendering))return;
#endif
#ifdef MERCURYGX2_PARALLEL_VIDEO
   {
      MGX_VIDEO_START(fallback_start);
      struct MercuryTitanJob job={dispbuffer,can_use_simplified_rendering};
      mgx_video_parallel(MercuryTitanRows,&job);
      MGX_VIDEO_END(MGX_VIDEO_FALLBACK,fallback_start);
      return;
   }
#endif
   if (vidsoft_num_priority_threads > 0)
   {
      TitanRenderThreads(dispbuffer, can_use_simplified_rendering);
   }
   else
   {
      TitanRenderSimplifiedCheck(dispbuffer, 0, tt_context.vdp2height, can_use_simplified_rendering);
   }
}

#ifdef MERCURYGX2_VG
#include "core/vdp2gpu/vdp2gpu_layout.h"
/* VDP2 on the GPU: compositor descriptor (header of layer 6 and its rows),
 * from the same state TitanRender reads at this moment. */
void TitanVgCompose(u32 *desc)
{
   const int hb = VG_HDR(VG_COMPOSE);
   int simplified = 1, interlace_line = 0, line_increment = 1, r, k;
   if ((Vdp2Regs->CCCTL & 0x807f) != 0) simplified = 0;
   if ((Vdp2Regs->SFPRMD & 0x3ff) != 0) simplified = 0;
   if ((Vdp2Regs->LNCLEN & 0x1f) != 0) simplified = 0;
   if ((Vdp2Regs->SDCTL & 0x13F) != 0) simplified = 0;
   Vdp2GetInterlaceInfo(&interlace_line, &line_increment);
   desc[hb + H_KIND] = VG_KIND_NONE;
   desc[hb + H_C_VALID] = tt_context.inited && tt_context.trans;
   desc[hb + H_C_SIMPL] = simplified;
   desc[hb + H_C_BLEND] = tt_context.blend == TitanBlendPixelsBottom ? TITAN_BLEND_BOTTOM :
                          tt_context.blend == TitanBlendPixelsAdd ? TITAN_BLEND_ADD : TITAN_BLEND_TOP;
   desc[hb + H_C_SPCTL] = Vdp2Regs->SPCTL;
   desc[hb + H_C_ILLINE] = interlace_line;
   desc[hb + H_C_ILINC] = line_increment;
   desc[hb + H_C_LAYERY] = 0;
   desc[hb + H_VDP2W] = tt_context.vdp2width;
   desc[hb + H_VDP2H] = tt_context.vdp2height;
   desc[hb + H_C_LPRIO + TITAN_NBG0] = Vdp2Regs->PRINA & 0x7;
   desc[hb + H_C_LPRIO + TITAN_NBG1] = (Vdp2Regs->PRINA >> 8) & 0x7;
   desc[hb + H_C_LPRIO + TITAN_NBG2] = Vdp2Regs->PRINB & 0x7;
   desc[hb + H_C_LPRIO + TITAN_NBG3] = (Vdp2Regs->PRINB >> 8) & 0x7;
   desc[hb + H_C_LPRIO + TITAN_RBG0] = Vdp2Regs->PRIR & 0x7;
   {  /* simplified mode visiting order: priority 7..1, layer 4..0 */
      int prio, l, n = 0;
      for (prio = 7; prio > 0; --prio)
         for (l = 4; l >= 0; --l)
            if ((int)desc[hb + H_C_LPRIO + l] == prio) desc[hb + H_C_ORDER + n++] = (u32)l;
      desc[hb + H_C_NORDER] = (u32)n;
   }
   if (!tt_context.inited) return;
   /* The descriptor holds the little-endian Titan pixel value (alpha<<24 |
      B<<16 | G<<8 | R); a big-endian host's Titan layout is its byte swap. */
#ifdef WORDS_BIGENDIAN
#define VG_TITAN_LE(v) (((v) >> 24) | (((v) >> 8) & 0xFF00) | (((v) & 0xFF00) << 8) | ((v) << 24))
#else
#define VG_TITAN_LE(v) (v)
#endif
   for (r = 0; r < VG_LINES && r < tt_context.vdp2height; ++r) { /* rows read: < height */
      const int lb = VG_LINE(VG_COMPOSE, r);
      const u32 back = r < 512 ? tt_context.backscreen[(size_t)r * tt_context.vdp2width].pixel : 0;
      desc[lb + C_BACK] = VG_TITAN_LE(back);
      for (k = 1; k < 4; ++k) desc[lb + C_LS + k - 1] = VG_TITAN_LE(tt_context.linescreen[k][r]);
   }
#undef VG_TITAN_LE
}
const void *TitanVgLayer(int layer) { return tt_context.vdp2framebuffer[layer]; }
#endif

#ifdef WORDS_BIGENDIAN
void TitanWriteColor(pixel_t * dispbuffer, s32 bufwidth, s32 x, s32 y, u32 color)
{
   int pos = (y * bufwidth) + x;
   pixel_t * buffer = dispbuffer + pos;
   *buffer = ((color >> 24) & 0xFF) | ((color >> 8) & 0xFF00) | ((color & 0xFF00) << 8) | ((color & 0xFF) << 24);
}
#else
void TitanWriteColor(pixel_t * dispbuffer, s32 bufwidth, s32 x, s32 y, u32 color)
{
   int pos = (y * bufwidth) + x;
   pixel_t * buffer = dispbuffer + pos;
   *buffer = color;
}
#endif
