// SPDX-License-Identifier: GPL-2.0-or-later
// VDP2 on the GPU, GX2 backend (owner thread only).
//
// The core describes each image into a packet (src/core/vdp2gpu/vdp2gpu.h);
// at presentation the passes run on the GPU:
//   sprite window mask (points) -> six layer buffers (RG32UI PixelData) ->
//   compositor (RGBA8, persistent: interlaced fields keep the other lines).
// The shaders come from src/core/vdp2gpu/vdp2gpu_pixel.inc, the source the
// host reference model is validated with (tools/build_vdp2_shaders.py).
//
// Byte order (physical test 61): the CPU writes the tables big-endian and GX2
// sets no endian swap for texture formats, so the console GPU read every table
// word byte-reversed (Cemu 2.6 did not). At start-up a self-test draws known
// words through the same paths (pixel and vertex shader fetch, uniforms, the
// integer render target) and reads the result back; it picks the texture's
// own 8-in-32 swap or, failing that, the shader set that swaps the bytes. If
// neither passes, the VDP2 stays on the CPU renderer. A few images of the
// session are also compared with the C reference model (same source).
#include "vdp2_gpu.h"
#include "core/vdp2gpu/vdp2gpu.h"
#include "core/vdp2gpu/vdp2gpu_layout.h"
#include <coreinit/cache.h>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/draw.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <malloc.h>
#include <whb/gfx.h>
#include <whb/log.h>
#include <coreinit/time.h>
#include MERCURYGX2_VDP2_SHADERS_H
extern "C" int mgx_vg_model_image(const MgxVgPacket *pk,const uint32_t **image,int *width,int *height,int *first,int *inc);

