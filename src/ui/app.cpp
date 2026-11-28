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
const Color c_text=rgb(0xEEF2FF), c_dim=rgb(0x98A4C8), c_accent=rgb(0x4C8DFF), c_ring=rgb(0xF5A524);
const Color c_panel=rgb(0x0F1734, 236), c_panel_hi=rgb(0x1B2B5E), c_line=rgb(0x2A3A70);
constexpr double repeat_delay=0.38, repeat_rate=0.075;

enum HitId {H_CARD=1, H_HINT, H_ROW, H_LEFT, H_RIGHT, H_FOLDER, H_PAUSE, H_OK, H_PLEFT, H_PRIGHT};

Color hsv(float h, float s, float v) {
    const float c=v * s, x=c * (1 - std::fabs(std::fmod(h / 60.f, 2.f) - 1)), m=v - c;
    float r=0, g=0, b=0;
    if(h < 60) {r=c;g=x;} else if(h < 120) {r=x;g=c;} else if(h < 180) {g=c;b=x;}
    else if(h < 240) {g=x;b=c;} else if(h < 300) {r=x;b=c;} else {r=c;b=x;}
    return Color{uint8_t((r + m) * 255), uint8_t((g + m) * 255), uint8_t((b + m) * 255), 255};
}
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
std::string format(const char *fmt, unsigned a, unsigned b=0) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), fmt, a, b);
    return buf;
}
}

