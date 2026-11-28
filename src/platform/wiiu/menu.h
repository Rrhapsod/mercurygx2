// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 menu on the Wii U: the platform side of src/ui (system font,
 * console language, clock, controllers and touch, presentation). Owner
 * thread only. */
#pragma once
#include "platform/wiiu/input.h"
#include "net/cover_fetch.h"
#include "net/https.h"
#include "ui/app.h"
#include <coreinit/thread.h>
#include <atomic>
#include <memory>

namespace mercury {

class Menu {
public:
    // settings must outlive the menu.
    bool init(ui::Settings &settings, const ui::Paths &paths, const char *version);
    // One menu frame: input, update, draw (when changed) and present.
    ui::Action frame(const Input &input);
    ui::App &app() {return *app_;}
    bool ready() const {return app_ != nullptr;}
    // Menu buttons of a poll (GamePad + Pro Controllers), for the pause chord.
    static uint32_t buttons(const Input &input, bool held);
    // 72: a game starts: stop the cover downloads (the thread ends by itself).
    void cancel_downloads() {fetch_.cancel();}

private:
    ui::Font font_;
    std::unique_ptr<ui::Canvas> canvas_;
    std::unique_ptr<ui::App> app_;
    uint64_t last_ticks_=0;
    bool first_=true;
    /* cover downloads: OS thread on core 0 (connect, TLS, SD writes) */
    void start_covers();
    void poll_covers();
    static int covers_entry(int argc, const char **argv);
    net::Https https_;
    net::CoverFetch fetch_;
    OSThread thread_{};
    std::unique_ptr<uint8_t[]> stack_;
    bool thread_live_=false, https_ready_=false;
    std::atomic<int> phase_{0}; // 0 idle, 1 connecting, 2 fetching, 3 finished
    std::string net_error_, paths_covers_;
};

}
