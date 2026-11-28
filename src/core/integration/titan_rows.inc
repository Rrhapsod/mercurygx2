// SPDX-License-Identifier: GPL-2.0-only
/* All PixelData writers mark rows, including deferred GPU restoration. No atomics:
 * video workers own disjoint rows; owner accesses metadata only before/after join.
 * These are MAY-contain-data rows, never a priority/opacity inference. */
static u8 mercury_titan_rows[6][256];
static int mercury_titan_width,mercury_titan_height,mercury_titan_valid;
static uint64_t mercury_titan_clear_bytes,mercury_titan_dense_bytes;
static void MercuryTitanMark(unsigned layer,unsigned y) {
   if(layer<6 && y<256)mercury_titan_rows[layer][y]=1;
}
static void MercuryTitanErase(int height) {
   MGX_VIDEO_START(start);
   unsigned width=tt_context.vdp2width;
   mercury_titan_dense_bytes+=(uint64_t)6*width*height*sizeof(struct PixelData);
   if(!mercury_titan_valid || mercury_titan_width!=(int)width || mercury_titan_height!=height) {
      for(unsigned layer=0;layer<6;++layer)
         memset(tt_context.vdp2framebuffer[layer],0,sizeof(struct PixelData)*width*height);
      mercury_titan_clear_bytes+=(uint64_t)6*width*height*sizeof(struct PixelData);
   } else {
      for(unsigned layer=0;layer<6;++layer)for(int y=0;y<height;++y)
         if(mercury_titan_rows[layer][y]) {
            memset(tt_context.vdp2framebuffer[layer]+y*width,0,sizeof(struct PixelData)*width);
            mercury_titan_clear_bytes+=(uint64_t)width*sizeof(struct PixelData);
         }
   }
   memset(mercury_titan_rows,0,sizeof(mercury_titan_rows));
   mercury_titan_width=width;mercury_titan_height=height;mercury_titan_valid=1;
   MGX_VIDEO_END(MGX_VIDEO_ERASE,start);
}
void mgx_titan_row_stats(uint64_t *cleared,uint64_t *dense) {
   *cleared=mercury_titan_clear_bytes;*dense=mercury_titan_dense_bytes;
}
#ifdef MERCURYGX2_JIT_TEST_VM
const void *mgx_test_titan_plane(unsigned layer) {return layer<6?tt_context.vdp2framebuffer[layer]:NULL;}
#endif
