// SPDX-License-Identifier: GPL-2.0-only
/* Renders the WUHB launch images with the menu's own drawing code
 * (src/ui/logo.cpp): the night sky, the pixel moon of the icon and the
 * pixel wordmark. Host tool, used by tools/make_icon.py:
 *   make_icon <out-dir>  ->  tv.ppm (1280x720), drc.ppm (854x480) */
#include "ui/canvas.h"
#include "ui/logo.h"
#include <cstdio>
#include <string>

using namespace mercury::ui;

static bool write_ppm(const Canvas &c, const std::string &path) {
    FILE *f=std::fopen(path.c_str(), "wb");
    if(!f) return false;
    std::fprintf(f, "P6\n%u %u\n255\n", c.width(), c.height());
    const uint8_t *p=c.pixels();
    for(unsigned i=0;i < c.width() * c.height();++i) std::fwrite(p + i * 4, 1, 3, f);
    return std::fclose(f) == 0;
}

/* the splash screen of the menu: moon, wordmark */
static void launch(Canvas &c, int moon_scale, int unit) {
    const int W=int(c.width()), H=int(c.height());
    draw_sky(c, false);
    const int size=moon_art_size() * moon_scale, ww=wordmark_width(unit);
    const int top=(H - size - unit * 12 - unit * 8) / 2;
    draw_moon(c, (W - size) / 2, top, size);
    draw_wordmark(c, (W - ww) / 2, top + size + unit * 12, unit);
}

int main(int argc, char **argv) {
    if(argc != 2) {std::fprintf(stderr, "usage: make_icon <out-dir>\n");return 2;}
    const std::string out=argv[1];
    Canvas tv(1280, 720), drc(854, 480);
    launch(tv, 4, 8);
    launch(drc, 3, 5);
    return write_ppm(tv, out + "/tv.ppm") && write_ppm(drc, out + "/drc.ppm") ? 0 : 1;
}
