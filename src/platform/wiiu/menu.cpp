// SPDX-License-Identifier: GPL-2.0-only
#include "platform/wiiu/menu.h"
#include "platform/wiiu/video.h"
#include "ui/image.h"
#include <coreinit/dynload.h>
#include <coreinit/memory.h>
#include <coreinit/memdefaultheap.h>
#include <nn/ac.h>
#include <coreinit/time.h>
#include <coreinit/userconfig.h>
#include <padscore/wpad.h>
#include <sysapp/launch.h>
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

/* 0.3.0: the Aroma homebrew loader (RPXLoadingModule) exports, found the way
   librpxloader finds them; all optional (Cemu and older loaders lack them) */
struct Loader {
    int (*version)(uint32_t *)=nullptr;
    int (*path)(char *, uint32_t)=nullptr;   // running .wuhb/.rpx, relative to the SD root (API 2)
    int (*unmount)()=nullptr;                // releases the running bundle file (API 1)
    int (*launch)(const char *)=nullptr;     // starts a .wuhb/.rpx, relative to the SD root (API 1)
    uint32_t api=0;
};
const Loader &loader() {
    static Loader l;
    static bool tried=false;
    if(tried) return l;
    tried=true;
    OSDynLoad_Module mod=nullptr;
    if(OSDynLoad_Acquire("homebrew_rpx_loader", &mod) != OS_DYNLOAD_OK || !mod) {WHBLogPrintf("UPDATE loader absent");return l;}
    auto find=[mod](const char *name) -> void * {
        void *f=nullptr;
        return OSDynLoad_FindExport(mod, OS_DYNLOAD_EXPORT_FUNC, name, &f) == OS_DYNLOAD_OK ? f : nullptr;
    };
    l.version=reinterpret_cast<int (*)(uint32_t *)>(find("RL_GetVersion"));
    if(l.version && l.version(&l.api) != 0) l.api=0;
    if(l.api >= 2) l.path=reinterpret_cast<int (*)(char *, uint32_t)>(find("RL_GetPathOfRunningExecutable"));
    if(l.api >= 1) {
        l.unmount=reinterpret_cast<int (*)()>(find("RL_UnmountCurrentRunningBundle"));
        l.launch=reinterpret_cast<int (*)(const char *)>(find("RL_LaunchHomebrew"));
    }
    WHBLogPrintf("UPDATE loader api=%u path=%u unmount=%u launch=%u", unsigned(l.api), unsigned(l.path != nullptr),
                 unsigned(l.unmount != nullptr), unsigned(l.launch != nullptr));
    return l;
}

constexpr const char *sd_prefix="/vol/external01/";

bool exists(const std::string &p) {
    FILE *f=std::fopen(p.c_str(), "rb");
    if(f) std::fclose(f);
    return f != nullptr;
}

/* absolute path of the running .wuhb, or empty */
std::string app_file() {
    const Loader &l=loader();
    if(l.path) {
        char buf[256]={};
        if(l.path(buf, sizeof(buf)) == 0 && buf[0]) {
            std::string p=buf;
            for(const char *head : {"fs:/vol/external01/", "/vol/external01/", "sd:/", "/"})
                if(p.compare(0, std::strlen(head), head) == 0) {p=p.substr(std::strlen(head));break;}
            const size_t n=p.size();
            if(n > 5 && p.compare(n - 5, 5, ".wuhb") == 0 && exists(sd_prefix + p)) return sd_prefix + p;
            WHBLogPrintf("UPDATE running file not a bundle: %s", buf);
        }
    }
    for(const char *rel : {"wiiu/apps/MercuryGX2.wuhb", "wiiu/apps/MercuryGX2/MercuryGX2.wuhb"})
        if(exists(std::string(sd_prefix) + rel)) return std::string(sd_prefix) + rel;
    return std::string();
}

bool copy_file(const std::string &from, const std::string &to) {
    FILE *in=std::fopen(from.c_str(), "rb");
    if(!in) return false;
    FILE *out=std::fopen(to.c_str(), "wb");
    if(!out) {std::fclose(in);return false;}
    static uint8_t buf[64 * 1024];
    bool ok=true;
    for(size_t n;(n=std::fread(buf, 1, sizeof(buf), in)) > 0;) if(std::fwrite(buf, 1, n, out) != n) {ok=false;break;}
    std::fclose(in);
    return std::fclose(out) == 0 && ok;
}

std::string printf_s(const char *fmt, const std::string &a, int b=0) {
    char line[200];
    std::snprintf(line, sizeof(line), fmt, a.c_str(), b);
    return line;
}
}

