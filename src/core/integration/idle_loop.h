// SPDX-License-Identifier: GPL-2.0-only
#pragma once
/* Idle (wait) loops of a SH-2, decided at slice start.
 *
 * Within one slice nothing but the CPU itself changes the state it reads: the
 * other CPU, DMA, timers and devices run between slices, and interrupts are
 * accepted at slice start (Yabause scheduling, Seta adapter). A loop whose
 * iteration, started from the loop head, comes back to the head with exactly
 * the registers and memory it started from repeats identically to the end of
 * the slice, so the slice can be consumed at once with that state.
 *
 * mgx_idle_check runs two passes of one iteration over a private overlay of
 * the memory it writes: pass 1 from the real state (S0 -> S1, writes W1),
 * pass 2 from S1 over memory+W1. The loop is idle when pass 2 returns to the
 * head with S2 == S1 and every pass-2 write stores the value already there.
 * The caller then commits W1 (real memory writes, in order) and S1.
 *
 * Covered: the integer/load/store/branch subset games use in wait loops
 * (mov variants incl. PC-relative and @Rm+/@-Rn, arithmetic/logic/shift/
 * compare, dt, delayed branches, bsr/jsr/rts/jmp/braf/bsrf, PR/GBR moves and
 * GBR-relative accesses). Anything else (SR, MAC, division, trapa, sleep,
 * PC-relative operands in delay slots) makes the check fail, and the loop
 * runs normally. Reads are allowed from work RAM, BIOS ROM, the CPU's own FRT
 * registers and VDP1 EDSR (bus.read decides); writes only to work RAM.
 *
 * A cache keeps the last idle loop of a CPU: if the CPU is again at its head
 * with state S1 and every value the loop read and wrote is unchanged, the
 * loop is idle without running the passes. */
#include <stdint.h>
#include <string.h>

#define MGX_IDLE_MAX_STEPS 128u
#define MGX_IDLE_MAX_WRITES 48u
#define MGX_IDLE_MAX_READS 64u
#define MGX_IDLE_MAX_PCS 256u

#include "regs16.h"
typedef struct {uint32_t r[16],pr,gbr;uint32_t t;} MgxIdleRegs;
typedef struct {uint32_t a;uint32_t v;uint8_t size;} MgxIdleAccess;
typedef struct {
    /* read: 1 if a may be read (value in *v, sign/zero not applied, size 1/2/4);
       write_ok: 1 if a may be written; fetch: 1 with the opcode at a. */
    int (*read)(void *ctx,uint32_t a,unsigned size,uint32_t *v);
    int (*write_ok)(void *ctx,uint32_t a,unsigned size);
    int (*fetch)(void *ctx,uint32_t a,uint16_t *op);
    void *ctx;
} MgxIdleBus;
typedef struct {
    int valid;uint32_t head;MgxIdleRegs s1;
    unsigned nreads,nwrites;MgxIdleAccess reads[MGX_IDLE_MAX_READS],writes[MGX_IDLE_MAX_WRITES];
} MgxIdleCache;
typedef struct {
    MgxIdleRegs s;
    MgxIdleAccess w[MGX_IDLE_MAX_WRITES];unsigned nw;       /* overlay: this pass's writes (in order) */
    const MgxIdleAccess *base;unsigned nbase;               /* overlay below: pass 1's writes */
    MgxIdleAccess rd[MGX_IDLE_MAX_READS];unsigned nr;       /* memory reads (value as read) */
    uint32_t pcs[MGX_IDLE_MAX_PCS];unsigned npc;           /* instruction addresses visited */
    int changed;                                            /* a write stored a different value */
    const MgxIdleBus *bus;
} MgxIdlePass;

