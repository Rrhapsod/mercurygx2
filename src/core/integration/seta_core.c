// SPDX-License-Identifier: GPL-2.0-only
/* Seta's resident PPC executor, connected at the SH2Interface boundary. Device
 * scheduling remains in SH2Exec/YabauseExec. This experimental backend uses
 * uncached instruction/data memory (Seta compatibility model); it does NOT
 * claim the accurate per-SH2 cache/wait behavior of the interpreter control. */
#include "seta_core.h"
#include "jit_arena.h"
#include "sh2core.h"
#include "sh2int.h"
#include "yabause.h"
#include "memory.h"
#undef MAX_INTERRUPTS
#include "core/seta/runtime.h"
#include "core/seta/arena_size.h"
#ifdef MERCURYGX2_SETA_FASTPATH
#include "core/seta/fastpath.h"
#endif
#include <string.h>
SH2Interface_struct MercurySH2Seta;
static SH2 native_cpu[2];
#ifdef MERCURYGX2_RESET_TRACE
#define RESET_RING 64
#define RESET_ROM_RING 16
static struct {u32 start,pr,r15,end;} reset_ring[RESET_RING],reset_rom[RESET_ROM_RING];
static unsigned reset_pos,reset_rom_pos;
static u32 reset_game_slices;
static MgxResetTrace reset_trace;
#endif
#ifdef MERCURYGX2_SLAVE_CORE
static int xcore_checked,xcore_ok;
int mgx_seta_xcore(int *checked) {if(checked)*checked=xcore_checked;return xcore_ok;}
/* slave_spec.inc (included near the end) */
static void spec_quiesce(void);
static void spec_published(u32 off,u32 n);
static int spec_fetch(u32 a,u16 *op);
static void spec_save_idle(void);
static void spec_open(unsigned core);
static void spec_close(void);
static SH2_struct *volatile spec_live_ctx;
static int slave_ran_code,master_ran_code;
#define FOLD_FETCH(c,a,op) ((c)==spec_live_ctx?spec_fetch((a),(op)):fetch_bus(0,(a),(op)))
#else
#define FOLD_FETCH(c,a,op) fetch_bus(0,(a),(op))
#endif
#ifdef MGX_SETA_DEBUG_REGS
/* Probe builds only: the Seta register file (R1-R15 are stored per instruction;
 * R0 and SR live in host registers inside a block). */
const u32 *mgx_seta_debug_regs(int slave) {return native_cpu[slave!=0].r;}
u32 mgx_seta_block_pc[2]; /* lockstep only: start PC of the block being run */
#endif
static SH2_struct *owner;
#ifdef MERCURYGX2_SETA_LDC_IRQ
static uint64_t ldc_irqs[2];
#endif
#ifdef MGX_SETA_DEBUG_WATCH
#include <stdio.h>
#include <stdlib.h>
#endif
static MgxSetaStats stats;
unsigned long long mgx_seta_foreign_slices[2]; /* 0.4.1: slices finished on the interpreter (code outside work RAM) */
static int selected=1,opened;
#ifdef MERCURYGX2_DELAY_LOOPS
#include "delay_loop.h"
static int delay_loops=1;
static uint64_t delay_folds[2],delay_iterations[2];
#endif
#ifdef MERCURYGX2_POLL_LOOPS
static int poll_loops=1;
static uint64_t poll_folds[2];
#endif
#include "regs16.h"
#ifdef MERCURYGX2_IDLE_LOOPS
#define MGX_IDLE_SLOT(bus) (((SH2_struct *)(bus)->ctx)->isslave!=0) /* slave and master may check at once */
#include "idle_loop.h"
static int idle_loops=1;
static uint64_t idle_folds[2],idle_cached[2],idle_checks[2];
static MgxIdleCache idle_cache[2];
/* PCs whose check failed recently: not checked again for a while (busy code
 * must not pay the passes every slice). */
static struct {u32 pc;u32 wait;} idle_miss[2][16];
#endif
static int publish(u32 off,const void *p,u32 n) {
#ifdef MERCURYGX2_SLAVE_CORE
 spec_quiesce();spec_published(off,n); /* no speculative slice runs while the arena is RW */
#endif
 return mgx_jit_arena_write(off,p,n);
}
#ifdef MERCURYGX2_SETA_DCACHE
/* The cache model charges refills and cache-through accesses to the Yabause
 * context (sh->cycles); during generated code the running count is the Seta
 * context's, so move what an access added there. */
#define DC_BEGIN const u32 dc0=owner->cycles;
#define DC_END if(owner->cycles!=dc0) {native_cpu[owner->isslave!=0].cycles+=(s32)(owner->cycles-dc0);owner->cycles=dc0;}
#else
#define DC_BEGIN
#define DC_END
#endif
#ifdef MERCURYGX2_SETA_DCACHE
#include "sh2cache.h"
/* Cache hits of the generated code, as cache_memory_read_x/write_x in
 * sh2cache.c (same tag/entry masks, way order and LRU update); misses,
 * other areas and a disabled cache take the installed CacheEnabled access
 * with its refill/cache-through timing (DC_BEGIN/DC_END). */
static inline void dc_lru(int way,u32 *lru) {
 if(way==3) *lru|=0xb;
 else if(way==2) {*lru&=0x3E;*lru|=0x14;}
 else if(way==1) {*lru|=1u<<5;*lru&=0x39;}
 else *lru&=0x7;
}
static inline cache_line *dc_hit(cache_enty *ca,u32 a) {
 const u32 tag=a&0x1FFFFC00,entry=(a&0x3F0)>>4;
 for(int w=0;w<4;++w)
  if(ca->way[w][entry].v && ca->way[w][entry].tag==tag) {dc_lru(w,&ca->lru[entry]);return &ca->way[w][entry];}
 return NULL;
}
static u32 dc_read(u32 a,unsigned n) {
 SH2_struct *c=owner;
 if(!(a>>29) && c->onchip.cache.enable) {
  cache_line *l=dc_hit(&c->onchip.cache,a);
  if(l) {const u8 *d=&l->data[a&15];return n==1?d[0]:n==2?(u32)(d[0]<<8|d[1]):(u32)d[0]<<24|(u32)d[1]<<16|(u32)d[2]<<8|d[3];}
 }
 u32 v;
 {DC_BEGIN v=n==1?c->MappedMemoryReadByte(c,a):n==2?c->MappedMemoryReadWord(c,a):c->MappedMemoryReadLong(c,a);DC_END}
 return v;
}
static void dc_write(u32 a,unsigned n,u32 v) {
 SH2_struct *c=owner;
 if(!(a>>29) && c->onchip.cache.enable) {
  cache_line *l=dc_hit(&c->onchip.cache,a);
  if(l) {u8 *d=&l->data[a&15];
   if(n==1) d[0]=(u8)v; else if(n==2) {d[0]=(u8)(v>>8);d[1]=(u8)v;}
   else {d[0]=(u8)(v>>24);d[1]=(u8)(v>>16);d[2]=(u8)(v>>8);d[3]=(u8)v;}}
  if(n==1) MappedMemoryWriteByteNocache(c,a,(u8)v); else if(n==2) MappedMemoryWriteWordNocache(c,a,(u16)v); else MappedMemoryWriteLongNocache(c,a,v);
  return;
 }
 {DC_BEGIN if(n==1)c->MappedMemoryWriteByte(c,a,(u8)v);else if(n==2)c->MappedMemoryWriteWord(c,a,(u16)v);else c->MappedMemoryWriteLong(c,a,v);DC_END}
}
#endif
#ifdef MERCURYGX2_SETA_DCACHE
int seta_ifetch_on;
/* Fetch of a block's lines through the unified cache (refill/LRU/timing as
 * the interpreter's instruction fetch, one access per line per entry). */
void seta_ifetch_hook(u32 pc,u32 len) {
 SH2_struct *c=owner;
 if(!c || !len || (pc>>29)>1)return;
 for(u32 line=pc&~15u;line<pc+len;line+=16) {DC_BEGIN (void)cache_memory_read_w(c,&c->onchip.cache,line);DC_END}
}
#endif
#ifdef MERCURYGX2_SETA_WAITS
/* 80: the SH-2's wait states on the external buses, as the interpreter
 * charges them (sh2cache.c cache-through timings, the same table): every
 * device access (SMPC, CS0-2, sound RAM and SCSP, VDP1, VDP2, SCU) adds its
 * wait to the running cycle count. Work RAM and the BIOS cost nothing extra
 * (cache hits on the console; the generated code reads them directly).
 * Without them the SH-2 ran too fast against the devices (Marvel Super
 * Heroes vs. Street Fighter: an SCU DSP run overran into the VDP1 command
 * queue pointer, crash; the interpreter with its timings ran clean). */
extern int get_cache_through_timing_read_byte_word(u32);
extern int get_cache_through_timing_read_long(u32);
extern int get_cache_through_timing_write_byte_word(u32);
extern int get_cache_through_timing_write_long(u32);
unsigned long long mgx_seta_wait_cycles[2];
static inline void seta_wait(u32 a,unsigned n,int write) {
 const u32 r=(a>>16)&0xFFF;
 if(r<=0x00F || (r>=0x018 && r<=0x02F) || r>=0x600 || !owner)return; /* BIOS, backup RAM, low/high work RAM */
 const int w=write?(n==4?get_cache_through_timing_write_long(a):get_cache_through_timing_write_byte_word(a))
                  :(n==4?get_cache_through_timing_read_long(a):get_cache_through_timing_read_byte_word(a));
 if(w>0) {const unsigned i=owner->isslave!=0;native_cpu[i].cycles+=w;mgx_seta_wait_cycles[i]+=(unsigned)w;}
}
#define SETA_WAIT(a,n,wr) seta_wait((a),(n),(wr))
#else
#define SETA_WAIT(a,n,wr) ((void)0)
#endif
static int read_bus(void *opaque,u32 a,unsigned n,u32 *v) {
 (void)opaque;if(!owner)return 0;
 SETA_WAIT(a,n,0);
 DC_BEGIN
 if(n==1)*v=owner->MappedMemoryReadByte(owner,a);
 else if(n==2)*v=owner->MappedMemoryReadWord(owner,a);
 else if(n==4)*v=owner->MappedMemoryReadLong(owner,a);
 else return 0;
 DC_END
 return 1;
}
static int write_bus(void *opaque,u32 a,unsigned n,u32 v) {
 (void)opaque;if(!owner)return 0;
 SETA_WAIT(a,n,1);
 DC_BEGIN
 if(n==1)owner->MappedMemoryWriteByte(owner,a,v);
 else if(n==2)owner->MappedMemoryWriteWord(owner,a,v);
 else if(n==4)owner->MappedMemoryWriteLong(owner,a,v);
 else return 0;
 DC_END
 return 1;
}
static int fetch_bus(void *opaque,u32 a,u16 *v) {
 (void)opaque;
 /* Compilation peeks only immutable BIOS / work RAM, never speculative MMIO.
  * Full virtual PC tags prevent sharing PC-relative code across aliases. */
 if(a&1)return 0;
 unsigned area=a>>29,p=a&0x1fffffff;
 if(area!=0 && area!=1 && area!=5)return 0;
 if(p<0x100000) {*v=T2ReadWord(BiosRom,p&0x7ffff);return 1;}
 if(p>=0x200000 && p<0x300000) {*v=T2ReadWord(LowWram,p&0xfffff);return 1;}
 if(p>=0x6000000 && p<0x8000000) {*v=T2ReadWord(HighWram,p&0xfffff);return 1;}
 return 0;
}
#ifdef MERCURYGX2_IDLE_LOOPS
/* Idle loops at slice start (idle_loop.h; verified against the interpreter on
 * the host, tests/input/game_probe.c MGX_PROBE_IDLE). Seta's memory model is
 * uncached, so the CPU's own read functions see what generated code sees. */
