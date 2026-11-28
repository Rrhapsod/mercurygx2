// SPDX-License-Identifier: GPL-2.0-only
/* Compare actual LoadLineParams results, not unrelated register snapshots.
 * These core callbacks only mutate the supplied draw/screen structures. Peek
 * on private copies, preserving per-line color, enable, priority and map state.
 * Window table cursors advance only for rows which were actually accepted. */
#include "core/integration/vdp_bands.h"
static MgxBandStats mercury_band_stats;
void mgx_vdp_bands_stats(MgxBandStats *out) {if(out)*out=mercury_band_stats;}
void mgx_vdp_bands_reset(void) {memset(&mercury_band_stats,0,sizeof(mercury_band_stats));}
#ifdef MERCURYGX2_RENDER_CACHE
#include "vdp_layer_cache.inc"
#endif
#ifdef MERCURYGX2_TILE_LINKS
#include "vdp_tile_links.inc"
#endif
#ifdef MERCURYGX2_CELL_MEMO
#include "vdp_cell_memo.inc"
#endif
/* Why a VDP2 scroll layer stayed on the CPU, first reason that applies
 * (diagnostic counters, always on; logged with VDP2_REJECTS): 0 zoom,
 * 1 mosaic, 2 line scroll mode, 3 vertical cell scroll, 4 special priority,
 * 5 window, 6 interlace, 7 VRAM cycle pattern, 8 >256 colors, 9 color
 * calculation, 10 line scroll table, 11 GPU begin, 12 tile/quad/finish. */
