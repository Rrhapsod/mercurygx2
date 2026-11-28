// SPDX-License-Identifier: GPL-2.0-only
// Independent linear planes; GPU writes never share CPU-flushed storage.
// Shares the established shader/context/color-buffer lifetime with vdp_gpu.cpp.
#include "core/integration/boot_checkpoint.h"
#include "core/integration/video_cost.h"
#ifdef MERCURYGX2_COMPOSE_SPANS
#include "compose_spans.h"
#endif
namespace {
GX2Texture compose_planes[7]{},compose_output{};
void *compose_images[7]{},*compose_final=nullptr;
unsigned compose_capacities[7]{},compose_final_capacity=0;
bool compose_gpu_owned[7]{};
#ifdef MERCURYGX2_RENDER_CACHE
uint64_t compose_revision[5]{};
static void compose_written(unsigned layer) {if(layer<5 && !++compose_revision[layer])++compose_revision[layer];}
#else
static void compose_written(unsigned) {}
#endif
bool compose_enabled=true,compose_first_frame=true,compose_first_draw=true;
unsigned compose_mask=0;
unsigned compose_priorities[6]{},compose_priority_masks[6]{};
bool compose_tagged[6]{};
bool compose_active=false,compose_present=false,compose_dynamic=false,compose_back_full=false;
MgxComposeStats compose_stats{};
#ifdef MERCURYGX2_COMPOSE_SPANS
MgxComposeSpanStats compose_span_stats{};
#endif
#ifdef MERCURYGX2_RENDERER26
uint32_t *compose_host=nullptr;
bool compose_staged=false,compose_checked=false,compose_resident_disabled=false;
uint64_t compose_serial=0;
GX2Texture compose_completed{};
bool compose_completed_valid=false;
uint64_t compose_publication=0,compose_swap=0;
#endif
#ifdef MERCURYGX2_COMPOSITOR_GUARD
bool compose_guard_disabled=false;
uint64_t compose_guard_signature=0;
#endif
void compose_texture(GX2Texture &texture) {
    texture.viewNumMips=texture.viewNumSlices=1;
    texture.compMap=GX2_COMP_MAP(0,1,2,3);GX2InitTextureRegs(&texture);
}
void compose_quad() {
    auto *p=vertices;
    p[0]={-1,1,1,1,1,1,0,0};p[1]={-1,-1,1,1,1,1,0,1};
    p[2]={1,-1,1,1,1,1,1,1};p[3]={1,1,1,1,1,1,1,0};
}
void compose_draw(unsigned layer,GX2CompareFunction compare,float ref) {
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE,compose_planes[layer].surface.image,compose_planes[layer].surface.imageSize);
    GX2SetPixelTexture(&compose_planes[layer],0);
    GX2SetAlphaTest(TRUE,compare,ref);
    ++compose_stats.draws;
    GX2SetAttribBuffer(0,4*sizeof(Vertex),sizeof(Vertex),vertices);
    GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,4,0,1);
}
}
extern "C" int mgx_comp_set_enabled(int enabled) {
    if(context || batch)return 0;
    compose_enabled=enabled!=0;return 1;
}
static int compositor_init() {
    compositor_shutdown();compose_stats={};compose_first_frame=compose_first_draw=true;
#ifdef MERCURYGX2_COMPOSE_SPANS
    compose_span_stats={};
#endif
#ifdef MERCURYGX2_RENDERER26
    compose_host=nullptr;compose_staged=compose_checked=compose_resident_disabled=false;
    compose_serial=0;
    compose_completed={};compose_completed_valid=false;compose_publication=compose_swap=0;
#endif
#ifdef MERCURYGX2_COMPOSITOR_GUARD
    compose_guard_disabled=false;compose_guard_signature=0;
#endif
    if(!compose_enabled)return 0;
    for(unsigned i=0;i<7;++i) {
        compose_planes[i].surface=surface(i==6?1:704,256,GX2_TILE_MODE_LINEAR_ALIGNED,static_cast<GX2SurfaceUse>(GX2_SURFACE_USE_TEXTURE
#ifdef MERCURYGX2_GPU_PIPELINE
            |GX2_SURFACE_USE_COLOR_BUFFER
#endif
        ));
        if(!alloc_surface(compose_planes[i].surface,compose_images[i],compose_capacities[i])) {
            compositor_shutdown();return 0;
        }
        compose_texture(compose_planes[i]);
    }
    compose_output.surface=surface(704,256,GX2_TILE_MODE_LINEAR_ALIGNED,GX2_SURFACE_USE_TEXTURE);
    if(!alloc_surface(compose_output.surface,compose_final,compose_final_capacity)) {compositor_shutdown();return 0;}
    compose_texture(compose_output);
    MGX_BOOT_CHECKPOINT("gpu.linear.allocated",compose_output.surface.imageSize);return 1;
}
static void compositor_shutdown() {
#ifdef MERCURYGX2_RENDER_CACHE
    std::memset(compose_revision,0,sizeof(compose_revision));
#endif
    for(unsigned i=0;i<7;++i) {
        std::free(compose_images[i]);compose_images[i]=nullptr;compose_capacities[i]=0;compose_planes[i]={};compose_gpu_owned[i]=false;
    }
    std::free(compose_final);compose_final=nullptr;compose_final_capacity=0;
    compose_output={};compose_active=compose_present=false;compose_mask=0;
}
#ifdef MERCURYGX2_SPRITE_DIRECT
namespace {bool compose_sprite_direct=false;unsigned compose_sprite_priorities=0;}
extern "C" uint8_t *mgx_comp_sprite_begin(unsigned *pitch_bytes) {
    if(!compose_active || !stats.ready || !pitch_bytes || !compose_images[5] || batch)return nullptr;
    const auto &slice=compose_planes[5].surface;
    // Plane5 is only ever CPU-written and GPU-read; every draw that read it
    // was joined before this frame began.
    if(compose_gpu_owned[5] || slice.width!=width || slice.height!=height || slice.pitch<width)return nullptr;
    *pitch_bytes=slice.pitch*4;return static_cast<uint8_t *>(slice.image);
}
extern "C" void mgx_comp_sprite_end(unsigned priorities,int accepted) {
    compose_sprite_direct=false;
    if(!accepted || !compose_active || (priorities&~254u))return; // the ordinary conversion rewrites and flushes the plane
    const auto &slice=compose_planes[5].surface;
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,slice.image,slice.imageSize);
    compose_stats.cpu_bytes+=slice.imageSize;++compose_stats.cpu_planes;
    compose_sprite_priorities=priorities;compose_sprite_direct=true;
}
#endif
extern "C" void mgx_comp_frame_begin(unsigned w,unsigned h,int eligible) {
    compose_active=compose_present=false;compose_mask=0;
#ifdef MERCURYGX2_SPRITE_DIRECT
    compose_sprite_direct=false;
#endif
#ifdef MERCURYGX2_RENDERER26
    if(!++compose_serial)++compose_serial;
#endif
#ifdef MERCURYGX2_GPU_PIPELINE
    if(pipeline_enabled && !pipeline_frame_begin()) {++compose_stats.fallbacks;return;}
#endif
#ifdef MERCURYGX2_RENDERER26
    // Yabause starts preparing NEXT frame's layers before returning the last
    // completed frame to the frontend. Publication must outlive this begin.
    // Preserve CPU tail bytes across resolution changes exactly as Titan does.
    if(compose_completed_valid && (compose_completed.surface.width!=w || compose_completed.surface.height!=h))
        mgx_comp_stage_frame();
#endif
    compose_dynamic=(eligible&2)!=0;compose_back_full=(eligible&4)!=0;
#ifdef MERCURYGX2_COMPOSITOR_GUARD
    if(compose_guard_disabled) {++compose_stats.fallbacks;return;}
#endif
    if(!eligible || !stats.ready || !compose_final || w<1 || w>704 || h<1 || h>256) {++compose_stats.fallbacks;return;}
    if(compose_first_frame) {MGX_BOOT_CHECKPOINT("gpu.linear.first.frame",w<<16|h);compose_first_frame=false;}
    for(unsigned i=0;i<7;++i) {
        if(i<5 && (compose_planes[i].surface.width!=w || compose_planes[i].surface.height!=h))compose_written(i);
        if(!resize(compose_planes[i].surface,i==6?1:w,h,compose_images[i],compose_capacities[i])) {++compose_stats.fallbacks;return;}
        compose_texture(compose_planes[i]);
    }
    if(!resize(compose_output.surface,w,h,compose_final,compose_final_capacity)) {++compose_stats.fallbacks;return;}
    compose_texture(compose_output);width=w;height=h;compose_active=true;
}
#ifdef MERCURYGX2_RENDER_CACHE
extern "C" uint64_t mgx_comp_layer_revision(unsigned layer) {
    if(layer>=5 || !compose_active || !pipeline_enabled || !stats.ready || !compose_images[layer])return 0;
    // Empty/new planes may be captured after the first draw. A nonzero
    // revision here enables input preparation; reuse also checks GPU ownership.
    return compose_revision[layer]?compose_revision[layer]:1;
}
extern "C" int mgx_comp_reuse_layer(unsigned layer,uint64_t revision,unsigned priorities) {
    if(layer>=5 || !revision || priorities&~254u || !mgx_comp_layer_revision(layer) ||
       compose_revision[layer]!=revision || !compose_gpu_owned[layer])return 0;
    compose_tagged[layer]=true;compose_priority_masks[layer]=priorities;compose_priorities[layer]=0;
    compose_mask|=1u<<layer;++compose_stats.deferred_layers;++compose_stats.priority_layers;return 1;
}
#endif
extern "C" int mgx_comp_active() {return compose_active;}
extern "C" unsigned mgx_comp_mask() {return compose_mask;}
#ifdef MERCURYGX2_GPU_PIPELINE
static bool compositor_target(unsigned layer,GX2ColorBuffer &buffer) {
    if(!compose_active || layer>=5 || !compose_images[layer])return false;
    buffer.surface=compose_planes[layer].surface;compose_gpu_owned[layer]=true;compose_written(layer);return true;
}
#endif
static bool compositor_store() {
    if(!compose_active || compositor_pending_layer<0 || compositor_pending_layer>=5)return false;
    auto dest=compose_planes[compositor_pending_layer].surface;
#ifdef MERCURYGX2_GPU_PIPELINE
    if(pipeline_enabled && pipeline_layer==compositor_pending_layer && target.surface.image==dest.image) {
        compose_gpu_owned[compositor_pending_layer]=true;++stats.direct_layers;return true;
    }
#endif
    compose_written(compositor_pending_layer);
    GX2CopySurface(&target.surface,0,0,&dest,0,0);
    compose_gpu_owned[compositor_pending_layer]=true;
    compose_stats.gpu_copy_bytes+=dest.imageSize;
    return true;
}
extern "C" int mgx_comp_finish_layer(unsigned layer,unsigned priority) {
    if(!compose_active || layer>=5 || priority>7)return 0;
    compositor_pending_layer=layer;
    unsigned unused;
    const auto *result=mgx_vdp_gpu_finish(&unused);
    compositor_pending_layer=-1;
    if(!result) {compose_active=false;return 0;}
    compose_tagged[layer]=false;compose_priority_masks[layer]=1u<<priority;
    compose_priorities[layer]=priority;compose_mask|=1u<<layer;++compose_stats.deferred_layers;
    return 1;
}
extern "C" int mgx_comp_finish_priority_layer(unsigned layer,unsigned priorities) {
    if(layer>=5 || priorities&~255u)return 0;
    if(!mgx_comp_finish_layer(layer,0))return 0;
    compose_tagged[layer]=true;compose_priority_masks[layer]=priorities&254u;
    ++compose_stats.priority_layers;return 1;
}
extern "C" int mgx_comp_layer_tagged(unsigned layer) {return layer<5 && compose_tagged[layer];}
extern "C" void mgx_comp_window_account(unsigned quads) {++compose_stats.window_layers;compose_stats.window_quads+=quads;}
extern "C" const uint8_t *mgx_comp_read_layer(unsigned layer,unsigned *stride) {
    if(layer>=5 || !(compose_mask&(1u<<layer)) || !stride || !stats.ready)return nullptr;
    if(batch) {mgx_vdp_gpu_abort();if(batch)return nullptr;}
    auto source=compose_planes[layer].surface;
    GX2CopySurface(&source,0,0,&readback,0,0);
    if(!gpu_join()) {batch=true;stats.ready=0;stats.error=2;return nullptr;}
    DCInvalidateRange(read_image,readback.imageSize);
    ++stats.readbacks;stats.readback_bytes+=readback.imageSize;
    *stride=readback.pitch*4;return static_cast<const uint8_t *>(read_image);
}
static int compose_render(const void *const layers[6],const void *back,const int priorities[6],uint32_t *host_pixels,const uint8_t (*rows)[256]) {
    MgxVideoPhase convert(MGX_VIDEO_CONVERT);
    if(!compose_active || !stats.ready || !back || !layers || !priorities)return 0;
#ifdef MERCURYGX2_GPU_PIPELINE
    // The last raster pass may target a layer. Composition must use its own
    // independent target, and quad0 never overlaps queued raster geometry.
    if(pipeline_enabled) {
        target.surface=target_template;
        if(!resize(target.surface,width,height,target_image,target_capacity))return 0;
        GX2InitColorBufferRegs(&target);
    }
#endif
    bool visible[7]{};
    for(unsigned layer=0;layer<7;++layer) {
        if(layer<5 && (compose_mask&(1u<<layer))) {
            if(!compose_tagged[layer] && compose_priorities[layer]!=unsigned(priorities[layer]))return 0;
            visible[layer]=compose_priority_masks[layer]!=0;continue;
        }
#ifdef MERCURYGX2_SPRITE_DIRECT
        if(layer==5 && compose_sprite_direct) { // already tagged, complete and flushed
            compose_tagged[5]=true;compose_priority_masks[5]=compose_sprite_priorities;
            visible[5]=compose_sprite_priorities!=0;continue;
        }
#endif
        if(layer<6) {compose_tagged[layer]=true;compose_priority_masks[layer]=0;}
        auto slice=compose_planes[layer].surface;auto *dst=static_cast<uint8_t *>(slice.image);
        if(layer<6 && !layers[layer])return 0;
        const unsigned columns=layer==6?1:width;
        const auto *source=static_cast<const uint8_t *>(layer==6?back:layers[layer]);
#ifdef MERCURYGX2_COMPOSE_SPANS
        mercury::ComposeSpan spans[256]{};
        const bool dynamic=layer==5 || compose_dynamic;
        uint64_t baseline_pixels=0,converted_pixels=0;
#endif
        // Validate before touching destination memory. Unsupported effects can
        // reject a frame without leaving dirty CPU lines for a later GPU write.
        for(unsigned y=0;y<height;++y) {
            if(layer<6 && rows && !rows[layer][y]) {++compose_stats.skipped_rows;continue;}
            compose_stats.checked_pixels+=columns;
#ifdef MERCURYGX2_COMPOSE_SPANS
            if(layer<6) {
                auto &span=spans[y];
                const auto *row=source+size_t(y)*width*8;
                if(!(dynamic?mercury::compose_scan_span<true>(row,columns,0,span):
                    mercury::compose_scan_span<false>(row,columns,unsigned(priorities[layer]),span)))return 0;
                compose_priority_masks[layer]|=span.priorities;
                visible[layer]|=span.last!=0;
                baseline_pixels+=columns;converted_pixels+=span.last-span.first;
                continue;
            }
#endif
            for(unsigned x=0;x<columns;++x) {
            const auto *src=source+size_t(layer==6?(compose_back_full?y*width:y):y*width+x)*8;
            uint32_t color;std::memcpy(&color,src,4);
            if(color) {
                if(src[3]!=63 || (layer<6 && (src[4]>7 || src[5] || src[6] || src[7])))return 0;
                unsigned priority=layer<6?(layer==5 || compose_dynamic?src[4]:unsigned(priorities[layer])):0;
                if(layer<6 && (!src[4] || !priority))continue;
                visible[layer]=true;if(layer<6)compose_priority_masks[layer]|=1u<<priority;
            } else if(layer==6)return 0;
        }
        }
        if(layer==6 && compose_back_full) {
            // General Titan indexes a full backscreen, unlike its simplified
            // path. Compress uniform rows only; partial resize captures can
            // contain different colors within a row and require fallback.
            for(unsigned y=0;y<height;++y)for(unsigned x=1;x<width;++x)
                if(std::memcmp(source+size_t(y)*width*8,source+(size_t(y)*width+x)*8,4))return 0;
        }
        if(!visible[layer])continue; // No CPU writes, flush or draw for empty planes.
        if(compose_gpu_owned[layer]) {
            // All layer copies have joined before composition. A previous
            // frame's GPU plane now becomes a CPU-written plane.
#ifdef MERCURYGX2_GPU_PIPELINE
            if(pipeline_pending && !gpu_join()) {batch=true;stats.ready=0;stats.error=2;return 0;}
#endif
            DCInvalidateRange(slice.image,slice.imageSize);compose_gpu_owned[layer]=false;
        }
        compose_written(layer);
        for(unsigned y=0;y<height;++y) {
#ifdef MERCURYGX2_COMPOSE_SPANS
            if(layer<6) {
                auto *row=dst+size_t(y)*slice.pitch*4;
                const auto *src=source+size_t(y)*width*8;
                if(dynamic)mercury::compose_pack_span<true>(row,src,columns,0,spans[y]);
                else mercury::compose_pack_span<false>(row,src,columns,unsigned(priorities[layer]),spans[y]);
                continue;
            }
#endif
            if(layer<6 && rows && !rows[layer][y]) {std::memset(dst+size_t(y)*slice.pitch*4,0,columns*4);continue;}
            for(unsigned x=0;x<columns;++x) {
            const auto *src=source+size_t(layer==6?(compose_back_full?y*width:y):y*width+x)*8;
            auto *pixel=dst+(size_t(y)*slice.pitch+x)*4;
            uint32_t color;std::memcpy(&color,src,4);
            unsigned priority=layer<6?(layer==5 || compose_dynamic?src[4]:unsigned(priorities[layer])):0;
            if(color && (layer==6 || (src[4] && priority))) {std::memcpy(pixel,src,4);pixel[3]=layer<6?priority+1:255;}
            else std::memset(pixel,0,4);
        }
        }
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,slice.image,slice.imageSize);
        compose_stats.cpu_bytes+=slice.imageSize;++compose_stats.cpu_planes;
#ifdef MERCURYGX2_COMPOSE_SPANS
        if(layer<6) {
            ++compose_span_stats.planes;compose_span_stats.baseline_pixels+=baseline_pixels;
            compose_span_stats.converted_pixels+=converted_pixels;
            compose_span_stats.zeroed_pixels+=uint64_t(width)*height-converted_pixels;
        }
#endif
    }
    convert.finish();MgxVideoPhase submit(MGX_VIDEO_SUBMIT);
    const bool first=compose_first_draw;compose_first_draw=false;
    if(first)MGX_BOOT_CHECKPOINT("gpu.linear.first.draw",compose_mask);
    if(!mgx_vdp_gpu_begin(width,height,nullptr,0))return 0;
    GX2SetContextState(context);GX2SetColorBuffer(&target,GX2_RENDER_TARGET_0);
    GX2SetViewport(0,0,float(width),float(height),0,1);GX2SetScissor(0,0,width,height);
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
    GX2SetFetchShader(&shaders.fetchShader);GX2SetVertexShader(shaders.vertexShader);GX2SetPixelShader(shaders.pixelShader);
    GX2SetVertexUniformReg(0,16,identity);
    GX2SetDepthOnlyControl(FALSE,FALSE,GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW,FALSE,FALSE);
    GX2SetColorControl(GX2_LOGIC_OP_COPY,0,FALSE,TRUE);
    GX2SetPixelSampler(&sampler,0);compose_quad();
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER,vertices,4*sizeof(Vertex));
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA,static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),
        static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0));
    compose_draw(6,GX2_COMPARE_FUNC_ALWAYS,0);
    GX2SetTargetChannelMasks(static_cast<GX2ChannelMask>(GX2_CHANNEL_MASK_R|GX2_CHANNEL_MASK_G|GX2_CHANNEL_MASK_B),
        static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),
        static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0));
    for(unsigned priority=1;priority<8;++priority) {
        for(unsigned layer=0;layer<6;++layer)if(visible[layer] && (compose_priority_masks[layer]&(1u<<priority)))
            // Opaque painter order: a tagged pixel q may also draw on an
            // earlier p<q pass, but its last draw is always q, in layer order.
            // Thus the highest priority wins, with layer order breaking ties.
            // A midpoint threshold survives UNORM/shader/export rounding;
            // EQUAL against a CPU float can discard every tagged fragment.
            compose_draw(layer,GX2_COMPARE_FUNC_GREATER,
                         compose_tagged[layer]?(float(priority)+0.5f)/255.f:0);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER,target_image,target.surface.imageSize);
    // Keep the established color-buffer descriptor; copy to an independent
    // linear texture. Recovery19 stages its pixels; resident profiles borrow it.
    GX2CopySurface(&target.surface,0,0,&compose_output.surface,0,0);
    compose_stats.gpu_copy_bytes+=compose_output.surface.imageSize;
    submit.finish();MgxVideoPhase wait(MGX_VIDEO_WAIT);
    if(!gpu_join()) {stats.ready=0;stats.error=2;compose_active=false;return 0;}
    wait.finish();
    batch=false;
    if(first)MGX_BOOT_CHECKPOINT("gpu.linear.first.join",1);