static int idle_read(void *ctx,u32 a,unsigned size,u32 *v) {
 SH2_struct *c=ctx;
 if(a&(size-1))return 0;
 if(!(a>=0xFFFFFE10 && a<0xFFFFFE20)) {                 /* own FRT registers */
  if((a>>29)>1)return 0;
  const u32 p=a&0x1FFFFFFF;
  if(!((p>=0x06000000 && p<0x08000000) || (p>=0x00200000 && p<0x00300000) || p<0x00080000 ||
       (size==2 && (p&0x0FFFFFFF)==0x05D00010)))return 0; /* WRAM, BIOS, VDP1 EDSR */
 }
 *v=size==1?c->MappedMemoryReadByte(c,a):size==2?c->MappedMemoryReadWord(c,a):c->MappedMemoryReadLong(c,a);
 return 1;
}
static int idle_write_ok(void *ctx,u32 a,unsigned size) {
 (void)ctx;(void)size;if((a>>29)>1)return 0;const u32 p=a&0x1FFFFFFF;
 return (p>=0x06000000 && p<0x08000000) || (p>=0x00200000 && p<0x00300000);
}
static int idle_fetch(void *ctx,u32 a,u16 *op) {(void)ctx;return FOLD_FETCH((SH2_struct *)ctx,a,op);}
#ifdef MGX_IDLE_VERIFY
/* Debug only (never in a candidate): instead of folding, run the slice and
 * check the prediction afterwards (end PC inside the loop, written cells). */
#include <stdio.h>
static struct {int on;u32 head;MgxIdleRegs s0,s1;u32 pcs[MGX_IDLE_MAX_PCS];unsigned npcs;MgxIdleAccess w[MGX_IDLE_MAX_WRITES];unsigned nw;} idle_v[2];
static unsigned long long idle_v_checked[2],idle_v_bad[2];
static void idle_verify_end(SH2_struct *c,unsigned i) {
 if(!idle_v[i].on)return;
 idle_v[i].on=0;++idle_v_checked[i];
 int in=0;for(unsigned k=0;k<idle_v[i].npcs && !in;++k)in=idle_v[i].pcs[k]==c->regs.PC;
 int memok=1;
 for(unsigned k=0;k<idle_v[i].nw;++k) {int later=0;for(unsigned j=k+1;j<idle_v[i].nw;++j)if(idle_v[i].w[j].a==idle_v[i].w[k].a && idle_v[i].w[j].size==idle_v[i].w[k].size)later=1;
  if(later)continue;u32 v;idle_read(c,idle_v[i].w[k].a,idle_v[i].w[k].size,&v);if(v!=idle_v[i].w[k].v)memok=0;}
 int regok=1;if(c->regs.PC==idle_v[i].head) {for(int k=0;k<16;++k)if(c->regs.R[k]!=idle_v[i].s1.r[k])regok=0;if(c->regs.PR!=idle_v[i].s1.pr)regok=0;}
 if(!in || !memok || !regok) {
  if(++idle_v_bad[i]<=20) {
   extern int mgx_seta_frame __attribute__((weak));
   fprintf(stderr,"IDLEV BAD frame=%d cpu=%u head=%08x end_pc=%08x in=%d mem=%d regs=%d npcs=%u nw=%u\n",&mgx_seta_frame?mgx_seta_frame:-1,i,(unsigned)idle_v[i].head,(unsigned)c->regs.PC,in,memok,regok,idle_v[i].npcs,idle_v[i].nw);
   fprintf(stderr,"IDLEV S0:");for(int k=0;k<16;++k)fprintf(stderr," %08x",(unsigned)idle_v[i].s0.r[k]);fprintf(stderr," pr=%08x gbr=%08x t=%u\n",(unsigned)idle_v[i].s0.pr,(unsigned)idle_v[i].s0.gbr,(unsigned)idle_v[i].s0.t);
   fprintf(stderr,"IDLEV S1:");for(int k=0;k<16;++k)fprintf(stderr," %08x",(unsigned)idle_v[i].s1.r[k]);fprintf(stderr," pr=%08x gbr=%08x t=%u\n",(unsigned)idle_v[i].s1.pr,(unsigned)idle_v[i].s1.gbr,(unsigned)idle_v[i].s1.t);
   fprintf(stderr,"IDLEV END:");for(int k=0;k<16;++k)fprintf(stderr," %08x",(unsigned)c->regs.R[k]);fprintf(stderr," pr=%08x\n",(unsigned)c->regs.PR);
   fprintf(stderr,"IDLEV CODE:");for(unsigned k=0;k<idle_v[i].npcs;++k) {u16 op=0;fetch_bus(0,idle_v[i].pcs[k],&op);fprintf(stderr," %08x:%04x",(unsigned)idle_v[i].pcs[k],op);}fprintf(stderr,"\n");
   for(unsigned k=0;k<idle_v[i].nw;++k)fprintf(stderr,"IDLEV W %08x/%u=%08x\n",(unsigned)idle_v[i].w[k].a,idle_v[i].w[k].size,(unsigned)idle_v[i].w[k].v);
  }
 }
 if((idle_v_checked[0]+idle_v_checked[1])%200000==0)fprintf(stderr,"IDLEV checked=%llu,%llu bad=%llu,%llu\n",idle_v_checked[0],idle_v_checked[1],idle_v_bad[0],idle_v_bad[1]);
}
#endif
#ifdef MGX_IDLE_DEBUG
#include <stdio.h>
#include <stdlib.h>
int mgx_seta_frame;
#endif
static u32 idle_recent[2][4];static unsigned idle_at[2];
static int idle_fold(SH2_struct *c,u32 budget,unsigned i) {
 const u32 pc=c->regs.PC;
#ifdef MERCURYGX2_SLAVE_CORE
 if(c==spec_live_ctx)spec_save_idle(); /* undone if the speculative slice is */
#endif
#ifdef MGX_IDLE_VERIFY
 {MgxIdleBus bus={idle_read,idle_write_ok,idle_fetch,c};MgxIdleRegs s0,s1;
  memcpy(s0.r,c->regs.R,sizeof(s0.r));s0.pr=c->regs.PR;s0.gbr=c->regs.GBR;s0.t=c->regs.SR.part.T;
  if(mgx_idle_check(&bus,pc,&s0,&s1,idle_v[i].w,&idle_v[i].nw,NULL,idle_v[i].pcs,&idle_v[i].npcs)) {
   idle_v[i].on=1;idle_v[i].head=pc;idle_v[i].s0=s0;idle_v[i].s1=s1;}
  (void)budget;return 0;}
#endif
 MgxIdleBus bus={idle_read,idle_write_ok,idle_fetch,c};
 MgxIdleRegs s0,s1;
 /* s0 is built only when a test uses it (most slices stop at the checks
    on the cache head, the recent PCs or a recent miss) */
#define IDLE_S0() do {mgx_regs16_copy(s0.r,c->regs.R);s0.pr=c->regs.PR;s0.gbr=c->regs.GBR;s0.t=c->regs.SR.part.T;} while(0)
#ifdef MGX_IDLE_DEBUG
 {static int cpu=-2,nocache=-1;if(cpu==-2) {const char *e=getenv("MGX_IDLE_CPU");cpu=e?atoi(e):-1;nocache=getenv("MGX_IDLE_NOCACHE")!=NULL;}
  if(cpu>=0 && (int)i!=cpu)return 0;
  if(nocache)idle_cache[i].valid=0;}
#endif
 if(idle_cache[i].valid && pc==idle_cache[i].head) IDLE_S0();
 if(idle_cache[i].valid && pc==idle_cache[i].head && mgx_idle_cached(&idle_cache[i],pc,&s0,&bus)) {c->cycles=budget;++idle_cached[i];
#ifdef MGX_IDLE_DEBUG
  if(mgx_seta_frame>=1815)fprintf(stderr,"IDLED f=%d cpu=%u cached head=%08x\n",mgx_seta_frame,i,(unsigned)pc);
#endif
  return 1;}
 /* A wait loop starts slice after slice at the same few PCs; busy code
    rarely does. Check only a PC seen at one of this CPU's last 4 slice
    starts (the passes cost some hundred interpreted instructions). */
 {int seen=0;
  for(unsigned k=0;k<4;++k)seen|=idle_recent[i][k]==pc;
  idle_recent[i][idle_at[i]++&3]=pc;
  if(!seen)return 0;}
 unsigned slot=(pc>>1)&15;
 if(idle_miss[i][slot].pc==pc && idle_miss[i][slot].wait) {--idle_miss[i][slot].wait;return 0;}
 MgxIdleAccess w[MGX_IDLE_MAX_WRITES];unsigned nw=0;
 ++idle_checks[i];
 IDLE_S0();
 if(!mgx_idle_check(&bus,pc,&s0,&s1,w,&nw,&idle_cache[i],NULL,NULL)) {
  idle_miss[i][slot].pc=pc;idle_miss[i][slot].wait=512;return 0;
 }
 /* Only loops that write nothing, unless IDLE_WRITES. Loops that store
    (stack frames of calls, flags) are predicted correctly (PPC verification);
    in round 65 folding Marvel's master loop of that kind exposed a palette
    copy to a wrong buffer, which round 69 traced to the SCU DSP DMA being
    queued (SCU_DSP_DMA_NOW). 0.3.1 (IDLE_WRITES): with it, the whole
    physical-74 Marvel session (11661 frames) replays without a fault and
    with the same game; the master's CD wait loop (a call that pushes
    registers and clears a flag every pass) is folded. */
#ifdef MGX_IDLE_DEBUG
 {static int allwrites=-1;if(allwrites<0)allwrites=getenv("MGX_IDLE_ALLWRITES")!=NULL;
  if(!allwrites && nw) {idle_cache[i].valid=0;idle_miss[i][slot].pc=pc;idle_miss[i][slot].wait=512;return 0;}}
#elif !defined(MERCURYGX2_IDLE_WRITES)
 if(nw) {idle_cache[i].valid=0;idle_miss[i][slot].pc=pc;idle_miss[i][slot].wait=512;return 0;}
#endif
 /* Commit pass 1: its writes in order through the CPU's own write path
    (work RAM only; code invalidation as for any store), then its state. */
 for(unsigned k=0;k<nw;++k) {
  if(w[k].size==1)c->MappedMemoryWriteByte(c,w[k].a,(u8)w[k].v);
  else if(w[k].size==2)c->MappedMemoryWriteWord(c,w[k].a,(u16)w[k].v);
  else c->MappedMemoryWriteLong(c,w[k].a,w[k].v);
 }
#ifdef MGX_IDLE_DEBUG
 if(mgx_seta_frame>=1815) {fprintf(stderr,"IDLED f=%d cpu=%u fold head=%08x nw=%u:",mgx_seta_frame,i,(unsigned)pc,nw);
  for(int k=0;k<16;++k)if(s0.r[k]!=s1.r[k])fprintf(stderr," r%d %08x->%08x",k,(unsigned)s0.r[k],(unsigned)s1.r[k]);
  if(s0.pr!=s1.pr)fprintf(stderr," pr %08x->%08x",(unsigned)s0.pr,(unsigned)s1.pr);
  for(unsigned k=0;k<nw;++k)fprintf(stderr," W%08x/%u=%08x",(unsigned)w[k].a,w[k].size,(unsigned)w[k].v);fprintf(stderr,"\n");}
#endif
 mgx_regs16_copy(c->regs.R,s1.r);c->regs.PR=s1.pr;c->regs.GBR=s1.gbr;c->regs.SR.part.T=s1.t?1:0;
 c->cycles=budget;++idle_folds[i];
 return 1;
}
#endif
#ifdef MERCURYGX2_POLL_LOOPS
/* Wait loops at slice start. The other CPU, DMA and device events run between
 * slices and interrupts are accepted at slice start, so memory a loop only
 * reads cannot change inside the slice. A short loop (<= 12 instructions)
 * made of reads of work RAM / the CPU's own FRT / VDP1 EDSR, register moves,
 * extensions, AND/OR/XOR, T-only tests and a call to an empty function
 * ("jsr @R0; nop" to "rts; nop", the SGL frame wait), closed by a bt/bf back
 * to its first instruction, is evaluated here twice: if it loops and the second
 * pass leaves exactly the state of the first, it would loop to the end of the
 * slice, so the rest of the slice is consumed with that state. Writes, delay
 * slots, other memory or a loop exit run normally. */
