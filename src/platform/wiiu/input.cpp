// SPDX-License-Identifier: GPL-2.0-only
#include "input.h"
#include <coreinit/time.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <vpad/input.h>

namespace mercury {
namespace { Input previous{}; }
void input_init() {
    previous = {};
    KPADInit();
    WPADEnableURCC(TRUE);
    // VPADInit/VPADShutdown são obsoletos no wut; VPADRead usa o serviço do sistema.
}
Input input_poll() {
    Input result{};
    result.gamepad_hold = previous.gamepad_hold;
    result.gamepad_lx = previous.gamepad_lx; result.gamepad_ly = previous.gamepad_ly;
    for (int channel = 0; channel < 4; ++channel) {
        result.pro_hold[channel] = previous.pro_hold[channel];
        result.pro_lx[channel] = previous.pro_lx[channel]; result.pro_ly[channel] = previous.pro_ly[channel];
    }
    result.poll_ticks = OSGetSystemTime();
    VPADStatus gamepad{};
    VPADReadError error = VPAD_READ_NO_SAMPLES;
    if (VPADRead(VPAD_CHAN_0, &gamepad, 1, &error) > 0 && error == VPAD_READ_SUCCESS) {
        result.gamepad_hold = gamepad.hold;
        result.gamepad_trigger = gamepad.trigger;
        result.gamepad_lx = gamepad.leftStick.x; result.gamepad_ly = gamepad.leftStick.y;
        result.exit_requested = (gamepad.trigger & VPAD_BUTTON_PLUS) != 0;
        result.action_pressed = (gamepad.trigger & VPAD_BUTTON_A) != 0;
        if (gamepad.tpNormal.touched && !(gamepad.tpNormal.validity & (VPAD_INVALID_X | VPAD_INVALID_Y))) {
            VPADTouchData calibrated{};
            VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_1280X720, &calibrated, &gamepad.tpNormal);
            result.touch = true;
            result.touch_x = calibrated.x > 1279 ? 1279 : calibrated.x;
            result.touch_y = calibrated.y > 719 ? 719 : calibrated.y;
        }
    } else if (error != VPAD_READ_NO_SAMPLES) {
        result.gamepad_hold = 0;
        result.gamepad_lx = result.gamepad_ly = 0;
    }
    for (int channel = 0; channel < 4; ++channel) {
        KPADStatus pro{};
        KPADError kerror = KPAD_ERROR_NO_SAMPLES;
        if (KPADReadEx(static_cast<KPADChan>(channel), &pro, 1, &kerror) > 0 &&
            kerror == KPAD_ERROR_OK && pro.extensionType == WPAD_EXT_PRO_CONTROLLER) {
            result.pro_hold[channel] = pro.pro.hold;
            result.pro_trigger[channel] = pro.pro.trigger;
            result.pro_lx[channel] = pro.pro.leftStick.x; result.pro_ly[channel] = pro.pro.leftStick.y;
            result.exit_requested |= (pro.pro.trigger & WPAD_PRO_BUTTON_PLUS) != 0;
            result.action_pressed |= (pro.pro.trigger & WPAD_PRO_BUTTON_A) != 0;
        } else if (kerror != KPAD_ERROR_NO_SAMPLES) {
            result.pro_hold[channel] = 0;
            result.pro_lx[channel] = result.pro_ly[channel] = 0;
        }
    }
    previous = result;
    return result;
}
void input_shutdown() { KPADShutdown(); previous = {}; }
}
