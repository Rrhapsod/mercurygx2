// SPDX-License-Identifier: GPL-2.0-only
/* Direct tile -> atlas-slot links for layers which are rebuilt every frame
 * (a scrolling plane never matches the retained-layer inputs).
 *
 * The slow path below is the original one: read every source byte, compare it
 * with the decoded entry, re-encode priority, compare all256 atlas bytes. A
 * link only records that this was done, and under which exact conditions:
 *   - the complete decode key (signature id + per-tile fields),
 *   - the planning pass at which source/palette bytes were last proven,
 *   - the priority encoding variant,
 *   - the serial of the atlas write holding the encoded bytes.
 * It is followed only while no covered VRAM page or CRAM block differed in a
 * later byte comparison and the slot was not rewritten. Otherwise the slow
 * path runs again. No write hook, and no hash stands in for equality: hashes
 * only choose a set; every key word is compared.
 * Owner thread, inside the immutable planning pass, after MercuryLayerMemory.
 */
#ifdef MERCURYGX2_TILE_LINKS
enum { MERCURY_LINK_SETS=2048,MERCURY_LINK_WAYS=4,MERCURY_LINK_SIGS=256,MERCURY_LINK_SIG_WORDS=12 };
typedef struct MercuryLink {
   u32 sig,charaddr,paladdr,misc; // sig==0: empty
   u32 gen,slot,enc,priorities;
   uint64_t serial;
} MercuryLink;
static MercuryLink mercury_links[MERCURY_LINK_SETS*MERCURY_LINK_WAYS];
static u8 mercury_link_victim[MERCURY_LINK_SETS];
static int mercury_link_sigs[MERCURY_LINK_SIGS][MERCURY_LINK_SIG_WORDS];
static unsigned mercury_link_sig_count,mercury_link_sig_last;
#ifdef MERCURYGX2_CELL_MEMO
/* The cell memo records exactly the pages the stamp lookups below visit. */
static void MercuryMemoRamPage(unsigned page);
static void MercuryMemoCramPage(unsigned page);
static void MercuryMemoAnyCram(void);
static void MercuryMemoReset(void);
#define MERCURY_MEMO_RAM(page) MercuryMemoRamPage(page)
#define MERCURY_MEMO_CRAM(page) MercuryMemoCramPage(page)
#define MERCURY_MEMO_ANY_CRAM() MercuryMemoAnyCram()
#else
#define MERCURY_MEMO_RAM(page) ((void)0)
#define MERCURY_MEMO_CRAM(page) ((void)0)
#define MERCURY_MEMO_ANY_CRAM() ((void)0)
#endif
static void MercuryLinkPageChanged(void) {++mercury_tile_stats.changed_pages;}
static void MercuryLinkClear(void) {
   memset(mercury_links,0,sizeof(mercury_links));memset(mercury_link_victim,0,sizeof(mercury_link_victim));
   mercury_link_sig_count=mercury_link_sig_last=0;++mercury_tile_stats.link_resets;
}
static void MercuryLinkReset(void) {
   unsigned n;
   MercuryLinkClear();
   // Decoded pixels carry a stamp too: none may outlive the stamps it is judged by.
   for(n=0;n<MERCURY_DECODE_SLOTS;++n)mercury_decoded[n].valid=0;
   memset(mercury_ram_gen,0,sizeof(mercury_ram_gen));memset(mercury_cram_gen,0,sizeof(mercury_cram_gen));
   mercury_cram_latest=0;
#ifdef MERCURYGX2_CELL_MEMO
   MercuryMemoReset(); // cells are judged by the same stamps
#endif
}
/* Every decode input which is not one of the per-tile link fields. Identical
 * to the remaining words of MercuryDecoded's key, minus the CRAM epoch which
 * the block stamps replace. Ids are dense and never reused while links exist. */
