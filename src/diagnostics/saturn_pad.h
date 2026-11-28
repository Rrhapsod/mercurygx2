// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "platform/wiiu/input.h"
#include <vpad/input.h>
#include <padscore/wpad.h>
namespace mercury {
inline uint16_t pad_buttons(const mercury::Input &in) {
#ifdef MERCURYGX2_GUI
    /* menu builds: + is the Saturn START (− and the stick clicks open the pause screen) */
    constexpr uint32_t start_v=VPAD_BUTTON_PLUS, start_p=WPAD_PRO_BUTTON_PLUS;
#else
    constexpr uint32_t start_v=VPAD_BUTTON_MINUS, start_p=WPAD_PRO_BUTTON_MINUS;
#endif
    constexpr uint32_t v[]={VPAD_BUTTON_UP,VPAD_BUTTON_RIGHT,VPAD_BUTTON_DOWN,VPAD_BUTTON_LEFT,
        VPAD_BUTTON_R,VPAD_BUTTON_L,start_v,VPAD_BUTTON_A,VPAD_BUTTON_B,
        VPAD_BUTTON_ZR,VPAD_BUTTON_X,VPAD_BUTTON_Y,VPAD_BUTTON_ZL};
    constexpr uint32_t p[]={WPAD_PRO_BUTTON_UP,WPAD_PRO_BUTTON_RIGHT,WPAD_PRO_BUTTON_DOWN,WPAD_PRO_BUTTON_LEFT,
        WPAD_PRO_TRIGGER_R,WPAD_PRO_TRIGGER_L,start_p,WPAD_PRO_BUTTON_A,WPAD_PRO_BUTTON_B,
        WPAD_PRO_TRIGGER_ZR,WPAD_PRO_BUTTON_X,WPAD_PRO_BUTTON_Y,WPAD_PRO_TRIGGER_ZL};
    uint16_t result=0;
    // Preserve a press observed by the API even if its final held state is up.
    // A trigger-only pulse lasts one emulated frame, never a sticky hold.
    for(unsigned i=0;i<13;++i)
        if(((in.gamepad_hold|in.gamepad_trigger)&v[i]) ||
           ((in.pro_hold[0]|in.pro_trigger[0])&p[i]))result|=uint16_t(1u<<i);
    return result;
}
}
