// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstddef>
#include <cstdint>
namespace mercury {
// Streaming SHA-256 (FIPS 180-4); bytes enter in file order on either host.
class Sha256 {
public:
    void update(const uint8_t *data, size_t size);
    void hex(char out[65]); // Finalizes this instance.
private:
    uint32_t h_[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                     0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    uint8_t block_[64]{};
    size_t used_ = 0;
    uint64_t bytes_ = 0;
    void compress();
};
}
