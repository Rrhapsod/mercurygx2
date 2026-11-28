// SPDX-License-Identifier: GPL-2.0-only
/* Map cell -> atlas slot memo for planes which are rebuilt every frame.
 *
 * A scrolling plane shows almost the same map cells as in the previous frame,
 * only at another screen position. For each 8x8 block of the plane this keeps
 * the result of the two per-tile steps of the layer builder: the pattern-name
 * decode (Vdp2MapCalcXY/Vdp2PatternAddr) and the tile link lookup. Screen
 * position, clipping, windows and quad emission are still done every frame.
 *
 * A stored cell is used only while ALL of these hold:
 *   - the band's complete mapping state equals the state it was stored under:
 *     every byte of the draw and screen structures except the scroll position
 *     and the fields the mapper itself writes for each tile, plus the register
 *     and mode words read outside those structures;
 *   - no VRAM page or CRAM block the cell was derived from (pattern name,
 *     character rows, palette) differed in a byte comparison of a later
 *     planning pass: one such page drops every cell of the layer;
 *   - the atlas slot still holds the write the cell recorded (serial), which
 *     also pins the slot for this frame.
 * Otherwise the original path runs. Nothing here is a hash standing in for
 * equality, and there is no write hook. Owner thread, inside the planning pass.
 */
#ifdef MERCURYGX2_CELL_MEMO
#ifndef MERCURYGX2_TILE_LINKS
#error CELL_MEMO extends the tile links of the banded priority planner
#endif
enum { MERCURY_MEMO_COLS=128,MERCURY_MEMO_ROWS=64,MERCURY_MEMO_LAYERS=5,
       MERCURY_MEMO_RAM_WORDS=0x80000/MERCURY_RAM_PAGE/32,MERCURY_MEMO_CRAM_WORDS=0x1000/MERCURY_CRAM_PAGE/32 };
typedef struct MercuryMemoCell {
   uint64_t serial;   // atlas write holding the encoded tile
   u32 pos,epoch;     // plane block (y>>3)<<16|(x>>3); table epoch it belongs to
   u16 slot;u8 flip,mask;
#ifdef MERCURYGX2_CELL_PAGES
   u32 clock;         // planning pass at which it was stored (its sources then known exact)
   u16 ram[3];u8 cram[2],counts; // its source pages: VRAM, CRAM; counts: nram | ncram<<2 | has_name<<6 | any_cram<<7
#ifdef MERCURYGX2_CELL_NAMES
   u32 name_addr,name_value; // the pattern name itself (2 or 4 bytes), checked by value
#endif
#endif
} MercuryMemoCell;
#ifdef MERCURYGX2_CELL_PAGES
/* Physical test50: while a plane scrolls, the game rewrites map and character
 * pages several times a second, and every such page change dropped all cells
 * of the layer (layer_build ~10 ms per frame). Each cell now records the
 * pages it was derived from (pattern name, character rows, palette blocks, or
 * "any CRAM" for wide palettes) and is valid while no byte comparison has seen
 * one of them differ after the pass it was stored in: the same rule the table
 * applied to all of them together. A cell with more sources than fit here
 * registers them in the table as before (whole-layer drop). */
typedef struct {u16 ram[3];u8 cram[2],nram,ncram,any_cram,overflow;} MercuryMemoSources;
static MercuryMemoSources *mercury_memo_sources; // receives the pages while a cell is stored
#ifdef MERCURYGX2_CELL_NAMES
/* Physical test52: ~68% of the memo misses were cells whose name PAGE changed
 * (the game writes new map rows as it scrolls; one 256-byte page holds 64-128
 * names). The name a cell was derived from is now compared by value in the
 * same memory the mapper reads; its page no longer invalidates the cell. A page
 * that also holds character rows is still checked as a page. */
