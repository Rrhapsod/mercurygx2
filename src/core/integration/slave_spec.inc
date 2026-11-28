// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 (GPL-2.0-only): speculative slave SH-2 on its own core.
 * Included by seta_core.c under MERCURYGX2_SLAVE_CORE.
 *
 * Sequential model (yabause.c): master slice, master FRT/WDT/DMA, slave slice,
 * slave FRT/WDT/DMA, devices. Here the slave's slice starts on a worker core
 * when the master's does and is kept only if it equals what it would have been
 * after the master's:
 * - generated code of its own (compiler.c seta_spec_compile: same blocks, every
 *   memory access through seta_spec_read/write below, block ends through the
 *   *_spec dispatchers of jit_code.S over seta_spec_table);
 * - reads: work RAM (areas 0/1/5) is read live and its 32-byte unit recorded;
 *   BIOS read directly; the slave's division unit (long accesses) on the real
 *   registers, saved for undo; anything else abandons the slice;
 * - writes: work RAM only, into a write log plus a copy of the unit (later
 *   reads of the slice see them); a unit holding compiled code abandons it;
 * - folds of exec() (delay/idle/poll loops) read through the same functions;
 * - abandon = longjmp out of generated code (seta_spec_miss for a missing
 *   block, a cancel, or a refused access).
 * After the master's slice the owner keeps the result when no unit read by the
 * slave was written in the master's phase (seta_wgen: generation per unit, set
 * by every master/DMA write path), no speculative block was invalidated, the
 * arena was not reset and nothing outside the slice touched the slave
 * (mgx_ssh2_events), and the logged writes still hit no code; then it replays
 * the writes in order. Otherwise it restores the slave's saved state and runs
 * the slice in order (exec), compiling the missing speculative block if that
 * was the reason. Either way the slave's FRT/WDT/DMA follow (SH2ExecTail).
 *
 * The arena is written only by the owner (codegen core) and, on the console,
 * switching it to RW makes it non-executable everywhere: before any write the
 * owner cancels a posted slice or stops a running one and waits (publish). */
#include <stdlib.h>

enum {SPEC_OK,SPEC_MISS,SPEC_DEVICE,SPEC_CODE,SPEC_FULL,SPEC_IRQ,SPEC_CANCEL,
      SPEC_CONFLICT,SPEC_CHANGED,SPEC_EVENT,SPEC_REASONS};
