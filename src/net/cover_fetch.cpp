// SPDX-License-Identifier: GPL-2.0-only
#include "net/cover_fetch.h"
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace mercury::net {

namespace {
constexpr const char *base_url="https://raw.githubusercontent.com/libretro-thumbnails/Sega_-_Saturn/master/Named_Boxarts/";
bool exists(const std::string &path) {struct stat st;return stat(path.c_str(), &st) == 0;}
}

std::string CoverFetch::url_for(const std::string &name) {
    /* libretro thumbnail names replace these characters with '_' */
    std::string clean=name;
    for(char &ch : clean) if(std::strchr("&*/:`<>?\\|\"", ch)) ch='_';
    return std::string(base_url) + url_escape(clean) + ".png";
}

bool CoverFetch::has_cover(const std::string &dir, const std::string &name) {
    for(const char *ext : {".png", ".jpg", ".jpeg"}) if(exists(dir + "/" + name + ext)) return true;
    return false;
}

void CoverFetch::start(const std::vector<std::string> &names, const std::string &covers_dir) {
    dir_=covers_dir;names_.clear();error_.clear();
    for(const auto &n : names) if(!has_cover(dir_, n)) names_.push_back(n);
    total_=int(names_.size());done_=found_=missing_=failed_=0;cancel_=false;
    state_=Running;
}

void CoverFetch::run(Https &https) {
    std::vector<uint8_t> png;
    int network_errors=0;
    for(const auto &name : names_) {
        if(cancel_) break;
        const int status=https.get(url_for(name), png, 8u << 20, &cancel_);
        if(status == 200 && png.size() > 8 && !std::memcmp(png.data(), "\x89PNG\r\n\x1a\n", 8)) {
            const std::string path=dir_ + "/" + name + ".png", tmp=path + ".tmp";
            bool ok=false;
            if(FILE *f=std::fopen(tmp.c_str(), "wb")) {
                ok=std::fwrite(png.data(), 1, png.size(), f) == png.size();
                ok=std::fclose(f) == 0 && ok;
            }
            if(ok) {std::remove(path.c_str());ok=std::rename(tmp.c_str(), path.c_str()) == 0;}
            if(ok) ++found_;
            else {std::remove(tmp.c_str());++failed_;error_="SD write failed";}
        } else if(status == 404) {
            ++missing_;
        } else {
            ++failed_;
            error_=status < 0 ? https.error() : "HTTP " + std::to_string(status);
            /* no network: stop instead of waiting on every game */
            if(status < 0 && ++network_errors >= 2 && found_ == 0 && missing_ == 0) {++done_;break;}
        }
        ++done_;
    }
    state_=cancel_ || (failed_ > 0 && found_ == 0 && missing_ == 0) ? Failed : Done;
}

}
