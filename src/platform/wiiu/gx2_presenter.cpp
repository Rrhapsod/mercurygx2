// SPDX-License-Identifier: GPL-2.0-only
// Native presentation; shader assembly/GFD credited in third_party/sdl-gx2-shader.
#include <cstdio>
#include "gx2_presenter.h"
#ifdef MERCURYGX2_VDP2_GPU
#include "vdp2_gpu.h"
#endif
#ifdef MERCURYGX2_GPU_COMPOSITOR
#include "core/integration/gpu_compositor.h"
#endif
#include <whb/gfx.h>
#include <gx2/draw.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/shaders.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#ifdef MERCURYGX2_RENDERER26
#include <gx2/event.h>
#include "gx2_join.h"
#include <coreinit/cache.h>
#endif
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#ifdef MERCURYGX2_PRESENTER_SHADER_INC
#include MERCURYGX2_PRESENTER_SHADER_INC /* shader assembled by sdk/tools/latte-assembler (toolchain check) */
#else
#include "../../../third_party/sdl-gx2-shader/textureShader.inc"
#endif

namespace mercury {
bool gpu_footer_dirty=true;
namespace {
WHBGfxShaderGroup shaders{};
GX2Texture frame{}, footer{};
const GX2Texture *borrowed_frame=nullptr;
GX2Sampler sampler{};
void *frame_memory=nullptr, *fetch_memory=nullptr, *vertices=nullptr;
unsigned frame_capacity=0, frame_alignment=0;
bool ready=false;
#ifdef MERCURYGX2_VDP2_GPU
void *vg_vertices=nullptr;unsigned vg_quad_w=0,vg_quad_h=0,vg_quad_field=0;bool vg_frame=false; // frame quad with the VDP2 target's texcoords
#endif
#ifdef MERCURYGX2_RENDERER26
bool frame_gpu_owned=false,copy_pending=false;
#endif
// NDC positions; source row zero is the top. Full RGBA color modulation=1.
constexpr float quad[]={
    -1, 1, 1,1,1,1, 0,0,
    -1,-1, 1,1,1,1, 0,1,
     1,-1, 1,1,1,1, 1,1,
     1, 1, 1,1,1,1, 1,0};
constexpr float identity[]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
GX2Texture descriptor(unsigned width,unsigned height) {
    GX2Texture t{};
    t.surface.dim=GX2_SURFACE_DIM_TEXTURE_2D;
    t.surface.width=width;t.surface.height=height;t.surface.depth=1;
    t.surface.mipLevels=1;t.surface.format=GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    t.surface.aa=GX2_AA_MODE1X;t.surface.use=GX2_SURFACE_USE_TEXTURE;
    t.surface.tileMode=GX2_TILE_MODE_LINEAR_ALIGNED;
    t.viewNumMips=1;t.viewNumSlices=1;
    // Source is byte RGBA, including on PPC. Saturn's emulated alpha is not
    // presentation opacity: match the previous scaler by forcing output A=1.
    t.compMap=GX2_COMP_MAP(GX2_SQ_SEL_R,GX2_SQ_SEL_G,GX2_SQ_SEL_B,GX2_SQ_SEL_1);
    GX2CalcSurfaceSizeAndAlignment(&t.surface);
    return t;
}
void draw_texture(const GX2Texture &texture,unsigned x,unsigned y,unsigned w,unsigned h) {
    GX2SetViewport(float(x),float(y),float(w),float(h),0,1);
    GX2SetPixelTexture(&texture,0);
    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_FAN,4,0,1);
}
}
/* 71: the menu (1280x720 canvas drawn by the CPU), scaled with a linear
 * filter to the TV and GamePad buffers. */
