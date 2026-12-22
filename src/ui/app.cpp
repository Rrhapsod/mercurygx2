// SPDX-License-Identifier: GPL-2.0-only
#include "ui/app.h"
#include "ui/logo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace mercury::ui {

namespace {
constexpr int W=1280, H=720;
/* 0.3.0: the icon's palette: near-black sky, moon greys, white highlights */
constexpr Color c_text=palette::text, c_dim=palette::dim, c_faint=palette::faint, c_mid=palette::mid, c_white=palette::white;
constexpr Color c_panel=palette::panel, c_panel_hi=palette::panel_hi, c_line=palette::line;
constexpr double repeat_delay=0.38, repeat_rate=0.075;
constexpr int cover_prefetch=12;   /* games read ahead on each side of the selection */
constexpr size_t cover_cache=32;   /* covers kept (base + resting sizes, ~1 MiB each) */

/* Settings rows */
enum Row {R_SCREEN, R_ASPECT, R_REGION, R_FRAMESKIP, R_FPS, R_TOUCH, R_CONTROLS, R_FOLDER, R_COVERS, R_NAMES, R_UPDATE, R_LOG, R_ABOUT, R_COUNT};

enum HitId {H_CARD=1, H_HINT, H_ROW, H_LEFT, H_RIGHT, H_FOLDER, H_PAUSE, H_OK, H_PLEFT, H_PRIGHT, H_CROW, H_CLEFT, H_CRIGHT};
constexpr int controls_rows=int(saturn_button_count) + 1; /* 0.4.1: Saturn buttons + restore defaults */

unsigned hash(const std::string &s) {
    unsigned h=2166136261u;
    for(char c : s) h=(h ^ uint8_t(c)) * 16777619u;
    return h;
}
bool file_exists(const std::string &p) {
    FILE *f=std::fopen(p.c_str(), "rb");
    if(!f) return false;
    std::fclose(f);
    return true;
}
const char *bios_file(unsigned region) {
    return region == 4 ? "saturn_bios_U.bin" : region == 12 ? "saturn_bios_E.bin" : "saturn_bios_J.bin";
}
/* carousel card size at a distance from the centre (in cards) */
int carousel_card(float ad) {return int(330 * std::max(0.55f, 1.f - 0.26f * std::min(ad, 1.7f)));}
int card_inset(int size) {return std::max(6, size / 22);}
std::string format(const char *fmt, unsigned a, unsigned b=0) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), fmt, a, b);
    return buf;
}
}

App::App(Font &font, Settings &settings, Paths paths, Lang lang, std::string version)
    : font_(font), settings_(settings), paths_(std::move(paths)), t_(text(lang)), version_(std::move(version)), background_(W, H), sky_(W, H) {
    if(settings_.games_dir.empty()) {
        /* first start: the conventional folder if it has games, else ask */
        const std::string def=paths_.app_root + "/games";
        unsigned cues=0;
        const auto sub=list_folders(def, cues);
        if(cues || !sub.empty()) settings_.games_dir=def;
        else {
            /* 0.3.1: or the same folder on a USB drive (0.5.1: either one) */
            for(const std::string *drive : {&paths_.usb_root, &paths_.usb2_root}) {
                if(drive->empty() || !settings_.games_dir.empty()) continue;
                for(const char *rel : {"mercurygx2/games", "games"}) {
                    const std::string usb=*drive + rel;
                    unsigned n=0;
                    const auto in=list_folders(usb, n);
                    if(n || !in.empty()) {settings_.games_dir=usb;break;}
                }
            }
        }
        if(settings_.games_dir.empty()) welcome_=true;
    }
    if(!settings_.games_dir.empty()) rescan();
}

void App::set_clock(int hour, int minute) {
    char b[8];
    std::snprintf(b, sizeof(b), "%02d:%02d", hour, minute);
    if(clock_ != b) {clock_=b;dirty_=true;}
}

void App::rescan() {
    catalog_.scan(settings_.games_dir);
    selected_=0;scroll_=0;
    dirty_=true;
}

void App::save_settings() {settings_.save(paths_.settings_file);}

std::vector<std::string> App::game_names() const {
    std::vector<std::string> names;
    for(const auto &g : catalog_.games()) names.push_back(g.name);
    return names;
}

void App::set_cover_status(const std::string &status) {
    if(status != cover_status_) {cover_status_=status;if(screen_ == Screen::Settings) dirty_=true;}
}

void App::set_update_status(const std::string &status) {
    if(status != update_status_) {update_status_=status;if(screen_ == Screen::Settings) dirty_=true;}
}

void App::set_update_notice(const std::string &notice) {
    if(notice != update_notice_) {update_notice_=notice;if(screen_ == Screen::Browser) dirty_=true;}
}

std::string App::display_name(const Game &g) const {return settings_.clean_names ? clean_name(g.name) : g.name;}

void App::covers_changed() {
    /* look again for the games that had no cover */
    for(auto &e : covers_) if(e.second.base.empty()) {e.second.tried=false;e.second.faces.clear();}
    dirty_=true;
}

void App::enter_pause(const std::string &game, int discs, int disc) {
    pause_game_=game;pause_focus_=0;screen_=Screen::Pause;dirty_=true;
    pause_discs_=discs;pause_disc_=pause_pick_=disc;
    swallow_=true; /* the press (or touch) that opened the pause must not act on it */
}

void App::show_error(const std::string &title, const std::string &message) {
    dialog_title_=title;dialog_text_=message;
    dialog_return_=screen_ == Screen::Pause || screen_ == Screen::Starting ? Screen::Browser : screen_;
    screen_=Screen::Dialog;dirty_=true;
}

void App::back_to_list() {
    if(screen_ != Screen::Dialog) screen_=Screen::Browser;
    dirty_=true;
}

/* Buttons pressed this frame, plus held directions repeated. */
uint32_t App::navigation(const UiInput &in, double dt) {
    constexpr uint32_t dirs=B_UP | B_DOWN | B_LEFT | B_RIGHT | B_L | B_R;
    uint32_t nav=in.pressed;
    const uint32_t held=in.held & dirs;
    if(in.pressed & dirs) {repeat_button_=in.pressed & dirs;repeat_time_=0;repeating_=false;}
    else if(held && (held & repeat_button_)) {
        repeat_time_+=dt;
        if(repeat_time_ >= repeat_delay) {nav|=repeat_button_ & held;repeat_time_-=repeat_rate;repeating_=true;}
    } else {repeat_button_=0;repeating_=false;}
    return nav;
}

