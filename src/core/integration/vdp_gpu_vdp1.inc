// SPDX-License-Identifier: GPL-2.0-only
/* Included after the original VDP1 texel/clip/line helpers. CPU preserves
 * Saturn's exact Bresenham coverage, clipping and end-code semantics; GX2
 * fills spans and sprites in a raw framebuffer mirror. Join/read back before
 * any unsupported CPU draw, CPU framebuffer IO, swap, erase, resize or deinit.
 * No asynchronous guest-visible framebuffer ownership is allowed.
 */
#if defined(MERCURYGX2_ACCELERATED) && !defined(MERCURYGX2_GPU_BATCHED)
static u8 mercury_vdp1_base[1024*512*4];
static u8 mercury_sprite_decode[512*256*4];
static u8 *mercury_vdp1_cpu;
static int mercury_vdp1_w,mercury_vdp1_h,mercury_vdp1_bpp;
static int mercury_solid_slot=-1;
static u16 mercury_solid_color;
static u8 mercury_cpu_dirty[1024*512],mercury_dirty_tiles[128*64];
static unsigned mercury_dirty_count;
static void MercuryGpuMarkXY(int x,int y) {
   unsigned tile;
   if(!mercury_vdp1_cpu)return;
   mercury_cpu_dirty[y*mercury_vdp1_w+x]=1;
   tile=(y>>3)*((mercury_vdp1_w+7)>>3)+(x>>3);
   if(!mercury_dirty_tiles[tile]) {mercury_dirty_tiles[tile]=1;++mercury_dirty_count;}
}
/* Write-only software effects (e.g. Gouraud replace) do not require a GPU
 * readback. Upload only their written pixels, in order, before the next GPU
 * primitive. Read/modify/write effects still force a full join first. */
