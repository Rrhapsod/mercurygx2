// SPDX-License-Identifier: GPL-2.0-only
/* Included inside VIDSoft after its decoder helpers. Decode unique source
 * tiles; GX2 rasterizes the scroll plane. Titan still composes layer metadata.
 * Cache lasts one layer: VRAM/CRAM writes between frames cannot leave stale
 * textures. Unsupported state is rejected before touching Titan.
 */
#ifdef MERCURYGX2_ACCELERATED
#include "core/integration/vdp_gpu.h"
static unsigned mercury_gpu_layers,mercury_gpu_attempt;
#ifdef MERCURYGX2_GPU_COMPOSITOR
static vdp2draw_struct mercury_deferred_info[6];
#endif
typedef struct MercuryTileKey {int a[11];} MercuryTileKey;
#ifdef MERCURYGX2_VDP2_BANDS
#include "core/integration/vdp_bands.h"
#endif
#include "core/integration/vdp_tile_cache.inc"
#ifdef MERCURYGX2_TILE_LINKS
#if !defined(MERCURYGX2_VDP2_BANDS) || !defined(MERCURYGX2_VDP2_PRIORITY) || !defined(MERCURYGX2_RENDER_CACHE)
#error TILE_LINKS is implemented for the banded priority planner only
#endif
#else
static MercuryTileKey mercury_tile_keys[MGX_GPU_TILES*2];
static int mercury_tile_slots[MGX_GPU_TILES*2];
#endif