int Menu::net_entry(int, const char **argv) {
    Menu &m=*reinterpret_cast<Menu *>(const_cast<char **>(argv));
    const Job job=m.job_;
    auto fail=[&m, job](const std::string &why) {
        if(job == JobCovers) {m.net_error_=why;m.fetch_.cancel();m.phase_=3;}
        else m.updater_.fail(why);
    };
    if(job == JobCovers) m.phase_=1;
    if(!m.https_ready_) {
        m.https_ready_=m.https_.init(reinterpret_cast<const char *>(mgx_cacert_pem), size_t(mgx_cacert_pem_size), wiiu_entropy);
        if(!m.https_ready_) {fail(m.https_.error());return 0;}
    }
    if(!m.ac_ready_) {ACInitialize();m.ac_ready_=true;} /* 0.3.1: once; ACFinalize in shutdown() */
    if(NNResult_IsFailure(ACConnect())) {fail("no network");return 0;}
    switch(job) {
    case JobCovers: m.phase_=2;m.fetch_.run(m.https_);m.phase_=3;break;
    case JobCheck: m.updater_.check(m.https_);break;
    case JobDownload: m.updater_.download(m.https_);break;
    }
    return 0;
}

bool Menu::start_job(Job job) {
    if(thread_live_) {
        if(!OSIsThreadTerminated(&thread_)) return false; /* still running (or cancelled after a game started) */
        OSJoinThread(&thread_, nullptr);
        thread_live_=false;
    }
    constexpr uint32_t stack_size=256 * 1024;
    if(!stack_) stack_.reset(new (std::nothrow) uint8_t[stack_size]);
    if(!stack_) return false;
    job_=job;
    /* argv carries the Menu pointer (the entry point casts it back) */
    if(!OSCreateThread(&thread_, net_entry, 0, reinterpret_cast<char *>(this), stack_.get() + stack_size, stack_size, 20,
                       OS_THREAD_ATTRIB_AFFINITY_CPU0)) return false;
    OSSetThreadName(&thread_, "MercuryGX2 network");
    thread_live_=true;
    OSResumeThread(&thread_);
    return true;
}

void Menu::shutdown() {
    if(thread_live_) {
        cancel_downloads();
        /* the job stops at its next cancel check; a socket call returns
           within its timeout (connect: system default) */
        for(int k=0;k < 100 && !OSIsThreadTerminated(&thread_);++k) OSSleepTicks(OSMillisecondsToTicks(20));
        if(OSIsThreadTerminated(&thread_)) {
            OSJoinThread(&thread_, nullptr);
        } else {
            WHBLogPrintf("SHUTDOWN network thread still running: detached");
            OSDetachThread(&thread_);
            (void)stack_.release(); /* still in use by that thread */
            return;                 /* AC stays initialised for it too */
        }
        thread_live_=false;
    }
    if(ac_ready_) {ACFinalize();ac_ready_=false;}
}

void Menu::start_covers() {
    if(thread_live_ && !OSIsThreadTerminated(&thread_)) {
        if(job_ != JobCovers) {covers_wanted_=true;app_->set_cover_status(app_->texts().covers_wait);} /* after the update job */
        return;
    }
    covers_wanted_=false;
    net_error_.clear();
    fetch_.start(app_->game_names(), paths_covers_);
    if(fetch_.total() == 0) {phase_=0;app_->set_cover_status(app_->texts().covers_all);return;}
    phase_=1;
    if(!start_job(JobCovers)) {phase_=0;return;}
    WHBLogPrintf("COVERS start missing=%d", fetch_.total());
}

/* 0.3.0: Settings row "Updates": check, then download (A again) */
void Menu::update_action() {
    using S=net::Updater::State;
    const S st=updater_.state();
    if(st == S::Checking || st == S::Downloading || st == S::Ready) return;
    if(thread_live_ && !OSIsThreadTerminated(&thread_)) return; /* covers running: press again later */
    if(st == S::Available) {
        update_target_=app_file();
        if(update_target_.empty()) {updater_.fail("MercuryGX2.wuhb not found in sd:/wiiu/apps");return;}
        updater_.begin_download(update_target_ + ".new");
        WHBLogPrintf("UPDATE download %s -> %s", updater_.release().asset_url.c_str(), updater_.staged().c_str());
        if(!start_job(JobDownload)) updater_.fail("thread");
        return;
    }
    /* update_test=1 in settings.cfg: compare with v0.0.0, so the latest
       release is offered even when it is this version (tests the updater) */
    updater_.begin_check(update_test_ ? std::string("v0.0.0") : version_);
    WHBLogPrintf("UPDATE check current=%s test=%u", version_.c_str(), unsigned(update_test_));
    if(!start_job(JobCheck)) updater_.fail("thread");
}

