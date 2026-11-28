// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 user interface: TrueType text (stb_truetype). On the Wii U the
 * font is the system's own shared font (nothing is shipped); the PC previews
 * load a font file. Glyph bitmaps are cached per size. */
#pragma once
#include "ui/canvas.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace mercury::ui {

class Font {
public:
    Font();
    ~Font();
    Font(const Font &)=delete;
    Font &operator=(const Font &)=delete;
    // The data must stay valid while the font is used (not copied).
    bool load(const uint8_t *ttf, size_t size);
    bool ready() const {return ready_;}
    // Width in pixels of UTF-8 text at a pixel size (line height).
    int measure(const std::string &text, int size, bool bold=false);
    // Draws with the baseline at y + ascent; returns the advance.
    int draw(Canvas &c, int x, int y, const std::string &text, int size, Color color, bool bold=false);
    // Text cut with "…" to fit max_width.
    std::string fit(const std::string &text, int size, int max_width);
    // Word wrap into at most max_lines lines (the last one fitted with "…").
    std::vector<std::string> wrap(const std::string &text, int size, int max_width, int max_lines);
    int ascent(int size);

private:
    struct Glyph {int w=0, h=0, xoff=0, yoff=0, advance=0; std::vector<uint8_t> bitmap;};
    const Glyph &glyph(uint32_t codepoint, int size);
    struct Impl;
    Impl *impl_;
    bool ready_=false;
    std::unordered_map<uint64_t, Glyph> cache_;
};

// Next code point of UTF-8 text (invalid bytes become U+FFFD).
uint32_t utf8_next(const std::string &s, size_t &i);

}
