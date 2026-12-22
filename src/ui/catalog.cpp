// SPDX-License-Identifier: GPL-2.0-only
#include "ui/catalog.h"
#ifdef MERCURYGX2_DISC_CHD
#include "core/integration/disc_image.h"
#endif
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace mercury::ui {

namespace {
/* 0.3.1: game images: .cue, .iso and .chd (DISC_CHD builds) */
bool ends_with_cue(const char *name) {
    const size_t n=std::strlen(name);
    if(n < 5 || name[n - 4] != '.') return false;
    char e[4]={char(std::tolower(uint8_t(name[n - 3]))), char(std::tolower(uint8_t(name[n - 2]))), char(std::tolower(uint8_t(name[n - 1]))), 0};
    return !std::strcmp(e, "cue") || !std::strcmp(e, "iso")
#ifdef MERCURYGX2_DISC_CHD
        || !std::strcmp(e, "chd")
#endif
#ifdef MERCURYGX2_DISC_M3U
        || !std::strcmp(e, "m3u") /* 102: multi-disc playlist */
#endif
        ;
}
bool is_dir(const std::string &path, const dirent *e) {
#ifdef DT_DIR
    if(e->d_type == DT_DIR) return true;
    if(e->d_type != DT_UNKNOWN) return false;
#endif
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
std::string lower(std::string s) {
    for(auto &c : s) c=char(std::tolower(uint8_t(c)));
    return s;
}
std::string folder_of(const std::string &path) {
    const size_t slash=path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}
std::string clean(const char *p, size_t n) {
    std::string s(p, n);
    while(!s.empty() && (s.back() == ' ' || s.back() == 0)) s.pop_back();
    for(auto &c : s) if(uint8_t(c) < 32 || uint8_t(c) > 126) c=' ';
    return s;
}
}

std::string clean_name(const std::string &name) {
    std::string out;
    for(size_t i=0;i < name.size();) {
        const char open=name[i];
        if(open == '(' || open == '[') {
            const char close=open == '(' ? ')' : ']';
            const size_t end=name.find(close, i + 1);
            if(end != std::string::npos) {
                const std::string inner=name.substr(i + 1, end - i - 1);
                if(open == '(' && lower(inner).rfind("disc ", 0) == 0) out+="(" + inner + ")";
                i=end + 1;
                continue;
            }
        }
        out+=name[i++];
    }
    /* collapse the spaces left behind */
    std::string tidy;
    for(const char ch : out) if(!(ch == ' ' && (tidy.empty() || tidy.back() == ' '))) tidy+=ch;
    while(!tidy.empty() && (tidy.back() == ' ' || tidy.back() == '-' || tidy.back() == '_')) tidy.pop_back();
    return tidy.empty() ? name : tidy;
}

namespace {
bool ip_fields(const uint8_t *ip, std::string &product, std::string &areas) {
    if(std::memcmp(ip, "SEGA SEGASATURN", 15)) return false;
    product=clean(reinterpret_cast<const char *>(ip + 0x20), 10);
    areas=clean(reinterpret_cast<const char *>(ip + 0x40), 10);
    areas.erase(std::remove(areas.begin(), areas.end(), ' '), areas.end());
    return true;
}
bool has_ext(const std::string &path, const char *ext) {
    const size_t n=path.size(), m=std::strlen(ext);
    if(n < m) return false;
    for(size_t i=0;i < m;++i) if(std::tolower(uint8_t(path[n - m + i])) != ext[i]) return false;
    return true;
}
}

bool is_playlist(const std::string &path) {return has_ext(path, ".m3u");}

std::vector<std::string> read_playlist(const std::string &m3u) {
    std::vector<std::string> out;
    FILE *f=std::fopen(m3u.c_str(), "r");
    if(!f) return out;
    char line[600];
    while(std::fgets(line, sizeof(line), f) && out.size() < 16) {
        std::string l(line);
        if(out.empty() && l.size() >= 3 && uint8_t(l[0]) == 0xEF && uint8_t(l[1]) == 0xBB && uint8_t(l[2]) == 0xBF) l.erase(0, 3); /* UTF-8 BOM */
        while(!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        size_t b=0;
        while(b < l.size() && (l[b] == ' ' || l[b] == '\t')) ++b;
        l.erase(0, b);
        if(l.empty() || l[0] == '#') continue;
        for(auto &c : l) if(c == '\\') c='/';
        if(l.rfind("./", 0) == 0) l.erase(0, 2);
        const bool absolute=l[0] == '/' || l.find(":/") != std::string::npos;
        out.push_back(absolute ? l : folder_of(m3u) + "/" + l);
    }
    std::fclose(f);
    return out;
}

bool read_disc_header(const std::string &cue, std::string &product, std::string &areas) {
    if(is_playlist(cue)) {
        const auto discs=read_playlist(cue);
        return !discs.empty() && !is_playlist(discs[0]) && read_disc_header(discs[0], product, areas);
    }
    if(has_ext(cue, ".iso")) { /* 0.3.1: user data from the first byte */
        FILE *b=std::fopen(cue.c_str(), "rb");
        if(!b) return false;
        uint8_t ip[256]{};
        const bool ok=std::fread(ip, 1, sizeof(ip), b) == sizeof(ip);
        std::fclose(b);
        return ok && ip_fields(ip, product, areas);
    }
#ifdef MERCURYGX2_DISC_CHD
    if(has_ext(cue, ".chd")) {
        uint8_t ip[256]{};
        return mgx_chd_ip(cue.c_str(), ip) && ip_fields(ip, product, areas);
    }
#endif
    FILE *f=std::fopen(cue.c_str(), "r");
    if(!f) return false;
    char line[600];
    std::string track_file;
    unsigned sector=2352;
    bool in_track=false;
    std::string file;
    while(std::fgets(line, sizeof(line), f)) {
        const char *p=line;
        while(*p == ' ' || *p == '\t') ++p;
        if(!std::strncmp(p, "FILE", 4)) {
            const char *q1=std::strchr(p, '"');
            const char *q2=q1 ? std::strchr(q1 + 1, '"') : nullptr;
            if(q1 && q2) file.assign(q1 + 1, q2);
        } else if(!std::strncmp(p, "TRACK", 5) && track_file.empty()) {
            in_track=true;
            if(std::strstr(p, "MODE1/2048")) sector=2048;
            else if(std::strstr(p, "MODE1/2352") || std::strstr(p, "MODE2/2352")) sector=2352;
            else in_track=false; /* audio first: not a data track */
            if(in_track) track_file=file;
        }
    }
    std::fclose(f);
    if(track_file.empty()) return false;
    const std::string bin=track_file[0] == '/' ? track_file : folder_of(cue) + "/" + track_file;
    FILE *b=std::fopen(bin.c_str(), "rb");
    if(!b) return false;
    uint8_t ip[256]{};
    const long at=sector == 2352 ? 16 : 0;
    const bool ok=std::fseek(b, at, SEEK_SET) == 0 && std::fread(ip, 1, sizeof(ip), b) == sizeof(ip);
    std::fclose(b);
    if(!ok || std::memcmp(ip, "SEGA SEGASATURN", 15)) return false;
    product=clean(reinterpret_cast<const char *>(ip + 0x20), 10);
    areas=clean(reinterpret_cast<const char *>(ip + 0x40), 10);
    areas.erase(std::remove(areas.begin(), areas.end(), ' '), areas.end());
    return true;
}

std::string region_badge(const std::string &areas) {
    std::string out;
    auto add=[&](char c) {if(out.find(c) == std::string::npos) out+=c;};
    /* J Japan, T/K/A Asia (NTSC, Japanese BIOS); U USA, B Brazil, L Latin
       America (NTSC, American BIOS); E Europe (PAL) */
    for(char a : areas) {
        if(a == 'J' || a == 'T' || a == 'K' || a == 'A') add('J');
        else if(a == 'U' || a == 'B' || a == 'L') add('U');
        else if(a == 'E') add('E');
    }
    return out;
}

unsigned region_for(const std::string &areas) {
    for(char a : areas) {
        if(a == 'J' || a == 'T' || a == 'K' || a == 'A') return 1;
        if(a == 'U' || a == 'B' || a == 'L') return 4;
        if(a == 'E') return 12;
    }
    return 1;
}

std::vector<unsigned> region_candidates(const std::string &areas, const std::string &name) {
    /* 0.3.0: the first area of the disc is not the release. Physical 75b:
       Rayman (USA) lists "TUBK", NiGHTS and Panzer Dragoon II (USA) "JTU";
       all three got the Japanese BIOS and Rayman stopped at its region
       check. Order: the region in the file name, then North America,
       Japan, Europe, only regions the disc accepts. */
    auto accepts=[&](unsigned r) {
        if(areas.empty()) return true;
        const char *set=r == 4 ? "UBL" : r == 1 ? "JTK" : "EA";
        for(char a : areas) if(std::strchr(set, a)) return true;
        return false;
    };
    std::vector<unsigned> out;
    auto add=[&](unsigned r) {if(accepts(r) && std::find(out.begin(), out.end(), r) == out.end()) out.push_back(r);};
    const std::string n=lower(name);
    struct Tag {const char *text; unsigned region;};
    static const Tag tags[]={{"usa", 4}, {"brazil", 4}, {"world", 4}, {"europe", 12}, {"germany", 12}, {"france", 12}, {"spain", 12},
                             {"italy", 12}, {"uk)", 12}, {"japan", 1}, {"asia", 1}, {"korea", 1}};
    size_t best=std::string::npos;unsigned first=0;
    for(const auto &t : tags) {const size_t at=n.find(t.text);if(at != std::string::npos && at < best) {best=at;first=t.region;}}
    if(first) add(first);
    for(const auto &t : tags) if(n.find(t.text) != std::string::npos) add(t.region);
    add(4);add(1);add(12);
    if(out.empty()) out.push_back(region_for(areas));
    return out;
}

Catalog::~Catalog() {cancel();}

void Catalog::cancel() {
    if(dir_) {closedir(dir_);dir_=nullptr;}
    pending_.clear();
    scanning_=false;
}

void Catalog::scan(const std::string &root) {
    cancel();
    games_.clear();
    error_=false;
    pending_.push_back(root);
    scanning_=true;
}

void Catalog::finish() {
#ifdef MERCURYGX2_DISC_M3U
    {   /* 102: the discs listed by a playlist show only as the playlist */
        std::vector<std::string> members;
        for(const auto &g : games_)
            if(is_playlist(g.path))
                for(const auto &d : read_playlist(g.path)) members.push_back(lower(d));
        if(!members.empty())
            games_.erase(std::remove_if(games_.begin(), games_.end(), [&](const Game &g) {
                return !is_playlist(g.path) && std::find(members.begin(), members.end(), lower(g.path)) != members.end();
            }), games_.end());
    }
#endif
    std::sort(games_.begin(), games_.end(), [](const Game &a, const Game &b) {
        const auto la=lower(a.name), lb=lower(b.name);
        return la == lb ? a.path < b.path : la < lb;
    });
    scanning_=false;
}

void Catalog::tick(unsigned budget) {
    while(scanning_ && budget) {
        if(!dir_) {
            if(pending_.empty()) {finish();return;}
            current_=pending_.back();pending_.pop_back();
            dir_=opendir(current_.c_str());
            if(!dir_) {if(games_.empty() && pending_.empty()) error_=true;continue;}
        }
        const dirent *e=readdir(dir_);
        if(!e) {closedir(dir_);dir_=nullptr;continue;}
        --budget;
        if(e->d_name[0] == '.') continue;
        const std::string path=current_ + (!current_.empty() && current_.back() == '/' ? "" : "/") + e->d_name;
        if(is_dir(path, e)) {
            if(pending_.size() < 256 && std::count(path.begin(), path.end(), '/') < 12) pending_.push_back(path);
        } else if(ends_with_cue(e->d_name) && games_.size() < 2000) {
            Game g;
            g.path=path;
            g.name=std::string(e->d_name, std::strlen(e->d_name) - 4);
            read_disc_header(path, g.product, g.areas);
            games_.push_back(std::move(g));
        }
    }
}

std::vector<Folder> list_folders(const std::string &path, unsigned &cue_files) {
    std::vector<Folder> out;
    cue_files=0;
    DIR *d=opendir(path.c_str());
    if(!d) return out;
    while(const dirent *e=readdir(d)) {
        if(e->d_name[0] == '.') continue;
        const std::string full=path + (!path.empty() && path.back() == '/' ? "" : "/") + e->d_name;
        if(is_dir(full, e)) out.push_back(Folder{e->d_name, full});
        else if(ends_with_cue(e->d_name)) ++cue_files;
        if(out.size() >= 1000) break;
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const Folder &a, const Folder &b) {return lower(a.name) < lower(b.name);});
    return out;
}

std::string parent_folder(const std::string &path, const std::string &root) {
    if(path.size() <= root.size()) return root;
    const size_t slash=path.find_last_of('/');
    if(slash == std::string::npos || slash < root.size()) return root;
    return path.substr(0, slash);
}

}
