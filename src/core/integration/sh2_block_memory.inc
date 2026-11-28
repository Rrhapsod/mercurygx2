// SPDX-License-Identifier: GPL-2.0-only
/* Included in memory.c: expose identities of the actual side-effect-free
 * callbacks to the inlined dispatcher. No foreign/device/debug mapping is
 * speculatively read; the addresses are compared, never invoked by the peek. */
#ifdef MERCURYGX2_BLOCK_JIT
readwordfunc const MercuryBlockRawReaders[3]={
    Sh2BiosRomMemoryReadWord,Sh2HighWramMemoryReadWord,Sh2LowWramMemoryReadWord
};
#endif
#ifdef MERCURYGX2_DISPATCHER
/* Native bank remains resident only across these audited plain ROM/RAM
 * callbacks. MMIO, custom/debug maps, arrays, misalignment and unknown mapped
 * wrappers reject BEFORE any bus access and run the full original handler. */
int mgx_dispatch_source_known(SH2_struct *sh,u32 addr) {
    unsigned index=addr>>16&0xfff;
    return (sh->ReadByteList[index]==Sh2HighWramMemoryReadByte && sh->ReadWordList[index]==Sh2HighWramMemoryReadWord && sh->ReadLongList[index]==Sh2HighWramMemoryReadLong) ||
           (sh->ReadByteList[index]==Sh2LowWramMemoryReadByte && sh->ReadWordList[index]==Sh2LowWramMemoryReadWord && sh->ReadLongList[index]==Sh2LowWramMemoryReadLong) ||
           (sh->ReadByteList[index]==Sh2BiosRomMemoryReadByte && sh->ReadWordList[index]==Sh2BiosRomMemoryReadWord && sh->ReadLongList[index]==Sh2BiosRomMemoryReadLong);
}
#ifdef MERCURYGX2_STRUCTURAL_SH2
#include "sh2_region_memory.inc"
#endif
uint64_t mgx_dispatch_memory_raw(SH2_struct *sh,u32 addr,u32 value,u32 spec) {
    unsigned size=spec&3,store=(spec>>2)&1,index=addr>>16&0xfff;
    unsigned width=1u<<size;int mapped=0,raw=0;
    if(size>2 || spec>6 || (addr&(width-1)) || (addr&0xc0000000) || (addr&0x1fffffff)>0x1fffffff-width+1)return 0;
    if(sh->onchip.cache.enable && !(addr&0xe0000000) && !mgx_dispatch_source_known(sh,addr))return 0;
    if(!store) {
        if(size==0) {
            mapped=sh->MappedMemoryReadByte==MappedMemoryReadByteCacheEnabled || sh->MappedMemoryReadByte==MappedMemoryReadByteNocache;
            raw=sh->ReadByteList[index]==Sh2HighWramMemoryReadByte || sh->ReadByteList[index]==Sh2LowWramMemoryReadByte || sh->ReadByteList[index]==Sh2BiosRomMemoryReadByte;
        } else if(size==1) {
            mapped=sh->MappedMemoryReadWord==MappedMemoryReadWordCacheEnabled || sh->MappedMemoryReadWord==MappedMemoryReadWordNocache;
            raw=sh->ReadWordList[index]==Sh2HighWramMemoryReadWord || sh->ReadWordList[index]==Sh2LowWramMemoryReadWord || sh->ReadWordList[index]==Sh2BiosRomMemoryReadWord;
        } else {
            mapped=sh->MappedMemoryReadLong==MappedMemoryReadLongCacheEnabled || sh->MappedMemoryReadLong==MappedMemoryReadLongNocache;
            raw=sh->ReadLongList[index]==Sh2HighWramMemoryReadLong || sh->ReadLongList[index]==Sh2LowWramMemoryReadLong || sh->ReadLongList[index]==Sh2BiosRomMemoryReadLong;
        }
        if(!mapped || !raw)return 0;
#ifdef MERCURYGX2_STRUCTURAL_SH2
        return MercuryRegionMemory(sh,addr,value,size,store);
#endif
        if(size==0)value=sh->MappedMemoryReadByte(sh,addr);
        else if(size==1)value=sh->MappedMemoryReadWord(sh,addr);
        else value=sh->MappedMemoryReadLong(sh,addr);
    } else {
        if(size==0) {
            mapped=sh->MappedMemoryWriteByte==MappedMemoryWriteByteCacheEnabled || sh->MappedMemoryWriteByte==MappedMemoryWriteByteNocache;
            raw=sh->WriteByteList[index]==Sh2HighWramMemoryWriteByte || sh->WriteByteList[index]==Sh2LowWramMemoryWriteByte;
        } else if(size==1) {
            mapped=sh->MappedMemoryWriteWord==MappedMemoryWriteWordCacheEnabled || sh->MappedMemoryWriteWord==MappedMemoryWriteWordNocache;
            raw=sh->WriteWordList[index]==Sh2HighWramMemoryWriteWord || sh->WriteWordList[index]==Sh2LowWramMemoryWriteWord;
        } else {
            mapped=sh->MappedMemoryWriteLong==MappedMemoryWriteLongCacheEnabled || sh->MappedMemoryWriteLong==MappedMemoryWriteLongNocache;
            raw=sh->WriteLongList[index]==Sh2HighWramMemoryWriteLong || sh->WriteLongList[index]==Sh2LowWramMemoryWriteLong;
        }
        if(!mapped || !raw)return 0;
#ifdef MERCURYGX2_STRUCTURAL_SH2
        return MercuryRegionMemory(sh,addr,value,size,store);
#endif
        if(size==0)sh->MappedMemoryWriteByte(sh,addr,(u8)value);
        else if(size==1)sh->MappedMemoryWriteWord(sh,addr,(u16)value);
        else sh->MappedMemoryWriteLong(sh,addr,value);
    }
    return (UINT64_C(1)<<32)|value;
}
#endif