typedef struct {u32 r[16],pr;int t;
#ifdef MERCURYGX2_POLL_COUNT
 unsigned touched,instrs,extra,counter;u32 step; /* registers read, instructions and branch cycles of a pass; delay-slot add #imm,Rn */
#endif
} PollState;
#ifdef MERCURYGX2_POLL_MEMO
/* Round 112: a slave that waits in a poll loop folds it slice after slice
 * (Burning Rangers: ~1500 slices per frame), each time interpreting two
 * passes. A pass is a function of the CPU state (R0-R15, PR, T, GBR), the
 * code it fetches and the values it reads. After a plain fold the CPU is left
 * in the state both passes produced; the second pass (from that very state)
 * is recorded: its fetches and its reads. At the next slice start, the same
 * state, the same code and the same values read again (in the same order, so
 * at the same addresses) make the passes give the same result: the slice is
 * consumed as poll_fold would, without interpreting. Any difference falls
 * back to poll_fold. Loops reading VDP1 EDSR (B-bus: the read can finish a
 * running SCU DMA) are not recorded; work RAM and own FRT reads have no
 * effect that a repeated read changes. */
#define POLL_MEMO_FETCHES 20
#define POLL_MEMO_READS 12
typedef struct {int valid,bad;u32 head,r[16],pr,gbr;int t;
 unsigned counter;u32 step,cost; /* POLL_COUNT loops: counter register (16: none), its step and the cycles of a turn */
 unsigned nf,nr;u32 fa[POLL_MEMO_FETCHES];u16 fop[POLL_MEMO_FETCHES];
 u32 ra[POLL_MEMO_READS],rv[POLL_MEMO_READS];u8 rs[POLL_MEMO_READS];} PollMemo;
static PollMemo poll_memo[2],poll_memo_rec;
static PollMemo *poll_rec; /* recording pass, or NULL */
static uint64_t poll_memo_hits[2];
static inline int poll_fetch(SH2_struct *c,u32 a,u16 *op) {
 (void)c;
 if(!FOLD_FETCH(c,a,op))return 0;
 if(poll_rec) {if(poll_rec->nf<POLL_MEMO_FETCHES) {poll_rec->fa[poll_rec->nf]=a;poll_rec->fop[poll_rec->nf++]=*op;} else poll_rec->bad=1;}
 return 1;
}
#undef POLL_FETCH
#define POLL_FETCH(c,a,op) poll_fetch((c),(a),(op))
#else
#define POLL_FETCH(c,a,op) FOLD_FETCH(c,a,op)
#endif
static int poll_read(SH2_struct *c,u32 a,unsigned size,u32 *v) {
 if(a&(size-1))return 0;
 if(a>=0xFFFFFE10 && a<0xFFFFFE20) {}                  /* own FRT registers */
 else {
  if((a>>29)>1)return 0;
  const u32 p=a&0x1FFFFFFF;
  if(!((p>=0x06000000 && p<0x08000000) || (p>=0x00200000 && p<0x00300000) ||
       (size==2 && (p&0x0FFFFFFF)==0x05D00010)))return 0; /* WRAM, VDP1 EDSR */
 }
 *v=size==1?(u32)(s32)(s8)c->MappedMemoryReadByte(c,a):size==2?(u32)(s32)(s16)c->MappedMemoryReadWord(c,a):c->MappedMemoryReadLong(c,a);
#ifdef MERCURYGX2_POLL_MEMO
 if(poll_rec) {
  if(poll_rec->nr<POLL_MEMO_READS && !(a>=0x05D00000 && a<0x05E00000) && !(a>=0x25D00000 && a<0x25E00000)) {
   poll_rec->ra[poll_rec->nr]=a;poll_rec->rv[poll_rec->nr]=*v;poll_rec->rs[poll_rec->nr++]=(u8)size;}
  else poll_rec->bad=1;
 }
#endif
 return 1;
}
static int poll_test(u16 op,const u32 *r,int *t) {
 const unsigned n=(op>>8)&15,m=(op>>4)&15;const u32 rn=r[n],rm=r[m];
 switch(op&0xF00F) {
  case 0x2008: *t=(rn&rm)==0;return 1;                 /* tst Rm,Rn */
  case 0x3000: *t=rn==rm;return 1;                     /* cmp/eq Rm,Rn */
  case 0x3002: *t=rn>=rm;return 1;                     /* cmp/hs */
  case 0x3003: *t=(s32)rn>=(s32)rm;return 1;           /* cmp/ge */
  case 0x3006: *t=rn>rm;return 1;                      /* cmp/hi */
  case 0x3007: *t=(s32)rn>(s32)rm;return 1;            /* cmp/gt */
 }
 if((op&0xF0FF)==0x4011) {*t=(s32)rn>=0;return 1;}     /* cmp/pz Rn */
 if((op&0xF0FF)==0x4015) {*t=(s32)rn>0;return 1;}      /* cmp/pl Rn */
 if((op&0xFF00)==0xC800) {*t=(r[0]&(op&0xFF))==0;return 1;}          /* tst #imm,R0 */
 if((op&0xFF00)==0x8800) {*t=r[0]==(u32)(s32)(s8)(op&0xFF);return 1;} /* cmp/eq #imm,R0 */
 return 0;
}
/* One pass from the loop head; 1 when it ends by branching back to it. */
static int poll_pass(SH2_struct *c,u32 head,PollState *st) {
 u32 pc=head;
#ifdef MERCURYGX2_POLL_COUNT
 st->touched=0;st->instrs=0;st->extra=0;st->counter=16;st->step=0;
#endif
 for(unsigned k=0;k<12;++k,pc+=2) {
  u16 op;if(!POLL_FETCH(c,pc,&op))return 0;
  const unsigned n=(op>>8)&15,m=(op>>4)&15,d=op&0xFF;u32 *r=st->r,v;
#ifdef MERCURYGX2_POLL_COUNT
  st->touched|=1u<<n|1u<<m|1u;++st->instrs; /* conservative: every register field (and R0) counts as read */
  if((op>>8)==0x8D || (op>>8)==0x8F) { /* 80: bt/s, bf/s back to the head with "add #imm,Rn" in the delay slot */
   u16 ds;int t;
   if(pc+4+(u32)((s32)(s8)d*2)!=head || !POLL_FETCH(c,pc+2,&ds) || (ds&0xF000)!=0x7000)return 0;
   t=((op>>8)==0x8D)==(st->t!=0);
   if(!t)return 0;
   st->counter=(ds>>8)&15;st->step=(u32)(s32)(s8)(ds&0xFF);r[st->counter]+=st->step;
   st->instrs+=1;st->extra=1; /* Seta: one cycle per instruction, one more for the taken delayed branch */
   return 1;
  }
#endif
  if((op&0xF00C)==0x6000 && (op&3)!=3) {if(!poll_read(c,r[m],1u<<(op&3),&v))return 0;r[n]=v;continue;}
  if((op&0xF000)==0x5000) {if(!poll_read(c,r[m]+(op&15)*4,4,&v))return 0;r[n]=v;continue;}
  if((op&0xFF00)==0x8400) {if(!poll_read(c,r[m]+(op&15),1,&v))return 0;r[0]=v;continue;}
  if((op&0xFF00)==0x8500) {if(!poll_read(c,r[m]+(op&15)*2,2,&v))return 0;r[0]=v;continue;}
  if((op&0xFC00)==0xC400 && (op&0x0300)!=0x0300) {
   const unsigned size=1u<<((op>>8)&3);
   if(!poll_read(c,c->regs.GBR+d*size,size,&v))return 0;
   r[0]=v;
   if(size==4) { /* jsr @R0; nop into rts; nop: only PR changes */
    u16 j1,j2,f1,f2;
    if(POLL_FETCH(c,pc+2,&j1) && j1==0x400B && POLL_FETCH(c,pc+4,&j2) && j2==0x0009 &&
       POLL_FETCH(c,v,&f1) && f1==0x000B && POLL_FETCH(c,v+2,&f2) && f2==0x0009) {st->pr=pc+6;pc+=4;k+=2;}
   }
   continue;
  }
  switch(op&0xF00F) {
   case 0x6003: r[n]=r[m];continue;
   case 0x600C: r[n]=r[m]&0xFF;continue;
   case 0x600D: r[n]=r[m]&0xFFFF;continue;
   case 0x600E: r[n]=(u32)(s32)(s8)r[m];continue;
   case 0x600F: r[n]=(u32)(s32)(s16)r[m];continue;
   case 0x2009: r[n]&=r[m];continue;
   case 0x200B: r[n]|=r[m];continue;
   case 0x200A: r[n]^=r[m];continue;
  }
  if((op&0xF000)==0xE000) {r[n]=(u32)(s32)(s8)d;continue;}
  if((op&0xFF00)==0xC900) {r[0]&=d;continue;}
  if((op&0xFF00)==0xCB00) {r[0]|=d;continue;}
  if((op&0xFF00)==0xCA00) {r[0]^=d;continue;}
  {int t;if(poll_test(op,r,&t)) {st->t=t;continue;}}
  if((op>>8)==0x89 || (op>>8)==0x8B) {
   if(pc+4+(u32)((s32)(s8)d*2)!=head)return 0;
#ifdef MERCURYGX2_POLL_COUNT
   st->extra=2;
#endif
   return ((op>>8)==0x89)==(st->t!=0);
  }
  return 0;
 }
 return 0;
}
#ifdef MERCURYGX2_POLL_COUNT
unsigned long long mgx_poll_count_folds[2];
/* 80: a wait loop that also counts its turns in a register (NiGHTS into
 * Dreams' slave: "mov.b @FTCSR,R0; tst R1,R0; bt/s head; add #1,R4", its
 * idle meter). Both passes agree except the counter, which no instruction of
 * the loop reads: the turns that fit in the slice are taken at once, as
 * generated code runs them (whole blocks until the budget is reached), the
 * counter advanced by turns x step and the cycles by turns x cost. */
static int poll_count_fold(SH2_struct *c,u32 budget,unsigned i,const PollState *start,const PollState *a,const PollState *b) {
 const unsigned k=a->counter;
 if(k>15 || a->counter!=b->counter || a->step!=b->step || (a->touched&(1u<<k)) || (b->touched&(1u<<k)))return 0;
 if(a->t!=b->t || a->pr!=b->pr)return 0;
 for(unsigned r=0;r<16;++r)
  if(r!=k ? a->r[r]!=b->r[r] : (a->r[r]-start->r[r]!=a->step || b->r[r]-a->r[r]!=b->step))return 0;
 const u32 cost=a->instrs+a->extra;
 if(!cost || c->cycles>=budget)return 0;
 const u32 turns=(budget-c->cycles+cost-1)/cost;
 mgx_regs16_copy(c->regs.R,a->r); /* the other registers as after any pass */
 c->regs.R[k]=start->r[k]+turns*a->step;c->regs.PR=a->pr;c->regs.SR.part.T=(unsigned)a->t;
 c->cycles+=turns*cost;++mgx_poll_count_folds[i];++poll_folds[i];
 return 1;
}
#endif
#ifdef MERCURYGX2_POLL_MEMO
/* A counting loop (POLL_COUNT) is remembered the same way: no instruction of
 * it reads the counter, so the passes take the same path and read the same
 * cells whatever the counter holds; the registers are compared without it and
 * the fold is poll_count_fold's (turns that fit, counter and cycles). */
