// SPDX-License-Identifier: GPL-2.0-only
#include "platform/wiiu/menu.h"
#include "platform/wiiu/video.h"
#include "ui/image.h"
#include <coreinit/memory.h>
#include <coreinit/memdefaultheap.h>
#include <nn/ac.h>
#include <coreinit/time.h>
#include <coreinit/userconfig.h>
#include <padscore/wpad.h>
#include <vpad/input.h>
#include <whb/log.h>
#include <algorithm>
#include <new>
#include <cstdio>
#include <cstring>

extern "C" const unsigned char mgx_cacert_pem[];
extern "C" const unsigned long mgx_cacert_pem_size;

namespace mercury {

namespace {
ui::Lang console_language() {
    uint32_t language=1; /* English */
    const UCHandle h=UCOpen();
    if(h >= 0) {
        UCSysConfig cfg{};
        std::strcpy(cfg.name, "cafe.language");
        cfg.access=0;
        cfg.dataType=UC_DATATYPE_UNSIGNED_INT;
        cfg.dataSize=sizeof(language);
        cfg.data=&language;
        if(UCReadSysConfig(h, 1, &cfg) != UC_ERROR_OK) language=1;
        UCClose(h);
    }
    return language == 9 ? ui::Lang::Pt : ui::Lang::En; /* 9: Portuguese */
}

/* TLS randomness: timing jitter of the time base around tiny busy loops,
 * mixed with the clocks (Mbed TLS hashes it into its generator). It only
 * keys the session; the server is authenticated by its certificate. */
int wiiu_entropy(unsigned char *out, size_t len) {
    for(size_t i=0;i < len;++i) {
        uint32_t acc=uint32_t(OSGetTime()) ^ uint32_t(i * 0x9E3779B9u);
        for(int k=0;k < 8;++k) {
            const uint64_t t0=OSGetSystemTick();
            volatile uint32_t spin=uint32_t(t0 & 15) + 3;
            while(spin) spin=spin - 1;
            acc=(acc << 5) ^ (acc >> 27) ^ uint32_t(OSGetSystemTick() - t0) ^ uint32_t(t0);
        }
        out[i]=uint8_t(acc ^ (acc >> 8) ^ (acc >> 16) ^ (acc >> 24));
    }
    return 0;
}
}

int Menu::covers_entry(int, const char **argv) {
    Menu &m=*reinterpret_cast<Menu *>(const_cast<char **>(argv));
    m.phase_=1;
    if(!m.https_ready_) {
        m.https_ready_=m.https_.init(reinterpret_cast<const char *>(mgx_cacert_pem), size_t(mgx_cacert_pem_size), wiiu_entropy);
        if(!m.https_ready_) {m.net_error_=m.https_.error();m.fetch_.cancel();m.phase_=3;return 0;}
    }
    ACInitialize();
    if(NNResult_IsFailure(ACConnect())) {m.net_error_="no network";m.fetch_.cancel();m.phase_=3;return 0;}
    m.phase_=2;
    m.fetch_.run(m.https_);
    m.phase_=3;
    return 0;
}

void Menu::start_covers() {
    if(thread_live_) {
        if(!OSIsThreadTerminated(&thread_)) return; /* still running (or cancelled after a game started) */
        OSJoinThread(&thread_, nullptr);
        thread_live_=false;
    }
    net_error_.clear();
    fetch_.start(app_->game_names(), paths_covers_);
    if(fetch_.total() == 0) {phase_=0;app_->set_cover_status(app_->texts().covers_all);return;}
    constexpr uint32_t stack_size=256 * 1024;
    if(!stack_) stack_.reset(new (std::nothrow) uint8_t[stack_size]);
    if(!stack_) return;
    phase_=1;
    /* argv carries the Menu pointer (the entry point casts it back) */
    if(!OSCreateThread(&thread_, covers_entry, 0, reinterpret_cast<char *>(this), stack_.get() + stack_size, stack_size, 20,
                       OS_THREAD_ATTRIB_AFFINITY_CPU0)) {phase_=0;return;}
    OSSetThreadName(&thread_, "MercuryGX2 covers");
    thread_live_=true;
    OSResumeThread(&thread_);
    WHBLogPrintf("COVERS start missing=%d", fetch_.total());
}

void Menu::poll_covers() {
    const ui::Text &t=app_->texts();
    char line[160];
    switch(phase_.load()) {
    case 1: app_->set_cover_status(t.covers_wait);break;
    case 2:
        std::snprintf(line, sizeof(line), t.covers_running, fetch_.done() + 1 > fetch_.total() ? fetch_.total() : fetch_.done() + 1, fetch_.total());
        app_->set_cover_status(line);
        break;
    case 3: {
        phase_=0;
        if(!net_error_.empty() || (fetch_.state() == net::CoverFetch::Failed && fetch_.found() == 0)) {
            std::snprintf(line, sizeof(line), t.covers_fail, (net_error_.empty() ? fetch_.error() : net_error_).c_str());
        } else std::snprintf(line, sizeof(line), t.covers_done, fetch_.found(), fetch_.missing());
        app_->set_cover_status(line);
        if(fetch_.found()) app_->covers_changed();
        WHBLogPrintf("COVERS end found=%d missing=%d failed=%d error=%s", fetch_.found(), fetch_.missing(), fetch_.failed(),
                     (net_error_.empty() ? fetch_.error() : net_error_).c_str());
        break;
    }
    default: break;
    }
}

uint32_t Menu::buttons(const Input &in, bool held) {
    struct Map {uint32_t vpad, pro, ui;};
    static constexpr Map map[]={
        {VPAD_BUTTON_UP, WPAD_PRO_BUTTON_UP, ui::B_UP}, {VPAD_BUTTON_DOWN, WPAD_PRO_BUTTON_DOWN, ui::B_DOWN},
        {VPAD_BUTTON_LEFT, WPAD_PRO_BUTTON_LEFT, ui::B_LEFT}, {VPAD_BUTTON_RIGHT, WPAD_PRO_BUTTON_RIGHT, ui::B_RIGHT},
        {VPAD_BUTTON_A, WPAD_PRO_BUTTON_A, ui::B_A}, {VPAD_BUTTON_B, WPAD_PRO_BUTTON_B, ui::B_B},
        {VPAD_BUTTON_X, WPAD_PRO_BUTTON_X, ui::B_X}, {VPAD_BUTTON_Y, WPAD_PRO_BUTTON_Y, ui::B_Y},
        {VPAD_BUTTON_L, WPAD_PRO_TRIGGER_L, ui::B_L}, {VPAD_BUTTON_R, WPAD_PRO_TRIGGER_R, ui::B_R},
        {VPAD_BUTTON_ZL, WPAD_PRO_TRIGGER_ZL, ui::B_ZL}, {VPAD_BUTTON_ZR, WPAD_PRO_TRIGGER_ZR, ui::B_ZR},
        {VPAD_BUTTON_PLUS, WPAD_PRO_BUTTON_PLUS, ui::B_PLUS}, {VPAD_BUTTON_MINUS, WPAD_PRO_BUTTON_MINUS, ui::B_MINUS},
        {VPAD_BUTTON_STICK_L, WPAD_PRO_BUTTON_STICK_L, ui::B_L3}, {VPAD_BUTTON_STICK_R, WPAD_PRO_BUTTON_STICK_R, ui::B_R3},
    };
    uint32_t vp=held ? in.gamepad_hold : in.gamepad_trigger, pro=0;
    for(unsigned c=0;c < 4;++c) pro|=held ? in.pro_hold[c] : in.pro_trigger[c];
    uint32_t out=0;
    for(const auto &m : map) if((vp & m.vpad) || (pro & m.pro)) out|=m.ui;
    return out;
}

bool Menu::init(ui::Settings &settings, const ui::Paths &paths, const char *version) {
    void *font=nullptr;
    uint32_t size=0;
    if(!OSGetSharedData(OS_SHAREDDATATYPE_FONT_STANDARD, 0, &font, &size) || !font_.load(static_cast<const uint8_t *>(font), size)) {
        WHBLogPrintf("MENU system font unavailable");
        return false;
    }
    canvas_=std::make_unique<ui::Canvas>(1280, 720);
    app_=std::make_unique<ui::App>(font_, settings, paths, console_language(), version);
    paths_covers_=paths.covers_dir;
    WHBLogPrintf("MENU ready font_bytes=%u games_dir=%s", unsigned(size), settings.games_dir.c_str());
    return true;
}

ui::Action Menu::frame(const Input &in) {
    const uint64_t now=OSGetSystemTime();
    const double dt=first_ ? 1.0 / 60 : std::min(0.1, double(OSTicksToMicroseconds(now - last_ticks_)) / 1e6);
    last_ticks_=now;first_=false;
    OSCalendarTime ct{};
    OSTicksToCalendarTime(OSGetTime(), &ct);
    app_->set_clock(ct.tm_hour, ct.tm_min);
    ui::UiInput ui;
    ui.pressed=buttons(in, false);
    ui.held=buttons(in, true);
    ui.touch=in.touch;ui.tx=in.touch_x;ui.ty=in.touch_y;
    ui::Action action=app_->update(ui, dt);
    if(action.type == ui::ActionType::DownloadCovers) {start_covers();action=ui::Action{};}
    poll_covers();
    const bool changed=app_->dirty();
    if(changed) {
        app_->render(*canvas_);
        static std::string logged;
        if(ui::image_last_error() != logged) {logged=ui::image_last_error();WHBLogPrintf("MENU image error %s", logged.c_str());}
    }
    video_draw_ui(canvas_->pixels(), canvas_->width(), canvas_->height(), changed);
    return action;
}

}