namespace {
GX2Texture ui_texture{};GX2Sampler ui_sampler{};
/* One texel wider than the canvas (the last column repeated): Cemu skips
 * its CPU-change check for 1280-wide textures (LatteTC_HasTextureChanged),
 * which froze the menu on its first frame on the bench (cemu-menu 71); the
 * console samples memory directly. 1/1280 of horizontal scale, not visible.
 * Allocated once in gpu_presenter_init, before the VDP2 GPU buffers. */
unsigned ui_canvas_w=0;
bool ui_alloc(unsigned width,unsigned height) {
    if(ui_texture.surface.image && ui_canvas_w==width && ui_texture.surface.height==height)return true;
    std::free(ui_texture.surface.image);
    ui_texture=descriptor(width+1,height);ui_canvas_w=width;
    ui_texture.surface.image=memalign(ui_texture.surface.alignment,ui_texture.surface.imageSize);
    if(!ui_texture.surface.image) {ui_texture={};ui_canvas_w=0;return false;}
    std::memset(ui_texture.surface.image,0,ui_texture.surface.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,ui_texture.surface.image,ui_texture.surface.imageSize);
    GX2InitTextureRegs(&ui_texture);
    GX2InitSampler(&ui_sampler,GX2_TEX_CLAMP_MODE_CLAMP,GX2_TEX_XY_FILTER_MODE_LINEAR);
    return true;
}
}
bool gpu_presenter_ui_upload(const uint8_t *rgba,unsigned width,unsigned height) {
    if(!ready || !rgba || !width || !height || !ui_alloc(width,height))return false;
    auto *dst=static_cast<uint8_t *>(ui_texture.surface.image);
    for(unsigned y=0;y<height;++y) {
        uint8_t *row=dst+size_t(y)*ui_texture.surface.pitch*4;
        std::memcpy(row,rgba+size_t(y)*width*4,size_t(width)*4);
        std::memcpy(row+size_t(width)*4,row+size_t(width-1)*4,4);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,ui_texture.surface.image,ui_texture.surface.imageSize);
    return true;
}
bool gpu_presenter_init() {
#ifdef MERCURYGX2_RENDERER26
    if(copy_pending)return false; // Retained failed-join allocations must drain first.
#endif
    if(ready)return true;
#ifdef MERCURYGX2_RENDERER26
    frame_gpu_owned=false;
#endif
    if(!WHBGfxLoadGFDShaderGroup(&shaders,0,textureShader_gsh))goto fail;
    if(!WHBGfxInitShaderAttribute(&shaders,"a_position",0,0,GX2_ATTRIB_FORMAT_FLOAT_32_32) ||
       !WHBGfxInitShaderAttribute(&shaders,"a_color",0,8,GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) ||
       !WHBGfxInitShaderAttribute(&shaders,"a_texcoord",0,24,GX2_ATTRIB_FORMAT_FLOAT_32_32))goto fail;
    {
        // libwhb's fetch helper does not check allocation failure; allocate our
        // own checked program and leave its heap-owned group member null.
        const auto size=GX2CalcFetchShaderSizeEx(shaders.numAttributes,GX2_FETCH_SHADER_TESSELLATION_NONE,GX2_TESSELLATION_MODE_DISCRETE);
        if(!size)goto fail;
        fetch_memory=memalign(GX2_SHADER_PROGRAM_ALIGNMENT,size);
        if(!fetch_memory)goto fail;
        GX2InitFetchShaderEx(&shaders.fetchShader,static_cast<uint8_t *>(fetch_memory),shaders.numAttributes,shaders.attributes,
            GX2_FETCH_SHADER_TESSELLATION_NONE,GX2_TESSELLATION_MODE_DISCRETE);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER,fetch_memory,size);
    }
    vertices=memalign(GX2_VERTEX_BUFFER_ALIGNMENT,sizeof(quad));
    if(!vertices)goto fail;
    std::memcpy(vertices,quad,sizeof(quad));
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER,vertices,sizeof(quad));
    frame=descriptor(704,512);
    frame_capacity=frame.surface.imageSize;frame_alignment=frame.surface.alignment;
    if(!frame_capacity || !frame_alignment)goto fail;
    frame_memory=memalign(frame_alignment,frame_capacity);
    if(!frame_memory)goto fail;
    footer=descriptor(gpu_footer_width,gpu_footer_height);
    if(!footer.surface.imageSize || !footer.surface.alignment)goto fail;
    footer.surface.image=memalign(footer.surface.alignment,footer.surface.imageSize);
    if(!footer.surface.image)goto fail;
    std::memset(frame_memory,0,frame_capacity);
    std::memset(footer.surface.image,0,footer.surface.imageSize);
    gpu_footer_dirty=true;
    GX2InitTextureRegs(&footer);
    GX2InitSampler(&sampler,GX2_TEX_CLAMP_MODE_CLAMP,GX2_TEX_XY_FILTER_MODE_POINT);
#ifdef MERCURYGX2_GUI
    if(!ui_alloc(1280,720))goto fail;