Action App::update(const UiInput &in, double dt) {
    time_+=dt;
    if(catalog_.scanning()) {
        const size_t before=catalog_.games().size();
        catalog_.tick();
        if(catalog_.games().size() != before || !catalog_.scanning()) dirty_=true;
        if(!catalog_.scanning()) {
            const auto &g=catalog_.games();
            for(size_t k=0;k < g.size();++k) if(g[k].path == settings_.last_game) {selected_=int(k);scroll_=rest_scroll();}
        }
    }
    if(swallow_) {
        /* first frame of the pause: drop this frame's buttons; a touch still
           down counts as a drag, so lifting it taps nothing */
        swallow_=false;repeat_button_=0;
        touching_=in.touch;touch_moved_=true;
        return Action{};
    }
    uint32_t nav=navigation(in, dt);
    /* touch: a tap acts on what was drawn there; a drag scrolls lists */
    if(in.touch && !touching_) {touching_=true;touch_moved_=false;touch_x0_=in.tx;touch_y0_=in.ty;touch_last_y_=in.ty;}
    else if(in.touch && touching_) {
        if(std::abs(in.tx - touch_x0_) > 14 || std::abs(in.ty - touch_y0_) > 14) touch_moved_=true;
        const int dy=in.ty - touch_last_y_;
        if(touch_moved_ && dy) {
            if(screen_ == Screen::Browser && settings_.view == 2) {selected_=std::clamp(selected_ - dy / 30, 0, std::max(0, int(catalog_.games().size()) - 1));}
            if(dy / 30) touch_last_y_=in.ty;
            dirty_=true;
        }
    } else if(!in.touch && touching_) {
        touching_=false;
        if(!touch_moved_)
            for(auto it=hits_.rbegin();it != hits_.rend();++it)
                if(it->r.contains(touch_x0_, touch_y0_)) {
                    if(it->id == H_HINT) {nav|=uint32_t(it->arg);break;}
                    Action a=handle_tap(it->id, it->arg);
                    dirty_=true;
                    if(a.type != ActionType::None) return a;
                    break;
                }
    }
    if(nav) dirty_=true;
    Action a;
    switch(screen_) {
    case Screen::Splash:
        splash_+=dt;dirty_=true;
        if(splash_ > 1.7 || (nav & (B_A | B_B))) {
            if(welcome_) open_folder(paths_.sd_root);
            else screen_=Screen::Browser;
        }
        break;
    case Screen::Browser: a=browser(nav, in);break;
    case Screen::Settings: a=settings_screen(nav);break;
    case Screen::Folder: a=folder_screen(nav);break;
    case Screen::About: if(nav & (B_A | B_B)) screen_=Screen::Settings;break;
    case Screen::Pause: a=pause_screen(nav);break;
    case Screen::Controls: a=controls_screen(nav, in);break;
    case Screen::Dialog: if(nav & (B_A | B_B)) {screen_=dialog_return_;dirty_=true;}break;
    case Screen::Starting:
        /* shown once, then the boot; it stays until the game runs (the
           frontend calls back_to_list when it ends or fails) */
        if(++starting_frames_ == 2) {a=pending_;pending_=Action{};}
        break;
    }
    /* scroll animation */
    float target=float(selected_);
    if(settings_.view == 1) {
        const int row=selected_ / 5;
        target=scroll_;
        if(row < scroll_) target=float(row);
        if(row > scroll_ + 1) target=float(row - 1);
    } else if(settings_.view == 2) {
        target=scroll_;
        if(selected_ < scroll_) target=float(selected_);
        if(selected_ > scroll_ + 7) target=float(selected_ - 7);
    }
    const float diff=target - scroll_;
    if(std::fabs(diff) > 0.002f) {
        float step=diff * float(std::min(1.0, dt * 12));
        /* 0.5.1: while a direction repeats, at least the speed of the repeat
           (one item per repeat_rate): each repeat used to restart the ease
           out, so the list moved in pulses (fast, slow, fast) */
        if(repeating_) {
            const float v=std::min(float(dt / repeat_rate), std::fabs(diff));
            if(std::fabs(step) < v) step=std::copysign(v, diff);
        }
        scroll_+=step;dirty_=true;
    } else {if(scroll_ != target) dirty_=true;scroll_=target;}
    moving_=scroll_ != target;
    /* 0.3.1: covers are read and reduced on idle frames, nearest to the
       selection first, one per frame, so that moving through the list never
       waits for a PNG/JPEG decode (tens of ms each on the console) */
    idle_time_=(nav || in.touch || moving_) ? 0 : idle_time_ + dt;
    if(screen_ == Screen::Browser && idle_time_ >= 0.25 && a.type == ActionType::None && !catalog_.scanning()) {
        const auto &games=catalog_.games();
        const int n=int(games.size());
        for(int d=0;d <= cover_prefetch;++d) {
            bool loaded=false;
            for(const int k : {selected_ + d, selected_ - d}) {
                if(k < 0 || k >= n) continue;
                auto it=covers_.find(games[size_t(k)].path);
                if(it != covers_.end() && it->second.tried) continue;
                if(cover_entry(games[size_t(k)]).base.empty() && settings_.view == 0)
                    for(const float ad : {0.f, 1.f, 2.f}) title_face(games[size_t(k)], carousel_card(ad), true); /* resting title cards */
                loaded=true;
                break;
            }
            if(loaded) break;
        }
    }
    return a;
}

/* 0.5.1: first row (grid, list) or centre (carousel) that shows the
   selection with the view full: the last game played used to open at the
   top of the list with empty space below it */
float App::rest_scroll() const {
    const int n=int(catalog_.games().size());
    if(settings_.view == 0) return float(selected_);
    if(settings_.view == 1) {
        const int rows=(n + 4) / 5;
        return float(std::clamp(selected_ / 5, 0, std::max(0, rows - 2)));
    }
    return float(std::clamp(selected_ - 3, 0, std::max(0, n - 8)));
}

Action App::boot(const Game &g) {
    unsigned region=settings_.region;
    if(!region) {
        /* automatic: the best region whose BIOS file is there */
        const auto order=region_candidates(g.areas, g.name);
        region=order.front();
        for(unsigned r : order) if(file_exists(paths_.bios_dir + "/" + bios_file(r))) {region=r;break;}
    }
    const std::string bios=paths_.bios_dir + "/" + bios_file(region);
    if(!file_exists(bios)) {
        char msg[200];
        std::snprintf(msg, sizeof(msg), t_.bios_missing_hint, bios_file(region));
        show_error(t_.bios_missing, msg);
        return Action{};
    }
    settings_.last_game=g.path;
    save_settings();
    pending_.type=ActionType::Boot;pending_.disc=g.path;pending_.bios=bios;pending_.name=display_name(g);pending_.region=region;
    starting_name_=display_name(g);starting_frames_=0;
    screen_=Screen::Starting;
    return Action{};
}

Action App::activate_browser() {
    const auto &games=catalog_.games();
    if(games.empty() || selected_ >= int(games.size())) return Action{};
    return boot(games[size_t(selected_)]);
}

Action App::browser(uint32_t nav, const UiInput &) {
    const int n=int(catalog_.games().size());
    auto move=[&](int d) {if(n) selected_=std::clamp(selected_ + d, 0, n - 1);};
    if(settings_.view == 0) {
        if(nav & B_LEFT) move(-1);
        if(nav & B_RIGHT) move(1);
        if(nav & B_L) move(-5);
        if(nav & B_R) move(5);
    } else if(settings_.view == 1) {
        if(nav & B_LEFT) move(-1);
        if(nav & B_RIGHT) move(1);
        if(nav & B_UP) move(-5);
        if(nav & B_DOWN) move(5);
        if(nav & B_L) move(-10);
        if(nav & B_R) move(10);
    } else {
        if(nav & B_UP) move(-1);
        if(nav & B_DOWN) move(1);
        if(nav & (B_L | B_LEFT)) move(-8);
        if(nav & (B_R | B_RIGHT)) move(8);
    }
    if(nav & B_X) {
        settings_.view=(settings_.view + 1) % 3;
        scroll_=rest_scroll();
        save_settings();
    }
    if(nav & B_Y) rescan();
    if(nav & B_MINUS) {screen_=Screen::Settings;focus_=0;settings_changed_=false;}
    if(nav & B_PLUS) {Action a;a.type=ActionType::Exit;return a;}
    if(nav & B_A) return activate_browser();
    return Action{};
}

