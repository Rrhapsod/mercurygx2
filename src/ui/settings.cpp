// SPDX-License-Identifier: GPL-2.0-only
#include "ui/settings.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mercury::ui {

namespace {
std::string trim(std::string s) {
    while(!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i=0;
    while(i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}
unsigned number(const std::string &v, unsigned fallback, unsigned max) {
    char *end=nullptr;
    const unsigned long n=std::strtoul(v.c_str(), &end, 10);
    return (end && *end == 0 && !v.empty() && n <= max) ? unsigned(n) : fallback;
}
}

bool Settings::load(const std::string &path) {
    FILE *f=std::fopen(path.c_str(), "r");
    if(!f) return false;
    char line[1100];
    while(std::fgets(line, sizeof(line), f)) {
        std::string l=trim(line);
        if(l.empty() || l[0] == '#') continue;
        const size_t eq=l.find('=');
        if(eq == std::string::npos) continue;
        const std::string key=trim(l.substr(0, eq)), value=trim(l.substr(eq + 1));
        if(key == "games_dir" && !value.empty()) games_dir=value;
        else if(key == "screen") screen=number(value, screen, 1);
        else if(key == "region") {const unsigned r=number(value, region, 12);if(r == 0 || r == 1 || r == 4 || r == 12) region=r;}
        else if(key == "frameskip") frameskip=number(value, frameskip, 2);
        else if(key == "log") log=number(value, log, 1) != 0;
        else if(key == "view") view=number(value, view, 2);
        else if(key == "clean_names") clean_names=number(value, clean_names, 1) != 0;
        else if(key == "show_fps") show_fps=number(value, show_fps, 1) != 0;
        else if(key == "touch") touch=number(value, touch, 1) != 0;
        else if(key == "aspect") aspect=number(value, aspect, 1);
        else if(key == "update_test") update_test=number(value, update_test, 1) != 0;
        else if(key == "last_game") last_game=value;
        else
            for(unsigned k=0;k < saturn_button_count;++k)
                if(key == saturn_buttons[k].key) {
                    const unsigned src=pad_source_parse(value.c_str());
                    if(src < pad_menu_sources) pad_map[k]=uint8_t(src);
                }
    }
    std::fclose(f);
    return true;
}

bool Settings::save(const std::string &path) const {
    const std::string tmp=path + ".tmp";
    FILE *f=std::fopen(tmp.c_str(), "w");
    if(!f) return false;
    std::fprintf(f, "# MercuryGX2 settings\n");
    std::fprintf(f, "games_dir=%s\n", games_dir.c_str());
    std::fprintf(f, "screen=%u\nregion=%u\nframeskip=%u\nlog=%u\nview=%u\n", screen, region, frameskip, log ? 1u : 0u, view);
    std::fprintf(f, "clean_names=%u\n", clean_names ? 1u : 0u);
    std::fprintf(f, "show_fps=%u\ntouch=%u\naspect=%u\n", show_fps ? 1u : 0u, touch ? 1u : 0u, aspect);
    if(update_test) std::fprintf(f, "update_test=1\n");
    for(unsigned k=0;k < saturn_button_count;++k) std::fprintf(f, "%s=%s\n", saturn_buttons[k].key, pad_source_key(pad_map[k]));
    std::fprintf(f, "last_game=%s\n", last_game.c_str());
    const bool ok=std::fflush(f) == 0;
    std::fclose(f);
    if(!ok) {std::remove(tmp.c_str());return false;}
    std::remove(path.c_str());
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

}