#ifdef MERCURYGX2_RENDERER26
    compose_host=host_pixels;compose_staged=false;
    compose_checked=false;compose_completed=compose_output;compose_completed_valid=true;
    if(!++compose_publication)++compose_publication;
    // Keep the source descriptor private to the compositor. The presenter
    // copies it GPU->GPU into its existing RGBA/opaque canonical descriptor.
    if(compose_resident_disabled || !pipeline_enabled) {
        if(!host_pixels)return 0;
        DCInvalidateRange(compose_final,compose_output.surface.imageSize);
        for(unsigned y=0;y<height;++y)std::memcpy(host_pixels+y*width,static_cast<uint8_t *>(compose_final)+size_t(y)*compose_output.surface.pitch*4,width*4);
        compose_staged=true;++compose_stats.staged_frames;compose_stats.staged_bytes+=size_t(width)*height*4;
    }
#elif defined(MERCURYGX2_GPU_TEST_READBACK) || defined(MERCURYGX2_COMPOSITOR_GUARD)
    // Recovery19 deliberately stages the completed final image through the
    // validated CPU-upload presenter. Native texture borrowing is not enabled
    // again merely because a software GPU mock produces correct pixels.
    if(!host_pixels)return 0;
    DCInvalidateRange(compose_final,compose_output.surface.imageSize);
    for(unsigned y=0;y<height;++y)std::memcpy(host_pixels+y*width,static_cast<uint8_t *>(compose_final)+size_t(y)*compose_output.surface.pitch*4,width*4);
