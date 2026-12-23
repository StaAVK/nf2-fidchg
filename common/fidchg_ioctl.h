/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * fidchg_ioctl.h - interface between fidchg.sys and fidchg.exe.
 *
 * The driver does two things: STATUS returns a fixed set of registers, and
 * SETFID performs one multiplier transition. The utility passes only the FID
 * code and SGTC; every MSR, port and register is fixed inside the driver.
 */
#ifndef FIDCHG_IOCTL_H
#define FIDCHG_IOCTL_H

#define FIDCHG_NT_DEVICE_NAME   L"\\Device\\FidChg"
#define FIDCHG_DOS_DEVICE_NAME  L"\\DosDevices\\FidChg"
#define FIDCHG_WIN32_NAME       "\\\\.\\FidChg"

/*
 * Northbridges (0:0.0 device/vendor) the transition is known to work on.
 * Others are refused; add an ID only after a successful test on that chip.
 */
static const unsigned long kFidchgNbIds[] = {
    0x01E010DEUL,   /* NVIDIA nForce2 (tested: rev C1, ASUS A7N8X-X) */
};
#define FIDCHG_NB_ID_COUNT (sizeof(kFidchgNbIds) / sizeof(kFidchgNbIds[0]))

static __inline int FidchgNbKnown(unsigned long venDev)
{
    unsigned int i;
    for (i = 0; i < FIDCHG_NB_ID_COUNT; i++)
        if (kFidchgNbIds[i] == venDev)
            return 1;
    return 0;
}

/*
 * SGTC: bus clocks the CPU stays disconnected while its PLL relocks
 * (C001_0041 EDX[19:0]). The utility picks it from the bus clock; the driver
 * only checks the range.
 */
#define FIDCHG_SGTC_MIN 0x1000UL
#define FIDCHG_SGTC_MAX 0xFFFFFUL

#define FIDCHG_DEVICE_TYPE 0x8001  /* vendor range of FILE_DEVICE_* */
#define FIDCHG_IOCTL_BASE  0x800   /* vendor range of function codes */

