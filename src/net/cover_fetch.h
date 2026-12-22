// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2: downloads missing game covers (front box art) from the
 * libretro-thumbnails project on GitHub, by the game's file name (Redump
 * naming, as the .cue files usually are): covers/<name>.png. start() on the
 * menu thread, run() on a worker thread; progress is read with the atomics. */
#pragma once
#include "net/https.h"
#include <atomic>
#include <string>
#include <vector>

namespace mercury::net {

class CoverFetch {
public:
    enum State {Idle, Running, Done, Failed};
    // names: game file names without .cue; only those without a cover are kept.
    void start(const std::vector<std::string> &names, const std::string &covers_dir);
    void run(Https &https); // blocking; the caller's worker thread
    void cancel() {cancel_=true;}
    State state() const {return State(state_.load());}
    int total() const {return total_.load();}
    int done() const {return done_.load();}
    int found() const {return found_.load();}
    int missing() const {return missing_.load();}
    int failed() const {return failed_.load();}
    // valid once state() is Done or Failed
    const std::string &error() const {return error_;}

    static std::string url_for(const std::string &name);
    // 0.3.0: thumbnail name for a game name not found as is (empty: none)
    static std::string best_match(const std::string &name, const std::vector<std::string> &files);
    static bool has_cover(const std::string &covers_dir, const std::string &name);
    // 101: target path (from the repository root) of a thumbnail that is a git link
    static std::string link_target(const std::vector<uint8_t> &body);

private:
    bool load_index(Https &https);
    int get_cover(Https &https, const std::string &url, std::vector<uint8_t> &png);
    std::vector<std::string> names_, index_;
    bool index_loaded_=false;
    std::string dir_, error_;
    std::atomic<int> state_{Idle}, total_{0}, done_{0}, found_{0}, missing_{0}, failed_{0};
    std::atomic<bool> cancel_{false};
};

}