/* Value of the byte at a as seen through the overlays (last write wins). */
static inline int mgx_idle_byte(MgxIdlePass *p,uint32_t a,uint8_t *out) {
    for(unsigned k=p->nw;k-->0;) {const MgxIdleAccess *w=&p->w[k];
        if(a-w->a<w->size) {*out=(uint8_t)(w->v>>(8*(w->size-1-(a-w->a))));return 1;}}
    for(unsigned k=p->nbase;k-->0;) {const MgxIdleAccess *w=&p->base[k];
        if(a-w->a<w->size) {*out=(uint8_t)(w->v>>(8*(w->size-1-(a-w->a))));return 1;}}
    return 0;
}
static inline int mgx_idle_load(MgxIdlePass *p,uint32_t a,unsigned size,uint32_t *v) {
    if(a&(size-1))return 0;
    uint8_t b[4];unsigned covered=0;
    for(unsigned k=0;k<size;++k)covered+=mgx_idle_byte(p,a+k,&b[k]);
    if(covered==size) {uint32_t x=0;for(unsigned k=0;k<size;++k)x=(x<<8)|b[k];*v=x;return 1;}
    uint32_t m;
    if(!p->bus->read(p->bus->ctx,a,size,&m))return 0;
    for(unsigned k=0;covered && k<size;++k) {uint8_t o;if(mgx_idle_byte(p,a+k,&o))m=(m&~(0xFFu<<(8*(size-1-k))))|((uint32_t)o<<(8*(size-1-k)));}
    /* Bytes from memory (some may be overlaid: after the commit memory holds
       those overlay values, so the combined value is what memory will read). */
    if(p->nr>=MGX_IDLE_MAX_READS)return 0;
    p->rd[p->nr].a=a;p->rd[p->nr].size=(uint8_t)size;p->rd[p->nr].v=m;++p->nr;
    *v=m;return 1;
}
static inline int mgx_idle_store(MgxIdlePass *p,uint32_t a,unsigned size,uint32_t v) {
    if(a&(size-1) || !p->bus->write_ok(p->bus->ctx,a,size) || p->nw>=MGX_IDLE_MAX_WRITES)return 0;
    v&=size==4?0xFFFFFFFFu:((1u<<(8*size))-1u);
    uint32_t old;
    if(!mgx_idle_load(p,a,size,&old))return 0;
    if(old!=v)p->changed=1;
    p->w[p->nw].a=a;p->w[p->nw].size=(uint8_t)size;p->w[p->nw].v=v;++p->nw;
    return 1;
}
static inline uint32_t mgx_idle_sx(uint32_t v,unsigned size) {return size==1?(uint32_t)(int32_t)(int8_t)v:size==2?(uint32_t)(int32_t)(int16_t)v:v;}

/* One instruction at pc (not a branch when in_delay). *next is the PC after
 * it; *branch receives a delayed-branch target (with *delayed=1) or the
 * immediate target of bt/bf. Returns 0 if not covered. */