std::string App::setting_value(int row) const {
    switch(row) {
    case R_SCREEN: return settings_.screen ? t_.gamepad : t_.tv;
    case R_ASPECT: return settings_.aspect ? t_.a169 : t_.a43;
    case R_REGION: return settings_.region == 1 ? t_.r_jp : settings_.region == 4 ? t_.r_na : settings_.region == 12 ? t_.r_eu : t_.r_auto;
    case R_FRAMESKIP: return settings_.frameskip == 1 ? t_.fs1 : settings_.frameskip == 2 ? t_.fs2 : t_.off;
    case R_FOLDER: return settings_.games_dir.empty() ? std::string("—") : on_usb(settings_.games_dir) ? shown_path(settings_.games_dir) : settings_.games_dir.substr(std::min(settings_.games_dir.size(), paths_.sd_root.size()));
    case R_COVERS: return cover_status_.empty() ? std::string(t_.covers_get) : cover_status_;
    case R_NAMES: return settings_.clean_names ? t_.on : t_.off;
    case R_FPS: return settings_.show_fps ? t_.on : t_.off;
    case R_TOUCH: return settings_.touch ? t_.on : t_.off;
    case R_CONTROLS: return settings_.pad_map == default_pad_map ? t_.c_default : t_.c_custom;
    case R_UPDATE: return update_status_.empty() ? version_ + "  ·  " + t_.upd_check : update_status_;
    case R_LOG: return settings_.log ? t_.on : t_.off;
    default: return std::string();
    }
}

void App::change_setting(int row, int d) {
    if(row == R_SCREEN) settings_.screen^=1u;
    else if(row == R_ASPECT) settings_.aspect^=1u;
    else if(row == R_REGION) {
        static const unsigned order[]={0, 1, 4, 12};
        int k=0;
        for(int i=0;i < 4;++i) if(order[i] == settings_.region) k=i;
        settings_.region=order[(k + 4 + d) % 4];
    } else if(row == R_FRAMESKIP) settings_.frameskip=(settings_.frameskip + 3 + unsigned(d)) % 3;
    else if(row == R_NAMES) settings_.clean_names=!settings_.clean_names;
    else if(row == R_FPS) settings_.show_fps=!settings_.show_fps;
    else if(row == R_TOUCH) settings_.touch=!settings_.touch;
    else if(row == R_LOG) settings_.log=!settings_.log;
    else return;
    settings_changed_=true;
    save_settings();
}

Action App::settings_screen(uint32_t nav) {
    if(nav & B_UP) focus_=(focus_ + R_COUNT - 1) % R_COUNT;
    if(nav & B_DOWN) focus_=(focus_ + 1) % R_COUNT;
    if(nav & B_LEFT) change_setting(focus_, -1);
    if(nav & B_RIGHT) change_setting(focus_, 1);
    if(nav & B_A) {
        if(focus_ == R_FOLDER) open_folder(settings_.games_dir.empty() ? paths_.sd_root : settings_.games_dir);
        else if(focus_ == R_COVERS) {Action a;a.type=ActionType::DownloadCovers;return a;}
        else if(focus_ == R_UPDATE) {Action a;a.type=ActionType::Update;return a;}
        else if(focus_ == R_ABOUT) screen_=Screen::About;
        else if(focus_ == R_CONTROLS) open_controls(Screen::Settings);
        else change_setting(focus_, 1);
    }
    if(nav & (B_B | B_MINUS)) screen_=Screen::Browser;
    return Action{};
}

static bool under(const std::string &path, const std::string &root) {
    return !root.empty() && path.compare(0, root.size(), root) == 0;
}

bool App::on_usb(const std::string &path) const {return under(path, paths_.usb_root) || under(path, paths_.usb2_root);}

const std::string &App::root_of(const std::string &path) const {
    if(under(path, paths_.usb_root)) return paths_.usb_root;
    if(under(path, paths_.usb2_root)) return paths_.usb2_root;
    return paths_.sd_root;
}

/* 0.5.1: the storage devices other than the one holding path (SD card,
   first and second USB drive), in that order */
std::vector<const std::string *> App::other_devices(const std::string &path) const {
    std::vector<const std::string *> out;
    const std::string &own=root_of(path);
    for(const std::string *d : {&paths_.sd_root, &paths_.usb_root, &paths_.usb2_root})
        if(!d->empty() && d != &own) out.push_back(d);
    return out;
}

const char *App::device_name(const std::string &root) const {
    return &root == &paths_.usb_root ? t_.usb_drive : &root == &paths_.usb2_root ? t_.usb_drive2 : t_.sd_card;
}

/* "SD card/mercurygx2/games", "USB drive/games", "USB drive 2/games" */
std::string App::shown_path(const std::string &path) const {
    const std::string &root=root_of(path);
    std::string rest=path.size() > root.size() ? path.substr(root.size()) : std::string();
    if(!rest.empty() && rest[0] != '/') rest="/" + rest;
    return std::string(device_name(root)) + rest;
}

void App::open_folder(const std::string &path) {
    folder_path_=path;
    folders_=list_folders(path, folder_cues_);
    if(folders_.empty() && !folder_cues_ && path != root_of(path)) {
        /* missing folder: start from the card root */
        folder_path_=paths_.sd_root;
        folders_=list_folders(folder_path_, folder_cues_);
    }
    folder_focus_=0;folder_top_=0;
    screen_=Screen::Folder;dirty_=true;
}

Action App::folder_screen(uint32_t nav) {
    const std::string &root=root_of(folder_path_);
    const bool at_root=folder_path_ == root;
    /* 0.3.1: at a device root, the rows after "use this folder" open the
       other devices (0.5.1: up to two, SD card and the USB drives) */
    const auto others=at_root ? other_devices(folder_path_) : std::vector<const std::string *>{};
    const int extra=at_root ? 1 + int(others.size()) : 2;  // "use this folder" + other devices, or + "parent folder"
    const int rows=extra + int(folders_.size());
    if(nav & B_UP) folder_focus_=(folder_focus_ + rows - 1) % rows;
    if(nav & B_DOWN) folder_focus_=(folder_focus_ + 1) % rows;
    if(nav & (B_L | B_LEFT)) folder_focus_=std::max(0, folder_focus_ - 8);
    if(nav & (B_R | B_RIGHT)) folder_focus_=std::min(rows - 1, folder_focus_ + 8);
    if(folder_focus_ < folder_top_) folder_top_=folder_focus_;
    if(folder_focus_ > folder_top_ + 7) folder_top_=folder_focus_ - 7;
    auto use=[&]() {
        settings_.games_dir=folder_path_;welcome_=false;
        save_settings();rescan();
        screen_=Screen::Browser;
    };
    if(nav & B_Y) use();
    else if(nav & B_A) {
        if(folder_focus_ == 0) use();
        else if(!at_root && folder_focus_ == 1) open_folder(parent_folder(folder_path_, root));
        else if(at_root && folder_focus_ < extra) open_folder(*others[size_t(folder_focus_ - 1)]);
        else open_folder(folders_[size_t(folder_focus_ - extra)].path);
    } else if(nav & B_B) {
        if(!at_root) open_folder(parent_folder(folder_path_, root));
        else if(!welcome_) screen_=Screen::Settings;
    }
    return Action{};
}

namespace {
/* pause rows: resume, game screen, picture shape (0.3.1), frameskip,
   controller (0.4.1), disc (102, playlist games only), quit. Settings rows
   hold their R_ number, the others these: */
constexpr int P_RESUME=-1, P_CONTROLS=-2, P_DISC=-3, P_QUIT=-4;
int pause_row_count(int discs) {return discs > 1 ? 7 : 6;}
int pause_row(int k, int discs) {
    static const int six[6]={P_RESUME, R_SCREEN, R_ASPECT, R_FRAMESKIP, P_CONTROLS, P_QUIT};
    static const int seven[7]={P_RESUME, R_SCREEN, R_ASPECT, R_FRAMESKIP, P_CONTROLS, P_DISC, P_QUIT};
    return discs > 1 ? seven[k] : six[k];
}
}

