/* SPDX-License-Identifier: GPL-2.0-or-later
 * VDP2 on the GPU: descriptor table layout.
 *
 * Valid both as C and as GLSL preprocessor input (only #define). The CPU
 * (vidsoft per-line setup, unchanged) writes one header per layer and one row
 * per output line; the per-pixel work reads them. Layer indices are Titan's:
 * NBG3=0 NBG2=1 NBG1=2 NBG0/RBG1=3 RBG0=4 SPRITE=5; 6 is the compositor.
 * All words are u32; signed fields are stored as their two's complement. */
#ifndef VDP2GPU_LAYOUT_H
#define VDP2GPU_LAYOUT_H

#define VG_TEX_W 1024           /* every u32 table is a 1024-wide R32 texture */
#define VG_HDR_WORDS 256
#define VG_LINE_WORDS 128
#define VG_LINES 512
#define VG_HDR(L) ((L) * VG_HDR_WORDS)
#define VG_LINE(L, y) (8 * VG_HDR_WORDS + ((L) * VG_LINES + (y)) * VG_LINE_WORDS)
#define VG_DESC_WORDS (8 * VG_HDR_WORDS + 8 * VG_LINES * VG_LINE_WORDS)
#define VG_VRAM_WORDS 131072
#define VG_CRAM_WORDS 1024
#define VG_FB_WORDS 65536
#define VG_MASK_BYTES (704 * 512)
#define VG_COMPOSE 6
/* 76: words of a layer header / line row the per-pixel work can read (the
   highest H_* is 85, the highest line field L_P2 + R_* is 90); layer reuse
   compares these */
#define VG_HDR_USED 96
#define VG_LINE_USED 96

/* layer kinds */
#define VG_KIND_NONE 0
#define VG_KIND_SCROLL 1
#define VG_KIND_ROT 2
#define VG_KIND_SPRITE 3

/* ---- header words (all layers) ---- */
#define H_KIND 0
#define H_ROWS 1        /* output rows of the layer buffer */
#define H_WIDTH 2       /* output pixels per row */
#define H_WCTL 3
#define H_VDP2W 4
#define H_VDP2H 5
#define H_CCWCTL 6      /* color calculation window (WCTLD >> 8) */
#define H_CCCLIP 7      /* 8 words: clip0 xs xe ys ye, clip1 xs xe ys ye */
#define H_PRIORITY 15
#define H_SPECIALCODE 16
#define H_SCMODE 17     /* special color calculation mode */
#define H_SCFUNC 18     /* bitmap special color function */
#define H_ALPHA 19
#define H_LINESCREEN 20
#define H_SHADOW_EN 21
#define H_CRAMMODE 23
#define H_TRANSP 24
#define H_COLORNUMBER 25
#define H_CELLW 26
#define H_COLOROFFSET 27
#define H_CHARADDR 28   /* bitmap */
#define H_PALADDR 29    /* bitmap */
#define H_ISBITMAP 30
#define H_PATTERNWH 31
#define H_PAGEWH_BITS 32
#define H_PLANEW_BITS 33
#define H_PPW_BITS 34   /* plane pixel width bits */
#define H_PPH_BITS 35
#define H_MAPWH 36
#define H_PDS 37        /* pattern data size (1/2 words) */
#define H_PDS_BITS 38
#define H_AUXMODE 39
#define H_SUPP 40
#define H_VRSIZE 41     /* VRSIZE bit 15 */
#define H_X 42
#define H_XMASK 43
#define H_YMASK 44
#define H_MOSX 45       /* horizontal mosaic size (1..16) */
#define H_BADCYCLE 46
#define H_HIRES 47      /* rotation: each pixel drawn twice */
/* rotation */
#define H_R_SIMPLE 50   /* no coefficient table: plain rotation */
#define H_R_USERPW 51   /* RPMD 3: parameter window */
#define H_R_RPWCTL 52   /* WCTLD */
#define H_R_HASP2 53
#define H_R_P2TBL 64    /* 16 words: plane table of parameter 2 */
/* sprite */
#define H_SP_COLORMODE 50
#define H_SP_TYPE 51
#define H_SP_SWE 52     /* SPCTL bit 4: sprite window enabled */
#define H_SP_SPCCCS 53
#define H_SP_SPCCN 54
#define H_SP_CCCTL 55
#define H_SP_VDP1OFS 56
#define H_SP_PIXSIZE 57
#define H_SP_VDP1W 58
#define H_SP_VDP1H 59
#define H_SP_READOUT 60 /* 0 x=i, 1 rotated, 2 x=n (1024+hires), 3 x=n/2, 4 x=2n */
#define H_SP_PRIO 64    /* 8 words */
#define H_SP_CCT 72     /* 8 words */
#define H_SP_XST 80
#define H_SP_DX 81
#define H_SP_DXST 82
#define H_SP_YST 83
#define H_SP_DY 84
#define H_SP_DYST 85
/* compositor (layer 6) */
#define H_C_VALID 50    /* Titan has a blend function */
#define H_C_SIMPL 51
#define H_C_BLEND 52    /* TITAN_BLEND_TOP/BOTTOM/ADD */
#define H_C_SPCTL 53
#define H_C_ILLINE 54   /* first display line of this field */
#define H_C_ILINC 55
#define H_C_LAYERY 56   /* first layer row */
#define H_C_LPRIO 57    /* 5 words, Titan layers 0..4 */
#define H_C_ORDER 62    /* 5 words: simplified mode, layers with priority > 0 in
                           visiting order (priority, then layer, descending) */