static u32 MercuryMemoName(const u8 *ram,u32 addr,unsigned size) {return size==2?T1ReadWord(ram,addr):T1ReadLong(ram,addr);}
#endif
static int MercuryMemoCellValid(const MercuryMemoCell *cell,const u8 *ram) {
#ifdef MERCURYGX2_CELL_PAGES_MUTANT
   (void)cell;(void)ram;return 1; // test-only mutant: ignore changed sources (must be detected)
#else
   const unsigned nram=cell->counts&3,ncram=(cell->counts>>2)&3;unsigned i;
   for(i=0;i<nram;++i)if(mercury_ram_gen[cell->ram[i]]>cell->clock) {++mercury_tile_stats.memo_stale_vram;goto stale;}
   for(i=0;i<ncram;++i)if(mercury_cram_gen[cell->cram[i]]>cell->clock) {++mercury_tile_stats.memo_stale_cram;goto stale;}
   if((cell->counts&0x80) && mercury_cram_latest>cell->clock) {++mercury_tile_stats.memo_stale_anycram;goto stale;}
#ifdef MERCURYGX2_CELL_NAMES
   if((cell->counts&0x40) && MercuryMemoName(ram,cell->name_addr&0x7ffffff,cell->name_addr>>28)!=cell->name_value) {
      ++mercury_tile_stats.memo_name_changed;return 0;
   }
#else
   (void)ram;
#endif
   return 1;
stale:
   ++mercury_tile_stats.memo_cell_stale;return 0;
#endif
}
#endif
typedef struct MercuryMemoSig {
   vdp2draw_struct info;screeninfo_struct screen;
   u32 vrsize,sfprmd,color_mode,tagged,base_priority;
} MercuryMemoSig;
typedef struct MercuryMemoTable {
   MercuryMemoSig sig;
   u32 epoch;   // 0: no state adopted yet. Cells of another epoch are empty
   u32 clock;   // planning pass at which every stored cell was known exact
   u32 used;    // layer build which last matched sig
   u32 any_cram;
   u32 ram_pages[MERCURY_MEMO_RAM_WORDS],cram_pages[MERCURY_MEMO_CRAM_WORDS];
   MercuryMemoCell cell[MERCURY_MEMO_ROWS*MERCURY_MEMO_COLS];
} MercuryMemoTable;
static MercuryMemoTable mercury_memo[MERCURY_MEMO_LAYERS];
static MercuryMemoTable *mercury_memo_record; // receives the pages MercuryLinkSourceGen visits
static u32 mercury_memo_build;
static void MercuryMemoReset(void) {memset(mercury_memo,0,sizeof(mercury_memo));mercury_memo_record=NULL;mercury_memo_build=0;}
static void MercuryMemoFlush(MercuryMemoTable *t) {
   if(!++t->epoch) {memset(t->cell,0,sizeof(t->cell));t->epoch=1;} // never let a wrapped epoch revive a cell
   memset(t->ram_pages,0,sizeof(t->ram_pages));memset(t->cram_pages,0,sizeof(t->cram_pages));t->any_cram=0;
}
static void MercuryMemoRamPage(unsigned page) {
#ifdef MERCURYGX2_CELL_PAGES
   if(mercury_memo_sources) {
      MercuryMemoSources *c=mercury_memo_sources;unsigned i;
      for(i=0;i<c->nram;++i)if(c->ram[i]==page)return;
      if(c->nram<3)c->ram[c->nram++]=(u16)page;else c->overflow=1;
      return;
   }
#endif
   if(mercury_memo_record)mercury_memo_record->ram_pages[page>>5]|=1u<<(page&31);
}
static void MercuryMemoCramPage(unsigned page) {
#ifdef MERCURYGX2_CELL_PAGES
   if(mercury_memo_sources) {
      MercuryMemoSources *c=mercury_memo_sources;unsigned i;
      for(i=0;i<c->ncram;++i)if(c->cram[i]==page)return;
      if(c->ncram<2 && page<256)c->cram[c->ncram++]=(u8)page;else c->overflow=1;
      return;
   }
#endif
   if(mercury_memo_record)mercury_memo_record->cram_pages[page>>5]|=1u<<(page&31);
}
static void MercuryMemoAnyCram(void) {
#ifdef MERCURYGX2_CELL_PAGES
   if(mercury_memo_sources) {mercury_memo_sources->any_cram=1;return;}
#endif
   if(mercury_memo_record)mercury_memo_record->any_cram=1;
}
/* Once per layer build, after MercuryLayerMemory stamped this pass. */
static MercuryMemoTable *MercuryMemoBegin(int layer) {
   unsigned word,stale=0;u32 bits;
   if(layer<0 || layer>=MERCURY_MEMO_LAYERS)return NULL;
   MercuryMemoTable *t=mercury_memo+layer;
   if(!++mercury_memo_build) {for(word=0;word<MERCURY_MEMO_LAYERS;++word)mercury_memo[word].used=0;mercury_memo_build=1;}
   if(t->epoch && t->clock!=mercury_page_clock) {
      // Stamps are assigned only by the byte comparison of a pass. A stamp
      // above the last pass this table saw is a change it has not accounted.
      stale=t->any_cram && mercury_cram_latest>t->clock;
      for(word=0;!stale && word<MERCURY_MEMO_RAM_WORDS;++word)
         for(bits=t->ram_pages[word];bits;bits&=bits-1)
            if(mercury_ram_gen[word*32+(unsigned)__builtin_ctz(bits)]>t->clock) {stale=1;break;}
      for(word=0;!stale && word<MERCURY_MEMO_CRAM_WORDS;++word)
         for(bits=t->cram_pages[word];bits;bits&=bits-1)
            if(mercury_cram_gen[word*32+(unsigned)__builtin_ctz(bits)]>t->clock) {stale=1;break;}
#ifdef MERCURYGX2_CELL_MEMO_MUTANT1
      stale=0; // test-only mutant: ignore changed pages (must be caught by links_test)
#endif
      if(stale) {MercuryMemoFlush(t);++mercury_tile_stats.memo_flush_pages;}
   }
   t->clock=mercury_page_clock;
   return t;
}
/* The table to use for a band, or NULL to run the original path for it. */
static MercuryMemoTable *MercuryMemoBand(MercuryMemoTable *t,const vdp2draw_struct *info,const screeninfo_struct *screen,
   const vdp2draw_struct *original,int tagged,const Vdp2 *regs) {
   static MercuryMemoSig sig;
   if(!t)return NULL;
   // Pattern formats for which Vdp2PatternAddr writes every per-tile output.
   if(!info->isbitmap && ((info->patterndatasize!=1 && info->patterndatasize!=2) ||
      (info->patternwh!=1 && info->patternwh!=2) || (unsigned)info->auxmode>1u))return NULL;
   memset(&sig,0,sizeof(sig));
   memcpy(&sig.info,info,sizeof(*info));memcpy(&sig.screen,screen,sizeof(*screen));
   sig.info.x=sig.info.y=0; // the scroll position only selects WHICH cells are visible
   if(!info->isbitmap) {
      // Written by the mapper for every tile before anything reads them.
      sig.info.addr=sig.info.charaddr=sig.info.paladdr=0;sig.info.flipfunction=0;
      sig.info.specialfunction=sig.info.specialcolorfunction=0;
      memset(sig.info.pipe,0,sizeof(sig.info.pipe));
      if(info->specialprimode==1)sig.info.priority&=0xE; // bit0 comes from the pattern name
      sig.screen.oldcellx=sig.screen.oldcelly=sig.screen.oldcellcheck=0;
   }
   sig.vrsize=regs->VRSIZE&0x8000;sig.sfprmd=regs->SFPRMD&0x3ff;sig.color_mode=(u32)Vdp2Internal.ColorMode;
   sig.tagged=tagged!=0;sig.base_priority=(u32)original->priority;
#ifdef MERCURYGX2_CELL_MEMO_MUTANT2
   if(t->epoch) {t->used=mercury_memo_build;return t;} // test-only mutant: ignore the mapping state
#endif
   if(t->epoch && !memcmp(&t->sig,&sig,sizeof(sig))) {t->used=mercury_memo_build;return t;}
   // Two states of one layer in the same build (a mid-screen register change):
   // the first keeps the table, the other runs the original path.
   if(t->epoch && t->used==mercury_memo_build) {++mercury_tile_stats.memo_bypass;return NULL;}
   memcpy(&t->sig,&sig,sizeof(sig));MercuryMemoFlush(t);t->used=mercury_memo_build;
   ++mercury_tile_stats.memo_flush_state;return t;
}
static MercuryMemoCell *MercuryMemoCellAt(MercuryMemoTable *t,int x,int y,u32 *pos) {
   const u32 cx=(u32)x>>3,cy=(u32)y>>3;
   *pos=cy<<16|cx;
   return t->cell+((cy&(MERCURY_MEMO_ROWS-1))*MERCURY_MEMO_COLS+(cx&(MERCURY_MEMO_COLS-1)));
}
/* After the original path resolved this block: record what it was derived
 * from, then the result. info still holds the mapper's outputs for it. */
