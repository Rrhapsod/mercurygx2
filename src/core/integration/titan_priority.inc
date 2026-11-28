// SPDX-License-Identifier: GPL-2.0-only
/* Included after TitanPutLayerRGBA. Byte RGBA, including on big-endian PPC. */
int TitanPutLayerPriorityRGBA(const u8 *pixels,unsigned stride,unsigned width,unsigned height,const void *source_info)
{
   const vdp2draw_struct *info=source_info;unsigned x,y;
   struct PixelData value={0};
   if(!tt_context.inited || !pixels || !info || info->titan_which_layer<0 ||
      info->titan_which_layer>=6 || width!=(unsigned)tt_context.vdp2width ||
      height!=(unsigned)tt_context.vdp2height || height>256 || stride<width*4 || vdp2_interlace)return 0;
   value.linescreen=info->linescreen;value.shadow_enabled=info->titan_shadow_enabled;value.shadow_type=info->titan_shadow_type;
   for(y=0;y<height;++y)for(x=0;x<width;++x) {
      const u8 *src=pixels+(size_t)y*stride+x*4;u8 rgba[4];
      if(!src[3])continue;
      if(src[3]<2 || src[3]>8)return 0;
      memcpy(rgba,src,4);rgba[3]=63;memcpy(&value.pixel,rgba,4);value.priority=src[3]-1;
#ifdef MERCURYGX2_GRAPHICS36
      MercuryTitanMark(info->titan_which_layer,y);
#endif
      tt_context.vdp2framebuffer[info->titan_which_layer][y*width+x]=value;
   }
   return 1;
}
