/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * fid_tables.h - AMD K7 FID codes, multipliers and the allowed range.
 * Shared by the driver (validation) and the utility (parsing, output).
 */
#ifndef FID_TABLES_H
#define FID_TABLES_H

/*
 * Multiplier of each 5-bit FID code, in 0.5x units; 0 = no such code.
 * Source: the Athlon XP bridge tables (L3 / L6, FID[4:0]). Linux powernow-k7
 * agrees except 19h (22.5x there) and 1Eh/1Fh (invalid there).
 */
static const unsigned char kFidMult[32] = {
    22, /* 00h 11.0x */  23, /* 01h 11.5x */  24, /* 02h 12.0x */  25, /* 03h 12.5x */
    10, /* 04h  5.0x */  11, /* 05h  5.5x */  12, /* 06h  6.0x */  13, /* 07h  6.5x */
    14, /* 08h  7.0x */  15, /* 09h  7.5x */  16, /* 0Ah  8.0x */  17, /* 0Bh  8.5x */
    18, /* 0Ch  9.0x */  19, /* 0Dh  9.5x */  20, /* 0Eh 10.0x */  21, /* 0Fh 10.5x */
     6, /* 10h  3.0x */  38, /* 11h 19.0x */   8, /* 12h  4.0x */  40, /* 13h 20.0x */
    26, /* 14h 13.0x */  27, /* 15h 13.5x */  28, /* 16h 14.0x */  42, /* 17h 21.0x */
    30, /* 18h 15.0x */  44, /* 19h 22.0x */  32, /* 1Ah 16.0x */  33, /* 1Bh 16.5x */
    34, /* 1Ch 17.0x */  36, /* 1Dh 18.0x */  46, /* 1Eh 23.0x */  48  /* 1Fh 24.0x */
};

/* Lowest multiplier the tool sets, in 0.5x units (5.0x). */
#define FID_MIN_MULT 10

/* FID code of the highest multiplier (24.0x). */
#define FID_TOP 0x1F

/* Fields of C001_0042 (FidVidStatus), low dword. */
#define FIDVID_CURRFID(lo)  ((lo) & 0x1F)
#define FIDVID_STARTFID(lo) (((lo) >> 8) & 0x1F)
#define FIDVID_MAXFID(lo)   (((lo) >> 16) & 0x1F)

static __inline unsigned int FidMult(unsigned long fid)
{
    return (fid < 32) ? kFidMult[fid] : 0;
}

/* 1 if the FID may be set: 5.0x <= multiplier <= multiplier of maxFid. */
static __inline int FidAllowed(unsigned long fid, unsigned long maxFid)
{
    unsigned int m = FidMult(fid);
    return m >= FID_MIN_MULT && m <= FidMult(maxFid);
}

/*
 * FID written to the northbridge before the transition. The nForce2 NB keeps
 * a 16-row table (codes 00h..0Fh) from the BIOS ROM and only selects a row by
 * this FID; a code of 10h or above has no row: sent to the NB, it hangs the
 * CPU or cuts it off from memory until a board reset. For CPU codes 10h and
 * above (13x and up) send 03h (12.5x, the highest row) instead; the CPU still
 * gets its real FID through WRMSR C001_0041. Bench-tested 13x..24x.
 */
static __inline unsigned long NbFid(unsigned long fid)
{
    return (fid < 0x10) ? fid : 0x03;
}

#endif /* FID_TABLES_H */