App::App(Font &font, Settings &settings, Paths paths, Lang lang, std::string version)
    : font_(font), settings_(settings), paths_(std::move(paths)), t_(text(lang)), version_(std::move(version)), background_(W, H) {
    if(settings_.games_dir.empty()) {
        /* first start: the conventional folder if it has games, else ask */
        const std::string def=paths_.app_root + "/games";
        unsigned cues=0;
        const auto sub=list_folders(def, cues);
        if(cues || !sub.empty()) settings_.games_dir=def;
        else welcome_=true;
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

void App::covers_changed() {
    /* look again for the games that had no cover */
    for(auto &e : covers_) if(e.second.original.empty()) e.second.tried=false;
    dirty_=true;
}

void App::enter_pause(const std::string &game) {
    pause_game_=game;pause_focus_=0;screen_=Screen::Pause;dirty_=true;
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
    if(in.pressed & dirs) {repeat_button_=in.pressed & dirs;repeat_time_=0;}
    else if(held && (held & repeat_button_)) {
        repeat_time_+=dt;
        if(repeat_time_ >= repeat_delay) {nav|=repeat_button_ & held;repeat_time_-=repeat_rate;}
    } else repeat_button_=0;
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
            for(size_t k=0;k < g.size();++k) if(g[k].path == settings_.last_game) {selected_=int(k);scroll_=float(k);}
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
    if(std::fabs(diff) > 0.002f) {scroll_+=diff * float(std::min(1.0, dt * 12));dirty_=true;}
    else scroll_=target;
    return a;
}

Action App::boot(const Game &g) {
    const unsigned region=settings_.region ? settings_.region : region_for(g.areas);
    const std::string bios=paths_.bios_dir + "/" + bios_file(region);
    if(!file_exists(bios)) {
        char msg[200];
        std::snprintf(msg, sizeof(msg), t_.bios_missing_hint, bios_file(region));
        show_error(t_.bios_missing, msg);
        return Action{};
    }
    settings_.last_game=g.path;
    save_settings();
    pending_.type=ActionType::Boot;pending_.disc=g.path;pending_.bios=bios;pending_.name=g.name;pending_.region=region;
    starting_name_=g.name;starting_frames_=0;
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
        scroll_=settings_.view == 0 ? float(selected_) : settings_.view == 1 ? float(selected_ / 5) : float(std::max(0, selected_ - 3));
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
    case 0: return settings_.screen ? t_.gamepad : t_.tv;
    case 1: return settings_.region == 1 ? t_.r_jp : settings_.region == 4 ? t_.r_na : settings_.region == 12 ? t_.r_eu : t_.r_auto;
    case 2: return settings_.frameskip == 1 ? t_.fs1 : settings_.frameskip == 2 ? t_.fs2 : t_.off;
    case 3: return settings_.games_dir.empty() ? std::string("—") : settings_.games_dir.substr(std::min(settings_.games_dir.size(), paths_.sd_root.size()));
    case 4: return cover_status_.empty() ? std::string(t_.covers_get) : cover_status_;
    case 5: return settings_.log ? t_.on : t_.off;
    default: return std::string();
    }
}

void App::change_setting(int row, int d) {
    if(row == 0) settings_.screen^=1u;
    else if(row == 1) {
        static const unsigned order[]={0, 1, 4, 12};
        int k=0;
        for(int i=0;i < 4;++i) if(order[i] == settings_.region) k=i;
        settings_.region=order[(k + 4 + d) % 4];
    } else if(row == 2) settings_.frameskip=(settings_.frameskip + 3 + unsigned(d)) % 3;
    else if(row == 5) settings_.log=!settings_.log;
    else return;
    settings_changed_=true;
    save_settings();
}

Action App::settings_screen(uint32_t nav) {
    constexpr int rows=7;
    if(nav & B_UP) focus_=(focus_ + rows - 1) % rows;
    if(nav & B_DOWN) focus_=(focus_ + 1) % rows;
    if(nav & B_LEFT) change_setting(focus_, -1);
    if(nav & B_RIGHT) change_setting(focus_, 1);
    if(nav & B_A) {
        if(focus_ == 3) open_folder(settings_.games_dir.empty() ? paths_.sd_root : settings_.games_dir);
        else if(focus_ == 4) {Action a;a.type=ActionType::DownloadCovers;return a;}
        else if(focus_ == 6) screen_=Screen::About;
        else change_setting(focus_, 1);
    }
    if(nav & (B_B | B_MINUS)) screen_=Screen::Browser;
    return Action{};
}

void App::open_folder(const std::string &path) {
    folder_path_=path;
    folders_=list_folders(path, folder_cues_);
    if(folders_.empty() && !folder_cues_ && path != paths_.sd_root) {
        /* missing folder: start from the card root */
        folder_path_=paths_.sd_root;
        folders_=list_folders(folder_path_, folder_cues_);
    }
    folder_focus_=0;folder_top_=0;
    screen_=Screen::Folder;dirty_=true;
}

Action App::folder_screen(uint32_t nav) {
    const bool at_root=folder_path_ == paths_.sd_root;
    const int extra=at_root ? 1 : 2;  // "use this folder" (+ "parent folder")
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
        else if(!at_root && folder_focus_ == 1) open_folder(parent_folder(folder_path_, paths_.sd_root));
        else open_folder(folders_[size_t(folder_focus_ - extra)].path);
    } else if(nav & B_B) {
        if(!at_root) open_folder(parent_folder(folder_path_, paths_.sd_root));
        else if(!welcome_) screen_=Screen::Settings;
    }
    return Action{};
}

Action App::pause_screen(uint32_t nav) {
    if(nav & B_UP) pause_focus_=(pause_focus_ + 3) % 4;
    if(nav & B_DOWN) pause_focus_=(pause_focus_ + 1) % 4;
    Action a;
    if(nav & (B_LEFT | B_RIGHT)) {
        const int d=(nav & B_RIGHT) ? 1 : -1;
        if(pause_focus_ == 1) {change_setting(0, d);a.type=ActionType::ScreenChanged;}
        if(pause_focus_ == 2) {change_setting(2, d);a.type=ActionType::FrameskipChanged;}
    }
    if(nav & B_A) {
        if(pause_focus_ == 0) a.type=ActionType::Resume;
        else if(pause_focus_ == 1) {change_setting(0, 1);a.type=ActionType::ScreenChanged;}
        else if(pause_focus_ == 2) {change_setting(2, 1);a.type=ActionType::FrameskipChanged;}
        else {a.type=ActionType::QuitGame;screen_=Screen::Browser;}
    }
    if(nav & (B_B | B_MINUS)) a.type=ActionType::Resume; /* - opens and closes the pause */
    return a;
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
    default: return Action{};
    }
}

/* ------------------------------------------------------------------ drawing */

