// SPDX-License-Identifier: GPL-2.0-only
#include "runtime.h"
#include "compiler.h"
#include "arena_size.h"
#ifdef MERCURYGX2_SETA_FASTPATH
#include "fastpath.h"
#endif
#include <string.h>
#include <stddef.h>
#ifdef MERCURYGX2_SETA_CODE_MAP
/* MercuryGX2 (GPL-2.0-only): compiled-source map in 32-byte units instead of
 * 256-byte pages, so data next to code (literal pools, work variables) keeps
 * the fast write path, plus a bitmap of block starts for seta_invalidate.
 * Same blocks invalidated as with the page map: a block that intersects a
 * written range counts in every unit it covers. */
#ifdef MERCURYGX2_SETA_CODE_FINE
/* 0.3.1 (candidate 83): 8-byte units. Marvel Super Heroes vs. Street Fighter
 * keeps hot work variables next to its code: ~4,000 stores per fight frame
 * hit a 32-byte unit with compiled code (never the code bytes themselves)
 * and went through C and seta_invalidate. jit_code.S uses the same shift. */
#ifdef MERCURYGX2_SLAVE_CORE
#error SETA_CODE_FINE: slave_spec.inc indexes seta_executable in 32-byte units
#endif
#define SETA_UNIT_SHIFT 3
#else
#define SETA_UNIT_SHIFT 5
#endif
#else
#define SETA_UNIT_SHIFT 8
#endif
#define SETA_UNIT (1u<<SETA_UNIT_SHIFT)
/* All allocations are static for this bounded experiment. No per-block malloc. */
static u32 code[SETA_ARENA_WORDS] ATTRIBUTE_ALIGN(32);
#ifdef MERCURYGX2_SETA_FASTPATH
/* jit_code.S reads these four objects directly (block lookup, RAM access,
 * code-page test). Same contents and meaning as the private ones below. */
u32 seta_table[2*1024*1024] ATTRIBUTE_ALIGN(32);
u16 seta_executable[4*1024*1024/SETA_UNIT];
u32 seta_tags[2*1024*1024];
#define table seta_table
#define executable seta_executable
#define tags seta_tags
#else
static u32 table[2*1024*1024] ATTRIBUTE_ALIGN(32);
static u16 executable[4*1024*1024/SETA_UNIT];
static u32 tags[2*1024*1024];
#endif
static u16 instructions[130];
static u16 lengths[2*1024*1024];
#ifdef MERCURYGX2_SETA_CODE_MAP
static u32 start_bits[2*1024*1024/32]; /* bit i: lengths[i]!=0 */
#endif
#ifdef MERCURYGX2_SLAVE_CORE
#ifndef MERCURYGX2_SETA_CODE_MAP
#error SLAVE_CORE needs SETA_CODE_MAP (32-byte units and start bitmaps)
#endif
/* MercuryGX2: blocks compiled for the speculative slave (seta_core.c
 * slave_spec.inc): own table/tags (the dispatchers in jit_code.S *_spec),
 * own source registry, sources counted in executable[] so that writes reach
 * seta_invalidate. seta_wgen: generation of the last write per 32-byte unit
 * of physical() space (the master's writes during a speculative slice). */
u32 seta_spec_table[2*1024*1024] ATTRIBUTE_ALIGN(32);
u32 seta_spec_tags[2*1024*1024];
static u16 spec_lengths[2*1024*1024];
static u32 spec_start_bits[2*1024*1024/32];
u8 seta_wgen[4*1024*1024/32];
u8 seta_wgen_cur=1;
volatile u32 seta_spec_invalidations,seta_spec_flushes;
extern void seta_spec_miss(u32 pc);
static void spec_remove(unsigned i);
#endif
static u32 rx_base;
static int (*publisher)(u32,const void *,u32);
static SetaBus bus;
#ifdef MERCURYGX2_FAST_RAM
#include "fast_ram.h"
#ifdef MERCURYGX2_SETA_FASTPATH
SetaRam seta_ram_view; /* offsets 0/4/8: high, low, bios */
#define ram seta_ram_view
#else
static SetaRam ram;
#endif
#ifdef MERCURYGX2_SETA_LINKS
u32 seta_read_base[4096];
SetaDeviceRoute seta_route;
static u64 branch_direct,branch_veneer;
void seta_links_stats(u64 out[3]) {out[0]=branch_direct;out[1]=branch_veneer;out[2]=seta_route.direct_reads;}
/* Exactly the pages for which seta_ram_pointer(..,0) yields a work RAM view
 * (both areas, every alias and mirror); the BIOS stays with the assembly. */