static inline int mgx_idle_step(MgxIdlePass *p,uint32_t pc,uint16_t op,int in_delay,uint32_t *next,int *delayed,uint32_t *target) {
    MgxIdleRegs *s=&p->s;uint32_t *r=s->r,v;
    const unsigned n=(op>>8)&15,m=(op>>4)&15,i8=op&0xFF;
    *next=pc+2;*delayed=0;
#define LD(a,sz,dst) do {if(!mgx_idle_load(p,(a),(sz),&v))return 0;(dst)=mgx_idle_sx(v,(sz));} while(0)
#define ST(a,sz,val) do {if(!mgx_idle_store(p,(a),(sz),(val)))return 0;} while(0)
    switch(op>>12) {
    case 0x0:
        switch(op&0xF) {
        case 0x2: if(m==1) {r[n]=s->gbr;return 1;} return 0;                 /* stc gbr,Rn */
        case 0x3: if(in_delay)return 0; if(m==0) {s->pr=pc+4;*target=pc+4+r[n];*delayed=1;return 1;}   /* bsrf */
                  if(m==2) {*target=pc+4+r[n];*delayed=1;return 1;} return 0;                          /* braf */
        case 0x4: ST(r[n]+r[0],1,r[m]);return 1; case 0x5: ST(r[n]+r[0],2,r[m]);return 1; case 0x6: ST(r[n]+r[0],4,r[m]);return 1;
        case 0x8: if(op==0x0008) {s->t=0;return 1;} if(op==0x0018) {s->t=1;return 1;} return 0;   /* clrt, sett */
        case 0x9: if(op==0x0009)return 1; if(m==2) {r[n]=s->t;return 1;} return 0;              /* nop, movt */
        case 0xA: if(m==2) {r[n]=s->pr;return 1;} return 0;                                     /* sts pr,Rn */
        case 0xB: if(op==0x000B && !in_delay) {*target=s->pr;*delayed=1;return 1;} return 0;    /* rts */
        case 0xC: LD(r[m]+r[0],1,r[n]);return 1; case 0xD: LD(r[m]+r[0],2,r[n]);return 1; case 0xE: LD(r[m]+r[0],4,r[n]);return 1;
        }
        return 0;
    case 0x1: ST(r[n]+(op&15)*4,4,r[m]);return 1;
    case 0x2:
        switch(op&0xF) {
        case 0x0: ST(r[n],1,r[m]);return 1; case 0x1: ST(r[n],2,r[m]);return 1; case 0x2: ST(r[n],4,r[m]);return 1;
        case 0x4: {const uint32_t a=r[n]-1;ST(a,1,r[m]);r[n]=a;return 1;}
        case 0x5: {const uint32_t a=r[n]-2;ST(a,2,r[m]);r[n]=a;return 1;}
        case 0x6: {const uint32_t a=r[n]-4;ST(a,4,r[m]);r[n]=a;return 1;}
        case 0x8: s->t=(r[n]&r[m])==0;return 1;
        case 0x9: r[n]&=r[m];return 1; case 0xA: r[n]^=r[m];return 1; case 0xB: r[n]|=r[m];return 1;
        case 0xC: {const uint32_t x=r[n]^r[m];s->t=!(x&0xFF000000u)||!(x&0xFF0000u)||!(x&0xFF00u)||!(x&0xFFu);return 1;} /* cmp/str */
        case 0xD: r[n]=(r[n]>>16)|(r[m]<<16);return 1;                                         /* xtrct */
        }
        return 0;
    case 0x3:
        switch(op&0xF) {
        case 0x0: s->t=r[n]==r[m];return 1; case 0x2: s->t=r[n]>=r[m];return 1; case 0x3: s->t=(int32_t)r[n]>=(int32_t)r[m];return 1;
        case 0x6: s->t=r[n]>r[m];return 1; case 0x7: s->t=(int32_t)r[n]>(int32_t)r[m];return 1;
        case 0x8: r[n]-=r[m];return 1; case 0xC: r[n]+=r[m];return 1;
        case 0xA: {const uint32_t a=r[n],t1=a-r[m],d=t1-s->t;s->t=(a<t1)||(t1<d);r[n]=d;return 1;}       /* subc */
        case 0xE: {const uint32_t a=r[n],b=r[m],x=a+b,y=x+s->t;s->t=(x<a)||(y<x);r[n]=y;return 1;}         /* addc */
        }
        return 0;
    case 0x4:
        switch(op&0xFF) {
        case 0x00: case 0x20: s->t=r[n]>>31;r[n]<<=1;return 1;                     /* shll, shal */
        case 0x01: s->t=r[n]&1;r[n]>>=1;return 1;                                  /* shlr */
        case 0x21: s->t=r[n]&1;r[n]=(uint32_t)((int32_t)r[n]>>1);return 1;          /* shar */
        case 0x04: s->t=r[n]>>31;r[n]=(r[n]<<1)|s->t;return 1;                      /* rotl */
        case 0x05: s->t=r[n]&1;r[n]=(r[n]>>1)|(s->t<<31);return 1;                  /* rotr */
        case 0x24: {const uint32_t t=r[n]>>31;r[n]=(r[n]<<1)|s->t;s->t=t;return 1;}  /* rotcl */
        case 0x25: {const uint32_t t=r[n]&1;r[n]=(r[n]>>1)|(s->t<<31);s->t=t;return 1;} /* rotcr */
        case 0x08: r[n]<<=2;return 1; case 0x09: r[n]>>=2;return 1;
        case 0x18: r[n]<<=8;return 1; case 0x19: r[n]>>=8;return 1;
        case 0x28: r[n]<<=16;return 1; case 0x29: r[n]>>=16;return 1;
        case 0x10: --r[n];s->t=r[n]==0;return 1;                                   /* dt */
        case 0x11: s->t=(int32_t)r[n]>=0;return 1; case 0x15: s->t=(int32_t)r[n]>0;return 1;
        case 0x0B: if(in_delay)return 0; s->pr=pc+4;*target=r[n];*delayed=1;return 1;  /* jsr */
        case 0x2B: if(in_delay)return 0; *target=r[n];*delayed=1;return 1;             /* jmp */
        case 0x22: {const uint32_t a=r[n]-4;ST(a,4,s->pr);r[n]=a;return 1;}        /* sts.l pr,@-Rn */
        case 0x26: LD(r[n],4,s->pr);r[n]+=4;return 1;                              /* lds.l @Rn+,pr */
        case 0x2A: s->pr=r[n];return 1;                                            /* lds Rn,pr */
        case 0x13: {const uint32_t a=r[n]-4;ST(a,4,s->gbr);r[n]=a;return 1;}       /* stc.l gbr,@-Rn */
        case 0x17: LD(r[n],4,s->gbr);r[n]+=4;return 1;                             /* ldc.l @Rn+,gbr */
        case 0x1E: s->gbr=r[n];return 1;                                           /* ldc Rn,gbr */
        }
        return 0;
    case 0x5: LD(r[m]+(op&15)*4,4,r[n]);return 1;
    case 0x6:
        switch(op&0xF) {
        case 0x0: LD(r[m],1,r[n]);return 1; case 0x1: LD(r[m],2,r[n]);return 1; case 0x2: LD(r[m],4,r[n]);return 1;
        case 0x3: r[n]=r[m];return 1;
        case 0x4: {uint32_t x;LD(r[m],1,x);if(n!=m)r[m]+=1;r[n]=x;return 1;}
        case 0x5: {uint32_t x;LD(r[m],2,x);if(n!=m)r[m]+=2;r[n]=x;return 1;}
        case 0x6: {uint32_t x;LD(r[m],4,x);if(n!=m)r[m]+=4;r[n]=x;return 1;}
        case 0x7: r[n]=~r[m];return 1;
        case 0x8: r[n]=(r[m]&0xFFFF0000u)|((r[m]&0xFF)<<8)|((r[m]>>8)&0xFF);return 1;     /* swap.b */
        case 0x9: r[n]=(r[m]<<16)|(r[m]>>16);return 1;                                   /* swap.w */
        case 0xA: {const uint32_t t0=0-r[m],x=t0-s->t;s->t=(0<t0)||(t0<x);r[n]=x;return 1;} /* negc */
        case 0xB: r[n]=0-r[m];return 1;
        case 0xC: r[n]=r[m]&0xFF;return 1; case 0xD: r[n]=r[m]&0xFFFF;return 1;
        case 0xE: r[n]=(uint32_t)(int32_t)(int8_t)r[m];return 1; case 0xF: r[n]=(uint32_t)(int32_t)(int16_t)r[m];return 1;
        }
        return 0;
    case 0x7: r[n]+=(uint32_t)(int32_t)(int8_t)i8;return 1;
    case 0x8:
        switch(n) {
        case 0x0: ST(r[m]+(op&15),1,r[0]);return 1;
        case 0x1: ST(r[m]+(op&15)*2,2,r[0]);return 1;
        case 0x4: LD(r[m]+(op&15),1,r[0]);return 1;
        case 0x5: LD(r[m]+(op&15)*2,2,r[0]);return 1;
        case 0x8: s->t=r[0]==(uint32_t)(int32_t)(int8_t)i8;return 1;
        case 0x9: case 0xB: if(in_delay)return 0;                                   /* bt, bf */
            if((n==0x9)==(s->t!=0)) {*next=pc+4+(uint32_t)((int32_t)(int8_t)i8*2);}
            return 1;
        case 0xD: case 0xF: if(in_delay)return 0;                                   /* bt/s, bf/s */
            *target=(n==0xD)==(s->t!=0)?pc+4+(uint32_t)((int32_t)(int8_t)i8*2):pc+4;*delayed=1;return 1;
        }
        return 0;
    case 0x9: if(in_delay)return 0; LD(pc+4+i8*2,2,r[n]);return 1;
    case 0xA: if(in_delay)return 0; *target=pc+4+(uint32_t)(((int32_t)((uint32_t)op<<20))>>19);*delayed=1;return 1;   /* bra */
    case 0xB: if(in_delay)return 0; s->pr=pc+4;*target=pc+4+(uint32_t)(((int32_t)((uint32_t)op<<20))>>19);*delayed=1;return 1; /* bsr */
    case 0xC:
        switch(n) {
        case 0x0: ST(s->gbr+i8,1,r[0]);return 1; case 0x1: ST(s->gbr+i8*2,2,r[0]);return 1; case 0x2: ST(s->gbr+i8*4,4,r[0]);return 1;
        case 0x4: LD(s->gbr+i8,1,r[0]);return 1; case 0x5: LD(s->gbr+i8*2,2,r[0]);return 1; case 0x6: LD(s->gbr+i8*4,4,r[0]);return 1;
        case 0x7: if(in_delay)return 0; r[0]=((pc+4)&~3u)+i8*4;return 1;           /* mova */
        case 0x8: s->t=(r[0]&i8)==0;return 1;
        case 0x9: r[0]&=i8;return 1; case 0xA: r[0]^=i8;return 1; case 0xB: r[0]|=i8;return 1;
        case 0xC: {uint32_t x;LD(s->gbr+r[0],1,x);s->t=(x&i8)==0;return 1;}       /* tst.b #imm,@(R0,GBR) */
        case 0xD: {uint32_t x;LD(s->gbr+r[0],1,x);ST(s->gbr+r[0],1,x&i8);return 1;}
        case 0xE: {uint32_t x;LD(s->gbr+r[0],1,x);ST(s->gbr+r[0],1,x^i8);return 1;}
        case 0xF: {uint32_t x;LD(s->gbr+r[0],1,x);ST(s->gbr+r[0],1,x|i8);return 1;}
        }
        return 0;
    case 0xD: if(in_delay)return 0; LD(((pc+4)&~3u)+i8*4,4,r[n]);return 1;
    case 0xE: r[n]=(uint32_t)(int32_t)(int8_t)i8;return 1;
    }
    return 0;
#undef LD
#undef ST
}
/* One iteration from head; 1 when it comes back to head. */
static inline int mgx_idle_pass(MgxIdlePass *p,uint32_t head) {
    uint32_t pc=head;
    for(unsigned k=0;k<MGX_IDLE_MAX_STEPS;) {
        uint16_t op;uint32_t next,target=0;int delayed;
        if(!p->bus->fetch(p->bus->ctx,pc,&op))return 0;
        if(p->npc<MGX_IDLE_MAX_PCS)p->pcs[p->npc++]=pc;
        if(!mgx_idle_step(p,pc,op,0,&next,&delayed,&target))return 0;
        ++k;
        if(delayed) {
            uint16_t slot;uint32_t n2,t2;int d2;
            if(!p->bus->fetch(p->bus->ctx,pc+2,&slot))return 0;
            if(p->npc<MGX_IDLE_MAX_PCS)p->pcs[p->npc++]=pc+2;
            if(!mgx_idle_step(p,pc+2,slot,1,&n2,&d2,&t2) || d2 || n2!=pc+4)return 0;
            ++k;next=target;
        }
        pc=next;
        if(pc==head)return 1;
    }
    return 0;
}
static inline int mgx_idle_regs_equal(const MgxIdleRegs *a,const MgxIdleRegs *b) {
    return mgx_regs16_equal(a->r,b->r) && a->pr==b->pr && a->gbr==b->gbr && (a->t!=0)==(b->t!=0);
}
/* Cached idle loop still idle: same head and state, every value it read and
 * wrote unchanged in memory. */
