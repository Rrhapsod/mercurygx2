// SPDX-License-Identifier: GPL-2.0-only
// Offscreen Saturn primitive rasterizer. Open shader provenance: sdl-gx2-shader.
#include "core/integration/vdp_gpu.h"
#include "core/integration/video_workers.h"
#include "core/integration/perf.h"
#ifdef MERCURYGX2_GPU_COMPOSITOR
#include "core/integration/gpu_compositor.h"
static void compositor_shutdown();
static int compositor_init();
static bool compositor_store();
#ifdef MERCURYGX2_COMPOSITOR_GUARD
static void compositor_selftest();
#endif
static int compositor_pending_layer=-1;
#endif
#include <whb/gfx.h>
#include <gx2/context.h>
#include <gx2/clear.h>
#include <gx2/draw.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/shaders.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include "gx2_join.h"
#include <coreinit/cache.h>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
namespace {
#include "../../../third_party/sdl-gx2-shader/textureShader.inc"
}

namespace {
constexpr unsigned atlas_side=1024,max_w=1024,max_h=512;
struct Vertex {float x,y,r,g,b,a,u,v;};
WHBGfxShaderGroup shaders{};
GX2Texture atlas{},upload{};
GX2ColorBuffer target{};
#ifdef MERCURYGX2_GPU_PIPELINE
GX2Surface target_template{};
#endif
GX2Surface readback{};
GX2ContextState *context=nullptr;
GX2Sampler sampler{};
Vertex *vertices=nullptr;
void *fetch=nullptr,*target_image=nullptr,*read_image=nullptr,*upload_image=nullptr;
unsigned target_capacity=0,read_capacity=0,upload_capacity=0;
unsigned tiles=0,quads=0,width=0,height=0;
float xscale=0,yscale=0;
bool batch=false;
/* Vertex coordinates exactly as mgx_vdp_gpu_quad computes them; shared by the
 * formula path and the QUAD_TABLES tables so both evaluate one expression. */
inline float quad_x(int x) {return x*xscale-1.f;}
inline float quad_y(int y) {return 1.f-y*yscale;}
inline float quad_uv(int k) {return float(k)/atlas_side;}
#ifdef MERCURYGX2_QUAD_TABLES
/* A layer of up to 1024x512 has at most ~5000 quads per frame; each needed ten
 * int->float conversions through the stack on Espresso. These tables hold the
 * same values: positions per layer size (rebuilt when it changes), texture
 * coordinates once. Every entry is compared with the formula when built; one
 * difference turns the tables off for the session (logged). */
float table_x[max_w+1],table_y[max_h+1],table_uv[atlas_side+1],table_duv[17];
unsigned table_w=0,table_h=0;bool tables_on=true,uv_built=false;
uint64_t table_quads=0,formula_quads=0,table_mismatches=0;
void quad_tables(unsigned w,unsigned h) {
    if(!tables_on || (w==table_w && h==table_h && uv_built))return;
    unsigned bad=0;
    if(!uv_built) {
        for(int k=0;k<=int(atlas_side);++k) {table_uv[k]=quad_uv(k);bad+=table_uv[k]!=float(k)/atlas_side;}
        for(int d=-8;d<=8;++d) {table_duv[d+8]=float(d)/atlas_side;bad+=table_duv[d+8]!=quad_uv(d);}
        uv_built=true;
    }
    for(int x=0;x<=int(w);++x) {table_x[x]=quad_x(x);bad+=table_x[x]!=x*xscale-1.f;}
    for(int y=0;y<=int(h);++y) {table_y[y]=quad_y(y);bad+=table_y[y]!=1.f-y*yscale;}
    table_w=w;table_h=h;
    if(bad) {tables_on=false;table_mismatches+=bad;}
}
#endif
MgxGpuStats stats{};
constexpr float identity[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
GX2Surface surface(unsigned w,unsigned h,GX2TileMode mode,GX2SurfaceUse use) {
    GX2Surface s{};
    s.dim=GX2_SURFACE_DIM_TEXTURE_2D;s.width=w;s.height=h;s.depth=1;s.mipLevels=1;
    s.format=GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;s.aa=GX2_AA_MODE1X;
    s.tileMode=mode;s.use=use;GX2CalcSurfaceSizeAndAlignment(&s);return s;
}
bool alloc_surface(GX2Surface &s,void *&memory,unsigned &capacity) {
    if(!s.imageSize || !s.alignment || s.pitch<s.width)return false;
    memory=memalign(s.alignment,s.imageSize);capacity=s.imageSize;
    if(!memory)return false;
    s.image=memory;std::memset(memory,0,capacity);
    // Establish CPU -> GPU ownership before any GPU-only write.
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,memory,capacity);return true;
}
bool resize(GX2Surface &s,unsigned w,unsigned h,void *memory,unsigned capacity) {
#ifdef MERCURYGX2_GPU_BATCHED
    if(s.width==w && s.height==h && s.image==memory)return true;
#endif
    auto next=surface(w,h,s.tileMode,s.use);
    if(!next.imageSize || next.imageSize>capacity || next.pitch<w ||
       !next.alignment || reinterpret_cast<uintptr_t>(memory)%next.alignment)return false;
    next.image=memory;s=next;return true;
}
}
#ifdef MERCURYGX2_GPU_PIPELINE
#include "vdp_pipeline.inc"
static bool compositor_target(unsigned,GX2ColorBuffer &);
#else
static bool gpu_join() {return GX2DrawDone();}
#endif
extern "C" int mgx_vdp_gpu_init() {
    (void)textureShader_gsh_len;
    if(stats.ready)return 1;
    // A failed GPU join retains all referenced allocations. A subsequent boot
    // must not overwrite their owners while commands can still use them.
    if(context) {
        mgx_vdp_gpu_shutdown();
        if(batch)return 0;
    }
    stats={};
#ifdef MERCURYGX2_GPU_PIPELINE
    pipeline_reset();
#endif
    if(!WHBGfxLoadGFDShaderGroup(&shaders,0,textureShader_gsh))goto fail;
    if(!WHBGfxInitShaderAttribute(&shaders,"a_position",0,0,GX2_ATTRIB_FORMAT_FLOAT_32_32) ||
       !WHBGfxInitShaderAttribute(&shaders,"a_color",0,8,GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) ||
       !WHBGfxInitShaderAttribute(&shaders,"a_texcoord",0,24,GX2_ATTRIB_FORMAT_FLOAT_32_32))goto fail;
    {
        auto n=GX2CalcFetchShaderSizeEx(shaders.numAttributes,GX2_FETCH_SHADER_TESSELLATION_NONE,GX2_TESSELLATION_MODE_DISCRETE);
        if(!n)goto fail;
        fetch=memalign(GX2_SHADER_PROGRAM_ALIGNMENT,n);if(!fetch)goto fail;
        GX2InitFetchShaderEx(&shaders.fetchShader,static_cast<uint8_t *>(fetch),shaders.numAttributes,
            shaders.attributes,GX2_FETCH_SHADER_TESSELLATION_NONE,GX2_TESSELLATION_MODE_DISCRETE);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER,fetch,n);
    }
    context=static_cast<GX2ContextState *>(memalign(GX2_CONTEXT_STATE_ALIGNMENT,sizeof(GX2ContextState)));
    vertices=static_cast<Vertex *>(memalign(GX2_VERTEX_BUFFER_ALIGNMENT,sizeof(Vertex)*MGX_GPU_QUADS*4));
    if(!context || !vertices)goto fail;
    GX2SetupContextStateEx(context,TRUE);
    atlas.surface=surface(atlas_side,atlas_side,GX2_TILE_MODE_LINEAR_ALIGNED,GX2_SURFACE_USE_TEXTURE);
    {
        void *p=nullptr;unsigned n=0;
        if(!alloc_surface(atlas.surface,p,n))goto fail;
    }
    atlas.viewNumMips=atlas.viewNumSlices=1;
    atlas.compMap=GX2_COMP_MAP(GX2_SQ_SEL_R,GX2_SQ_SEL_G,GX2_SQ_SEL_B,GX2_SQ_SEL_A);
    GX2InitTextureRegs(&atlas);
    target.surface=surface(max_w,max_h,GX2_TILE_MODE_DEFAULT,
#if defined(MERCURYGX2_GPU_COMPOSITOR) && !defined(MERCURYGX2_COMPOSITOR_LINEAR)
        static_cast<GX2SurfaceUse>(GX2_SURFACE_USE_COLOR_BUFFER|GX2_SURFACE_USE_TEXTURE));