#else
    (void)host_pixels;
#endif
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE,compose_final,compose_output.surface.imageSize);
    compose_present=true;++compose_stats.frames;return 1;
}
extern "C" int mgx_comp_render(const void *const layers[6],const void *back,const int priorities[6],uint32_t *pixels) {
    return compose_render(layers,back,priorities,pixels,nullptr);
}
#ifdef MERCURYGX2_GRAPHICS36
extern "C" int mgx_comp_render_rows(const void *const layers[6],const void *back,const int priorities[6],uint32_t *pixels,const uint8_t rows[6][256]) {
    return compose_render(layers,back,priorities,pixels,rows);
}
#endif
extern "C" const void *mgx_comp_texture() {
#ifdef MERCURYGX2_RENDERER26
    return compose_completed_valid && stats.ready && !compose_guard_disabled && !compose_resident_disabled && pipeline_enabled &&
           compose_completed.surface.width==compose_output.surface.width && compose_completed.surface.height==compose_output.surface.height &&
           compose_stats.guard_selftest==1 && compose_stats.guard_checks>1?&compose_completed:nullptr;
#elif defined(MERCURYGX2_GPU_TEST_READBACK) || defined(MERCURYGX2_COMPOSITOR_GUARD)
    return nullptr; // Host traces and Recovery19 use the completed CPU pixels.
#else
    return compose_present?&compose_output:nullptr;
#endif
}
#ifdef MERCURYGX2_RENDERER26
extern "C" int mgx_comp_stage_frame() {
    if(!compose_completed_valid || !compose_host || !stats.ready)return 0;
    // A checked frame already contains the original CPU resolver's reference;
    // do not overwrite that recovery image with a failed GPU result.
    if(!compose_staged && !compose_checked) {
        if(batch)return 0;
        if(pipeline_pending && !gpu_join()) {stats.ready=0;stats.error=2;return 0;}
        const auto &s=compose_completed.surface;
        DCInvalidateRange(s.image,s.imageSize);
        for(unsigned y=0;y<s.height;++y)std::memcpy(compose_host+y*s.width,static_cast<const uint8_t *>(s.image)+size_t(y)*s.pitch*4,s.width*4);
        compose_staged=true;++compose_stats.staged_frames;compose_stats.staged_bytes+=size_t(s.width)*s.height*4;
    }
    return 1;
}
extern "C" int mgx_comp_frame_verified() {return compose_completed_valid && compose_checked;}
#ifdef MERCURYGX2_FRAME_SKIP
/* An image which is not going to be drawn still changes the geometry the
 * frontend is told. Apply frame_begin's publication rule, and nothing else:
 * a completed image of another size is staged to its CPU pixels, and is no
 * longer offered as a GPU texture (frame_begin gets the same effect by
 * resizing the output descriptor, which a skipped image must not touch). */