#ifdef MERCURYGX2_VDP2_PRIORITY
#ifdef MERCURYGX2_VDP2_BANDS
#include "vdp_band_scroll.inc"
#else
#include "vdp_priority_scroll.inc"
#endif
#else
static int MercuryGpuScroll(vdp2draw_struct *original,Vdp2 *lines,Vdp2 *regs,u8 *ram,u8 *cram)
{
   vdp2draw_struct work=*original,*info=&work;
   screeninfo_struct screen;
#ifdef MERCURYGX2_TILE_CACHE
   uint64_t prepared,started=mgx_perf_sample_clock(),finished;
#endif
   int j,i,output_y=0;
   unsigned stride;
   const u8 *pixels;
   /* Non-unit zoom/mosaic/rotation/windows and the irregular fetch pipeline
    * keep their exact software paths. No GX2 calls from row workers. */
   if(info->coordincx!=1 || info->coordincy!=1 || info->mosaicxmask!=1 || info->mosaicymask!=1 ||
      info->islinescroll || info->isverticalscroll || info->specialprimode ||
      (info->wctl&0xaa) || ((regs->WCTLD>>8)&0xaa) || vdp2_interlace ||
      bad_cycle_setting[info->titan_which_layer] || info->colornumber>4)return 0;
#ifdef MERCURYGX2_TILE_CACHE
   if(info->PostPixelFetchCalc!=DoNothing && info->PostPixelFetchCalc!=DoColorOffset)return 0;
   MercuryTilePalette(cram);
#endif
   SetupScreenVars(info,&screen,info->PlaneAddr,regs);
   if(!mgx_vdp_gpu_begin(vdp2width,vdp2height,NULL,0))return 0;
   memset(mercury_tile_slots,0xff,sizeof(mercury_tile_slots));
   for(j=0;j<vdp2height;) {
      int rows=1;
      int source_y=(info->y+j)&screen.ymask;
      info->LoadLineParams(info,&screen,j,lines);
      if(info->specialprimode)goto unsupported;
      if(!info->enable) {++j;continue;}
#ifdef MERCURYGX2_GPU_BATCHED
      /* Stable scanline register snapshots can share one source-tile band.
       * Stop at EVERY register change and 8px source boundary, preserving
       * BGON packing and map/offset changes without BIOS-specific assumptions.
       * Progressive modes use <=256 physical lines; interlace is rejected above.
       */
      if(j<270) {
         int limit=MIN(8-(source_y&7),MIN(vdp2height-j,270-j));
         while(rows<limit && !memcmp(&lines[j],&lines[j+rows],sizeof(Vdp2)))++rows;
      }
#endif
      for(i=0;i<vdp2width;) {
         int world_x=(info->x+i)&screen.xmask,x=world_x,y=source_y;
         int span=8-(world_x&7),sx,sy,flip=0,slot;
         unsigned hash=2166136261u,k;
         MercuryTileKey key;
         if(span>vdp2width-i)span=vdp2width-i;
         if(!info->isbitmap) {
            Vdp2MapCalcXY(info,&x,&y,&screen,regs,ram,0);
            flip=info->flipfunction&1;
         }
         sx=x&~7;sy=y&~7;
         key=(MercuryTileKey){{info->charaddr,info->paladdr,sx,sy,info->cor,info->cog,info->cob,
            info->PostPixelFetchCalc==DoColorOffset,info->specialcolorfunction,info->specialfunction,info->priority}};
         for(k=0;k<11;++k)hash=(hash^(unsigned)key.a[k])*16777619u;
         hash&=MGX_GPU_TILES*2-1;
         while(mercury_tile_slots[hash]>=0 && memcmp(&mercury_tile_keys[hash],&key,sizeof(key)))
            hash=(hash+1)&(MGX_GPU_TILES*2-1);
         slot=mercury_tile_slots[hash];
         if(slot<0) {
#ifdef MERCURYGX2_TILE_CACHE
            const u32 *tile=MercuryDecoded(info,sx,sy,&key,ram,cram);
#else
            u32 tile[64]={0};int ty,tx;
            for(ty=0;ty<8;++ty)for(tx=0;tx<8;++tx) {
               u32 color,dot;
               if(Vdp2FetchPixel(info,sx+tx,sy+ty,&color,&dot,ram,info->charaddr,info->paladdr,cram))
                  tile[ty*8+tx]=info->PostPixelFetchCalc(info,COLSAT2YAB32(GetAlpha(info,color,dot),color));
            }
#endif
            slot=mgx_vdp_gpu_tile((const u8 *)tile);if(slot<0)goto unsupported;
            mercury_tile_keys[hash]=key;mercury_tile_slots[hash]=slot;
         }
         {
            int vertical_flip=0;
#ifdef MERCURYGX2_GPU_BATCHED
            vertical_flip=!info->isbitmap && (info->flipfunction&2);
#endif
            if(!mgx_vdp_gpu_quad(slot,i,output_y,span,rows,(x&7)+(flip?1:0),
               (y&7)+(vertical_flip?1:0),flip?-span:span,vertical_flip?-rows:rows))goto unsupported;
         }
         i+=span;
      }
      output_y+=rows; // Preserve upstream packing when mid-frame BGON disables rows.
      j+=rows;
   }
#ifdef MERCURYGX2_TILE_CACHE
   prepared=mgx_perf_sample_clock();
#endif
#ifdef MERCURYGX2_GPU_COMPOSITOR
   if(mgx_comp_active()) {
      if(mgx_comp_finish_layer(original->titan_which_layer,original->priority)) {
         mercury_deferred_info[original->titan_which_layer]=*original;return 1;
      }
      goto unsupported;
   }
#endif
   pixels=mgx_vdp_gpu_finish(&stride);if(!pixels)goto unsupported;
#ifdef MERCURYGX2_TILE_CACHE
   finished=mgx_perf_sample_clock();
   if(!TitanPutLayerRGBA(pixels,stride,vdp2width,vdp2height,original))goto unsupported;
   if(started) {
      ++mercury_tile_stats.sampled_layers;
      mercury_tile_stats.prepare_ticks+=prepared-started;
      mercury_tile_stats.commit_ticks+=mgx_perf_sample_clock()-finished;
   }
#else
   /* Commit only a complete layer, using the same Titan contract/byte order. */
   for(j=0;j<vdp2height;++j)for(i=0;i<vdp2width;++i) {
      u32 color;memcpy(&color,pixels+(size_t)j*stride+i*4,4);
      if(color)TitanPutPixel(original->priority,i,j,color,original->linescreen,original);
   }
#endif
   return 1;
unsupported:
   mgx_vdp_gpu_abort();return 0;
}
#endif
#endif
