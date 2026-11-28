// SPDX-License-Identifier: GPL-2.0-only
/* Retain completed GPU planes, not hashes in place of memory equality.
 * These four audited callbacks only derive color/enable/priority/plane state.
 * Snapshot their effective results on private copies; unrelated status/counter
 * registers are deliberately not dependencies. VRAM/CRAM are compared in full.
 */
#include <stddef.h>
#include "video_cost.h"
static void LoadLineParamsNBG0(vdp2draw_struct *,screeninfo_struct *,int,Vdp2 *);
static void LoadLineParamsNBG1(vdp2draw_struct *,screeninfo_struct *,int,Vdp2 *);
static void LoadLineParamsNBG2(vdp2draw_struct *,screeninfo_struct *,int,Vdp2 *);
static void LoadLineParamsNBG3(vdp2draw_struct *,screeninfo_struct *,int,Vdp2 *);
typedef struct MercuryLayerRun {
   vdp2draw_struct draw;
   screeninfo_struct screen;
   unsigned end;
} MercuryLayerRun;
typedef struct MercuryLayerInputs {
   vdp2draw_struct initial;
   screeninfo_struct screen;
   clipping_struct clip[2];
   u32 window_addr[2];
   unsigned width,height,vrsize,priority_mode,color_mode,runs;
   MercuryLayerRun run[256];
} MercuryLayerInputs;
typedef struct MercuryRetainedLayer {
   MercuryLayerInputs inputs;
   uint64_t revision,memory;
   unsigned priorities,window_quads,valid;
#ifdef MERCURYGX2_RENDERER26
   uint64_t prepared_generation;
#endif
} MercuryRetainedLayer;
static MercuryRetainedLayer mercury_retained[5];
static MercuryLayerInputs mercury_layer_pending;
/* One complete byte-verified snapshot, shared conservatively by all layers.
 * A generation advances ONLY after comparing actual bytes; every reuse still
 * performs that comparison. No unobserved write counter substitutes equality.
 * Returning to older contents may miss the cache but can never reuse stale data. */
static u8 mercury_layer_ram[0x80000],mercury_layer_cram[0x1000];
static uint64_t mercury_layer_memory;
#ifdef MERCURYGX2_GRAPHICS36
static int mercury_memory_pass,mercury_memory_seen;
static const u8 *mercury_memory_ram,*mercury_memory_cram;
static void MercuryMemoryPass(int enabled) {mercury_memory_pass=enabled;mercury_memory_seen=0;}
#endif
#ifdef MERCURYGX2_SOURCE_CACHE
#include "memory_observer.h"
#include "version_snapshot.h"
static MgxVersionSnapshot mercury_layer_versions[2];
static uint32_t mercury_layer_ram_versions[0x80000/256],mercury_layer_cram_versions[0x1000/256];
#endif
static MgxLayerCacheStats mercury_layer_stats;
#ifdef MERCURYGX2_TILE_LINKS
#if defined(MERCURYGX2_SOURCE_CACHE) || !defined(MERCURYGX2_GRAPHICS36) || !defined(MERCURYGX2_GPU_PIPELINE)
#error TILE_LINKS needs the byte-compared snapshot of the immutable planning pass
#endif
/* The pass on which a snapshot page last DIFFERED from the source. Assigned
 * only by the byte comparison below, never by a write hook. A value proven
 * from these pages at pass g is still exact while every page's stamp is <=g.
 * 256-byte VRAM pages; 32-byte CRAM blocks (one16-color palette in modes0/1). */
enum { MERCURY_RAM_PAGE=256,MERCURY_CRAM_PAGE=32 };
static u32 mercury_ram_gen[0x80000/MERCURY_RAM_PAGE],mercury_cram_gen[0x1000/MERCURY_CRAM_PAGE];
#ifdef MERCURYGX2_VRAM_TRACK
/* Compare only the pages a write handler touched since the last pass. Every
 * AUDIT-th pass, and the first one, still compares all of VRAM: a page that
 * differs without having been marked means some writer bypasses the handlers,
 * and tracking is then retired for the session (full comparison again). */
