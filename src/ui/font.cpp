// SPDX-License-Identifier: GPL-2.0-only
#include "ui/font.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../../third_party/stb/stb_truetype.h"
#pragma GCC diagnostic pop
#include <cmath>

namespace mercury::ui {

struct Font::Impl {
    stbtt_fontinfo info{};
};

Font::Font() : impl_(new Impl) {}
Font::~Font() {delete impl_;}

bool Font::load(const uint8_t *ttf, size_t size) {
    cache_.clear();
    ready_=false;
    if(!ttf || size < 12) return false;
    const int offset=stbtt_GetFontOffsetForIndex(ttf, 0);
    if(offset < 0) return false;
    ready_=stbtt_InitFont(&impl_->info, ttf, offset) != 0;
    return ready_;
}

uint32_t utf8_next(const std::string &s, size_t &i) {
    const auto b=[&](size_t k) {return k < s.size() ? uint8_t(s[k]) : 0u;};
    const unsigned c=b(i);
    if(c < 0x80) {++i;return c;}
    unsigned n=0, cp=0;
    if((c & 0xE0) == 0xC0) {n=1;cp=c & 0x1F;}
    else if((c & 0xF0) == 0xE0) {n=2;cp=c & 0x0F;}
    else if((c & 0xF8) == 0xF0) {n=3;cp=c & 0x07;}
    else {++i;return 0xFFFD;}
    for(unsigned k=1;k <= n;++k) {
        const unsigned cc=b(i + k);
        if((cc & 0xC0) != 0x80) {++i;return 0xFFFD;}
        cp=(cp << 6) | (cc & 0x3F);
    }
    i+=n + 1;
    return cp;
}

int Font::ascent(int size) {
    if(!ready_) return size;
    int asc=0, desc=0, gap=0;
    stbtt_GetFontVMetrics(&impl_->info, &asc, &desc, &gap);
    const float scale=stbtt_ScaleForPixelHeight(&impl_->info, float(size));
    return int(std::lround(asc * scale));
}

const Font::Glyph &Font::glyph(uint32_t cp, int size) {
    const uint64_t key=(uint64_t(size) << 32) | cp;
    auto it=cache_.find(key);
    if(it != cache_.end()) return it->second;
    Glyph g;
    if(ready_) {
        int index=stbtt_FindGlyphIndex(&impl_->info, int(cp));
        if(!index && cp != ' ') index=stbtt_FindGlyphIndex(&impl_->info, '?');
        const float scale=stbtt_ScaleForPixelHeight(&impl_->info, float(size));
        int adv=0, lsb=0;
        stbtt_GetGlyphHMetrics(&impl_->info, index, &adv, &lsb);
        g.advance=int(std::lround(adv * scale));
        int x0, y0, x1, y1;
        stbtt_GetGlyphBitmapBox(&impl_->info, index, scale, scale, &x0, &y0, &x1, &y1);
        g.w=x1 - x0;g.h=y1 - y0;g.xoff=x0;g.yoff=y0;
        if(g.w > 0 && g.h > 0) {
            g.bitmap.resize(size_t(g.w) * g.h);
            stbtt_MakeGlyphBitmap(&impl_->info, g.bitmap.data(), g.w, g.h, g.w, scale, scale, index);
        }
    }
    return cache_.emplace(key, std::move(g)).first->second;
}

int Font::measure(const std::string &text, int size, bool bold) {
    int w=0;
    for(size_t i=0;i < text.size();) w+=glyph(utf8_next(text, i), size).advance + (bold ? 1 : 0);
    return w;
}

int Font::draw(Canvas &c, int x, int y, const std::string &text, int size, Color color, bool bold) {
    const int base=y + ascent(size);
    int pen=x;
    for(size_t i=0;i < text.size();) {
        const Glyph &g=glyph(utf8_next(text, i), size);
        if(!g.bitmap.empty()) {
            c.blend_mask(pen + g.xoff, base + g.yoff, g.bitmap.data(), g.w, g.h, g.w, color);
            if(bold) c.blend_mask(pen + g.xoff + 1, base + g.yoff, g.bitmap.data(), g.w, g.h, g.w, color);
        }
        pen+=g.advance + (bold ? 1 : 0);
    }
    return pen - x;
}

std::string Font::fit(const std::string &text, int size, int max_width) {
    if(measure(text, size) <= max_width) return text;
    const std::string dots="\xE2\x80\xA6";
    const int dw=measure(dots, size);
    std::string out;
    int w=0;
    for(size_t i=0;i < text.size();) {
        const size_t start=i;
        const int a=glyph(utf8_next(text, i), size).advance;
        if(w + a + dw > max_width) break;
        w+=a;out.append(text, start, i - start);
    }
    while(!out.empty() && out.back() == ' ') out.pop_back();
    return out + dots;
}

std::vector<std::string> Font::wrap(const std::string &text, int size, int max_width, int max_lines) {
    std::vector<std::string> lines;
    std::string line, word;
    auto flush_word=[&]() {
        if(word.empty()) return;
        const std::string candidate=line.empty() ? word : line + " " + word;
        if(measure(candidate, size) <= max_width || line.empty()) line=candidate;
        else {lines.push_back(line);line=word;}
        word.clear();
    };
    for(char ch : text) {
        if(ch == ' ') flush_word();
        else word+=ch;
    }
    flush_word();
    if(!line.empty()) lines.push_back(line);
    if(int(lines.size()) > max_lines) {
        std::string rest=lines[max_lines - 1];
        for(size_t k=max_lines;k < lines.size();++k) rest+=" " + lines[k];
        lines.resize(max_lines);
        lines.back()=fit(rest, size, max_width);
    }
    for(auto &l : lines) if(measure(l, size) > max_width) l=fit(l, size, max_width);
    return lines;
}

}