Action App::pause_screen(uint32_t nav) {
    const int n=pause_row_count(pause_discs_);
    if(nav & B_UP) pause_focus_=(pause_focus_ + n - 1) % n;
    if(nav & B_DOWN) pause_focus_=(pause_focus_ + 1) % n;
    Action a;
    const int row=pause_row(pause_focus_, pause_discs_);
    const ActionType changed=row == R_FRAMESKIP ? ActionType::FrameskipChanged : ActionType::ScreenChanged;
    if((nav & (B_LEFT | B_RIGHT)) && row >= 0) {change_setting(row, (nav & B_RIGHT) ? 1 : -1);a.type=changed;}
    if((nav & (B_LEFT | B_RIGHT)) && row == P_DISC) {
        pause_pick_=(pause_pick_ + pause_discs_ + ((nav & B_RIGHT) ? 1 : -1)) % pause_discs_;dirty_=true;
    }
    if(nav & B_A) {
        if(row == P_RESUME) a.type=ActionType::Resume;
        else if(row == P_CONTROLS) {open_controls(Screen::Pause);return a;}
        else if(row == P_DISC) {
            /* 102: the lid opens now; the game resumes and the frontend
               inserts the chosen disc a moment later */
            if(pause_pick_ != pause_disc_) {a.type=ActionType::ChangeDisc;a.disc_index=pause_pick_;pause_disc_=pause_pick_;}
            return a;
        }
        else if(row >= 0) {change_setting(row, 1);a.type=changed;}
        else {a.type=ActionType::QuitGame;screen_=Screen::Browser;}
    }
    if(nav & (B_B | B_MINUS)) a.type=ActionType::Resume; /* - opens and closes the pause */
    return a;
}

void App::open_controls(Screen from) {
    controls_return_=from;controls_focus_=0;capturing_=false;
    screen_=Screen::Controls;dirty_=true;
}

/* 0.4.1: Saturn button rows: A waits for the Wii U button to give it (any
 * of A B X Y L R ZL ZR +; - cancels), left/right step through them and
 * "none". A Wii U button already used by another Saturn button is swapped. */
Action App::controls_screen(uint32_t nav, const UiInput &in) {
    if(capturing_) {
        static const struct {uint32_t ui;unsigned src;} keys[]={
            {B_A, P_A}, {B_B, P_B}, {B_X, P_X}, {B_Y, P_Y}, {B_L, P_L}, {B_R, P_R}, {B_ZL, P_ZL}, {B_ZR, P_ZR}, {B_PLUS, P_PLUS}};
        if(in.pressed & B_MINUS) {capturing_=false;dirty_=true;return Action{};}
        for(const auto &k : keys)
            if(in.pressed & k.ui) {
                pad_map_assign(settings_.pad_map, unsigned(controls_focus_), k.src);
                capturing_=false;dirty_=true;save_settings();
                break;
            }
        return Action{};
    }
    if(nav & B_UP) controls_focus_=(controls_focus_ + controls_rows - 1) % controls_rows;
    if(nav & B_DOWN) controls_focus_=(controls_focus_ + 1) % controls_rows;
    const bool button_row=controls_focus_ < int(saturn_button_count);
    if(button_row && (nav & (B_LEFT | B_RIGHT))) {
        const unsigned cur=settings_.pad_map[size_t(controls_focus_)];
        const unsigned next=(cur + pad_menu_sources + ((nav & B_RIGHT) ? 1u : pad_menu_sources - 1u)) % pad_menu_sources;
        pad_map_assign(settings_.pad_map, unsigned(controls_focus_), next);
        save_settings();
    }
    if(nav & B_A) {
        if(button_row) capturing_=true;
        else {settings_.pad_map=default_pad_map;save_settings();}
        dirty_=true;
    }
    if(nav & B_Y) {settings_.pad_map=default_pad_map;save_settings();dirty_=true;}
    if(nav & (B_B | B_MINUS)) {screen_=controls_return_;dirty_=true;}
    return Action{};
}

Action App::handle_tap(int id, int arg) {
    switch(id) {
    case H_CARD:
        if(arg == selected_) return activate_browser();
        selected_=arg;
        return Action{};
    case H_ROW:
        if(screen_ == Screen::Settings) {
            if(focus_ == arg) return settings_screen(B_A);
            focus_=arg;
        }
        return Action{};
    case H_LEFT: focus_=arg;change_setting(arg, -1);return Action{};
    case H_RIGHT: focus_=arg;change_setting(arg, 1);return Action{};
    case H_FOLDER:
        folder_focus_=arg;
        return folder_screen(B_A);
    case H_PAUSE:
        pause_focus_=arg;
        return pause_screen(B_A);
    case H_PLEFT: pause_focus_=arg;return pause_screen(B_LEFT);
    case H_PRIGHT: pause_focus_=arg;return pause_screen(B_RIGHT);
    case H_OK: screen_=dialog_return_;return Action{};
    case H_CROW:
        if(controls_focus_ == arg) return controls_screen(B_A, UiInput{});
        controls_focus_=arg;capturing_=false;
        return Action{};
    case H_CLEFT: controls_focus_=arg;return controls_screen(B_LEFT, UiInput{});
    case H_CRIGHT: controls_focus_=arg;return controls_screen(B_RIGHT, UiInput{});
    default: return Action{};
    }
}

/* ------------------------------------------------------------------ drawing
 * 0.3.0: the style of the icon: pixel-art moon and stars on a near-black
 * sky, greys and white, rectangles with stepped corners, a pixel font for
 * the wordmark, the clock and the region badges (text keeps the system
 * font: it has the accents). */

namespace {
/* panel with a one-unit border */
void panel(Canvas &c, Rect r, int u=4) {
    c.fill_pixel(r, u, c_panel);
    c.stroke_pixel(r, u, c_line);
}
/* focused row: lighter fill and a white border */
void focus_box(Canvas &c, Rect r) {
    c.fill_pixel(r, 3, c_panel_hi);
    c.stroke_pixel(r, 3, c_white);
}
}

void App::draw_background(Canvas &c) {
    /* the splash and the start screen have their own moon */
    const bool plain=screen_ == Screen::Splash || screen_ == Screen::Starting;
    Canvas &b=plain ? sky_ : background_;
    bool &ready=plain ? sky_ready_ : background_ready_;
    if(!ready) {
        draw_sky(b, !plain);
        /* 0.3.1: the header's moon and wordmark are part of the background
           of every screen with a header (pixel art: thousands of fills) */
        if(!plain) {draw_moon(b, 36, 20, 56);wordmark_w_=draw_wordmark(b, 110, 34, 4);}
        ready=true;
    }
    std::memcpy(c.pixels(), b.pixels(), size_t(W) * H * 4);
}

void App::draw_header(Canvas &c, const std::string &title) {
    int x=110;
    if(screen_ == Screen::Splash || screen_ == Screen::Starting) {draw_moon(c, 36, 20, 56);x+=draw_wordmark(c, x, 34, 4);}
    else x+=wordmark_w_;
    if(!title.empty()) {
        c.fill(Rect{x + 24, 34, 4, 28}, c_line);
        font_.draw(c, x + 46, 32, title, 28, c_dim);
    }
    int right=W - 44;
    if(!clock_.empty()) {
        const int w=pixel_text_width(clock_, 4);
        pixel_text(c, right - w, 34, clock_, 4, c_text, true);
        right-=w + 30;
    }
    if(!update_notice_.empty() && screen_ == Screen::Browser) {
        const std::string n=font_.fit(update_notice_, 21, 430);
        const int w=font_.measure(n, 21) + 28;
        const Rect r{right - w, 30, w, 36};
        c.fill_pixel(r, 2, c_panel_hi);
        c.stroke_pixel(r, 2, c_mid);
        font_.draw(c, r.x + 14, r.y + 6, n, 21, c_text);
    }
}