static int poll_memo_hit(SH2_struct *c,u32 budget,unsigned i) {
 const PollMemo *m=&poll_memo[i];
 if(!m->valid || c->regs.PC!=m->head || c->regs.PR!=m->pr || (int)c->regs.SR.part.T!=m->t || c->regs.GBR!=m->gbr)return 0;
 if(m->counter<16) {
  for(unsigned r=0;r<16;++r)if(r!=m->counter && c->regs.R[r]!=m->r[r])return 0;
  if(c->cycles>=budget)return 0;
 } else if(!mgx_regs16_equal(c->regs.R,m->r))return 0;
 for(unsigned k=0;k<m->nf;++k) {u16 op;if(!FOLD_FETCH(c,m->fa[k],&op) || op!=m->fop[k])return 0;}
 for(unsigned k=0;k<m->nr;++k) {u32 v;if(!poll_read(c,m->ra[k],m->rs[k],&v) || v!=m->rv[k])return 0;}
#ifdef MERCURYGX2_POLL_COUNT
 if(m->counter<16) {
  const u32 turns=(budget-c->cycles+m->cost-1)/m->cost;
  c->regs.R[m->counter]+=turns*m->step;c->cycles+=turns*m->cost;
  ++mgx_poll_count_folds[i];++poll_folds[i];++poll_memo_hits[i];
  return 1;
 }
#endif
 c->cycles=budget;++poll_folds[i];++poll_memo_hits[i];
 return 1;
}
#endif
static int poll_fold(SH2_struct *c,u32 budget,unsigned i) {
 PollState a,b;
#ifdef MERCURYGX2_POLL_MEMO
 if(poll_memo_hit(c,budget,i))return 1;
 poll_memo[i].valid=0;
#endif
 mgx_regs16_copy(a.r,c->regs.R);a.pr=c->regs.PR;a.t=c->regs.SR.part.T;
 if(!poll_pass(c,c->regs.PC,&a))return 0;
#ifdef MERCURYGX2_POLL_MEMO
 poll_memo_rec.nf=poll_memo_rec.nr=0;poll_memo_rec.bad=0;poll_rec=&poll_memo_rec;
 b=a;{const int ok=poll_pass(c,c->regs.PC,&b);poll_rec=NULL;if(!ok)return 0;}
#else
 b=a;if(!poll_pass(c,c->regs.PC,&b))return 0;
#endif
#ifdef MERCURYGX2_POLL_COUNT
 if(a.counter<16) { /* the state before pass 1: the passes do not change c */
  PollState start;mgx_regs16_copy(start.r,c->regs.R);start.pr=c->regs.PR;start.t=c->regs.SR.part.T;
#ifdef MERCURYGX2_POLL_MEMO
  if(!poll_count_fold(c,budget,i,&start,&a,&b))return 0;
  /* pass 2 took pass 1's path (same registers but the counter) */
  if(!poll_memo_rec.bad && b.counter==a.counter) {
   PollMemo *m=&poll_memo[i];*m=poll_memo_rec;
   m->head=c->regs.PC;mgx_regs16_copy(m->r,c->regs.R);m->pr=c->regs.PR;m->t=a.t;m->gbr=c->regs.GBR;
   m->counter=a.counter;m->step=a.step;m->cost=a.instrs+a.extra;m->valid=1;
  }
  return 1;
#else
  return poll_count_fold(c,budget,i,&start,&a,&b);
#endif
 }
 if(!mgx_regs16_equal(a.r,b.r) || a.pr!=b.pr || a.t!=b.t)return 0;
#else
 if(memcmp(&a,&b,sizeof(a)))return 0;
#endif
 mgx_regs16_copy(c->regs.R,a.r);c->regs.PR=a.pr;c->regs.SR.part.T=(unsigned)a.t;
 c->cycles=budget;++poll_folds[i];
#ifdef MERCURYGX2_POLL_MEMO
 /* pass 2 ran from the state just stored: it describes the next slice */
 if(!poll_memo_rec.bad
#ifdef MERCURYGX2_POLL_COUNT
    && b.counter>=16 /* pass 2 was not a counting turn (the next pass 1 takes its path) */
#endif
   ) {
  PollMemo *m=&poll_memo[i];*m=poll_memo_rec;
  m->head=c->regs.PC;mgx_regs16_copy(m->r,a.r);m->pr=a.pr;m->t=a.t;m->gbr=c->regs.GBR;m->counter=16;m->valid=1;
 }
#endif
 return 1;
}
#endif
#ifdef MGX_SETA_READ_HIST
/* Test builds only: device reads of generated code by address and SH-2
 * (with the slice start PC); the runner prints them (mgx_seta_read_hist). */
static struct {u32 a,pc;unsigned cpu;unsigned long long n;} rh[1024];
int mgx_seta_read_hist(int k,u32 *a,u32 *pc,unsigned *cpu,unsigned long long *n) {
 if(k<0 || k>=1024) {return 0;}
 *a=rh[k].a;*pc=rh[k].pc;*cpu=rh[k].cpu;*n=rh[k].n;return 1;
}
static void rh_note(u32 a) {
 const unsigned cpu=owner->isslave!=0;const u32 pc=owner->regs.PC;
 unsigned h=((a*2654435761u)^(pc*40503u)^cpu)>>22;
 for(unsigned p=0;p<1024;++p) {unsigned i=(h+p)&1023;if(rh[i].n && (rh[i].a!=a || rh[i].pc!=pc || rh[i].cpu!=cpu))continue;rh[i].a=a;rh[i].pc=pc;rh[i].cpu=cpu;++rh[i].n;return;}
}
#define MGX_READ_HIST(a) rh_note(a)
#else
#define MGX_READ_HIST(a) ((void)0)
#endif
#ifdef MERCURYGX2_SETA_DEVICE_READ
/* MappedMemoryRead*Nocache for areas 0, 1 and 5 is exactly one call through
 * the per-64KiB handler lists. Use them directly while that is the installed
 * read; any other area or installed read keeps the complete routine. Reads
 * of generated code happen only inside exec(), where owner is set. */
#define DEVICE_READ(name,type,list,full,nocache) \
 static type name(u32 a) { \
  unsigned area=a>>29; \
  if(!owner) {return 0;} \
  SETA_WAIT(a,sizeof(type),0); \
  MGX_READ_HIST(a); \
  if(owner->full==nocache && (area==0 || area==1 || area==5))return owner->list[(a>>16)&0xFFF](owner,a); \
  {DC_BEGIN const type dv=owner->full(owner,a);DC_END return dv;} \
 }
DEVICE_READ(device_read8,u8,ReadByteList,MappedMemoryReadByte,MappedMemoryReadByteNocache)
DEVICE_READ(device_read16,u16,ReadWordList,MappedMemoryReadWord,MappedMemoryReadWordNocache)
DEVICE_READ(device_read32,u32,ReadLongList,MappedMemoryReadLong,MappedMemoryReadLongNocache)
#endif
#ifdef MERCURYGX2_SETA_LINKS
/* The assembly form of DEVICE_READ (fastpath.h). Set for exactly the span in
 * which generated code runs with owner==c; direct_reads is kept. */
static void route(SH2_struct *c) {
 if(!c) {seta_route.ctx=0;return;}
#ifdef MERCURYGX2_SETA_WAITS
 seta_route.ctx=0;return; /* device reads through C (device_read*), which charge the wait */
#endif
 seta_route.full[0]=(u32)(uintptr_t)&c->MappedMemoryReadByte;
 seta_route.full[1]=(u32)(uintptr_t)&c->MappedMemoryReadWord;
 seta_route.full[2]=(u32)(uintptr_t)&c->MappedMemoryReadLong;
 seta_route.nocache[0]=(u32)(uintptr_t)MappedMemoryReadByteNocache;
 seta_route.nocache[1]=(u32)(uintptr_t)MappedMemoryReadWordNocache;
 seta_route.nocache[2]=(u32)(uintptr_t)MappedMemoryReadLongNocache;
 seta_route.list[0]=(u32)(uintptr_t)c->ReadByteList;
 seta_route.list[1]=(u32)(uintptr_t)c->ReadWordList;
 seta_route.list[2]=(u32)(uintptr_t)c->ReadLongList;
 seta_route.ctx=(u32)(uintptr_t)c;
}
#endif
void mgx_seta_notify(u32 a,unsigned n) {
#ifdef MERCURYGX2_SLAVE_CORE
 {extern void seta_mark_range(u32,unsigned);seta_mark_range(a,n);} /* conflicts of the speculative slave */
#endif
 if(opened)seta_invalidate(a,n);
}
static void notify(u32 a,u32 n) {mgx_seta_notify(a,n);}
static void reset(SH2_struct *c) {
 memset(&native_cpu[c->isslave!=0],0,sizeof(SH2));
#ifdef MERCURYGX2_IDLE_LOOPS
 memset(&idle_cache[c->isslave!=0],0,sizeof(idle_cache[0]));memset(idle_miss[c->isslave!=0],0,sizeof(idle_miss[0]));
#endif
 if(opened)seta_flush();
 SH2Interpreter.Reset(c);
#ifdef MERCURYGX2_FAST_RAM
 /* Reset occurs after memory allocation. Never bypass observed/cached buses.
  * External CPU/DMA writes keep the existing core's invalidation hooks. */
#if !defined(MERCURYGX2_MEMORY_OBSERVER) && !defined(SH2_TRACE)
 if(!yabsys.sh2_cache_enabled)
  seta_bind_ram(HighWram,LowWram,BiosRom);
 else
#endif
  seta_bind_ram(NULL,NULL,NULL);
#ifdef MGX_SETA_DEBUG_WATCH
 {extern int mgx_seta_lockstep;if(mgx_seta_lockstep)seta_bind_ram(NULL,NULL,NULL);} /* lockstep logs every access */
#endif
#endif
#ifdef MERCURYGX2_SETA_DCACHE
 {extern void seta_dcache_hooks(u32 (*r)(u32,unsigned),void (*w)(u32,unsigned,u32));
  if(yabsys.sh2_cache_enabled && !getenv("MGX_SETA_DC_SLOW"))seta_dcache_hooks(dc_read,dc_write);else seta_dcache_hooks(NULL,NULL);
  {const char *e=getenv("MGX_SETA_IFETCH");seta_ifetch_on=yabsys.sh2_cache_enabled && e && atoi(e);}}
#endif
}
static int init(enum SHMODELTYPE model,SH2_struct *m,SH2_struct *s) {
 memset(&stats,0,sizeof(stats));memset(native_cpu,0,sizeof(native_cpu));owner=0;
#ifdef MERCURYGX2_POLL_LOOPS
 memset(poll_folds,0,sizeof(poll_folds));
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
 memset(delay_folds,0,sizeof(delay_folds));memset(delay_iterations,0,sizeof(delay_iterations));
#endif
 if(model!=SHMT_SH2 || SH2InterpreterInit(model,m,s)) {stats.error=1;return -1;}
 void *rx=mgx_jit_arena_open(SETA_ARENA_WORDS*4u,&stats.core);
 if(!rx) {stats.error=2;return -1;}
 SetaBus bus={0,read_bus,write_bus,fetch_bus};
 if(!mgx_jit_arena_publish()) {mgx_jit_arena_close();stats.error=3;return -1;}
#ifdef MERCURYGX2_SLAVE_CORE
 /* Generated code is executed by the slave worker only if another core can
  * run the codegen area (checked once per boot, before the arena is used). */
 if(!xcore_checked) {xcore_ok=mgx_jit_arena_xcore_probe(stats.core==0?2:(stats.core+1)%3);xcore_checked=1;}
#endif
 if(!seta_open(rx,publish,bus)) {mgx_jit_arena_close();stats.error=3;return -1;}
#ifdef MERCURYGX2_RESET_TRACE
 memset(&reset_trace,0,sizeof(reset_trace));reset_pos=reset_rom_pos=0;reset_game_slices=0;
#endif
 opened=1;stats.ready=1;
#ifdef MERCURYGX2_SLAVE_CORE
 spec_open(stats.core==0?2:(stats.core+1)%3);
#endif
#ifdef MERCURYGX2_SETA_DEVICE_READ
 seta_fastpath_device_reads(device_read8,device_read16,device_read32);
#endif
 return 0;
}
static void deinit(void) {
#ifdef MERCURYGX2_SLAVE_CORE
 spec_close();
#endif
 if(opened) {seta_close();opened=0;if(!mgx_jit_arena_close())stats.error=4;}
 stats.ready=0;owner=0;SH2InterpreterDeInit();
}
#ifdef MGX_SETA_DEBUG_WATCH
/* Diagnosis only (never in a candidate): Seta x interpreter lockstep.
 * While mgx_seta_lockstep is nonzero (the runner stores the frame number),
 * each slice runs one Seta block at a time with work RAM unbound, so every
 * access of generated code goes through the SH2_struct's mapped functions,
 * which are logged here. Then the interpreter's opcode functions re-execute
 * the same block on a shadow context from the state before it: memory-like
 * areas read the pre-block contents (current memory with Seta's writes undone)
 * plus the shadow's own writes; device reads are replayed from Seta's log,
 * device writes compared with it. Registers and written bytes are compared. */
