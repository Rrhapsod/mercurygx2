// SPDX-License-Identifier: GPL-2.0-only
#include "ui/canvas.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace mercury::ui {

Color mix(Color a, Color b, unsigned t) {
    if(t > 255) t=255;
    auto m=[t](uint8_t x, uint8_t y){return uint8_t((x * (255 - t) + y * t + 127) / 255);};
    return Color{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

Canvas::Canvas(unsigned width, unsigned height)
    : width_(width), height_(height), pixels_(size_t(width) * height * 4, 0) {
    unclip();
}

void Canvas::clip(Rect r) {
    Rect full{0, 0, int(width_), int(height_)};
    const int x0=std::max(r.x, full.x), y0=std::max(r.y, full.y);
    const int x1=std::min(r.x + r.w, full.w), y1=std::min(r.y + r.h, full.h);
    clip_=Rect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}
void Canvas::unclip() {clip_=Rect{0, 0, int(width_), int(height_)};}

bool Canvas::clipped(Rect &r) const {
    const int x0=std::max(r.x, clip_.x), y0=std::max(r.y, clip_.y);
    const int x1=std::min(r.x + r.w, clip_.x + clip_.w), y1=std::min(r.y + r.h, clip_.y + clip_.h);
    if(x1 <= x0 || y1 <= y0) return false;
    r=Rect{x0, y0, x1 - x0, y1 - y0};
    return true;
}

namespace {
/* x / 255 for 0 <= x <= 65534 (exact), without a division (0.3.1: the menu
 * blends every pixel; integer division is slow on the Espresso) */
inline unsigned div255(unsigned x) {return (x + 1 + (x >> 8)) >> 8;}
}

inline void Canvas::blend(int x, int y, Color c, unsigned coverage) {
    const unsigned a=coverage >= 255 ? c.a : div255(c.a * coverage + 127);
    if(!a) return;
    uint8_t *p=&pixels_[(size_t(y) * width_ + x) * 4];
    if(a >= 255) {p[0]=c.r;p[1]=c.g;p[2]=c.b;p[3]=255;return;}
    const unsigned ia=255 - a;
    p[0]=uint8_t(div255(c.r * a + p[0] * ia + 127));
    p[1]=uint8_t(div255(c.g * a + p[1] * ia + 127));
    p[2]=uint8_t(div255(c.b * a + p[2] * ia + 127));
    p[3]=255;
}

void Canvas::clear(Color c) {
    for(size_t i=0;i < pixels_.size();i += 4) {pixels_[i]=c.r;pixels_[i + 1]=c.g;pixels_[i + 2]=c.b;pixels_[i + 3]=255;}
}

void Canvas::gradient_v(Rect r, Color top, Color bottom) {
    const Rect full=r;
    if(!clipped(r)) return;
    for(int y=r.y;y < r.y + r.h;++y) {
        const unsigned t=full.h > 1 ? unsigned((y - full.y) * 255 / (full.h - 1)) : 0;
        const Color c=mix(top, bottom, t);
        for(int x=r.x;x < r.x + r.w;++x) blend(x, y, c, 255);
    }
}

void Canvas::fill(Rect r, Color c) {
    if(!c.a || !clipped(r)) return;
    const unsigned a=c.a, ia=255 - a;
    const unsigned cr=c.r * a + 127, cg=c.g * a + 127, cb=c.b * a + 127;
    for(int y=r.y;y < r.y + r.h;++y) {
        uint8_t *p=&pixels_[(size_t(y) * width_ + r.x) * 4];
        if(a == 255) {
            for(int x=0;x < r.w;++x, p+=4) {p[0]=c.r;p[1]=c.g;p[2]=c.b;p[3]=255;}
        } else {
            for(int x=0;x < r.w;++x, p+=4) {
                p[0]=uint8_t(div255(cr + p[0] * ia));
                p[1]=uint8_t(div255(cg + p[1] * ia));
                p[2]=uint8_t(div255(cb + p[2] * ia));
                p[3]=255;
            }
        }
    }
}

namespace {
/* Coverage of pixel (x, y) by a rounded rectangle r with corner radius rad. */
inline unsigned round_coverage(const Rect &r, int rad, int x, int y) {
    const float px=x + 0.5f, py=y + 0.5f;
    float cx, cy;
    if(px < r.x + rad) cx=float(r.x + rad);
    else if(px > r.x + r.w - rad) cx=float(r.x + r.w - rad);
    else return 255;
    if(py < r.y + rad) cy=float(r.y + rad);
    else if(py > r.y + r.h - rad) cy=float(r.y + r.h - rad);
    else return 255;
    const float d=std::sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy));
    const float cov=rad - d + 0.5f;
    return cov <= 0 ? 0 : cov >= 1 ? 255 : unsigned(cov * 255);
}
}