void App::draw_hints(Canvas &c, const std::vector<std::pair<std::string, std::string>> &hints) {
    c.fill(Rect{0, H - 58, W, 58}, rgb(0x040507, 215));
    for(int x=0;x < W;x+=8) c.fill(Rect{x, H - 58, 4, 2}, c_line); /* dotted pixel line */
    int x=44;
    for(const auto &h : hints) {
        const int start=x;
        const std::string &key=h.first;
        const int kw=std::max(32, font_.measure(key, 22, true) + 18);
        c.fill_pixel(Rect{x, H - 44, kw, 30}, 2, rgb(0xE8E9EC));
        c.fill(Rect{x + 4, H - 16, kw - 8, 2}, rgb(0x8E929B)); /* key depth */
        font_.draw(c, x + (kw - font_.measure(key, 22, true)) / 2, H - 42, key, 22, rgb(0x0A0B0E), true);
        x+=kw + 10;
        x+=font_.draw(c, x, H - 42, h.second, 24, c_text);
        uint32_t button=0;
        if(key == "A") button=B_A;
        else if(key == "B") button=B_B;
        else if(key == "X") button=B_X;
        else if(key == "Y") button=B_Y;
        else if(key == "+") button=B_PLUS;
        else if(key == "-") button=B_MINUS;
        if(button) hits_.push_back(Hit{Rect{start - 8, H - 56, x - start + 16, 56}, H_HINT, int(button)});
        x+=34;
    }
}

int App::badges_width(const Game &g) {
    const size_t n=region_badge(g.areas).size();
    return n ? int(n) * 46 - 8 : 0;
}

void App::draw_badges(Canvas &c, int x, int y, const Game &g) {
    for(char r : region_badge(g.areas)) {
        const char *label=r == 'J' ? "JP" : r == 'U' ? "US" : "EU";
        const Rect b{x, y, 38, 26};
        c.fill_pixel(b, 2, rgb(0x16181E));
        c.stroke_pixel(b, 2, c_dim);
        pixel_text(c, x + (38 - pixel_text_width(label, 2)) / 2, y + 6, label, 2, c_mid);
        x+=46;
    }
}

App::CoverEntry &App::cover_entry(const Game &g, bool load) {
    auto &e=covers_[g.path];
    e.used=++cover_clock_;
    if(!e.tried && load) {
        e.tried=true;
        const std::string base=paths_.covers_dir + "/";
        const std::string names[]={g.name, g.product};
        Image original;
        for(const auto &n : names) {
            if(n.empty()) continue;
            for(const char *ext : {".png", ".jpg", ".jpeg"})
                if(load_image(base + n + ext, original)) goto loaded;
        }
    loaded:;
        /* 0.3.1: reduced once; every card size is made from this */
        if(!original.empty()) e.base=(original.w > 320 || original.h > 320) ? fit_resize(original, 320, 320) : std::move(original);
        /* and the carousel's resting sizes made now, so that the frame where
           the carousel stops does not resample every card */
        if(!e.base.empty() && settings_.view == 0)
            for(const float ad : {0.f, 1.f, 2.f}) {
                const int size=carousel_card(ad), m=size - 2 * card_inset(size);
                e.scaled.emplace(long(m) * 4096 + m, fit_resize(e.base, m, m));
            }
        /* keep at most cover_cache covers */
        if(covers_.size() > cover_cache) {
            auto oldest=covers_.end();
            for(auto it=covers_.begin();it != covers_.end();++it)
                if(it->first != g.path && (oldest == covers_.end() || it->second.used < oldest->second.used)) oldest=it;
            if(oldest != covers_.end()) covers_.erase(oldest);
        }
    }
    return covers_[g.path];
}

bool App::has_cover(const Game &g) {return !cover_entry(g, !fast_nav()).base.empty();}

const Image *App::cover(const Game &g, int max_w, int max_h) {
    CoverEntry &e=cover_entry(g);
    if(e.base.empty()) return nullptr;
    const long key=long(max_w) * 4096 + max_h;
    auto it=e.scaled.find(key);
    if(it == e.scaled.end()) {
        if(e.scaled.size() >= 8) e.scaled.erase(e.scaled.begin());
        it=e.scaled.emplace(key, fit_resize(e.base, max_w, max_h)).first;
    }
    return &it->second;
}

/* title card: a grey slab with a moon rising, a few stars and the title */
void App::draw_title_face(Canvas &c, Rect r, const Game &g) {
    const int u=std::max(2, r.w / 90);
    const unsigned h=hash(g.name);
    const std::string name=display_name(g);
    const uint8_t lv=uint8_t(22 + h % 14);
    c.fill_pixel(r, u, Color{lv, lv, uint8_t(lv + 4), 255});
    c.clip(Rect{r.x + u, r.y + u, r.w - 2 * u, r.h - 2 * u});
    const int msize=moon_art_size() * std::max(1, r.w / 110);
    draw_moon(c, r.x + r.w - msize * 2 / 3, r.y - msize / 3, msize, 255, 150);
    unsigned seed=h;
    for(int k=0;k < 9;++k) {
        seed=seed * 1103515245u + 12345u;
        const int sx=r.x + int((seed >> 8) % unsigned(r.w)), sy=r.y + int((seed >> 16) % unsigned(r.h / 2));
        c.fill(Rect{sx, sy, u, u}, with_alpha(c_text, 90 + (seed >> 4) % 120));
    }
    c.gradient_v(Rect{r.x, r.y + r.h / 2, r.w, r.h / 2}, rgb(0x000000, 0), rgb(0x000000, 120));
    const int size=std::max(16, r.w / 10);
    const auto lines=font_.wrap(name, size, r.w - r.w / 6, 3);
    int y=r.y + r.h - r.h / 12 - int(lines.size()) * (size + 6);
    for(const auto &l : lines) {font_.draw(c, r.x + r.w / 12, y, l, size, c_text, true);y+=size + 6;}
    c.unclip();
    c.stroke_pixel(r, u, rgb(0x3A3E47));
}

/* 0.3.1: the title card drawn once per size into an image whose pixels
   outside the stepped corners are transparent */
const Image *App::title_face(const Game &g, int size, bool create) {
    CoverEntry &e=cover_entry(g, false); /* the callers read the cover first */
    const std::string name=display_name(g);
    if(e.face_name != name) {e.faces.clear();e.face_name=name;}
    auto it=e.faces.find(size);
    if(it != e.faces.end()) return &it->second;
    if(!create || size <= 0) return nullptr;
    if(e.faces.size() >= 8) e.faces.erase(e.faces.begin());
    Canvas tmp{static_cast<unsigned>(size), static_cast<unsigned>(size)};
    tmp.clear(Color{0, 0, 0, 255});
    draw_title_face(tmp, Rect{0, 0, size, size}, g);
    Image img;
    img.w=size;img.h=size;
    img.rgba.assign(tmp.pixels(), tmp.pixels() + size_t(size) * size * 4);
    const int u=std::max(1, std::min(std::max(2, size / 90), size / 4));
    auto clear=[&](int x0, int x1, int y) {for(int x=x0;x < x1;++x) img.rgba[(size_t(y) * size + x) * 4 + 3]=0;};
    for(int k=0;k < u;++k) {
        clear(0, 2 * u, k);clear(size - 2 * u, size, k);
        clear(0, u, u + k);clear(size - u, size, u + k);
        clear(0, u, size - 2 * u + k);clear(size - u, size, size - 2 * u + k);
        clear(0, 2 * u, size - u + k);clear(size - 2 * u, size, size - u + k);
    }
    return &e.faces.emplace(size, std::move(img)).first->second;
}

