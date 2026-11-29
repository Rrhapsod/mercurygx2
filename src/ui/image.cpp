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

Image fit_resize(const Image &src, int max_w, int max_h) {
    Image out;
    if(src.empty() || max_w <= 0 || max_h <= 0) return out;
    const double s=std::min(double(max_w) / src.w, double(max_h) / src.h);
    const int w=std::max(1, int(src.w * s + 0.5)), h=std::max(1, int(src.h * s + 0.5));
    out.w=w;out.h=h;out.rgba.resize(size_t(w) * h * 4);
    const double fx=double(src.w) / w, fy=double(src.h) / h;
    for(int y=0;y < h;++y) {
        const double y0=y * fy, y1=y0 + fy;
        for(int x=0;x < w;++x) {
            const double x0=x * fx, x1=x0 + fx;
            double acc[4]={0, 0, 0, 0}, total=0;
            if(fx <= 1 && fy <= 1) {
                /* enlarging: bilinear */
                const double sx=(x + 0.5) * fx - 0.5, sy=(y + 0.5) * fy - 0.5;
                const int ix=std::clamp(int(std::floor(sx)), 0, src.w - 1), iy=std::clamp(int(std::floor(sy)), 0, src.h - 1);
                const int jx=std::min(ix + 1, src.w - 1), jy=std::min(iy + 1, src.h - 1);
                const double ax=std::clamp(sx - ix, 0.0, 1.0), ay=std::clamp(sy - iy, 0.0, 1.0);
                const int xs[4]={ix, jx, ix, jx}, ys[4]={iy, iy, jy, jy};
                const double ws[4]={(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
                for(int k=0;k < 4;++k) {
                    const uint8_t *p=&src.rgba[(size_t(ys[k]) * src.w + xs[k]) * 4];
                    for(int ch=0;ch < 4;++ch) acc[ch]+=p[ch] * ws[k];
                }
                total=1;
            } else {
                /* shrinking: average the source area under the pixel */
                for(int sy=int(y0);sy < std::min(src.h, int(std::ceil(y1)));++sy) {
                    const double wy=std::min(y1, sy + 1.0) - std::max(y0, double(sy));
                    for(int sx=int(x0);sx < std::min(src.w, int(std::ceil(x1)));++sx) {
                        const double wgt=wy * (std::min(x1, sx + 1.0) - std::max(x0, double(sx)));
                        const uint8_t *p=&src.rgba[(size_t(sy) * src.w + sx) * 4];
                        for(int ch=0;ch < 4;++ch) acc[ch]+=p[ch] * wgt;
                        total+=wgt;
                    }
                }
            }
            uint8_t *d=&out.rgba[(size_t(y) * w + x) * 4];
            for(int ch=0;ch < 4;++ch) d[ch]=uint8_t(std::clamp(acc[ch] / (total > 0 ? total : 1) + 0.5, 0.0, 255.0));
        }
    }
    return out;
}

}
