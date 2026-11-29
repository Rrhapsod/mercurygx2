// SPDX-License-Identifier: GPL-2.0-only
#include "net/cover_fetch.h"
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace mercury::net {

namespace {
constexpr const char *base_url="https://raw.githubusercontent.com/libretro-thumbnails/Sega_-_Saturn/master/Named_Boxarts/";
bool exists(const std::string &path) {struct stat st;return stat(path.c_str(), &st) == 0;}
std::string lower(std::string s) {for(char &c : s) if(c >= 'A' && c <= 'Z') c=char(c - 'A' + 'a');return s;}
std::string libretro_name(const std::string &name) {
    /* libretro thumbnail names replace these characters with '_' */
    std::string clean=name;
    for(char &ch : clean) if(std::strchr("&*/:`<>?\\|\"", ch)) ch='_';
    return clean;
}
/* "Title (USA) (Rev 1)" -> "title", "(usa)" */
std::string title_of(const std::string &n) {
    const size_t p=n.find(" (");
    return lower(p == std::string::npos ? n : n.substr(0, p));
}
std::string first_tag(const std::string &n) {
    const size_t a=n.find('('), b=a == std::string::npos ? a : n.find(')', a);
    return b == std::string::npos ? std::string() : lower(n.substr(a, b - a + 1));
}
/* the "path" strings of a GitHub tree listing */
std::vector<std::string> tree_paths(const std::string &json) {
    std::vector<std::string> out;
    for(size_t at=json.find("\"path\"");at != std::string::npos;at=json.find("\"path\"", at + 6)) {
        size_t q=json.find('"', json.find(':', at + 6));
        if(q == std::string::npos) break;
        std::string v;
        for(size_t i=q + 1;i < json.size() && json[i] != '"';++i) {
            if(json[i] == '\\' && i + 1 < json.size()) ++i;
            v+=json[i];
        }
        out.push_back(v);
    }
    return out;
}
}

/* 0.3.0: when the exact name is missing (the server is case-sensitive:
   "Nights into Dreams... (USA, Brazil)" vs "NiGHTS into Dreams... (USA,
   Brazil)"), the same name ignoring case, else the same title with the same
   first region tag, shortest name first ("Rayman (USA) (R2)" -> "Rayman (USA)"). */
std::string CoverFetch::best_match(const std::string &name, const std::vector<std::string> &files) {
    const std::string want=lower(libretro_name(name)) + ".png", title=title_of(libretro_name(name)), tag=first_tag(name);
    std::string best;
    for(const auto &f : files) if(lower(f) == want) return f.substr(0, f.size() - 4);
    if(tag.empty()) return best;
    for(const auto &f : files) {
        if(f.size() < 5 || lower(f.substr(f.size() - 4)) != ".png") continue;
        const std::string base=f.substr(0, f.size() - 4);
        if(title_of(base) == title && first_tag(base) == tag && (best.empty() || base.size() < best.size())) best=base;
    }
    return best;
}

bool CoverFetch::load_index(Https &https) {
    if(index_loaded_) return !index_.empty();
    index_loaded_=true;
    std::vector<uint8_t> body;
    if(https.get("https://api.github.com/repos/libretro-thumbnails/Sega_-_Saturn/git/trees/master", body, 64u << 10, &cancel_, nullptr, "application/vnd.github+json") != 200) return false;
    const std::string root(body.begin(), body.end());
    const size_t at=root.find("\"Named_Boxarts\"");
    if(at == std::string::npos) return false;
    const size_t sha=root.find("\"sha\"", at);
    if(sha == std::string::npos) return false;
    const size_t q=root.find('"', root.find(':', sha + 5)), e=q == std::string::npos ? q : root.find('"', q + 1);
    if(e == std::string::npos) return false;
    const std::string tree="https://api.github.com/repos/libretro-thumbnails/Sega_-_Saturn/git/trees/" + root.substr(q + 1, e - q - 1);
    if(https.get(tree, body, 2u << 20, &cancel_, nullptr, "application/vnd.github+json") != 200) return false;
    index_=tree_paths(std::string(body.begin(), body.end()));
    return !index_.empty();
}

std::string CoverFetch::url_for(const std::string &name) {
    return std::string(base_url) + url_escape(libretro_name(name)) + ".png";
}

bool CoverFetch::has_cover(const std::string &dir, const std::string &name) {
    for(const char *ext : {".png", ".jpg", ".jpeg"}) if(exists(dir + "/" + name + ext)) return true;
    return false;
}

void CoverFetch::start(const std::vector<std::string> &names, const std::string &covers_dir) {
    dir_=covers_dir;names_.clear();error_.clear();
    for(const auto &n : names) if(!has_cover(dir_, n)) names_.push_back(n);
    total_=int(names_.size());done_=found_=missing_=failed_=0;cancel_=false;
    index_loaded_=false;index_.clear();
    state_=Running;
}

void CoverFetch::run(Https &https) {
    std::vector<uint8_t> png;
    int network_errors=0;
    for(const auto &name : names_) {
        if(cancel_) break;
        int status=https.get(url_for(name), png, 8u << 20, &cancel_);
        if(status == 404 && load_index(https)) {
            const std::string other=best_match(name, index_);
            if(!other.empty()) status=https.get(std::string(base_url) + url_escape(other) + ".png", png, 8u << 20, &cancel_);
        }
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
