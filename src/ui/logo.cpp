// SPDX-License-Identifier: GPL-2.0-only
#include "ui/logo.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <vector>

namespace mercury::ui {

namespace {
#include "ui/moon_sprite.inc"

/* grey + alpha per pixel of the moon scaled to size x size (cached) */
const std::vector<uint8_t> &moon_scaled(int size) {
    static std::map<int, std::vector<uint8_t>> cache;
    auto it=cache.find(size);
    if(it != cache.end()) return it->second;
    if(cache.size() > 6) cache.clear();
    std::vector<uint8_t> out(size_t(size) * size * 2, 0);
    constexpr int n=moon_size;
    if(size >= n) {
        /* nearest: the art pixels stay square */
        for(int y=0;y < size;++y)
            for(int x=0;x < size;++x) {
                const uint8_t g=moon_sprite[(y * n / size) * n + x * n / size];
                out[(size_t(y) * size + x) * 2]=g;out[(size_t(y) * size + x) * 2 + 1]=g ? 255 : 0;
            }
    } else {
        /* average a 4x4 grid of samples per pixel */
        for(int y=0;y < size;++y)
            for(int x=0;x < size;++x) {
                unsigned sum=0, cover=0;
                for(int sy=0;sy < 4;++sy)
                    for(int sx=0;sx < 4;++sx) {
                        const int u=((x * 4 + sx) * n) / (size * 4), v=((y * 4 + sy) * n) / (size * 4);
                        const uint8_t g=moon_sprite[v * n + u];
                        if(g) {sum+=g;++cover;}
                    }
                out[(size_t(y) * size + x) * 2]=uint8_t(cover ? sum / cover : 0);
                out[(size_t(y) * size + x) * 2 + 1]=uint8_t(cover * 255 / 16);
            }
    }
    return cache.emplace(size, std::move(out)).first->second;
}

struct Glyph {char c;const char *rows[7];};
/* 5x7 cells ('#' = on); narrower glyphs keep their own width */
constexpr Glyph glyphs[]={
    {'A', {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}},
    {'C', {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."}},
    {'D', {"####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."}},
    {'E', {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}},
    {'F', {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}},
    {'G', {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".###."}},
    {'H', {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'I', {"###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"}},
    {'J', {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}},
    {'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}},
    {'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}},
    {'M', {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"}},
    {'N', {"#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"}},
    {'O', {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'P', {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
    {'Q', {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"}},
    {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}},
    {'S', {".####", "#....", "#....", ".###.", "....#", "....#", "####."}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'U', {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'W', {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."}},
    {'X', {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}},
    {'Y', {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."}},
    {'Z', {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}},
    {'0', {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}},
    {'1', {".#.", "##.", ".#.", ".#.", ".#.", ".#.", "###"}},
    {'2', {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}},
    {'3', {"####.", "....#", "....#", ".###.", "....#", "....#", "####."}},
    {'4', {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}},
    {'5', {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}},
    {'6', {".###.", "#....", "#....", "####.", "#...#", "#...#", ".###."}},
    {'7', {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}},
    {'8', {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}},
    {'9', {".###.", "#...#", "#...#", ".####", "....#", "....#", ".###."}},
    {' ', {"...", "...", "...", "...", "...", "...", "..."}},
    {'.', {"..", "..", "..", "..", "..", "##", "##"}},
    {':', {"..", "##", "##", "..", "##", "##", ".."}},
    {'-', {"....", "....", "....", "####", "....", "....", "...."}},
    {'+', {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}},
    {'/', {"....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#...."}},
    {'(', {"..#", ".#.", "#..", "#..", "#..", ".#.", "..#"}},
    {')', {"#..", ".#.", "..#", "..#", "..#", ".#.", "#.."}},
};

const Glyph *find(char ch) {
    if(ch >= 'a' && ch <= 'z') ch=char(ch - 'a' + 'A');
    for(const auto &g : glyphs) if(g.c == ch) return &g;
    return nullptr;
}

int glyph_width(const Glyph &g) {return int(std::strlen(g.rows[0]));}

int draw_glyphs(Canvas &c, int x, int y, const std::string &text, int unit, Color color) {
    const int x0=x;
    for(const char ch : text) {
        const Glyph *g=find(ch);
        if(!g) continue;
        const int w=glyph_width(*g);
        for(int row=0;row < 7;++row)
            for(int col=0;col < w;++col)
                if(g->rows[row][col] == '#') c.fill(Rect{x + col * unit, y + row * unit, unit, unit}, color);
        x+=(w + 1) * unit;
    }
    return x > x0 ? x - x0 - unit : 0;
}

constexpr Color shadow_color=rgb(0x24272E);
}

int moon_art_size() {return moon_size;}

void draw_moon(Canvas &c, int x, int y, int size, unsigned op, unsigned bright) {
    if(size <= 0) return;
    const std::vector<uint8_t> &m=moon_scaled(size);
    for(int yy=0;yy < size;++yy) {
        const uint8_t *row=&m[size_t(yy) * size * 2];
        for(int xx=0;xx < size;) {
            const uint8_t a=row[xx * 2 + 1];
            if(!a) {++xx;continue;}
            /* runs of equal pixels in one fill */
            int run=1;
            while(xx + run < size && row[(xx + run) * 2] == row[xx * 2] && row[(xx + run) * 2 + 1] == a) ++run;
            const uint8_t g=uint8_t(row[xx * 2] * bright / 255);
            c.fill(Rect{x + xx, y + yy, run, 1}, Color{g, g, uint8_t(std::min(255, g + 3)), uint8_t(a * op / 255)});
            xx+=run;
        }
    }
}

int pixel_text_width(const std::string &text, int unit) {
    int w=0;
    for(const char ch : text) if(const Glyph *g=find(ch)) w+=(glyph_width(*g) + 1) * unit;
    return w ? w - unit : 0;
}

int pixel_text(Canvas &c, int x, int y, const std::string &text, int unit, Color color, bool shadow) {
    if(shadow) draw_glyphs(c, x + unit, y + unit, text, unit, with_alpha(shadow_color, color.a));
    return draw_glyphs(c, x, y, text, unit, color);
}

int wordmark_width(int unit) {return pixel_text_width("MERCURYGX2", unit);}

int draw_wordmark(Canvas &c, int x, int y, int unit, unsigned op) {
    int w=pixel_text(c, x, y, "MERCURY", unit, with_alpha(palette::text, op), true) + unit;
    w+=pixel_text(c, x + w, y, "GX2", unit, with_alpha(palette::mid, op), true);
    return w;
}

void draw_sky(Canvas &c, bool with_moon) {
    const int W=int(c.width()), H=int(c.height());
    c.gradient_v(Rect{0, 0, W, H}, palette::sky, palette::sky_low);
    const int u=std::max(1, (W + 320) / 640);   // 2 on the TV canvas, 1 on the GamePad's
    unsigned seed=0x4D475832u;
    auto next=[&seed]() {seed=seed * 1103515245u + 12345u;return seed >> 8;};
    const int count=W * H / 5200;
    for(int k=0;k < count;++k) {
        const int x=int(next() % unsigned(W)), y=int(next() % unsigned(H));
        const unsigned kind=next() % 100, level=110 + next() % 146;
        const Color col=Color{uint8_t(level), uint8_t(level), uint8_t(std::min(255u, level + 6)), 255};
        if(kind < 72) c.fill(Rect{x, y, u, u}, with_alpha(col, 150));
        else if(kind < 95) c.fill(Rect{x, y, 2 * u, 2 * u}, col);
        else { /* a twinkle: centre and four arms */
            c.fill(Rect{x, y, u, u}, palette::white);
            c.fill(Rect{x - u, y, u, u}, with_alpha(col, 170));c.fill(Rect{x + u, y, u, u}, with_alpha(col, 170));
            c.fill(Rect{x, y - u, u, u}, with_alpha(col, 170));c.fill(Rect{x, y + u, u, u}, with_alpha(col, 170));
            c.fill(Rect{x - 2 * u, y, u, u}, with_alpha(col, 70));c.fill(Rect{x + 2 * u, y, u, u}, with_alpha(col, 70));
            c.fill(Rect{x, y - 2 * u, u, u}, with_alpha(col, 70));c.fill(Rect{x, y + 2 * u, u, u}, with_alpha(col, 70));
        }
    }
    if(with_moon) {
        const int scale=std::max(2, W * 6 / 1280), size=moon_size * scale;
        draw_moon(c, W - size * 7 / 10, H - size * 11 / 20, size, 255, 64);
    }
}

}
