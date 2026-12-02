// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 user interface: CPU drawing surface. Pixels are 4 bytes R,G,B,A
 * in memory on every host (the GX2 UNORM_R8_G8_B8_A8 layout), so the same
 * buffer is a texture on the Wii U and an image file in the PC previews. */
#pragma once
#include <cstdint>
#include <vector>

namespace mercury::ui {

struct Color {
    uint8_t r=0, g=0, b=0, a=255;
};
constexpr Color rgb(uint32_t v, uint8_t a=255) {
    return Color{uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v), a};
}
inline Color with_alpha(Color c, unsigned a) {c.a=uint8_t(a > 255 ? 255 : a);return c;}
Color mix(Color a, Color b, unsigned t255);

struct Rect {
    int x=0, y=0, w=0, h=0;
    bool contains(int px, int py) const {return px >= x && py >= y && px < x + w && py < y + h;}
};

class Canvas {
public:
    Canvas(unsigned width, unsigned height);
    unsigned width() const {return width_;}
    unsigned height() const {return height_;}
    uint8_t *pixels() {return pixels_.data();}
    const uint8_t *pixels() const {return pixels_.data();}

    void clip(Rect r);   // drawing is limited to r (and the canvas)
    void unclip();
    void clear(Color c);
    void gradient_v(Rect r, Color top, Color bottom);
    void fill(Rect r, Color c);
    void fill_round(Rect r, int radius, Color c);
    void stroke_round(Rect r, int radius, int thickness, Color c);
    // 0.3.0 pixel-art style: rectangle with stepped corners (two steps of
    // unit pixels), filled or outlined with a border one unit thick.
    void fill_pixel(Rect r, int unit, Color c);
    void stroke_pixel(Rect r, int unit, Color c);
    // Soft drop shadow under a rounded rectangle.
    void shadow(Rect r, int radius, int spread, unsigned alpha);
    // Ellipse ring (center, radii, thickness), antialiased.
    void ring(float cx, float cy, float rx, float ry, float thickness, Color c);
    void disc(float cx, float cy, float radius, Color c);
    // 8-bit coverage mask (w x h) tinted with c at (x, y).
    void blend_mask(int x, int y, const uint8_t *mask, int w, int h, int stride, Color c);
    // RGBA image scaled (bilinear) into dst, with an overall opacity.
    void draw_image(Rect dst, const uint8_t *rgba, int w, int h, unsigned opacity=255, int radius=0);
    // 0.3.1: fast bilinear scaling (fixed point) for animations.
    void draw_image_scaled(Rect dst, const uint8_t *rgba, int w, int h);

private:
    unsigned width_, height_;
    std::vector<uint8_t> pixels_;
    Rect clip_;
    void blend(int x, int y, Color c, unsigned coverage);
    bool clipped(Rect &r) const;
};

}