extern "C" void GX2SampleBottomGPUCycle(int64_t *sample);
extern "C" uint64_t GX2GPUTimeToCPUTime(uint64_t gpu_time);
namespace {
enum PacketState { FREE, FILLING, READY, INFLIGHT };
struct Packet {
    MgxVgPacket p{};
    PacketState state=FREE;
    int64_t *ts=nullptr;    // GPU clock after each pass (TS_COUNT, GPU-written)
    GX2Texture vram{}, cram{}, desc{}, desc4{}, fb{};
};
constexpr unsigned packet_count=4; // filling, up to two ready, one in flight
Packet packets[packet_count];
Packet *ready_queue[packet_count]{};unsigned ready_count=0; // submitted, not drawn yet (in order)
}
int mgx_vg_debug=0; // AUTOTEST diagnostics (autotest.txt vgdebug=)
int mgx_vg_force=0;
int mgx_vg_bob=0;    // AUTOTEST (autotest.txt vgbob=1): interlace shown as on the console (bob + deinterlace)  // AUTOTEST (autotest.txt vgforce=): 1 plain+texture swap, 2 shader swap, 3 CPU renderer, 4 switch to it at the 2nd check
namespace {
struct Pass {
    WHBGfxShaderGroup group{};
    void *fetch=nullptr;
    int vs_size=-1, ps_hdr=-1, vs_hdr=-1, ps_dbg=-1;
    int ps_tex[12], vs_tex[4];
};
enum { P_LAYER, P_ROT, P_SPRITE, P_COMPOSE, P_MASK, P_DIFF, P_LAYER_PLAIN, P_ROT_PLAIN, P_LAYER_NOFX, P_ROT_NOFX, P_DEINT, P_COUNT };
Pass passes[P_COUNT];
const char *const ps_names[12]={"t_vram","t_cram","t_desc","t_fb","t_mask","t_l0","t_l1","t_l2","t_l3","t_l4","t_l5",nullptr};
const char *const vs_names[4]={"t_desc4","t_desc","t_fb","t_cram"};
GX2ContextState *context=nullptr;
GX2ColorBuffer layers[6]{}, mask{}, output{};
#ifdef MERCURYGX2_VG_CHECK
GX2ColorBuffer check{};
GX2Texture check_tex{};
#endif
GX2Texture layer_tex[6]{}, mask_tex{}, output_tex{};
/* 0.4.1: double-density interlace made whole (P_DEINT): the last three
   fields (copies of the compose output) and the whole picture shown. */
GX2ColorBuffer field_hist[3]{}, deint{};
GX2Texture field_hist_tex[3]{}, deint_tex{};
struct FieldInfo {bool valid;unsigned w,rows,first;};
FieldInfo field_info[3]{};
unsigned field_seq=0;
bool image_deint=false;
unsigned image_w=0, image_h=0;
unsigned image_field=0; /* 0.4.1: 0 whole image, 1 bob field of even lines, 2 of odd lines */
uint32_t stamp=0;
GX2Sampler point{};
float *rows_vb=nullptr; // 512 rows x 4 vertices x (x corner, row, y corner, 0), then 513 whole-image quads
/* 78: quads 512 + n of rows_vb cover rows 0..n at once (a_pos.z = 0 or n):
   the compositor draws a progressive image as one quad (per-row quads leave
   half of every 2x2 quad the GPU shades idle). */
constexpr unsigned VB_QUADS=512+513,VB_BYTES=VB_QUADS*4*16;
bool ready=false, have_image=false;
volatile bool disabled=false;   // GPU path withdrawn (self-test or image check): CPU renderer
bool swap_set=false, tex_endian=true, full_export=true;
const char *mode_name="OFF";
unsigned checks_done=0, checks_bad=0;
unsigned stats_images=0, stats_described=0, stats_waits=0, stats_begins=0, stats_submits=0;
/* 70: GPU time per pass, from the GPU clock written after each pass
 * (GX2SampleBottomGPUCycle, exported by gx2 but not declared by wut); read
 * once the packet's frame is joined. [0] start, [1] mask, [2..7] layers,
 * [8] compositor. */
constexpr unsigned TS_COUNT=9;
constexpr unsigned TS_BYTES=128; // TS_COUNT 64-bit samples (72 bytes), whole cache lines
uint64_t deint_frames=0, deint_full=0; /* 0.4.1: interlaced pictures made whole, with both earlier fields usable */
uint64_t pass_us[TS_COUNT]{}, pass_frames=0, clears_done=0, clears_skipped=0, plain_layers=0, nofx_layers=0, generic_layers=0, reused_layers=0;
/* 79: the "plain" scroll/rotation shaders have these header fields as
 * constants (tools/build_vdp2_shaders.py, PLAIN_FIELDS, same order); a layer
 * uses them only when its header holds exactly these values. */
constexpr struct {unsigned field, value;} plain_fields[]={{H_WCTL,0},{H_CCWCTL,0},{H_SPECIALCODE,0},{H_SCMODE,0},{H_SCFUNC,0},
    {H_LINESCREEN,0},{H_SHADOW_EN,0},{H_COLOROFFSET,0},{H_MOSX,1},{H_BADCYCLE,0},{H_VRSIZE,0}};
/* 0 generic, 1 "nofx" (all but the two window fields), 2 "plain" (all) */
int plain_header(const uint32_t *h) {
    for(unsigned k=2;k<sizeof(plain_fields)/sizeof(plain_fields[0]);++k)if(h[plain_fields[k].field]!=plain_fields[k].value)return 0;
    return h[plain_fields[0].field]==plain_fields[0].value && h[plain_fields[1].field]==plain_fields[1].value?2:1;
}
/* Extent of each layer buffer written since its last clear (0 = clean):
   a clear is needed only when the new draw does not cover it. */
unsigned layer_w[6]{704,704,704,704,704,704}, layer_h[6]{256,256,256,256,256,256};
/* 76: the image (MgxVgPacket::layer_base) whose layer L each buffer holds; 0: none known */
unsigned layer_base[6]{};
unsigned layer_half=0; /* 78: bit L: buffer L holds a hi-res rotation layer at half width (H_C_HALF) */

void *alloc(size_t size,size_t align) {
    void *p=memalign(align<256?256:align,size);
    if(p)std::memset(p,0,size);
    return p;
}
/* Word tables written by the CPU (big-endian words): 8-in-32 endian swap of
   the texture fetch, unless the shader swaps (swap_set). */
void table_endian(GX2Texture &t) {
    if(tex_endian)t.regs[2]=(t.regs[2]&~(3u<<12))|(2u<<12); // SQ_TEX_RESOURCE_WORD4.ENDIAN_SWAP = 8IN32
}
bool texture(GX2Texture &t,GX2SurfaceFormat format,unsigned w,unsigned h,void *memory,size_t bytes) {
    t={};
    t.surface.dim=GX2_SURFACE_DIM_TEXTURE_2D;t.surface.width=w;t.surface.height=h;t.surface.depth=1;
    t.surface.mipLevels=1;t.surface.format=format;t.surface.aa=GX2_AA_MODE1X;t.surface.use=GX2_SURFACE_USE_TEXTURE;
    t.surface.tileMode=GX2_TILE_MODE_LINEAR_ALIGNED;t.viewNumMips=1;t.viewNumSlices=1;
    t.compMap=GX2_COMP_MAP(GX2_SQ_SEL_R,GX2_SQ_SEL_G,GX2_SQ_SEL_B,GX2_SQ_SEL_A);
    GX2CalcSurfaceSizeAndAlignment(&t.surface);
    if(t.surface.pitch!=w || t.surface.imageSize>bytes)return false; // word tables are addressed as w-wide rows
    t.surface.image=memory;
    GX2InitTextureRegs(&t);
    table_endian(t);
    return true;
}
bool target(GX2ColorBuffer &cb,GX2Texture &t,GX2SurfaceFormat format,unsigned w,unsigned h,GX2TileMode tile) {
    cb={};
    cb.surface.dim=GX2_SURFACE_DIM_TEXTURE_2D;cb.surface.width=w;cb.surface.height=h;cb.surface.depth=1;
    cb.surface.mipLevels=1;cb.surface.format=format;cb.surface.aa=GX2_AA_MODE1X;
    cb.surface.use=static_cast<GX2SurfaceUse>(GX2_SURFACE_USE_TEXTURE|GX2_SURFACE_USE_COLOR_BUFFER);
    cb.surface.tileMode=tile;cb.viewNumSlices=1;
    GX2CalcSurfaceSizeAndAlignment(&cb.surface);
    cb.surface.image=alloc(cb.surface.imageSize,cb.surface.alignment);
    if(!cb.surface.image)return false;
    GX2InitColorBufferRegs(&cb);
    /* Integer targets hold 32-bit words: GX2 sets CB SOURCE_FORMAT to
       EXPORT_NORM for UINT formats, which the R6xx/R7xx documentation and
       Mesa reserve for <=8-bit normalized and <=16-bit float data; the full
       32-bit export is always valid (verified by the self-test). */
    if(full_export && (format>>8)==1)cb.regs[1]&=~(1u<<27);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU,cb.surface.image,cb.surface.imageSize);
    t={};
    t.surface=cb.surface;t.surface.use=GX2_SURFACE_USE_TEXTURE;
    t.viewNumMips=1;t.viewNumSlices=1;
    t.compMap=GX2_COMP_MAP(GX2_SQ_SEL_R,GX2_SQ_SEL_G,GX2_SQ_SEL_B,GX2_SQ_SEL_A);
    GX2InitTextureRegs(&t);
    return true;
}
int find_sampler(const GX2SamplerVar *vars,uint32_t count,const char *name) {
    for(uint32_t i=0;i<count;++i)if(!std::strcmp(vars[i].name,name))return static_cast<int>(vars[i].location);
    return -1;
}
int find_uniform(const GX2UniformVar *vars,uint32_t count,const char *name) {
    const size_t n=std::strlen(name);
    for(uint32_t i=0;i<count;++i)
        if(!std::strncmp(vars[i].name,name,n) && (vars[i].name[n]==0 || vars[i].name[n]=='['))return static_cast<int>(vars[i].offset);
    return -1;
}
bool load(Pass &pass,const uint8_t *gsh,bool attribute) {
    if(!WHBGfxLoadGFDShaderGroup(&pass.group,0,gsh))return false;
    if(attribute && !WHBGfxInitShaderAttribute(&pass.group,"a_pos",0,0,GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32))return false;
    const auto size=GX2CalcFetchShaderSizeEx(pass.group.numAttributes,GX2_FETCH_SHADER_TESSELLATION_NONE,GX2_TESSELLATION_MODE_DISCRETE);
    pass.fetch=alloc(size?size:256,GX2_SHADER_PROGRAM_ALIGNMENT);
    if(!pass.fetch)return false;
    GX2InitFetchShaderEx(&pass.group.fetchShader,static_cast<uint8_t *>(pass.fetch),pass.group.numAttributes,pass.group.attributes,
        GX2_FETCH_SHADER_TESSELLATION_NONE,GX2_TESSELLATION_MODE_DISCRETE);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER,pass.fetch,size?size:256);
    const auto *vs=pass.group.vertexShader;const auto *ps=pass.group.pixelShader;
    pass.vs_size=find_uniform(vs->uniformVars,vs->uniformVarCount,"u_size");
    pass.vs_hdr=find_uniform(vs->uniformVars,vs->uniformVarCount,"u_hdr");
    pass.ps_hdr=find_uniform(ps->uniformVars,ps->uniformVarCount,"u_hdr");
    pass.ps_dbg=find_uniform(ps->uniformVars,ps->uniformVarCount,"u_dbg");
    for(unsigned k=0;k<12;++k)pass.ps_tex[k]=ps_names[k]?find_sampler(ps->samplerVars,ps->samplerVarCount,ps_names[k]):-1;
    for(unsigned k=0;k<4;++k)pass.vs_tex[k]=find_sampler(vs->samplerVars,vs->samplerVarCount,vs_names[k]);
    return true;
}
/* Every table has one extra 1024-word row whose first word changes with
 * each image (stamp): Cemu detects CPU changes of a texture by hashing only
 * every 4th word and ignores GX2Invalidate, so without it a VRAM write outside
 * the sampled words is never reloaded there. On the console it is one store. */
