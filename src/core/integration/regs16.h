// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
/* 0.4.1: the 16 SH-2 registers copied and compared in line. These run at
 * every slice start of both CPUs (~17,000 times per frame in Marvel); as
 * memcpy/memcmp calls they were most of the emulation core's memcpy time
 * on the console (physical 83 profile). Same values as the library calls. */
static inline void mgx_regs16_copy(uint32_t *d,const uint32_t *s) {
    d[0]=s[0];d[1]=s[1];d[2]=s[2];d[3]=s[3];d[4]=s[4];d[5]=s[5];d[6]=s[6];d[7]=s[7];
    d[8]=s[8];d[9]=s[9];d[10]=s[10];d[11]=s[11];d[12]=s[12];d[13]=s[13];d[14]=s[14];d[15]=s[15];
}
static inline int mgx_regs16_equal(const uint32_t *a,const uint32_t *b) {
    return ((a[0]^b[0])|(a[1]^b[1])|(a[2]^b[2])|(a[3]^b[3])|(a[4]^b[4])|(a[5]^b[5])|(a[6]^b[6])|(a[7]^b[7])|
            (a[8]^b[8])|(a[9]^b[9])|(a[10]^b[10])|(a[11]^b[11])|(a[12]^b[12])|(a[13]^b[13])|(a[14]^b[14])|(a[15]^b[15]))==0;
}
