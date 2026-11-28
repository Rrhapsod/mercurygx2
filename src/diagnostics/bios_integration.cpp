// SPDX-License-Identifier: GPL-2.0-only
#include "bios_integration.h"
#include "core/integration/saturn_core.h"
#include <cstring>
#include <new>
namespace mercury {
namespace {
constexpr size_t rom_size=524288, chunk_size=16384;
uint32_t be32(const uint8_t *p) {
    return uint32_t(p[0])<<24 | uint32_t(p[1])<<16 | uint32_t(p[2])<<8 | p[3];
}
bool valid_vectors(const uint8_t *p) {
    const auto pc=be32(p),sp=be32(p+4);
    const auto area=pc>>29,stack_area=sp>>29,physical=pc&0x07ffffff,stack=sp&0x07ffffff;
    return (area==0 || area==1 || area==5) && physical<0x100000 && !(pc&1) &&
        (stack_area==0 || stack_area==1 || stack_area==5) && !(sp&3) &&
        ((stack>0x00200000 && stack<=0x00300000) || (stack>0x06000000 && stack<=0x06100000));
}
}
void BiosIntegration::release() {
    if(file_) { std::fclose(file_);file_=nullptr; }
    bios_.reset();
    if(core_) { mercury_saturn_stop();core_=false; }
}
void BiosIntegration::fail(const char *message) {
    std::snprintf(error_,sizeof(error_),"%s",message);
    release();state_=IntegrationState::Error;
}
void BiosIntegration::start(const char *path,unsigned region,unsigned ram_mib,const char *disc_path) {
    if(state_!=IntegrationState::Idle)return;
    region_=region;ram_mib_=ram_mib;
    if(disc_path && std::strlen(disc_path)>=sizeof(disc_path_)) {fail("DISC PATH TOO LONG");return;}
    std::snprintf(disc_path_,sizeof(disc_path_),"%s",disc_path?disc_path:"");
    if(!path || !*path) { fail("BIOS PATH MISSING");return; }
    file_=std::fopen(path,"rb");
    if(!file_) { fail("BIOS FILE COULD NOT BE OPENED");return; }
    if(std::fseek(file_,0,SEEK_END)!=0 || std::ftell(file_)!=long(rom_size) || std::fseek(file_,0,SEEK_SET)!=0) {
        fail("BIOS MUST BE EXACTLY 524288 BYTES");return;
    }
    bios_.reset(new(std::nothrow) uint8_t[rom_size]);
    if(!bios_) { fail("NOT ENOUGH MEMORY FOR BIOS");return; }
    state_=IntegrationState::Loading;
}
void BiosIntegration::tick(uint16_t buttons) {
    if(state_==IntegrationState::Loading) {
        const size_t n=rom_size-loaded_<chunk_size?rom_size-loaded_:chunk_size;
        if(std::fread(bios_.get()+loaded_,1,n,file_)!=n) { fail("BIOS READ FAILED");return; }
        digest_.update(bios_.get()+loaded_,n);loaded_+=n;
        if(loaded_==rom_size) {
            if(std::fgetc(file_)!=EOF || std::ferror(file_)) { fail("BIOS SIZE CHANGED OR READ FAILED");return; }
            std::fclose(file_);file_=nullptr;
            digest_.hex(hash_);
            if(!valid_vectors(bios_.get())) { fail("BIOS RESET VECTORS INVALID");return; }
            state_=IntegrationState::Initializing;
        }
    } else if(state_==IntegrationState::Initializing) {
#ifdef MERCURYGX2_DISC_BOOT
        const int result=mercury_saturn_start_disc(bios_.get(),loaded_,region_,ram_mib_,disc_path_);
#else
        const int result=mercury_saturn_start(bios_.get(),loaded_,region_,ram_mib_);
#endif
        if(result!=0) { fail(mercury_saturn_error());return; }
        core_=true;bios_.reset();state_=IntegrationState::Running;
    } else if(state_==IntegrationState::Running) {
        if(mercury_saturn_frame(buttons)!=0)fail(mercury_saturn_error());
    }
}
void BiosIntegration::reset() {
    release();state_=IntegrationState::Idle;loaded_=0;digest_=Sha256{};
    error_[0]=hash_[0]=disc_path_[0]=0;
}
void BiosIntegration::stop() {
    release();
    if(state_!=IntegrationState::Idle && state_!=IntegrationState::Error)state_=IntegrationState::Stopped;
}
}