static unsigned MercuryLinkSig(const vdp2draw_struct *info) {
   const int words[MERCURY_LINK_SIG_WORDS]={info->cor,info->cog,info->cob,info->PostPixelFetchCalc==DoColorOffset,
      info->cellw,info->colornumber,info->transparencyenable,info->coloroffset,info->alpha,
      info->specialcolormode,info->specialcode,Vdp2Internal.ColorMode};
   unsigned n;
   if(mercury_link_sig_last && !memcmp(mercury_link_sigs[mercury_link_sig_last-1],words,sizeof(words)))return mercury_link_sig_last;
   for(n=0;n<mercury_link_sig_count;++n)if(!memcmp(mercury_link_sigs[n],words,sizeof(words)))return mercury_link_sig_last=n+1;
   if(mercury_link_sig_count==MERCURY_LINK_SIGS)MercuryLinkClear(); // ids are about to be reused
   memcpy(mercury_link_sigs[mercury_link_sig_count],words,sizeof(words));
   return mercury_link_sig_last=++mercury_link_sig_count;
}
/* Latest pass at which any byte this tile decodes from was seen to differ.
 * Rows use MercuryDecoded's address formula; a row is shorter than a page, so
 * its first and last byte name every page it touches, including the wrap. */
static u32 MercuryLinkSourceGen(const vdp2draw_struct *info,int sx,int sy) {
   static const unsigned row_bytes[5]={4,8,16,16,32};
   const unsigned bytes=row_bytes[info->colornumber];
   u32 gen=0,g;unsigned y;
   // Ordinary cells: with cellw8 and sx a multiple of8 the formula below gives
   // eight consecutive rows, so one unwrapped byte range names every page.
   const unsigned base=(info->charaddr+((unsigned)sy*8+(unsigned)sx)*bytes/8)&0x7ffff;
   if(info->cellw==8 && !(sx&7) && base+bytes*8<=0x80000) {
      unsigned page=base/MERCURY_RAM_PAGE;const unsigned last=(base+bytes*8-1)/MERCURY_RAM_PAGE;
      for(;page<=last;++page) {g=mercury_ram_gen[page];if(g>gen)gen=g;MERCURY_MEMO_RAM(page);}
   } else for(y=0;y<8;++y) {
      const unsigned addr=(info->charaddr+((unsigned)(sy+y)*info->cellw+sx)*bytes/8)&0x7ffff;
      g=mercury_ram_gen[addr/MERCURY_RAM_PAGE];if(g>gen)gen=g;MERCURY_MEMO_RAM(addr/MERCURY_RAM_PAGE);
      g=mercury_ram_gen[((addr+bytes-1)&0x7ffff)/MERCURY_RAM_PAGE];if(g>gen)gen=g;MERCURY_MEMO_RAM(((addr+bytes-1)&0x7ffff)/MERCURY_RAM_PAGE);
   }
   g=MercuryLinkPaletteGen(info);
   return g>gen?g:gen;
}
/* Latest pass at which a CRAM byte this tile's colors come from differed. */
static u32 MercuryLinkPaletteGen(const vdp2draw_struct *info) {
   u32 gen=0,g;
   if(info->colornumber==0 && Vdp2Internal.ColorMode<3) {
      // Indices coloroffset+(paladdr|dot), dot<16: a superset is the aligned
      // run of16. Entries are2 bytes (modes0/1) or4 (mode2), each masked.
      const unsigned shift=Vdp2Internal.ColorMode==2?2:1;
      const unsigned first=((unsigned)info->coloroffset+(info->paladdr&~15u))<<shift,length=16u<<shift;
      unsigned offset;
      for(offset=0;offset<length;offset+=MERCURY_CRAM_PAGE) {
         g=mercury_cram_gen[((first+offset)&0xfff)/MERCURY_CRAM_PAGE];if(g>gen)gen=g;MERCURY_MEMO_CRAM(((first+offset)&0xfff)/MERCURY_CRAM_PAGE);
      }
      g=mercury_cram_gen[((first+length-1)&0xfff)/MERCURY_CRAM_PAGE];if(g>gen)gen=g;MERCURY_MEMO_CRAM(((first+length-1)&0xfff)/MERCURY_CRAM_PAGE);
   } else if(info->colornumber<3) {
      if(mercury_cram_latest>gen)gen=mercury_cram_latest; // wide palettes: any CRAM change
      MERCURY_MEMO_ANY_CRAM();
   }
   return gen;
}
/* Returns the atlas slot for the tile the mapper just selected, or -1 where
 * the original code rejected the layer. *priorities receives the same bits. */