static void read_pages(void) {
 for(u32 i=0;i<4096;++i) {
  const u32 a=i<<20,p=a&0x0fffffff;
  u8 *host=(p>=0x06000000 && p<0x08000000) || (p>=0x00200000 && p<0x00300000)?seta_ram_pointer(&ram,a,0):NULL;
  seta_read_base[i]=host?(u32)(uintptr_t)host-a:0;
 }
}
void seta_bind_ram(u8 *high,u8 *low,u8 *bios) {ram=(SetaRam){high,low,bios};read_pages();}
#else
void seta_bind_ram(u8 *high,u8 *low,u8 *bios) {ram=(SetaRam){high,low,bios};}
#endif
#endif
static SetaStats stats;
#ifdef MERCURYGX2_SETA_FASTPATH
static u64 slow_lookups,slow_reads,slow_writes;
#endif
#ifdef MERCURYGX2_SETA_DEVICE_READ
static u8 (*device_read8)(u32);static u16 (*device_read16)(u32);static u32 (*device_read32)(u32);
#endif
static uintptr_t veneers[32];
static unsigned veneer_count;
SH2 *sh_ctx;
extern void jit_exit(void);
extern u32 drc_code_pos;
static unsigned physical(u32 a) {
 unsigned sector=((a>>23)&12)|((a>>20)&2);
 return (a&0xfffff)|((((0x8ff5u<<sector)<<5)&0x180000)<<1);
}
u32 *seta_code_buffer(void) { return code; }
u32 *seta_block_table(void) { return table; }
u32 seta_rx(const void *p) { return rx_base+(u32)((const u8 *)p-(const u8 *)code); }
static void fail(void) { ++stats.faults;if(sh_ctx) {stats.fault_pc=sh_ctx->pc;sh_ctx->cycles=0;} }
int seta_publish(const void *start,unsigned bytes) {
 if(stats.faults)return 0;
 u32 off=(const u8 *)start-(const u8 *)code;
 u32 low=off&~31u,high=(off+bytes+31)&~31u;
 if(off>=sizeof(code)-512 || bytes>sizeof(code)-512-off || !publisher(low,(u8 *)code+low,high-low)) {fail();return 0;}
 #ifdef MERCURYGX2_SLAVE_CORE
 {extern int seta_spec_compile;if(seta_spec_compile)return 1;} /* not in the master's statistics */
 #endif
 ++stats.compiled;stats.published_bytes+=high-low;return 1;
}
u32 seta_branch(uintptr_t dest,const u32 *word,unsigned link) {
#ifdef MERCURYGX2_SETA_LINKS
 /* Within +-32MiB (the console's codegen area and the RPX text are) the same
  * target is reached by a direct b/bl, without the veneer's mtctr/bctr. */
 {
  const s32 distance=(s32)((u32)dest-seta_rx(word));
  if(distance>=-0x02000000 && distance<0x02000000) {++branch_direct;return 0x48000000|((u32)distance&0x03fffffc)|(link&1);}
  ++branch_veneer;
 }
#endif
 unsigned i;for(i=0;i<veneer_count;++i)if(veneers[i]==dest)break;
 if(i==veneer_count) {
  if(i==32) {fail();return 0;}
  u32 off=sizeof(code)-512+i*16;
  u32 *v=(u32 *)((u8 *)code+off);u32 d=(u32)dest;
  v[0]=0x3d800000|(d>>16);v[1]=0x618c0000|(d&65535);
  v[2]=0x7d8903a6;v[3]=0x4e800420; // lis/ori r12; mtctr; bctr (preserves LR)
  if(!publisher(off&~31u,(u8 *)code+(off&~31u),32))fail();
  veneers[veneer_count++]=dest;
 }
 u32 target=rx_base+sizeof(code)-512+i*16,from=seta_rx(word);
 return 0x48000000|((target-from)&0x03fffffc)|(link&1);
}
#ifdef MERCURYGX2_SETA_FASTPATH
static void fastpath_reset(void) {
 slow_lookups=slow_reads=slow_writes=0;
#ifdef MERCURYGX2_SETA_LINKS
 branch_direct=branch_veneer=0;seta_route.direct_reads=0;
#endif
}
#endif
int seta_open(void *rx,int (*publish)(u32,const void *,u32),SetaBus b) {
 if(rx_base || !rx || ((uintptr_t)rx&31) || !publish || !b.read || !b.write || !b.fetch)return 0;
 rx_base=(u32)(uintptr_t)rx;publisher=publish;bus=b;memset(&stats,0,sizeof(stats));
 memset(executable,0,sizeof(executable));veneer_count=0;sh_ctx=0;sh2_DrcInit();
#ifdef MERCURYGX2_SETA_FASTPATH
 fastpath_reset();
#endif
 return 1;
}
void seta_close(void) {
#ifdef MERCURYGX2_SETA_DEVICE_READ
 device_read8=0;device_read16=0;device_read32=0;
#endif
#ifdef MERCURYGX2_FAST_RAM
 seta_bind_ram(NULL,NULL,NULL);
#endif
 rx_base=0;publisher=0;sh_ctx=0;
}
void seta_flush(void) {HashClearAll();memset(executable,0,sizeof(executable));}
void seta_clear_sources(void) {
 memset(executable,0,sizeof(executable));memset(lengths,0,sizeof(lengths));
#ifdef MERCURYGX2_SETA_CODE_MAP
 memset(start_bits,0,sizeof(start_bits));
#endif
#ifdef MERCURYGX2_SLAVE_CORE
 /* The arena is reused: speculative blocks go with the normal ones. */
 for(unsigned i=0;i<2*1024*1024;++i)seta_spec_table[i]=(u32)(uintptr_t)seta_spec_miss;
 memset(spec_lengths,0,sizeof(spec_lengths));memset(spec_start_bits,0,sizeof(spec_start_bits));
 ++seta_spec_flushes;
#endif
}
#ifdef MERCURYGX2_SETA_FASTPATH
/* What still reaches the C routines: lookups whose tag did not match, and
 * accesses outside bound work RAM or into a compiled source page. */