constexpr unsigned pad_words=VG_TEX_W;
bool packet_init(Packet &k) {
    k.p.desc=static_cast<uint32_t *>(alloc((VG_DESC_WORDS+pad_words)*4,0x1000));
    k.p.vram=static_cast<uint32_t *>(alloc((VG_VRAM_WORDS+pad_words)*4,0x1000));
    k.p.cram=static_cast<uint32_t *>(alloc((VG_CRAM_WORDS+pad_words)*4,0x1000));
    k.p.fb=static_cast<uint32_t *>(alloc((VG_FB_WORDS+pad_words)*4,0x1000));
    k.ts=static_cast<int64_t *>(alloc(TS_BYTES,64)); // GPU-written samples, own cache lines
    if(k.ts)DCFlushRange(k.ts,TS_BYTES);
    if(!k.p.desc || !k.p.vram || !k.p.cram || !k.p.fb) {
        WHBLogPrintf("VDP2 GPU packet alloc failed desc=%p vram=%p cram=%p fb=%p ts=%p",(void *)k.p.desc,(void *)k.p.vram,(void *)k.p.cram,(void *)k.p.fb,(void *)k.ts);
        return false;
    }
    /* RGBA32UI views (4 words per texel): an R32UI view of the same words
       reads byte-reversed in Cemu 2.6, while RGBA32UI reads as on the console. */
    constexpr auto f=GX2_SURFACE_FORMAT_UINT_R32_G32_B32_A32;
    const bool ok=texture(k.vram,f,VG_TEX_W/4,VG_VRAM_WORDS/VG_TEX_W+1,k.p.vram,(VG_VRAM_WORDS+pad_words)*4) &&
           texture(k.cram,f,VG_TEX_W/4,VG_CRAM_WORDS/VG_TEX_W+1,k.p.cram,(VG_CRAM_WORDS+pad_words)*4) &&
           texture(k.desc4,f,VG_TEX_W/4,VG_DESC_WORDS/VG_TEX_W+1,k.p.desc,(VG_DESC_WORDS+pad_words)*4) &&
           texture(k.fb,f,VG_TEX_W/4,VG_FB_WORDS/VG_TEX_W+1,k.p.fb,(VG_FB_WORDS+pad_words)*4);
    k.desc=k.desc4;
    if(!ok)WHBLogPrintf("VDP2 GPU packet texture setup failed");
    return ok;
}
void bind_common(const Pass &pass,const Packet &k) {
    const GX2Texture *ps[12]={&k.vram,&k.cram,&k.desc,&k.fb,&mask_tex,&layer_tex[0],&layer_tex[1],&layer_tex[2],&layer_tex[3],&layer_tex[4],&layer_tex[5],nullptr};
    for(unsigned t=0;t<11;++t)if(pass.ps_tex[t]>=0) {GX2SetPixelTexture(ps[t],pass.ps_tex[t]);GX2SetPixelSampler(&point,pass.ps_tex[t]);}
    const GX2Texture *vs[4]={&k.desc4,&k.desc,&k.fb,&k.cram};
    for(unsigned t=0;t<4;++t)if(pass.vs_tex[t]>=0) {GX2SetVertexTexture(vs[t],pass.vs_tex[t]);GX2SetVertexSampler(&point,pass.vs_tex[t]);}
}
void use(const Pass &pass) {
    GX2SetFetchShader(&pass.group.fetchShader);
    GX2SetVertexShader(pass.group.vertexShader);
    GX2SetPixelShader(pass.group.pixelShader);
}
void set_target(GX2ColorBuffer &cb,unsigned w,unsigned h) {
    GX2SetColorBuffer(&cb,GX2_RENDER_TARGET_0);
    GX2SetViewport(0,0,float(cb.surface.width),float(cb.surface.height),0,1);
    GX2SetScissor(0,0,w,h);
}
void size_uniform(const Pass &pass,float w,float h,float drawn,float extra) {
    if(pass.vs_size<0)return;
    const float v[4]={w,h,drawn,extra};
    GX2SetVertexUniformReg(pass.vs_size,4,v);
}
void flush_target(GX2ColorBuffer &cb) {
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER|GX2_INVALIDATE_MODE_TEXTURE),cb.surface.image,cb.surface.imageSize);
}
void ts_mark(Packet &k,unsigned at) {if(k.ts)GX2SampleBottomGPUCycle(&k.ts[at]);}
/* The packet's frame is joined (INFLIGHT -> FREE): add its pass times. */
void ts_collect(Packet &k) {
    if(!k.ts)return;
    DCInvalidateRange(k.ts,TS_BYTES);
    if(k.ts[0]<=0 || k.ts[TS_COUNT-1]<=0) {for(unsigned i=0;i<TS_COUNT;++i)k.ts[i]=0;DCFlushRange(k.ts,TS_BYTES);return;}
    static unsigned raw_logged=0;
    if(raw_logged<2) { /* 71: raw clock values, to check the conversion on the console */
        ++raw_logged;
        WHBLogPrintf("GPU CLOCK raw first=%lld last=%lld cpu_first=%llu cpu_last=%llu cpu_of_delta=%llu",
            (long long)k.ts[0],(long long)k.ts[TS_COUNT-1],(unsigned long long)GX2GPUTimeToCPUTime(uint64_t(k.ts[0])),
            (unsigned long long)GX2GPUTimeToCPUTime(uint64_t(k.ts[TS_COUNT-1])),(unsigned long long)GX2GPUTimeToCPUTime(uint64_t(k.ts[TS_COUNT-1]-k.ts[0])));
    }
    int64_t prev=k.ts[0];
    for(unsigned i=1;i<TS_COUNT;++i) {
        if(k.ts[i]<=0)continue; // pass not run this image
        /* GX2GPUTimeToCPUTime maps a GPU clock reading to the CPU time base
           (scale and offset): convert both instants, then subtract. On a
           difference it added the offset (~1.2e11 us per pass in physical 70). */
        if(k.ts[i]>=prev)pass_us[i]+=OSTicksToMicroseconds(OSTime(GX2GPUTimeToCPUTime(uint64_t(k.ts[i]))-GX2GPUTimeToCPUTime(uint64_t(prev))));
        prev=k.ts[i];
    }
    ++pass_frames;
    for(unsigned i=0;i<TS_COUNT;++i)k.ts[i]=0;
    DCFlushRange(k.ts,TS_BYTES);
}
#ifdef MERCURYGX2_PAUSE_DUMP
Packet *last_described; /* 81: the latest drawn packet that described its layers (pause dump) */
#endif
void draw(Packet &k) {
    const MgxVgPacket &p=k.p;
#ifdef MERCURYGX2_PAUSE_DUMP
    if(p.described==1)last_described=&k;
#endif
    const uint32_t *d=p.desc;
    GX2SetContextState(context);
    /* CPU-written tables: flush the CPU cache and invalidate the GPU texture
       cache over them (also what tells Cemu to reload them). */
    ++stamp;
#ifdef MERCURYGX2_AUTOTEST
    if(p.described==1)
        for(unsigned w=0;w<pad_words;++w)k.p.vram[VG_VRAM_WORDS+w]=k.p.cram[VG_CRAM_WORDS+w]=k.p.fb[VG_FB_WORDS+w]=stamp;
    for(unsigned w=0;w<pad_words;++w)k.p.desc[VG_DESC_WORDS+w]=stamp; // Cemu samples every 4th or 12th word
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,k.p.desc+VG_DESC_WORDS,pad_words*4);
    if(p.described==1) {
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,k.p.vram+VG_VRAM_WORDS,pad_words*4);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,k.p.cram+VG_CRAM_WORDS,pad_words*4);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,k.p.fb+VG_FB_WORDS,pad_words*4);
    }