#else
        GX2_SURFACE_USE_COLOR_BUFFER);
#endif
    readback=surface(max_w,max_h,GX2_TILE_MODE_LINEAR_ALIGNED,GX2_SURFACE_USE_TEXTURE);
    upload.surface=readback;
    if(!alloc_surface(target.surface,target_image,target_capacity) ||
       !alloc_surface(readback,read_image,read_capacity) ||
       !alloc_surface(upload.surface,upload_image,upload_capacity))goto fail;
#ifdef MERCURYGX2_GPU_PIPELINE
    target_template=target.surface; // preserve the validated independent target layout
#endif
    target.viewNumSlices=1;
    GX2InitSampler(&sampler,GX2_TEX_CLAMP_MODE_CLAMP,GX2_TEX_XY_FILTER_MODE_POINT);
#ifdef MERCURYGX2_GPU_COMPOSITOR
    compositor_init(); // Optional; allocation failure retains the CPU path.
#endif
    stats.ready=1;
#ifdef MERCURYGX2_COMPOSITOR_GUARD
    compositor_selftest();
#endif
    return stats.ready!=0;
fail:
    mgx_vdp_gpu_shutdown();stats.error=1;return 0;
}
static int gpu_begin(unsigned w,unsigned h,const uint8_t *base,unsigned stride,int layer) {
#ifndef MERCURYGX2_GPU_PIPELINE
    (void)layer;
#endif
    if(!stats.ready || batch || mgx_video_parallel_active() || !w || w>max_w || !h || h>max_h || (base && stride<w*4))return 0;
#ifdef MERCURYGX2_GPU_PIPELINE
    target.surface=target_template; // a previous direct layer may have replaced it
#endif
    if(!resize(target.surface,w,h,target_image,target_capacity) ||
       !resize(readback,w,h,read_image,read_capacity) ||
       !resize(upload.surface,w,h,upload_image,upload_capacity))return 0;
    width=w;height=h;tiles=quads=0;xscale=2.f/w;yscale=2.f/h;
#ifdef MERCURYGX2_QUAD_TABLES
    quad_tables(w,h);
#endif
#ifdef MERCURYGX2_GPU_PIPELINE
    pipeline_layer=-1;
    batch_quad=pipeline_enabled?pipeline_quad:0;
    if(pipeline_enabled && layer>=0 && compositor_target(unsigned(layer),target))pipeline_layer=layer;
#endif
    GX2InitColorBufferRegs(&target);GX2SetContextState(context);
#ifdef MERCURYGX2_GPU_COMPOSITOR
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA,static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),
        static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0));