int mgx_seta_lockstep;
#include "sh2int.h"
typedef struct {u8 kind,size;u32 addr,val,old;} LkAcc; /* kind 0 mem read,1 mem write,2 io read,3 io write */
static LkAcc lk_log[8192];static unsigned lk_n,lk_over;
static struct {u32 p;u8 v;} lk_ov[8192];static unsigned lk_on,lk_io,lk_bad;
static char lk_why[256];
static readbytefunc o_rb;static readwordfunc o_rw;static readlongfunc o_rl;
static writebytefunc o_wb;static writewordfunc o_ww;static writelongfunc o_wl;
static u32 lk_r15word;
static SH2_struct lk_sh;static int lk_sh_ready;static unsigned lk_diffs;static unsigned long long lk_blocks,lk_skipped;
static int lk_mem(u32 a,u32 *p) {
 const unsigned area=a>>29;u32 q=a&0x1fffffff;
 if(area!=0 && area!=1 && area!=5)return 0;
 if(q>=0x06000000 && q<0x08000000) {*p=0x06000000|(q&0xfffff);return 1;}
 if(q>=0x00200000 && q<0x00300000) {*p=q;return 1;}
 if(q>=0x02400000 && q<0x02800000) {*p=q;return 1;}
 if(q>=0x05C00000 && q<0x05C80000) {*p=q;return 1;}
 if(q>=0x05E00000 && q<0x05E80000) {*p=q;return 1;}
 if(q<0x00080000) {*p=q;return 2;} /* BIOS: read-only memory */
 return 0;
}
static void lk_add(unsigned kind,unsigned size,u32 a,u32 v,u32 old) {
 if(lk_n>=sizeof(lk_log)/sizeof(lk_log[0])) {++lk_over;return;}
 lk_log[lk_n++]=(LkAcc){(u8)kind,(u8)size,a,v,old};
}
static u32 lk_real(SH2_struct *c,u32 a,unsigned n) {return n==1?o_rb(c,a):n==2?o_rw(c,a):o_rl(c,a);}
#define LK_R(name,type,n,orig) static type FASTCALL name(SH2_struct *c,u32 a) {u32 p;const type v=orig(c,a);lk_add(lk_mem(a,&p)?0:2,n,a,v,0);return v;}
LK_R(lk_rb,u8,1,o_rb) LK_R(lk_rw,u16,2,o_rw) LK_R(lk_rl,u32,4,o_rl)
#define LK_W(name,type,n,orig) static void FASTCALL name(SH2_struct *c,u32 a,type v) {u32 p;const int m=lk_mem(a,&p)==1 && !(a&(n-1)); \
  lk_add(m?1:3,n,a,v,m?lk_real(c,a,n):0);orig(c,a,v);}
LK_W(lk_wb,u8,1,o_wb) LK_W(lk_ww,u16,2,o_ww) LK_W(lk_wl,u32,4,o_wl)
/* pre-block byte at normalized address p: the first Seta write's old value, else memory now */
static u8 lk_pre(u32 p) {
 for(unsigned k=0;k<lk_n;++k) if(lk_log[k].kind==1) {u32 q;lk_mem(lk_log[k].addr,&q);
  if(p>=q && p<q+lk_log[k].size)return (u8)(lk_log[k].old>>(8*(lk_log[k].size-1-(p-q))));}
 return MappedMemoryReadByteNocache(owner,p);
}
static u8 lk_shadow_byte(u32 p) {
 for(unsigned k=lk_on;k--;)if(lk_ov[k].p==p)return lk_ov[k].v;
 return lk_pre(p);
}
static void lk_fail(const char *w,u32 a,unsigned n,u32 v) {
 if(!lk_bad)snprintf(lk_why,sizeof(lk_why),"%s addr=%08x size=%u val=%08x (io entry %u)",w,(unsigned)a,n,(unsigned)v,lk_io);
 ++lk_bad;
}
static u32 lk_sread(u32 a,unsigned n) {
 u32 p;const int m=lk_mem(a,&p);
 if(m) {u32 v=0;for(unsigned k=0;k<n;++k)v=(v<<8)|lk_shadow_byte(p+k);return v;}
 while(lk_io<lk_n && lk_log[lk_io].kind<2)++lk_io;
 if(lk_io<lk_n && lk_log[lk_io].kind==2 && lk_log[lk_io].addr==a && lk_log[lk_io].size==n)return lk_log[lk_io++].val;
 lk_fail("interp io read without matching Seta read",a,n,0);return 0;
}
static void lk_swrite(u32 a,unsigned n,u32 v) {
 u32 p;
 if(lk_mem(a,&p)==1) {for(unsigned k=0;k<n;++k)if(lk_on<sizeof(lk_ov)/sizeof(lk_ov[0]))lk_ov[lk_on++]=(typeof(lk_ov[0])){p+k,(u8)(v>>(8*(n-1-k)))};return;}
 while(lk_io<lk_n && lk_log[lk_io].kind<2)++lk_io;
 if(lk_io<lk_n && lk_log[lk_io].kind==3 && lk_log[lk_io].addr==a && lk_log[lk_io].size==n && lk_log[lk_io].val==v) {++lk_io;return;}
 lk_fail("interp io write differs from Seta",a,n,v);
}
static u8 FASTCALL lk_srb(SH2_struct *c,u32 a) {(void)c;return (u8)lk_sread(a,1);}
static u16 FASTCALL lk_srw(SH2_struct *c,u32 a) {(void)c;return (u16)lk_sread(a,2);}
static u32 FASTCALL lk_srl(SH2_struct *c,u32 a) {(void)c;return lk_sread(a,4);}
static void FASTCALL lk_swb(SH2_struct *c,u32 a,u8 v) {(void)c;lk_swrite(a,1,v);}
static void FASTCALL lk_sww(SH2_struct *c,u32 a,u16 v) {(void)c;lk_swrite(a,2,v);}
static void FASTCALL lk_swl(SH2_struct *c,u32 a,u32 v) {(void)c;lk_swrite(a,4,v);}
static void lk_regs(const char *t,const sh2regs_struct *r) {
 fprintf(stderr,"  %s PC=%08x SR=%03x PR=%08x GBR=%08x VBR=%08x MACH=%08x MACL=%08x\n  ",t,(unsigned)r->PC,(unsigned)(r->SR.all&0x3f3),(unsigned)r->PR,(unsigned)r->GBR,(unsigned)r->VBR,(unsigned)r->MACH,(unsigned)r->MACL);
 for(int k=0;k<16;++k)fprintf(stderr,"R%d=%08x%s",k,(unsigned)r->R[k],k==15?"\n":k%8==7?"\n  ":" ");
}
static void seta_to_regs(const SH2 *s,sh2regs_struct *r) {
 memcpy(r->R,s->r,sizeof(r->R));r->SR.all=s->sr;r->PC=s->pc;r->PR=s->pr;r->GBR=s->gbr;r->VBR=s->vbr;r->MACH=s->mach;r->MACL=s->macl;
}
/* Compare one executed Seta block (log in lk_log) with the interpreter. */
static u32 lk_compare(SH2_struct *c,unsigned i,const sh2regs_struct *before,const SH2 *s,u32 seta_cycles) {
 if(!lk_sh_ready) {memcpy(&lk_sh,c,sizeof(lk_sh));lk_sh_ready=1;}
 lk_sh.regs=*before;lk_sh.isslave=c->isslave;lk_sh.isSleeping=0;lk_sh.isIdle=0;lk_sh.NumberOfInterrupts=0;lk_sh.delay=0;
 lk_sh.MappedMemoryReadByte=lk_srb;lk_sh.MappedMemoryReadWord=lk_srw;lk_sh.MappedMemoryReadLong=lk_srl;
 lk_sh.MappedMemoryWriteByte=lk_swb;lk_sh.MappedMemoryWriteWord=lk_sww;lk_sh.MappedMemoryWriteLong=lk_swl;
 lk_on=0;lk_io=0;lk_bad=0;lk_why[0]=0;lk_sh.cycles=0;
 /* A Seta block ends after a taken branch (arrives at its end PC non-sequentially)
  * or, for LDC/length ends, sequentially; a block may pass its own end PC
  * sequentially before branching back to it. Prefer the branch arrival, keep
  * the first sequential arrival as the fallback. */
 static u32 tpc[512];static u16 top[512];unsigned steps=0;
 struct {int have;sh2regs_struct r;unsigned on,io,bad,steps;char why[256];} seq={0};
 int done=0;
 extern unsigned seta_debug_block_bytes(u32);
 const unsigned bytes=seta_debug_block_bytes(before->PC);
 while(steps<512) {
  const u32 pc=lk_sh.regs.PC;const u16 op=(u16)((fetchfunc *)lk_sh.fetchlist)[(pc>>20)&0xff](&lk_sh,pc);
  tpc[steps]=pc;top[steps]=op;++steps;lk_sh.instruction=op;
  /* BT/S, BF/S not taken: Seta ends the block before the delay slot and runs
   * the slot as the next block's first instruction (same net effect). */
  if(((op>>8)==0x8D || (op>>8)==0x8F) && s->pc==pc+2 && (((op>>8)==0x8D)!=(lk_sh.regs.SR.part.T!=0))) {lk_sh.regs.PC=pc+2;lk_sh.cycles+=1;done=1;break;} /* interpreter: not taken = 1 cycle */
  ((opcodefunc *)lk_sh.opcodes)[op](&lk_sh);
  if(lk_sh.isSleeping) {done=1;break;}
#ifdef MERCURYGX2_SETA_STORE_RUNS
  /* A store that invalidated compiled code leaves the Seta block at the next
   * instruction (side exit): stop at the same place. */
  {extern int seta_is_store(u16);if(seta_is_store(op) && s->pc==pc+2 && lk_sh.regs.PC==pc+2 && (u32)lk_sh.cycles==seta_cycles) {done=1;break;}}
#endif
  /* Known block length: every branch ends a Seta block, else the source end. */
  if(bytes) {if(lk_sh.regs.PC!=pc+2 || lk_sh.regs.PC==before->PC+bytes) {done=1;break;}continue;}
  if(lk_sh.regs.PC==s->pc) {
   if(lk_sh.regs.PC!=pc+2) {done=1;break;}
   if(!seq.have) {seq.have=1;seq.r=lk_sh.regs;seq.on=lk_on;seq.io=lk_io;seq.bad=lk_bad;seq.steps=steps;memcpy(seq.why,lk_why,sizeof(seq.why));}
  }
 }
 if(!done && seq.have) {lk_sh.regs=seq.r;lk_on=seq.on;lk_io=seq.io;lk_bad=seq.bad;steps=seq.steps;memcpy(lk_why,seq.why,sizeof(lk_why));}
 sh2regs_struct sr;seta_to_regs(s,&sr);
 int diff=lk_bad!=0;char what[512];int wl=snprintf(what,sizeof(what),"%s",lk_bad?lk_why:"");
 if(lk_sh.regs.PC!=sr.PC) {diff=1;wl+=snprintf(what+wl,sizeof(what)-wl," PC");}
 for(int k=0;k<16;++k)if(lk_sh.regs.R[k]!=sr.R[k]) {diff=1;wl+=snprintf(what+wl,sizeof(what)-wl," R%d",k);}
 if((lk_sh.regs.SR.all&0x3f3)!=(sr.SR.all&0x3f3)) {diff=1;wl+=snprintf(what+wl,sizeof(what)-wl," SR");}
 if(lk_sh.regs.PR!=sr.PR || lk_sh.regs.GBR!=sr.GBR || lk_sh.regs.VBR!=sr.VBR || lk_sh.regs.MACH!=sr.MACH || lk_sh.regs.MACL!=sr.MACL) {diff=1;wl+=snprintf(what+wl,sizeof(what)-wl," PR/GBR/VBR/MAC");}
 /* every byte written by either side */
 unsigned memdiff=0;u32 md[16][3];
 for(unsigned k=0;k<lk_n;++k) if(lk_log[k].kind==1) {u32 q;lk_mem(lk_log[k].addr,&q);
  for(unsigned b=0;b<lk_log[k].size;++b) {const u8 sv=MappedMemoryReadByteNocache(c,q+b),iv=lk_shadow_byte(q+b);
   if(sv!=iv) {if(memdiff<16) {md[memdiff][0]=q+b;md[memdiff][1]=sv;md[memdiff][2]=iv;}++memdiff;}}}
 for(unsigned k=0;k<lk_on;++k) {const u8 sv=MappedMemoryReadByteNocache(c,lk_ov[k].p),iv=lk_shadow_byte(lk_ov[k].p);
  if(sv!=iv) {if(memdiff<16) {md[memdiff][0]=lk_ov[k].p;md[memdiff][1]=sv;md[memdiff][2]=iv;}++memdiff;}}
 if(memdiff) {diff=1;wl+=snprintf(what+wl,sizeof(what)-wl," MEM(%u)",memdiff);}
 if(lk_over) {diff=1;wl+=snprintf(what+wl,sizeof(what)-wl," LOG-OVERFLOW");}
 if(!diff)return lk_sh.cycles;
 ++lk_diffs;if(lk_diffs>40)return lk_sh.cycles;
 fprintf(stderr,"LOCKSTEP DIFF #%u frame=%d %s block %08x bytes=%u steps=%u:%s\n",lk_diffs,mgx_seta_lockstep,i?"S":"M",(unsigned)before->PC,bytes,steps,what);
 lk_regs("before",before);lk_regs("seta  ",&sr);lk_regs("interp",&lk_sh.regs);
 for(unsigned k=0;k<memdiff && k<16;++k)fprintf(stderr,"  mem %08x seta=%02x interp=%02x\n",(unsigned)md[k][0],(unsigned)md[k][1],(unsigned)md[k][2]);
 fprintf(stderr,"  interp path:");for(unsigned k=0;k<steps;++k)fprintf(stderr," %08x:%04x",(unsigned)tpc[k],(unsigned)top[k]);fprintf(stderr,"\n");
 if(lk_diffs<=3) { /* the generated code of that block, for offline disassembly */
  extern u32 seta_table[],seta_tags[];
#ifdef MERCURYGX2_SETA_LINKS
  extern u32 seta_read_base[];
  fprintf(stderr,"  word@R15 before=%04x now=%04x read_base[%03x]=%08x\n",(unsigned)lk_r15word,(unsigned)o_rw(c,before->R[15]&~1u),(unsigned)(before->R[15]>>20),(unsigned)seta_read_base[before->R[15]>>20]);
#endif
  u32 sector=((before->PC>>23)&0xC)|((before->PC>>20)&0x2);sector=((0x8FF5u<<sector)<<5)&0x180000;
  const u32 index=((before->PC>>1)&0x7FFFF)|sector,block=seta_table[index];
  fprintf(stderr,"  ppc block=%08x tag=%08x:",(unsigned)block,(unsigned)seta_tags[index]);
  if(seta_tags[index]==before->PC)for(unsigned k=0;k<96;++k)fprintf(stderr," %08x",(unsigned)((const u32 *)(uintptr_t)block)[k]);
  fprintf(stderr,"\n");
 }
 fprintf(stderr,"  seta accesses (%u):",lk_n);for(unsigned k=0;k<lk_n && k<96;++k)fprintf(stderr," %c%u@%08x=%08x","rRiI"[lk_log[k].kind],lk_log[k].size,(unsigned)lk_log[k].addr,(unsigned)lk_log[k].val);fprintf(stderr,"\n");
 fflush(stderr);
 return lk_sh.cycles;
}
/* Blocks whose Seta cycle count differs from the interpreter's. */
static struct {u32 pc,seta,interp;u64 n;} lk_cyc[8192];
static u64 lk_cyc_total[2],lk_cyc_blocks;
static void lk_cycles(u32 pc,u32 seta,u32 interp) {
 lk_cyc_total[0]+=seta;lk_cyc_total[1]+=interp;++lk_cyc_blocks;
 if(seta==interp)return;
 unsigned h=((pc>>1)*2654435761u)>>19;
 for(unsigned k=0;k<8192;++k,h=(h+1)&8191) {
  if(lk_cyc[h].n && (lk_cyc[h].pc!=pc || lk_cyc[h].seta!=seta || lk_cyc[h].interp!=interp))continue;
  lk_cyc[h].pc=pc;lk_cyc[h].seta=seta;lk_cyc[h].interp=interp;++lk_cyc[h].n;return;
 }
}
static void lk_install(SH2_struct *c,int on) {
 if(on) {o_rb=c->MappedMemoryReadByte;o_rw=c->MappedMemoryReadWord;o_rl=c->MappedMemoryReadLong;o_wb=c->MappedMemoryWriteByte;o_ww=c->MappedMemoryWriteWord;o_wl=c->MappedMemoryWriteLong;
  c->MappedMemoryReadByte=lk_rb;c->MappedMemoryReadWord=lk_rw;c->MappedMemoryReadLong=lk_rl;c->MappedMemoryWriteByte=lk_wb;c->MappedMemoryWriteWord=lk_ww;c->MappedMemoryWriteLong=lk_wl;}
 else {c->MappedMemoryReadByte=o_rb;c->MappedMemoryReadWord=o_rw;c->MappedMemoryReadLong=o_rl;c->MappedMemoryWriteByte=o_wb;c->MappedMemoryWriteWord=o_ww;c->MappedMemoryWriteLong=o_wl;}
}
/* The slice of exec(), one block at a time, each compared. Same cycle result
 * as one seta_run except the idle-loop exit (cycles set to 0 = rest of slice). */
