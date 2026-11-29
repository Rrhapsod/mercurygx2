// SPDX-License-Identifier: GPL-2.0-only
/* WSOLA time stretch for MercuryGX2 sound output (see audio_stretch.h).
 *
 * Each step takes an input segment of SEQ frames starting at the nominal
 * position plus the offset k in [0,SEEK) whose first OVL frames best match
 * (normalized cross-correlation, both channels; coarse then fine search) the tail kept from
 * the previous step; outputs the crossfade of that tail into the segment head
 * and then the segment body (SEQ-OVL frames per step); keeps the segment's
 * last OVL frames as the next tail; advances the nominal position by
 * tempo*(SEQ-OVL). Written from the published description of the technique
 * (Verhelst & Roelands 1993; same structure as SoundTouch's TDStretch), no
 * code copied. Integer samples; double only for the input position. */
#include "audio_stretch.h"
#include <string.h>
enum { SEQ=MGX_STRETCH_SEQ,OVL=MGX_STRETCH_OVL,SEEK=MGX_STRETCH_SEEK,CAP=MGX_STRETCH_IN };
void mgx_stretch_reset(MgxStretch *s) {memset(s,0,sizeof(*s));}
uint32_t mgx_stretch_pending(const MgxStretch *s) {return s->in_count-(uint32_t)s->position;}
uint32_t mgx_stretch_space(const MgxStretch *s) {return CAP-s->in_count+(uint32_t)s->position;} /* consumed frames are reclaimable */
static void drop_consumed(MgxStretch *s,uint32_t at_least);
void mgx_stretch_push(MgxStretch *s,const int16_t *stereo,uint32_t n) {
    uint32_t take;
    if(n>CAP-s->in_count)drop_consumed(s,1);
    take=n<CAP-s->in_count?n:CAP-s->in_count;
    memcpy(s->in+s->in_count*2,stereo,take*4);s->in_count+=take;
    s->input_frames+=take;s->dropped_frames+=n-take;
}
/* Score of one candidate offset: normalized cross-correlation with s->mid
 * over both channels, every `step`-th frame. corr*|corr|/energy orders
 * candidates like corr/sqrt(energy) without a square root (Espresso has no
 * hardware fsqrt). Samples >>4; 79: 64-bit sums (full-scale stereo over
 * 441 frames reaches 3.7e9 and overflowed the old 32-bit energy sum). */
static float score(const MgxStretch *s,const int16_t *seg,uint32_t step) {
    int64_t corr=0,energy=1;uint32_t i;
    for(i=0;i<OVL*2;i+=step*2) {
        const int32_t a0=s->mid[i]>>4,b0=seg[i]>>4,a1=s->mid[i+1]>>4,b1=seg[i+1]>>4;
        corr+=a0*b0+a1*b1;energy+=b0*b0+b1*b1;
    }
    return (float)corr*(float)(corr<0?-corr:corr)/(float)energy;
}
/* Offset in [0,SEEK) whose next OVL frames best continue s->mid: coarse
 * search every 4th offset on every 4th frame, then +-3 offsets at full
 * resolution. Both channels count (a mono mix cancels anti-phase content). */
static uint32_t best_offset(const MgxStretch *s,uint32_t base) {
    uint32_t k,best=0,lo,hi;float best_score=-3.4e38f;
    for(k=0;k<SEEK;k+=4) {
        const float v=score(s,s->in+(base+k)*2,4);
        if(v>best_score) {best_score=v;best=k;}
    }
    lo=best>3?best-3:0;hi=best+3<SEEK-1?best+3:SEEK-1;best_score=-3.4e38f;
    for(k=lo;k<=hi;++k) {
        const float v=score(s,s->in+(base+k)*2,1);
        if(v>best_score) {best_score=v;best=k;}
    }
    return best;
}
/* Consumed input is removed in batches (one memmove per ~4096 frames instead
 * of one per segment); push compacts too when it needs the room. */
static void drop_consumed(MgxStretch *s,uint32_t at_least) {
    const uint32_t whole=(uint32_t)s->position;
    if(!whole || whole<at_least)return;
    memmove(s->in,s->in+whole*2,(s->in_count-whole)*4);
    s->in_count-=whole;s->position-=whole;
}
uint32_t mgx_stretch_pull(MgxStretch *s,int16_t *out,uint32_t max,double tempo) {
    uint32_t produced=0;
    if(tempo<0.3)tempo=0.3;else if(tempo>1.5)tempo=1.5;
    if(!s->primed) { // the first tail is plain input
        if(s->in_count<OVL)return 0;
        memcpy(s->mid,s->in,OVL*4);s->position=OVL;s->primed=1;
    }
    while(max-produced>=SEQ-OVL) {
        const uint32_t base=(uint32_t)s->position;
        uint32_t k,i;const int16_t *seg;
        if(base+SEEK+SEQ>s->in_count)break; // not enough input yet
        k=best_offset(s,base);seg=s->in+(base+k)*2;
        for(i=0;i<OVL;++i) {
            unsigned c;
            for(c=0;c<2;++c)out[(produced+i)*2+c]=(int16_t)(((int32_t)s->mid[i*2+c]*(int32_t)(OVL-i)+(int32_t)seg[i*2+c]*(int32_t)i)/OVL);
        }
        memcpy(out+(produced+OVL)*2,seg+OVL*2,(SEQ-2*OVL)*4);
        memcpy(s->mid,seg+(SEQ-OVL)*2,OVL*4);
        produced+=SEQ-OVL;++s->segments;
        s->position+=tempo*(SEQ-OVL);
        drop_consumed(s,4096);
    }
    s->output_frames+=produced;
    return produced;
}