#endif
    if(base) {
        auto *dst=static_cast<uint8_t *>(upload_image);
        for(unsigned y=0;y<h;++y)std::memcpy(dst+size_t(y)*upload.surface.pitch*4,base+size_t(y)*stride,w*4);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,upload_image,upload.surface.imageSize);
        GX2CopySurface(&upload.surface,0,0,&target.surface,0,0);
    } else GX2ClearColor(&target,0,0,0,0);
#ifdef MERCURYGX2_GPU_PIPELINE
    if(pipeline_enabled)pipeline_pending=true;
#endif
    batch=true;return 1;
}
extern "C" int mgx_vdp_gpu_begin(unsigned w,unsigned h,const uint8_t *base,unsigned stride) {return gpu_begin(w,h,base,stride,-1);}
#ifdef MERCURYGX2_GPU_PIPELINE
extern "C" int mgx_vdp_gpu_begin_layer(unsigned w,unsigned h,unsigned layer) {return gpu_begin(w,h,nullptr,0,int(layer));}
#endif
extern "C" int mgx_vdp_gpu_ready() {return stats.ready;}
extern "C" int mgx_vdp_gpu_room(unsigned t,unsigned q) {
#ifdef MERCURYGX2_GPU_PIPELINE
    if(pipeline_enabled)return batch && t<=MGX_GPU_TILES && batch_quad+quads<=MGX_GPU_QUADS && q<=MGX_GPU_QUADS-batch_quad-quads;
#endif
    return batch && t<=MGX_GPU_TILES-tiles && q<=MGX_GPU_QUADS-quads;
}
extern "C" int mgx_vdp_gpu_tile(const uint8_t *rgba) {
    if(!rgba || !mgx_vdp_gpu_room(1,0))return -1;
#ifdef MERCURYGX2_GPU_PIPELINE
    if(pipeline_enabled) {uint32_t key=2166136261u;for(unsigned i=0;i<4;++i) {uint32_t word;std::memcpy(&word,rgba+i*64,4);key=(key^word)*16777619u;}return pipeline_tile(rgba,key);}
#endif
    auto *dst=static_cast<uint8_t *>(atlas.surface.image);
    unsigned x=(tiles%128)*8,y=(tiles/128)*8;
    for(unsigned j=0;j<8;++j)std::memcpy(dst+(size_t(y+j)*atlas.surface.pitch+x)*4,rgba+j*32,32);
    ++stats.tiles;return tiles++;
}
extern "C" int mgx_vdp_gpu_quad(int slot,int x,int y,int w,int h,int u,int v,int du,int dv) {
    if(!mgx_vdp_gpu_room(0,1) || slot<0 || unsigned(slot)>=
#ifdef MERCURYGX2_GPU_PIPELINE
       (pipeline_enabled?pipeline_used:tiles)
#else
       tiles
#endif
       || w<=0 || h<=0 ||
       u<0 || v<0 || u>8 || v>8 || u+du<0 || u+du>8 || v+dv<0 || v+dv>8)return 0;
#ifdef MERCURYGX2_GPU_BATCHED
    float left,right,top,bottom,s,t,ds,dt;
#ifdef MERCURYGX2_QUAD_TABLES
    // Ranges were checked above except the screen ones; slot<16384 keeps both
    // texture indices within 0..1024.
    if(tables_on && table_w==width && table_h==height && x>=0 && y>=0 && unsigned(x+w)<=width && unsigned(y+h)<=height) {
        left=table_x[x];right=table_x[x+w];top=table_y[y];bottom=table_y[y+h];
        s=table_uv[(slot%128)*8+u];t=table_uv[(slot/128)*8+v];ds=table_duv[du+8];dt=table_duv[dv+8];
        ++table_quads;
    } else
#endif
    {
    left=quad_x(x);right=quad_x(x+w);top=quad_y(y);bottom=quad_y(y+h);
    s=(float((slot%128)*8)+u)/atlas_side;t=(float((slot/128)*8)+v)/atlas_side;
    ds=float(du)/atlas_side;dt=float(dv)/atlas_side;
#ifdef MERCURYGX2_QUAD_TABLES
    ++formula_quads;
#endif
    }
#else
    const float left=2.f*x/width-1.f,right=2.f*(x+w)/width-1.f;
    const float top=1.f-2.f*y/height,bottom=1.f-2.f*(y+h)/height;
    const float s=(float((slot%128)*8)+u)/atlas_side,t=(float((slot/128)*8)+v)/atlas_side;
    const float ds=float(du)/atlas_side,dt=float(dv)/atlas_side;
#endif
    auto *p=vertices+quads*4;
#ifdef MERCURYGX2_GPU_PIPELINE
    if(pipeline_enabled)p+=batch_quad*4;
#endif
    p[0]={left,top,1,1,1,1,s,t};p[1]={left,bottom,1,1,1,1,s,t+dt};
    p[2]={right,bottom,1,1,1,1,s+ds,t+dt};p[3]={right,top,1,1,1,1,s+ds,t};
    ++quads;return 1;
}
extern "C" const uint8_t *mgx_vdp_gpu_finish(unsigned *stride) {
    if(!batch || !stride)return nullptr;
    const auto clock=[]() -> uint64_t {
#if defined(MERCURYGX2_GPU_BATCHED) && defined(MERCURYGX2_PERF_ENABLED)
        return mgx_perf_sample_clock();
#else
        return 0;
#endif
    };
    GX2SetContextState(context);
    GX2SetColorBuffer(&target,GX2_RENDER_TARGET_0);
    GX2SetViewport(0,0,float(width),float(height),0,1);GX2SetScissor(0,0,width,height);
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
    GX2SetFetchShader(&shaders.fetchShader);GX2SetVertexShader(shaders.vertexShader);GX2SetPixelShader(shaders.pixelShader);
    GX2SetVertexUniformReg(0,16,identity);
    GX2SetAlphaTest(TRUE,GX2_COMPARE_FUNC_GREATER,0);
    GX2SetDepthOnlyControl(FALSE,FALSE,GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW,FALSE,FALSE);
    GX2SetColorControl(GX2_LOGIC_OP_COPY,0,FALSE,TRUE);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA,static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),
        static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0));
    if(quads) {
        unsigned atlas_bytes=atlas.surface.imageSize;
#ifdef MERCURYGX2_GPU_BATCHED
        // Slots are packed by rows; flush only occupied rows, including pitch.
        // Begin/DrawDone ownership still covers the complete allocation.
        atlas_bytes=((tiles+127)/128)*8*atlas.surface.pitch*4;
#endif
        auto *attributes=vertices;
        unsigned atlas_offset=0;
#ifdef MERCURYGX2_GPU_PIPELINE
        if(pipeline_enabled) {
            attributes+=batch_quad*4;
            atlas_offset=pipeline_dirty_first==MGX_GPU_TILES?0:(pipeline_dirty_first/128)*8*atlas.surface.pitch*4;
            atlas_bytes=pipeline_dirty_first==MGX_GPU_TILES?0:((pipeline_dirty_last+127)/128)*8*atlas.surface.pitch*4-atlas_offset;
        }
#endif
        const auto started=clock();
        if(atlas_bytes)GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,static_cast<uint8_t *>(atlas.surface.image)+atlas_offset,atlas_bytes);
