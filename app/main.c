/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * fidchg.exe - console utility: AMD K7 multiplier change on NVIDIA nForce2.
 *
 * Installs fidchg.sys (next to the exe) as a kernel service for the duration
 * of the run, talks to it through two IOCTLs, then stops and removes it.
 * Needs administrator rights.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fidchg_ioctl.h"
#include "fid_tables.h"
#include "version.h"

#define SVC_NAME    "FidChg"
#define SVC_DISPLAY "K7 nForce2 FID change"
#define NO_FID      0xFFFFFFFFUL

/* ---- driver service ---- */

static void GetSysPath(char *buf, DWORD cb)
{
    char *slash;
    GetModuleFileNameA(NULL, buf, cb);
    slash = strrchr(buf, '\\');
    if (slash)
        slash[1] = 0;
    strncat(buf, "fidchg.sys", cb - strlen(buf) - 1);
}

static int DriverInstallStart(SC_HANDLE *phScm, SC_HANDLE *phSvc)
{
    char sysPath[MAX_PATH];
    SC_HANDLE scm, svc;

    GetSysPath(sysPath, sizeof(sysPath));
    if (GetFileAttributesA(sysPath) == INVALID_FILE_ATTRIBUTES) {
        printf("ERROR: fidchg.sys not found next to the exe (%s)\n", sysPath);
        return 0;
    }

    scm = OpenSCManagerA(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!scm) {
        printf("ERROR: OpenSCManager %lu (run as Administrator)\n", GetLastError());
        return 0;
    }

    /* Remove a service left over by an interrupted run. */
    svc = OpenServiceA(scm, SVC_NAME, SERVICE_ALL_ACCESS);
    if (svc) {
        SERVICE_STATUS ss;
        ControlService(svc, SERVICE_CONTROL_STOP, &ss);
        DeleteService(svc);
        CloseServiceHandle(svc);
    }

    svc = CreateServiceA(scm, SVC_NAME, SVC_DISPLAY, SERVICE_ALL_ACCESS,
                         SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL,
                         sysPath, NULL, NULL, NULL, NULL, NULL);
    if (!svc) {
        printf("ERROR: CreateService %lu\n", GetLastError());
        CloseServiceHandle(scm);
        return 0;
    }

    if (!StartServiceA(svc, 0, NULL)) {
        DWORD e = GetLastError();
        if (e != ERROR_SERVICE_ALREADY_RUNNING) {
            printf("ERROR: StartService %lu\n", e);
            DeleteService(svc);
            CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            return 0;
        }
    }

    *phScm = scm;
    *phSvc = svc;
    return 1;
}

static void DriverStopRemove(SC_HANDLE hScm, SC_HANDLE hSvc)
{
    SERVICE_STATUS ss;
    if (hSvc) {
        ControlService(hSvc, SERVICE_CONTROL_STOP, &ss);
        DeleteService(hSvc);
        CloseServiceHandle(hSvc);
    }
    if (hScm)
        CloseServiceHandle(hScm);
}

/* ---- helpers ---- */

/* Core clock: TSC against QueryPerformanceCounter over 250 ms, in 0.1 MHz. */
static unsigned long MeasureMHz10(void)
{
    LARGE_INTEGER qf, q0, q1;
    unsigned __int64 t0, t1, dq;

    if (!QueryPerformanceFrequency(&qf))
        return 0;
    QueryPerformanceCounter(&q0);
    t0 = ReadTimeStampCounter();
    Sleep(250);
    t1 = ReadTimeStampCounter();
    QueryPerformanceCounter(&q1);
    dq = (unsigned __int64)(q1.QuadPart - q0.QuadPart);
    if (!dq)
        return 0;
    return (unsigned long)((t1 - t0) * (unsigned __int64)qf.QuadPart * 10 / dq / 1000000);
}

/* Multiplier text for a FID code, e.g. "12.5x". */
static const char *MultStr(unsigned long fid, char *s)
{
    unsigned int m = FidMult(fid);
    if (!m)
        strcpy(s, "?");
    else if (m & 1)
        sprintf(s, "%u.5x", m / 2);
    else
        sprintf(s, "%ux", m / 2);
    return s;
}