#define H_C_NORDER 67   /* number of valid H_C_ORDER words */
#define H_C_HALF 68     /* 78, set by the GPU backend: bit L = layer L drawn at half width (hi-res
                           rotation: pixels 2k and 2k+1 are the same, rot_pixel uses ox >> 1) */
#define H_C_BOB 69      /* 80, set by the GPU backend: double-density interlace shown as its
                           current field only (rows 0.. of the output, display line first + 2y) */

/* ---- line rows ---- */
#define L_ENABLE 0
#define L_J 1           /* screen line used by the window tests */
#define L_Y 2           /* scroll: tile/bitmap y; sprite: framebuffer row */
#define L_ZOOMK 3       /* scroll: horizontal step * 65536 */
#define L_LSX 4         /* scroll: line scroll x */
#define L_CLIP 5        /* 8 words */
#define L_COFS 13       /* color offset on, r, g, b */
#define L_SPRIMODE 17
#define L_PLANETBL 18   /* 16 words */
/* 76: sprite rows reuse the plane table words: priority and color
   calculation ratio of each sprite register on this line */
#define L_SP_PRIO 18    /* 8 words */
#define L_SP_CCT 26     /* 8 words */
#define L_RPCLIP 34     /* rotation parameter window clips, 8 words */
#define L_P 48          /* rotation parameter used for this line */
#define L_P2 72         /* second rotation parameter */
/* rotation parameter fields (offsets from L_P / L_P2) */
#define R_XSP 0
#define R_YSP 1
#define R_DX 2
#define R_DY 3
#define R_KX 4
#define R_KY 5
#define R_XP 6
#define R_YP 7
#define R_MSB 8
#define R_COEFON 9
#define R_COEFMODE 10
#define R_COEFSIZE 11
#define R_COEFTBL 12
#define R_COEFY 13
#define R_RCOEFY 14
#define R_DKAX 15
#define R_PERPIX 16
#define R_SCREENOVER 17
#define R_LINESCREEN 18
#define R_COEFCRAM 19     /* 101: coefficient table in the color RAM (CRKTE) */
/* compositor rows (display line) */
#define C_BACK 0
#define C_LS 1          /* line screens 1..3 at C_LS+0..2 */

#endif