void App::draw_card(Canvas &c, Rect r, const Game &g, unsigned op, bool focused) {
    const int u=std::max(2, r.w / 90);
    /* 0.3.0: the cover fits inside the card (no crop), with a margin */
    const int inset=card_inset(r.w);
    /* 0.5.1: no cover read while the view moves or a direction repeats: a
       PNG/JPEG decode in the frame (tens of ms on the console) made every
       step of a held direction stutter. Those cards show the title until
       the view stops (or the idle read-ahead gets them). */
    CoverEntry &e=cover_entry(g, !fast_nav());
    if(!e.base.empty()) {
        c.fill_pixel(r, u, rgb(0x111318));
        const int mw=r.w - 2 * inset, mh=r.h - 2 * inset;
        const long key=long(mw) * 4096 + mh;
        auto it=e.scaled.find(key);
        if(it != e.scaled.end() || !moving_) {
            const Image *img=cover(g, mw, mh);
            c.draw_image(Rect{r.x + (r.w - img->w) / 2, r.y + (r.h - img->h) / 2, img->w, img->h}, img->rgba.data(), img->w, img->h);
        } else {
            /* moving: scaled from the base, the size fit_resize would give */
            const Image &b=e.base;
            const double s=std::min(double(mw) / b.w, double(mh) / b.h);
            const int w=std::max(1, int(b.w * s + 0.5)), h=std::max(1, int(b.h * s + 0.5));
            c.draw_image_scaled(Rect{r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h}, b.rgba.data(), b.w, b.h);
        }
        c.stroke_pixel(r, u, c_line);
    } else if(const Image *face=title_face(g, r.w, !moving_)) {
        c.draw_image(r, face->rgba.data(), face->w, face->h);
    } else {
        draw_title_face(c, r, g); /* moving: drawn directly (cheaper than scaling a face) */
    }
    if(op < 255) c.fill_pixel(r, u, with_alpha(palette::sky, 255 - op)); /* far cards fade into the sky */
    if(focused) c.stroke_pixel(Rect{r.x - 3 * u - 2, r.y - 3 * u - 2, r.w + 6 * u + 4, r.h + 6 * u + 4}, u + 1, c_white);
}

void App::draw_carousel(Canvas &c) {
    const auto &games=catalog_.games();
    const int n=int(games.size());
    /* far cards first, the centre one last */
    std::vector<std::pair<float, int>> order;
    for(int k=std::max(0, int(scroll_) - 4);k <= std::min(n - 1, int(scroll_) + 4);++k) order.push_back({-std::fabs(k - scroll_), k});
    std::sort(order.begin(), order.end());
    for(const auto &o : order) {
        const int k=o.second;
        const float d=k - scroll_, ad=std::fabs(d);
        const int size=carousel_card(ad);
        const float off=(ad <= 1 ? ad * 270.f : 270.f + (ad - 1) * 190.f) * (d < 0 ? -1.f : 1.f);
        const int cx=int(W / 2 + off), cy=300;
        const unsigned op=unsigned(255 - std::min(170.f, ad * 75.f));
        const Rect r{cx - size / 2, cy - size / 2, size, size};
        draw_card(c, r, games[size_t(k)], op, k == selected_ && ad < 0.5f);
        hits_.push_back(Hit{r, H_CARD, k});
    }
    if(n) {
        const Game &g=games[size_t(selected_)];
        const std::string name=font_.fit(display_name(g), 38, 1000);
        font_.draw(c, (W - font_.measure(name, 38, true)) / 2, 494, name, 38, c_text, true);
        std::string info=format(t_.count_fmt, unsigned(selected_ + 1), unsigned(n));
        if(!g.product.empty()) info=g.product + "   ·   " + info;
        const int iw=font_.measure(info, 24);
        const int bw=badges_width(g), gap=bw ? 16 : 0;
        const int x0=(W - iw - bw - gap) / 2;
        draw_badges(c, x0, 553, g);
        font_.draw(c, x0 + bw + gap, 554, info, 24, c_dim);
    }
}

void App::draw_grid(Canvas &c) {
    const auto &games=catalog_.games();
    const int n=int(games.size()), cols=5, card=198, gap=34;
    const int x0=(W - (cols * card + (cols - 1) * gap)) / 2;
    const int top=118, row_h=card + 70;
    c.clip(Rect{0, 96, W, H - 96 - 58});
    for(int k=0;k < n;++k) {
        const int row=k / cols, col=k % cols;
        const int y=top + int(std::floor((row - scroll_) * row_h));
        if(y < -card || y > H) continue;
        const Rect r{x0 + col * (card + gap), y, card, card};
        draw_card(c, r, games[size_t(k)], 255, k == selected_);
        if(has_cover(games[size_t(k)])) { /* title cards already show the name */
            const std::string name=font_.fit(display_name(games[size_t(k)]), 20, card);
            font_.draw(c, r.x + (card - font_.measure(name, 20)) / 2, y + card + 14, name, 20, k == selected_ ? c_text : c_dim);
        }
        hits_.push_back(Hit{r, H_CARD, k});
    }
    c.unclip();
}

void App::draw_list(Canvas &c) {
    const auto &games=catalog_.games();
    const int n=int(games.size()), row_h=62, x=48, w=700, top=108;
    c.clip(Rect{0, 96, W, H - 96 - 58});
    for(int k=0;k < n;++k) {
        const int y=top + int(std::floor((k - scroll_) * row_h));
        if(y < 40 || y > H) continue;
        const Rect r{x, y, w, row_h - 8};
        const bool f=k == selected_;
        if(f) focus_box(c, r);
        const Game &g=games[size_t(k)];
        font_.draw(c, x + 24, y + 13, font_.fit(display_name(g), 26, w - 170), 26, f ? c_text : c_dim, f);
        const int bw=badges_width(g);
        draw_badges(c, x + w - bw - 14, y + 14, g);
        hits_.push_back(Hit{r, H_CARD, k});
    }
    c.unclip();
    if(n) {
        const Game &g=games[size_t(selected_)];
        const Rect p{800, 112, 430, 530};
        panel(c, p);
        draw_card(c, Rect{855, 140, 320, 320}, g, 255, false);
        const auto lines=font_.wrap(display_name(g), 26, 380, 2);
        int y=482;
        for(const auto &l : lines) {font_.draw(c, 825, y, l, 26, c_text, true);y+=34;}
        draw_badges(c, 825, y + 8, g);
        if(!g.product.empty()) font_.draw(c, 825 + badges_width(g) + 16, y + 8, g.product, 22, c_dim);
    }
}

void App::draw_browser(Canvas &c) {
    const char *views[]={t_.carousel, t_.grid, t_.list};
    draw_header(c, t_.games);
    const auto &games=catalog_.games();
    if(games.empty()) {
        if(catalog_.scanning()) {
            font_.draw(c, (W - font_.measure(t_.scanning, 30)) / 2, 320, t_.scanning, 30, c_dim);
        } else {
            const Rect p{190, 210, 900, 250};
            panel(c, p);
            const std::string dir=font_.fit(settings_.games_dir, 26, 820);
            font_.draw(c, (W - font_.measure(t_.no_games, 30, true)) / 2, 250, t_.no_games, 30, c_text, true);
            font_.draw(c, (W - font_.measure(dir, 26)) / 2, 300, dir, 26, c_mid);
            const auto lines=font_.wrap(t_.no_games_hint, 24, 820, 2);
            int y=360;
            for(const auto &l : lines) {font_.draw(c, (W - font_.measure(l, 24)) / 2, y, l, 24, c_dim);y+=32;}
        }
        draw_hints(c, {{"Y", t_.change}, {"-", t_.settings}, {"+", t_.exit}});
        return;
    }
    if(settings_.view == 0) draw_carousel(c);
    else if(settings_.view == 1) draw_grid(c);
    else draw_list(c);
    draw_hints(c, {{"A", t_.play}, {"X", std::string(t_.view) + ": " + views[settings_.view % 3]}, {"-", t_.settings}, {"+", t_.exit}});
    if(settings_.view != 0) { /* 0.5.1: position in the list (the carousel shows it under the name) */
        const std::string count=format(t_.count_fmt, unsigned(selected_ + 1), unsigned(games.size()));
        font_.draw(c, W - 44 - font_.measure(count, 24), H - 42, count, 24, c_dim);
    }
}