#endif
#ifdef MERCURYGX2_VDP2_GPU
    vg_vertices=memalign(GX2_VERTEX_BUFFER_ALIGNMENT,sizeof(quad));
    if(!vg_vertices)goto fail;
    std::memcpy(vg_vertices,quad,sizeof(quad));vg_quad_w=vg_quad_h=0;
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER,vg_vertices,sizeof(quad));
    /* Not fatal: without the GPU path (self-test failed) the VDP2 stays on
       the CPU renderer and its image is uploaded as before build 61. */
    vdp2_gpu_init();
#endif
    ready=true;return true;
fail:
    gpu_presenter_shutdown();return false;
}
bool gpu_presenter_prepare(const uint8_t *rgba,unsigned width,unsigned height,const uint8_t *text) {
#ifdef MERCURYGX2_RENDERER26
    if(copy_pending)return false;
#endif
    if(!ready || !text)return false;
    borrowed_frame=nullptr;
#ifdef MERCURYGX2_VDP2_GPU
    /* The VDP2 image is drawn here by the GPU passes (own context state; the
       TV/DRC begin restores libwhb's): no CPU image, no upload. */
    unsigned vg_w=0,vg_h=0;
    vg_frame=false;
#ifndef MERCURYGX2_VG_CHECK
    if(const GX2Texture *image=vdp2_gpu_frame(&vg_w,&vg_h)) {
        borrowed_frame=image;vg_frame=true;
        const unsigned field=vdp2_gpu_field();
        if(vg_w!=vg_quad_w || vg_h!=vg_quad_h || field!=vg_quad_field) { // texcoords select the image inside the target
            float q[sizeof(quad)/sizeof(float)];std::memcpy(q,quad,sizeof(quad));
            /* 0.4.1: a bob field row k is display line 2k (even field) or
               2k+1 (odd field), but stretched it is centred on 2k+1 for both:
               a quarter row up for the even field, down for the odd one. */
            const float shift=field==1?0.25f:field==2?-0.25f:0.f;
            for(unsigned v=0;v<4;++v) {q[v*8+6]*=float(vg_w)/float(image->surface.width);q[v*8+7]=(q[v*8+7]*float(vg_h)+shift)/float(image->surface.height);}
            std::memcpy(vg_vertices,q,sizeof(q));
            GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER,vg_vertices,sizeof(q));
            vg_quad_w=vg_w;vg_quad_h=vg_h;vg_quad_field=field;
        }
        if(gpu_footer_dirty) {
            auto *text_dst=static_cast<uint8_t *>(footer.surface.image);
            for(unsigned y=0;y<gpu_footer_height;++y)
                std::memcpy(text_dst+size_t(y)*footer.surface.pitch*4,text+size_t(y)*gpu_footer_width*4,gpu_footer_width*4);
            GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,footer.surface.image,footer.surface.imageSize);
            gpu_footer_dirty=false;
        }
        return true;
    }
#endif
#endif
    if(!rgba || !width || width>704 || !height || height>512)return false;
#if defined(MERCURYGX2_GPU_COMPOSITOR) && !defined(MERCURYGX2_VDP2_GPU) /* VDP2_GPU: the CPU image is uploaded when the CPU draws */
    borrowed_frame=static_cast<const GX2Texture *>(mgx_comp_texture());
#ifndef MERCURYGX2_RENDERER26
    if(borrowed_frame && (!borrowed_frame->surface.image || borrowed_frame->surface.width!=width || borrowed_frame->surface.height!=height))return false;
