// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 0.3.0: updates from the project's GitHub releases. The latest
 * release is read from the GitHub API; its .wuhb asset is downloaded next to
 * the running app (<app>.wuhb.new) and checked before it can be installed.
 * Portable (PC tests); installing and restarting are the Wii U's part
 * (src/platform/wiiu/menu.cpp, through the Aroma homebrew loader). */
#pragma once
#include "net/https.h"
#include <atomic>
#include <string>
#include <vector>

namespace mercury::net {

constexpr const char *update_api="https://api.github.com/repos/Rrhapsod/mercurygx2/releases/latest";

struct Release {
    std::string tag;        // "v0.3.0"
    std::string asset_url;  // browser_download_url of the first .wuhb asset
    size_t asset_size=0;    // its size from the API (0 when not given)
};

// Reads the "latest release" JSON of the GitHub API. False without a tag or a .wuhb asset.
bool parse_release(const std::string &json, Release &out);
// "v1.2.3" / "1.2.3" -> 1002003; -1 when it is not a version number.
long version_number(const std::string &tag);
// The downloaded file is a WUHB bundle of a plausible size (and the size the API gave).
bool check_bundle(const std::vector<uint8_t> &data, size_t expected_size, std::string &why);

class Updater {
public:
    enum State {Idle, Checking, Latest, Available, Downloading, Ready, Failed};
    // menu thread
    void begin_check(const std::string &current) {current_=current;state_=Checking;cancel_=false;}
    void begin_download(const std::string &staged) {staged_=staged;state_=Downloading;cancel_=false;progress_.received=0;progress_.total=0;}
    void cancel() {cancel_=true;}
    // worker thread
    void check(Https &https);
    void download(Https &https);
    State state() const {return State(state_.load());}
    const Release &release() const {return release_;}   // valid from Available on
    const std::string &error() const {return error_;}   // valid when Failed
    const std::string &staged() const {return staged_;}
    int percent() const;
    void fail(const std::string &why) {error_=why;state_=Failed;}
    void reset() {state_=Idle;}

private:
    std::string current_, staged_, error_;
    Release release_;
    std::atomic<int> state_{Idle};
    std::atomic<bool> cancel_{false};
    Https::Progress progress_;
};

}