void seta_fastpath_stats(u64 out[3]) {out[0]=slow_lookups;out[1]=slow_reads;out[2]=slow_writes;}
#endif
u32 seta_lookup(u32 pc,unsigned i) {
#ifdef MERCURYGX2_SETA_FASTPATH
 ++slow_lookups;
#endif
 return tags[i]==pc ? table[i] : (u32)_jit_GenBlock;
}
static void source_pages(u32 a,unsigned bytes,int add) {
 for(unsigned off=0;off<bytes;) {
  unsigned p=physical(a+off),n=SETA_UNIT-(p&(SETA_UNIT-1));if(n>bytes-off)n=bytes-off;
  if(add)++executable[p>>SETA_UNIT_SHIFT];else --executable[p>>SETA_UNIT_SHIFT];off+=n;
 }
}
static void remove_source(unsigned i) {
 if(lengths[i]) {source_pages(tags[i],lengths[i],0);lengths[i]=0;
#ifdef MERCURYGX2_SETA_CODE_MAP
  start_bits[i>>5]&=~(1u<<(i&31));
#endif
 }
}
#ifdef MERCURYGX2_SLAVE_CORE
static void spec_remove(unsigned i) {
 if(spec_lengths[i]) {source_pages(seta_spec_tags[i],spec_lengths[i],0);spec_lengths[i]=0;spec_start_bits[i>>5]&=~(1u<<(i&31));}
}
void seta_spec_mark_source(u32 a,unsigned bytes) {
 unsigned i=physical(a)>>1;spec_remove(i);seta_spec_tags[i]=a;spec_lengths[i]=bytes;
 if(bytes)spec_start_bits[i>>5]|=1u<<(i&31);
 source_pages(a,bytes,1);
}
unsigned seta_physical(u32 a) {return physical(a);}
/* A write the master (or a DMA in its slice) made: generation of its unit.
 * Work RAM in areas 0, 1 and 5, as the speculative reads see it. */