enum {ST_IDLE,ST_POSTED,ST_RUNNING,ST_DONE,ST_CANCELLED};
#define SPEC_UNITS (4u*1024*1024/32)
#define SPEC_READS 2048
#define SPEC_SLOTS 256
#define SPEC_LOG 1024
#define LOAD_ACQ(p) __atomic_load_n((p),__ATOMIC_ACQUIRE)
#define STORE_REL(p,v) __atomic_store_n((p),(v),__ATOMIC_RELEASE)
#define FULL_FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)
static int spec_cas(volatile u32 *p,u32 from,u32 to) {
 return __atomic_compare_exchange_n(p,&from,to,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
extern u8 seta_wgen[];
extern u8 seta_wgen_cur;
extern volatile u32 seta_spec_invalidations,seta_spec_flushes;
extern unsigned seta_physical(u32 a);
extern int seta_unit_code(u32 a);
extern u32 seta_spec_compile_block(u32 pc);
extern void sh2_DrcExec_spec(SH2 *s,u32 cycles);
volatile u32 seta_spec_cancel; /* jit_code.S JIT_SPEC_CANCEL */
static volatile u32 spec_state=ST_IDLE,spec_sleeping,spec_stop;
static int spec_mode=1;  /* 0 off, 1 worker thread, 2 inline before the master (tests) */
static int spec_thread_live;
/* Worker side during a slice; read by the owner after ST_DONE. */
static u16 rs_mark[SPEC_UNITS],sh_mark[SPEC_UNITS],sh_slot[SPEC_UNITS];
static u16 spec_epoch;
static u32 rs_list[SPEC_READS];static unsigned rs_n;
static u8 slot_data[SPEC_SLOTS][32] __attribute__((aligned(32)));static unsigned slot_n;
static struct {u32 a,v;u32 n;} wlog[SPEC_LOG];static unsigned wlog_n;
/* jit_code.S (not the C library's: see there). */
extern int seta_spec_setjmp(u32 *buf) __attribute__((returns_twice));
extern void seta_spec_longjmp(u32 *buf) __attribute__((noreturn));
static u32 spec_jmp[60] __attribute__((aligned(8)));
static int spec_reason,spec_ran_code;static u32 spec_miss_pc;
static SH2_struct *volatile spec_live_ctx;
static readbytefunc sv_rb;static readwordfunc sv_rw;static readlongfunc sv_rl;
static writebytefunc sv_wb;static writewordfunc sv_ww;static writelongfunc sv_wl;
/* Owner side. */
static SH2_struct *spec_c;static u32 spec_budget;
static u8 spec_cur;static u32 base_inv,base_flush,base_events;
static struct {sh2regs_struct regs;u32 cycles;u8 sleeping,idle;u32 div[7];
#ifdef MERCURYGX2_SETA_STORE_RUNS
 u32 smc_exit; /* native_cpu[1]: persists between slices, the slice may clear it */
#endif
} snap;
static struct {u64 slices,cycles,sleeps,interrupts;} snap_stats;
#ifdef MERCURYGX2_DELAY_LOOPS
static u64 snap_delay[2];
#endif
#ifdef MERCURYGX2_POLL_LOOPS
static u64 snap_poll;
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
static u64 snap_idle[3];
static int idle_saved;
static MgxIdleCache sv_idle_cache;static typeof(idle_miss[1]) sv_idle_miss;
static u32 sv_idle_recent[4];static unsigned sv_idle_at;
#endif
static u32 sync_lo=~0u,sync_hi; /* arena bytes published since the worker last ran */
static int slave_ran_code,master_ran_code; /* last slices (exec) */
static unsigned spec_backoff,spec_backoff_next=1;
static struct {u64 posted,committed,cancelled,waits,reasons[SPEC_REASONS],compiled;} spec_stats;

/* runtime.c physical() and its 32-byte code map, inline (every access). */
static inline u32 spec_phys(u32 a) {
 const unsigned sector=((a>>23)&12)|((a>>20)&2);
 return (a&0xfffff)|((((0x8ff5u<<sector)<<5)&0x180000)<<1);
}
#ifdef MERCURYGX2_SETA_FASTPATH
extern u16 seta_executable[];
#define SPEC_CODE_AT(a) (seta_executable[spec_phys(a)>>5]!=0)
#else
#define SPEC_CODE_AT(a) seta_unit_code(a)
#endif
static void spec_abort(int reason) {
 if(!spec_live_ctx)__builtin_trap(); /* never outside a speculative slice */
 spec_reason=reason;seta_spec_longjmp(spec_jmp);
}
void seta_spec_miss(u32 pc) {spec_miss_pc=pc;spec_abort(seta_spec_cancel?SPEC_CANCEL:SPEC_MISS);}
/* Work RAM host base for a, or NULL (BIOS -> *bios). */
static u8 *spec_ram(u32 a,int *bios) {
 const u32 area=a>>29,p=a&0x0FFFFFFF;*bios=0;
 if(area!=0 && area!=1 && area!=5)return NULL;
 if((p>>25)==3)return HighWram;
 if((p>>20)==2)return LowWram;
 if((p>>20)==0)*bios=1;
 return NULL;
}
static void spec_note(u32 unit) {
 if(rs_mark[unit]==spec_epoch)return;
 if(rs_n==SPEC_READS)spec_abort(SPEC_FULL);
 rs_mark[unit]=spec_epoch;rs_list[rs_n++]=unit;
}
static u32 spec_load(u32 a,unsigned n) {
 int bios;u8 *base=spec_ram(a,&bios);
 if(base && !(a&(n-1))) {
  const u32 unit=spec_phys(a)>>5;u32 off=a&0xFFFFF;
  spec_note(unit);
  if(sh_mark[unit]==spec_epoch) {base=slot_data[sh_slot[unit]];off&=31;}
  return n==1?T2ReadByte(base,off):n==2?T2ReadWord(base,off):T2ReadLong(base,off);
 }
 if(bios && !(a&(n-1))) {const u32 off=a&0x7FFFF;return n==1?T2ReadByte(BiosRom,off):n==2?T2ReadWord(BiosRom,off):T2ReadLong(BiosRom,off);}
 if(n==4 && a>=0xFFFFFF00 && a<0xFFFFFF40)return OnchipReadLong(spec_live_ctx,a&0x1FF); /* own division unit */
 spec_abort(SPEC_DEVICE);return 0;
}
static void spec_store(u32 a,unsigned n,u32 v) {
 int bios;u8 *base=spec_ram(a,&bios);
 if(base && !(a&(n-1))) {
  if(SPEC_CODE_AT(a))spec_abort(SPEC_CODE);
  const u32 unit=spec_phys(a)>>5,off=a&0xFFFFF;
  if(sh_mark[unit]!=spec_epoch) {
   if(slot_n==SPEC_SLOTS)spec_abort(SPEC_FULL);
   sh_mark[unit]=spec_epoch;sh_slot[unit]=(u16)slot_n;memcpy(slot_data[slot_n],base+(off&~31u),32);++slot_n;
  }
  if(wlog_n==SPEC_LOG)spec_abort(SPEC_FULL);
  u8 *s=slot_data[sh_slot[unit]];
  if(n==1)T2WriteByte(s,off&31,(u8)v);else if(n==2)T2WriteWord(s,off&31,(u16)v);else T2WriteLong(s,off&31,v);
  wlog[wlog_n].a=a;wlog[wlog_n].v=v;wlog[wlog_n].n=n;++wlog_n;
  return;
 }
 if(n==4 && a>=0xFFFFFF00 && a<0xFFFFFF40) {
  const u32 r=a&0x1FF;SH2_struct *c=spec_live_ctx;
  /* A division may raise the slave's interrupt (overflow/zero with DVCR.OVFIE). */
  if((r==0x104 || r==0x124 || r==0x114 || r==0x134) && (c->onchip.DVCR&2))spec_abort(SPEC_IRQ);
  OnchipWriteLong(c,r,v);return;
 }
 spec_abort(SPEC_DEVICE);
}
u32 seta_spec_read8(u32 a) {return spec_load(a,1);}
u32 seta_spec_read16(u32 a) {return spec_load(a,2);}
u32 seta_spec_read32(u32 a) {return spec_load(a,4);}
void seta_spec_write8(u32 a,u32 v) {spec_store(a,1,v&0xFF);}
void seta_spec_write16(u32 a,u32 v) {spec_store(a,2,v&0xFFFF);}
void seta_spec_write32(u32 a,u32 v) {spec_store(a,4,v);}
static u8 FASTCALL spec_rb(SH2_struct *c,u32 a) {(void)c;return (u8)spec_load(a,1);}
static u16 FASTCALL spec_rw(SH2_struct *c,u32 a) {(void)c;return (u16)spec_load(a,2);}
static u32 FASTCALL spec_rl(SH2_struct *c,u32 a) {(void)c;return spec_load(a,4);}
static void FASTCALL spec_wb(SH2_struct *c,u32 a,u8 v) {(void)c;spec_store(a,1,v);}
static void FASTCALL spec_ww(SH2_struct *c,u32 a,u16 v) {(void)c;spec_store(a,2,v);}
static void FASTCALL spec_wl(SH2_struct *c,u32 a,u32 v) {(void)c;spec_store(a,4,v);}
/* Code read by a fold (delay/idle/poll) of the speculative slice. */
static int spec_fetch(u32 a,u16 *op) {
 if(!fetch_bus(0,a,op))return 0;
 int bios;if(spec_ram(a,&bios))spec_note(spec_phys(a)>>5);
 return 1;
}
#ifdef MERCURYGX2_SETA_LDC_IRQ
/* jit_ldc_endblock_test_spec: an interrupt the new mask admits would be taken
 * here; the queue belongs to the owner's side, so the slice is redone. */
void seta_ldc_irq_spec(SH2 *s) {
 SH2_struct *c=spec_live_ctx;
 if(c->NumberOfInterrupts && c->interrupts[c->NumberOfInterrupts-1].level>SH2_SR_I(s->sr))spec_abort(SPEC_IRQ);
}
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
static void spec_save_idle(void) {
 if(idle_saved)return;
 sv_idle_cache=idle_cache[1];memcpy(sv_idle_miss,idle_miss[1],sizeof(sv_idle_miss));
 memcpy(sv_idle_recent,idle_recent[1],sizeof(sv_idle_recent));sv_idle_at=idle_at[1];idle_saved=1;
}
#endif
/* exec() for the speculative slice (keep in step with it): no owner/route,
 * no interrupt entry (the owner posts only without an admissible one), the
 * generated code through sh2_DrcExec_spec. Returns 1 if generated code ran. */
static int spec_exec(SH2_struct *c,u32 budget) {
 SH2 *s=&native_cpu[1];
 if(c->cycles>=budget)return 0;
 if(c->isSleeping) {c->cycles=budget;++stats.sleeps[1];return 0;}
#ifdef MERCURYGX2_DELAY_LOOPS
 if(delay_loops) {
  u16 dt=0,bf=0;
  if(spec_fetch(c->regs.PC,&dt) && (dt&0xf0ff)==0x4010 && spec_fetch(c->regs.PC+2,&bf)) {
   const u32 n=mgx_delay_loop_fold(dt,bf,c->regs.R,&c->cycles,budget);
   if(n) {
    c->regs.SR.part.T=0;++delay_folds[1];delay_iterations[1]+=n;
    if(c->cycles>=budget)return 0;
   }
#ifdef MERCURYGX2_DELAY_SLICE
   if(bf==0x8bfd) {
    u32 *rn=&c->regs.R[(dt>>8)&15];
    while(c->cycles<budget) {
     if(--*rn) {c->regs.SR.part.T=0;c->cycles+=4;++delay_iterations[1];}
     else {c->regs.SR.part.T=1;c->cycles+=2;c->regs.PC+=4;break;}
    }
    if(c->cycles>=budget)return 0;
   }
#endif
  }
 }
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
 if(idle_loops && idle_fold(c,budget,1)) {++stats.slices[1];return 0;}
#endif
#ifdef MERCURYGX2_POLL_LOOPS
 if(poll_loops && poll_fold(c,budget,1)) {++stats.slices[1];return 0;}
#endif
 memcpy(s->r,c->regs.R,sizeof(s->r));s->sr=c->regs.SR.all;s->pc=c->regs.PC;
 s->pr=c->regs.PR;s->gbr=c->regs.GBR;s->vbr=c->regs.VBR;s->mach=c->regs.MACH;s->macl=c->regs.MACL;
 s->cycles=c->cycles;s->iqr_count=0;s->flags=SH2_FLAG_SLAVE;
 const u32 before=c->cycles;
 sh2_DrcExec_spec(s,budget);
 memcpy(c->regs.R,s->r,sizeof(s->r));c->regs.SR.all=s->sr;c->regs.PC=s->pc;
 c->regs.PR=s->pr;c->regs.GBR=s->gbr;c->regs.VBR=s->vbr;c->regs.MACH=s->mach;c->regs.MACL=s->macl;
 c->cycles=budget+s->cycles;c->isSleeping=(s->flags&SH2_FLAG_SLEEPING)!=0;
 ++stats.slices[1];stats.cycles[1]+=c->cycles-before;
 return 1;
}
/* One speculative slice on the calling thread (worker, or owner in mode 2). */
static void spec_run(void) {
 SH2_struct *const c=spec_c;
 if(sync_hi>sync_lo) {mgx_jit_arena_exec_sync(sync_lo,sync_hi-sync_lo);sync_lo=~0u;sync_hi=0;}
 if(!++spec_epoch) {memset(rs_mark,0,sizeof(rs_mark));memset(sh_mark,0,sizeof(sh_mark));spec_epoch=1;}
 rs_n=0;slot_n=0;wlog_n=0;spec_ran_code=0; /* idle_saved: cleared by the owner when posting */
 sv_rb=c->MappedMemoryReadByte;sv_rw=c->MappedMemoryReadWord;sv_rl=c->MappedMemoryReadLong;
 sv_wb=c->MappedMemoryWriteByte;sv_ww=c->MappedMemoryWriteWord;sv_wl=c->MappedMemoryWriteLong;
 c->MappedMemoryReadByte=spec_rb;c->MappedMemoryReadWord=spec_rw;c->MappedMemoryReadLong=spec_rl;
 c->MappedMemoryWriteByte=spec_wb;c->MappedMemoryWriteWord=spec_ww;c->MappedMemoryWriteLong=spec_wl;
 spec_live_ctx=c;
 if(!seta_spec_setjmp(spec_jmp)) {spec_ran_code=spec_exec(c,spec_budget);spec_reason=SPEC_OK;}
 spec_live_ctx=NULL;
 c->MappedMemoryReadByte=sv_rb;c->MappedMemoryReadWord=sv_rw;c->MappedMemoryReadLong=sv_rl;
 c->MappedMemoryWriteByte=sv_wb;c->MappedMemoryWriteWord=sv_ww;c->MappedMemoryWriteLong=sv_wl;
}

/* ---- worker thread (pattern of sound_worker.c; primitives in slave_thread.c) ---- */
#include "core/integration/slave_thread.h"
/* Polls between yields before sleeping: a slice is posted every emulated
 * deciline while the slave works, so the worker sleeps only in menus, pauses,
 * HOME or while the slave is idle. */
#define SPEC_SPIN_ROUNDS 20000
static int spec_wait_post(void) {
 unsigned spins=0,rounds=0;
 for(;;) {
  if(LOAD_ACQ(&spec_state)==ST_POSTED)return 1;
  if(LOAD_ACQ(&spec_stop))return 0;
  if(++spins<64)continue;
  spins=0;
  if(++rounds<SPEC_SPIN_ROUNDS) {mgx_slave_thread_relax();continue;}
  STORE_REL(&spec_sleeping,1);FULL_FENCE();
  if(LOAD_ACQ(&spec_state)!=ST_POSTED && !LOAD_ACQ(&spec_stop))mgx_slave_thread_sleep();
  STORE_REL(&spec_sleeping,0);rounds=0;
 }
}
static void spec_loop(void) {
 while(spec_wait_post()) {
  if(!spec_cas(&spec_state,ST_POSTED,ST_RUNNING))continue; /* cancelled before it started */
  spec_run();
  STORE_REL(&spec_state,ST_DONE);
 }
}
static int spec_start(unsigned core) {
 if(spec_thread_live)return 1;
 spec_state=ST_IDLE;spec_stop=0;spec_sleeping=0;
 if(!mgx_slave_thread_start(core,spec_loop))return 0;
 spec_thread_live=1;return 1;
}
static void spec_halt(void) {
 if(!spec_thread_live)return;
 STORE_REL(&spec_stop,1);FULL_FENCE();mgx_slave_thread_signal();
 mgx_slave_thread_join();
 spec_thread_live=0;spec_state=ST_IDLE;
}

/* ---- owner side ---- */
/* Before the owner writes the arena (publish): no slice may be running. */
static void spec_quiesce(void) {
 u32 st=LOAD_ACQ(&spec_state);
 if(st==ST_POSTED && spec_cas(&spec_state,ST_POSTED,ST_CANCELLED))return;
 st=LOAD_ACQ(&spec_state);
 if(st==ST_RUNNING) {
  STORE_REL(&seta_spec_cancel,1);
  while(LOAD_ACQ(&spec_state)==ST_RUNNING) {}
 }
}
static void spec_published(u32 off,u32 n) {
 if(off<sync_lo)sync_lo=off;
 if(off+n>sync_hi)sync_hi=off+n;
}
static void spec_restore(SH2_struct *c) {
 c->regs=snap.regs;c->cycles=snap.cycles;c->isSleeping=snap.sleeping;c->isIdle=snap.idle;
 c->onchip.DVSR=snap.div[0];c->onchip.DVCR=snap.div[1];c->onchip.VCRDIV=snap.div[2];c->onchip.DVDNTH=snap.div[3];
 c->onchip.DVDNTL=snap.div[4];c->onchip.DVDNTUH=snap.div[5];c->onchip.DVDNTUL=snap.div[6];
 stats.slices[1]=snap_stats.slices;stats.cycles[1]=snap_stats.cycles;stats.sleeps[1]=snap_stats.sleeps;
#ifdef MERCURYGX2_SETA_STORE_RUNS
 native_cpu[1].smc_exit=snap.smc_exit;
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
 delay_folds[1]=snap_delay[0];delay_iterations[1]=snap_delay[1];
#endif
#ifdef MERCURYGX2_POLL_LOOPS
 poll_folds[1]=snap_poll;
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
 idle_folds[1]=snap_idle[0];idle_cached[1]=snap_idle[1];idle_checks[1]=snap_idle[2];
 if(idle_saved) {
  idle_cache[1]=sv_idle_cache;memcpy(idle_miss[1],sv_idle_miss,sizeof(sv_idle_miss));
  memcpy(idle_recent[1],sv_idle_recent,sizeof(sv_idle_recent));idle_at[1]=sv_idle_at;
 }
#endif
}
static int spec_begin(SH2_struct *c,u32 budget) {
 if(!spec_mode || !opened || stats.error || (spec_mode==1 && !spec_thread_live))return 0; /* a Seta fault sets stats.error */
 if(spec_backoff) {--spec_backoff;return 0;}
 if(!slave_ran_code || !master_ran_code)return 0;
 if(c->cycles>=budget || c->isSleeping)return 0;
 if(c->NumberOfInterrupts && c->interrupts[c->NumberOfInterrupts-1].level>c->regs.SR.part.I)return 0;
 snap.regs=c->regs;snap.cycles=c->cycles;snap.sleeping=c->isSleeping;snap.idle=c->isIdle;
 snap.div[0]=c->onchip.DVSR;snap.div[1]=c->onchip.DVCR;snap.div[2]=c->onchip.VCRDIV;snap.div[3]=c->onchip.DVDNTH;
 snap.div[4]=c->onchip.DVDNTL;snap.div[5]=c->onchip.DVDNTUH;snap.div[6]=c->onchip.DVDNTUL;
 snap_stats.slices=stats.slices[1];snap_stats.cycles=stats.cycles[1];snap_stats.sleeps=stats.sleeps[1];
#ifdef MERCURYGX2_SETA_STORE_RUNS
 snap.smc_exit=native_cpu[1].smc_exit;
#endif
#ifdef MERCURYGX2_DELAY_LOOPS
 snap_delay[0]=delay_folds[1];snap_delay[1]=delay_iterations[1];
#endif
#ifdef MERCURYGX2_POLL_LOOPS
 snap_poll=poll_folds[1];
#endif
#ifdef MERCURYGX2_IDLE_LOOPS
 snap_idle[0]=idle_folds[1];snap_idle[1]=idle_cached[1];snap_idle[2]=idle_checks[1];
 idle_saved=0; /* set by the slice if it touches the idle-loop state (a cancelled slice never does) */
#endif
 spec_c=c;spec_budget=budget;
 spec_cur=(u8)(seta_wgen_cur+1);if(!spec_cur)spec_cur=1;seta_wgen_cur=spec_cur;
 base_inv=seta_spec_invalidations;base_flush=seta_spec_flushes;base_events=mgx_ssh2_events;
 seta_spec_cancel=0;++spec_stats.posted;
 if(spec_mode>=2) {
  /* Tests: 2 runs the slice here, before the master's; 3 also cancels one in
   * three before it starts (pseudo-random, reproducible): the rollback paths
   * without thread timing. */
  static u32 lcg=1;lcg=lcg*1103515245u+12345u;
  if(spec_mode==3 && ((lcg>>16)%3)==0) {spec_state=ST_CANCELLED;return 1;}
  spec_state=ST_RUNNING;spec_run();spec_state=ST_DONE;return 1;
 }
 STORE_REL(&spec_state,ST_POSTED);FULL_FENCE();
 if(LOAD_ACQ(&spec_sleeping))mgx_slave_thread_signal();
 return 1;
}
static void spec_end(SH2_struct *c,u32 budget) {
 int reason;
 if(LOAD_ACQ(&spec_state)==ST_POSTED && spec_cas(&spec_state,ST_POSTED,ST_CANCELLED)) reason=-1;
 else {
  if(LOAD_ACQ(&spec_state)==ST_RUNNING) {++spec_stats.waits;while(LOAD_ACQ(&spec_state)==ST_RUNNING) {}}
  reason=LOAD_ACQ(&spec_state)==ST_DONE?spec_reason:-1;
 }
 STORE_REL(&spec_state,ST_IDLE);
 if(reason==SPEC_OK) {
  if(seta_spec_invalidations!=base_inv || seta_spec_flushes!=base_flush)reason=SPEC_CHANGED;
  else if(mgx_ssh2_events!=base_events)reason=SPEC_EVENT;
  else {
   for(unsigned k=0;k<rs_n;++k)if(seta_wgen[rs_list[k]]==spec_cur) {reason=SPEC_CONFLICT;break;}
   for(unsigned k=0;reason==SPEC_OK && k<wlog_n;++k)if(seta_unit_code(wlog[k].a))reason=SPEC_CODE;
  }
 }
 if(reason==SPEC_OK) {
  /* The slave's stores, in order, after the master's (no code in their units). */
  for(unsigned k=0;k<wlog_n;++k) {
   int bios;u8 *base=spec_ram(wlog[k].a,&bios);const u32 off=wlog[k].a&0xFFFFF;
   if(wlog[k].n==1)T2WriteByte(base,off,(u8)wlog[k].v);else if(wlog[k].n==2)T2WriteWord(base,off,(u16)wlog[k].v);else T2WriteLong(base,off,wlog[k].v);
  }
  ++spec_stats.committed;slave_ran_code=spec_ran_code;
  spec_backoff_next=1;
 } else {
  if(reason<0)++spec_stats.cancelled;else ++spec_stats.reasons[reason];
  spec_restore(c);
  exec(c,budget);
  if(reason==SPEC_MISS && !stats.error && !seta_stats().faults) {seta_spec_compile_block(spec_miss_pc);++spec_stats.compiled;}
  else if(reason==SPEC_DEVICE || reason==SPEC_CODE || reason==SPEC_FULL || reason==SPEC_IRQ) {
   /* What failed will likely fail again for a while. */
   spec_backoff=spec_backoff_next;if(spec_backoff_next<1024)spec_backoff_next*=2;
  }
 }
 SH2ExecTail(c,budget);
}
static int spec_begin_hook(SH2_struct *c,u32 budget) {return spec_begin(c,budget);}
static void spec_end_hook(SH2_struct *c,u32 budget) {spec_end(c,budget);}
static void spec_open(unsigned core) {
 spec_backoff=0;spec_backoff_next=1;slave_ran_code=master_ran_code=0;sync_lo=~0u;sync_hi=0;
 memset(&spec_stats,0,sizeof(spec_stats));
 if(!xcore_ok || !spec_mode)return;
 if(spec_mode==1 && !spec_start(core))return;
 mgx_slave_begin_hook=spec_begin_hook;mgx_slave_end_hook=spec_end_hook;
}
static void spec_close(void) {
 mgx_slave_begin_hook=NULL;mgx_slave_end_hook=NULL;
 spec_halt();
}
/* 0 off, 1 worker thread; tests: 2 inline before the master, 3 the same with cancellations. */
int mgx_seta_slave_core(int mode) {if(opened || mode<0 || mode>3)return 0;spec_mode=mode;return 1;}
int mgx_seta_slave_core_enabled(void) {return spec_mode!=0;}
int mgx_seta_slave_core_active(void) {return mgx_slave_begin_hook!=NULL;}
void mgx_seta_slave_stats(uint64_t out[16]) {
 out[0]=spec_stats.posted;out[1]=spec_stats.committed;out[2]=spec_stats.cancelled;out[3]=spec_stats.waits;
 out[4]=spec_stats.compiled;
 for(unsigned k=1;k<SPEC_REASONS;++k)out[4+k]=spec_stats.reasons[k];
 for(unsigned k=4+SPEC_REASONS;k<16;++k)out[k]=0;
}