#endif
    /* VG_ASYNC (69): the core already wrote its CPU writes back (only what
       it wrote, on the writing core): invalidate the GPU texture cache only. */
    const auto mode=p.cpu_flushed?GX2_INVALIDATE_MODE_TEXTURE:GX2_INVALIDATE_MODE_CPU_TEXTURE;
    if(p.described==1) {
        GX2Invalidate(mode,k.p.vram,VG_VRAM_WORDS*4);
        GX2Invalidate(mode,k.p.cram,VG_CRAM_WORDS*4);
        GX2Invalidate(mode,k.p.fb,VG_FB_WORDS*4);
    }
    /* descriptor: headers and the rows written this image only */
    GX2Invalidate(mode,k.p.desc,8*VG_HDR_WORDS*4);
    for(unsigned L=0;L<7;++L) {
        const int rows=L==6||p.described==1?p.desc_rows[L]:0;
        if(rows>0)GX2Invalidate(mode,k.p.desc+VG_LINE(L,0),size_t(rows)*VG_LINE_WORDS*4);
    }
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
    GX2SetAlphaTest(FALSE,GX2_COMPARE_FUNC_ALWAYS,0);
    GX2SetDepthOnlyControl(FALSE,FALSE,GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW,FALSE,FALSE);
    GX2SetColorControl(GX2_LOGIC_OP_COPY,0,FALSE,TRUE);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA,static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),
        static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0));
    GX2SetAttribBuffer(0,VB_BYTES,16,rows_vb);
    ts_mark(k,0);
    if(p.described==2) {
        for(auto &cb:layers) {GX2ClearColor(&cb,0,0,0,0);GX2SetContextState(context);flush_target(cb);}
        for(unsigned L=0;L<6;++L)layer_w[L]=layer_h[L]=layer_base[L]=0;
        layer_half=0;
    }
    if(p.described==1) {
        ++stats_described;
        // Sprite window mask: rebuilt only while the sprite window is enabled
        // (vidsoft clears and writes it only then; otherwise it is stale).
        const int shb=VG_HDR(5);
        if(d[shb+H_SP_SWE]) {
            GX2ClearColor(&mask,0,0,0,0);
            GX2SetContextState(context);
            if(d[shb+H_KIND]==VG_KIND_SPRITE) {
                const Pass &m=passes[P_MASK];
                set_target(mask,VG_TEX_W,VG_MASK_BYTES/VG_TEX_W);
                use(m);bind_common(m,k);
                GX2SetVertexUniformReg(m.vs_hdr,VG_HDR_WORDS,d+shb);
                size_uniform(m,float(VG_TEX_W),float(VG_MASK_BYTES/VG_TEX_W),float(d[shb+H_WIDTH]),float(d[shb+H_ROWS]));
                GX2SetPointSize(1.0f,1.0f);GX2SetPointLimits(1.0f,1.0f);
                GX2DrawEx(GX2_PRIMITIVE_MODE_POINTS,d[shb+H_WIDTH]*d[shb+H_ROWS],0,1);
            }
            flush_target(mask);
        }
        ts_mark(k,1);
        for(unsigned L=0;L<6;++L) {
            const int hb=VG_HDR(L);
            const uint32_t kind=d[hb+H_KIND];
            const unsigned rows=d[hb+H_ROWS]<256?d[hb+H_ROWS]:256;
            /* 78: a hi-res rotation layer repeats each pixel twice: drawn at half width */
            const bool half=kind==VG_KIND_ROT && d[hb+H_HIRES]!=0;
            const unsigned full=d[hb+H_WIDTH]<704?d[hb+H_WIDTH]:704,width=half?(full+1)/2:full;
            /* 70: the layer passes write every pixel of width x rows (zero
               where the layer has none), so the buffer needs a clear only
               when what was written since the last one is not covered. */
            const bool draws=kind!=VG_KIND_NONE;
            const bool clear=draws?(layer_w[L]>width || layer_h[L]>rows):(layer_w[L] || layer_h[L]);
            if(clear) {
                GX2ClearColor(&layers[L],0,0,0,0);
                GX2SetContextState(context);
                layer_w[L]=layer_h[L]=layer_base[L]=0;layer_half&=~(1u<<L);++clears_done;
            } else ++clears_skipped;
            /* 76: same descriptor words and memory as the image this buffer
               holds (the core compares them): keep it */
            const bool keep=draws && kind!=VG_KIND_SPRITE && !clear && !mgx_vg_debug && p.layer_base[L] && p.layer_base[L]==layer_base[L] &&
                            layer_w[L]==width && layer_h[L]==rows && ((layer_half>>L)&1u)==unsigned(half);
            if(keep) {++reused_layers;ts_mark(k,2+L);continue;}
            layer_base[L]=draws && kind!=VG_KIND_SPRITE?p.layer_base[L]:0;
            if(draws) {
                const int plain=kind!=VG_KIND_SPRITE?plain_header(d+hb):0;
                if(kind!=VG_KIND_SPRITE) {if(plain==2)++plain_layers;else if(plain)++nofx_layers;else ++generic_layers;}
                const Pass &s=passes[kind==VG_KIND_SCROLL?(plain==2?P_LAYER_PLAIN:plain?P_LAYER_NOFX:P_LAYER):
                                     kind==VG_KIND_ROT?(plain==2?P_ROT_PLAIN:plain?P_ROT_NOFX:P_ROT):P_SPRITE];
                set_target(layers[L],(width+1)/2,rows*2); /* 78: row pairs (build_vdp2_shaders.py) */
                use(s);bind_common(s,k);
                GX2SetPixelUniformReg(s.ps_hdr,VG_HDR_WORDS,d+hb);
                if(s.ps_dbg>=0) {const int32_t dbg[4]={(mgx_vg_debug%10000)/100,0,0,0};GX2SetPixelUniformReg(s.ps_dbg,4,dbg);}
                size_uniform(s,float(layers[L].surface.width),float(layers[L].surface.height),float((width+1)/2),float(L));
                GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,rows*4,0,1);
                layer_w[L]=width;layer_h[L]=rows;
                layer_half=half?layer_half|(1u<<L):layer_half&~(1u<<L);
            }
            if(clear || draws)flush_target(layers[L]);
            ts_mark(k,2+L);
        }
    }
    const int chb=VG_HDR(VG_COMPOSE);
    if(d[chb+H_C_VALID]) {
        const Pass &c=passes[P_COMPOSE];
        const unsigned w=d[chb+H_VDP2W]<704?d[chb+H_VDP2W]:704,h=d[chb+H_VDP2H]<512?d[chb+H_VDP2H]:512;
        set_target(output,w,h);
        use(c);bind_common(c,k);
        if(c.ps_dbg>=0) {const int32_t dbg[4]={mgx_vg_debug%100==98||mgx_vg_debug%100==99?0:mgx_vg_debug%100,0,0,0};GX2SetPixelUniformReg(c.ps_dbg,4,dbg);}
        /* 79: only the rows of this field (COMPOSE_VS): first + n * step */
        const unsigned first=d[chb+H_C_ILLINE]<h?d[chb+H_C_ILLINE]:0,step=d[chb+H_C_ILINC]==2?2:1;
        const unsigned drawn_rows=(h-first+step-1)/step;
        /* 80: double-density interlace is shown field by field ("bob"); the
           AUTOTEST checks compare the woven image with the model's */
#ifdef MERCURYGX2_AUTOTEST
        const unsigned bob=mgx_vg_bob && step==2?1u:0u; /* vgbob=1 in autotest.txt (no image checks then) */
#else
        const unsigned bob=step==2?1u:0u;
#endif
        {   static uint32_t chdr[VG_HDR_WORDS];
            std::memcpy(chdr,d+chb,sizeof(chdr));chdr[H_C_HALF]=layer_half; /* 78 */
            chdr[H_C_BOB]=bob; /* 80 */
            GX2SetPixelUniformReg(c.ps_hdr,VG_HDR_WORDS,chdr);}
        if(bob) { /* 80: the field alone, as a half-height image (no combing between fields) */
            size_uniform(c,float(output.surface.width),float(output.surface.height),float(w),float(0+1024*1));
            GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,4,(512+drawn_rows)*4,1);
        } else {
            size_uniform(c,float(output.surface.width),float(output.surface.height),float(w),float(first+1024*step));
            if(step==1)GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,4,(512+drawn_rows)*4,1); /* 78: one quad */
            else GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,drawn_rows*4,0,1);
        }
        flush_target(output);
        image_w=w;image_h=bob?drawn_rows:h;image_field=bob?1u+first:0u;image_deint=false;
        if(bob && passes[P_DEINT].group.pixelShader) {
            /* 0.4.1: the whole picture from this field and the two before */
            const Pass &dp=passes[P_DEINT];
            const unsigned cur=field_seq%3,p1=(field_seq+2)%3,p2=(field_seq+1)%3;
            const FieldInfo &f1=field_info[p1],&f2=field_info[p2];
            const bool prev_ok=f1.valid && f1.w==w && f1.rows==drawn_rows && f1.first!=first;
            const bool prev2_ok=f2.valid && f2.w==w && f2.rows==drawn_rows && f2.first==first;
            set_target(deint,w,h);
            use(dp);
            const int tc=find_sampler(dp.group.pixelShader->samplerVars,dp.group.pixelShader->samplerVarCount,"t_cur");
            const int tp=find_sampler(dp.group.pixelShader->samplerVars,dp.group.pixelShader->samplerVarCount,"t_prev");
            const int tq=find_sampler(dp.group.pixelShader->samplerVars,dp.group.pixelShader->samplerVarCount,"t_prev2");
            const int ui=find_uniform(dp.group.pixelShader->uniformVars,dp.group.pixelShader->uniformVarCount,"u_info");
            if(tc>=0) {GX2SetPixelTexture(&output_tex,tc);GX2SetPixelSampler(&point,tc);}
            if(tp>=0) {GX2SetPixelTexture(&field_hist_tex[p1],tp);GX2SetPixelSampler(&point,tp);}
            if(tq>=0) {GX2SetPixelTexture(&field_hist_tex[p2],tq);GX2SetPixelSampler(&point,tq);}
            if(ui>=0) {const int32_t v[4]={int32_t(first),(prev_ok?1:0)|(prev2_ok?2:0),int32_t(drawn_rows),int32_t(w)};GX2SetPixelUniformReg(ui,4,v);}
            size_uniform(dp,float(deint.surface.width),float(deint.surface.height),float(w),0);
            GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,4,(512+h)*4,1);
            flush_target(deint);
            /* keep this field for the next two pictures (the slot read by
               neither pass of this one) */
            GX2CopySurface(&output.surface,0,0,&field_hist[cur].surface,0,0);
            flush_target(field_hist[cur]);
            field_info[cur]={true,w,drawn_rows,first};++field_seq;
            image_h=h;image_field=0;image_deint=true;
            ++deint_frames;if(prev_ok && prev2_ok)++deint_full;
        } else if(!bob) for(auto &f:field_info)f.valid=false;
        have_image=true;
    }
    ts_mark(k,8);
    /* GX2SampleBottomGPUCycle stores -1 through the CPU cache first: write
       it back now, before the GPU (flushed later) writes the samples. */
    if(k.ts)DCFlushRange(k.ts,TS_BYTES);
}
}

