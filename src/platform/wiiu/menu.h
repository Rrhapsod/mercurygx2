// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 menu on the Wii U: the platform side of src/ui (system font,
 * console language, clock, controllers and touch, presentation). Owner
 * thread only. */
#pragma once
#include "platform/wiiu/input.h"
#include "net/cover_fetch.h"
#include "net/https.h"
#include "net/update.h"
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
    void cancel_downloads() {fetch_.cancel();updater_.cancel();}
    // 0.3.0: replace the app file with the downloaded update and start it
    // again through the Aroma homebrew loader. False (why says why) when it
    // could not; true when the restart is under way (leave the main loop).
    bool install_update(std::string &why);
    void relaunch();
    // 0.3.1: before main returns (exit by + or through the HOME menu): cancel
    // the network job and join its thread. A thread still blocked in a socket
    // call after ~2 s is detached and keeps its stack (the menu object is
    // never destroyed). Before 0.3.1 the static menu's destructor freed the
    // stack of a thread the system still listed (terminated, never joined;
    // every 0.3.0 session runs the update check): the Wii U logo froze.
    void shutdown();

private:
    ui::Font font_;
    std::unique_ptr<ui::Canvas> canvas_;
    std::unique_ptr<ui::App> app_;
    uint64_t last_ticks_=0;
    bool first_=true;
    /* network jobs (cover downloads, update check and download): one OS
       thread on core 0 at a time (connect, TLS, SD writes) */
    enum Job {JobCovers, JobCheck, JobDownload};
    bool start_job(Job job);
    void start_covers();
    void poll_covers();
    void update_action();          // the Settings row was pressed
    void poll_update();
    static int net_entry(int argc, const char **argv);
    net::Https https_;
    net::CoverFetch fetch_;
    net::Updater updater_;
    Job job_=JobCovers;
    OSThread thread_{};
    std::unique_ptr<uint8_t[]> stack_;
    bool thread_live_=false, ac_ready_=false, https_ready_=false, auto_checked_=false, auto_check_=false, covers_wanted_=false, update_test_=false;
    std::atomic<int> phase_{0}; // covers: 0 idle, 1 connecting, 2 fetching, 3 finished
    std::string net_error_, paths_covers_, version_, update_target_;
    uint64_t start_ticks_=0;
    int update_shown_=-1;
    const ui::Settings *settings_=nullptr;
};

}
