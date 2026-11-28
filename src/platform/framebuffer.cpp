// SPDX-License-Identifier: GPL-2.0-only
#include "framebuffer.h"
namespace mercury {
bool scale_saturn_rgba(uint32_t *dst,unsigned width,unsigned height,unsigned pitch,
                      const uint8_t *src,unsigned sw,unsigned sh) {
    if(!dst || !src || !width || !height || width>4096 || height>4096 ||
       pitch<width || pitch>16384 || !sw || !sh || sw>704 || sh>512)return false;
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x)dst[size_t(y)*pitch+x]=0x000000ff;
    unsigned dw=width,dh=width*3/4;
    if(dh>height) { dh=height;dw=height*4/3; }
    if(!dw || !dh)return false;
    const unsigned ox=(width-dw)/2,oy=(height-dh)/2;
    for(unsigned y=0;y<dh;++y) {
        const auto *row=src+size_t(y*sh/dh)*sw*4;
        auto *out=dst+size_t(y+oy)*pitch+ox;
        for(unsigned x=0;x<dw;++x) {
            const auto *p=row+(x*sw/dw)*4;
            out[x]=uint32_t(p[0])<<24 | uint32_t(p[1])<<16 | uint32_t(p[2])<<8 | 0xff;
        }
    }
    return true;
}
}