extern "C" void mgx_vg_cpu_flush(const void *address,unsigned bytes) {if(bytes)DCFlushRange(const_cast<void *>(address),bytes);}
extern "C" MgxVgPacket *mgx_vg_packet_begin(void) {
    if(!ready || disabled)return nullptr;
    ++stats_begins;
    for(unsigned pass=0;pass<2;++pass) {
        for(auto &k:packets)if(k.state==FREE) {
#ifdef MERCURYGX2_PAUSE_DUMP
            if(&k==last_described)last_described=nullptr; /* about to be rewritten */
#endif
            k.state=FILLING;k.p.described=0;k.p.cpu_flushed=0;return &k.p;}
        // All packets in use: the GPU is still drawing an older image.
        GX2DrawDone();++stats_waits;
        for(auto &k:packets)if(k.state==INFLIGHT) {ts_collect(k);k.state=FREE;}
    }
    return nullptr;
}
#ifdef MERCURYGX2_PAUSE_DUMP
/* 81: the packet of the last described image, as the GPU drew it, in the
   files of the host check (MGX_VG_PACKET): prefix-desc/vram/cram/fb.bin, raw
   memory (big-endian words). Owner thread, game paused. */
extern "C" int mgx_vg_dump_last(const char *prefix) {
    if(!last_described)return 0;
    const MgxVgPacket &p=last_described->p;
    const struct {const char *name;const void *data;unsigned bytes;} parts[]={
        {"desc",p.desc,VG_DESC_WORDS*4},{"vram",p.vram,VG_VRAM_WORDS*4},{"cram",p.cram,VG_CRAM_WORDS*4},{"fb",p.fb,VG_FB_WORDS*4}};
    int ok=1;
    for(const auto &part:parts) {
        char path[256];std::snprintf(path,sizeof(path),"%s-%s.bin",prefix,part.name);
        FILE *f=std::fopen(path,"wb");
        if(!f) {ok=0;continue;}
        if(std::fwrite(part.data,1,part.bytes,f)!=part.bytes)ok=0;
        if(std::fclose(f))ok=0;
    }
    /* 0.4.1 (round 96): the picture the console GPU composed last (the deint
       target for a woven interlaced image), as prefix-screen.ppm, to compare
       with the same packet drawn on a PC GPU (gl_check.py). Linear RGBA8. */
    const GX2ColorBuffer &src=image_deint?deint:output;
    if(src.surface.image && image_w && image_h && GX2DrawDone()) {
        DCInvalidateRange(src.surface.image,src.surface.imageSize);
        char path[256];std::snprintf(path,sizeof(path),"%s-screen.ppm",prefix);
        if(FILE *f=std::fopen(path,"wb")) {
            const unsigned w=image_w<=704?image_w:704,h=image_h<=512?image_h:512;
            std::fprintf(f,"P6\n%u %u\n255\n",w,h);
            static uint8_t row[704*3];
            for(unsigned y=0;y<h;++y) {
                const auto *s=static_cast<const uint8_t *>(src.surface.image)+size_t(y)*src.surface.pitch*4;
                for(unsigned x=0;x<w;++x) {row[x*3]=s[x*4];row[x*3+1]=s[x*4+1];row[x*3+2]=s[x*4+2];}
                if(std::fwrite(row,3,w,f)!=w)ok=0;
            }
            if(std::fclose(f))ok=0;
        } else ok=0;
    }
    return ok;
}
#endif
extern "C" void mgx_vg_packet_submit(MgxVgPacket *packet,const void *) {
    for(auto &k:packets)if(&k.p==packet) {
        /* Every image is drawn, presented or not: interlaced fields
           accumulate in the persistent output, as in Titan's dispbuffer. */
        k.state=READY;ready_queue[ready_count++]=&k;++stats_submits;
        return;
    }
}