static int MercuryLinkedTile(vdp2draw_struct *info,const vdp2draw_struct *original,int sx,int sy,unsigned sig,
   int tagged,Vdp2 *regs,u8 *ram,u8 *cram,unsigned *priorities,uint64_t *tile_serial,unsigned *tile_mask) {
   // tile_serial/tile_mask (optional): the atlas write holding this tile (0:
   // not known) and the priority bits it alone contributes.
   unsigned enc=1,priority=0,k,way;
   const int packable=(unsigned)sx<2048u && (unsigned)sy<2048u && (unsigned)info->specialcolorfunction<2u &&
      (unsigned)info->specialfunction<2u && (unsigned)info->priority<8u;
   if(tagged) {
      if(!info->priority)enc=2; // every pixel becomes transparent
      else {priority=(regs->SFPRMD&0x3ff)?(unsigned)info->priority:(unsigned)original->priority;enc=0x100|(priority&0xff);}
   }
   const u32 misc=(u32)sx|(u32)sy<<11|(u32)info->specialcolorfunction<<22|(u32)info->specialfunction<<23|(u32)info->priority<<24;
   u32 hash=sig*0x9e3779b1u^info->charaddr*0x85ebca6bu^info->paladdr*0xc2b2ae35u^misc*0x27d4eb2fu;
   hash^=hash>>15;hash*=0x846ca68bu;hash^=hash>>16;
   const unsigned set=hash&(MERCURY_LINK_SETS-1);
   MercuryLink *bucket=mercury_links+set*MERCURY_LINK_WAYS,*link=NULL;
   const int linkable=sig && packable && priority<8;
   if(linkable) {
      for(way=0;way<MERCURY_LINK_WAYS;++way)
         if(bucket[way].sig==sig && bucket[way].charaddr==info->charaddr && bucket[way].paladdr==info->paladdr &&
            bucket[way].misc==misc) {link=bucket+way;break;}
      if(!link)++mercury_tile_stats.link_new;
      else if(link->enc!=enc)++mercury_tile_stats.link_variant;
      else if(MercuryLinkSourceGen(info,sx,sy)>link->gen)++mercury_tile_stats.link_source;
      else if(!mgx_vdp_gpu_link_hit(link->slot,link->serial))++mercury_tile_stats.link_slot;
      else {
         *priorities|=link->priorities;++mercury_tile_stats.link_hits;
         if(tile_serial)*tile_serial=link->serial;
         if(tile_mask)*tile_mask=link->priorities;
         return (int)link->slot;
      }
   }
   ++mercury_tile_stats.link_slow;
   {
      MercuryTileKey key={{info->charaddr,info->paladdr,sx,sy,info->cor,info->cog,info->cob,
         info->PostPixelFetchCalc==DoColorOffset,info->specialcolorfunction,info->specialfunction,info->priority}};
      unsigned content_key=2166136261u,mask=0;
      const u32 *tile;u8 encoded[256];uint64_t serial=0;int slot;
      for(k=0;k<11;++k)content_key=(content_key^(unsigned)key.a[k])*16777619u;
      tile=MercuryDecoded(info,sx,sy,&key,ram,cram);
      if(tagged) {
         if(info->priority<0 || info->priority>7)return -1;
         memcpy(encoded,tile,sizeof(encoded));
         for(k=0;k<64;++k) {
            u32 color;memcpy(&color,encoded+k*4,4);
            if(!color)continue;
            if(encoded[k*4+3]!=63)return -1;
            if(!info->priority)memset(encoded+k*4,0,4);
            else {
               const unsigned effective=(regs->SFPRMD&0x3ff)?info->priority:original->priority;
               encoded[k*4+3]=effective+1;mask|=1u<<effective;
            }
         }
         *priorities|=mask;
      }
      slot=mgx_vdp_gpu_linked_tile(tagged?encoded:(const u8 *)tile,content_key,&serial);
      if(slot<0)return -1;
      if(tile_serial)*tile_serial=serial;
      if(tile_mask)*tile_mask=mask;
      if(linkable && serial) {
         if(!link) {
            for(way=0;way<MERCURY_LINK_WAYS && bucket[way].sig;++way) {}
            link=bucket+(way<MERCURY_LINK_WAYS?way:(mercury_link_victim[set]++&(MERCURY_LINK_WAYS-1)));
         }
         // Source and palette bytes equal the snapshot compared in this pass.
         link->sig=sig;link->charaddr=info->charaddr;link->paladdr=info->paladdr;link->misc=misc;
         link->gen=mercury_page_clock;link->slot=(u32)slot;link->enc=enc;link->priorities=mask;link->serial=serial;
      }
      return slot;
   }
}
#endif