static void lk_slice(SH2_struct *c,SH2 *s,unsigned i,u32 budget) {
 static int unbound;
 if(!unbound) {seta_bind_ram(NULL,NULL,NULL);unbound=1;fprintf(stderr,"LOCKSTEP active: work RAM unbound\n");}
 lk_install(c,1);
 while(c->cycles<budget && !stats.error) {
  sh2regs_struct before;seta_to_regs(s,&before);
#ifdef MERCURYGX2_SETA_LDC_IRQ
  const uint64_t ldc0=ldc_irqs[i];
#else
  const uint64_t ldc0=0;
#endif
  lk_n=0;lk_over=0;s->cycles=c->cycles;
  lk_r15word=o_rw(c,before.R[15]&~1u);
#ifdef MGX_SETA_DEBUG_REGS
  {extern u32 mgx_seta_block_pc[2];mgx_seta_block_pc[i]=before.PC;}
#endif
#ifdef MERCURYGX2_SETA_LINKS
  route(c);
#endif
  if(!seta_run(s,c->cycles+1))stats.error=5;
#ifdef MERCURYGX2_SETA_LINKS
  route(0);
#endif
  const int idle_exit=s->cycles==0 && s->pc==before.PC;
  c->cycles=idle_exit?budget:c->cycles+1+s->cycles;
  ++lk_blocks;
  { /* debug: MGX_SETA_WATCH + MGX_SETA_WATCH_MASK in lockstep: the block (and
       its logged writes) that stores a value outside mask:value there */
   static u32 w=1,last,mask,ok;
   if(w==1) {const char *e=getenv("MGX_SETA_WATCH");w=e?(u32)strtoul(e,NULL,16):0;
    const char *m=getenv("MGX_SETA_WATCH_MASK");if(m) {char *x;mask=(u32)strtoul(m,&x,16);if(*x==':')ok=(u32)strtoul(x+1,NULL,16);}
    if(w)last=MappedMemoryReadLongNocache(c,w);}
   if(w) {const u32 v=MappedMemoryReadLongNocache(c,w);
    if(v!=last && mask && (v&mask)!=ok) {
     fprintf(stderr,"LKWATCH cpu=%u block=%08x end=%08x %08x -> %08x\n",i,(unsigned)before.PC,(unsigned)s->pc,(unsigned)last,(unsigned)v);
     for(int r=0;r<16;++r)fprintf(stderr," R%d=%08x",r,(unsigned)before.R[r]);fprintf(stderr," PR=%08x GBR=%08x\n",(unsigned)before.PR,(unsigned)before.GBR);
     for(unsigned k=0;k<lk_n;++k)fprintf(stderr,"  acc kind=%u size=%u addr=%08x val=%08x\n",lk_log[k].kind,lk_log[k].size,(unsigned)lk_log[k].addr,(unsigned)lk_log[k].val);
     for(u32 a=(before.PC&~1u)-16;a<(s->pc&~1u)+8;a+=2)fprintf(stderr,"  code %08x %04x\n",(unsigned)a,(unsigned)MappedMemoryReadWordNocache(c,a));
     fprintf(stderr,"  after: R0=%08x R1=%08x R2=%08x R3=%08x R4=%08x R5=%08x R6=%08x R7=%08x SR=%08x\n",(unsigned)s->r[0],(unsigned)s->r[1],(unsigned)s->r[2],(unsigned)s->r[3],(unsigned)s->r[4],(unsigned)s->r[5],(unsigned)s->r[6],(unsigned)s->r[7],(unsigned)s->sr);
    }
    last=v;}
  }
#ifdef MERCURYGX2_SETA_LDC_IRQ
  if(ldc_irqs[i]!=ldc0)
#else
  if(0)
#endif
   ++lk_skipped;
  else if(!stats.error) {
   const u32 seta=idle_exit?0:1+s->cycles,interp=lk_compare(c,i,&before,s,seta);
   if(i==0 && !idle_exit) {
    lk_cycles(before.PC,seta,interp);
    /* MGX_SETA_LK_CYCLES=1: advance the master by the interpreter's count instead. */
    static int use=-1;if(use<0) {const char *e=getenv("MGX_SETA_LK_CYCLES");use=e?atoi(e):0;}
    if(use)c->cycles=c->cycles-seta+(interp?interp:1);
   }
  }
  (void)ldc0;
  if(s->flags&SH2_FLAG_SLEEPING)break;
 }
 lk_install(c,0);
}
/* MGX_SETA_PROFILE=1: cycles per slice-start PC, per CPU (diagnosis only). */
static struct {u32 pc;u64 cycles,slices;} prof[2][4096];
static int prof_on=-1;
int mgx_seta_frame; /* set by the runner each frame */
static void prof_add(unsigned i,u32 pc,u32 cycles) {
 if(prof_on<0) {const char *e=getenv("MGX_SETA_PROFILE");prof_on=e?atoi(e):0;}
 if(!prof_on || mgx_seta_frame<prof_on)return; /* MGX_SETA_PROFILE=first frame */
 unsigned h=((pc>>1)*2654435761u)>>20;
 for(unsigned k=0;k<4096;++k,h=(h+1)&4095) {
  if(prof[i][h].slices && prof[i][h].pc!=pc)continue;
  prof[i][h].pc=pc;prof[i][h].cycles+=cycles;++prof[i][h].slices;return;
 }
}
static void prof_report(void) {
 if(prof_on<=0)return;
 for(unsigned i=0;i<2;++i) {
  u64 total=0;for(unsigned k=0;k<4096;++k)total+=prof[i][k].cycles;
  fprintf(stderr,"PROFILE %s total_cycles=%llu\n",i?"slave":"master",(unsigned long long)total);
  for(int top=0;top<25;++top) {
   int best=-1;u64 bw=0;for(int k=0;k<4096;++k)if(prof[i][k].cycles>bw) {bw=prof[i][k].cycles;best=k;}
   if(best<0)break;
   fprintf(stderr,"PROF %s pc=%08x cycles=%llu (%.1f%%) slices=%llu\n",i?"S":"M",(unsigned)prof[i][best].pc,(unsigned long long)bw,total?100.0*bw/total:0.0,(unsigned long long)prof[i][best].slices);
   prof[i][best].cycles=0;
  }
 }
}
void mgx_seta_lockstep_report(void) {
 prof_report();
 fprintf(stderr,"LOCKSTEP blocks=%llu skipped_ldc=%llu diffs=%u\n",lk_blocks,lk_skipped,lk_diffs);
 fprintf(stderr,"LOCKSTEP master cycles seta=%llu interp=%llu over %llu blocks\n",(unsigned long long)lk_cyc_total[0],(unsigned long long)lk_cyc_total[1],(unsigned long long)lk_cyc_blocks);
 for(int top=0;top<40;++top) { /* largest |seta-interp|*n first */
  int best=-1;long long bw=0;
  for(int k=0;k<8192;++k)if(lk_cyc[k].n) {long long w=(long long)lk_cyc[k].n*((long long)lk_cyc[k].seta-(long long)lk_cyc[k].interp);if(w<0)w=-w;if(w>bw) {bw=w;best=k;}}
  if(best<0)break;
  fprintf(stderr,"LKCYC pc=%08x seta=%u interp=%u n=%llu\n",(unsigned)lk_cyc[best].pc,(unsigned)lk_cyc[best].seta,(unsigned)lk_cyc[best].interp,(unsigned long long)lk_cyc[best].n);
  lk_cyc[best].n=0;
 }
}
#endif
#ifdef MERCURYGX2_SCU_CBUS_HALT
/* round 99: an SCU DMA on the CPU bus halts both SH-2s while it runs
 * (scu.c ScuCBusHalt, Mednafen's RecalcDMAHalt): a slice that starts while
 * one is active is skipped, the DMA advancing by time in ScuExec meanwhile.
 * The SH-2 whose write started it ends its slice at the end of the current
 * generated block (or at once outside generated code). */