namespace {
uint32_t bswap32(uint32_t v) {return (v>>24)|((v>>8)&0xFF00u)|((v&0xFF00u)<<8)|(v<<24);}
uint32_t pattern(unsigned k) {return k*0x9E3779B1u+0x13579BDFu;} // distinct bytes, not palindromic
enum SelftestResult { ST_PASS, ST_FAIL, ST_UNREADABLE };
struct Selftest { SelftestResult result; bool cb_rev, tex, tex_rev, vs, uni, rt; uint32_t w[32]; };
/* One configuration (shader set, texture endian swap, integer export) drawn
   into an 8x1 linear RGBA32UI target and read back by the CPU (see the
   selftest shaders in tools/build_vdp2_shaders.py). */
Selftest selftest_run(bool swap,bool endian,bool full) {
    Selftest r{};r.result=ST_FAIL;
    swap_set=swap;tex_endian=endian;full_export=full;
    Pass st{};
    GX2Texture table{}, rt_tex{}, out_tex{};
    GX2ColorBuffer rt{}, out{};
    constexpr unsigned words=8*VG_TEX_W; // 3 rows used; room for any row padding
    uint32_t *mem=static_cast<uint32_t *>(alloc(words*4,0x1000));
    const uint32_t hdr0[4]={0x0BADF00Du,0x12345678u,0x9ABCDEF0u,0x00C0FFEEu};
    bool ok=mem && load(st,swap?vg_selftest_swap_gsh:vg_selftest_gsh,true) &&
            texture(table,GX2_SURFACE_FORMAT_UINT_R32_G32_B32_A32,VG_TEX_W/4,3,mem,words*4) &&
            target(rt,rt_tex,GX2_SURFACE_FORMAT_UINT_R32_G32,8,8,GX2_TILE_MODE_DEFAULT) &&
            target(out,out_tex,GX2_SURFACE_FORMAT_UINT_R32_G32_B32_A32,8,1,GX2_TILE_MODE_LINEAR_ALIGNED);
    if(ok) {
        for(unsigned k=0;k<words;++k)mem[k]=pattern(k);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE,mem,words*4);
        auto *o=static_cast<uint32_t *>(out.surface.image);
        for(unsigned k=0;k<32;++k)o[k]=0xC0DEC0DEu;
        DCFlushRange(o,out.surface.imageSize);
        GX2SetContextState(context);
        GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
        GX2SetAlphaTest(FALSE,GX2_COMPARE_FUNC_ALWAYS,0);
        GX2SetDepthOnlyControl(FALSE,FALSE,GX2_COMPARE_FUNC_ALWAYS);
        GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW,FALSE,FALSE);
        GX2SetColorControl(GX2_LOGIC_OP_COPY,0,FALSE,TRUE);
        GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA,static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),
            static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0),static_cast<GX2ChannelMask>(0));
        GX2SetAttribBuffer(0,512*4*16,16,rows_vb);
        const auto *ps=st.group.pixelShader;const auto *vs=st.group.vertexShader;
        const int t_desc=find_sampler(ps->samplerVars,ps->samplerVarCount,"t_desc");
        const int t_l0=find_sampler(ps->samplerVars,ps->samplerVarCount,"t_l0");
        const int t_desc4=find_sampler(vs->samplerVars,vs->samplerVarCount,"t_desc4");
        for(unsigned pass=0;pass<2;++pass) {
            GX2ColorBuffer &cb=pass?out:rt;
            set_target(cb,8,1);
            use(st);
            if(t_desc>=0) {GX2SetPixelTexture(&table,t_desc);GX2SetPixelSampler(&point,t_desc);}
            if(t_l0>=0) {GX2SetPixelTexture(pass?&rt_tex:&table,t_l0);GX2SetPixelSampler(&point,t_l0);}
            if(t_desc4>=0) {GX2SetVertexTexture(&table,t_desc4);GX2SetVertexSampler(&point,t_desc4);}
            if(st.ps_hdr>=0)GX2SetPixelUniformReg(st.ps_hdr,4,hdr0);
            if(st.ps_dbg>=0) {const int32_t dbg[4]={pass?0:1,0,0,0};GX2SetPixelUniformReg(st.ps_dbg,4,dbg);}
            size_uniform(st,float(cb.surface.width),float(cb.surface.height),8.0f,0.0f);
            GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,4,0,1);
            flush_target(cb);
        }
        GX2DrawDone();
        DCInvalidateRange(o,out.surface.imageSize);
        for(unsigned k=0;k<32;++k)r.w[k]=o[k];
        bool canary=true;
        for(unsigned k=0;k<32;++k)if(r.w[k]!=0xC0DEC0DEu)canary=false;
        if(canary)r.result=ST_UNREADABLE;
        else if(r.w[0]==0x11223344u || r.w[0]==0x44332211u) {
            r.cb_rev=r.w[0]==0x44332211u;
            auto un=[&](unsigned k){return r.cb_rev?bswap32(r.w[k]):r.w[k];};
            const uint32_t far[4]={pattern(1029),pattern(2050),pattern(1023),pattern(2047)};
            const uint32_t rtv[4]={0x89ABCDEFu,0x12345678u,0xFEDCBA98u,0x0F1E2D3Cu};
            r.tex=r.tex_rev=r.vs=r.uni=r.rt=true;
            for(unsigned c=0;c<4;++c) {
                if(un(4+c)!=pattern(c) || un(20+c)!=far[c])r.tex=false;
                if(un(4+c)!=bswap32(pattern(c)))r.tex_rev=false;
                if(un(8+c)!=pattern(4+c))r.vs=false;
                if(un(12+c)!=hdr0[c])r.uni=false;
                if(un(16+c)!=rtv[c])r.rt=false;
            }
            if(r.tex && r.vs && r.uni && r.rt)r.result=ST_PASS;
        }
    }
    WHBLogPrintf("VDP2 GPU SELFTEST set=%s tex_endian=%s export=%s loaded=%d result=%s cb_order=%s tex=%d tex_reversed=%d vs_fetch=%d uniforms=%d int_target=%d"
        " raw: tex=%08x,%08x vs=%08x uni=%08x rt=%08x,%08x far=%08x expect_tex=%08x,%08x",
        swap?"SHADER_BSWAP":"PLAIN",endian?"8IN32":"NONE",full?"FULL":"GX2_DEFAULT",ok?1:0,
        r.result==ST_PASS?"PASS":r.result==ST_UNREADABLE?"UNREADABLE":"FAIL",r.cb_rev?"REVERSED":"CPU",
        r.tex?1:0,r.tex_rev?1:0,r.vs?1:0,r.uni?1:0,r.rt?1:0,
        unsigned(r.w[4]),unsigned(r.w[5]),unsigned(r.w[8]),unsigned(r.w[12]),unsigned(r.w[16]),unsigned(r.w[17]),unsigned(r.w[20]),
        unsigned(pattern(0)),unsigned(pattern(1)));
    if(st.group.vertexShader || st.group.pixelShader)WHBGfxFreeShaderGroup(&st.group);
    std::free(st.fetch);std::free(mem);std::free(rt.surface.image);std::free(out.surface.image);
    return r;
}
/* Chooses the configuration: the texture's own byte swap with the shaders of
   build 61, else the byte-swapping shader set; with the full 32-bit export of
   integer targets, else GX2's. False: no configuration passed. */
bool choose_mode() {
    if(mgx_vg_force==1 || mgx_vg_force==2) {
        swap_set=mgx_vg_force==2;tex_endian=!swap_set;full_export=true;
        mode_name=swap_set?"SHADER_BSWAP (forced)":"TEXTURE_8IN32 (forced)";
        return true;
    }
    if(mgx_vg_force==3) {mode_name="OFF (forced)";return false;}
    static const struct {bool swap, endian, full; const char *name;} cfg[]={
        {false,true,true,"TEXTURE_8IN32"},{true,false,true,"SHADER_BSWAP"},
        {false,true,false,"TEXTURE_8IN32 export=GX2"},{true,false,false,"SHADER_BSWAP export=GX2"}};
    for(const auto &c:cfg) {
        const Selftest r=selftest_run(c.swap,c.endian,c.full);
        if(r.result==ST_UNREADABLE) {
            /* No write-back of render targets to memory (the Cemu bench):
               keep build 61's configuration, verified there. */
            swap_set=false;tex_endian=true;full_export=true;mode_name="TEXTURE_8IN32 (not verified: no read-back)";
            return true;
        }
        if(r.result==ST_PASS) {swap_set=c.swap;tex_endian=c.endian;full_export=c.full;mode_name=c.name;return true;}
    }
    mode_name="OFF (self-test failed)";
    return false;
}
/* Image check: the C reference model (same source as the shaders) over the
   packet, compared with the GPU image read back. Only a few images per
   session (the model takes a fraction of a second on the CPU). */