#ifdef MERCURYGX2_GPU_PIPELINE
        if(pipeline_enabled) {pipeline_dirty_first=MGX_GPU_TILES;pipeline_dirty_last=0;}
#endif
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER,attributes,quads*4*sizeof(Vertex));
        const auto flushed=clock();
        if(started)stats.upload_ticks+=flushed-started;
        stats.atlas_bytes+=atlas_bytes;stats.vertex_bytes+=quads*4*sizeof(Vertex);
        GX2SetAttribBuffer(0,quads*4*sizeof(Vertex),sizeof(Vertex),attributes);
        GX2SetPixelTexture(&atlas,0);GX2SetPixelSampler(&sampler,0);
        GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,quads*4,0,1);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER,target.surface.image,target.surface.imageSize);
#ifdef MERCURYGX2_GPU_COMPOSITOR
    const bool deferred=compositor_pending_layer>=0;
    if(deferred) {if(!compositor_store())return nullptr;}
    else
#endif
    GX2CopySurface(&target.surface,0,0,&readback,0,0);
#ifdef MERCURYGX2_GPU_PIPELINE
    if(pipeline_enabled) {
        pipeline_pending=true;pipeline_quad=batch_quad+quads;
        if(deferred && pipeline_layer>=0) {
            ++stats.batches;stats.quads+=quads;++stats.deferred_joins;
            batch=false;*stride=readback.pitch*4;return static_cast<const uint8_t *>(read_image);
        }
    }
