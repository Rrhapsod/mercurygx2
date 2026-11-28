// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "sha256.h"
#include <cstdio>
#include <memory>
namespace mercury {
enum class IntegrationState { Idle, Loading, Initializing, Running, Error, Stopped };
class BiosIntegration {
public:
    ~BiosIntegration() { stop(); }
    void start(const char *path, unsigned region=1, unsigned ram_mib=0, const char *disc_path=nullptr);
    void reset();
    void tick(uint16_t pad_buttons=0);
    void stop();
    IntegrationState state() const { return state_; }
    const char *error() const { return error_; }
    const char *hash() const { return hash_; }
    size_t loaded() const { return loaded_; }
    bool released() const { return !file_ && !bios_ && !core_; }
private:
    IntegrationState state_=IntegrationState::Idle;
    FILE *file_=nullptr;
    std::unique_ptr<uint8_t[]> bios_;
    Sha256 digest_;
    size_t loaded_=0;
    unsigned region_=1, ram_mib_=0;
    bool core_=false;
    char error_[192]{}, hash_[65]{}, disc_path_[1024]{};
    void fail(const char *message);
    void release();
};
}
