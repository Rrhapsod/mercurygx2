// SPDX-License-Identifier: GPL-2.0-only
/* 0.4.1: which Wii U button presses each Saturn button. Shared by the menu
 * (Controls screen, settings.cfg) and the game input (saturn_pad.h); no
 * platform headers. The D-pad and the left stick are not remapped. */
#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace mercury::ui {

/* Wii U buttons a Saturn button can take. P_MINUS is only the Start of the
 * builds without the menu (where - is the Saturn Start); the menu offers
 * P_NONE..P_PLUS. */
enum PadSource : uint8_t {P_NONE, P_A, P_B, P_X, P_Y, P_L, P_R, P_ZL, P_ZR, P_PLUS, P_MINUS};
constexpr unsigned pad_menu_sources=P_PLUS + 1;

struct SaturnButton {
    const char *name;   // shown in the menu
    const char *key;    // settings.cfg key
    unsigned bit;       // bit in the Saturn pad word (mercury_saturn_frame)
};
constexpr unsigned saturn_button_count=9;
inline constexpr SaturnButton saturn_buttons[saturn_button_count]={
    {"A", "pad_a", 7}, {"B", "pad_b", 8}, {"C", "pad_c", 9},
    {"X", "pad_x", 10}, {"Y", "pad_y", 11}, {"Z", "pad_z", 12},
    {"L", "pad_l", 5}, {"R", "pad_r", 4}, {"Start", "pad_start", 6}};

using PadMap=std::array<uint8_t, saturn_button_count>;
/* The mapping of 0.4.0 and before. */
inline constexpr PadMap default_pad_map={P_A, P_B, P_ZR, P_X, P_Y, P_ZL, P_L, P_R, P_PLUS};

inline const char *pad_source_name(unsigned s) {
    static const char *const names[]={"—", "A", "B", "X", "Y", "L", "R", "ZL", "ZR", "+", "-"};
    return s <= P_MINUS ? names[s] : names[0];
}
/* settings.cfg value -> source; P_MINUS + 1 when unknown */
inline unsigned pad_source_parse(const char *v) {
    static const char *const keys[]={"none", "A", "B", "X", "Y", "L", "R", "ZL", "ZR", "PLUS"};
    for(unsigned s=0;s < pad_menu_sources;++s) if(std::strcmp(v, keys[s]) == 0) return s;
    return P_MINUS + 1;
}
inline const char *pad_source_key(unsigned s) {
    static const char *const keys[]={"none", "A", "B", "X", "Y", "L", "R", "ZL", "ZR", "PLUS"};
    return s < pad_menu_sources ? keys[s] : keys[0];
}
/* Gives Saturn button k the source s. Another Saturn button that had s gets
 * k's old source, so no Wii U button presses two Saturn buttons. */
inline void pad_map_assign(PadMap &m, unsigned k, unsigned s) {
    if(k >= saturn_button_count || s >= pad_menu_sources) return;
    if(s != P_NONE)
        for(unsigned j=0;j < saturn_button_count;++j)
            if(j != k && m[j] == s) m[j]=m[k];
    m[k]=uint8_t(s);
}

}
