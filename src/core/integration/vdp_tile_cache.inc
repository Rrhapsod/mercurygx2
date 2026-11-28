// SPDX-License-Identifier: GPL-2.0-only
/* Included after VIDSoft's exact pixel helpers. Owning thread only. Each reuse
 * compares every encoded source byte; the complete CRAM is checked per layer.
 * No write hooks, hashes standing in for equality, retained emulated pointers,
 * or assumption that VRAM/DMA/registers remain stable between frames.
 */
#ifdef MERCURYGX2_TILE_CACHE
#include "core/integration/vdp_tile_cache.h"
#include "core/integration/perf.h"
enum { MERCURY_DECODE_SLOTS=4096, MERCURY_DECODE_WAYS=4, MERCURY_DECODE_KEY=20 };
typedef struct MercuryDecodedTile {
   int key[MERCURY_DECODE_KEY];
   u8 raw[256];
   u32 rgba[64];
   unsigned valid;
#ifdef MERCURYGX2_TILE_LINKS
   u32 gen; // planning pass whose CRAM bytes produced rgba
#endif
} MercuryDecodedTile;
#ifdef MERCURYGX2_TILE_LINKS
static u32 mercury_page_clock;
static u32 MercuryLinkPaletteGen(const vdp2draw_struct *info);
#endif
static MercuryDecodedTile mercury_decoded[MERCURY_DECODE_SLOTS];
static unsigned mercury_replace[MERCURY_DECODE_SLOTS/MERCURY_DECODE_WAYS];
static u8 mercury_cram_snapshot[0x1000];
static unsigned mercury_cram_valid,mercury_cram_epoch;
static MgxTileStats mercury_tile_stats;
void mgx_vdp_tile_stats(MgxTileStats *out) {if(out)*out=mercury_tile_stats;}
#ifdef MERCURYGX2_RENDER_CACHE
static void MercuryLayerReset(void);
#endif
static void MercuryTileReset(void) {
#ifdef MERCURYGX2_RENDER_CACHE
   MercuryLayerReset();
#endif
   unsigned n;for(n=0;n<MERCURY_DECODE_SLOTS;++n)mercury_decoded[n].valid=0;
   memset(mercury_replace,0,sizeof(mercury_replace));
#ifdef MERCURYGX2_VDP2_BANDS
   mgx_vdp_bands_reset();
#endif
   mercury_cram_valid=mercury_cram_epoch=0;
   memset(&mercury_tile_stats,0,sizeof(mercury_tile_stats));
}
static void MercuryTilePalette(const u8 *cram) {
   if(!mercury_cram_valid || memcmp(mercury_cram_snapshot,cram,sizeof(mercury_cram_snapshot))) {
      unsigned n;
      memcpy(mercury_cram_snapshot,cram,sizeof(mercury_cram_snapshot));
      mercury_cram_valid=1;++mercury_tile_stats.palette_changes;
      if(++mercury_cram_epoch==0) { // Never let a wrapped generation revive a tile.
         for(n=0;n<MERCURY_DECODE_SLOTS;++n)mercury_decoded[n].valid=0;
         mercury_cram_epoch=1;
      }
   }
}
static const u32 *MercuryDecoded(vdp2draw_struct *info,int sx,int sy,
   const MercuryTileKey *tilekey,u8 *ram,u8 *cram) {
   static const unsigned row_bytes[5]={4,8,16,16,32};
   int key[MERCURY_DECODE_KEY];u8 raw[256];
   unsigned hash=2166136261u,n,y,bytes=row_bytes[info->colornumber];
   MercuryDecodedTile *entry=NULL,*bucket;unsigned set,empty=MERCURY_DECODE_WAYS;
   memcpy(key,tilekey->a,sizeof(tilekey->a));
   key[11]=info->cellw;key[12]=info->colornumber;key[13]=info->transparencyenable;
   key[14]=info->coloroffset;key[15]=info->alpha;key[16]=info->specialcolormode;
   key[17]=info->specialcode;key[18]=Vdp2Internal.ColorMode;
#ifdef MERCURYGX2_TILE_LINKS
   // The blocks this tile's colors come from are stamped individually; a
   // change elsewhere in CRAM no longer retires the decoded pixels.
   key[19]=0;
#else
   key[19]=info->colornumber<3?(int)mercury_cram_epoch:0;
#endif
   for(n=0;n<MERCURY_DECODE_KEY;++n)hash=(hash^(unsigned)key[n])*16777619u;
   // Aligned character/bitmap coordinates have identical low bits. Avalanche
   // those address bits before indexing; four ways retain colliding live tiles.
   hash^=hash>>16;hash*=0x7feb352du;hash^=hash>>15;hash*=0x846ca68bu;hash^=hash>>16;
   set=hash&(MERCURY_DECODE_SLOTS/MERCURY_DECODE_WAYS-1);
   bucket=mercury_decoded+set*MERCURY_DECODE_WAYS;
   for(y=0;y<8;++y) {
      unsigned addr=(info->charaddr+((unsigned)(sy+y)*info->cellw+sx)*bytes/8)&0x7ffff;
      unsigned first=MIN(bytes,0x80000-addr);
      memcpy(raw+y*bytes,ram+addr,first);
      if(first<bytes)memcpy(raw+y*bytes+first,ram,bytes-first);
   }
   mercury_tile_stats.raw_bytes+=bytes*8;
   for(n=0;n<MERCURY_DECODE_WAYS;++n) {
      if(!bucket[n].valid) {if(empty==MERCURY_DECODE_WAYS)empty=n;continue;}
      if(!memcmp(bucket[n].key,key,sizeof(key))) {
         entry=bucket+n;
         if(!memcmp(entry->raw,raw,bytes*8)
#ifdef MERCURYGX2_TILE_LINKS
            && MercuryLinkPaletteGen(info)<=entry->gen
#endif
            ) {++mercury_tile_stats.hits;return entry->rgba;}
         break; // Changed bytes replace this key, never duplicate stale entries.
      }
   }
   if(!entry)entry=bucket+(empty<MERCURY_DECODE_WAYS?empty:(mercury_replace[set]++&(MERCURY_DECODE_WAYS-1)));
   ++mercury_tile_stats.misses;
   memcpy(entry->key,key,sizeof(key));memcpy(entry->raw,raw,bytes*8);
   memset(entry->rgba,0,sizeof(entry->rgba));
   for(y=0;y<8;++y)for(n=0;n<8;++n) {
      u32 color,dot;
      if(Vdp2FetchPixel(info,sx+n,sy+y,&color,&dot,ram,info->charaddr,info->paladdr,cram))
         entry->rgba[y*8+n]=info->PostPixelFetchCalc(info,COLSAT2YAB32(GetAlpha(info,color,dot),color));
   }
#ifdef MERCURYGX2_TILE_LINKS
   entry->gen=mercury_page_clock;
#endif
   entry->valid=1;return entry->rgba;
}
#endif