#endif
    const auto waiting=clock();
    if(!gpu_join()) {stats.error=2;stats.ready=0;return nullptr;}
    const auto completed=clock();
    // GPU -> CPU: invalidate, never flush stale CPU lines over GPU output.
#ifdef MERCURYGX2_GPU_COMPOSITOR
    if(!deferred)
#endif
    DCInvalidateRange(read_image,readback.imageSize);
    const auto invalidated=clock();
    if(waiting) {
        ++stats.sampled_batches;stats.wait_ticks+=completed-waiting;
        stats.invalidate_ticks+=invalidated-completed;
    }
#ifdef MERCURYGX2_GPU_COMPOSITOR
    if(!deferred) {
#endif
    stats.readback_bytes+=readback.imageSize;++stats.readbacks;
#ifdef MERCURYGX2_GPU_COMPOSITOR
    }
#endif
    batch=false;++stats.batches;stats.quads+=quads;
    *stride=readback.pitch*4;return static_cast<const uint8_t *>(read_image);
}
/* 78: the app is leaving after ProcUI took the GPU away (HOME -> Close with
   a game running). The release callbacks already joined everything this
   file submitted (GX2DrawDone); any further GX2 wait or command (join,
   context switch) can block forever without the foreground. */
static bool gpu_released=false;
extern "C" void mgx_vdp_gpu_foreground_lost() {gpu_released=true;}
extern "C" void mgx_vdp_gpu_abort() {
    if(gpu_released) {
        batch=false;
#ifdef MERCURYGX2_GPU_PIPELINE
        pipeline_pending=false;
#endif
        return;
    }
    bool needs_join=batch;
#ifdef MERCURYGX2_GPU_PIPELINE
    needs_join=needs_join || pipeline_pending;
#endif
    if(needs_join && !gpu_join()) {batch=true;stats.error=2;stats.ready=0;return;}
    batch=false;
}
extern "C" void mgx_vdp_gpu_shutdown() {
    mgx_vdp_gpu_abort();
    if(batch)return; // Keep allocations alive if the GPU cannot be joined.
    // coreinit/GX2 retains the current context for later register writes.
    // Restore a live libwhb context before freeing the offscreen shadow state.
    if(context && !gpu_released)GX2SetContextState(WHBGfxGetTVContextState());
    if(gpu_released)context=nullptr; /* GX2 may still point at it; the process ends */
#ifdef MERCURYGX2_GPU_COMPOSITOR
    compositor_shutdown();
#endif
    std::free(atlas.surface.image);std::free(target_image);std::free(read_image);std::free(upload_image);
    std::free(context);std::free(vertices);std::free(fetch);WHBGfxFreeShaderGroup(&shaders);
    atlas={};upload={};target={};readback={};shaders={};sampler={};
#ifdef MERCURYGX2_GPU_PIPELINE
    target_template={};
#endif
    context=nullptr;vertices=nullptr;fetch=target_image=read_image=upload_image=nullptr;
    target_capacity=read_capacity=upload_capacity=0;stats.ready=0;
}
extern "C" void mgx_vdp_gpu_stats(MgxGpuStats *out) {if(out)*out=stats;}
#ifdef MERCURYGX2_QUAD_TABLES
extern "C" void mgx_vdp_gpu_quad_tables(uint64_t out[4]) {out[0]=tables_on;out[1]=table_quads;out[2]=formula_quads;out[3]=table_mismatches;}
#endif
extern "C" void mgx_vdp_gpu_account(unsigned kind,int accelerated) {
    if(kind==1) {if(accelerated)++stats.vdp1_commands;else ++stats.vdp1_fallback;}
    else if(kind==2) {if(accelerated)++stats.vdp2_layers;else ++stats.vdp2_fallback;}
}

#ifdef MERCURYGX2_GPU_COMPOSITOR
#ifdef MERCURYGX2_VDP2_PRIORITY
#include "vdp_priority_compositor.inc"
#elif defined(MERCURYGX2_COMPOSITOR_LINEAR)
#include "vdp_linear_compositor.inc"
#else
#include "vdp_compositor.inc"
#endif
#endif