static inline int mgx_idle_cached(const MgxIdleCache *c,uint32_t pc,const MgxIdleRegs *s,const MgxIdleBus *bus) {
    if(!c->valid || pc!=c->head || !mgx_idle_regs_equal(s,&c->s1))return 0;
    for(unsigned k=0;k<c->nreads;++k) {uint32_t v;if(!bus->read(bus->ctx,c->reads[k].a,c->reads[k].size,&v) || v!=c->reads[k].v)return 0;}
    for(unsigned k=0;k<c->nwrites;++k) {uint32_t v;if(!bus->read(bus->ctx,c->writes[k].a,c->writes[k].size,&v) || v!=c->writes[k].v)return 0;}
    return 1;
}
/* Full check from state s0 at head. On success: *s1, writes w1[0..*nw1)
 * (to commit in order), the pass-2 visited PCs in pcs/npcs (verification),
 * and the cache refreshed with the state after the commit. */
static inline int mgx_idle_check(const MgxIdleBus *bus,uint32_t head,const MgxIdleRegs *s0,MgxIdleRegs *s1,
                                 MgxIdleAccess *w1,unsigned *nw1,MgxIdleCache *cache,uint32_t *pcs,unsigned *npcs) {
    /* Scratch per slot: MGX_IDLE_SLOT(bus) (0 or 1) lets the two SH-2s check
       at the same time on two threads (speculative slave, seta_core.c). */
    static MgxIdlePass pa[2],pb[2];
#ifdef MGX_IDLE_SLOT
    const unsigned slot=MGX_IDLE_SLOT(bus)?1u:0u;
#else
    const unsigned slot=0;
#endif
    MgxIdlePass *const a=&pa[slot],*const b=&pb[slot];
    /* only the counters and links: the arrays are read up to their counts */
    a->nw=a->nr=a->npc=0;a->base=NULL;a->nbase=0;a->changed=0;a->bus=bus;a->s=*s0;
    if(!mgx_idle_pass(a,head))return 0;
    b->nw=b->nr=b->npc=0;b->changed=0;b->bus=bus;b->s=a->s;b->base=a->w;b->nbase=a->nw;
    if(!mgx_idle_pass(b,head) || b->changed || !mgx_idle_regs_equal(&a->s,&b->s))return 0;
    *s1=a->s;memcpy(w1,a->w,a->nw*sizeof(*w1));*nw1=a->nw;
    if(pcs && npcs) {memcpy(pcs,b->pcs,b->npc*sizeof(*pcs));*npcs=b->npc;}
    if(cache) {
        /* After the commit, pass 2's reads and writes describe the loop:
           memory reads of pass 2 (outside pass 1's writes) and the written cells. */
        cache->valid=1;cache->head=head;cache->s1=a->s;
        cache->nreads=b->nr;memcpy(cache->reads,b->rd,b->nr*sizeof(*b->rd));
        /* The written cells as they end: the last write of each; a partial
           overlap between writes leaves the loop uncached (passes each time). */
        cache->nwrites=0;
        for(unsigned k=0;k<a->nw && cache->valid;++k) {
            int later=0;
            for(unsigned j=k+1;j<a->nw;++j) {
                const MgxIdleAccess *x=&a->w[k],*y=&a->w[j];
                if(x->a==y->a && x->size==y->size) {later=1;break;}
                if(x->a<y->a+y->size && y->a<x->a+x->size) {cache->valid=0;break;}
            }
            if(!later)cache->writes[cache->nwrites++]=a->w[k];
        }
    }
    return 1;
}