/* pixel triangle (steps of 2 pixels) */
void App::draw_arrow(Canvas &c, int cx, int cy, int size, bool right, Color color) {
    size&=~1;
    for(int dy=-size;dy < size;dy+=2) {
        const int len=(size - std::abs(dy + 1)) & ~1;
        if(right) c.fill(Rect{cx - size / 2, cy + dy, len, 2}, color);
        else c.fill(Rect{cx + size / 2 - len, cy + dy, len, 2}, color);
    }
}

void App::draw_settings(Canvas &c) {
    draw_header(c, t_.settings);
    const char *labels[R_COUNT]={t_.s_screen, t_.s_aspect, t_.s_region, t_.s_frameskip, t_.s_fps, t_.s_touch, t_.s_controls, t_.s_folder, t_.s_covers, t_.s_names, t_.s_update, t_.s_log, t_.s_about};
    const char *descs[R_COUNT]={t_.s_screen_d, t_.s_aspect_d, t_.s_region_d, t_.s_frameskip_d, t_.s_fps_d, t_.s_touch_d, t_.s_controls_d, t_.s_folder_d, t_.s_covers_d, t_.s_names_d, t_.s_update_d, t_.s_log_d, t_.s_about_d};
    const Rect p{140, 90, 1000, 570};
    panel(c, p);
    constexpr int step=36, row_hgt=34; /* 0.4.1: 13 rows */
    for(int k=0;k < R_COUNT;++k) {
        const Rect r{p.x + 18, p.y + 10 + k * step, p.w - 36, row_hgt};
        const bool f=k == focus_;
        if(f) focus_box(c, r);
        font_.draw(c, r.x + 24, r.y + 5, labels[k], 25, f ? c_text : c_dim, f);
        hits_.push_back(Hit{r, H_ROW, k});
        const std::string v=setting_value(k);
        if(k == R_FOLDER || k == R_COVERS || k == R_UPDATE || k == R_ABOUT || k == R_CONTROLS) {
            const std::string vv=font_.fit(v, 23, 520);
            font_.draw(c, r.x + r.w - 56 - font_.measure(vv, 23), r.y + 7, vv, 23, f ? c_text : c_dim);
            draw_arrow(c, r.x + r.w - 28, r.y + r.h / 2, 10, true, f ? c_white : c_faint);
        } else {
            const int vw=font_.measure(v, 25, f);
            const int right=r.x + r.w - 30;
            font_.draw(c, right - 40 - vw, r.y + 6, v, 25, f ? c_text : c_dim, f);
            if(f) {
                draw_arrow(c, right - 70 - vw, r.y + r.h / 2, 10, false, c_white);
                draw_arrow(c, right - 12, r.y + r.h / 2, 10, true, c_white);
                hits_.push_back(Hit{Rect{right - 100 - vw, r.y, 60, r.h}, H_LEFT, k});
                hits_.push_back(Hit{Rect{right - 40, r.y, 50, r.h}, H_RIGHT, k});
            }
        }
    }
    const auto lines=font_.wrap(descs[focus_], 22, p.w - 80, 2);
    int y=p.y + p.h - 70;
    for(int x=p.x + 30;x < p.x + p.w - 30;x+=8) c.fill(Rect{x, y - 12, 4, 2}, c_line);
    for(const auto &l : lines) {font_.draw(c, p.x + 40, y, l, 22, c_dim);y+=29;}
    draw_hints(c, {{"A", t_.open}, {"<>", t_.change}, {"B", t_.back}});
}

void App::draw_folder(Canvas &c) {
    draw_header(c, t_.choose_folder);
    const std::string &root=root_of(folder_path_);
    const bool at_root=folder_path_ == root;
    const auto others=at_root ? other_devices(folder_path_) : std::vector<const std::string *>{};
    const Rect p{140, 106, 1000, 540};
    panel(c, p);
    int y0=p.y + 18;
    if(welcome_) {
        font_.draw(c, p.x + 30, y0, t_.welcome, 28, c_text, true);
        font_.draw(c, p.x + 30, y0 + 38, font_.fit(t_.welcome_hint, 22, p.w - 60), 22, c_dim);
        y0+=78;
    }
    const std::string shown=shown_path(folder_path_);
    font_.draw(c, p.x + 30, y0, font_.fit(shown, 24, p.w - 60), 24, c_mid);
    y0+=40;
    const int extra=at_root ? 1 + int(others.size()) : 2, rows=extra + int(folders_.size());
    const int visible=welcome_ ? 6 : 7;
    if(folder_focus_ > folder_top_ + visible - 1) folder_top_=folder_focus_ - visible + 1;
    for(int k=folder_top_;k < std::min(rows, folder_top_ + visible);++k) {
        const Rect r{p.x + 18, y0 + (k - folder_top_) * 54, p.w - 36, 48};
        const bool f=k == folder_focus_;
        if(f) focus_box(c, r);
        std::string label;
        Color col=f ? c_text : c_dim;
        if(k == 0) {
            label=std::string(t_.use_folder) + "  ·  " + (folder_cues_ == 1 ? std::string(t_.games_here_1) : folder_cues_ ? format(t_.games_here_n, folder_cues_) : std::string(t_.with_subfolders));
            col=f ? c_white : c_mid;
        } else if(!at_root && k == 1) label=std::string(".. ") + t_.up_folder;
        else if(at_root && k < extra) label=std::string("» ") + device_name(*others[size_t(k - 1)]);
        else label=folders_[size_t(k - extra)].name;
        font_.draw(c, r.x + 24, r.y + 10, font_.fit(label, 25, r.w - 48), 25, col, f);
        hits_.push_back(Hit{r, H_FOLDER, k});
    }
    std::vector<std::pair<std::string, std::string>> hints{{"A", t_.open}, {"Y", t_.use_folder}};
    if(!at_root || !welcome_) hints.push_back({"B", at_root ? t_.back : t_.up_folder});
    draw_hints(c, hints);
}

void App::draw_about(Canvas &c) {
    draw_header(c, t_.s_about);
    const Rect p{140, 106, 1000, 540};
    panel(c, p);
    draw_moon(c, p.x + 36, p.y + 30, 158);
    draw_wordmark(c, p.x + 226, p.y + 58, 6);
    font_.draw(c, p.x + 228, p.y + 124, std::string(t_.subtitle) + "  ·  " + version_, 24, c_dim);
    int y=p.y + 216;
    for(const char *para : {t_.about_text, t_.credits}) {
        for(const auto &l : font_.wrap(para, 25, p.w - 80, 4)) {font_.draw(c, p.x + 40, y, l, 25, c_text);y+=34;}
        y+=18;
    }
    draw_hints(c, {{"B", t_.back}});
}