static void MercuryMemoStore(MercuryMemoTable *t,MercuryMemoCell *cell,u32 pos,vdp2draw_struct *info,int sx,int sy,
   int slot,uint64_t serial,unsigned flip,unsigned mask,const u8 *ram) {
#ifdef MERCURYGX2_CELL_NAMES
   u32 name_addr=0,name_value=0;
#else
   (void)ram;
#endif
   if(!serial || slot<0 || slot>0xffff || mask>0xff)return;
#ifdef MERCURYGX2_CELL_PAGES
   MercuryMemoSources src;memset(&src,0,sizeof(src));
   mercury_memo_sources=&src;
#endif
   if(!info->isbitmap) {
      // Vdp2PatternAddr read the name at [addr-size,addr) and advanced addr.
      const u32 size=info->patterndatasize==1?2:4;
      if(info->addr<size || info->addr>0x80000) {
#ifdef MERCURYGX2_CELL_PAGES
         mercury_memo_sources=NULL;
#endif
         return;
      }
#ifdef MERCURYGX2_CELL_NAMES
      // Same bytes Vdp2PatternAddr read; size encoded in the top nibble.
      name_addr=(info->addr-size)|(size<<28);name_value=MercuryMemoName(ram,info->addr-size,size);
#else
      for(u32 page=(info->addr-size)/MERCURY_RAM_PAGE;page<=(info->addr-1)/MERCURY_RAM_PAGE;++page)
         MercuryMemoRamPage(page);
#endif
   }
#ifdef MERCURYGX2_CELL_PAGES
   (void)MercuryLinkSourceGen(info,sx,sy);mercury_memo_sources=NULL;
   if(src.overflow) {
      // Too many sources for the cell: register them in the table (whole-layer drop).
      unsigned i;
      for(i=0;i<src.nram;++i)t->ram_pages[src.ram[i]>>5]|=1u<<(src.ram[i]&31);
      for(i=0;i<src.ncram;++i)t->cram_pages[src.cram[i]>>5]|=1u<<(src.cram[i]&31);
      if(src.any_cram)t->any_cram=1;
      if(!info->isbitmap) {
         const u32 size=info->patterndatasize==1?2:4;
         for(u32 page=(info->addr-size)/MERCURY_RAM_PAGE;page<=(info->addr-1)/MERCURY_RAM_PAGE;++page)
            t->ram_pages[page>>5]|=1u<<(page&31);
      }
      mercury_memo_record=t;(void)MercuryLinkSourceGen(info,sx,sy);mercury_memo_record=NULL;
      src.nram=src.ncram=src.any_cram=0;
   }
#else
   mercury_memo_record=t;(void)MercuryLinkSourceGen(info,sx,sy);mercury_memo_record=NULL;
#endif
   cell->serial=serial;cell->pos=pos;cell->epoch=t->epoch;cell->slot=(u16)slot;cell->flip=(u8)flip;cell->mask=(u8)mask;
#ifdef MERCURYGX2_CELL_PAGES
   memcpy(cell->ram,src.ram,sizeof(cell->ram));memcpy(cell->cram,src.cram,sizeof(cell->cram));
   cell->counts=(u8)(src.nram|(src.ncram<<2)|(src.any_cram?0x80:0));cell->clock=mercury_page_clock;
#ifdef MERCURYGX2_CELL_NAMES
   if(name_addr) {cell->counts|=0x40;cell->name_addr=name_addr;cell->name_value=name_value;}
#endif
#endif
}
#endif