/* "5", "5.5", "13x" ... -> multiplier in 0.5x units, 0 if not a multiplier. */
static unsigned int ParseMult(const char *arg)
{
    unsigned int ip = 0, half = 0;
    const char *p = arg;

    if (*p < '0' || *p > '9')
        return 0;
    while (*p >= '0' && *p <= '9')
        ip = ip * 10 + (unsigned int)(*p++ - '0');
    if (*p == '.') {
        if (p[1] == '5')
            half = 1;
        else if (p[1] != '0')
            return 0;
        p += 2;
    }
    if (*p == 'x' || *p == 'X')
        p++;
    return (*p == 0 && ip < 100) ? ip * 2 + half : 0;
}

/* Multiplier in 0.5x units -> FID code, or NO_FID. */
static unsigned long FidFromMult(unsigned int mult)
{
    unsigned long fid;
    for (fid = 0; fid < 32; fid++)
        if (kFidMult[fid] == mult)
            return fid;
    return NO_FID;
}

/* Allowed FIDs in ascending multiplier order, up to maxMult (0.5x units). */
static int AllowedFids(unsigned long maxFid, unsigned int maxMult, unsigned long out[32])
{
    unsigned int m;
    int n = 0;
    for (m = FID_MIN_MULT; m <= maxMult; m++) {
        unsigned long fid = FidFromMult(m);
        if (fid != NO_FID && FidAllowed(fid, maxFid))
            out[n++] = fid;
    }
    return n;
}

static const char *ErrText(unsigned long e)
{
    switch (e) {
    case FIDCHG_ERR_OK:           return "ok";
    case FIDCHG_ERR_IFACE:        return "driver interface version mismatch";
    case FIDCHG_ERR_ARM_UNMAPPED: return "arm page not reachable (no PSE-36 and no PAE)";
    case FIDCHG_ERR_ARM_NOSLOT:   return "no free page directory entry for the arm page";
    case FIDCHG_ERR_NB:           return "northbridge not supported";
    case FIDCHG_ERR_UPPERADDR:    return "MSR C001_0104 bits 1:0 are not 01, or changed";
    case FIDCHG_ERR_SPECCYC:      return "MSR C001_0103 not page aligned, or changed";
    case FIDCHG_ERR_SGTC:         return "SGTC out of range";
    case FIDCHG_ERR_FID_RANGE:    return "unknown multiplier or below 5x";
    case FIDCHG_ERR_FID_MAX:      return "multiplier above the CPU maximum (MaxFID)";
    case FIDCHG_ERR_NOT_K7:       return "not an AMD K7 processor";
    case FIDCHG_ERR_LOCKED:       return "no FID control, or it is locked and does not open";
    default:                      return "unknown error";
    }
}

static const char *UcodeText(unsigned long u)
{
    switch (u) {
    case FIDCHG_UCODE_LOADED:  return "loaded, CPUID reports FID control until a reset";
    case FIDCHG_UCODE_NO_CORE: return "none for this core, other programs see it locked";
    case FIDCHG_UCODE_BUSY:    return "not loaded, another update is active";
    case FIDCHG_UCODE_FAILED:  return "not accepted by the CPU";
    default:                   return "not loaded, northbridge not supported";
    }
}

static int GetStatus(HANDLE h, FIDCHG_STATUS *s)
{
    DWORD got = 0;
    if (!DeviceIoControl(h, (DWORD)IOCTL_FIDCHG_STATUS, NULL, 0, s, sizeof(*s), &got, NULL)) {
        printf("ERROR: STATUS ioctl %lu\n", GetLastError());
        return 0;
    }
    if (got < sizeof(*s)) {
        printf("ERROR: fidchg.sys is older than fidchg.exe\n");
        return 0;
    }
    if (s->IfaceVersion != FIDCHG_IFACE_VERSION) {
        printf("ERROR: driver interface version %lu, expected %d\n",
               s->IfaceVersion, FIDCHG_IFACE_VERSION);
        return 0;
    }
    return 1;
}