#endif
#endif
#ifdef MERCURYGX2_RENDERER26
    const auto *source=borrowed_frame;borrowed_frame=nullptr;
    // The display uses its established canonical texture descriptor (including
    // opaque alpha), never the producer's register/tiling descriptor directly.
    if(frame.surface.width!=width || frame.surface.height!=height || !frame.surface.image) {
        auto next=descriptor(width,height);
        if(next.surface.pitch<width || next.surface.imageSize>frame_capacity ||
           next.surface.imageSize<size_t(next.surface.pitch)*height*4 ||
           !next.surface.alignment || frame_alignment%next.surface.alignment)return false;
        next.surface.image=frame_memory;GX2InitTextureRegs(&next);frame=next;
    }
    if(source) {
        if(source->surface.image && source->surface.width==width && source->surface.height==height &&
           source->surface.format==frame.surface.format && source->surface.pitch>=width) {
            mgx_comp_present_account(4,0);copy_pending=true;
            GX2CopySurface(&source->surface,0,0,&frame.surface,0,0);
            frame_gpu_owned=true;
            if(mgx_comp_frame_verified()) {
                copy_pending=true;
                if(!GX2DrawDone())return false;
                copy_pending=false;mgx_comp_present_account(5,0);
                DCInvalidateRange(frame_memory,frame.surface.imageSize);
                bool equal=true;
#ifdef MERCURYGX2_AUTOTEST
                if(false) // Cemu bench: GPU copies are not written back to RAM
#endif
                for(unsigned y=0;y<height && equal;++y)
                    equal=!std::memcmp(static_cast<const uint8_t *>(frame_memory)+size_t(y)*frame.surface.pitch*4,
                                       rgba+size_t(y)*width*4,width*4);
                mgx_comp_present_account(2,0);
                if(equal)borrowed_frame=&frame;
            } else borrowed_frame=&frame;
        }
        if(borrowed_frame) {
            GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE,frame_memory,frame.surface.imageSize);
            mgx_comp_present_account(1,frame.surface.imageSize);
        } else mgx_comp_present_account(3,0); // Retire GPU transfer for this boot.
    }
#endif
    if(!borrowed_frame) {
#ifdef MERCURYGX2_RENDERER26
        mgx_comp_stage_frame(); // Includes descriptor rejection and checked recovery.
        if(frame_gpu_owned) {DCInvalidateRange(frame_memory,frame_capacity);frame_gpu_owned=false;}
#endif
#ifdef MERCURYGX2_VG_CHECK
        const unsigned frame_h=height+1; // stamp row (Cemu bench reload, see below)
#else
        const unsigned frame_h=height;
#endif
        if(frame.surface.width!=width || frame.surface.height!=frame_h || !frame.surface.image) {
            auto next=descriptor(width,frame_h);
            if(next.surface.pitch<width || next.surface.imageSize>frame_capacity ||
               next.surface.imageSize<size_t(next.surface.pitch)*frame_h*4 ||
               !next.surface.alignment || frame_alignment%next.surface.alignment)return false;
            next.surface.image=frame_memory;GX2InitTextureRegs(&next);frame=next;
        }
        auto *dst=static_cast<uint8_t *>(frame_memory);
        for(unsigned y=0;y<height;++y)
            std::memcpy(dst+size_t(y)*frame.surface.pitch*4,rgba+size_t(y)*width*4,size_t(width)*4);
#ifdef MERCURYGX2_VG_CHECK
        { /* Cemu reloads CPU textures by a sampled hash: stamp the rows below
             the image so the reference is never stale on the bench */
            static uint32_t stamp=0;++stamp;
            auto *row=reinterpret_cast<uint32_t *>(dst)+size_t(height)*frame.surface.pitch;
            if(height<frame.surface.height)for(unsigned x=0;x<width;++x)row[x]=stamp;
        }
#endif
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,frame_memory,frame.surface.imageSize);
    }
#ifdef MERCURYGX2_VG_CHECK
    /* AUTOTEST check: show the GPU image with every 4x4 block that differs
       from this CPU image marked (magenta/green checkerboard). */
    if(vdp2_gpu_frame(&vg_w,&vg_h) && mgx_vg_debug!=99) { /* 99: show the CPU image itself */
        const GX2Texture &ref=borrowed_frame?*borrowed_frame:frame;
        if(const GX2Texture *image=(mgx_vg_debug==98 || mgx_vg_debug>=10000)?vdp2_gpu_frame(&vg_w,&vg_h):vdp2_gpu_check(&ref,width,height)) { /* 98 or >=10000: GPU image only */
            borrowed_frame=image;vg_frame=true;
            if(width!=vg_quad_w || height!=vg_quad_h) {
                float q[sizeof(quad)/sizeof(float)];std::memcpy(q,quad,sizeof(quad));
                for(unsigned v=0;v<4;++v) {q[v*8+6]*=float(width)/float(image->surface.width);q[v*8+7]*=float(height)/float(image->surface.height);}
                std::memcpy(vg_vertices,q,sizeof(q));
                GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER,vg_vertices,sizeof(q));
                vg_quad_w=width;vg_quad_h=height;
            }
        }
    }