void App::draw_pause(Canvas &c) {
    draw_header(c, t_.paused);
    const Rect p{290, 110, 700, 530};
    panel(c, p);
    font_.draw(c, p.x + 36, p.y + 28, font_.fit(pause_game_, 30, p.w - 72), 30, c_text, true);
    const int n=pause_row_count(pause_discs_), step=n > 6 ? 54 : 62, hgt=n > 6 ? 50 : 56;
    for(int k=0;k < n;++k) {
        const int role=pause_row(k, pause_discs_);
        const std::string label=role == P_RESUME ? std::string(t_.resume) : role == P_CONTROLS ? std::string(t_.s_controls) :
                                role == P_DISC ? std::string(t_.s_disc) : role == P_QUIT ? std::string(t_.quit_game) :
                                role == R_SCREEN ? std::string(t_.s_screen) : role == R_ASPECT ? std::string(t_.s_aspect) : std::string(t_.s_frameskip);
        const Rect r{p.x + 18, p.y + 84 + k * step, p.w - 36, hgt};
        const bool f=k == pause_focus_;
        if(f) focus_box(c, r);
        font_.draw(c, r.x + 26, r.y + (hgt - 32) / 2, label, 28, f ? c_text : c_dim, f);
        hits_.push_back(Hit{r, H_PAUSE, k});
        if(role == P_CONTROLS) draw_arrow(c, r.x + r.w - 28, r.y + r.h / 2, 10, true, f ? c_white : c_faint);
        if(role >= 0 || role == P_DISC) {
            std::string v;
            if(role == P_DISC) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), t_.disc_fmt, pause_pick_ + 1, pause_discs_);
                v=buf;
                if(pause_pick_ == pause_disc_) v+=std::string(" ") + t_.disc_in;
            } else v=setting_value(role);
            const int vw=font_.measure(v, 26, f), right=r.x + r.w - 30;
            font_.draw(c, right - 40 - vw, r.y + (hgt - 30) / 2, v, 26, f ? c_text : c_dim, f);
            if(f) {
                draw_arrow(c, right - 70 - vw, r.y + r.h / 2, 10, false, c_white);
                draw_arrow(c, right - 12, r.y + r.h / 2, 10, true, c_white);
                hits_.push_back(Hit{Rect{right - 100 - vw, r.y, 60, r.h}, H_PLEFT, k});
                hits_.push_back(Hit{Rect{right - 40, r.y, 50, r.h}, H_PRIGHT, k});
            }
        }
    }
    font_.draw(c, p.x + 36, p.y + p.h - 52, font_.fit(t_.pause_hint, 21, p.w - 72), 21, c_dim);
    draw_hints(c, {{"A", t_.open}, {"B", t_.resume}});
}

void App::draw_controls(Canvas &c) {
    draw_header(c, t_.s_controls);
    const Rect p{240, 90, 800, 570};
    panel(c, p);
    constexpr int step=41, row_hgt=38;
    for(int k=0;k < controls_rows;++k) {
        const Rect r{p.x + 18, p.y + 14 + k * step + (k == controls_rows - 1 ? 8 : 0), p.w - 36, row_hgt};
        const bool f=k == controls_focus_;
        if(f) focus_box(c, r);
        hits_.push_back(Hit{r, H_CROW, k});
        if(k == controls_rows - 1) {
            font_.draw(c, r.x + 24, r.y + 7, t_.c_defaults, 25, f ? c_text : c_dim, f);
            continue;
        }
        const std::string name=std::string("Saturn ") + saturn_buttons[k].name;
        font_.draw(c, r.x + 24, r.y + 7, name, 25, f ? c_text : c_dim, f);
        const unsigned src=settings_.pad_map[size_t(k)];
        const bool waiting=f && capturing_;
        const std::string v=waiting ? std::string("…") : src == P_NONE ? std::string(t_.c_none) : std::string("Wii U ") + pad_source_name(src);
        const int vw=font_.measure(v, 25, f), right=r.x + r.w - 30;
        font_.draw(c, right - 40 - vw, r.y + 7, v, 25, waiting ? c_white : f ? c_text : c_dim, f);
        if(f && !waiting) {
            draw_arrow(c, right - 70 - vw, r.y + r.h / 2, 10, false, c_white);
            draw_arrow(c, right - 12, r.y + r.h / 2, 10, true, c_white);
            hits_.push_back(Hit{Rect{right - 100 - vw, r.y, 60, r.h}, H_CLEFT, k});
            hits_.push_back(Hit{Rect{right - 40, r.y, 50, r.h}, H_CRIGHT, k});
        }
    }
    std::string desc=t_.s_controls_d;
    if(capturing_ && controls_focus_ < int(saturn_button_count)) {
        char buf[200];
        std::snprintf(buf, sizeof(buf), t_.c_press, saturn_buttons[controls_focus_].name);
        desc=buf;
    }
    const auto lines=font_.wrap(desc, 22, p.w - 80, 2);
    int y=p.y + p.h - 70;
    for(int x=p.x + 30;x < p.x + p.w - 30;x+=8) c.fill(Rect{x, y - 12, 4, 2}, c_line);
    for(const auto &l : lines) {font_.draw(c, p.x + 40, y, l, 22, capturing_ ? c_text : c_dim);y+=29;}
    if(capturing_) draw_hints(c, {{"-", t_.back}});
    else draw_hints(c, {{"A", t_.c_choose}, {"<>", t_.change}, {"Y", t_.c_defaults}, {"B", t_.back}});
}

void App::draw_dialog(Canvas &c) {
    draw_header(c, std::string());
    const Rect p{240, 200, 800, 280};
    c.fill_pixel(Rect{p.x + 8, p.y + 8, p.w, p.h}, 4, rgb(0x000000, 150)); /* hard pixel shadow */
    panel(c, p);
    c.fill(Rect{p.x + 8, p.y + 8, p.w - 16, 4}, c_white);
    font_.draw(c, p.x + 40, p.y + 40, dialog_title_, 32, c_text, true);
    int y=p.y + 100;
    for(const auto &l : font_.wrap(dialog_text_, 25, p.w - 80, 3)) {font_.draw(c, p.x + 40, y, l, 25, c_dim);y+=34;}
    const Rect ok{p.x + p.w - 180, p.y + p.h - 74, 140, 50};
    c.fill_pixel(ok, 3, rgb(0xE8E9EC));
    font_.draw(c, ok.x + (ok.w - font_.measure(t_.ok, 26, true)) / 2, ok.y + 10, t_.ok, 26, rgb(0x0A0B0E), true);
    hits_.push_back(Hit{ok, H_OK, 0});
    draw_hints(c, {{"A", t_.ok}});
}

void App::draw_splash(Canvas &c) {
    const double t=splash_;
    const unsigned op=unsigned(std::clamp(t / 0.5, 0.0, 1.0) * 255);
    const int size=moon_art_size() * 3;
    draw_moon(c, (W - size) / 2, 118, size, op);
    draw_wordmark(c, (W - wordmark_width(7)) / 2, 118 + size + 42, 7, op);
    const std::string sub=std::string(t_.subtitle) + "  ·  " + version_;
    font_.draw(c, (W - font_.measure(sub, 26)) / 2, 118 + size + 42 + 82, sub, 26, with_alpha(c_dim, op));
}

void App::render(Canvas &c) {
    hits_.clear();
    draw_background(c);
    switch(screen_) {
    case Screen::Splash: draw_splash(c);break;
    case Screen::Browser: draw_browser(c);break;
    case Screen::Settings: draw_settings(c);break;
    case Screen::Folder: draw_folder(c);break;
    case Screen::About: draw_about(c);break;
    case Screen::Pause: draw_pause(c);break;
    case Screen::Controls: draw_controls(c);break;
    case Screen::Dialog: draw_dialog(c);break;
    case Screen::Starting: {
        draw_header(c, std::string());
        draw_moon(c, (W - 158) / 2, 170, 158);
        const std::string name=font_.fit(starting_name_, 36, 1000);
        font_.draw(c, (W - font_.measure(name, 36, true)) / 2, 370, name, 36, c_text, true);
        font_.draw(c, (W - font_.measure(t_.starting, 28)) / 2, 430, t_.starting, 28, c_dim);
        break;
    }
    }
    dirty_=false;
}

}