void Canvas::fill_round(Rect r, int radius, Color c) {
    const Rect full=r;
    radius=std::min(radius, std::min(full.w, full.h) / 2);
    if(!clipped(r)) return;
    for(int y=r.y;y < r.y + r.h;++y) {
        const bool edge_row=y < full.y + radius || y >= full.y + full.h - radius;
        for(int x=r.x;x < r.x + r.w;++x) {
            if(edge_row && (x < full.x + radius || x >= full.x + full.w - radius)) blend(x, y, c, round_coverage(full, radius, x, y));
            else blend(x, y, c, 255);
        }
    }
}

void Canvas::stroke_round(Rect r, int radius, int thickness, Color c) {
    const Rect outer=r;
    const Rect inner{r.x + thickness, r.y + thickness, r.w - 2 * thickness, r.h - 2 * thickness};
    radius=std::min(radius, std::min(outer.w, outer.h) / 2);
    const int iradius=std::max(0, radius - thickness);
    if(!clipped(r)) return;
    for(int y=r.y;y < r.y + r.h;++y)
        for(int x=r.x;x < r.x + r.w;++x) {
            const unsigned o=round_coverage(outer, radius, x, y);
            unsigned i=0;
            if(inner.w > 0 && inner.h > 0 && inner.contains(x, y)) i=round_coverage(inner, iradius, x, y);
            if(o > i) blend(x, y, c, o - i);
        }
}

void Canvas::fill_pixel(Rect r, int u, Color c) {
    u=std::max(1, std::min(u, std::min(r.w, r.h) / 4));
    fill(Rect{r.x + 2 * u, r.y, r.w - 4 * u, u}, c);
    fill(Rect{r.x + u, r.y + u, r.w - 2 * u, u}, c);
    fill(Rect{r.x, r.y + 2 * u, r.w, r.h - 4 * u}, c);
    fill(Rect{r.x + u, r.y + r.h - 2 * u, r.w - 2 * u, u}, c);
    fill(Rect{r.x + 2 * u, r.y + r.h - u, r.w - 4 * u, u}, c);
}

void Canvas::stroke_pixel(Rect r, int u, Color c) {
    u=std::max(1, std::min(u, std::min(r.w, r.h) / 4));
    fill(Rect{r.x + 2 * u, r.y, r.w - 4 * u, u}, c);                 // top
    fill(Rect{r.x + 2 * u, r.y + r.h - u, r.w - 4 * u, u}, c);       // bottom
    fill(Rect{r.x, r.y + 2 * u, u, r.h - 4 * u}, c);                 // left
    fill(Rect{r.x + r.w - u, r.y + 2 * u, u, r.h - 4 * u}, c);       // right
    for(const int x : {r.x + u, r.x + r.w - 2 * u})                  // corner steps
        for(const int y : {r.y + u, r.y + r.h - 2 * u}) fill(Rect{x, y, u, u}, c);
}