void App::draw_background(Canvas &c) {
    if(!background_ready_) {
        Canvas &b=background_;
        b.gradient_v(Rect{0, 0, W, H}, background_top(), background_bottom());
        unsigned seed=12345;
        for(int k=0;k < 160;++k) {
            seed=seed * 1103515245u + 12345u;const int x=int((seed >> 8) % W);
            seed=seed * 1103515245u + 12345u;const int y=int((seed >> 8) % H);
            seed=seed * 1103515245u + 12345u;
            b.disc(float(x), float(y), 0.6f + float((seed >> 8) % 100) / 90.f, with_alpha(c_text, 40 + (seed >> 16) % 90));
        }
        /* a large, faint ringed planet in the corner */
        const float cx=1090, cy=760, r=300;
        b.clip(Rect{0, 0, W, int(cy)});
        b.ring(cx, cy, 560, 150, 14, with_alpha(c_ring, 40));
        b.ring(cx, cy, 610, 168, 4, with_alpha(c_ring, 26));
        b.unclip();
        b.disc(cx, cy, r, rgb(0x0D1A45));
        b.disc(cx - 40, cy - 40, r - 60, rgb(0x112157, 120));
        b.clip(Rect{0, int(cy), W, H});
        b.ring(cx, cy, 560, 150, 14, with_alpha(c_ring, 40));
        b.unclip();
        background_ready_=true;
    }
    std::memcpy(c.pixels(), background_.pixels(), size_t(W) * H * 4);
}

void App::draw_logo(Canvas &c, int x, int y, int size, unsigned op) {ui::draw_logo(c, x, y, size, op);}

void App::draw_header(Canvas &c, const std::string &title) {
    draw_logo(c, 34, 18, 54, 255);
    int x=104;
    x+=font_.draw(c, x, 24, "Mercury", 36, c_text, true);
    x+=font_.draw(c, x, 24, "GX2", 36, c_accent, true);
    if(!title.empty()) {
        c.fill(Rect{x + 22, 30, 2, 34}, c_line);
        font_.draw(c, x + 42, 30, title, 28, c_dim);
    }
    if(!clock_.empty()) {
        const int w=font_.measure(clock_, 28);
        font_.draw(c, W - 44 - w, 30, clock_, 28, c_text);
    }
}

