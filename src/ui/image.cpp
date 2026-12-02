// SPDX-License-Identifier: GPL-2.0-only
#include "ui/image.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS /* elf2rpl has no TLS relocations; one thread loads images */
#include "../../third_party/stb/stb_image.h"
#pragma GCC diagnostic pop
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mercury::ui {

namespace {std::string last_error;}
const std::string &image_last_error() {return last_error;}

bool load_image(const std::string &path, Image &out) {
    out=Image{};
    FILE *f=std::fopen(path.c_str(), "rb");
    if(!f) return false; /* a missing file is not an error: covers are optional */
    std::vector<uint8_t> data;
    if(std::fseek(f, 0, SEEK_END) == 0) {
        const long size=std::ftell(f);
        if(size > 0 && size < 16 * 1024 * 1024) {
            data.resize(size_t(size));
            std::fseek(f, 0, SEEK_SET);
            if(std::fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
        }
    }
    std::fclose(f);
    if(data.empty()) {last_error=path + ": read";return false;}
    int w=0, h=0, n=0;
    uint8_t *px=stbi_load_from_memory(data.data(), int(data.size()), &w, &h, &n, 4);
    if(!px) {
        uint32_t sum=0;
        for(const uint8_t b : data) sum=sum * 31u + b;
        char info[64];
        std::snprintf(info, sizeof(info), " (bytes=%u sum=%08X)", unsigned(data.size()), unsigned(sum));
        last_error=path + ": " + stbi_failure_reason() + info;
        return false;
    }
    if(w > 4096 || h > 4096) last_error=path + ": too large";
    if(w > 0 && h > 0 && w <= 4096 && h <= 4096) {
        out.w=w;out.h=h;
        out.rgba.assign(px, px + size_t(w) * h * 4);
    }
    stbi_image_free(px);
    return !out.empty();
}

namespace {
/* 0.3.1: one axis of an area-average resize, as weights in 1/4096: for
   each output index the covered input indexes and the overlap of each */
struct Tap {int first, count;};
void area_taps(int in, int out, std::vector<Tap> &taps, std::vector<uint16_t> &weights) {
    taps.resize(size_t(out));weights.clear();
    const double f=double(in) / out;
    for(int o=0;o < out;++o) {
        const double a=o * f, b=a + f;
        const int first=int(a), last=std::min(in, int(std::ceil(b)));
        taps[size_t(o)]=Tap{first, last - first};
        int sum=0;
        const size_t at=weights.size();
        for(int i=first;i < last;++i) {
            const double cover=std::min(b, i + 1.0) - std::max(a, double(i));
            const int w=int(cover / f * 4096 + 0.5);
            weights.push_back(uint16_t(w));sum+=w;
        }
        if(last > first) weights[at]=uint16_t(weights[at] + (4096 - sum)); /* the weights of an output add up to 1 */
    }
}
}

Image fit_resize(const Image &src, int max_w, int max_h) {
    Image out;
    if(src.empty() || max_w <= 0 || max_h <= 0) return out;
    const double s=std::min(double(max_w) / src.w, double(max_h) / src.h);
    const int w=std::max(1, int(src.w * s + 0.5)), h=std::max(1, int(src.h * s + 0.5));
    out.w=w;out.h=h;out.rgba.resize(size_t(w) * h * 4);
    if(w > src.w || h > src.h) {
        /* enlarging: bilinear */
        const double fx=double(src.w) / w, fy=double(src.h) / h;
        for(int y=0;y < h;++y)
            for(int x=0;x < w;++x) {
                const double sx=(x + 0.5) * fx - 0.5, sy=(y + 0.5) * fy - 0.5;
                const int ix=std::clamp(int(std::floor(sx)), 0, src.w - 1), iy=std::clamp(int(std::floor(sy)), 0, src.h - 1);
                const int jx=std::min(ix + 1, src.w - 1), jy=std::min(iy + 1, src.h - 1);
                const double ax=std::clamp(sx - ix, 0.0, 1.0), ay=std::clamp(sy - iy, 0.0, 1.0);
                const uint8_t *p00=&src.rgba[(size_t(iy) * src.w + ix) * 4], *p10=&src.rgba[(size_t(iy) * src.w + jx) * 4];
                const uint8_t *p01=&src.rgba[(size_t(jy) * src.w + ix) * 4], *p11=&src.rgba[(size_t(jy) * src.w + jx) * 4];
                uint8_t *d=&out.rgba[(size_t(y) * w + x) * 4];
                for(int ch=0;ch < 4;++ch) {
                    const double v=p00[ch] * (1 - ax) * (1 - ay) + p10[ch] * ax * (1 - ay) + p01[ch] * (1 - ax) * ay + p11[ch] * ax * ay;
                    d[ch]=uint8_t(std::clamp(v + 0.5, 0.0, 255.0));
                }
            }
        return out;
    }
    /* shrinking: average of the source area under each pixel, separable,
       in integers (horizontal pass into 16-bit, then vertical) */
    std::vector<Tap> tx, ty;
    std::vector<uint16_t> wx, wy;
    area_taps(src.w, w, tx, wx);
    area_taps(src.h, h, ty, wy);
    std::vector<uint16_t> mid(size_t(w) * src.h * 4);   /* value * 256 */
    for(int y=0;y < src.h;++y) {
        const uint8_t *row=&src.rgba[size_t(y) * src.w * 4];
        uint16_t *m=&mid[size_t(y) * w * 4];
        size_t k=0;
        for(int x=0;x < w;++x) {
            uint32_t acc[4]={0, 0, 0, 0};
            const Tap t=tx[size_t(x)];
            for(int i=0;i < t.count;++i, ++k) {
                const uint8_t *p=row + size_t(t.first + i) * 4;
                const uint32_t wt=wx[k];
                acc[0]+=p[0] * wt;acc[1]+=p[1] * wt;acc[2]+=p[2] * wt;acc[3]+=p[3] * wt;
            }
            for(int ch=0;ch < 4;++ch) m[x * 4 + ch]=uint16_t((acc[ch] + 8) >> 4);
        }
    }
    size_t k=0;
    for(int y=0;y < h;++y) {
        const Tap t=ty[size_t(y)];
        uint8_t *d=&out.rgba[size_t(y) * w * 4];
        for(int x=0;x < w * 4;++x) {
            uint32_t acc=0;
            for(int i=0;i < t.count;++i) acc+=mid[(size_t(t.first + i) * w) * 4 + x] * uint32_t(wy[k + i]);
            const uint32_t v=(acc + (1u << 19)) >> 20;
            d[x]=uint8_t(v > 255 ? 255 : v);
        }
        k+=t.count;
    }
    return out;
}

}
