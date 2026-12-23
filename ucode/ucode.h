/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ucode.h - microcode updates built into the driver, one file per core.
 *
 * Each update has a single hook: CPUID 8000_0007 returns EDX = 7 (temperature
 * sensor, FID control, VID control). Programs that check this flag then read the
 * multiplier from C001_0042.
 *
 * An update fits only the core it was made for: the hook is an address in the
 * microcode ROM, and that differs between cores. To add a core, put its update
 * into k7_XXXX.h (XXXX = CPUID 1 EAX) and add it below, to the includes and to
 * kFidchgUcode. Nothing else depends on the core.
 */
#ifndef UCODE_H
#define UCODE_H

#define FIDCHG_UCODE_MATCHES    8
#define FIDCHG_UCODE_TRIADS     32
#define FIDCHG_UCODE_DWORDS     (FIDCHG_UCODE_TRIADS * 7)

/*
 * K7 microcode update, as WRMSR C001_0020 takes it. The CPU checks LoaderId and
 * Checksum (the sum of Data) and raises #GP if they are wrong. Execution that
 * reaches the ROM address Match[n] goes to triad 2n of the update instead.
 */
typedef struct _FIDCHG_UCODE {
    unsigned long  Date;
    unsigned long  PatchId;        /* MSR 8B reads this while the update is loaded */
    unsigned short LoaderId;
    unsigned char  Triads;
    unsigned char  Init;
    unsigned long  Checksum;
    unsigned long  NbId;
    unsigned long  SbId;
    unsigned long  Cpuid;          /* CPUID 1 EAX of the only core it is for */
    unsigned long  Signature;
    unsigned long  Match[FIDCHG_UCODE_MATCHES];
    unsigned long  Data[FIDCHG_UCODE_DWORDS];
} FIDCHG_UCODE;                    /* 960 bytes */

#include "k7_0680.h"
#include "k7_0681.h"
#include "k7_06A0.h"
#include "k7_0670.h"
#include "k7_0662.h"

static const FIDCHG_UCODE *const kFidchgUcode[] = {
    &kUcode0680,
    &kUcode0681,
    &kUcode06A0,
    &kUcode0670,
    &kUcode0662,
};
#define FIDCHG_UCODE_COUNT (sizeof(kFidchgUcode) / sizeof(kFidchgUcode[0]))

/* The update for a core, or 0 if there is none. */
static __inline const FIDCHG_UCODE *FidchgUcodeFor(unsigned long cpuid1Eax)
{
    unsigned int i;
    for (i = 0; i < FIDCHG_UCODE_COUNT; i++)
        if (kFidchgUcode[i]->Cpuid == cpuid1Eax)
            return kFidchgUcode[i];
    return 0;
}

#endif /* UCODE_H */
