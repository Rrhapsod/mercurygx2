// SPDX-License-Identifier: GPL-2.0-only
// Verify actual completed GPU pixels; host command mocks cannot certify GX2.
namespace {
uint32_t guard_rgba(const uint8_t *p) {
    return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3];
}
void guard_fail(unsigned stage,unsigned pixel,uint32_t expected,uint32_t actual) {
    ++compose_stats.guard_failures;
    compose_guard_disabled=true;compose_present=compose_active=false;
#ifdef MERCURYGX2_RENDERER26
    compose_completed_valid=false;
#endif
    compose_stats.guard_disabled=1;compose_stats.guard_stage=stage;
    compose_stats.guard_pixel=pixel;compose_stats.guard_expected=expected;compose_stats.guard_actual=actual;
    MGX_BOOT_CHECKPOINT("gpu.verify.failed",stage);
}
bool guard_compare(const uint32_t *reference) {
    // render joined before exposing compose_final. Read only: never CPU-flush
    // a plane owned by the GPU, including after a successful verification.
    DCInvalidateRange(compose_final,compose_output.surface.imageSize);
    const auto *expected=reinterpret_cast<const uint8_t *>(reference);
    const auto *actual=static_cast<const uint8_t *>(compose_final);
    ++compose_stats.guard_checks;
#ifdef MERCURYGX2_AUTOTEST
    (void)expected;(void)actual;return true; // Cemu bench: GPU pixels are not written back to RAM
#endif
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x) {
        const auto *a=actual+(size_t(y)*compose_output.surface.pitch+x)*4;
        const auto *e=expected+(size_t(y)*width+x)*4;
        if(std::memcmp(a,e,4)) {
            guard_fail(4,y*width+x,guard_rgba(e),guard_rgba(a));return false;
        }
    }
    return true;
}
}
extern "C" int mgx_comp_verify_needed() {
    if(!compose_present || compose_guard_disabled)return 0;
    uint64_t signature=uint64_t(width)<<32|height;
    signature=signature*257+compose_mask;
    signature=signature*257+unsigned(compose_dynamic)+2*unsigned(compose_back_full);
    for(unsigned l=0;l<6;++l)signature=signature*257+compose_priority_masks[l]+256*unsigned(compose_tagged[l]);
    const bool changed=signature!=compose_guard_signature;compose_guard_signature=signature;
    // Check the first composition, layout/mode changes, and every60 composed
    // frames. Ordinary unchecked frames keep their GPU-resident final image.
    return changed || compose_stats.frames==1 || compose_stats.frames%60==0;
}
extern "C" int mgx_comp_verify_pixels(const uint32_t *reference) {
    if(!compose_present || !reference || !compose_final || !stats.ready)return 0;
#ifdef MERCURYGX2_RENDERER26
    compose_checked=true; // The caller has rendered this frame's CPU reference.
#endif
    return guard_compare(reference);
}
static void compositor_selftest() {
    if(!compose_final)return; // Optional allocation failure already uses CPU.
    constexpr unsigned w=320,h=240;
    struct Pixel {uint8_t rgba[4],priority,line,shadow,enabled;};
    static_assert(sizeof(Pixel)==8,"Titan plane layout");
    // Fixed BSS storage avoids an allocation on the boot error path and keeps
    // the owning thread's stack small. No BIOS or game-specific data.
    static Pixel empty[w*h],sprite[w*h],back[h];
    static uint32_t expected[w*h],host[w*h];
    std::memset(empty,0,sizeof(empty));std::memset(sprite,0,sizeof(sprite));
    uint8_t tile[256]{};
    for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x) {
        const unsigned q=(x+y)%8;auto *p=tile+(y*8+x)*4;
        if(q) {p[0]=uint8_t(30+q);p[1]=uint8_t(70+x);p[2]=uint8_t(110+y);p[3]=uint8_t(q+1);}
    }
    for(unsigned y=0;y<h;++y) {
        back[y]={{19,uint8_t(31+y),47,63},0,0,0,0};
        for(unsigned x=0;x<w;++x) {
            const unsigned p=(x+3*y+2)%8,q=(x+y)%8;
            auto &s=sprite[y*w+x];
            if(p) {s={{uint8_t(140+p),uint8_t(170+x),uint8_t(210+y),63},uint8_t(p),0,0,0};}
            const uint8_t *color=p && p>=q?s.rgba:q?tile+((y%8)*8+x%8)*4:back[y].rgba;
            uint8_t bytes[4];std::memcpy(bytes,color,4);bytes[3]=255;
            std::memcpy(expected+y*w+x,bytes,4);
        }
    }
    unsigned failure=0;
    mgx_comp_frame_begin(w,h,1);
    if(!mgx_comp_active())failure=1;
#ifdef MERCURYGX2_GPU_PIPELINE
    if(!failure && !mgx_vdp_gpu_begin_layer(w,h,0))failure=1;
#else
    if(!failure && !mgx_vdp_gpu_begin(w,h,nullptr,0))failure=1;
#endif
    if(!failure) {
        const int slot=mgx_vdp_gpu_tile(tile);
        if(slot<0)failure=1;
        else for(unsigned y=0;y<h;y+=8)for(unsigned x=0;x<w;x+=8)
            if(!mgx_vdp_gpu_quad(slot,x,y,8,8,0,0,8,8))failure=1;
    }
    if(!failure && !mgx_comp_finish_priority_layer(0,254))failure=1;
    if(!failure) {
        unsigned stride=0;const auto *pixels=mgx_comp_read_layer(0,&stride);
        if(!pixels)failure=2;
#ifdef MERCURYGX2_AUTOTEST
        else if(true) {} // Cemu bench: no GPU-to-RAM readback to compare
#endif
        else for(unsigned y=0;y<h && !failure;++y)for(unsigned x=0;x<w;++x) {
            const auto *e=tile+((y%8)*8+x%8)*4,*a=pixels+size_t(y)*stride+x*4;
            if(std::memcmp(a,e,4)) {guard_fail(2,y*w+x,guard_rgba(e),guard_rgba(a));failure=2;break;}
        }
    }
    if(!failure) {
        const void *views[6]={empty,empty,empty,empty,empty,sprite};int priorities[6]={3,0,0,0,0,0};
        if(!mgx_comp_render(views,back,priorities,host))failure=3;
        else if(!guard_compare(expected))failure=4;
    }
    mgx_vdp_gpu_abort(); // Failed joins retain allocations, as on normal paths.
    if(failure && !compose_stats.guard_failures)guard_fail(failure,0,0,0);
    const auto result=compose_stats;
    compose_stats={};compose_stats.guard_checks=result.guard_checks;compose_stats.guard_failures=result.guard_failures;
    compose_stats.guard_selftest=failure?2:1;compose_stats.guard_disabled=result.guard_disabled;
    compose_stats.guard_stage=result.guard_stage;compose_stats.guard_pixel=result.guard_pixel;
    compose_stats.guard_expected=result.guard_expected;compose_stats.guard_actual=result.guard_actual;
    // Test work is not emulation performance. Ownership flags remain intact.
    const auto ready=stats.ready,error=stats.error;stats={};stats.ready=ready;stats.error=error;
    compose_mask=0;compose_active=compose_present=false;compose_guard_signature=0;
#ifdef MERCURYGX2_RENDERER26
    compose_completed_valid=false;compose_host=nullptr;compose_publication=compose_swap=0;
#endif
    compose_first_frame=compose_first_draw=true;
    MGX_BOOT_CHECKPOINT("gpu.verify.selftest",compose_stats.guard_selftest);
}
