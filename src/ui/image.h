// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 user interface: PNG/JPEG images (stb_image), kept as RGBA. */
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace mercury::ui {

struct Image {
    int w=0, h=0;
    std::vector<uint8_t> rgba;
    bool empty() const {return rgba.empty();}
};

// Loads a PNG or JPEG file; false (and an empty image) when it cannot.
bool load_image(const std::string &path, Image &out);
// 0.3.0: resized copy that fits inside max_w x max_h keeping the aspect
// (no crop); pixels are averaged over their area when shrinking.
Image fit_resize(const Image &src, int max_w, int max_h);

// The reason of the last failed load of an existing file (diagnostics).
const std::string &image_last_error();

}
