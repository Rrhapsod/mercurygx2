// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 user settings: one key=value text file (settings.cfg) in the
 * app folder on the SD card. Unknown keys are ignored, missing keys keep the
 * defaults, so files from older versions keep working. */
#pragma once
#include "ui/pad_map.h"
#include <string>

namespace mercury::ui {

struct Settings {
    std::string games_dir;   // folder with the games (scanned with its subfolders)
    unsigned screen=0;       // game image on: 0 TV, 1 GamePad
    unsigned region=0;       // BIOS region: 0 automatic (from the disc), 1 Japan, 4 North America, 12 Europe
    unsigned frameskip=0;    // 0 off, 1 up to 1, 2 up to 2 frames
    bool log=false;          // write mercurygx2/logs/diagnostic.log
    unsigned view=0;         // game list: 0 carousel, 1 grid, 2 list
    bool clean_names=true;   // 0.3.0: names without the (...) / [...] tags
    bool show_fps=false;     // 0.3.0: frames per second over the game picture
    unsigned aspect=0;       // 0.3.1: game picture 0 4:3, 1 16:9 (stretched over the screen)
    bool touch=true;         // 0.3.0: GamePad touch screen (menus and the touch that opens the pause)
    bool update_test=false;  // 0.3.0, settings.cfg only: offer the latest release even if not newer (tests the updater)
    std::string last_game;   // path of the last game started (cursor position)
    PadMap pad_map=default_pad_map; // 0.4.1: Wii U button of each Saturn button (pad_a=A ... pad_start=PLUS)

    bool load(const std::string &path);
    bool save(const std::string &path) const;
};

}
