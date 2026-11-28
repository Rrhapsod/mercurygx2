// SPDX-License-Identifier: GPL-2.0-only
#include "ui/logo.h"

namespace mercury::ui {

void draw_logo(Canvas &c, int x, int y, int size, unsigned op) {
    /* ringed planet: back half of the ring, planet, front half */
    const Color c_accent=rgb(0x4C8DFF), c_ring=rgb(0xF5A524);
    const float cx=float(x) + size * 0.5f, cy=float(y) + size * 0.5f, r=size * 0.30f;
    const Color ring=with_alpha(c_ring, 230 * op / 255), planet=with_alpha(c_accent, 255 * op / 255);
    c.clip(Rect{x - size, y - size, size * 3, int(cy) - (y - size)});
    c.ring(cx, cy, size * 0.62f, size * 0.17f, size * 0.06f, ring);
    c.unclip();
    c.disc(cx, cy, r, planet);
    c.disc(cx - r * 0.25f, cy - r * 0.25f, r * 0.55f, with_alpha(rgb(0x8FB6FF), 90 * op / 255));
    c.clip(Rect{x - size, int(cy), size * 3, size * 2});
    c.ring(cx, cy, size * 0.62f, size * 0.17f, size * 0.06f, ring);
    c.unclip();
}

Color background_top() {return rgb(0x0B1638);}
Color background_bottom() {return rgb(0x03050D);}

}