extern int ScuCBusHalt(void);
extern void (*mgx_scu_halt_hook)(void),(*mgx_scu_charge_hook)(u32);
static int seta_in_run;
static u32 run_budget;
unsigned long long mgx_scu_halt_slices[2],mgx_scu_halt_ends[2];
static void scu_halt_now(void) {
 if(!owner)return;
 const unsigned i=owner->isslave!=0;++mgx_scu_halt_ends[i];
 /* inside seta_run the count is relative (cycles - budget, the block exits
    when it reaches 0; c->cycles = budget + s->cycles afterwards) */
 if(seta_in_run) {if((s32)native_cpu[i].cycles<0)native_cpu[i].cycles=0;}
 else if(owner->cycles<run_budget)owner->cycles=run_budget;
}
/* a DMA that only read the CPU bus ran to its end inside the SH-2 write that
   started it: both SH-2s were halted for its time, which goes to the CPU that
   started it (relative count inside seta_run) and to the other one (its next
   or current slice is that much shorter; the excess carries over as usual) */
static void scu_charge_now(u32 n) {
 if(!owner)return;
 const unsigned i=owner->isslave!=0;
 if(seta_in_run)native_cpu[i].cycles+=n;else owner->cycles+=n;
 SH2_struct *const other=i?MSH2:SSH2;
 if(other)other->cycles+=n;
}
#endif
#ifdef MERCURYGX2_SCU_DSP_SYNC
/* scu.c ScuDspSync: the running SH-2's cycles in its slice (0 outside one) */
extern u32 (*mgx_sh2_pos_hook)(void);
static int dsp_in_run;
static u32 dsp_budget;
static u32 sh2_pos_now(void) {
 if(!owner)return 0;
 const unsigned i=owner->isslave!=0;
 const s32 p=dsp_in_run?(s32)dsp_budget+(s32)native_cpu[i].cycles:(s32)owner->cycles;
 return p<0?0:(u32)p>dsp_budget?dsp_budget:(u32)p;
}
#endif
#ifdef MERCURYGX2_SH2_DMA_AHEAD
/* sh2core.c MgxSh2DmaAhead: the requested cycles of sh's running slice
   (0 outside one), for an on-chip DMA started inside it */
extern u32 (*mgx_sh2_budget_hook)(SH2_struct *sh);
static u32 dma_budget;
static u32 sh2_budget_now(SH2_struct *sh) {return owner && owner==sh?dma_budget:0;}
#endif
#ifdef MERCURYGX2_RESET_TRACE
/* 109 (diagnostic): Deep Fear (physical 102) went back to the BIOS CD menu
 * during a room change, with no reset buttons held, and the replay of the
 * session did not reach it. The master's last slices (start PC, PR, R15,
 * end PC) are kept in a ring (slices starting in the BIOS ROM in a second
 * one); the first time the master reaches the BIOS
 * reset code (0x200-0x29F, or a fill routine it called) after running the
 * game, the ring, the registers
 * and the stack words are frozen for the log (with the CD commands, cs2.c).
 * Read only: no emulated state changes. */