enum { MERCURY_VRAM_AUDIT=64 };
extern u32 mercury_vram_dirty[0x80000/256/32];
static int mercury_vram_track=1,mercury_vram_full=1;
static uint64_t mercury_vram_passes,mercury_vram_pages,mercury_vram_audits,mercury_vram_missed;
void mgx_vram_track_stats(uint64_t out[5]) {
   out[0]=(uint64_t)mercury_vram_track;out[1]=mercury_vram_passes;out[2]=mercury_vram_pages;out[3]=mercury_vram_audits;out[4]=mercury_vram_missed;
}
#endif
static u32 mercury_page_clock,mercury_cram_latest;
static void MercuryLinkReset(void);
static void MercuryLinkPageChanged(void);
#endif
#ifdef MERCURYGX2_RENDERER26
static const MercuryLayerInputs *mercury_layer_ready=&mercury_layer_pending;
static Vdp2 mercury_line_snapshot[256],mercury_line_candidate[256];
static uint64_t mercury_line_generation,mercury_line_serial;
#ifdef MERCURYGX2_TILE_LINKS
/* Row y holds the same normalized registers as row y-1. The audited callbacks
 * read nothing but that row (Vdp2RestoreRegs) and their private input copies,
 * so equal rows give equal complete outputs: the previous run simply grows. */
static u8 mercury_line_repeat[256];
#endif
static unsigned mercury_line_height;
#ifdef MERCURYGX2_PLAN_RUNS
/* The full callback outputs in a run are equal. Applying the audited write
 * set twice, with no tile mapping between calls, is idempotent. This bound
 * does not prove equal line-window data, scroll offsets or tile boundaries. */