void seta_mark_write(u32 a) {
 const u32 area=a>>29,p=a&0x0FFFFFFF;
 if((area!=0 && area!=1 && area!=5) || !((p>>25)==3 || (p>>20)==2))return;
 seta_wgen[physical(a)>>5]=seta_wgen_cur;
}
void seta_mark_range(u32 a,unsigned bytes) {
 if(!bytes)return;
 if(bytes>4*1024*1024)bytes=4*1024*1024;
 for(u32 off=0;off<bytes;off+=32)seta_mark_write(a+off);
 seta_mark_write(a+bytes-1);
}
/* 1 when the 32-byte unit of a holds compiled source (master or speculative). */
int seta_unit_code(u32 a) {return executable[physical(a)>>SETA_UNIT_SHIFT]!=0;}
/* All speculative blocks gone (their code region starts over); master untouched. */
void seta_spec_reset(void) {
 for(unsigned w=0;w<2*1024*1024/32;++w) {
  u32 bits=spec_start_bits[w];
  while(bits) {const unsigned i=w*32+(unsigned)__builtin_ctz(bits);bits&=bits-1;spec_remove(i);seta_spec_table[i]=(u32)(uintptr_t)seta_spec_miss;}
 }
 ++seta_spec_flushes;
}
#endif
void seta_mark_source(u32 a,unsigned bytes) {
 unsigned i=physical(a)>>1;remove_source(i);tags[i]=a;lengths[i]=bytes;
#ifdef MERCURYGX2_SETA_CODE_MAP
 if(bytes)start_bits[i>>5]|=1u<<(i&31);
#endif
 source_pages(a,bytes,1);
}
#ifdef MGX_SETA_DEBUG_WATCH
/* Diagnosis only (never in a candidate): source bytes of the block compiled at pc. */
unsigned seta_debug_block_bytes(u32 pc) {unsigned i=physical(pc)>>1;return tags[i]==pc?lengths[i]:0;}
#endif
#ifdef MGX_SETA_INV_HIST
/* Test builds only (round 107): invalidated blocks by 256-byte page of the
 * write that hit them, SH-2 stores and external (DMA) notifications apart,
 * with the last block PC and write address. The test runner reads them with
 * mgx_seta_inv_hist (no stdio here: the object is built with newlib). */
