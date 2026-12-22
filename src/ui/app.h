// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 menu: splash, game list (carousel / grid / list), settings,
 * games-folder chooser, about, pause and message screens, drawn on a
 * 1280x720 canvas. Platform-free: the Wii U frontend and the PC previews
 * feed it input and show the canvas. Inspired by WiiUStation's menu
 * (cassiojsl, GPL-2.0-or-later); no code or images copied. */
#pragma once
#include "ui/canvas.h"
#include "ui/catalog.h"
#include "ui/font.h"
#include "ui/image.h"
#include "ui/settings.h"
#include "ui/text.h"
#include <map>
#include <string>
#include <vector>

namespace mercury::ui {

enum Button : uint32_t {
    B_UP=1u << 0, B_DOWN=1u << 1, B_LEFT=1u << 2, B_RIGHT=1u << 3, B_A=1u << 4, B_B=1u << 5, B_X=1u << 6, B_Y=1u << 7,
    B_L=1u << 8, B_R=1u << 9, B_ZL=1u << 10, B_ZR=1u << 11, B_PLUS=1u << 12, B_MINUS=1u << 13, B_L3=1u << 14, B_R3=1u << 15
};

struct UiInput {
    uint32_t held=0, pressed=0;
    bool touch=false;   // the GamePad screen is touched
    int tx=0, ty=0;     // touch position in canvas pixels
};

struct Paths {
    std::string sd_root;     // "/vol/external01"
    std::string app_root;    // sd_root + "/mercurygx2"
    std::string bios_dir, covers_dir, settings_file;
    std::string usb_root;    // "usb:/" when a FAT32 USB drive is mounted (0.3.1), else empty
    std::string usb2_root;   // "usb2:/" when a second one is (0.5.1, the other USB port), else empty
};

// 0.3.0: Update = the Settings row (the platform checks, downloads or, when
// the download is ready, answers InstallUpdate to the frontend).
// 102: ChangeDisc = disc_index (0-based) of the running playlist.
enum class ActionType {None, Boot, Exit, Resume, QuitGame, ScreenChanged, FrameskipChanged, DownloadCovers, Update, InstallUpdate, ChangeDisc};
struct Action {
    ActionType type=ActionType::None;
    std::string disc, bios, name;
    unsigned region=0;
    int disc_index=-1;
};

class App {
public:
    App(Font &font, Settings &settings, Paths paths, Lang lang, std::string version);
    // dt in seconds since the previous call.
    Action update(const UiInput &in, double dt);
    void render(Canvas &c);
    bool dirty() const {return dirty_;}
    // 102: discs = disc count of a playlist game (0/1: no disc row), disc = the one inserted.
    void enter_pause(const std::string &game, int discs=0, int disc=0);
    void show_error(const std::string &title, const std::string &message);
    void set_clock(int hour, int minute);
    void back_to_list();     // after a game ends
    bool in_game_screen() const {return screen_ == Screen::Pause || (screen_ == Screen::Controls && controls_return_ == Screen::Pause);}
    // 72: cover downloads (done by the platform): names of the listed games
    // (file names without .cue), progress text for Settings, new files on SD.
    std::vector<std::string> game_names() const;
    void set_cover_status(const std::string &status);
    void covers_changed();
    const Text &texts() const {return t_;}
    // 0.3.0 updates: status text of the Settings row, and a notice on the
    // game list when a new version was found (empty: none).
    void set_update_status(const std::string &status);
    void set_update_notice(const std::string &notice);

private:
    enum class Screen {Splash, Browser, Settings, Folder, About, Pause, Dialog, Starting, Controls};
    struct Hit {Rect r;int id;int arg;};
    Font &font_;
    Settings &settings_;
    Paths paths_;
    const Text &t_;
    std::string version_;
    Screen screen_=Screen::Splash, dialog_return_=Screen::Browser;
    Catalog catalog_;
    std::vector<Hit> hits_;
    Canvas background_, sky_;          // 0.3.0: sky with the big moon / without (splash)
    bool background_ready_=false, sky_ready_=false, dirty_=true, welcome_=false, settings_changed_=false;
    double time_=0, splash_=0, anim_=0;
    int selected_=0, focus_=0, pause_focus_=0, folder_focus_=0, folder_top_=0;
    int pause_discs_=0, pause_disc_=0, pause_pick_=0;   // 102: pause "Disc" row
    // 0.4.1: Controls screen (button remapping), opened from Settings or the pause
    int controls_focus_=0;
    bool capturing_=false;            // waiting for the Wii U button of the focused Saturn button
    Screen controls_return_=Screen::Settings;
    float scroll_=0;                 // carousel position / grid and list first row (animated)
    std::string clock_, dialog_title_, dialog_text_, pause_game_, starting_name_, cover_status_, update_status_, update_notice_;
    std::string folder_path_;
    std::vector<Folder> folders_;
    unsigned folder_cues_=0;
    Action pending_;                 // started after the Starting screen was shown once
    int starting_frames_=0;
    // key repeat
    uint32_t repeat_button_=0;
    double repeat_time_=0;
    bool repeating_=false;           // 0.5.1: a held direction is repeating (scroll keeps its speed)
    // touch
    bool touching_=false, touch_moved_=false, swallow_=false;
    int touch_x0_=0, touch_y0_=0, touch_last_y_=0;
    // covers: path -> the cover reduced once (base) and exact sizes.
    // 0.3.1: the card faces of games without a cover are cached the same
    // way; while the carousel moves, cards are scaled from the base (fast,
    // no allocation) instead of being resampled at every new size.
    struct CoverEntry {
        bool tried=false;
        Image base;                       // cover fitted in 320x320 (empty: no cover)
        std::map<long, Image> scaled;     // exact sizes (w * 4096 + h)
        std::string face_name;            // title cards: the name they show
        std::map<int, Image> faces;       // title card faces by size (alpha 0 outside the stepped corners)
        unsigned long long used=0;
    };
    std::map<std::string, CoverEntry> covers_;
    unsigned long long cover_clock_=0;
    bool moving_=false;                   // the carousel / grid / list is animating
    double idle_time_=0;                  // seconds without input or animation (cover reads wait for it)
    int wordmark_w_=0;                    // header wordmark width (drawn in the background)
    CoverEntry &cover_entry(const Game &g, bool load=true);   // load=false: never reads the file now
    bool fast_nav() const {return moving_ || repeating_;}
    void draw_title_face(Canvas &c, Rect r, const Game &g);
    const Image *title_face(const Game &g, int size, bool create);