void Canvas::shadow(Rect r, int radius, int spread, unsigned alpha) {
    for(int i=spread;i >= 1;--i) {
        const unsigned a=alpha * (spread - i + 1) / (spread * (spread + 1) / 2 + 1);
        fill_round(Rect{r.x - i, r.y - i + spread / 2, r.w + 2 * i, r.h + 2 * i}, radius + i, Color{0, 0, 0, uint8_t(a)});
    }
}

void Canvas::ring(float cx, float cy, float rx, float ry, float thickness, Color c) {
    const float pad=thickness + 2;
    Rect box{int(cx - rx - pad), int(cy - ry - pad), int(2 * (rx + pad)) + 1, int(2 * (ry + pad)) + 1};
    if(!clipped(box)) return;
    for(int y=box.y;y < box.y + box.h;++y) {
        const float dy=y + 0.5f - cy;
        for(int x=box.x;x < box.x + box.w;++x) {
            const float dx=x + 0.5f - cx;
            const float f=dx * dx / (rx * rx) + dy * dy / (ry * ry) - 1;
            const float gx=2 * dx / (rx * rx), gy=2 * dy / (ry * ry);
            const float g=std::sqrt(gx * gx + gy * gy);
            if(g <= 0) continue;
            const float dist=std::fabs(f / g);
            const float cov=thickness * 0.5f - dist + 0.5f;
            if(cov > 0) blend(x, y, c, cov >= 1 ? 255 : unsigned(cov * 255));
        }
    }
}

void Canvas::disc(float cx, float cy, float radius, Color c) {
    Rect box{int(cx - radius - 1), int(cy - radius - 1), int(2 * radius) + 3, int(2 * radius) + 3};
    if(!clipped(box)) return;
    for(int y=box.y;y < box.y + box.h;++y)
        for(int x=box.x;x < box.x + box.w;++x) {
            const float dx=x + 0.5f - cx, dy=y + 0.5f - cy;
            const float cov=radius - std::sqrt(dx * dx + dy * dy) + 0.5f;
            if(cov > 0) blend(x, y, c, cov >= 1 ? 255 : unsigned(cov * 255));
        }
}

void Canvas::blend_mask(int x, int y, const uint8_t *mask, int w, int h, int stride, Color c) {
    Rect r{x, y, w, h};
    if(!clipped(r)) return;
    for(int yy=r.y;yy < r.y + r.h;++yy) {
        const uint8_t *row=mask + size_t(yy - y) * stride;
        for(int xx=r.x;xx < r.x + r.w;++xx) {
            const unsigned m=row[xx - x];
            if(m) blend(xx, yy, c, m);
        }
    }
}

/* 0.3.1: bilinear scaling in 16.16 fixed point, opaque pixels stored
 * directly (menu animations: a cover drawn at a new size every frame) */