static int ih_store;
static u32 ih_cnt[1u<<16][2],ih_addr[1u<<16],ih_pc[1u<<16],ih_len[1u<<16];
int mgx_seta_inv_hist(unsigned k,u32 out[5]) {
 if(k>=(1u<<16))return 0;
 out[0]=ih_addr[k];out[1]=ih_cnt[k][0];out[2]=ih_cnt[k][1];out[3]=ih_pc[k];out[4]=ih_len[k];return 1;
}
static void ih_note(u32 a,unsigned i) {
 const unsigned k=(a>>8)&0xFFFF;++ih_cnt[k][ih_store?0:1];ih_addr[k]=a;ih_pc[k]=tags[i];ih_len[k]=lengths[i];
}
#define IH_NOTE(a,i) ih_note(a,i)
#define IH_STORE(x) (ih_store=(x))
#else
#define IH_NOTE(a,i) ((void)0)
#define IH_STORE(x) ((void)0)
#endif
#ifdef MERCURYGX2_SETA_REUSE
/* compiler.c: the block's arena region may be reused by the same index. */
extern void seta_reuse_release(u32 indx);
#ifdef MERCURYGX2_SETA_VERSIONS
extern void seta_ver_release(u32 indx);
#define REUSE_RELEASE(i) do {seta_reuse_release(i);seta_ver_release(i);} while(0)
#else
#define REUSE_RELEASE(i) seta_reuse_release(i)
#endif
#else
#define REUSE_RELEASE(i) ((void)0)
#endif
void seta_invalidate(u32 a,unsigned bytes) {
 /* Maximum block: 128 instructions + delay slot. Invalidate intersecting
  * entry ranges, including preceding pages/aliases, without resetting the
  * active arena. No per-instruction source guard or full-table clear. */
 if(!rx_base || !bytes)return;
 if(bytes>4*1024*1024) { /* Defensive bound on external notifications. */
  for(unsigned i=0;i<2*1024*1024;++i)table[i]=(u32)_jit_GenBlock;
  seta_clear_sources();++stats.invalidations;
#ifdef MERCURYGX2_SETA_STORE_RUNS
  if(sh_ctx)sh_ctx->smc_exit=1;
#endif
  return;
 }
 for(unsigned off=0;off<bytes;) {
  unsigned p=physical(a+off),n=SETA_UNIT-(p&(SETA_UNIT-1));if(n>bytes-off)n=bytes-off;
  if(executable[p>>SETA_UNIT_SHIFT]) {
   /* Work RAM mirrors every MiB. A block can straddle that mirror; keep
    * backward candidates in the same physical bank, including its tail. */
   unsigned first=p&~1u;
#ifdef MERCURYGX2_SETA_CODE_MAP
   /* The same candidates (block starts from first-258 to p+n, wrapping in the
    * bank) and test as the loop below, visiting only starts present in the
    * bitmap. A bitmap word never crosses a bank (64 bytes vs 1 MiB). */
   const u32 bank=p&~0xfffffu;const s32 hi=(s32)(p&0xfffffu)+(s32)n;
   for(s32 o=(s32)(first&0xfffffu)-258;o<hi;) {
    u32 i=(bank|((u32)o&0xfffffu))>>1;
    const u32 w=start_bits[i>>5]>>(i&31);
    if(!w) {o+=(s32)(32-(i&31))*2;continue;}
    o+=2*(s32)__builtin_ctz(w);
    if(o>=hi)break;
    i=(bank|((u32)o&0xfffffu))>>1;
    {const s32 distance=(s32)(p&0xfffffu)-o;
     if(lengths[i] && (distance<0 || lengths[i]>(unsigned)distance)) {
      IH_NOTE(a+off,i);
      table[i]=(u32)_jit_GenBlock;remove_source(i);REUSE_RELEASE(i);++stats.invalidations;
#ifdef MERCURYGX2_SETA_STORE_RUNS
      if(sh_ctx)sh_ctx->smc_exit=1;
#endif
     }}
    o+=2;
   }
#ifdef MERCURYGX2_SLAVE_CORE
   for(s32 o=(s32)(first&0xfffffu)-258;o<hi;) {
    u32 i=(bank|((u32)o&0xfffffu))>>1;
    const u32 w=spec_start_bits[i>>5]>>(i&31);
    if(!w) {o+=(s32)(32-(i&31))*2;continue;}
    o+=2*(s32)__builtin_ctz(w);
    if(o>=hi)break;
    i=(bank|((u32)o&0xfffffu))>>1;
    {const s32 distance=(s32)(p&0xfffffu)-o;
     if(spec_lengths[i] && (distance<0 || spec_lengths[i]>(unsigned)distance)) {
      seta_spec_table[i]=(u32)(uintptr_t)seta_spec_miss;spec_remove(i);++seta_spec_invalidations;
     }}
    o+=2;
   }
#endif
#else
   for(int delta=-258;delta<(int)(p+n-first);delta+=2) {
    unsigned q=(p&~0xfffffu)|((first+delta)&0xfffffu),i=q>>1;
    int distance=(int)(p-first)-delta;
    if(lengths[i] && (distance<0 || lengths[i]>(unsigned)distance)) {
     table[i]=(u32)_jit_GenBlock;remove_source(i);REUSE_RELEASE(i);++stats.invalidations;
#ifdef MERCURYGX2_SETA_STORE_RUNS
     if(sh_ctx)sh_ctx->smc_exit=1;
#endif
    }
   }
#endif
  }
  off+=n;
 }
}
#ifdef MGX_SETA_WRITE_UNITS
static u32 code_mask(u32 a) {
 const u32 p=physical(a);u32 m=0;
 if((a>>24)!=0x06 && (a>>24)!=0x26 && (a>>24)!=0x20 && (a>>24)!=0x00)return 0;
 for(s32 o=-260;o<32;o+=2) {
  const u32 q=(p&~0xfffffu)|((p+(u32)o)&0xfffffu),i=q>>1;
  if(!lengths[i])continue;
  for(s32 b=o;b<o+(s32)lengths[i];++b)if(b>=0 && b<32)m|=1u<<b;
 }
 return m;
}
#endif
int seta_run(SH2 *cpu,unsigned cycles) {
 if(!rx_base || !cpu || !cycles || cycles>0x100000 || stats.faults)return 0;
 sh_ctx=cpu;sh2_DrcExec(cpu,cycles);sh_ctx=0;return !stats.faults;
}
SetaStats seta_stats(void) {return stats;}
u16 *sh2_GetPCAddr(u32 pc) {(void)pc;return instructions;}
int seta_foreign;
int seta_fetchable(u32 pc) {u16 op=0;return bus.fetch && bus.fetch(bus.opaque,pc,&op);}
u16 seta_fetch(u32 pc) {
 u16 op=0;if(!bus.fetch(bus.opaque,pc,&op)) {stats.fault_address=pc;fail();}
 return op;
}
#ifdef MERCURYGX2_SETA_DCACHE
/* seta_core.c: SH-2 data cache model for the accesses that reach C. */
static u32 (*dc_read)(u32,unsigned);static void (*dc_write)(u32,unsigned,u32);
void seta_dcache_hooks(u32 (*r)(u32,unsigned),void (*w)(u32,unsigned,u32)) {dc_read=r;dc_write=w;}
#endif
static u32 read_value(u32 a,unsigned n) {
#ifdef MERCURYGX2_SETA_DCACHE
 if(dc_read && !(a&(n-1)))return dc_read(a,n);
#endif
#ifdef MERCURYGX2_FAST_RAM
 if(!(a&(n-1))) {u8 *p=seta_ram_pointer(&ram,a,0);if(p)return seta_ram_read(p,n);}
#endif
 u32 v=0;if((a&(n-1)) || !bus.read(bus.opaque,a,n,&v)) {stats.fault_address=a;fail();}return v;
}
#ifdef MGX_SETA_WRITE_UNITS
/* Test builds only: C-path writes by 32-byte unit while mgx_seta_hist_on
 * (set by a test runner), with the invalidations they caused. */
