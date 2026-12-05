// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>

namespace mercury {
struct Input {
    uint64_t poll_ticks{};
    uint32_t gamepad_hold{};
    uint32_t pro_hold[4]{};
    // Edges belong to this poll only; never retain them on NO_SAMPLES.
    uint32_t gamepad_trigger{};
    uint32_t pro_trigger[4]{};
    // 0.4.1: left sticks, -1..1, +y up; kept on NO_SAMPLES like the holds.
    float gamepad_lx{}, gamepad_ly{};
    float pro_lx[4]{}, pro_ly[4]{};
    bool exit_requested{};
    bool action_pressed{};
    // 71: GamePad touch screen, calibrated to 1280x720 (the menu canvas).
    bool touch{};
    int touch_x{}, touch_y{};
};
void input_init();
Input input_poll();
void input_shutdown();
}
