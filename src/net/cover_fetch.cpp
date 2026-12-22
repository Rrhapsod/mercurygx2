// SPDX-License-Identifier: GPL-2.0-only
#include "net/cover_fetch.h"
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace mercury::net {

namespace {
constexpr const char *repo_url="https://raw.githubusercontent.com/libretro-thumbnails/Sega_-_Saturn/master/";
constexpr const char *base_url="https://raw.githubusercontent.com/libretro-thumbnails/Sega_-_Saturn/master/Named_Boxarts/";
bool is_png(const std::vector<uint8_t> &b) {return b.size() > 8 && !std::memcmp(b.data(), "\x89PNG\r\n\x1a\n", 8);}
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
/* 0.5.1 (round 105): the title without its subtitle: "vampire savior - the
   lord of vampire" -> "vampire savior" */
std::string main_title(const std::string &title) {
    const size_t p=title.find(" - ");
    return p == std::string::npos ? title : title.substr(0, p);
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
    /* 0.5.1 (round 105): else the same title without subtitles, same first
       region tag ("Vampire Savior - The Lord of Vampire (Japan)" ->
       "Vampire Savior (Japan)"), shortest name first */
    if(!best.empty()) return best;
    const std::string main=main_title(title);
    for(const auto &f : files) {
        if(f.size() < 5 || lower(f.substr(f.size() - 4)) != ".png") continue;
        const std::string base=f.substr(0, f.size() - 4);
        if(main_title(title_of(base)) == main && first_tag(base) == tag && (best.empty() || base.size() < best.size())) best=base;
    }
    return best;
}

/* 101: some thumbnails are git symbolic links to another file ("DecAthlete
   (USA).png" -> "Decathlete (USA).png"); the raw server sends the link's
   text, the target path relative to Named_Boxarts. Returns the target's
   path from the repository root, or empty when the body is not a link. */
std::string CoverFetch::link_target(const std::vector<uint8_t> &body) {
    if(body.empty() || body.size() > 512) return {};
    std::string t(body.begin(), body.end());
    while(!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
    if(t.size() < 5 || lower(t.substr(t.size() - 4)) != ".png" || t[0] == '/') return {};
    for(const unsigned char ch : t) if(ch < 0x20) return {};
    std::vector<std::string> parts{"Named_Boxarts"};
    size_t at=0;
    while(at <= t.size()) {
        const size_t e=t.find('/', at);
        const std::string seg=t.substr(at, e == std::string::npos ? std::string::npos : e - at);
        if(seg == "..") {if(parts.empty()) return {};parts.pop_back();}
        else if(!seg.empty() && seg != ".") parts.push_back(seg);
        if(e == std::string::npos) break;
        at=e + 1;
    }
    if(parts.size() < 2) return {};
    std::string out;
    for(size_t i=0;i < parts.size();++i) out+=(i ? "/" : "") + parts[i];
    return out;
}

/* a GET that follows up to three thumbnail links */
int CoverFetch::get_cover(Https &https, const std::string &url, std::vector<uint8_t> &png) {
    int status=https.get(url, png, 8u << 20, &cancel_);
    for(int hop=0;hop < 3 && status == 200 && !is_png(png);++hop) {
        const std::string target=link_target(png);
        if(target.empty()) break;
        std::string escaped;
        size_t at=0;
        while(true) {
            const size_t e=target.find('/', at);
            escaped+=url_escape(target.substr(at, e == std::string::npos ? std::string::npos : e - at));
            if(e == std::string::npos) break;
            escaped+='/';at=e + 1;
        }
        status=https.get(std::string(repo_url) + escaped, png, 8u << 20, &cancel_);
    }
    return status;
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
        int status=get_cover(https, url_for(name), png);
        if(status == 404 && load_index(https)) {
            const std::string other=best_match(name, index_);
            if(!other.empty()) status=get_cover(https, std::string(base_url) + url_escape(other) + ".png", png);
        }
        if(status == 200 && is_png(png)) {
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
        } else if(status == 200) {
            ++failed_;error_="not a PNG";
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