int mgx_seta_hist_on;
static struct {u32 a,bytes;unsigned long long n,inv;} wu[4096];
static u32 code_mask(u32 a); /* bytes of the unit at a covered by compiled blocks */
int mgx_seta_write_units(int k,u32 *a,unsigned long long *n,unsigned long long *inv,u32 *bytes,u32 *code) {
 if(k<0 || k>=4096 || !wu[k].n)return 0;
 *a=wu[k].a;*n=wu[k].n;*inv=wu[k].inv;*bytes=wu[k].bytes;*code=code_mask(wu[k].a);return 1;
}
static void wu_note(u32 a,unsigned size,u32 inv) {
 const u32 m=(size==4?0xFu:size==2?0x3u:0x1u)<<(a&31);a&=~31u;unsigned h=(a*2654435761u)>>20;
 for(unsigned p=0;p<4096;++p) {unsigned i=(h+p)&4095;if(wu[i].n && wu[i].a!=a)continue;wu[i].a=a;++wu[i].n;wu[i].inv+=inv;wu[i].bytes|=m;return;}
}
static unsigned long long ru_pages[1u<<12];
static u32 ru_last[1u<<12];
int mgx_seta_read_pages(int k,u32 *a,unsigned long long *n) {if(k<0 || k>=4096 || !ru_pages[k])return 0;*a=ru_last[k];*n=ru_pages[k];return 1;}
#define RU_NOTE(a) if(mgx_seta_hist_on) {const unsigned k=(((a)>>24)<<4|(((a)>>12)&15))&4095;++ru_pages[k];ru_last[k]=(a);}
#define WU_BEGIN const u32 wu_inv0=stats.invalidations;
#define WU_END(a) if(mgx_seta_hist_on)wu_note(a,n,stats.invalidations-wu_inv0);
#else
#define RU_NOTE(a)
#define WU_BEGIN
#define WU_END(a)
#endif
#ifdef MERCURYGX2_SETA_RAM_WAITS
/* 98: work RAM stores wait for the bus (write-through cache): +2 cycles high,
 * +7 low work RAM, as Mednafen's SH7095 timing; jit_code.S charges the same
 * in its fast path (it reads SH2.cycles at offset 100). */