constexpr unsigned check_at[]={30,300,1200,3000,6000};
uint8_t *out_row(unsigned y) {return static_cast<uint8_t *>(output.surface.image)+size_t(y)*output.surface.pitch*4;}
bool check_due(const Packet &k) {
#ifdef MERCURYGX2_VG_CHECK
    (void)k;return false; // the VG_CHECK build runs the model on the core thread
#else
    if(k.p.described!=1 || !k.p.desc[VG_HDR(VG_COMPOSE)+H_C_VALID] || checks_done>=sizeof(check_at)/sizeof(check_at[0]))return false;
    /* 0.4.1: not on a double-density interlaced image: the output holds the
       field alone (bob), the check reads display lines */
    if(k.p.desc[VG_HDR(VG_COMPOSE)+H_C_ILINC]==2)return false;
    return stats_described+1>=check_at[checks_done];
#endif
}
void check_prepare(const Packet &k) {
    const uint32_t *d=k.p.desc;const int chb=VG_HDR(VG_COMPOSE);
    const unsigned w=d[chb+H_VDP2W]<704?d[chb+H_VDP2W]:704,h=d[chb+H_VDP2H]<512?d[chb+H_VDP2H]:512;
    for(unsigned y=d[chb+H_C_ILLINE];y<h;y+=d[chb+H_C_ILINC]?d[chb+H_C_ILINC]:1) {
        uint8_t *row=out_row(y);
        std::memset(row,0xA5,w*4);
        DCFlushRange(row,w*4);
    }
}
void check_image(const Packet &k) {
    const unsigned image=stats_described;
    ++checks_done;
    GX2DrawDone();
    const OSTime t0=OSGetSystemTime();
    const uint32_t *model=nullptr;int w=0,h=0,first=0,inc=1;
    if(!mgx_vg_model_image(&k.p,&model,&w,&h,&first,&inc) || w<=0 || w>704 || h<=0 || h>512) {
        WHBLogPrintf("VDP2 GPU CHECK image=%u skipped (no composed image)",image);return;
    }
    const unsigned model_ms=unsigned(OSTicksToMilliseconds(OSGetSystemTime()-t0));
    unsigned compared=0,differing=0,canary=0,lit=0,fx=0,fy=0;uint32_t fg=0,fm=0;
    for(int y=first;y<h;y+=inc) {
        uint8_t *row=out_row(unsigned(y));
        DCInvalidateRange(row,unsigned(w)*4);
        for(int x=0;x<w;++x) {
            const uint8_t *g=row+x*4;const uint32_t m=model[y*w+x];
            const uint32_t gv=uint32_t(g[0])|(uint32_t(g[1])<<8)|(uint32_t(g[2])<<16);
            ++compared;
            if(gv==0xA5A5A5u)++canary;
            if(m&0xFFFFFFu)++lit;
            if(gv!=(m&0xFFFFFFu)) {
                if(!differing) {fx=unsigned(x);fy=unsigned(y);fg=gv;fm=m&0xFFFFFFu;}
                ++differing;
            }
        }
    }
    const bool unreadable=compared && canary==compared;
    WHBLogPrintf("VDP2 GPU CHECK image=%u size=%dx%d first=%d inc=%d compared=%u model_non_black=%u differing=%u%s first_diff=%u,%u gpu=%06x model=%06x model_ms=%u mode=%s",
        image,w,h,first,inc,compared,lit,differing,unreadable?" (no read-back)":"",fx,fy,unsigned(fg),unsigned(fm),model_ms,mode_name);
    if(mgx_vg_force==4 && checks_done>=2)checks_bad=2,differing=compared; // AUTOTEST: the switch to the CPU renderer
    if(!unreadable && differing*4>compared && ++checks_bad>=2) {
        disabled=true;mode_name="OFF (image checks failed)";
        WHBLogPrintf("VDP2 GPU OFF reason=image_checks bad=%u of %u: VDP2 back on the CPU renderer",checks_bad,checks_done);
    }
}
}