void Canvas::draw_image_scaled(Rect dst, const uint8_t *rgba, int w, int h) {
    if(!rgba || w <= 0 || h <= 0 || dst.w <= 0 || dst.h <= 0) return;
    const Rect full=dst;
    if(!clipped(dst)) return;
    const int32_t sx_step=int32_t((int64_t(w) << 16) / full.w), sy_step=int32_t((int64_t(h) << 16) / full.h);
    const int32_t sx0=sx_step / 2 - 0x8000, sy0=sy_step / 2 - 0x8000;
    for(int y=dst.y;y < dst.y + dst.h;++y) {
        int32_t sy=sy0 + (y - full.y) * sy_step;
        if(sy < 0) sy=0;
        int y0=sy >> 16;
        if(y0 > h - 1) y0=h - 1;
        const int y1=y0 + 1 < h ? y0 + 1 : h - 1;
        const unsigned fy=unsigned(sy >> 8) & 0xFF;
        const uint8_t *r0=rgba + size_t(y0) * w * 4, *r1=rgba + size_t(y1) * w * 4;
        uint8_t *p=&pixels_[(size_t(y) * width_ + dst.x) * 4];
        int32_t sx=sx0 + (dst.x - full.x) * sx_step;
        for(int x=0;x < dst.w;++x, p+=4, sx+=sx_step) {
            const int32_t cx=sx < 0 ? 0 : sx;
            int x0=cx >> 16;
            if(x0 > w - 1) x0=w - 1;
            const int x1=x0 + 1 < w ? x0 + 1 : w - 1;
            const unsigned fx=unsigned(cx >> 8) & 0xFF;
            const uint8_t *a=r0 + x0 * 4, *b=r0 + x1 * 4, *c2=r1 + x0 * 4, *d=r1 + x1 * 4;
            uint8_t v[4];
            for(int k=0;k < 4;++k) {
                const unsigned top=a[k] * (256 - fx) + b[k] * fx, bot=c2[k] * (256 - fx) + d[k] * fx;
                v[k]=uint8_t((top * (256 - fy) + bot * fy + 32768) >> 16);
            }
            if(v[3] == 255) {p[0]=v[0];p[1]=v[1];p[2]=v[2];p[3]=255;}
            else if(v[3]) {
                const unsigned al=v[3], ia=255 - al;
                p[0]=uint8_t(div255(v[0] * al + p[0] * ia + 127));
                p[1]=uint8_t(div255(v[1] * al + p[1] * ia + 127));
                p[2]=uint8_t(div255(v[2] * al + p[2] * ia + 127));
                p[3]=255;
            }
        }
    }
}

void Canvas::draw_image(Rect dst, const uint8_t *rgba, int w, int h, unsigned opacity, int radius) {
    if(!rgba || w <= 0 || h <= 0 || dst.w <= 0 || dst.h <= 0) return;
    const Rect full=dst;
    radius=std::min(radius, std::min(full.w, full.h) / 2);
    if(!clipped(dst)) return;
    const bool same=full.w == w && full.h == h;
    for(int y=dst.y;y < dst.y + dst.h;++y) {
        for(int x=dst.x;x < dst.x + dst.w;++x) {
            Color c;
            if(same) {
                const uint8_t *s=rgba + (size_t(y - full.y) * w + (x - full.x)) * 4;
                if(s[3] == 255 && opacity >= 255 && !radius) { /* 0.3.1: opaque copy */
                    uint8_t *p=&pixels_[(size_t(y) * width_ + x) * 4];
                    p[0]=s[0];p[1]=s[1];p[2]=s[2];p[3]=255;
                    continue;
                }
                c=Color{s[0], s[1], s[2], s[3]};
            } else {
                /* bilinear */
                const float sx=((x - full.x) + 0.5f) * w / full.w - 0.5f;
                const float sy=((y - full.y) + 0.5f) * h / full.h - 0.5f;
                const int x0=std::clamp(int(std::floor(sx)), 0, w - 1), y0=std::clamp(int(std::floor(sy)), 0, h - 1);
                const int x1=std::min(x0 + 1, w - 1), y1=std::min(y0 + 1, h - 1);
                const float fx=std::clamp(sx - x0, 0.f, 1.f), fy=std::clamp(sy - y0, 0.f, 1.f);
                const uint8_t *p00=rgba + (size_t(y0) * w + x0) * 4, *p10=rgba + (size_t(y0) * w + x1) * 4;
                const uint8_t *p01=rgba + (size_t(y1) * w + x0) * 4, *p11=rgba + (size_t(y1) * w + x1) * 4;
                uint8_t v[4];
                for(int k=0;k < 4;++k) {
                    const float top=p00[k] + (p10[k] - p00[k]) * fx, bot=p01[k] + (p11[k] - p01[k]) * fx;
                    v[k]=uint8_t(top + (bot - top) * fy + 0.5f);
                }
                c=Color{v[0], v[1], v[2], v[3]};
            }
            unsigned cov=255;
            if(radius) cov=round_coverage(full, radius, x, y);
            if(opacity < 255) c.a=uint8_t(div255(c.a * opacity + 127));
            blend(x, y, c, cov);
        }
    }
}

}