_Static_assert(offsetof(SH2,cycles)==100,"jit_code.S JIT_RAM_WAIT offset");
#define RAM_WAIT(a) do { if(sh_ctx) sh_ctx->cycles+=((((a)>>25)&7)==3)?2:7; } while(0)
#else
#define RAM_WAIT(a) ((void)0)
#endif
static void write_value(u32 a,unsigned n,u32 v) {
 WU_BEGIN
#ifdef MERCURYGX2_SLAVE_CORE
 seta_mark_write(a);
#endif
#ifdef MERCURYGX2_SETA_DCACHE
 if(dc_write && !(a&(n-1))) {dc_write(a,n,v);seta_invalidate(a,n);return;}
#endif
#ifdef MERCURYGX2_FAST_RAM
 if(!(a&(n-1))) {
  u8 *p=seta_ram_pointer(&ram,a,1);
  if(p) {seta_ram_write(p,n,v);IH_STORE(1);seta_invalidate(a,n);IH_STORE(0);RAM_WAIT(a);WU_END(a) return;}
 }
#endif
 if((a&(n-1)) || !bus.write(bus.opaque,a,n,v)) {stats.fault_address=a;fail();return;}
 IH_STORE(1);seta_invalidate(a,n);IH_STORE(0);WU_END(a)
}
#ifdef MERCURYGX2_SETA_FASTPATH
#ifndef MERCURYGX2_FAST_RAM
#error SETA_FASTPATH is the assembly form of the FAST_RAM views
#endif
/* The sh2_Read and sh2_Write entries are in jit_code.S. They handle aligned work
 * RAM accesses which touch no compiled source page and branch here otherwise;
 * these remain the complete original accessors. */
#ifdef MERCURYGX2_SETA_DEVICE_READ
/* Reached only for what the assembly declined. For an aligned address that is
 * precisely the case in which read_value finds no RAM view and asks the bus,
 * so the hook (the same bus read, fewer layers) returns the same value. */
void seta_fastpath_device_reads(u8 (*r8)(u32),u16 (*r16)(u32),u32 (*r32)(u32)) {device_read8=r8;device_read16=r16;device_read32=r32;}
u8 seta_slow_read8(u32 a) {++slow_reads;RU_NOTE(a);
#ifdef MERCURYGX2_SETA_DCACHE
 if(dc_read && !(a&0))return (u8)dc_read(a,1);
#endif
 return device_read8?device_read8(a):(u8)read_value(a,1);}
u16 seta_slow_read16(u32 a) {++slow_reads;RU_NOTE(a);
#ifdef MERCURYGX2_SETA_DCACHE
 if(dc_read && !(a&1))return (u16)dc_read(a,2);
#endif
 return device_read16 && !(a&1)?device_read16(a):(u16)read_value(a,2);}