void App::draw_hints(Canvas &c, const std::vector<std::pair<std::string, std::string>> &hints) {
    c.fill(Rect{0, H - 58, W, 58}, rgb(0x02040B, 170));
    c.fill(Rect{0, H - 58, W, 1}, c_line);
    int x=44;
    for(const auto &h : hints) {
        const int start=x;
        const std::string &key=h.first;
        const int kw=std::max(30, font_.measure(key, 22) + 16);
        c.fill_round(Rect{x, H - 44, kw, 30}, 15, rgb(0xDDE5FF));
        font_.draw(c, x + (kw - font_.measure(key, 22)) / 2, H - 41, key, 22, rgb(0x0B1230), true);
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

void App::draw_badges(Canvas &c, int x, int y, const Game &g, int size) {
    const std::string badge=region_badge(g.areas);
    for(char r : badge) {
        const char *label=r == 'J' ? "JP" : r == 'U' ? "US" : "EU";
        const Color col=r == 'J' ? rgb(0xE04A5F) : r == 'U' ? rgb(0x3F7BEF) : rgb(0x2FA36B);
        const int w=font_.measure(label, size) + size;
        c.fill_round(Rect{x, y, w, size + 10}, (size + 10) / 2, col);
        font_.draw(c, x + size / 2, y + 4, label, size, c_text, true);
        x+=w + 8;
    }
}

const Image *App::cover(const Game &g, int size) {
    auto &e=covers_[g.path];
    e.used=++cover_clock_;
    if(!e.tried) {
        e.tried=true;
        const std::string base=paths_.covers_dir + "/";
        const std::string names[]={g.name, g.product};
        for(const auto &n : names) {
            if(n.empty()) continue;
            for(const char *ext : {".png", ".jpg", ".jpeg"})
                if(load_image(base + n + ext, e.original)) goto loaded;
        }
    loaded:;
        /* keep at most 48 covers */
        if(covers_.size() > 48) {
            auto oldest=covers_.end();
            for(auto it=covers_.begin();it != covers_.end();++it)
                if(it->first != g.path && (oldest == covers_.end() || it->second.used < oldest->second.used)) oldest=it;
            if(oldest != covers_.end()) covers_.erase(oldest);
        }
    }
    auto &again=covers_[g.path];
    if(again.original.empty()) return nullptr;
    auto it=again.scaled.find(size);
    if(it == again.scaled.end()) {
        if(again.scaled.size() > 3) again.scaled.clear();
        it=again.scaled.emplace(size, cover_resize(again.original, size, size)).first;
    }
    return &it->second;
}

void App::draw_card(Canvas &c, Rect r, const Game &g, unsigned op, bool focused) {
    const int radius=std::max(8, r.w / 16);
    if(focused) c.shadow(r, radius, 14, 140);
    if(const Image *img=cover(g, r.w)) {
        c.draw_image(r, img->rgba.data(), img->w, img->h, op, radius);
    } else {
        /* title card: a colour from the name, the ring motif and the title */
        const float hue=float(hash(g.name) % 360);
        c.clip(r);
        c.fill_round(r, radius, with_alpha(hsv(hue, 0.55f, 0.42f), op));
        c.gradient_v(Rect{r.x, r.y + r.h / 2, r.w, r.h / 2}, rgb(0x000000, 0), rgb(0x000000, uint8_t(110 * op / 255)));
        c.ring(r.x + r.w * 0.78f, r.y + r.h * 0.26f, r.w * 0.44f, r.w * 0.12f, std::max(2.f, r.w / 60.f), with_alpha(c_text, 46 * op / 255));
        c.disc(r.x + r.w * 0.78f, r.y + r.h * 0.26f, r.w * 0.16f, with_alpha(c_text, 36 * op / 255));
        const int size=std::max(16, r.w / 10);
        const auto lines=font_.wrap(g.name, size, r.w - r.w / 6, 3);
        int y=r.y + r.h - r.h / 12 - int(lines.size()) * (size + 6);
        for(const auto &l : lines) {font_.draw(c, r.x + r.w / 12, y, l, size, with_alpha(c_text, op), true);y+=size + 6;}
        c.unclip();
    }
    if(focused) c.stroke_round(Rect{r.x - 5, r.y - 5, r.w + 10, r.h + 10}, radius + 5, 4, c_accent);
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
        const int size=int(330 * std::max(0.55f, 1.f - 0.26f * std::min(ad, 1.7f)));
        const float off=(ad <= 1 ? ad * 270.f : 270.f + (ad - 1) * 190.f) * (d < 0 ? -1.f : 1.f);
        const int cx=int(W / 2 + off), cy=300;
        const unsigned op=unsigned(255 - std::min(180.f, ad * 80.f));
        const Rect r{cx - size / 2, cy - size / 2, size, size};
        draw_card(c, r, games[size_t(k)], op, k == selected_ && ad < 0.5f);
        hits_.push_back(Hit{r, H_CARD, k});
    }
    if(n) {
        const Game &g=games[size_t(selected_)];
        const std::string name=font_.fit(g.name, 38, 1000);
        font_.draw(c, (W - font_.measure(name, 38, true)) / 2, 494, name, 38, c_text, true);
        std::string info=format(t_.count_fmt, unsigned(selected_ + 1), unsigned(n));
        if(!g.product.empty()) info=g.product + "   ·   " + info;
        const int iw=font_.measure(info, 24);
        const int bw=int(region_badge(g.areas).size()) * 58;
        const int x0=(W - iw - bw) / 2;
        draw_badges(c, x0, 552, g, 20);
        font_.draw(c, x0 + bw, 554, info, 24, c_dim);
    }
}

void App::draw_grid(Canvas &c) {
    const auto &games=catalog_.games();
    const int n=int(games.size()), cols=5, card=198, gap=34;
    const int x0=(W - (cols * card + (cols - 1) * gap)) / 2;
    const int top=112, row_h=card + 70;
    c.clip(Rect{0, 96, W, H - 96 - 58});
    for(int k=0;k < n;++k) {
        const int row=k / cols, col=k % cols;
        const int y=top + int((row - scroll_) * row_h);
        if(y < -card || y > H) continue;
        const Rect r{x0 + col * (card + gap), y, card, card};
        draw_card(c, r, games[size_t(k)], 255, k == selected_);
        if(cover(games[size_t(k)], card)) { /* title cards already show the name */
            const std::string name=font_.fit(games[size_t(k)].name, 20, card);
            font_.draw(c, r.x + (card - font_.measure(name, 20)) / 2, y + card + 12, name, 20, k == selected_ ? c_text : c_dim);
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
        const int y=top + int((k - scroll_) * row_h);
        if(y < 40 || y > H) continue;
        const Rect r{x, y, w, row_h - 8};
        if(k == selected_) {c.fill_round(r, 12, c_panel_hi);c.fill_round(Rect{x, y + 8, 5, row_h - 24}, 2, c_accent);}
        const Game &g=games[size_t(k)];
        font_.draw(c, x + 22, y + 13, font_.fit(g.name, 26, w - 170), 26, k == selected_ ? c_text : c_dim, k == selected_);
        const int bw=int(region_badge(g.areas).size()) * 58;
        draw_badges(c, x + w - bw - 10, y + 12, g, 18);
        hits_.push_back(Hit{r, H_CARD, k});
    }
    c.unclip();
    if(n) {
        const Game &g=games[size_t(selected_)];
        const Rect panel{800, 112, 430, 530};
        c.fill_round(panel, 20, c_panel);
        draw_card(c, Rect{855, 140, 320, 320}, g, 255, false);
        const auto lines=font_.wrap(g.name, 26, 380, 2);
        int y=482;
        for(const auto &l : lines) {font_.draw(c, 825, y, l, 26, c_text, true);y+=34;}
        draw_badges(c, 825, y + 6, g, 18);
        if(!g.product.empty()) font_.draw(c, 825 + int(region_badge(g.areas).size()) * 58, y + 8, g.product, 22, c_dim);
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
            c.fill_round(p, 24, c_panel);
            const std::string dir=font_.fit(settings_.games_dir, 26, 820);
            font_.draw(c, (W - font_.measure(t_.no_games, 30)) / 2, 250, t_.no_games, 30, c_text, true);
            font_.draw(c, (W - font_.measure(dir, 26)) / 2, 300, dir, 26, c_accent);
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
}

void App::draw_arrow(Canvas &c, int cx, int cy, int size, bool right, Color color) {
    for(int dy=-size;dy <= size;++dy) {
        const int len=size - std::abs(dy);
        if(right) c.fill(Rect{cx - size / 2, cy + dy, len, 1}, color);
        else c.fill(Rect{cx + size / 2 - len, cy + dy, len, 1}, color);
    }
}

void App::draw_settings(Canvas &c) {
    draw_header(c, t_.settings);
    const char *labels[]={t_.s_screen, t_.s_region, t_.s_frameskip, t_.s_folder, t_.s_covers, t_.s_log, t_.s_about};
    const char *descs[]={t_.s_screen_d, t_.s_region_d, t_.s_frameskip_d, t_.s_folder_d, t_.s_covers_d, t_.s_log_d, t_.s_about_d};
    const Rect panel{140, 90, 1000, 572};
    c.fill_round(panel, 24, c_panel);
    for(int k=0;k < 7;++k) {
        const Rect r{panel.x + 20, panel.y + 14 + k * 64, panel.w - 40, 58};
        const bool f=k == focus_;
        if(f) {c.fill_round(r, 14, c_panel_hi);c.fill_round(Rect{r.x, r.y + 12, 5, r.h - 24}, 2, c_accent);}
        font_.draw(c, r.x + 26, r.y + 15, labels[k], 28, f ? c_text : c_dim, f);
        hits_.push_back(Hit{r, H_ROW, k});
        const std::string v=setting_value(k);
        if(k == 3 || k == 4 || k == 6) {
            const std::string vv=font_.fit(v, 24, 470);
            font_.draw(c, r.x + r.w - 60 - font_.measure(vv, 24), r.y + 17, vv, 24, f ? c_accent : c_dim);
            draw_arrow(c, r.x + r.w - 30, r.y + r.h / 2, 9, true, f ? c_text : c_dim);
        } else {
            const int vw=font_.measure(v, 26, f);
            const int right=r.x + r.w - 30;
            font_.draw(c, right - 40 - vw, r.y + 16, v, 26, f ? c_text : c_dim, f);
            if(f) {
                draw_arrow(c, right - 70 - vw, r.y + r.h / 2, 10, false, c_accent);
                draw_arrow(c, right - 12, r.y + r.h / 2, 10, true, c_accent);
                hits_.push_back(Hit{Rect{right - 100 - vw, r.y, 60, r.h}, H_LEFT, k});
                hits_.push_back(Hit{Rect{right - 40, r.y, 50, r.h}, H_RIGHT, k});
            }
        }
    }
    const auto lines=font_.wrap(descs[focus_], 23, panel.w - 80, 2);
    int y=panel.y + panel.h - 76;
    c.fill(Rect{panel.x + 30, y - 14, panel.w - 60, 1}, c_line);
    for(const auto &l : lines) {font_.draw(c, panel.x + 40, y, l, 23, c_dim);y+=30;}
    draw_hints(c, {{"A", t_.open}, {"<>", t_.change}, {"B", t_.back}});
}

void App::draw_folder(Canvas &c) {
    draw_header(c, t_.choose_folder);
    const bool at_root=folder_path_ == paths_.sd_root;
    const Rect panel{140, 106, 1000, 540};
    c.fill_round(panel, 24, c_panel);
    int y0=panel.y + 18;
    if(welcome_) {
        font_.draw(c, panel.x + 30, y0, t_.welcome, 28, c_text, true);
        font_.draw(c, panel.x + 30, y0 + 38, font_.fit(t_.welcome_hint, 22, panel.w - 60), 22, c_dim);
        y0+=78;
    }
    const std::string shown=folder_path_.size() > paths_.sd_root.size() ? std::string(t_.sd_card) + folder_path_.substr(paths_.sd_root.size()) : std::string(t_.sd_card);
    font_.draw(c, panel.x + 30, y0, font_.fit(shown, 24, panel.w - 60), 24, c_accent);
    y0+=40;
    const int extra=at_root ? 1 : 2, rows=extra + int(folders_.size());
    const int visible=welcome_ ? 6 : 7;
    if(folder_focus_ > folder_top_ + visible - 1) folder_top_=folder_focus_ - visible + 1;
    for(int k=folder_top_;k < std::min(rows, folder_top_ + visible);++k) {
        const Rect r{panel.x + 20, y0 + (k - folder_top_) * 54, panel.w - 40, 48};
        const bool f=k == folder_focus_;
        if(f) {c.fill_round(r, 12, c_panel_hi);c.fill_round(Rect{r.x, r.y + 10, 5, r.h - 20}, 2, c_accent);}
        std::string label;
        Color col=f ? c_text : c_dim;
        if(k == 0) {
            label=std::string(t_.use_folder) + "  ·  " + (folder_cues_ == 1 ? std::string(t_.games_here_1) : folder_cues_ ? format(t_.games_here_n, folder_cues_) : std::string(t_.with_subfolders));
            col=f ? c_accent : col;
        } else if(!at_root && k == 1) label=std::string(".. ") + t_.up_folder;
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
    const Rect panel{140, 106, 1000, 540};
    c.fill_round(panel, 24, c_panel);
    draw_logo(c, panel.x + 40, panel.y + 30, 120, 255);
    int x=panel.x + 190;
    x+=font_.draw(c, x, panel.y + 52, "Mercury", 52, c_text, true);
    font_.draw(c, x, panel.y + 52, "GX2", 52, c_accent, true);
    font_.draw(c, panel.x + 192, panel.y + 116, std::string(t_.subtitle) + "  ·  " + version_, 24, c_dim);
    int y=panel.y + 190;
    for(const char *para : {t_.about_text, t_.credits}) {
        for(const auto &l : font_.wrap(para, 25, panel.w - 80, 4)) {font_.draw(c, panel.x + 40, y, l, 25, c_text);y+=34;}
        y+=18;
    }
    draw_hints(c, {{"B", t_.back}});
}

void App::draw_pause(Canvas &c) {
    draw_header(c, t_.paused);
    const Rect panel{290, 130, 700, 470};
    c.fill_round(panel, 24, c_panel);
    font_.draw(c, panel.x + 36, panel.y + 28, font_.fit(pause_game_, 30, panel.w - 72), 30, c_text, true);
    const std::string rows[]={t_.resume, std::string(t_.s_screen), std::string(t_.s_frameskip), t_.quit_game};
    for(int k=0;k < 4;++k) {
        const Rect r{panel.x + 20, panel.y + 90 + k * 70, panel.w - 40, 60};
        const bool f=k == pause_focus_;
        if(f) {c.fill_round(r, 14, c_panel_hi);c.fill_round(Rect{r.x, r.y + 12, 5, r.h - 24}, 2, c_accent);}
        font_.draw(c, r.x + 26, r.y + 14, rows[k], 28, f ? c_text : c_dim, f);
        hits_.push_back(Hit{r, H_PAUSE, k});
        if(k == 1 || k == 2) {
            const std::string v=setting_value(k == 1 ? 0 : 2);
            const int vw=font_.measure(v, 26, f), right=r.x + r.w - 30;
            font_.draw(c, right - 40 - vw, r.y + 15, v, 26, f ? c_text : c_dim, f);
            if(f) {
                draw_arrow(c, right - 70 - vw, r.y + r.h / 2, 10, false, c_accent);
                draw_arrow(c, right - 12, r.y + r.h / 2, 10, true, c_accent);
                hits_.push_back(Hit{Rect{right - 100 - vw, r.y, 60, r.h}, H_PLEFT, k});
                hits_.push_back(Hit{Rect{right - 40, r.y, 50, r.h}, H_PRIGHT, k});
            }
        }
    }
    font_.draw(c, panel.x + 36, panel.y + panel.h - 52, font_.fit(t_.pause_hint, 21, panel.w - 72), 21, c_dim);
    draw_hints(c, {{"A", t_.open}, {"B", t_.resume}});
}

void App::draw_dialog(Canvas &c) {
    draw_header(c, std::string());
    const Rect panel{240, 200, 800, 280};
    c.shadow(panel, 24, 16, 160);
    c.fill_round(panel, 24, c_panel);
    c.fill_round(Rect{panel.x, panel.y, panel.w, 8}, 4, c_ring);
    font_.draw(c, panel.x + 40, panel.y + 40, dialog_title_, 32, c_text, true);
    int y=panel.y + 100;
    for(const auto &l : font_.wrap(dialog_text_, 25, panel.w - 80, 3)) {font_.draw(c, panel.x + 40, y, l, 25, c_dim);y+=34;}
    const Rect ok{panel.x + panel.w - 180, panel.y + panel.h - 74, 140, 50};
    c.fill_round(ok, 25, c_accent);
    font_.draw(c, ok.x + (ok.w - font_.measure(t_.ok, 26)) / 2, ok.y + 10, t_.ok, 26, c_text, true);
    hits_.push_back(Hit{ok, H_OK, 0});
    draw_hints(c, {{"A", t_.ok}});
}

void App::draw_splash(Canvas &c) {
    const double t=splash_;
    const unsigned op=unsigned(std::clamp(t / 0.5, 0.0, 1.0) * 255);
    const int size=220;
    draw_logo(c, W / 2 - size / 2, 170, size, op);
    const int w=font_.measure("Mercury", 72) + font_.measure("GX2", 72);
    int x=(W - w) / 2;
    x+=font_.draw(c, x, 430, "Mercury", 72, with_alpha(c_text, op), true);
    font_.draw(c, x, 430, "GX2", 72, with_alpha(c_accent, op), true);
    const std::string sub=std::string(t_.subtitle) + "  ·  " + version_;
    font_.draw(c, (W - font_.measure(sub, 26)) / 2, 530, sub, 26, with_alpha(c_dim, op));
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
    case Screen::Dialog: draw_dialog(c);break;
    case Screen::Starting: {
        draw_header(c, std::string());
        const std::string name=font_.fit(starting_name_, 36, 1000);
        font_.draw(c, (W - font_.measure(name, 36)) / 2, 300, name, 36, c_text, true);
        font_.draw(c, (W - font_.measure(t_.starting, 28)) / 2, 360, t_.starting, 28, c_dim);
        break;
    }
    }
    dirty_=false;
}

}