static unsigned MercuryPreparedRunEnd(unsigned y) {
   if(!mercury_layer_ready)return y;
   unsigned low=0,high=mercury_layer_ready->runs;
   while(low<high) {unsigned mid=(low+high)/2;if(mercury_layer_ready->run[mid].end<=y)low=mid+1;else high=mid;}
   return low<mercury_layer_ready->runs?mercury_layer_ready->run[low].end:y;
}
#endif
static uint64_t MercuryLineGeneration(Vdp2 *lines) {
   uint64_t serial=mgx_comp_frame_serial();
   if(serial && serial==mercury_line_serial)return mercury_line_generation;
   mercury_line_serial=serial;
   for(int y=0;y<vdp2height;++y) {
      mercury_line_candidate[y]=lines[y];
      // Audited NBG0..3 callbacks and their four original plane-address
      // functions never read these three read-only raster counters. Retain
      // EVERY other register, all initial inputs, and complete derived output.
      mercury_line_candidate[y].TVSTAT=0;
      mercury_line_candidate[y].HCNT=mercury_line_candidate[y].VCNT=0;
#ifdef MERCURYGX2_TILE_LINKS
      mercury_line_repeat[y]=y && !memcmp(mercury_line_candidate+y,mercury_line_candidate+y-1,sizeof(Vdp2));
#endif
   }
   size_t bytes=vdp2height*sizeof(Vdp2);
   if(!mercury_line_generation || mercury_line_height!=(unsigned)vdp2height ||
      memcmp(mercury_line_snapshot,mercury_line_candidate,bytes)) {
      if(!++mercury_line_generation) {
         for(unsigned i=0;i<5;++i)mercury_retained[i].prepared_generation=0;
         mercury_line_generation=1;
      }
      memcpy(mercury_line_snapshot,mercury_line_candidate,bytes);
      mercury_line_height=vdp2height;++mercury_layer_stats.line_generations;
   }
   return mercury_line_generation;
}
static void MercuryPreparedLine(vdp2draw_struct *info,screeninfo_struct *screen,int y,Vdp2 *lines) {
   if(!mercury_layer_ready || y<0 || y>=vdp2height) {info->LoadLineParams(info,screen,y,lines);return;}
   unsigned low=0,high=mercury_layer_ready->runs;
   while(low<high) {unsigned mid=(low+high)/2;if(mercury_layer_ready->run[mid].end<=(unsigned)y)low=mid+1;else high=mid;}
   if(low>=mercury_layer_ready->runs) {info->LoadLineParams(info,screen,y,lines);return;}
   const MercuryLayerRun *r=mercury_layer_ready->run+low;
   // Exact write set of ReadVdp2ColorOffset+LoadLineParamsNBG0..3+
   // GeneratePlaneAddrTable with mapwh=2 and the original NBG PlaneAddr.
   // Preserve all fields mutated by tile mapping between callback invocations.
   info->PostPixelFetchCalc=r->draw.PostPixelFetchCalc;
   if(info->PostPixelFetchCalc==DoColorOffset) {info->cor=r->draw.cor;info->cog=r->draw.cog;info->cob=r->draw.cob;}
   info->enable=r->draw.enable;info->specialprimode=r->draw.specialprimode;
   if(info->mapwh) {
      info->addr=r->draw.addr;
      memcpy(screen->planetbl,r->screen.planetbl,4*sizeof(screen->planetbl[0]));
   }
   ++mercury_layer_stats.line_applies;
}
#endif
void mgx_vdp_layer_stats(MgxLayerCacheStats *out) {if(out)*out=mercury_layer_stats;}
static void MercuryLayerReset(void) {
   for(unsigned i=0;i<5;++i)mercury_retained[i].valid=0;
#if defined(MERCURYGX2_VRAM_TRACK) && defined(MERCURYGX2_TILE_LINKS)
   mercury_vram_full=1;mercury_vram_track=1;
   mercury_vram_passes=mercury_vram_pages=mercury_vram_audits=mercury_vram_missed=0;
#ifdef MERCURYGX2_JIT_TEST_VM
   /* Host tests which poke Vdp2Ram through its pointer keep the complete
      comparison; the replay opts in. The console build always tracks. */
   mercury_vram_track=getenv("MGX_VRAM_TRACK")!=NULL;
#endif
#endif
   memset(&mercury_layer_stats,0,sizeof(mercury_layer_stats));
   mercury_layer_memory=0;
#ifdef MERCURYGX2_GRAPHICS36
   MercuryMemoryPass(0);
#endif
#ifdef MERCURYGX2_SOURCE_CACHE
   memset(mercury_layer_versions,0,sizeof(mercury_layer_versions));
#endif
#ifdef MERCURYGX2_TILE_LINKS
   MercuryLinkReset();
#endif
#ifdef MERCURYGX2_RENDERER26
   mercury_line_generation=mercury_line_serial=mercury_line_height=0;
   mercury_layer_ready=NULL;
#endif
}
static int MercuryLayerInputsBuildBody(vdp2draw_struct *info,screeninfo_struct *screen,
   const clipping_struct *clip,const u32 *window_addr,Vdp2 *regs,Vdp2 *lines) {
   if(vdp2height>256 || info->titan_which_layer<0 || info->titan_which_layer>=5)return 0;
   if(info->LoadLineParams!=(void (*)(void *,void *,int,Vdp2 *))LoadLineParamsNBG0 &&
      info->LoadLineParams!=(void (*)(void *,void *,int,Vdp2 *))LoadLineParamsNBG1 &&
      info->LoadLineParams!=(void (*)(void *,void *,int,Vdp2 *))LoadLineParamsNBG2 &&
      info->LoadLineParams!=(void (*)(void *,void *,int,Vdp2 *))LoadLineParamsNBG3)return 0;
   MercuryLayerInputs *p=&mercury_layer_pending;
   memset(p,0,offsetof(MercuryLayerInputs,run));p->initial=*info;p->screen=*screen;
   memcpy(p->clip,clip,sizeof(p->clip));memcpy(p->window_addr,window_addr,sizeof(p->window_addr));
   p->width=vdp2width;p->height=vdp2height;p->vrsize=regs->VRSIZE;
   p->priority_mode=regs->SFPRMD&0x3ff;p->color_mode=Vdp2Internal.ColorMode;
#ifdef MERCURYGX2_RENDERER26
   mercury_layer_ready=NULL;
   if((info->mapwh!=0 && info->mapwh!=2) ||
      (info->PlaneAddr!=(void FASTCALL (*)(void *,int,Vdp2 *))Vdp2NBG0PlaneAddr &&
       info->PlaneAddr!=(void FASTCALL (*)(void *,int,Vdp2 *))Vdp2NBG1PlaneAddr &&
       info->PlaneAddr!=(void FASTCALL (*)(void *,int,Vdp2 *))Vdp2NBG2PlaneAddr &&
       info->PlaneAddr!=(void FASTCALL (*)(void *,int,Vdp2 *))Vdp2NBG3PlaneAddr))return 0;
   uint64_t generation=MercuryLineGeneration(lines);
   MercuryRetainedLayer *previous=mercury_retained+info->titan_which_layer;
   if(previous->valid && previous->prepared_generation==generation &&
      !memcmp(&previous->inputs,p,offsetof(MercuryLayerInputs,runs))) {
      mercury_layer_ready=&previous->inputs;
      ++mercury_layer_stats.prepare_hits;mercury_layer_stats.key_states+=previous->inputs.runs;return 1;
   }
#endif
   for(int y=0;y<vdp2height;++y) {
#ifdef MERCURYGX2_TILE_LINKS
      if(y<=270 && mercury_line_repeat[y] && p->runs) {p->run[p->runs-1].end=y+1;continue;}
#endif
      // Still execute every audited callback on private initial copies. Only
      // identical complete outputs share storage; no dependency projection.
      vdp2draw_struct draw=*info;screeninfo_struct scan=*screen;
      info->LoadLineParams(&draw,&scan,y,lines);
#ifdef MERCURYGX2_RENDERER26
      ++mercury_layer_stats.line_callbacks;
#endif
      MercuryLayerRun *r=p->runs?p->run+p->runs-1:NULL;
      if(!r || memcmp(&r->draw,&draw,sizeof(draw)) || memcmp(&r->screen,&scan,sizeof(scan))) {
         r=p->run+p->runs++;memset(r,0,sizeof(*r));r->draw=draw;r->screen=scan;
      }
      r->end=y+1;
   }
   mercury_layer_stats.key_states+=p->runs;
#ifdef MERCURYGX2_RENDERER26
   mercury_layer_ready=p;
#endif
   return 1;
}
static int MercuryLayerInputsBuild(vdp2draw_struct *info,screeninfo_struct *screen,
   const clipping_struct *clip,const u32 *window_addr,Vdp2 *regs,Vdp2 *lines) {
   MGX_VIDEO_START(prepare_start);
   int result=MercuryLayerInputsBuildBody(info,screen,clip,window_addr,regs,lines);
   MGX_VIDEO_END(MGX_VIDEO_PREPARE,prepare_start);return result;
}
static size_t MercuryLayerInputBytes(const MercuryLayerInputs *p) {
   return offsetof(MercuryLayerInputs,run)+p->runs*sizeof(MercuryLayerRun);
}
static uint64_t MercuryLayerMemory(const u8 *ram,const u8 *cram) {
#ifdef MERCURYGX2_GRAPHICS36
   if(mercury_memory_pass && mercury_memory_seen && ram==mercury_memory_ram && cram==mercury_memory_cram)return mercury_layer_memory;
   mercury_memory_ram=ram;mercury_memory_cram=cram;mercury_memory_seen=1;
#endif
   MGX_VIDEO_START(memory_start);
#ifdef MERCURYGX2_SOURCE_CACHE
   int changed=mgx_version_snapshot(mercury_layer_versions,mercury_layer_ram_versions,
      sizeof(mercury_layer_ram_versions)/sizeof(uint32_t),mgx_memory_observer_domain(MGX_MEM_VDP2),
      ram,mercury_layer_ram,sizeof(mercury_layer_ram),&mercury_layer_stats.compared_bytes);
   changed|=mgx_version_snapshot(mercury_layer_versions+1,mercury_layer_cram_versions,
      sizeof(mercury_layer_cram_versions)/sizeof(uint32_t),mgx_memory_observer_domain(MGX_MEM_CRAM),
      cram,mercury_layer_cram,sizeof(mercury_layer_cram),&mercury_layer_stats.compared_bytes);
   if(!mercury_layer_memory || changed) {
      if(!++mercury_layer_memory) {
         for(unsigned i=0;i<5;++i)mercury_retained[i].valid=0;
         mercury_layer_memory=1;
      }
      ++mercury_layer_stats.memory_updates;
   }
#elif defined(MERCURYGX2_TILE_LINKS)
   int changed=0;
#ifndef MERCURYGX2_VRAM_TRACK
   mercury_layer_stats.compared_bytes+=sizeof(mercury_layer_ram)+sizeof(mercury_layer_cram);
#endif
   // A wrapped clock could make an old link look current: drop them all first.
   if(!++mercury_page_clock) {MercuryLinkReset();mercury_page_clock=1;}
#ifdef MERCURYGX2_VRAM_TRACK
   int vram_all=!mercury_vram_track || mercury_vram_full || ram!=Vdp2Ram;
   if(mercury_vram_track && !vram_all && ++mercury_vram_passes%MERCURY_VRAM_AUDIT==0) {vram_all=1;++mercury_vram_audits;}
#ifdef MERCURYGX2_VRAM_TRACK_VERIFY
   vram_all=1; /* host-only: audit every pass and stop at the first unmarked change */
#endif
   mercury_vram_full=0;
#endif
   for(unsigned page=0;page<sizeof(mercury_ram_gen)/sizeof(mercury_ram_gen[0]);++page) {
      const size_t offset=(size_t)page*MERCURY_RAM_PAGE;
#ifdef MERCURYGX2_VRAM_TRACK
      const int marked=(mercury_vram_dirty[page>>5]>>(page&31))&1;
      if(!marked && !vram_all)continue;
      ++mercury_vram_pages;
#endif
      if(memcmp(mercury_layer_ram+offset,ram+offset,MERCURY_RAM_PAGE)) {
#ifdef MERCURYGX2_VRAM_TRACK
         if(!marked && mercury_vram_track && ram==Vdp2Ram && mercury_layer_memory) {
            ++mercury_vram_missed;mercury_vram_track=0; /* still handled correctly below */
#ifdef MERCURYGX2_VRAM_TRACK_VERIFY
            fprintf(stderr,"VRAM TRACK VERIFY unmarked change page=%u\n",page);abort();
#endif
         }
#endif
         memcpy(mercury_layer_ram+offset,ram+offset,MERCURY_RAM_PAGE);
         mercury_ram_gen[page]=mercury_page_clock;changed=1;MercuryLinkPageChanged();
      }
   }
#ifdef MERCURYGX2_VRAM_TRACK
   if(ram==Vdp2Ram)memset(mercury_vram_dirty,0,sizeof(mercury_vram_dirty)); /* this pass accounted for them */
#endif
   for(unsigned page=0;page<sizeof(mercury_cram_gen)/sizeof(mercury_cram_gen[0]);++page) {
      const size_t offset=(size_t)page*MERCURY_CRAM_PAGE;
      if(memcmp(mercury_layer_cram+offset,cram+offset,MERCURY_CRAM_PAGE)) {
         memcpy(mercury_layer_cram+offset,cram+offset,MERCURY_CRAM_PAGE);
         mercury_cram_gen[page]=mercury_cram_latest=mercury_page_clock;changed=1;MercuryLinkPageChanged();
      }
   }
   if(!mercury_layer_memory || changed) {
      if(!++mercury_layer_memory) { // invalidate all tokens before generation reuse
         for(unsigned i=0;i<5;++i)mercury_retained[i].valid=0;
         mercury_layer_memory=1;
      }
      ++mercury_layer_stats.memory_updates;
   }
#else
   mercury_layer_stats.compared_bytes+=sizeof(mercury_layer_ram)+sizeof(mercury_layer_cram);
   if(!mercury_layer_memory || memcmp(mercury_layer_ram,ram,sizeof(mercury_layer_ram)) ||
      memcmp(mercury_layer_cram,cram,sizeof(mercury_layer_cram))) {
      if(!++mercury_layer_memory) { // invalidate all tokens before generation reuse
         for(unsigned i=0;i<5;++i)mercury_retained[i].valid=0;
         mercury_layer_memory=1;
      }
      memcpy(mercury_layer_ram,ram,sizeof(mercury_layer_ram));
      memcpy(mercury_layer_cram,cram,sizeof(mercury_layer_cram));
      ++mercury_layer_stats.memory_updates;
   }
#endif
   MGX_VIDEO_END(MGX_VIDEO_MEMORY,memory_start);
   return mercury_layer_memory;
}
static int MercuryLayerReuse(unsigned layer,const u8 *ram,const u8 *cram) {
   MercuryRetainedLayer *entry=mercury_retained+layer;++mercury_layer_stats.attempts;
#ifdef MERCURYGX2_RENDERER26
   const MercuryLayerInputs *pending=mercury_layer_ready;
#else
   const MercuryLayerInputs *pending=&mercury_layer_pending;
#endif
   if(!entry->valid || !mgx_comp_layer_revision(layer) ||
      entry->inputs.runs!=pending->runs ||
      memcmp(&entry->inputs,pending,MercuryLayerInputBytes(pending)))return 0;
   uint64_t memory=MercuryLayerMemory(ram,cram);
   if(!entry->valid || entry->memory!=memory)return 0;
   if(!mgx_comp_reuse_layer(layer,entry->revision,entry->priorities))return 0;
   if(entry->inputs.initial.wctl&0x8a)mgx_comp_window_account(entry->window_quads);
   ++mercury_layer_stats.hits;return 1;
}
static void MercuryLayerCapture(unsigned layer,const u8 *ram,const u8 *cram,unsigned priorities,unsigned window_quads) {
   MercuryRetainedLayer *entry=mercury_retained+layer;
   entry->valid=0;entry->revision=mgx_comp_layer_revision(layer);
   if(!entry->revision)return;
#ifdef MERCURYGX2_RENDERER26
   if(mercury_layer_ready!=&entry->inputs)memcpy(&entry->inputs,mercury_layer_ready,MercuryLayerInputBytes(mercury_layer_ready));
   entry->prepared_generation=mercury_line_generation;
#else
   memcpy(&entry->inputs,&mercury_layer_pending,MercuryLayerInputBytes(&mercury_layer_pending));
#endif
   entry->memory=MercuryLayerMemory(ram,cram);
   entry->priorities=priorities;entry->window_quads=window_quads;entry->valid=1;++mercury_layer_stats.captures;
}
#if defined(MERCURYGX2_RENDERER26) && defined(MERCURYGX2_JIT_TEST_VM)
/* Host-only differential oracle: compare COMPLETE callback destinations after
 * changing fields that tile mapping owns between prepared-line invocations. */
