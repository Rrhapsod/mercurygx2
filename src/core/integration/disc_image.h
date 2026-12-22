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
#ifdef MERCURYGX2_DISC_AHEAD
/* 0.5.1: end the read-ahead thread now (the core stop, before any free). */
void mgx_disc_quiesce(void);
#endif
const char *mgx_disc_error(void);
#ifdef MERCURYGX2_DISC_M3U
/* 102: 1 = lid open (status 3 to the CD block) until the next image opens. */
void mgx_disc_set_tray(int open);
#endif
#ifdef MERCURYGX2_DISC_CHD
/* 0.3.1: first 256 bytes of user data of a CHD's first data track (IP.BIN), own reader. */
int mgx_chd_ip(const char *path,unsigned char out[256]);
#endif
#ifdef MERCURYGX2_CART_AUTO
/* Product number (IP.BIN offset 0x20, trailing spaces removed) of a CUE image,
 * read with this drive's own parser before the core starts. 1 on success. */
int mgx_disc_product_id(const char *cue_path,char out[11]);
/* 0.4.1: product number and compatible peripherals (IP.BIN 0x50, trailing
 * spaces removed; peripherals may be NULL). 1 when the product was read. */
int mgx_disc_ip_fields(const char *cue_path,char product[11],char peripherals[17]);
/* 0.4.1: 1 when the peripherals field lists the 3D Control Pad ('E'). */
int mgx_pad_analog_auto(const char *peripherals);
/* Expansion cart for a product number: Mednafen's cart database plus the IDs
 * listed by Seta GX. 0, 1 or 4 MiB; *known=0 when the game is not listed. */
unsigned mgx_cart_auto_mib(const char *product,int *known);
/* 0.4.1: 1 when the game needs the SH-2 cache model (disc_image.c list). */
int mgx_cache_auto(const char *product);
#endif

#ifdef __cplusplus
}
#endif
