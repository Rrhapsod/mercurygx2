// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 identity (0.3.0): the pixel-art moon of the icon, a pixel font
 * for the wordmark and titles, and the night-sky background. Used by the
 * menu and by tools/make_icon.cpp for the launch images, so all match. */
#pragma once
#include "ui/canvas.h"
#include <string>

namespace mercury::ui {

// Palette: near-black sky, greys of the moon, white highlights.
namespace palette {
constexpr Color sky=rgb(0x08090C), sky_low=rgb(0x040507);
constexpr Color text=rgb(0xF2F2F2), dim=rgb(0x8E929B), faint=rgb(0x50545C), mid=rgb(0xC4C7CD);
constexpr Color panel=rgb(0x0F1116, 238), panel_hi=rgb(0x1D2027), line=rgb(0x2A2E37), white=rgb(0xFFFFFF);
}

// The moon in a size x size box at (x, y): a multiple of 79 stays pixel-sharp,
// smaller sizes are averaged. brightness 255 = as in the icon.
void draw_moon(Canvas &c, int x, int y, int size, unsigned opacity=255, unsigned brightness=255);
int moon_art_size();

// Pixel font (5x7 cells): A-Z, 0-9, space and . : - / ( ) +; lower case is
// drawn as upper case. unit = screen pixels per font pixel. Returns the width.
int pixel_text(Canvas &c, int x, int y, const std::string &text, int unit, Color color, bool shadow=false);
int pixel_text_width(const std::string &text, int unit);
// "MERCURY" + "GX2" wordmark (7 font pixels high, 1 more for the shadow).
int draw_wordmark(Canvas &c, int x, int y, int unit, unsigned opacity=255);
int wordmark_width(int unit);

// Night sky with pixel stars over the whole canvas; with_moon adds a large,
// dim moon low on the right.
void draw_sky(Canvas &c, bool with_moon);

}
