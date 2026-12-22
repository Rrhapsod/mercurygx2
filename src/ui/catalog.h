// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 game list: the .cue files of a folder and its subfolders,
 * scanned a little at a time (the menu keeps drawing), with the region and
 * product number read from each disc header (IP.BIN). */
#pragma once
#include <dirent.h>
#include <string>
#include <vector>

namespace mercury::ui {

struct Game {
    std::string path;      // .cue file
    std::string name;      // file name without the extension
    std::string product;   // IP.BIN product number ("T-1234G"), may be empty
    std::string areas;     // IP.BIN area symbols ("JTUE..."), may be empty
};

// 0.3.0 "clean names": the name without the (...) and [...] tags of the
// No-Intro/Redump style ("Sega Rally (USA)" -> "Sega Rally"); disc numbers
// such as "(Disc 2)" are kept so the discs of one game stay apart.
std::string clean_name(const std::string &name);
// Region badge of a disc: J, U (also T = Asia NTSC), E, or several.
std::string region_badge(const std::string &areas);
// Saturn region code (1 Japan, 4 North America, 12 Europe) for an automatic
// BIOS choice: the first area of the disc; Japan when unknown.
unsigned region_for(const std::string &areas);
// 0.3.0: regions to try for an automatic BIOS choice, best first: the
// release region of the file name ("(USA)", "(Europe)", "(Japan)"...), then
// North America, Japan, Europe; only regions the disc's area symbols accept.
std::vector<unsigned> region_candidates(const std::string &areas, const std::string &name);
// Reads the IP.BIN fields of a .cue's first data track. False when unreadable.
// 102: for a .m3u playlist, the fields of its first disc.
bool read_disc_header(const std::string &cue, std::string &product, std::string &areas);
// 102: the discs of a .m3u playlist (one image per line, relative to the
// playlist's folder or absolute; # comments and blank lines skipped; at most
// 16). Empty when the file cannot be read.
std::vector<std::string> read_playlist(const std::string &m3u);
// 102: true for a .m3u file name.
bool is_playlist(const std::string &path);

class Catalog {
public:
    ~Catalog();
    void scan(const std::string &root);
    void tick(unsigned budget=48);   // directory entries per call
    bool scanning() const {return scanning_;}
    const std::vector<Game> &games() const {return games_;}
    bool error() const {return error_;}
    void cancel();

private:
    std::vector<std::string> pending_;  // folders still to read
    std::vector<Game> games_;
    DIR *dir_=nullptr;
    std::string current_;
    bool scanning_=false, error_=false;
    void finish();
};

struct Folder {
    std::string name, path;
};
// Subfolders of path (sorted by name), and the number of .cue files directly in it.
std::vector<Folder> list_folders(const std::string &path, unsigned &cue_files);
// Parent folder of path, never above the SD card root.
std::string parent_folder(const std::string &path, const std::string &root);

}