/* Bus clock in 0.1 MHz: core clock divided by the current multiplier. */
static unsigned long MeasureFsb10(const FIDCHG_STATUS *s, unsigned long *mhz10)
{
    unsigned int m = FidMult(FIDVID_CURRFID(s->Msr0042Lo));
    *mhz10 = MeasureMHz10();
    return m ? *mhz10 * 2 / m : 0;
}

/*
 * SGTC for the bus clock, as the Award BIOS programs it for mobile K7:
 * 2710h at 100 MHz, 3415h at 133, 411Ah at 166, 4E20h at 200 (about 100 us).
 */
static unsigned long SgtcForFsb(unsigned long fsb10)
{
    if (fsb10 < 1165) return 0x2710;
    if (fsb10 < 1500) return 0x3415;
    if (fsb10 < 1835) return 0x411A;
    return 0x4E20;
}

/* SGTC to use: the --sgtc value if given, else from the measured bus clock. */
static unsigned long PickSgtc(HANDLE h, unsigned long sgtcOverride)
{
    FIDCHG_STATUS s;
    unsigned long mhz10, fsb10, sgtc;

    if (!GetStatus(h, &s))
        return 0;
    if (!FidchgCpuOk(&s))
        return FIDCHG_SGTC_MIN;     /* nothing to measure: the driver will refuse */
    fsb10 = MeasureFsb10(&s, &mhz10);
    if (sgtcOverride) {
        sgtc = sgtcOverride;
        printf("SGTC %lX (--sgtc), FSB %lu.%lu MHz\n", sgtc, fsb10 / 10, fsb10 % 10);
    } else {
        sgtc = SgtcForFsb(fsb10);
        printf("SGTC %lX for FSB %lu.%lu MHz\n", sgtc, fsb10 / 10, fsb10 % 10);
    }
    return sgtc;
}

/* ---- commands ---- */

static int CmdStatus(HANDLE h)
{
    FIDCHG_STATUS s;
    unsigned long mhz10, fsb10, curr, start, maxf, list[32];
    char b1[8], b2[8], b3[8], b4[8];
    int n, i;

    if (!GetStatus(h, &s))
        return 1;

    printf("fidchg " FIDCHG_VERSION_STR "\n");
    printf("CPU     : %.4s%.4s%.4s  CPUID 1 EAX=%08lX  8000_0007 EDX=%08lX%s\n",
           (char *)&s.CpuidVendorEbx, (char *)&s.CpuidVendorEdx, (char *)&s.CpuidVendorEcx,
           s.Cpuid1Eax, s.Cpuid8007Edx,
           s.FidAccess == FIDCHG_FID_NATIVE ? " (FID control)" :
           s.FidAccess == FIDCHG_FID_DEBUG  ? " (FID control locked, opened through MSR C001_1014)" :
                                              " (NO FID control)");
    if (!FidchgCpuOk(&s)) {
        printf("Not supported: %s\n", ErrText(FidchgIsK7(&s) ? FIDCHG_ERR_LOCKED : FIDCHG_ERR_NOT_K7));
        return 0;
    }

    if (s.FidAccess == FIDCHG_FID_DEBUG)
        printf("Ucode   : %s\n", UcodeText(s.Ucode));

    curr  = FIDVID_CURRFID(s.Msr0042Lo);
    start = FIDVID_STARTFID(s.Msr0042Lo);
    maxf  = FIDVID_MAXFID(s.Msr0042Lo);
    fsb10 = MeasureFsb10(&s, &mhz10);

    printf("FidVid  : C001_0042=%08lX%08lX  current %s  start %s  max %s",
           s.Msr0042Hi, s.Msr0042Lo,
           MultStr(curr, b1), MultStr(start, b2), MultStr(maxf, b3));
    if (s.MaxFid != maxf)
        printf(" (limit off, up to %s)", MultStr(s.MaxFid, b4));
    printf("\n");
    printf("Clock   : %lu.%lu MHz, FSB %lu.%lu MHz, SGTC %lX\n",
           mhz10 / 10, mhz10 % 10, fsb10 / 10, fsb10 % 10, SgtcForFsb(fsb10));
    printf("SysBus  : C001_0104=%lX  C001_0103=%08lX\n", s.UpperAddr, s.SpecCycBase);
    printf("NB 0:0.0: ID=%08lX%s  E0=%08lX (FID %02lX)  E4=%08lX\n",
           s.NbVenDev, FidchgNbKnown(s.NbVenDev) ? "" : " (not supported)",
           s.NbE0, (s.NbE0 >> 26) & 0x1F, s.NbE4);
    printf("I/O lag : %lu%s\n", s.Lag, s.Lag ? " (bus writes are shifted!)" : "");
    printf("Arm page: %lX_%08lX %s  (CR4=%08lX)\n", s.ArmPhysHi, s.ArmPhysLo,
           s.ArmMode == FIDCHG_ARM_MAPPED ? "mapped" :
           s.ArmMode == FIDCHG_ARM_PSE36  ? "via PSE-36 4 MB page" :
                                            "NOT reachable, set will fail", s.Cr4);

    n = AllowedFids(s.MaxFid, FidMult(FID_TOP), list);
    printf("Allowed :");
    for (i = 0; i < n; i++)
        printf(" %s", MultStr(list[i], b1));
    printf("%s\n", n ? "" : " none");
    return 0;
}