#define IOCTL_FIDCHG_STATUS \
    CTL_CODE(FIDCHG_DEVICE_TYPE, FIDCHG_IOCTL_BASE + 0, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_FIDCHG_SETFID \
    CTL_CODE(FIDCHG_DEVICE_TYPE, FIDCHG_IOCTL_BASE + 1, METHOD_BUFFERED, FILE_WRITE_ACCESS)

/*
 * Bumped when a structure below changes in a way that breaks existing programs.
 * STATUS may grow without that: new fields are added at the end, and a program
 * that passes the shorter buffer gets only the fields that fit (never less than
 * FIDCHG_STATUS_V1_SIZE).
 */
#define FIDCHG_IFACE_VERSION 5

/* How the driver gets to C001_0041 and C001_0042 (FIDCHG_STATUS.FidAccess). */
#define FIDCHG_FID_NONE    0  /* no access: not a K7, or a locked one that does not open */
#define FIDCHG_FID_NATIVE  1  /* the CPU reports FID control and the MSRs are open */
#define FIDCHG_FID_DEBUG   2  /* locked: opened through debug MSR C001_1014 */

/* Microcode update that makes a locked core report FID control (FIDCHG_STATUS.Ucode). */
#define FIDCHG_UCODE_NONE    0  /* not needed, the FID MSRs do not open, or another northbridge */
#define FIDCHG_UCODE_LOADED  1  /* loaded; stays in the CPU until a reset */
#define FIDCHG_UCODE_NO_CORE 2  /* the driver has no update for this core */
#define FIDCHG_UCODE_BUSY    3  /* another update is loaded, left alone */
#define FIDCHG_UCODE_FAILED  4  /* the CPU did not take it */

/* How the driver reaches the arm page (FIDCHG_STATUS.ArmMode). */
#define FIDCHG_ARM_NONE    0  /* not reachable: SETFID refuses */
#define FIDCHG_ARM_MAPPED  1  /* MmMapIoSpace (PAE kernel, or the page below 4 GB) */
#define FIDCHG_ARM_PSE36   2  /* temporary 4 MB PSE-36 page during the transition */

#pragma pack(push, 4)

/* STATUS reply: raw register values; the utility decodes them. */
typedef struct _FIDCHG_STATUS {
    unsigned long  IfaceVersion;   /* FIDCHG_IFACE_VERSION */
    unsigned long  ArmMode;        /* FIDCHG_ARM_* */
    unsigned long  Cr4;            /* CR4: bit 4 PSE, bit 5 PAE */
    unsigned long  ArmPhysLo;      /* arm address: SpecCycBase with PA[32] = UpperAddr[0], */
    unsigned long  ArmPhysHi;      /* both read when the driver loaded */

    unsigned long  CpuidMaxStd;    /* CPUID 0: EAX */
    unsigned long  CpuidVendorEbx; /* "Auth" */
    unsigned long  CpuidVendorEdx; /* "enti" */
    unsigned long  CpuidVendorEcx; /* "cAMD" */
    unsigned long  Cpuid1Eax;      /* family/model/stepping */
    unsigned long  Cpuid8007Edx;   /* bit 1 = FID control, bit 2 = VID control */

    unsigned long  Msr0042Lo;      /* C001_0042 FidVidStatus */
    unsigned long  Msr0042Hi;
    unsigned long  UpperAddr;      /* C001_0104 */
    unsigned long  SpecCycBase;    /* C001_0103 */

    unsigned long  NbVenDev;       /* 0:0.0 +00 */
    unsigned long  NbE0;           /* 0:0.0 +E0, latched FID in [30:26] */
    unsigned long  NbE4;           /* 0:0.0 +E4, [28] = FID change enable */
    unsigned long  Lag;            /* I/O lag on port 87h now, 0 = correct */

    /* Added after v1.0.0. */
    unsigned long  FidAccess;      /* FIDCHG_FID_* */
    unsigned long  MaxFid;         /* FID with the highest multiplier SETFID accepts */
    unsigned long  Ucode;          /* FIDCHG_UCODE_* */
} FIDCHG_STATUS;

#define FIDCHG_STATUS_V1_SIZE 76   /* up to and including Lag */

/* AMD family 6 (K7)? */
static __inline int FidchgIsK7(const FIDCHG_STATUS *s)
{
    return s->CpuidVendorEbx == 0x68747541UL     /* "Auth" */
        && s->CpuidVendorEdx == 0x69746E65UL     /* "enti" */
        && s->CpuidVendorEcx == 0x444D4163UL     /* "cAMD" */
        && ((s->Cpuid1Eax >> 8) & 0xF) == 6;
}

/*
 * K7 whose FID MSRs the driver can use? On any other CPU it does not read the
 * MSRs (they may not exist and would raise #GP): only IfaceVersion, Cr4 and
 * the CPUID fields of STATUS are filled in.
 */
static __inline int FidchgCpuOk(const FIDCHG_STATUS *s)
{
    return FidchgIsK7(s) && s->FidAccess != FIDCHG_FID_NONE;
}

typedef struct _FIDCHG_SETFID_IN {
    unsigned long  IfaceVersion;   /* FIDCHG_IFACE_VERSION */
    unsigned long  Fid;            /* target FID code, validated by the driver */
    unsigned long  Sgtc;           /* C001_0041 EDX, FIDCHG_SGTC_MIN..FIDCHG_SGTC_MAX */
} FIDCHG_SETFID_IN;

/* SETFID reply. Status != FIDCHG_ERR_OK: no transition was made. */
typedef struct _FIDCHG_SETFID_OUT {
    unsigned long  Status;         /* FIDCHG_ERR_* */
    unsigned long  NbFid;          /* FID written to the NB (port 84h) */
    unsigned long  Sgtc;           /* SGTC used */
    unsigned long  PdeSlot;        /* FIDCHG_ARM_PSE36: page directory entry used, else 0 */
    unsigned long  Msr0042Lo;      /* after the transition */
    unsigned long  Msr0042Hi;
    unsigned long  NbE0;           /* after the transition */
    unsigned long  NbE4;           /* after the transition */
    unsigned long  Lag;            /* I/O lag on port 87h, 0 = correct */
    unsigned long  WrmsrTscLo;     /* duration of WRMSR C001_0041 in TSC clocks */
    unsigned long  WrmsrTscHi;
} FIDCHG_SETFID_OUT;

#pragma pack(pop)

#define FIDCHG_ERR_OK            0
#define FIDCHG_ERR_IFACE         1  /* interface version mismatch */
#define FIDCHG_ERR_ARM_UNMAPPED  2  /* arm page not reachable (FIDCHG_ARM_NONE) */
#define FIDCHG_ERR_NB            3  /* northbridge not in kFidchgNbIds */
#define FIDCHG_ERR_UPPERADDR     4  /* C001_0104[1:0] is not 01, or changed since the driver loaded */
#define FIDCHG_ERR_SPECCYC       5  /* C001_0103 not page aligned, or changed since the driver loaded */
#define FIDCHG_ERR_FID_RANGE     6  /* unknown FID code or below 5.0x */
#define FIDCHG_ERR_FID_MAX       7  /* multiplier above FIDCHG_STATUS.MaxFid */
#define FIDCHG_ERR_NOT_K7        8  /* not an AMD K7 */
#define FIDCHG_ERR_SGTC          9  /* SGTC out of range */
#define FIDCHG_ERR_ARM_NOSLOT   10  /* PSE-36: no free kernel page directory entry */
#define FIDCHG_ERR_LOCKED       11  /* no FID control, or locked and C001_1014 does not open it */

#endif /* FIDCHG_IOCTL_H */
