// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "platform/wiiu/input.h"
#include "core/integration/saturn_core.h"
#include "ui/pad_map.h"
#include <cmath>
#include <vpad/input.h>
#include <padscore/wpad.h>
namespace mercury {
/* 0.4.1: the left stick of the GamePad or of the first Pro Controller,
 * whichever is pushed further. */
inline void pad_stick(const mercury::Input &in,float &x,float &y) {
    x=in.gamepad_lx;y=in.gamepad_ly;
    if(in.pro_lx[0]*in.pro_lx[0]+in.pro_ly[0]*in.pro_ly[0]>x*x+y*y) {x=in.pro_lx[0];y=in.pro_ly[0];}
}
/* Standard pad: the stick is a second D-pad, eight directions of 45 degrees,
 * pressed past half travel. */
inline uint16_t stick_dpad(float x,float y) {
    const float magnitude=std::sqrt(x*x+y*y);
    if(!(magnitude>=0.5f))return 0;
    const float edge=0.3827f*magnitude; /* sin(22.5 degrees) */
    uint16_t bits=0;
    if(y>=edge)bits|=1u<<0;  /* up */
    if(x>=edge)bits|=1u<<1;  /* right */
    if(y<=-edge)bits|=1u<<2; /* down */
    if(x<=-edge)bits|=1u<<3; /* left */
    return bits;
}
/* 0.4.1: button remapping. The Wii U button of each Saturn button
 * (ui/pad_map.h), set by the menu frontend from settings.cfg; the D-pad and
 * the stick are fixed. Builds without the menu keep - as the Saturn Start. */
#ifdef MERCURYGX2_GUI
inline mercury::ui::PadMap pad_map=mercury::ui::default_pad_map;
#else
inline mercury::ui::PadMap pad_map=[] {
    auto m=mercury::ui::default_pad_map;
    m[8]=mercury::ui::P_MINUS; /* Start */
    return m;
}();
#endif
inline void pad_map_set(const mercury::ui::PadMap &m) {pad_map=m;}
inline uint16_t pad_buttons(const mercury::Input &in) {
    using namespace mercury::ui;
    /* masks by PadSource (P_NONE: no button) */
    constexpr uint32_t sv[]={0,VPAD_BUTTON_A,VPAD_BUTTON_B,VPAD_BUTTON_X,VPAD_BUTTON_Y,VPAD_BUTTON_L,VPAD_BUTTON_R,
        VPAD_BUTTON_ZL,VPAD_BUTTON_ZR,VPAD_BUTTON_PLUS,VPAD_BUTTON_MINUS};
    constexpr uint32_t sp[]={0,WPAD_PRO_BUTTON_A,WPAD_PRO_BUTTON_B,WPAD_PRO_BUTTON_X,WPAD_PRO_BUTTON_Y,WPAD_PRO_TRIGGER_L,
        WPAD_PRO_TRIGGER_R,WPAD_PRO_TRIGGER_ZL,WPAD_PRO_TRIGGER_ZR,WPAD_PRO_BUTTON_PLUS,WPAD_PRO_BUTTON_MINUS};
    constexpr uint32_t dv[]={VPAD_BUTTON_UP,VPAD_BUTTON_RIGHT,VPAD_BUTTON_DOWN,VPAD_BUTTON_LEFT};
    constexpr uint32_t dp[]={WPAD_PRO_BUTTON_UP,WPAD_PRO_BUTTON_RIGHT,WPAD_PRO_BUTTON_DOWN,WPAD_PRO_BUTTON_LEFT};
    // Preserve a press observed by the API even if its final held state is up.
    // A trigger-only pulse lasts one emulated frame, never a sticky hold.
    const uint32_t gv=in.gamepad_hold|in.gamepad_trigger, gp=in.pro_hold[0]|in.pro_trigger[0];
    uint16_t result=0;
    for(unsigned i=0;i<4;++i)
        if((gv&dv[i]) || (gp&dp[i]))result|=uint16_t(1u<<i);
    for(unsigned k=0;k<saturn_button_count;++k) {
        const unsigned src=pad_map[k];
        if(src>P_MINUS || src==P_NONE)continue;
        if((gv&sv[src]) || (gp&sp[src]))result|=uint16_t(1u<<saturn_buttons[k].bit);
    }
    /* 0.4.1: with the standard pad the left stick also works as the D-pad;
       with the 3D Control Pad it is the thumb stick (pad_axes). */
    if(!mercury_saturn_pad_analog()) {
        float x,y;pad_stick(in,x,y);
        result|=stick_dpad(x,y);
    }
    return result;
}
/* One stick component, after the dead zone, to the 3D Control Pad's byte:
 * -1 -> 0, 0 -> 0x80, +1 -> 0xFF. */
inline uint32_t axis_byte(float v) {
    if(v>=0)return 128u+uint32_t(std::lround((v>1?1:v)*127.0f));
    return 128u-uint32_t(std::lround((v<-1?1:-v)*128.0f));
}
/* 0.4.1: 3D Control Pad axes for mercury_saturn_set_axes (0xXXYYRRLL).
 * Radial dead zone of 15%, full travel at 95% (the Wii U sticks rarely
 * reach 1.0), Saturn Y grows downwards. The Wii U L and R are digital: the
 * Saturn analog triggers are fully pressed or released with them. */
inline uint32_t pad_axes(const mercury::Input &in,uint16_t buttons) {
    constexpr float dead=0.15f,full=0.95f;
    float x,y;pad_stick(in,x,y);
    const float magnitude=std::sqrt(x*x+y*y);
    if(!(magnitude>dead))x=y=0;
    else {
        float scaled=(magnitude-dead)/(full-dead);
        if(scaled>1)scaled=1;
        x=x/magnitude*scaled;y=y/magnitude*scaled;
    }
    const uint32_t r=(buttons&(1u<<4))?0xFFu:0u, l=(buttons&(1u<<5))?0xFFu:0u;
    return axis_byte(x)<<24|axis_byte(-y)<<16|r<<8|l;
}
}