static int DoSetFid(HANDLE h, unsigned long fid, unsigned long sgtc, int verbose)
{
    FIDCHG_SETFID_IN  in;
    FIDCHG_SETFID_OUT out;
    DWORD got = 0;
    unsigned long curr;
    char b1[8];

    in.IfaceVersion = FIDCHG_IFACE_VERSION;
    in.Fid = fid;
    in.Sgtc = sgtc;
    memset(&out, 0, sizeof(out));

    if (!DeviceIoControl(h, (DWORD)IOCTL_FIDCHG_SETFID, &in, sizeof(in), &out, sizeof(out), &got, NULL)
        || got < sizeof(out)) {
        printf("ERROR: SETFID ioctl %lu\n", GetLastError());
        return 2;
    }
    if (out.Status != FIDCHG_ERR_OK) {
        printf("REFUSED: %s (code %lu)\n", ErrText(out.Status), out.Status);
        return 3;
    }

    curr = FIDVID_CURRFID(out.Msr0042Lo);
    if (verbose)
        printf("  -> current %s (FID %02lX), NB FID %02lX, E0=%08lX, E4=%08lX, lag %lu, WRMSR %lu TSC, SGTC %lX%s\n",
               MultStr(curr, b1), curr, out.NbFid, out.NbE0, out.NbE4, out.Lag, out.WrmsrTscLo, out.Sgtc,
               out.PdeSlot ? ", PSE-36" : "");
    if (verbose && out.PdeSlot)
        printf("     arm page via page directory entry %03lX (VA %08lX)\n", out.PdeSlot, out.PdeSlot << 22);
    if (curr != fid)
        printf("  WARN: current FID %02lX, requested %02lX\n", curr, fid);
    if (out.Lag != 0)
        printf("  WARN: I/O lag %lu (expected 0)\n", out.Lag);
    return (curr == fid && out.Lag == 0) ? 0 : 4;
}

static int CmdSet(HANDLE h, const char *arg, unsigned long sgtcOverride)
{
    unsigned int m = ParseMult(arg);
    unsigned long fid = m ? FidFromMult(m) : NO_FID;
    unsigned long sgtc;
    char b1[8];

    if (fid == NO_FID) {
        printf("ERROR: '%s' is not a K7 multiplier\n", arg);
        return 1;
    }
    sgtc = PickSgtc(h, sgtcOverride);
    if (!sgtc)
        return 1;
    printf("set %s (FID %02lX):\n", MultStr(fid, b1), fid);
    return DoSetFid(h, fid, sgtc, 1);
}

/*
 * N random transitions between 5x and the limit. The limit is the boot
 * multiplier (StartFID) unless --max gives another one: above the boot
 * multiplier the CPU runs faster than the board was set up for.
 */