u32 seta_slow_read32(u32 a) {++slow_reads;RU_NOTE(a);
#ifdef MERCURYGX2_SETA_DCACHE
 if(dc_read && !(a&3))return (u32)dc_read(a,4);
#endif
 return device_read32 && !(a&3)?device_read32(a):read_value(a,4);}
#else
u8 seta_slow_read8(u32 a) {++slow_reads;return read_value(a,1);}
u16 seta_slow_read16(u32 a) {++slow_reads;return read_value(a,2);}
u32 seta_slow_read32(u32 a) {++slow_reads;return read_value(a,4);}
#endif
#ifdef MGX_SETA_WRITE_HIST
/* Probe builds only: slow writes per 256-byte page, and how many hit a page
 * holding compiled code (seta_invalidate's backward scan). Dumped at exit. */
#include <stdio.h>
static u32 wh_pages[1u<<16],wh_code[1u<<16],wh_last[1u<<16];
static void wh_dump(void) {
 for(int top=0;top<24;++top) {unsigned best=0,bn=0;for(unsigned k=0;k<(1u<<16);++k)if(wh_pages[k]>bn) {bn=wh_pages[k];best=k;}
  if(!bn)break;fprintf(stderr,"WHIST last=%08x writes=%u code_page_writes=%u\n",(unsigned)wh_last[best],bn,wh_code[best]);wh_pages[best]=0;}
}
static void wh_note(u32 a) {
 static int init;if(!init) {init=1;atexit(wh_dump);}
 const unsigned k=(a>>8)&0xFFFF;++wh_pages[k];wh_last[k]=a;
 if((a>>24)==0x06 || (a>>24)==0x26 || (a>>24)==0x20 || (a>>24)==0x00) {unsigned p=physical(a);if(executable[p>>SETA_UNIT_SHIFT])++wh_code[k];}
}
#define WH(a) wh_note(a)
#else
#define WH(a) ((void)0)
#endif
void seta_slow_write8(u32 a,u8 v) {++slow_writes;WH(a);write_value(a,1,v);}
void seta_slow_write16(u32 a,u16 v) {++slow_writes;WH(a);write_value(a,2,v);}
void seta_slow_write32(u32 a,u32 v) {++slow_writes;WH(a);write_value(a,4,v);}
#else
u8 sh2_Read8(u32 a) {return read_value(a,1);}
u16 sh2_Read16(u32 a) {return read_value(a,2);}
u32 sh2_Read32(u32 a) {return read_value(a,4);}
void sh2_Write8(u32 a,u8 v) {write_value(a,1,v);}
void sh2_Write16(u32 a,u16 v) {write_value(a,2,v);}
void sh2_Write32(u32 a,u32 v) {write_value(a,4,v);}
#endif
/* Interrupt entry from Seta, with this adapter's numeric bus and queue bound. */
void sh2_HandleInterrupt(SH2 *s) {
 if(s->iqr_count>MAX_INTERRUPTS) {fail();return;}
 if(!s->iqr_count)return;
 u32 irq=s->iqr[s->iqr_count-1],level=SH2_INTERRUPT_LEVEL(irq);
 if(level<=SH2_SR_I(s->sr))return;
 sh2_Write32(s->r[15]-4,s->sr);sh2_Write32(s->r[15]-8,s->pc);s->r[15]-=8;
 s->sr=SH2_SR_SET_I(s->sr,level);s->pc=sh2_Read32(s->vbr+4*SH2_INTERRUPT_VEC(irq));
 --s->iqr_count;s->flags&=~(SH2_FLAG_IDLE|SH2_FLAG_SLEEPING);
}
int seta_is_store(u16 op) {
 unsigned top=op>>12,lo=op&15;
 return top==1 || (top==0 && lo>=4 && lo<=6) ||
  (top==2 && (lo<=2 || (lo>=4 && lo<=6))) ||
  (top==4 && ((op&15)==2 || (op&15)==3 || (op&255)==0x1b)) ||
  ((op>>8)==0x80 || (op>>8)==0x81) ||
  (top==12 && ((op>>8&15)<=2 || (op>>8&15)>=13));
}