static void MercuryGpuOverlay(void) {
   unsigned tx,ty,columns=(mercury_vdp1_w+7)>>3;
   if(!mercury_vdp1_cpu || !mercury_dirty_count)return;
   for(ty=0;ty<(unsigned)mercury_vdp1_h;ty+=8)for(tx=0;tx<(unsigned)mercury_vdp1_w;tx+=8) {
      u8 tile[256]={0};unsigned x,y;int slot;
      if(!mercury_dirty_tiles[(ty>>3)*columns+(tx>>3)])continue;
      for(y=0;y<8 && ty+y<(unsigned)mercury_vdp1_h;++y)
         for(x=0;x<8 && tx+x<(unsigned)mercury_vdp1_w;++x) {
            unsigned pos=(ty+y)*mercury_vdp1_w+tx+x;
            if(mercury_cpu_dirty[pos]) {
               unsigned v=mercury_vdp1_bpp==2?((u16 *)mercury_vdp1_cpu)[pos]:mercury_vdp1_cpu[pos];
               tile[(y*8+x)*4]=v;tile[(y*8+x)*4+1]=v>>8;tile[(y*8+x)*4+3]=255;
            }
         }
      slot=mgx_vdp_gpu_tile(tile);
      if(slot<0 || !mgx_vdp_gpu_quad(slot,tx,ty,MIN(8,mercury_vdp1_w-tx),MIN(8,mercury_vdp1_h-ty),0,0,
         MIN(8,mercury_vdp1_w-tx),MIN(8,mercury_vdp1_h-ty)))YuiErrorMsg("VDP1 GPU overlay capacity invariant failed");
   }
   memset(mercury_cpu_dirty,0,sizeof(mercury_cpu_dirty));
   memset(mercury_dirty_tiles,0,sizeof(mercury_dirty_tiles));mercury_dirty_count=0;
}
static void MercuryGpuCpuBarrier(Vdp1 *regs,vdp1cmd_struct *cmd) {
   if(!mercury_vdp1_cpu)return;
   if(regs->systemclipX2>=vdp1width || regs->systemclipY2>=vdp1height || vdp1interlace!=1 || (vdp1pixelsize==2 && ((cmd->CMDPMOD&0x8000) ||
      (cmd->CMDPMOD&7)==1 || (cmd->CMDPMOD&7)==3)) ||
      !mgx_vdp_gpu_room(((vdp1width+7)>>3)*((vdp1height+7)>>3),((vdp1width+7)>>3)*((vdp1height+7)>>3)))
      MercuryGpuVdp1Flush();
}
static void MercuryGpuVdp1Flush(void)
{
   unsigned stride;int x,y;const u8 *p;
   if(!mercury_vdp1_cpu)return;
   MercuryGpuOverlay();
   p=mgx_vdp_gpu_finish(&stride);
   if(!p) {YuiErrorMsg("VDP1 GPU synchronization failed");mgx_vdp_gpu_abort();}
   else for(y=0;y<mercury_vdp1_h;++y)for(x=0;x<mercury_vdp1_w;++x) {
      const u8 *v=p+(size_t)y*stride+x*4;
      if(mercury_vdp1_bpp==2)((u16 *)mercury_vdp1_cpu)[y*mercury_vdp1_w+x]=v[0]|(v[1]<<8);
      else mercury_vdp1_cpu[y*mercury_vdp1_w+x]=v[0];
   }
   mercury_vdp1_cpu=NULL;mercury_solid_slot=-1;
}
static int MercuryGpuVdp1Begin(u8 *cpu,unsigned tiles,unsigned quads)
{
   int x,y;
   if(!mgx_vdp_gpu_ready())return 0;
   MercuryGpuOverlay();
   if(mercury_vdp1_cpu && !mgx_vdp_gpu_room(tiles,quads))MercuryGpuVdp1Flush();
   if(mercury_vdp1_cpu)return mercury_vdp1_cpu==cpu;
   if(vdp1interlace!=1 || vdp1width<1 || vdp1width>1024 || vdp1height<1 || vdp1height>512 ||
      (unsigned)(vdp1width*vdp1height*vdp1pixelsize)>0x40000)return 0;
   for(y=0;y<vdp1height;++y)for(x=0;x<vdp1width;++x) {
      unsigned v=vdp1pixelsize==2?((u16 *)cpu)[y*vdp1width+x]:cpu[y*vdp1width+x];
      u8 *p=mercury_vdp1_base+((size_t)y*vdp1width+x)*4;
      p[0]=v;p[1]=v>>8;p[2]=0;p[3]=255;
   }
   if(!mgx_vdp_gpu_begin(vdp1width,vdp1height,mercury_vdp1_base,vdp1width*4))return 0;
   mercury_vdp1_cpu=cpu;mercury_vdp1_w=vdp1width;mercury_vdp1_h=vdp1height;
   mercury_vdp1_bpp=vdp1pixelsize;mercury_solid_slot=-1;
   memset(mercury_cpu_dirty,0,sizeof(mercury_cpu_dirty));
   memset(mercury_dirty_tiles,0,sizeof(mercury_dirty_tiles));mercury_dirty_count=0;return 1;
}
static int MercuryGpuVdp1Eligible(Vdp1 *regs,vdp1cmd_struct *cmd)
{
   return regs->systemclipX2<vdp1width && regs->systemclipY2<vdp1height && vdp1interlace==1 && !(cmd->CMDPMOD&(0x8000|0x0100|7)) && ((cmd->CMDPMOD>>3)&7)<7;
}
int is_pre_clipped(s16,s16,s16,s16,s16,s16,s16,s16,Vdp1 *);
static int MercuryGpuNormal(int left,int top,int w,int h,Vdp1 *regs,vdp1cmd_struct *cmd,u8 *ram,u8 *cpu)
{
   int x,y,tx,ty;
   if(!MercuryGpuVdp1Eligible(regs,cmd) || w<1 || w>512 || h<1 || h>256 ||
      left+w-1>32767 || top+h-1>32767)return 0;
   if(is_pre_clipped(left,top,left,top+h-1,left+w-1,top,left+w-1,top+h-1,regs)) {
      mgx_vdp_gpu_account(1,1);return 1;
   }
   if(!MercuryGpuVdp1Begin(cpu,((w+7)/8)*((h+7)/8),((w+7)/8)*((h+7)/8)))return 0;
   memset(mercury_sprite_decode,0,(size_t)w*h*4);
   characterWidth=w;characterHeight=h;
   for(y=0;y<h;++y) {
      int ends=0;
      for(x=0;x<w;++x) {
         if(getpixel(y,x,cmd,ram)) {if(++ends==2)break;continue;}
         if(vdp1pixelsize==1)currentPixel&=255;
         if((cmd->CMDPMOD&0x40 || (currentPixel&currentPixelIsVisible)) &&
            (currentPixel || (cmd->CMDPMOD&0x40)) && !IsClipped(left+x,top+y,regs,cmd)) {
            u8 *p=mercury_sprite_decode+((size_t)y*w+x)*4;
            p[0]=currentPixel;p[1]=currentPixel>>8;p[3]=255;
         }
      }
   }
   for(ty=0;ty<h;ty+=8)for(tx=0;tx<w;tx+=8) {
      u8 tile[256]={0};int cw=MIN(8,w-tx),ch=MIN(8,h-ty),slot;
      for(y=0;y<ch;++y)memcpy(tile+y*32,mercury_sprite_decode+((size_t)(ty+y)*w+tx)*4,cw*4);
      slot=mgx_vdp_gpu_tile(tile);
      if(slot<0 || !mgx_vdp_gpu_quad(slot,left+tx,top+ty,cw,ch,0,0,cw,ch)) {
         YuiErrorMsg("VDP1 GPU batch capacity invariant failed");return 1;
      }
   }
   mgx_vdp_gpu_account(1,1);return 1;
}
typedef struct MercurySpan {int x0,x1,y,valid,slot;} MercurySpan;
static void MercurySpanEmit(MercurySpan *s) {
   if(s->valid && !mgx_vdp_gpu_quad(s->slot,s->x0,s->y,s->x1-s->x0+1,1,0,0,0,0))
      YuiErrorMsg("VDP1 GPU span capacity invariant failed");
   s->valid=0;
}
static int MercurySpanPixel(int x,int y,int i,void *data,Vdp1 *regs,vdp1cmd_struct *cmd,u8 *ram,u8 *cpu)
{
   MercurySpan *s=data;(void)i;(void)ram;(void)cpu;
   if(x<0 || x>=vdp1width || y<0 || y>=vdp1height || IsClipped(x,y,regs,cmd)) {MercurySpanEmit(s);return 0;}
   if(s->valid && (y!=s->y || x<s->x0-1 || x>s->x1+1))MercurySpanEmit(s);
   if(!s->valid) {*s=(MercurySpan){x,x,y,1,s->slot};}
   else {if(x<s->x0)s->x0=x;if(x>s->x1)s->x1=x;}
   return 0;
}
static int MercuryGpuSolidLine(int x1,int y1,int x2,int y2,int greedy,Vdp1 *regs,vdp1cmd_struct *cmd,u8 *ram,u8 *cpu,int *result)
{
   unsigned shape=cmd->CMDCTRL&7;MercurySpan span={0};
   if(shape<4 || shape>6 || !MercuryGpuVdp1Eligible(regs,cmd) || abs(x2-x1)>999 || abs(y2-y1)>999)return 0;
   getpixel(0,0,cmd,ram);if(vdp1pixelsize==1)currentPixel&=255;
   if(!(cmd->CMDPMOD&0x40) && (!(currentPixel&currentPixelIsVisible) || !currentPixel)) {
      *result=iterateOverLine(x1,y1,x2,y2,greedy,NULL,NULL,regs,cmd,ram,cpu);return 1;
   }
   if(!MercuryGpuVdp1Begin(cpu,1,2*(abs(x2-x1)+abs(y2-y1))+2))return 0;
   if(mercury_solid_slot<0 || mercury_solid_color!=currentPixel) {
      u8 tile[256];int i;
      for(i=0;i<64;++i) {tile[i*4]=currentPixel;tile[i*4+1]=currentPixel>>8;tile[i*4+2]=0;tile[i*4+3]=255;}
      mercury_solid_slot=mgx_vdp_gpu_tile(tile);mercury_solid_color=currentPixel;
   }
   span.slot=mercury_solid_slot;
   *result=iterateOverLine(x1,y1,x2,y2,greedy,&span,MercurySpanPixel,regs,cmd,ram,cpu);
   MercurySpanEmit(&span);mgx_vdp_gpu_account(1,1);return 1;
}
#endif
