// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Single owner, synchronous read-only drive: BINARY CUE (MODE1/2352,
 * MODE2/2352, AUDIO, MODE1/2048 tracks), ISO (one 2048-byte data track) and,
 * with DISC_CHD, CHD CD images. No subchannel images, filesystem guessing or
 * quickload. */
typedef struct {
    unsigned mounted, files, tracks, leadout;
    uint64_t reads, failures;
} MgxDiscStats;
void mgx_disc_stats(MgxDiscStats *out);
const char *mgx_disc_error(void);
#ifdef MERCURYGX2_DISC_CHD
/* 0.3.1: first 256 bytes of user data of a CHD's first data track (IP.BIN), own reader. */
int mgx_chd_ip(const char *path,unsigned char out[256]);
#endif
#ifdef MERCURYGX2_CART_AUTO
/* Product number (IP.BIN offset 0x20, trailing spaces removed) of a CUE image,
 * read with this drive's own parser before the core starts. 1 on success. */
int mgx_disc_product_id(const char *cue_path,char out[11]);
/* Expansion cart for a product number: Mednafen's cart database plus the IDs
 * listed by Seta GX. 0, 1 or 4 MiB; *known=0 when the game is not listed. */
unsigned mgx_cart_auto_mib(const char *product,int *known);
#endif

#ifdef __cplusplus
}
#endif