#endif
    if(gpu_footer_dirty) {
        auto *text_dst=static_cast<uint8_t *>(footer.surface.image);
        for(unsigned y=0;y<gpu_footer_height;++y)
            std::memcpy(text_dst+size_t(y)*footer.surface.pitch*4,text+size_t(y)*gpu_footer_width*4,gpu_footer_width*4);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,footer.surface.image,footer.surface.imageSize);
        gpu_footer_dirty=false;
    }
    return true;
}
#ifdef MERCURYGX2_RENDERER26
void gpu_presenter_complete() {copy_pending=false;mgx_comp_present_account(5,0);}
#endif
/* 79: physical 74 measured ~2.3-2.5 ms of GPU per frame for the TV pass
 * (1080p): a clear of the whole colour, depth and stencil buffers every
 * frame, then the 4:3 picture over most of it. The picture covers the same
 * rectangle every frame and nothing else draws into the buffer while a game
 * runs, so the black around it stays: clear only when the rectangle changed
 * or the menu or a blank frame drew there. */
namespace {bool bars_ok[2]={false,false};unsigned bars_rect[2][4]{};}
void gpu_presenter_bars_dirty() {bars_ok[0]=bars_ok[1]=false;}
namespace {unsigned fps_chars=0;}
void gpu_presenter_set_fps_chars(unsigned chars) {fps_chars=chars;}
void gpu_presenter_draw_ui(unsigned width,unsigned height) {
    bars_ok[0]=bars_ok[1]=false;
    if(!ready || !ui_texture.surface.image || width<32 || height<32)return;
    WHBGfxClearColor(0,0,0,1);
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
    GX2SetFetchShader(&shaders.fetchShader);
    GX2SetVertexShader(shaders.vertexShader);GX2SetPixelShader(shaders.pixelShader);
    GX2SetVertexUniformReg(0,16,identity);
    GX2SetAttribBuffer(0,sizeof(quad),8*sizeof(float),vertices);
    GX2SetPixelSampler(&ui_sampler,0);
    GX2SetAlphaTest(FALSE,GX2_COMPARE_FUNC_ALWAYS,0);
    GX2SetDepthOnlyControl(FALSE,FALSE,GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW,FALSE,FALSE);
    GX2SetColorControl(GX2_LOGIC_OP_COPY,0,FALSE,TRUE);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA,static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),
        static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0));
    GX2SetScissor(0,0,width,height);
    /* 16:9 in the buffer (both the TV and the GamePad buffers are 16:9) */
    unsigned w=width,h=width*9/16;
    if(h>height) {h=height;w=h*16/9;}
    draw_texture(ui_texture,(width-w)/2,(height-h)/2,w,h);
}
namespace {unsigned picture_aspect=0;}
void gpu_presenter_set_aspect(unsigned aspect) {picture_aspect=aspect?1u:0u;}
void gpu_presenter_draw(unsigned width,unsigned height,unsigned screen) {
    if(!ready || (!borrowed_frame && !frame.surface.image) || width<32 || height<=32)return;
    screen=screen?1:0;
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
    GX2SetFetchShader(&shaders.fetchShader);
    GX2SetVertexShader(shaders.vertexShader);GX2SetPixelShader(shaders.pixelShader);
    GX2SetVertexUniformReg(0,16,identity);
    GX2SetAttribBuffer(0,sizeof(quad),8*sizeof(float),vertices);
    GX2SetPixelSampler(&sampler,0);
    GX2SetAlphaTest(FALSE,GX2_COMPARE_FUNC_ALWAYS,0);
    GX2SetDepthOnlyControl(FALSE,FALSE,GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW,FALSE,FALSE);
    GX2SetColorControl(GX2_LOGIC_OP_COPY,0,FALSE,TRUE);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA,static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),
        static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0));
    GX2SetScissor(0,0,width,height);
    // Preserve the diagnostic's 32px footer and 4:3 display aspect, regardless
    // of Saturn's pixel aspect (320/352/640/704, NTSC/PAL/interlace).
#ifdef MERCURYGX2_GUI
    /* menu builds: the game picture uses the whole height (no status line) */
    const unsigned footer_h=0;
#else
    const unsigned footer_h=32;
#endif
    unsigned w=width,h=width*3/4;
    if(h>height-footer_h) {h=height-footer_h;w=h*4/3;}
    if(picture_aspect) {w=width;h=height-footer_h;} /* 0.3.1: 16:9 setting: the whole target (both screens are 16:9) */
    {   const unsigned rect[4]={(width-w)/2,(height-footer_h-h)/2,w,h};
        if(footer_h || !bars_ok[screen] || std::memcmp(rect,bars_rect[screen],sizeof(rect))) {
            WHBGfxClearColor(0,0,0,1);
            std::memcpy(bars_rect[screen],rect,sizeof(rect));bars_ok[screen]=true;
        }
    }