void Menu::poll_update() {
    using S=net::Updater::State;
    const S st=updater_.state();
    const int pct=st == S::Downloading ? updater_.percent() : -1;
    if(int(st) * 1000 + pct == update_shown_) return;
    update_shown_=int(st) * 1000 + pct;
    const ui::Text &t=app_->texts();
    const std::string tag=updater_.release().tag;
    std::string status, notice;
    switch(st) {
    case S::Idle: break;
    case S::Checking: status=t.upd_checking;break;
    case S::Latest: status=printf_s(t.upd_latest, version_);break;
    case S::Available: status=printf_s(t.upd_available, tag);notice=printf_s(t.upd_notice, tag);break;
    case S::Downloading: status=printf_s(t.upd_downloading, tag, pct);break;
    case S::Ready: status=printf_s(t.upd_ready, tag);notice=printf_s(t.upd_notice, tag);break;
    case S::Failed: status=printf_s(t.upd_fail, updater_.error());break;
    }
    app_->set_update_status(status);
    app_->set_update_notice(notice);
    if(pct < 0 || pct == 100) WHBLogPrintf("UPDATE state=%d tag=%s error=%s", int(st), tag.c_str(), st == S::Failed ? updater_.error().c_str() : "");
}

bool Menu::install_update(std::string &why) {
    if(updater_.state() != net::Updater::Ready || update_target_.empty()) {why="no update ready";return false;}
    const std::string target=update_target_, staged=updater_.staged(), old=target + ".old";
    const Loader &l=loader();
    if(l.unmount) WHBLogPrintf("UPDATE unmount rc=%d", l.unmount()); /* the loader keeps the running bundle open */
    std::remove(old.c_str());
    if(std::rename(target.c_str(), old.c_str()) == 0) {
        if(std::rename(staged.c_str(), target.c_str()) != 0) {
            std::rename(old.c_str(), target.c_str());
            why="cannot move " + staged;
            return false;
        }
        std::remove(old.c_str());
    } else {
        /* the file could not be renamed: write the new one over it */
        if(!copy_file(staged, target)) {why="cannot replace " + target;return false;}
        std::remove(staged.c_str());
    }
    WHBLogPrintf("UPDATE installed %s (%s)", target.c_str(), updater_.release().tag.c_str());
    return true;
}

void Menu::relaunch() {
    const Loader &l=loader();
    const std::string rel=update_target_.compare(0, std::strlen(sd_prefix), sd_prefix) == 0 ? update_target_.substr(std::strlen(sd_prefix)) : update_target_;
    if(l.launch) {
        const int rc=l.launch(rel.c_str());
        WHBLogPrintf("UPDATE relaunch %s rc=%d", rel.c_str(), rc);
        if(rc == 0) return;
    }
    SYSLaunchMenu(); /* installed: it starts again from the Wii U Menu */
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
    version_=version;
    settings_=&settings;
    update_test_=settings.update_test;
    start_ticks_=OSGetSystemTime();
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
    ui.touch=in.touch && (!settings_ || settings_->touch); /* 0.3.0: Settings -> Touch screen */
    ui.tx=in.touch_x;ui.ty=in.touch_y;
    ui::Action action=app_->update(ui, dt);
    if(action.type == ui::ActionType::DownloadCovers) {start_covers();action=ui::Action{};}
    if(action.type == ui::ActionType::Update) {
        if(updater_.state() == net::Updater::Ready) action.type=ui::ActionType::InstallUpdate; /* the frontend stops and installs */
        else {update_action();action=ui::Action{};}
    }
    /* 0.3.0: one quiet check for a new version 4 s after the menu opens */
    if(!auto_checked_ && OSTicksToMilliseconds(now - start_ticks_) > 4000 && updater_.state() == net::Updater::Idle &&
       !(thread_live_ && !OSIsThreadTerminated(&thread_))) {
        auto_checked_=auto_check_=true;
        update_action();
    }
    if(auto_check_ && updater_.state() == net::Updater::Failed) {
        WHBLogPrintf("UPDATE quiet check failed: %s", updater_.error().c_str());
        updater_.reset(); /* no error shown for the automatic check */
    }
    if(auto_check_ && updater_.state() != net::Updater::Checking) auto_check_=false;
    if(covers_wanted_ && !(thread_live_ && !OSIsThreadTerminated(&thread_))) start_covers();
    poll_covers();
    poll_update();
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
