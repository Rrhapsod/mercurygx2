// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <dirent.h>
#include <cstdint>
namespace mercury {
/* Bounded incremental catalog. Paths are libc/UTF-8 bytes, never display labels.
 * No image is opened, parsed or hashed during directory enumeration. */
class BootSelection {
public:
    ~BootSelection();
    void cancel();
    void scan(const char *root);
    void tick();
    void move(uint16_t pressed);
    const char *disc() const {return selected_?images_[selected_-1]:nullptr;}
    const char *bios() const {return bios_path_;}
    unsigned region() const;
    enum : unsigned {RamAuto=0xFFu}; /* ram() with CART_AUTO: resolve from the disc */
    unsigned ram() const;
    /* 70: where the game image is drawn: 0 = TV, 1 = GamePad (the other
       screen stays black; only one presentation per frame). */
    unsigned screen() const {return screen_;}
    bool scanning() const {return scanning_;}
    unsigned count() const {return count_;}
    const char *scan_status() const {return status_;}
    void lines(char (&disc)[128],char (&region)[128],char (&ram)[128],char (&screen)[128]) const;
private:
    enum {Paths=64, Directories=32, Bytes=1024};
    char root_[Bytes]{}, images_[Paths][Bytes]{}, dirs_[Directories][Bytes]{}, bios_path_[Bytes]{};
    char status_[128]{};
    DIR *dir_=nullptr;
    unsigned count_=0, queued_=0, directory_=0, selected_=0, region_=0, ram_=0, screen_=0, focus_=0;
    bool scanning_=false, limited_=false, io_error_=false;
    void update_bios();
};
}