    // input
    uint32_t navigation(const UiInput &in, double dt);
    Action handle_tap(int id, int arg);
    Action activate_browser();
    Action browser(uint32_t nav, const UiInput &in);
    Action settings_screen(uint32_t nav);
    Action folder_screen(uint32_t nav);
    Action pause_screen(uint32_t nav);
    Action controls_screen(uint32_t nav, const UiInput &in);
    void open_controls(Screen from);
    void open_folder(const std::string &path);
    bool on_usb(const std::string &path) const;
    const std::string &root_of(const std::string &path) const;
    std::vector<const std::string *> other_devices(const std::string &path) const;
    const char *device_name(const std::string &root) const;
    std::string shown_path(const std::string &path) const;
    void change_setting(int row, int direction);
    void save_settings();
    void rescan();
    float rest_scroll() const;
    Action boot(const Game &g);
    // drawing
    void draw_background(Canvas &c);
    void draw_header(Canvas &c, const std::string &title);
    void draw_hints(Canvas &c, const std::vector<std::pair<std::string, std::string>> &hints);
    void draw_card(Canvas &c, Rect r, const Game &g, unsigned opacity, bool focused);
    void draw_badges(Canvas &c, int x, int y, const Game &g);
    static int badges_width(const Game &g);
    std::string display_name(const Game &g) const;
    void draw_browser(Canvas &c);
    void draw_carousel(Canvas &c);
    void draw_grid(Canvas &c);
    void draw_list(Canvas &c);
    void draw_settings(Canvas &c);
    void draw_folder(Canvas &c);
    void draw_about(Canvas &c);
    void draw_pause(Canvas &c);
    void draw_controls(Canvas &c);
    void draw_dialog(Canvas &c);
    void draw_splash(Canvas &c);
    void draw_arrow(Canvas &c, int cx, int cy, int size, bool right, Color color);
    const Image *cover(const Game &g, int max_w, int max_h);   // exact size (created now)
    bool has_cover(const Game &g);
    std::string setting_value(int row) const;
};

}