uint64_t mgx_vdp2_reject[13];
static int MercuryGpuReject(unsigned why) {++mgx_vdp2_reject[why];return 0;}
static int MercuryGpuScroll(vdp2draw_struct *original,Vdp2 *lines,Vdp2 *regs,u8 *ram,u8 *cram)
{
#ifdef MERCURYGX2_RENDERER26
   mercury_layer_ready=NULL;
#endif
   vdp2draw_struct work=*original,*info=&work;screeninfo_struct screen={0};
   MgxBandStats count={0};
   clipping_struct clip[2]={{0}};u32 window_addr[2]={0};
   const int tagged=mgx_comp_active();unsigned priorities=0,window_quads=0;
#ifdef MERCURYGX2_RENDER_CACHE
   int can_retain=0;
#endif
   int j,i,output_y=0;unsigned stride;const u8 *pixels;
#ifdef MERCURYGX2_TILE_LINKS
   unsigned link_sig=0;
#endif
#ifdef MERCURYGX2_CELL_MEMO
   MercuryMemoTable *memo_table=NULL,*memo=NULL;
#endif
#ifdef MERCURYGX2_RENDERER26
   u16 scroll_x[256]={0};
   const int line_unsupported=info->islinescroll!=0 && info->islinescroll!=1;
#else
   const int line_unsupported=info->islinescroll;
#endif
   if(info->coordincx!=1 || info->coordincy!=1)return MercuryGpuReject(0);
   if(info->mosaicxmask!=1 || info->mosaicymask!=1)return MercuryGpuReject(1);
   if(line_unsupported)return MercuryGpuReject(2);
   if(info->isverticalscroll)return MercuryGpuReject(3);
   if(info->specialprimode>1 || (info->specialprimode && !tagged))return MercuryGpuReject(4);
   if((info->wctl&0x20) || ((regs->WCTLD>>8)&0xaa))return MercuryGpuReject(5);
   if(vdp2_interlace)return MercuryGpuReject(6);
   if(bad_cycle_setting[info->titan_which_layer])return MercuryGpuReject(7);
   if(info->colornumber>4)return MercuryGpuReject(8);
   if(info->PostPixelFetchCalc!=DoNothing && info->PostPixelFetchCalc!=DoColorOffset)return MercuryGpuReject(9);
#ifdef MERCURYGX2_RENDERER26
   if(info->islinescroll) {
      if(vdp2height>256 || !info->lineinc)return MercuryGpuReject(10);
      u32 cursor=info->linescrolltbl;
      for(int y=0;y<vdp2height;++y) {
         if(cursor>0x7fffc)return MercuryGpuReject(10);
         scroll_x[y]=(T1ReadLong(ram,cursor)>>16)&0x7ff;
         // Preserve this core's exact interval behavior, including row0.
         if(y && (y+1)%info->lineinc==0)cursor+=4;
      }
   }
#endif
   MercuryTilePalette(cram);SetupScreenVars(info,&screen,info->PlaneAddr,regs);
   ReadWindowData(info->wctl,clip,regs);
   ReadLineWindowData(&info->islinewindow,info->wctl,&window_addr[0],&window_addr[1],regs);
#ifdef MERCURYGX2_RENDER_CACHE
   if(tagged && mgx_comp_layer_revision(original->titan_which_layer)) {
      can_retain=MercuryLayerInputsBuild(info,&screen,clip,window_addr,regs,lines);
      if(can_retain && MercuryLayerReuse(original->titan_which_layer,ram,cram)) {
         mercury_deferred_info[original->titan_which_layer]=*original;return 1;
      }
   }
#endif
   MGX_VIDEO_START(gpu_begin_start);
#ifdef MERCURYGX2_GPU_PIPELINE
   if(!mgx_vdp_gpu_begin_layer(vdp2width,vdp2height,original->titan_which_layer))return MercuryGpuReject(11);
#else
   if(!mgx_vdp_gpu_begin(vdp2width,vdp2height,NULL,0))return MercuryGpuReject(11);
#endif
   MGX_VIDEO_END(MGX_VIDEO_LAYER_GPU,gpu_begin_start);
   MGX_VIDEO_START(build_start);
#ifdef MERCURYGX2_TILE_LINKS
   // Stamp the pages against this pass's bytes before any link is followed or
   // made. Within the planning pass this is the one comparison all layers share.
   MercuryLayerMemory(ram,cram);
#ifdef MERCURYGX2_CELL_MEMO
   memo_table=MercuryMemoBegin(original->titan_which_layer);
#endif
#else
   memset(mercury_tile_slots,0xff,sizeof(mercury_tile_slots));
#endif
   for(j=0;j<vdp2height;) {
      int rows=1,source_y=(info->y+j)&screen.ymask;
      int cuts[6]={0,vdp2width},cut_count=2,visible[5][2],visible_count=0;
      ReadLineWindowClip(info->islinewindow,clip,&window_addr[0],&window_addr[1],ram,regs);
#ifdef MERCURYGX2_RENDERER26
      MercuryPreparedLine(info,&screen,j,lines);
#else
      info->LoadLineParams(info,&screen,j,lines);
#endif
      if(info->specialprimode!=original->specialprimode || info->specialprimode>1 || (info->specialprimode && !tagged))goto unsupported;
      if(!info->enable) {++j;continue;}
      {
         int limit=MIN(8-(source_y&7),MIN(vdp2height-j,270-j));
         // Static vertical edges also bound a line-window run: equal horizontal
         // clips do not imply equal inside/outside visibility across an edge.
         for(int w=0;w<2;++w)if(info->wctl&(w?8:2)) {
            int edge[2]={clip[w].ystart,clip[w].yend+1};
            for(int e=0;e<2;++e)if(edge[e]>j && edge[e]<j+limit)limit=edge[e]-j;
         }
#ifdef MERCURYGX2_PLAN_RUNS
         // The prepared run already compared complete callback results.
         // Skip repeated copies/lookahead only when no independent line data
         // can split it. Keep tile/vertical edges and test the next run normally.
         if(!info->islinewindow && !info->islinescroll) {
            unsigned end=MercuryPreparedRunEnd(j);
            int proven=MIN(limit,(int)end-j);
            if(proven>rows) {count.prepared_rows+=proven-rows;rows=proven;}
         }
#endif
         while(rows<limit) {
#ifdef MERCURYGX2_RENDERER26
            if(scroll_x[j+rows]!=scroll_x[j]) {++count.state_splits;break;}
#endif
            vdp2draw_struct next=*info;screeninfo_struct next_screen=screen;
            clipping_struct next_clip[2];u32 next_addr[2]={window_addr[0],window_addr[1]};
            memcpy(next_clip,clip,sizeof(next_clip));
#ifdef MERCURYGX2_RENDERER26
            MercuryPreparedLine(&next,&next_screen,j+rows,lines);
#else
            info->LoadLineParams(&next,&next_screen,j+rows,lines);
#endif
            if(memcmp(info,&next,sizeof(next)) || memcmp(&screen,&next_screen,sizeof(screen))) {++count.state_splits;break;}
            ReadLineWindowClip(info->islinewindow,next_clip,&next_addr[0],&next_addr[1],ram,regs);
            if(memcmp(clip,next_clip,sizeof(next_clip))) {++count.window_splits;break;}
            window_addr[0]=next_addr[0];window_addr[1]=next_addr[1];++rows;
         }
      }
      ++count.bands;count.lines+=rows;count.merged_rows+=rows-1;
#ifdef MERCURYGX2_TILE_LINKS
      link_sig=MercuryLinkSig(info); // the mapper below never changes these fields
#endif
#ifdef MERCURYGX2_CELL_MEMO
      memo=MercuryMemoBand(memo_table,info,&screen,original,tagged,regs);
#endif
      for(int w=0;w<2;++w)if(info->wctl&(w?8:2)) {
         int xedge[2]={clip[w].xstart,clip[w].xend+1};
         for(int e=0;e<2;++e)if(xedge[e]>0 && xedge[e]<vdp2width)cuts[cut_count++]=xedge[e];
      }
      for(int a=1;a<cut_count;++a)for(int b=a;b>0 && cuts[b]<cuts[b-1];--b) {int t=cuts[b];cuts[b]=cuts[b-1];cuts[b-1]=t;}
      for(int a=0;a+1<cut_count;++a)if(cuts[a]<cuts[a+1] && TestBothWindow(info->wctl,clip,cuts[a],j)) {
         visible[visible_count][0]=cuts[a];visible[visible_count++][1]=cuts[a+1];
      }
      if(visible_count)for(i=0;i<vdp2width;) {
         int world_x=(info->x+i)&screen.xmask,x=world_x,y=source_y;
#ifdef MERCURYGX2_RENDERER26
         int base_x=world_x;
         if(scroll_x[j])world_x=x=(world_x+scroll_x[j])&0x3ff;
#endif
         int span=MIN(8-(world_x&7),vdp2width-i),sx,sy,flip=0,slot;
#ifdef MERCURYGX2_RENDERER26
         // The CPU masks base X BEFORE adding a nonzero line offset. A bitmap
         // narrower than1024 may wrap in the middle of the shifted source tile.
         if(scroll_x[j])span=MIN(span,screen.xmask+1-base_x);
#endif
#ifndef MERCURYGX2_TILE_LINKS
         unsigned hash=2166136261u,k;MercuryTileKey key;
#endif
#ifdef MERCURYGX2_CELL_MEMO
         // x,y here are the plane coordinates the mapper receives.
         unsigned tile_flip=0,tile_mask=0;uint64_t tile_serial=0;u32 cell_pos=0;
         MercuryMemoCell *cell=memo?MercuryMemoCellAt(memo,x,y,&cell_pos):NULL;
         if(cell && cell->epoch==memo->epoch && cell->pos==cell_pos &&
#ifdef MERCURYGX2_CELL_PAGES
            MercuryMemoCellValid(cell,ram) &&
#endif
            mgx_vdp_gpu_link_hit(cell->slot,cell->serial)) {
            const int wx=x,wy=y;
            slot=cell->slot;tile_flip=cell->flip;priorities|=cell->mask;++mercury_tile_stats.memo_hits;
            // Both cell sizes leave the same low bits: mirrored inside the 8x8 block.
            x=(tile_flip&1)?7-(wx&7):(wx&7);y=(tile_flip&2)?7-(wy&7):(wy&7);flip=(int)(tile_flip&1);sx=sy=0;
#ifdef MERCURYGX2_CELL_MEMO_VERIFY
            {  // Host-only differential check: the original path on private copies.
               vdp2draw_struct vi=*info;screeninfo_struct vs=screen;int vx=wx,vy=wy;unsigned vp=0,vm=0;uint64_t vserial=0;
               if(!vi.isbitmap) {vs.oldcellcheck=-1;Vdp2MapCalcXY(&vi,&vx,&vy,&vs,regs,ram,0);}
               const int vslot=MercuryLinkedTile(&vi,original,vx&~7,vy&~7,link_sig,tagged,regs,ram,cram,&vp,&vserial,&vm);
               if(vslot!=slot || (vx&7)!=x || (vy&7)!=y || (vi.isbitmap?0u:(unsigned)(vi.flipfunction&3))!=tile_flip || vm!=cell->mask) {
                  fprintf(stderr,"CELL MEMO VERIFY mismatch layer=%d line=%d x=%d slot=%d/%d u=%d/%d v=%d/%d flip=%u/%u mask=%u/%u\n",
                     original->titan_which_layer,j,i,slot,vslot,x,vx&7,y,vy&7,tile_flip,(unsigned)(vi.flipfunction&3),(unsigned)cell->mask,vm);
                  abort();
               }
            }
#endif
         } else {
            if(memo && !info->isbitmap)screen.oldcellcheck=-1; // every evaluation decodes its own pattern name
            if(!info->isbitmap) {Vdp2MapCalcXY(info,&x,&y,&screen,regs,ram,0);flip=info->flipfunction&1;tile_flip=(unsigned)(info->flipfunction&3);}
            sx=x&~7;sy=y&~7;
            slot=MercuryLinkedTile(info,original,sx,sy,link_sig,tagged,regs,ram,cram,&priorities,&tile_serial,&tile_mask);
            if(slot<0)goto unsupported;
            if(cell) {++mercury_tile_stats.memo_misses;MercuryMemoStore(memo,cell,cell_pos,info,sx,sy,slot,tile_serial,tile_flip,tile_mask,ram);}
         }
#else
         if(!info->isbitmap) {Vdp2MapCalcXY(info,&x,&y,&screen,regs,ram,0);flip=info->flipfunction&1;}
         sx=x&~7;sy=y&~7;
#ifdef MERCURYGX2_TILE_LINKS
         slot=MercuryLinkedTile(info,original,sx,sy,link_sig,tagged,regs,ram,cram,&priorities,NULL,NULL);
         if(slot<0)goto unsupported;
#else
         key=(MercuryTileKey){{info->charaddr,info->paladdr,sx,sy,info->cor,info->cog,info->cob,
            info->PostPixelFetchCalc==DoColorOffset,info->specialcolorfunction,info->specialfunction,info->priority}};
         for(k=0;k<11;++k)hash=(hash^(unsigned)key.a[k])*16777619u;
#ifdef MERCURYGX2_GPU_PIPELINE
         const unsigned content_key=hash;
#endif
         hash&=MGX_GPU_TILES*2-1;
         while(mercury_tile_slots[hash]>=0 && memcmp(&mercury_tile_keys[hash],&key,sizeof(key)))hash=(hash+1)&(MGX_GPU_TILES*2-1);
         slot=mercury_tile_slots[hash];
         if(slot<0) {
            const u32 *tile=MercuryDecoded(info,sx,sy,&key,ram,cram);u8 encoded[256];
            if(tagged) {
               if(info->priority<0 || info->priority>7)goto unsupported;
               memcpy(encoded,tile,sizeof(encoded));
               for(k=0;k<64;++k) {
                  u32 color;memcpy(&color,encoded+k*4,4);
                  if(!color)continue;
                  if(encoded[k*4+3]!=63)goto unsupported;
                  if(!info->priority)memset(encoded+k*4,0,4);
                  else {
                     unsigned priority=(regs->SFPRMD&0x3ff)?info->priority:original->priority;
                     encoded[k*4+3]=priority+1;priorities|=1u<<priority;
                  }
               }
            }
#ifdef MERCURYGX2_GPU_PIPELINE
            slot=mgx_vdp_gpu_cached_tile(tagged?encoded:(const u8 *)tile,content_key);
#else
            slot=mgx_vdp_gpu_tile(tagged?encoded:(const u8 *)tile);
#endif
            if(slot<0)goto unsupported;
            mercury_tile_keys[hash]=key;mercury_tile_slots[hash]=slot;
         }
#endif
#endif
         for(int a=0;a<visible_count;++a) {
            int left=MAX(i,visible[a][0]),right=MIN(i+span,visible[a][1]);
            if(right>left) {
#ifdef MERCURYGX2_CELL_MEMO
               int vf=(tile_flip&2)!=0,dx=flip?-1:1; // of THIS tile: a memo hit leaves info untouched
#else
               int vf=!info->isbitmap && (info->flipfunction&2),dx=flip?-1:1;
#endif
               if(!mgx_vdp_gpu_quad(slot,left,output_y,right-left,rows,
                  (x&7)+(flip?1:0)+(left-i)*dx,(y&7)+(vf?1:0),dx*(right-left),vf?-rows:rows))goto unsupported;
               if(info->wctl&0x8a)++window_quads;
            }
         }
         i+=span;
      }
      output_y+=rows;j+=rows;
   }
   MGX_VIDEO_END(MGX_VIDEO_LAYER_BUILD,build_start);
   if(tagged) {
      MGX_VIDEO_START(gpu_finish_start);
      if(!mgx_comp_finish_priority_layer(original->titan_which_layer,priorities))goto unsupported;
      MGX_VIDEO_END(MGX_VIDEO_LAYER_GPU,gpu_finish_start);
      mercury_deferred_info[original->titan_which_layer]=*original;
#ifdef MERCURYGX2_RENDER_CACHE
      if(can_retain)MercuryLayerCapture(original->titan_which_layer,ram,cram,priorities,window_quads);
#endif
      if(info->wctl&0x8a)mgx_comp_window_account(window_quads);
      goto completed;
   }
   pixels=mgx_vdp_gpu_finish(&stride);if(!pixels)goto unsupported;
   if(!TitanPutLayerRGBA(pixels,stride,vdp2width,vdp2height,original))goto unsupported;
completed:
#ifdef MERCURYGX2_RENDERER26
   if(original->islinescroll)++mercury_band_stats.horizontal_layers;
#endif
   ++mercury_band_stats.layers;mercury_band_stats.lines+=count.lines;
   mercury_band_stats.bands+=count.bands;mercury_band_stats.merged_rows+=count.merged_rows;
   mercury_band_stats.state_splits+=count.state_splits;mercury_band_stats.window_splits+=count.window_splits;
#ifdef MERCURYGX2_PLAN_RUNS
   mercury_band_stats.prepared_rows+=count.prepared_rows;
#endif
   return 1;
unsupported:
   mgx_vdp_gpu_abort();return MercuryGpuReject(12);
}