namespace mercury {
bool vdp2_gpu_active() {return ready && !disabled;}
const char *vdp2_gpu_mode() {return mode_name;}
bool vdp2_gpu_init() {
    if(ready)return true;
    int fail_step=0;
    disabled=false;checks_done=checks_bad=0;
    context=static_cast<GX2ContextState *>(alloc(sizeof(GX2ContextState),GX2_CONTEXT_STATE_ALIGNMENT));
    if(!context){fail_step=__LINE__;goto fail;}
    GX2SetupContextStateEx(context,TRUE);
    GX2InitSampler(&point,GX2_TEX_CLAMP_MODE_CLAMP,GX2_TEX_XY_FILTER_MODE_POINT);
    rows_vb=static_cast<float *>(alloc(VB_BYTES,GX2_VERTEX_BUFFER_ALIGNMENT));
    if(!rows_vb){fail_step=__LINE__;goto fail;}
    for(unsigned r=0;r<512;++r) {
        const float q[16]={0,float(r),0,0, 0,float(r),1,0, 1,float(r),1,0, 1,float(r),0,0};
        std::memcpy(rows_vb+r*16,q,sizeof(q));
    }
    for(unsigned n=0;n<=512;++n) {
        const float q[16]={0,0,0,0, 0,0,float(n),0, 1,0,float(n),0, 1,0,0,0};
        std::memcpy(rows_vb+(512+n)*16,q,sizeof(q));
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER,rows_vb,VB_BYTES);
    if(!choose_mode()) {
        WHBLogPrintf("VDP2 GPU MODE %s: the VDP2 stays on the CPU renderer",mode_name);
        {fail_step=__LINE__;goto fail;}
    }
    WHBLogPrintf("VDP2 GPU MODE %s",mode_name);
    for(auto &k:packets)if(!packet_init(k)){fail_step=__LINE__;goto fail;}
    for(unsigned L=0;L<6;++L)if(!target(layers[L],layer_tex[L],GX2_SURFACE_FORMAT_UINT_R32_G32,352,512,GX2_TILE_MODE_DEFAULT)){fail_step=__LINE__;goto fail;} // 78: row pairs
    if(!target(mask,mask_tex,GX2_SURFACE_FORMAT_UINT_R8,VG_TEX_W,VG_MASK_BYTES/VG_TEX_W,GX2_TILE_MODE_LINEAR_ALIGNED)){fail_step=__LINE__;goto fail;}
    if(!target(output,output_tex,GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8,704,512,GX2_TILE_MODE_LINEAR_ALIGNED)){fail_step=__LINE__;goto fail;}
    output_tex.compMap=GX2_COMP_MAP(GX2_SQ_SEL_R,GX2_SQ_SEL_G,GX2_SQ_SEL_B,GX2_SQ_SEL_1); // display: opaque, as the CPU presenter
    GX2InitTextureRegs(&output_tex);
    for(unsigned f=0;f<3;++f)if(!target(field_hist[f],field_hist_tex[f],GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8,704,512,GX2_TILE_MODE_LINEAR_ALIGNED)){fail_step=__LINE__;goto fail;}
    if(!target(deint,deint_tex,GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8,704,512,GX2_TILE_MODE_LINEAR_ALIGNED)){fail_step=__LINE__;goto fail;}
    deint_tex.compMap=output_tex.compMap;GX2InitTextureRegs(&deint_tex);
    for(auto &f:field_info)f.valid=false;
    if(swap_set) {
        if(!load(passes[P_LAYER],vg_layer_swap_gsh,true) || !load(passes[P_ROT],vg_rot_swap_gsh,true) || !load(passes[P_SPRITE],vg_sprite_swap_gsh,true) ||
           !load(passes[P_COMPOSE],vg_compose_swap_gsh,true) || !load(passes[P_MASK],vg_mask_swap_gsh,false) ||
           !load(passes[P_LAYER_PLAIN],vg_layer_plain_swap_gsh,true) || !load(passes[P_ROT_PLAIN],vg_rot_plain_swap_gsh,true) ||
           !load(passes[P_LAYER_NOFX],vg_layer_nofx_swap_gsh,true) || !load(passes[P_ROT_NOFX],vg_rot_nofx_swap_gsh,true)){fail_step=__LINE__;goto fail;}
    } else if(!load(passes[P_LAYER],vg_layer_gsh,true) || !load(passes[P_ROT],vg_rot_gsh,true) || !load(passes[P_SPRITE],vg_sprite_gsh,true) ||
       !load(passes[P_COMPOSE],vg_compose_gsh,true) || !load(passes[P_MASK],vg_mask_gsh,false) ||
       !load(passes[P_LAYER_PLAIN],vg_layer_plain_gsh,true) || !load(passes[P_ROT_PLAIN],vg_rot_plain_gsh,true) ||
       !load(passes[P_LAYER_NOFX],vg_layer_nofx_gsh,true) || !load(passes[P_ROT_NOFX],vg_rot_nofx_gsh,true)){fail_step=__LINE__;goto fail;}
    if(!load(passes[P_DEINT],vg_deint_gsh,true)){fail_step=__LINE__;goto fail;}
#ifdef MERCURYGX2_VG_CHECK
    if(!load(passes[P_DIFF],vg_diff_gsh,true)){fail_step=__LINE__;goto fail;}
    if(!target(check,check_tex,GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8,704,512,GX2_TILE_MODE_LINEAR_ALIGNED)){fail_step=__LINE__;goto fail;}
#endif
    for(unsigned k=0;k<P_COUNT;++k) {
        const Pass &q=passes[k];
        if(!q.group.pixelShader)continue; // the check pass exists only in VG_CHECK builds
        WHBLogPrintf("VDP2 GPU pass=%u ps_tex=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d vs_tex=%d,%d,%d,%d ps_hdr=%d vs_hdr=%d vs_size=%d ps_dbg=%d ps_samplers=%u",
            k,q.ps_tex[0],q.ps_tex[1],q.ps_tex[2],q.ps_tex[3],q.ps_tex[4],q.ps_tex[5],q.ps_tex[6],q.ps_tex[7],q.ps_tex[8],q.ps_tex[9],q.ps_tex[10],
            q.vs_tex[0],q.vs_tex[1],q.vs_tex[2],q.vs_tex[3],q.ps_hdr,q.vs_hdr,q.vs_size,q.ps_dbg,unsigned(q.group.pixelShader->samplerVarCount));
    }
    ready=true;
    return true;
fail:
    WHBLogPrintf("VDP2 GPU INIT FAIL source_line=%d",fail_step);
    if(std::strncmp(mode_name,"OFF",3))mode_name="OFF (initialization failed)";
    vdp2_gpu_shutdown();
    return false;
}
/* Owner thread, inside the frame's render (before the TV/DRC targets):
 * draws the latest image if any. Returns the texture to present or null. */
unsigned vdp2_gpu_field() {return image_field;}
const GX2Texture *vdp2_gpu_frame(unsigned *width,unsigned *height) {
    if(!ready || disabled)return nullptr;
    if(ready_count) {
        for(auto &k:packets)if(k.state==INFLIGHT) {ts_collect(k);k.state=FREE;} // the caller joined the previous frame
        for(unsigned n=0;n<ready_count;++n) {
            Packet &k=*ready_queue[n];
            const bool check=check_due(k);
            if(check)check_prepare(k);
            draw(k);
            if(check)check_image(k);
            k.state=INFLIGHT;
            ++stats_images;
        }
        ready_count=0;
        if(disabled)return nullptr;
    }
    /* The whole 704x512 target is returned (the image is its top-left
       width x height): a smaller view of a render target is not recognised as
       the same surface by Cemu, which has no render-target writeback. */
    *width=image_w;*height=image_h;
    return have_image?(image_deint?&deint_tex:&output_tex):nullptr;
}
#ifdef MERCURYGX2_VG_CHECK
/* AUTOTEST check: the GPU image against ref (the CPU renderer's image of the
 * same frame, width x height); returns the 704x512 check texture. */
const GX2Texture *vdp2_gpu_check(const GX2Texture *ref,unsigned width,unsigned height) {
    if(!ready || !have_image || !ref || width>704 || height>512)return nullptr;
    const Pass &c=passes[P_DIFF];
    GX2SetContextState(context);
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
    GX2SetAlphaTest(FALSE,GX2_COMPARE_FUNC_ALWAYS,0);
    GX2SetDepthOnlyControl(FALSE,FALSE,GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW,FALSE,FALSE);
    GX2SetColorControl(GX2_LOGIC_OP_COPY,0,FALSE,TRUE);
    GX2SetAttribBuffer(0,512*4*16,16,rows_vb);
    set_target(check,width,height);
    use(c);
    const int tg=find_sampler(c.group.pixelShader->samplerVars,c.group.pixelShader->samplerVarCount,"t_gpu");
    const int tr=find_sampler(c.group.pixelShader->samplerVars,c.group.pixelShader->samplerVarCount,"t_ref");
    const int ur=find_uniform(c.group.pixelShader->uniformVars,c.group.pixelShader->uniformVarCount,"u_ref");
    if(tg>=0) {GX2SetPixelTexture(&output_tex,tg);GX2SetPixelSampler(&point,tg);}
    if(tr>=0) {GX2SetPixelTexture(ref,tr);GX2SetPixelSampler(&point,tr);}
    if(ur>=0) {const int32_t v[4]={int32_t(width),int32_t(height),0,0};GX2SetPixelUniformReg(ur,4,v);}
    size_uniform(c,float(check.surface.width),float(check.surface.height),float(width),0);
    GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS,height*4,0,1);
    flush_target(check);
    return &check_tex;
}
#endif
extern "C" void mgx_vg_session_reset(void) {have_image=false;}
void vdp2_gpu_joined() {for(auto &k:packets)if(k.state==INFLIGHT) {ts_collect(k);k.state=FREE;}}
void vdp2_gpu_pass_stats(uint64_t out[15]) {
    for(unsigned i=0;i<TS_COUNT;++i)out[i]=pass_us[i];
    out[0]=pass_frames;out[9]=clears_done;out[10]=clears_skipped;out[11]=plain_layers;out[12]=nofx_layers;out[13]=generic_layers;out[14]=reused_layers;
}
void vdp2_gpu_deint_stats(uint64_t out[2]) {out[0]=deint_frames;out[1]=deint_full;}
Vdp2GpuStats vdp2_gpu_stats() {return {stats_begins,stats_submits,stats_images,stats_described,stats_waits,ready && !disabled,checks_done,checks_bad,mode_name};}
void vdp2_gpu_shutdown() {
    // Callers join the GPU first (video shutdown); nothing here waits on GX2.
    ready=false;have_image=false;ready_count=0;disabled=false;
    for(auto &pass:passes) {
        if(pass.group.vertexShader || pass.group.pixelShader)WHBGfxFreeShaderGroup(&pass.group);
        std::free(pass.fetch);pass=Pass{};
    }
    for(auto &k:packets) {
        std::free(k.p.desc);std::free(k.p.vram);std::free(k.p.cram);std::free(k.p.fb);std::free(k.ts);k=Packet{};
    }
    for(auto &cb:layers) {std::free(cb.surface.image);cb={};}
    std::free(mask.surface.image);mask={};
    std::free(output.surface.image);output={};
    for(auto &f:field_hist) {std::free(f.surface.image);f={};}
    std::free(deint.surface.image);deint={};image_deint=false;
#ifdef MERCURYGX2_VG_CHECK
    std::free(check.surface.image);check={};
#endif
    std::free(rows_vb);rows_vb=nullptr;
    std::free(context);context=nullptr;
}
}
