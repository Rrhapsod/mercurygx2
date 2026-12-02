// SPDX-License-Identifier: GPL-2.0-only
#include "boot_selection.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <sys/stat.h>
#include <cerrno>
namespace mercury {
BootSelection::~BootSelection() {cancel();}
void BootSelection::cancel() {
    if(dir_) {closedir(dir_);dir_=nullptr;}
    scanning_=false;
}
void BootSelection::update_bios() {
    const char *name=region_==0?"saturn_bios_J.bin":region_==1?"saturn_bios_U.bin":"saturn_bios_E.bin";
    const size_t n=std::strlen(root_);
    std::memcpy(bios_path_,root_,n);std::memcpy(bios_path_+n,"/bios/",6);
    std::strcpy(bios_path_+n+6,name);
}
void BootSelection::scan(const char *root) {
    cancel();
    count_=selected_=directory_=queued_=0;limited_=io_error_=false;scanning_=false;
    if(!root || std::strlen(root)+32>=sizeof(root_)) {
        std::snprintf(status_,sizeof(status_),"GAME DIRECTORY PATH TOO LONG");return;
    }
    std::snprintf(root_,sizeof(root_),"%s",root);update_bios();
    const size_t n=std::strlen(root_);
    std::memcpy(dirs_[queued_],root_,n);std::memcpy(dirs_[queued_++]+n,"/games",7);
    scanning_=true;std::snprintf(status_,sizeof(status_),"LOOKING FOR CUE IMAGES...");
}
void BootSelection::tick() {
    if(!scanning_)return;
    for(unsigned step=0;step<16;++step) {
        if(!dir_) {
            if(directory_>=queued_) {
                scanning_=false;
                std::qsort(images_,count_,Bytes,[](const void *a,const void *b){return std::strcmp(static_cast<const char *>(a),static_cast<const char *>(b));});
                std::snprintf(status_,sizeof(status_),"%u CUE IMAGES%s%s",count_,limited_?" - CATALOG LIMIT REACHED":"",io_error_?" - DIRECTORY READ ERROR":"");
                return;
            }
            dir_=opendir(dirs_[directory_]);
            if(!dir_) {io_error_=true;++directory_;continue;}
        }
        errno=0;
        const auto *entry=readdir(dir_);
        if(!entry) {
            if(errno)io_error_=true;
            closedir(dir_);dir_=nullptr;++directory_;continue;
        }
        if(!std::strcmp(entry->d_name,".") || !std::strcmp(entry->d_name,".."))continue;
        char path[Bytes];
        const int n=std::snprintf(path,sizeof(path),"%s/%s",dirs_[directory_],entry->d_name);
        if(n<0 || static_cast<size_t>(n)>=sizeof(path)) {limited_=true;continue;}
        struct stat info{};
        if(lstat(path,&info)) {io_error_=true;continue;}
        if(S_ISDIR(info.st_mode)) {
            if(queued_==Directories) {limited_=true;continue;}
            std::memcpy(dirs_[queued_++],path,static_cast<size_t>(n)+1);
        } else if(S_ISREG(info.st_mode)) {
            const char *ext=std::strrchr(entry->d_name,'.');
            if(!ext || (strcasecmp(ext,".cue") && strcasecmp(ext,".iso") && strcasecmp(ext,".chd")))continue; /* 0.3.1: ISO, CHD */
            if(count_==Paths) {limited_=true;continue;}
            std::memcpy(images_[count_++],path,static_cast<size_t>(n)+1);
        }
    }
}
unsigned BootSelection::region() const {static constexpr unsigned ids[]={1,4,12};return ids[region_];}
#ifdef MERCURYGX2_CART_AUTO
/* AUTO (default) is resolved from the disc header by the caller. */
unsigned BootSelection::ram() const {static constexpr unsigned sizes[]={RamAuto,0,1,4};return sizes[ram_];}
static constexpr unsigned RamChoices=4;
static const char *ram_name(unsigned i) {return i==0?"AUTO (BY GAME ID)":i==1?"NONE":i==2?"1 MiB":"4 MiB";}
#else
unsigned BootSelection::ram() const {static constexpr unsigned sizes[]={0,1,4};return sizes[ram_];}
static constexpr unsigned RamChoices=3;
static const char *ram_name(unsigned i) {return i==0?"NONE":i==1?"1 MiB":"4 MiB";}
#endif
void BootSelection::move(uint16_t pressed) {
    if(pressed&1)focus_=(focus_+3)%4;
    if(pressed&4)focus_=(focus_+1)%4;
    if(scanning_)return;
    const int direction=(pressed&2)?1:(pressed&8)?-1:0;
    if(!direction)return;
    unsigned *value=focus_==0?&selected_:focus_==1?&region_:focus_==2?&ram_:&screen_;
    const unsigned choices=focus_==0?count_+1:focus_==2?RamChoices:focus_==3?2:3;
    *value=(*value+choices+direction)%choices;
    update_bios();
}
void BootSelection::lines(char (&disc)[128],char (&region_line)[128],char (&ram_line)[128],char (&screen_line)[128]) const {
    const char *name=this->disc()?this->disc()+std::strlen(root_)+7:"NO DISC - SATURN BIOS";
    std::snprintf(disc,128,"%c DISC: %.100s",focus_==0?'>':' ',name);
    std::snprintf(region_line,128,"%c REGION: %s",focus_==1?'>':' ',region_==0?"JAPAN / NTSC":region_==1?"NORTH AMERICA / NTSC":"EUROPE / PAL");
    std::snprintf(ram_line,128,"%c RAM EXPANSION: %s",focus_==2?'>':' ',ram_name(ram_));
    std::snprintf(screen_line,128,"%c SCREEN: %s",focus_==3?'>':' ',screen_==0?"TV":"GAMEPAD");
}
}
