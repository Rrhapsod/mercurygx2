// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "types.h"
#include <string.h>
/* Optional views of the integration's uncached, word-native (T2) memory.
 * Device/cache areas and ROM writes must still use the numeric bus. The
 * 28-bit address decode matches MappedMemory*'s 4096-entry page tables,
 * including their bit28 mirror; instruction compilation remains unchanged. */
typedef struct {u8 *high,*low,*bios;} SetaRam;
static inline u8 *seta_ram_pointer(SetaRam *m,u32 a,int write) {
 unsigned area=a>>29,p=a&0x0fffffff;
 if(area!=0 && area!=1 && area!=5)return NULL;
 if(p>=0x06000000 && p<0x08000000)return m->high?m->high+(p&0xfffff):NULL;
 if(p>=0x00200000 && p<0x00300000)return m->low?m->low+(p&0xfffff):NULL;
 if(!write && p<0x00100000)return m->bios?m->bios+(p&0x7ffff):NULL;
 return NULL;
}
static inline u32 seta_ram_read(u8 *p,unsigned n) {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
 if(n==1)return *p;
#else
 if(n==1)return *(u8 *)((uintptr_t)p^1);
#endif
 if(n==2) {u16 v;memcpy(&v,p,2);return v;}
 u32 v;memcpy(&v,p,4);
#if __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__
 v=(v<<16)|(v>>16);
#endif
 return v;
}
static inline void seta_ram_write(u8 *p,unsigned n,u32 v) {
 if(n==1) {
#if __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__
  p=(u8 *)((uintptr_t)p^1);
#endif
  *p=(u8)v;return;
 }
 if(n==2) {u16 w=(u16)v;memcpy(p,&w,2);return;}
#if __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__
 v=(v<<16)|(v>>16);
#endif
 memcpy(p,&v,4);
}
