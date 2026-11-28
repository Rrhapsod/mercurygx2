// SPDX-License-Identifier: GPL-2.0-only
/* Included after interpreter fetch functions. Peeks never cause another fetch,
 * fill a future line, touch MMIO, update LRU, or add cycles. The first ordinary
 * fetch has already done all of that. Cached remaining hits in this SAME line
 * only repeat the same idempotent LRU update, without intervening memory ops.
 */
#ifdef MERCURYGX2_BLOCK_JIT
extern readwordfunc const MercuryBlockRawReaders[3];
extern int get_cache_through_timing_read_byte_word(u32 addr);
static __attribute__((always_inline)) inline unsigned MercuryCodePeekN(SH2_struct *sh,unsigned pc,u16 ops[8],unsigned *fetch_ticks,unsigned maximum) {
    unsigned offset=pc&15,count=(16-offset)/2,i;
    if(count>maximum)count=maximum;
    fetchfunc fetch=((fetchfunc *)sh->fetchlist)[(pc>>20)&0xff];
    if(pc&1 || ((pc&0xe0000000)!=0 && (pc&0xe0000000)!=0x20000000) ||
       (fetch!=FetchBios && fetch!=FetchHWram && fetch!=FetchLWram))return 0;
    *fetch_ticks=0;
    if(yabsys.sh2_cache_enabled) {
        if(!(pc&0xe0000000) && sh->onchip.cache.enable) {
            unsigned way,entry=(pc>>4)&63,tag=pc&0x1ffffc00;
            for(way=0;way<4;++way) {
                const cache_line *line=&sh->onchip.cache.way[way][entry];
                if(line->v && line->tag==tag) {
                    for(i=0;i<count;++i)ops[i]=((u16)line->data[offset+i*2]<<8)|line->data[offset+i*2+1];
                    return count;
                }
            }
            return 0; // A custom fetch must not fabricate an ordinary hit.
        }
        {
            readwordfunc read=sh->ReadWordList[(pc>>16)&0xfff];u8 *memory;unsigned mask;
            if(read==MercuryBlockRawReaders[0]) {memory=BiosRom;mask=0x7ffff;}
            else if(read==MercuryBlockRawReaders[1]) {memory=HighWram;mask=0xfffff;}
            else if(read==MercuryBlockRawReaders[2]) {memory=LowWram;mask=0xfffff;}
            else return 0;
            if(!memory)return 0;
            for(i=0;i<count;++i)ops[i]=T2ReadWord(memory,(pc+i*2)&mask);
        }
        if(pc&0x20000000)*fetch_ticks=get_cache_through_timing_read_byte_word(pc);
    } else {
        u8 *memory=fetch==FetchBios?BiosRom:fetch==FetchHWram?HighWram:LowWram;
        unsigned mask=fetch==FetchBios?0x7ffff:0xfffff;
        if(!memory)return 0;
        for(i=0;i<count;++i)ops[i]=T2ReadWord(memory,(pc+i*2)&mask);
    }
    return count;
}
static __attribute__((always_inline)) inline unsigned MercuryCodePeek(SH2_struct *sh,unsigned pc,u16 ops[8],unsigned *fetch_ticks) {
    return MercuryCodePeekN(sh,pc,ops,fetch_ticks,8);
}
static __attribute__((always_inline)) inline unsigned MercuryBlockSource(SH2_struct *sh,u16 ops[8],unsigned *fetch_ticks) {
    return MercuryCodePeek(sh,sh->regs.PC,ops,fetch_ticks);
}
#ifdef MERCURYGX2_SH2_FUSION
/* Same conservative source domain as PeekN, without reconstructing a temporary
 * opcode array on a published hit. The ordinary real fetch already happened.
 * Cached bytes are big-endian on BOTH hosts; raw T2 memory is host-dependent. */
static __attribute__((always_inline)) inline int MercuryCodeMatchN(SH2_struct *sh,u32 pc,const u16 *ops,const u8 *be,unsigned count,unsigned ticks) {
    fetchfunc fetch=((fetchfunc *)sh->fetchlist)[pc>>20&255];
    if(!count || count>8 || (pc&1) || (pc&15)+count*2>16 ||
       ((pc&0xe0000000)!=0 && (pc&0xe0000000)!=0x20000000) ||
       (fetch!=FetchBios && fetch!=FetchHWram && fetch!=FetchLWram))return 0;
    if(yabsys.sh2_cache_enabled && !(pc&0xe0000000) && sh->onchip.cache.enable) {
        if(ticks)return 0;
        unsigned entry=pc>>4&63,tag=pc&0x1ffffc00;
        for(unsigned way=0;way<4;++way) {
            const cache_line *line=&sh->onchip.cache.way[way][entry];
            if(line->v && line->tag==tag)return !memcmp(line->data+(pc&15),be,count*2);
        }
        return 0;
    }
    u8 *memory;unsigned mask,actual_ticks=0;
    if(yabsys.sh2_cache_enabled) {
        readwordfunc read=sh->ReadWordList[pc>>16&0xfff];
        if(read==MercuryBlockRawReaders[0]) {memory=BiosRom;mask=0x7ffff;}
        else if(read==MercuryBlockRawReaders[1]) {memory=HighWram;mask=0xfffff;}
        else if(read==MercuryBlockRawReaders[2]) {memory=LowWram;mask=0xfffff;}
        else return 0;
        if(pc&0x20000000)actual_ticks=get_cache_through_timing_read_byte_word(pc);
    } else {memory=fetch==FetchBios?BiosRom:fetch==FetchHWram?HighWram:LowWram;mask=fetch==FetchBios?0x7ffff:0xfffff;}
    if(!memory || actual_ticks!=ticks)return 0;
    for(unsigned i=0;i<count;++i)if(T2ReadWord(memory,(pc+i*2)&mask)!=ops[i])return 0;
    return 1;
}
#endif
#endif
