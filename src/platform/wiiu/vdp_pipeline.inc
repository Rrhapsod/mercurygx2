// SPDX-License-Identifier: GPL-2.0-only
/* Persistent encoded-tile atlas and immutable per-frame geometry ranges.
 * Equality always includes all256 encoded bytes, never a hash alone. GPU reads
 * these allocations; it never writes them. A slot referenced in this frame is
 * never evicted. Only after a joined previous frame may a slot be overwritten.
 */
namespace {
int pipeline_heads[32768],pipeline_next[MGX_GPU_TILES];
uint32_t pipeline_hash[MGX_GPU_TILES],pipeline_stamp[MGX_GPU_TILES];
unsigned pipeline_used=0,pipeline_victim=0,pipeline_frame=1,pipeline_quad=1,batch_quad=0;
unsigned pipeline_dirty_first=MGX_GPU_TILES,pipeline_dirty_last=0;
bool pipeline_enabled=true,pipeline_pending=false;
#ifdef MERCURYGX2_TILE_LINKS
/* One value per slot WRITE, from a clock which survives resets. A caller that
 * still holds a slot's serial knows its256 bytes are the ones it submitted. */
uint64_t pipeline_serial[MGX_GPU_TILES],pipeline_clock=0;
#endif
int pipeline_layer=-1;
static bool gpu_join() {
    const bool ok=GX2DrawDone();if(ok)pipeline_pending=false;return ok;
}
static void pipeline_reset() {
    std::memset(pipeline_heads,0xff,sizeof(pipeline_heads));std::memset(pipeline_stamp,0,sizeof(pipeline_stamp));
#ifdef MERCURYGX2_TILE_LINKS
    std::memset(pipeline_serial,0,sizeof(pipeline_serial));
#endif
    pipeline_used=pipeline_victim=0;pipeline_frame=1;pipeline_quad=1;
    pipeline_dirty_first=MGX_GPU_TILES;pipeline_dirty_last=0;pipeline_pending=false;pipeline_layer=-1;
}
static bool pipeline_frame_begin() {
    if(pipeline_pending && !gpu_join()) {batch=true;stats.ready=0;stats.error=2;return false;}
    pipeline_quad=1; // quad0 belongs to the compositor, never raster geometry
    if(++pipeline_frame==0) {std::memset(pipeline_stamp,0,sizeof(pipeline_stamp));pipeline_frame=1;}
    return true;
}
static int pipeline_tile(const uint8_t *rgba,uint32_t hash) {
    const unsigned bucket=hash&32767;
    auto *image=static_cast<uint8_t *>(atlas.surface.image);
    for(int slot=pipeline_heads[bucket];slot>=0;slot=pipeline_next[slot])if(pipeline_hash[slot]==hash) {
        unsigned x=slot%128*8,y=slot/128*8,j;
        for(j=0;j<8;++j)if(std::memcmp(image+(size_t(y+j)*atlas.surface.pitch+x)*4,rgba+j*32,32))break;
        if(j==8) {pipeline_stamp[slot]=pipeline_frame;++stats.atlas_hits;return slot;}
    }
    unsigned slot;
    if(pipeline_used<MGX_GPU_TILES)slot=pipeline_used++;
    else {
        unsigned tries=0;
        while(tries<MGX_GPU_TILES && pipeline_stamp[pipeline_victim]==pipeline_frame) {pipeline_victim=(pipeline_victim+1)%MGX_GPU_TILES;++tries;}
        if(tries==MGX_GPU_TILES)return -1;
        slot=pipeline_victim;pipeline_victim=(pipeline_victim+1)%MGX_GPU_TILES;
        int *link=&pipeline_heads[pipeline_hash[slot]&32767];while(*link!=int(slot))link=&pipeline_next[*link];
        *link=pipeline_next[slot];++stats.atlas_evictions;
    }
    pipeline_next[slot]=pipeline_heads[bucket];pipeline_heads[bucket]=slot;pipeline_hash[slot]=hash;pipeline_stamp[slot]=pipeline_frame;
#ifdef MERCURYGX2_TILE_LINKS
    pipeline_serial[slot]=++pipeline_clock;
#endif
    const unsigned x=slot%128*8,y=slot/128*8;
    for(unsigned j=0;j<8;++j)std::memcpy(image+(size_t(y+j)*atlas.surface.pitch+x)*4,rgba+j*32,32);
    if(slot<pipeline_dirty_first)pipeline_dirty_first=slot;
    if(slot+1>pipeline_dirty_last)pipeline_dirty_last=slot+1;
    ++tiles;++stats.tiles;return slot;
}
}
extern "C" int mgx_vdp_gpu_set_pipeline(int enabled) {if(context || batch)return 0;pipeline_enabled=enabled!=0;return 1;}
extern "C" int mgx_vdp_gpu_cached_tile(const uint8_t *rgba,uint32_t hash) {
    if(!rgba || !batch)return -1;
    if(pipeline_enabled)return pipeline_tile(rgba,hash);
    return mgx_vdp_gpu_tile(rgba);
}
#ifdef MERCURYGX2_TILE_LINKS
extern "C" int mgx_vdp_gpu_linked_tile(const uint8_t *rgba,uint32_t hash,uint64_t *serial) {
    if(serial)*serial=0;
    if(!rgba || !batch)return -1;
    if(!pipeline_enabled)return mgx_vdp_gpu_tile(rgba); // per-batch atlas: never linkable
    const int slot=pipeline_tile(rgba,hash);
    if(slot>=0 && serial)*serial=pipeline_serial[slot];
    return slot;
}
extern "C" int mgx_vdp_gpu_link_hit(unsigned slot,uint64_t serial) {
    if(!batch || !pipeline_enabled || !serial || slot>=pipeline_used || pipeline_serial[slot]!=serial)return 0;
    pipeline_stamp[slot]=pipeline_frame;++stats.atlas_hits;return 1; // pinned like a compared hit
}
#endif