extern unsigned long long mercury_saturn_frames(void) __attribute__((weak));
extern unsigned mgx_cs2_trace(u16 out[32][9]); /* cs2.c */
static int reset_in_rom(u32 a) {return (a>>29)<=1 && (a&0x07FFFFFF)<0x80000;}
static void reset_trace_slice(SH2_struct *c,u32 start,u32 pr,u32 r15) {
 const u32 end=c->regs.PC,phys=end&0x07FFFFFF;
 /* slices starting in the BIOS ROM go to their own small ring, so a long
    BIOS start-up cannot push the game's last slices out */
 if(reset_in_rom(start)) {const unsigned j=reset_rom_pos++%RESET_ROM_RING;
  reset_rom[j].start=start;reset_rom[j].pr=pr;reset_rom[j].r15=r15;reset_rom[j].end=end;}
 else {const unsigned j=reset_pos++%RESET_RING;
  reset_ring[j].start=start;reset_ring[j].pr=pr;reset_ring[j].r15=r15;reset_ring[j].end=end;}
 if((start&0x0FF00000)==0x06000000) {if(reset_game_slices<0xFFFFFFFFu)++reset_game_slices;}
 if(phys<0x200 || phys>=0x300 || (end>>29)>1 || reset_game_slices<100000 || reset_trace.ready)return;
 /* 0x2A0-0x2FF are also fill routines that games call (Burning Rangers at
    boot): only the reset code itself, or a fill it called (PR in it) */
 if(phys>=0x2A0 && ((c->regs.PR&0x07FFFFFF)<0x200 || (c->regs.PR&0x07FFFFFF)>=0x2A0 || (c->regs.PR>>29)>1))return;
 /* the BIOS reset code after the game ran: freeze once per boot */
 reset_trace.frame=mercury_saturn_frames?mercury_saturn_frames():0;
 for(unsigned k=0;k<RESET_RING;++k) {const unsigned j=(reset_pos-RESET_RING+k)%RESET_RING;
  reset_trace.start[k]=reset_ring[j].start;reset_trace.pr[k]=reset_ring[j].pr;reset_trace.r15[k]=reset_ring[j].r15;reset_trace.end[k]=reset_ring[j].end;}
 for(unsigned k=0;k<RESET_ROM_RING;++k) {const unsigned j=(reset_rom_pos-RESET_ROM_RING+k)%RESET_ROM_RING;
  reset_trace.rom_start[k]=reset_rom[j].start;reset_trace.rom_pr[k]=reset_rom[j].pr;reset_trace.rom_end[k]=reset_rom[j].end;}
 for(unsigned k=0;k<16;++k)reset_trace.r[k]=c->regs.R[k];
 reset_trace.sr=c->regs.SR.all;reset_trace.pr_now=c->regs.PR;reset_trace.vbr=c->regs.VBR;reset_trace.gbr=c->regs.GBR;
 {const u32 sp=reset_ring[(reset_pos-1)%RESET_RING].r15; /* at the start of the game's last slice */
  reset_trace.sp=sp;
  for(unsigned k=0;k<16;++k)reset_trace.stack[k]=((sp&0x0FF00000)==0x06000000)?MappedMemoryReadLongNocache(c,sp+4*k):0;}
 reset_trace.cd_count=mgx_cs2_trace(reset_trace.cd);
 reset_trace.game_slices=reset_game_slices;reset_game_slices=0;
 reset_trace.ready=1;
}
int mgx_reset_trace_take(MgxResetTrace *out) {
 if(!reset_trace.ready || reset_trace.taken)return 0;
 if(out)*out=reset_trace;
 reset_trace.taken=1;
 return 1;
}
#endif
static void exec(SH2_struct *c,u32 budget) {
 unsigned i=c->isslave!=0;SH2 *s=&native_cpu[i];
 if(!opened || stats.error) {c->cycles=budget;return;}
#ifdef MERCURYGX2_SCU_CBUS_HALT
 mgx_scu_halt_hook=scu_halt_now;mgx_scu_charge_hook=scu_charge_now;run_budget=budget;
 if(ScuCBusHalt()) {if(c->cycles<budget)c->cycles=budget;++mgx_scu_halt_slices[i];return;}
#endif
#ifdef MERCURYGX2_SCU_DSP_SYNC
 mgx_sh2_pos_hook=sh2_pos_now;dsp_budget=budget;
#endif
 owner=c;
#ifdef MERCURYGX2_SH2_DMA_AHEAD
 mgx_sh2_budget_hook=sh2_budget_now;dma_budget=budget;
#endif
 /* Consume the actual core queue here. Device callbacks may enqueue new IRQs
  * during execution; never copy an old native queue back over those IRQs. */
 if(c->NumberOfInterrupts && c->interrupts[c->NumberOfInterrupts-1].level>c->regs.SR.part.I) {
  unsigned irq=c->NumberOfInterrupts-1;
  c->regs.R[15]-=4;c->MappedMemoryWriteLong(c,c->regs.R[15],c->regs.SR.all);
  c->regs.R[15]-=4;c->MappedMemoryWriteLong(c,c->regs.R[15],c->regs.PC);
  c->regs.SR.part.I=c->interrupts[irq].level;
  c->regs.PC=c->MappedMemoryReadLong(c,c->regs.VBR+4*c->interrupts[irq].vector);
  --c->NumberOfInterrupts;c->isSleeping=c->isIdle=0;++stats.interrupts[i];
 }
 #ifdef MERCURYGX2_SLAVE_CORE
 if(i)slave_ran_code=0;else master_ran_code=0; /* set below when generated code runs */
 #endif
 if(c->cycles>=budget) {owner=0;return;}
 if(c->isSleeping) {c->cycles=budget;++stats.sleeps[i];owner=0;return;}
#ifdef MGX_SETA_DEBUG_WATCH
 { /* Diagnosis only: MGX_SETA_INTERP=lo-hi[,cpu] runs slices starting in that PC range on the interpreter. */
  static u32 lo=1,hi;static int cpu;
  if(lo==1) {const char *r=getenv("MGX_SETA_INTERP");lo=hi=0;cpu=0;if(r) {char *e;lo=(u32)strtoul(r,&e,16);if(*e=='-')hi=(u32)strtoul(e+1,&e,16);if(*e==',' || *e==':')cpu=atoi(e+1); /* round 105: ':' too (the runner splits cases at commas) */}}
  if(hi && (int)i==cpu && c->regs.PC>=lo && c->regs.PC<hi) {SH2InterpreterExec(c,budget);owner=0;return;}
 }
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
 /* A slice always starts at a block boundary, and the block at a countdown
  * loop head is exactly [dt,bf]. Same source peek as the compiler. */
 if(delay_loops) {
  u16 dt=0,bf=0;
  if(fetch_bus(0,c->regs.PC,&dt) && (dt&0xf0ff)==0x4010 && fetch_bus(0,c->regs.PC+2,&bf)) {
   const u32 n=mgx_delay_loop_fold(dt,bf,c->regs.R,&c->cycles,budget);
   if(n) {
    c->regs.SR.part.T=0;++delay_folds[i];delay_iterations[i]+=n;
    if(c->cycles>=budget) {owner=0;return;} // the slice ended on a loop boundary
   }
#ifdef MERCURYGX2_DELAY_SLICE
   /* What is left of this loop in the slice, by the executor's own rule for
    * the block [dt,bf]: it starts while cycles<budget; taken costs 4 cycles
    * and stays at the loop head, not taken costs 2, sets T and leaves at
    * head+4 (compiler.c: DT 1 cycle; BF not taken curr_cycles+1, taken +2+1). */
   if(bf==0x8bfd) {
    u32 *rn=&c->regs.R[(dt>>8)&15];
    while(c->cycles<budget) {
     if(--*rn) {c->regs.SR.part.T=0;c->cycles+=4;++delay_iterations[i];}
     else {c->regs.SR.part.T=1;c->cycles+=2;c->regs.PC+=4;break;}
    }
    if(c->cycles>=budget) {owner=0;return;}
   }
#endif
  }
 }
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
 if(idle_loops && idle_fold(c,budget,i)) {++stats.slices[i];owner=0;return;}
#endif
#ifdef MGX_IDLE_VERIFY
 /* run the slice, then compare (below) */
#endif
#ifdef MERCURYGX2_POLL_LOOPS
 if(poll_loops && poll_fold(c,budget,i)) {
#ifdef MGX_IDLE_VERIFY
  idle_v[i].on=0; /* the slice did not run: nothing to compare */
#endif
  ++stats.slices[i];owner=0;return;}
#endif
 mgx_regs16_copy(s->r,c->regs.R);s->sr=c->regs.SR.all;s->pc=c->regs.PC;
 s->pr=c->regs.PR;s->gbr=c->regs.GBR;s->vbr=c->regs.VBR;s->mach=c->regs.MACH;s->macl=c->regs.MACL;
 s->cycles=c->cycles;s->iqr_count=0;s->flags=i?SH2_FLAG_SLAVE:0;
 u32 before=c->cycles;
#ifdef MERCURYGX2_RESET_TRACE
 const u32 before_pc=c->regs.PC,before_pr=c->regs.PR,before_r15=c->regs.R[15];
#endif
#ifdef MGX_SETA_DEBUG_WATCH
 /* Diagnosis only (never in a candidate): MGX_SETA_WATCH=hexaddr reports the
  * slice in which that long changed, with the slice start/end PCs. */
 static u32 dbg_watch=1,dbg_value;
 if(dbg_watch==1) {const char *w=getenv("MGX_SETA_WATCH");dbg_watch=w?(u32)strtoul(w,NULL,16):0;if(dbg_watch)dbg_value=MappedMemoryReadLongNocache(c,dbg_watch);}
 const u32 dbg_pc=c->regs.PC;
#endif
 #ifdef MGX_SETA_DEBUG_WATCH
 if(mgx_seta_lockstep) lk_slice(c,s,i,budget); else {
 #endif
 #ifdef MERCURYGX2_SETA_LINKS
 route(c);
 #endif
#ifdef MERCURYGX2_SCU_CBUS_HALT
 seta_in_run=1;
#endif
#ifdef MERCURYGX2_SCU_DSP_SYNC
 dsp_in_run=1;
#endif
 if(!seta_run(s,budget))stats.error=5;
#ifdef MERCURYGX2_SCU_CBUS_HALT
 seta_in_run=0;
#endif
#ifdef MERCURYGX2_SCU_DSP_SYNC
 dsp_in_run=0;
#endif
 #ifdef MERCURYGX2_SLAVE_CORE
 if(i)slave_ran_code=1;else master_ran_code=1;
 #endif
#ifdef MGX_SETA_DEBUG_WATCH
 if(dbg_watch) {const u32 v=MappedMemoryReadLongNocache(c,dbg_watch);
  /* MGX_SETA_WATCH_MASK=mask:value: report only changes to values with (v & mask) != value */
  static u32 dbg_mask=1,dbg_ok;if(dbg_mask==1) {const char *m=getenv("MGX_SETA_WATCH_MASK");dbg_mask=0;if(m) {char *e;dbg_mask=(u32)strtoul(m,&e,16);if(*e==':')dbg_ok=(u32)strtoul(e+1,NULL,16);}}
  if(v!=dbg_value && dbg_mask && (v&dbg_mask)==dbg_ok) dbg_value=v;
  if(v!=dbg_value)fprintf(stderr,"SWATCH %s slice %08x..%08x %08x -> %08x R15=%08x ldc=%llu\n",i?"S":"M",(unsigned)dbg_pc,(unsigned)s->pc,(unsigned)dbg_value,(unsigned)v,(unsigned)s->r[15],
#ifdef MERCURYGX2_SETA_LDC_IRQ
   (unsigned long long)ldc_irqs[0]
#else
   0ull
#endif
   );dbg_value=v;}
#endif
 #ifdef MERCURYGX2_SETA_LINKS
 route(0);
 #endif
 #ifdef MGX_SETA_DEBUG_WATCH
 c->cycles=budget+s->cycles;}
 if(mgx_seta_lockstep) s->cycles=(s32)(c->cycles-budget);
 #endif
 mgx_regs16_copy(c->regs.R,s->r);c->regs.SR.all=s->sr;c->regs.PC=s->pc;
 c->regs.PR=s->pr;c->regs.GBR=s->gbr;c->regs.VBR=s->vbr;c->regs.MACH=s->mach;c->regs.MACL=s->macl;
 /* Seta carries (executed - requested); Yabause subtracts requested after
  * timers/DMA. Translate once, otherwise budgets would be subtracted twice. */
 c->cycles=budget+s->cycles;c->isSleeping=(s->flags&SH2_FLAG_SLEEPING)!=0;
 if(seta_foreign) {
  /* 0.4.1: the slice reached code Seta does not compile (VDP1 RAM: The
     House of the Dead); the interpreter runs the rest of it. Writes to work
     RAM still reach Seta (mgx_seta_notify); the next slice is Seta's again. */
  seta_foreign=0;++mgx_seta_foreign_slices[i];
  if(!c->isSleeping && c->cycles<budget)SH2InterpreterExec(c,budget);
 }
#ifdef MERCURYGX2_RESET_TRACE
 if(!i)reset_trace_slice(c,before_pc,before_pr,before_r15);
#endif
 ++stats.slices[i];stats.cycles[i]+=c->cycles-before;owner=0;
#ifdef MGX_IDLE_VERIFY
 idle_verify_end(c,i);
#endif
#ifdef MGX_SETA_DEBUG_WATCH
 prof_add(i,dbg_pc,c->cycles-before);
#endif
}
#ifdef MERCURYGX2_SETA_LDC_IRQ
/* Called by jit_ldc_endblock_test after a block ended on LDC ...,SR, with
 * s->r[15], s->sr and s->pc current. Same acceptance as the slice start in
 * exec() (top of the core queue, level above the mask), at the instruction
 * boundary where the mask may just have dropped. Memory through the core's
 * mapped accessors, exactly as the slice start does. */
void seta_ldc_irq(SH2 *s) {
 SH2_struct *c=owner;
 if(!c || !c->NumberOfInterrupts)return;
 const unsigned irq=c->NumberOfInterrupts-1,i=c->isslave!=0;
 if(c->interrupts[irq].level<=SH2_SR_I(s->sr))return;
 s->r[15]-=4;c->MappedMemoryWriteLong(c,s->r[15],s->sr);
 s->r[15]-=4;c->MappedMemoryWriteLong(c,s->r[15],s->pc);
 s->sr=SH2_SR_SET_I(s->sr,c->interrupts[irq].level);
 s->pc=c->MappedMemoryReadLong(c,s->vbr+4*c->interrupts[irq].vector);
 --c->NumberOfInterrupts;c->isSleeping=c->isIdle=0;++stats.interrupts[i];++ldc_irqs[i];
}
void mgx_seta_ldc_irq_stats(uint64_t out[2]) {out[0]=ldc_irqs[0];out[1]=ldc_irqs[1];}
unsigned seta_ldc_enabled=1; /* read by compiler.c (SETA_LDC_END) */
int mgx_seta_ldc_irq(int enabled) {if(opened)return 0;seta_ldc_enabled=!!enabled;return 1;}
int mgx_seta_ldc_irq_enabled(void) {return seta_ldc_enabled!=0;}
#endif
#ifdef MERCURYGX2_SLAVE_CORE
#include "slave_spec.inc"
#endif
void mgx_seta_configure(void) {
 MercurySH2Seta=SH2Interpreter;MercurySH2Seta.id=101;
 MercurySH2Seta.Name="Seta PPC / uncached compatibility";
 MercurySH2Seta.Init=init;MercurySH2Seta.DeInit=deinit;
 MercurySH2Seta.Reset=reset;MercurySH2Seta.Exec=exec;MercurySH2Seta.WriteNotify=notify;
}
int mgx_seta_select(int enabled) {if(opened)return 0;selected=!!enabled;return 1;}
#ifdef MERCURYGX2_SETA_FASTPATH
void mgx_seta_fastpath_stats(uint64_t out[3]) {u64 v[3]={0,0,0};if(opened)seta_fastpath_stats(v);out[0]=v[0];out[1]=v[1];out[2]=v[2];}
#ifdef MERCURYGX2_SETA_LINKS
void mgx_seta_links_stats(uint64_t out[3]) {u64 v[3]={0,0,0};if(opened)seta_links_stats(v);out[0]=v[0];out[1]=v[1];out[2]=v[2];}
#endif
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
int mgx_seta_delay_loops(int enabled) {if(opened)return 0;delay_loops=!!enabled;return 1;}
int mgx_seta_delay_loops_enabled(void) {return delay_loops;}
void mgx_seta_delay_stats(uint64_t folds[2],uint64_t iterations[2]) {
 for(unsigned i=0;i<2;++i) {if(folds)folds[i]=delay_folds[i];if(iterations)iterations[i]=delay_iterations[i];}
}
#endif
#ifdef MERCURYGX2_POLL_LOOPS
int mgx_seta_poll_loops(int enabled) {if(opened)return 0;poll_loops=!!enabled;return 1;}
int mgx_seta_poll_loops_enabled(void) {return poll_loops;}
void mgx_seta_poll_stats(uint64_t folds[2]) {folds[0]=poll_folds[0];folds[1]=poll_folds[1];}
#ifdef MERCURYGX2_POLL_MEMO
void mgx_seta_poll_memo_stats(uint64_t hits[2]) {hits[0]=poll_memo_hits[0];hits[1]=poll_memo_hits[1];}
#endif
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
int mgx_seta_idle_loops(int enabled) {if(opened)return 0;idle_loops=!!enabled;return 1;}
int mgx_seta_idle_loops_enabled(void) {return idle_loops;}
void mgx_seta_idle_stats(uint64_t folds[2],uint64_t cached[2],uint64_t checks[2]) {
 for(int k=0;k<2;++k) {folds[k]=idle_folds[k];cached[k]=idle_cached[k];checks[k]=idle_checks[k];}
}
#endif
int mgx_seta_selected(void) {return selected;}
void mgx_seta_stats(MgxSetaStats *out) {
 SetaStats s=seta_stats();stats.compiled=s.compiled;stats.published_bytes=s.published_bytes;
 stats.invalidations=s.invalidations;stats.faults=s.faults;
 stats.fault_pc=s.fault_pc;stats.fault_address=s.fault_address;if(out)*out=stats;
}