unsigned mgx_test_prepared_callbacks(void) {
   static Vdp2 lines[256];unsigned cases=0;
   void (*callbacks[4])(void *,void *,int,Vdp2 *)={
      (void (*)(void *,void *,int,Vdp2 *))LoadLineParamsNBG0,(void (*)(void *,void *,int,Vdp2 *))LoadLineParamsNBG1,
      (void (*)(void *,void *,int,Vdp2 *))LoadLineParamsNBG2,(void (*)(void *,void *,int,Vdp2 *))LoadLineParamsNBG3};
   void FASTCALL (*planes[4])(void *,int,Vdp2 *)={
      (void FASTCALL (*)(void *,int,Vdp2 *))Vdp2NBG0PlaneAddr,(void FASTCALL (*)(void *,int,Vdp2 *))Vdp2NBG1PlaneAddr,
      (void FASTCALL (*)(void *,int,Vdp2 *))Vdp2NBG2PlaneAddr,(void FASTCALL (*)(void *,int,Vdp2 *))Vdp2NBG3PlaneAddr};
   for(unsigned layer=0;layer<4;++layer)for(unsigned pattern=0;pattern<64;++pattern) {
      MercuryLayerReset();vdp2draw_struct initial={0};screeninfo_struct screen={0};
      initial.mapwh=pattern&32?0:2;initial.isbitmap=initial.mapwh==0;initial.planeh=1+(pattern&1);initial.planew=1+((pattern>>1)&1);
      initial.patternwh=1+((pattern>>2)&1);initial.patterndatasize=1+((pattern>>3)&1);
      initial.LoadLineParams=callbacks[layer];initial.PlaneAddr=planes[layer];initial.titan_which_layer=layer;
      initial.PostPixelFetchCalc=DoNothing;initial.cor=3;initial.cog=5;initial.cob=7;
      for(int y=0;y<vdp2height;++y) {
         u8 *bytes=(u8 *)(lines+y);for(unsigned i=0;i<sizeof(Vdp2);++i)bytes[i]=(u8)(pattern*23+y*17+i*31);
         lines[y].CLOFEN=pattern&1?15:(y/7)%2?15:0;
      }
      clipping_struct clip[2]={{0}};u32 addresses[2]={0};
      if(!MercuryLayerInputsBuild(&initial,&screen,clip,addresses,lines,lines))return 0;
      for(int y=0;y<vdp2height;++y) {
         vdp2draw_struct a=initial,b;screeninfo_struct sa=screen,sb;
         a.charaddr=0x8000+y*32;a.priority=y&7;a.flipfunction=y&3;
         a.cor=y*3;a.cog=y*7;a.cob=y*11;a.addr=0x12345678;a.enable=0xa5;
         a.specialfunction=1;a.paladdr=0x321;a.cellw=512;b=a;
         for(unsigned i=0;i<16;++i)sa.planetbl[i]=y*123+i*77;
         sb=sa;callbacks[layer](&a,&sa,y,lines);MercuryPreparedLine(&b,&sb,y,lines);
         if(memcmp(&a,&b,sizeof(a)) || memcmp(&sa,&sb,sizeof(sa)))return 0;
         ++cases;
      }
   }
   MercuryLayerReset();return cases;
}
#endif