extern "C" void mgx_comp_frame_skip(unsigned w,unsigned h) {
    if(compose_completed_valid && (compose_completed.surface.width!=w || compose_completed.surface.height!=h)) {
        mgx_comp_stage_frame();compose_completed_valid=false;
    }
}
#endif
extern "C" uint64_t mgx_comp_frame_serial() {return compose_serial;}
extern "C" void mgx_comp_frame_complete() {
    if(compose_publication==compose_swap)compose_completed_valid=false; // CPU final, no new GPU publication.
    compose_swap=compose_publication;
}
extern "C" void mgx_comp_present_account(unsigned kind,unsigned bytes) {
    if(kind==1) {++compose_stats.present_frames;compose_stats.present_bytes+=bytes;}
    else if(kind==2)++compose_stats.present_checks;
    else if(kind==3) {++compose_stats.present_failures;compose_resident_disabled=true;}
    else if(kind==4)pipeline_pending=true;
    else if(kind==5)pipeline_pending=false;
}
#endif
extern "C" void mgx_comp_cancel() {
    compose_active=compose_present=false;++compose_stats.fallbacks;
#ifdef MERCURYGX2_RENDERER26
    compose_completed_valid=false;
#endif
}
extern "C" void mgx_comp_stats(MgxComposeStats *out) {if(out)*out=compose_stats;}
#ifdef MERCURYGX2_COMPOSE_SPANS
extern "C" void mgx_comp_span_stats(MgxComposeSpanStats *out) {if(out)*out=compose_span_stats;}
#endif
#ifdef MERCURYGX2_COMPOSITOR_GUARD
#include "vdp_compositor_guard.inc"
#endif
