// SPDX-License-Identifier: GPL-2.0-only
/* Replace-only horizontal raster lines. Keep the original edge traversal;
 * arbitrary slopes, endcodes, RMW, Gouraud, mesh and user windows fall back.
 * Clip once per line, not once per pixel. No GPU ownership change. */
static int MercuryReplaceSpan(int x1,int y,int x2,int y2,double line,double step,
 Vdp1 *regs,vdp1cmd_struct *cmd,u8 *ram,u8 *fb) {
 unsigned shape=cmd->CMDCTRL&7,encoding=(cmd->CMDPMOD>>3)&7;
 int solid=shape>=4 && shape<=6,dx=x2-x1;
 if(y!=y2 || abs(dx)>999 || vdp1pixelsize!=2 || vdp1interlace!=1 ||
    (cmd->CMDPMOD&0x8507) || encoding==7 ||
    (!solid && (encoding!=0 || !(cmd->CMDPMOD&0x80))))return 0;
 int count=abs(dx)+1,left=MIN(x1,x2),right=MAX(x1,x2);
 /* Preserve the last fetched pixel, even for a completely clipped line.
  * The original's encoding7 can observe this state in a later command. */
 MGX_LANE_DECL(regs);
 getpixel((int)line,(int)((count-1)*step),cmd,ram,regs);
 if(MGX_LANE_ROW_OUT(y))return 1; /* another lane's row (interlace 1: the row is y) */
 if(y<0 || y>regs->systemclipY2 || vdp1width<=0)return 1;
 left=MAX(left,0);right=MIN(right,regs->systemclipX2);
 int base=y*vdp1width;
 right=MIN(right,0x20000-1-base);
 if(left>right)return 1;
 u16 *dest=(u16 *)fb+base;
 int spd=!!(cmd->CMDPMOD&0x40);
 if(solid) {
  if(spd || (currentPixel&currentPixelIsVisible))
   for(int x=left;x<=right;++x)dest[x]=(u16)currentPixel;
 } else {
  int row=(int)line,flip=cmd->CMDCTRL&0x30;
  if(flip&0x20)row=characterHeight-row-1;
  u32 source=(cmd->CMDSRCA<<3)+row*(characterWidth>>1);
  unsigned bank=cmd->CMDCOLR&0xfff0;
  for(int x=left;x<=right;++x) {
   int i=dx<0?x1-x:x-x1,col=(int)(i*step);
   if(flip&0x10)col=characterWidth-col-1;
   unsigned dot=Vdp1ReadPattern16(source,col,ram);
   if(dot || spd)dest[x]=(u16)(bank|dot);
  }
 }
 return 1;
}