#ifdef MERCURYGX2_VDP2_GPU
    if(vg_frame) GX2SetAttribBuffer(0,sizeof(quad),8*sizeof(float),vg_vertices);
#endif
    draw_texture(borrowed_frame?*borrowed_frame:frame,(width-w)/2,(height-footer_h-h)/2,w,h);
#ifdef MERCURYGX2_VDP2_GPU
    GX2SetAttribBuffer(0,sizeof(quad),8*sizeof(float),vertices);
#endif
    if(footer_h)draw_texture(footer,12,height-22,width-24<gpu_footer_width?width-24:gpu_footer_width,gpu_footer_height);
    if(fps_chars && !footer_h) {
        /* the footer texture holds the text from x 0 (8 pixels per character,
           10 rows): scale it up and keep only the text with the scissor */
        const unsigned sc=height>=700?3:2,x0=(width-w)/2+8*sc,y0=(height-h)/2+6*sc;
        GX2SetScissor(x0,y0,(fps_chars*8+2)*sc,12*sc);
        draw_texture(footer,x0,y0,gpu_footer_width*sc,gpu_footer_height*sc);
        GX2SetScissor(0,0,width,height);
    }
}
#ifdef MERCURYGX2_AUTOTEST
bool gpu_presenter_ui_capture(const char *path) {
    if(!ui_texture.surface.image)return false;
    FILE *out=std::fopen(path,"wb");if(!out)return false;
    const unsigned w=ui_canvas_w<1280?ui_canvas_w:1280,h=ui_texture.surface.height;
    std::fprintf(out,"P6\n%u %u\n255\n",w,h);
    static uint8_t row[1280*3];
    for(unsigned y=0;y<h;++y) {
        const auto *src=static_cast<const uint8_t *>(ui_texture.surface.image)+size_t(y)*ui_texture.surface.pitch*4;
        for(unsigned x=0;x<w && x<1280;++x) {row[x*3]=src[x*4];row[x*3+1]=src[x*4+1];row[x*3+2]=src[x*4+2];}
        std::fwrite(row,3,w<1280?w:1280,out);
    }
    return std::fclose(out)==0;
}
bool gpu_presenter_capture(const char *path) {
    if(!ready || !frame.surface.image || !frame.surface.width)return false;
    if(!GX2DrawDone())return false;
    DCInvalidateRange(frame_memory,frame.surface.imageSize);
    FILE *out=std::fopen(path,"wb");if(!out)return false;
    const unsigned w=frame.surface.width,h=frame.surface.height;
    std::fprintf(out,"P6\n%u %u\n255\n",w,h);
    static uint8_t row[704*3];
    for(unsigned y=0;y<h;++y) {
        const auto *src=static_cast<const uint8_t *>(frame_memory)+size_t(y)*frame.surface.pitch*4;
        for(unsigned x=0;x<w;++x) {row[x*3]=src[x*4];row[x*3+1]=src[x*4+1];row[x*3+2]=src[x*4+2];}
        std::fwrite(row,3,w,out);
    }
    return std::fclose(out)==0;
}
#endif
void gpu_presenter_shutdown() {
#ifdef MERCURYGX2_RENDERER26
    if(copy_pending) {
        if(!GX2DrawDone()) {ready=false;return;}
        copy_pending=false;
    }
#endif
    borrowed_frame=nullptr;ready=false;
#ifdef MERCURYGX2_VDP2_GPU
    vdp2_gpu_shutdown();
    std::free(vg_vertices);vg_vertices=nullptr;vg_quad_w=vg_quad_h=0;
#endif
    // All rendering goes through synchronous WHBGfxFinishRender; also valid
    // for partial initialization (no commands referring to these allocations).
    std::free(footer.surface.image);std::free(frame_memory);
    std::free(ui_texture.surface.image);ui_texture={};ui_canvas_w=0;
    std::free(vertices);std::free(fetch_memory);
    WHBGfxFreeShaderGroup(&shaders);
    shaders={};frame={};footer={};sampler={};
    frame_memory=nullptr;vertices=nullptr;fetch_memory=nullptr;
    frame_capacity=0;frame_alignment=0;
}
}
