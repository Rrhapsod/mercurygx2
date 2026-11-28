// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>
#include <cstring>

namespace mercury {
// Titan PixelData: native color word, then priority/line/shadow/enabled bytes.
// Keep memcpy loads: the public compositor also accepts unaligned byte views.
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
constexpr unsigned compose_alpha_shift=0,compose_priority_shift=24;
#elif __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
constexpr unsigned compose_alpha_shift=24,compose_priority_shift=0;
#else
#error Unsupported byte order
#endif
constexpr uint32_t compose_alpha_mask=uint32_t(255)<<compose_alpha_shift;
constexpr uint32_t compose_opaque=uint32_t(63)<<compose_alpha_shift;
constexpr uint32_t compose_priority_mask=uint32_t(7)<<compose_priority_shift;
struct ComposeSpan {unsigned first,last,priorities;}; // [first,last), empty == 0,0

template<bool Dynamic>
inline bool compose_scan_span(const uint8_t *source,unsigned columns,unsigned priority,ComposeSpan &span) {
    unsigned first=columns,last=0,mask=0;
    if(!Dynamic && priority>7)return false;
    for(unsigned x=0;x<columns;++x) {
        uint32_t color,metadata;
        std::memcpy(&color,source+x*8,4);
        if(!color)continue; // Metadata on a zero color is ignored by the old path.
        std::memcpy(&metadata,source+x*8+4,4);
        if((color&compose_alpha_mask)!=compose_opaque || (metadata&~compose_priority_mask))return false;
        unsigned stored=metadata>>compose_priority_shift;
        unsigned effective=Dynamic?stored:priority;
        if(!stored || !effective)continue;
        if(first==columns)first=x;
        last=x+1;mask|=1u<<effective;
    }
    span={last?first:0,last,mask};return true;
}

// Only after the complete plane has passed validation and the owner acquired
// CPU access. Clear both margins every time, including former GPU/CPU pixels.
template<bool Dynamic>
inline void compose_pack_span(uint8_t *dest,const uint8_t *source,unsigned columns,unsigned priority,const ComposeSpan &span) {
    std::memset(dest,0,span.first*4);
    for(unsigned x=span.first;x<span.last;++x) {
        uint32_t color,metadata;
        std::memcpy(&color,source+x*8,4);
        std::memcpy(&metadata,source+x*8+4,4);
        unsigned stored=metadata>>compose_priority_shift;
        unsigned effective=Dynamic?stored:priority;
        uint32_t packed=0;
        if(color && stored && effective)
            packed=(color&~compose_alpha_mask)|((effective+1)<<compose_alpha_shift);
        std::memcpy(dest+x*4,&packed,4);
    }
    std::memset(dest+span.last*4,0,(columns-span.last)*4);
}
}