static int CmdTest(HANDLE h, int n, unsigned int maxMult, unsigned long sgtcOverride)
{
    FIDCHG_STATUS s;
    unsigned long pool[32], sgtc;
    int count, i, bad = 0;
    char b1[8], b2[8];

    if (!GetStatus(h, &s))
        return 1;
    if (!maxMult)
        maxMult = FidMult(FIDVID_STARTFID(s.Msr0042Lo));
    count = AllowedFids(s.MaxFid, maxMult, pool);
    if (count == 0) {
        printf("ERROR: no allowed multiplier up to the limit\n");
        return 1;
    }

    sgtc = PickSgtc(h, sgtcOverride);
    if (!sgtc)
        return 1;

    srand((unsigned)GetTickCount());
    printf("test: %d random transitions, %s .. %s\n", n,
           MultStr(pool[0], b1), MultStr(pool[count - 1], b2));
    for (i = 0; i < n; i++) {
        unsigned long fid = pool[rand() % count];
        int r = DoSetFid(h, fid, sgtc, 0);
        if (r != 0) {
            printf("  [%d] %s (FID %02lX): FAIL (r=%d)\n", i + 1, MultStr(fid, b1), fid, r);
            bad++;
            break;  /* stop at the first failure: the bus may be degraded */
        }
        if (((i + 1) % 25) == 0)
            printf("  %d/%d ok\n", i + 1, n);
    }
    printf("test done: %d ok, %d failed\n", bad ? i : n, bad);
    return bad ? 5 : 0;
}

static void Usage(void)
{
    printf(
      "fidchg " FIDCHG_VERSION_STR " - AMD K7 multiplier change on NVIDIA nForce2\n"
      "usage:\n"
      "  fidchg status              CPU, northbridge, clock, allowed multipliers\n"
      "  fidchg set <mult>          change the multiplier (e.g. 5, 5.5, 13)\n"
      "  fidchg test <N> [--max M]  N random transitions from 5x up to M\n"
      "                             (default M: the boot multiplier), verify each\n"
      "options:\n"
      "  --sgtc HEX                 PLL settle time in bus clocks (C001_0041 EDX);\n"
      "                             default by bus clock: 2710/3415/411A/4E20\n"
      "                             for 100/133/166/200 MHz\n"
      "notes: run as Administrator; fidchg.sys next to the exe.\n");
}

int __cdecl main(int argc, char **argv)
{
    SC_HANDLE hScm = NULL, hSvc = NULL;
    HANDLE h;
    unsigned int maxMult = 0;
    unsigned long sgtcOverride = 0;
    int i, rc = 1, cmdArgc = 0;
    const char *cmdArgv[4];

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--max") == 0 && i + 1 < argc) {
            maxMult = ParseMult(argv[++i]);
            if (!maxMult) {
                printf("ERROR: bad --max value '%s'\n", argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--sgtc") == 0 && i + 1 < argc) {
            char *end;
            sgtcOverride = strtoul(argv[++i], &end, 16);
            if (*end || sgtcOverride < FIDCHG_SGTC_MIN || sgtcOverride > FIDCHG_SGTC_MAX) {
                printf("ERROR: --sgtc must be hex %lX..%lX\n", FIDCHG_SGTC_MIN, FIDCHG_SGTC_MAX);
                return 1;
            }
        } else if (cmdArgc < 4) {
            cmdArgv[cmdArgc++] = argv[i];
        }
    }
    if (cmdArgc == 0) {
        Usage();
        return 1;
    }

    if (!DriverInstallStart(&hScm, &hSvc))
        return 1;

    h = CreateFileA(FIDCHG_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        printf("ERROR: open %s failed %lu\n", FIDCHG_WIN32_NAME, GetLastError());
        DriverStopRemove(hScm, hSvc);
        return 1;
    }

    if (strcmp(cmdArgv[0], "status") == 0)
        rc = CmdStatus(h);
    else if (strcmp(cmdArgv[0], "set") == 0 && cmdArgc >= 2)
        rc = CmdSet(h, cmdArgv[1], sgtcOverride);
    else if (strcmp(cmdArgv[0], "test") == 0 && cmdArgc >= 2)
        rc = CmdTest(h, atoi(cmdArgv[1]), maxMult, sgtcOverride);
    else {
        Usage();
        rc = 1;
    }

    CloseHandle(h);
    DriverStopRemove(hScm, hSvc);
    return rc;
}
