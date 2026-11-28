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

Image cover_resize(const Image &src, int w, int h) {
    Image out;
    if(src.empty() || w <= 0 || h <= 0) return out;
    out.w=w;out.h=h;out.rgba.resize(size_t(w) * h * 4);
    /* scale so the image covers w x h, then crop the center */
    const float s=std::max(float(w) / src.w, float(h) / src.h);
    const float ox=(src.w * s - w) / 2, oy=(src.h * s - h) / 2;
    for(int y=0;y < h;++y)
        for(int x=0;x < w;++x) {
            const float sx=(x + ox + 0.5f) / s - 0.5f, sy=(y + oy + 0.5f) / s - 0.5f;
            const int x0=std::clamp(int(std::floor(sx)), 0, src.w - 1), y0=std::clamp(int(std::floor(sy)), 0, src.h - 1);
            const int x1=std::min(x0 + 1, src.w - 1), y1=std::min(y0 + 1, src.h - 1);
            const float fx=std::clamp(sx - x0, 0.f, 1.f), fy=std::clamp(sy - y0, 0.f, 1.f);
            const uint8_t *p00=&src.rgba[(size_t(y0) * src.w + x0) * 4], *p10=&src.rgba[(size_t(y0) * src.w + x1) * 4];
            const uint8_t *p01=&src.rgba[(size_t(y1) * src.w + x0) * 4], *p11=&src.rgba[(size_t(y1) * src.w + x1) * 4];
            uint8_t *d=&out.rgba[(size_t(y) * w + x) * 4];
            for(int k=0;k < 4;++k) {
                const float top=p00[k] + (p10[k] - p00[k]) * fx, bot=p01[k] + (p11[k] - p01[k]) * fx;
                d[k]=uint8_t(top + (bot - top) * fy + 0.5f);
            }
        }
    return out;
}

}
