// SPDX-License-Identifier: GPL-2.0-only
/* Renders the WUHB icon and launch images with the menu's own drawing code
 * (src/ui/logo.cpp), so the icon and the menu are the same identity.
 * Host tool, used by tools/make_icon.py:
 *   make_icon <bold.ttf> <out-dir>  ->  icon.ppm (1024x1024), tv.ppm (1280x720), drc.ppm (854x480)
 * The font only draws the "MercuryGX2" wordmark of the launch images. */
#include "ui/canvas.h"
#include "ui/font.h"
#include "ui/logo.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace mercury::ui;

static bool write_ppm(const Canvas &c, const std::string &path) {
    FILE *f=std::fopen(path.c_str(), "wb");
    if(!f) return false;
    std::fprintf(f, "P6\n%u %u\n255\n", c.width(), c.height());
    const uint8_t *p=c.pixels();
    for(unsigned i=0;i < c.width() * c.height();++i) std::fwrite(p + i * 4, 1, 3, f);
    return std::fclose(f) == 0;
}

static void stars(Canvas &c, unsigned count, float scale) {
    unsigned seed=12345;
    for(unsigned k=0;k < count;++k) {
        seed=seed * 1103515245u + 12345u;const int x=int((seed >> 8) % unsigned(c.width()));
        seed=seed * 1103515245u + 12345u;const int y=int((seed >> 8) % unsigned(c.height()));
        seed=seed * 1103515245u + 12345u;
        c.disc(float(x), float(y), (0.6f + float((seed >> 8) % 100) / 90.f) * scale, with_alpha(rgb(0xEEF2FF), 40 + (seed >> 16) % 90));
    }
}

static void launch(Canvas &c, Font &font, float s) {
    c.gradient_v(Rect{0, 0, int(c.width()), int(c.height())}, background_top(), background_bottom());
    stars(c, 160, s);
    const int size=int(220 * s);
    draw_logo(c, int(c.width()) / 2 - size / 2, int(150 * s), size);
    const int px=int(72 * s);
    const int w=font.measure("Mercury", px, true) + font.measure("GX2", px, true);
    int x=(int(c.width()) - w) / 2;
    x+=font.draw(c, x, int(430 * s), "Mercury", px, rgb(0xEEF2FF), true);
    font.draw(c, x, int(430 * s), "GX2", px, rgb(0x4C8DFF), true);
}

int main(int argc, char **argv) {
    if(argc != 3) {std::fprintf(stderr, "usage: make_icon <bold.ttf> <out-dir>\n");return 2;}
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<uint8_t> ttf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Font font;
    if(ttf.empty() || !font.load(ttf.data(), ttf.size())) {std::fprintf(stderr, "font load failed\n");return 1;}
    const std::string out=argv[2];
    /* icon: the logo alone on the menu background, the ring nearly edge to edge */
    Canvas icon(1024, 1024);
    icon.gradient_v(Rect{0, 0, 1024, 1024}, background_top(), background_bottom());
    stars(icon, 40, 3.0f);
    const int size=740;
    draw_logo(icon, (1024 - size) / 2, (1024 - size) / 2, size);
    Canvas tv(1280, 720), drc(854, 480);
    launch(tv, font, 1.0f);
    launch(drc, font, 854.0f / 1280.0f);
    return write_ppm(icon, out + "/icon.ppm") && write_ppm(tv, out + "/tv.ppm") && write_ppm(drc, out + "/drc.ppm") ? 0 : 1;
}
