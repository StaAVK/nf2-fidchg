/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * fidchg.sys - AMD K7 multiplier (FID) change on NVIDIA nForce2, Windows XP x86.
 *
 * IOCTL_FIDCHG_STATUS returns a fixed set of registers; IOCTL_FIDCHG_SETFID
 * validates the requested FID and performs one transition.
 *
 * Why the transition looks the way it does
 * ----------------------------------------
 * A K7 changes its multiplier on WRMSR C001_0041: it sends a FID_Change
 * special cycle, disconnects from the bus and waits SGTC bus clocks while its
 * PLL relocks. On nForce2 the CPU's own FID_Change cycle (8 bytes, the FID in
 * the second dword) leaves the NB -> south bridge write queue off by three:
 * after it, every write to the south bridge carries the data of the write
 * three before it. So the sequence is:
 *
 *   1. Four dword writes of the FID (03h for codes 10h and up, see NbFid) to
 *      port 84h. The NB latches the FID from the fourth write to the south
 *      bridge before it is armed.
 *   2. Arm the NB with a dword special cycle 0007_0002 (FID_Change) written to
 *      the address where the CPU sends Halt and Connect: SpecCycBase
 *      (C001_0103) with PA[32] = UpperAddr[0] (C001_0104), 1_F800_0000 after
 *      reset. A dword special cycle keeps the queue balanced.
 *   3. Clear UpperAddr[0] (11 -> 10): PA[32] of the CPU's own special cycles
 *      and I/O becomes 0, so its 8-byte FID_Change does not reach the NB. All
 *      CPU I/O is lost until step 5, hence interrupts are off.
 *   4. WRMSR C001_0041 with FIDC = 1 and the new FID: the CPU changes its clock,
 *      the armed NB completes the protocol.
 *   5. Restore UpperAddr.
 *
 * NB 0:0.0 +E4 bit 28 enables the NB's FID_Change handling; the driver sets
 * it before every transition.
 *
 * SpecCycBase and UpperAddr are read once, when the driver loads. With
 * PA[32] = 1 the arm page lies above 4 GB. Two ways to reach it:
 *   - PAE kernel (/PAE), or the page below 4 GB: MmMapIoSpace at load.
 *   - Non-PAE kernel: PSE-36. A 4 MB page directory entry carries PA[35:32]
 *     in bits 16:13. Inside the transition, with interrupts off, the driver
 *     puts an uncached 4 MB page for the arm address into a free kernel-half
 *     entry of the current page directory (mapped onto itself at C0300000),
 *     writes the arm dword through it and puts the entry back.
 *
 * Processors with FID control locked
 * ----------------------------------
 * They do not report FID control in CPUID, answer any access to C001_0041 and
 * C001_0042 with #GP and cut a requested FID down to MaxFID. Two bits of the
 * debug MSR C001_1014 override this: bit 4 opens the two MSRs, bit 3 turns the
 * MaxFID limit off (the MaxFID field itself does not change).
 *
 * For other programs the core is made to look like one with FID control. The
 * driver has a microcode update for it, one per core (ucode.h), which changes
 * the answer of CPUID 8000_0007. The two bits are set first and stay set: a
 * program that believes CPUID reads C001_0042, and that must not raise #GP.
 * Both remain after the driver is unloaded, until the CPU is reset. The driver
 * loads the update when it starts and, after a reset it did not see (standby),
 * on the next request.
 *
 * Without an update for the core, if another one is loaded already, or on
 * another northbridge, the bits are set only around the driver's own accesses and then put back: the
 * multiplier can be changed, but other programs see the core locked as before.
 *
 * If C001_0042 is open without the driver's help, C001_1014 is only read: bit 3
 * may have been set by someone else, and then MaxFID is not the limit.
 */

#include <ntddk.h>
#include "kcompat.h"
#include "fidchg_ioctl.h"
#include "fid_tables.h"
#include "ucode.h"

#define MSR_PATCH_LEVEL  0x0000008BUL    /* PatchId of the loaded microcode update, 0 = none */
#define MSR_PATCH_LOADER 0xC0010020UL    /* write the linear address of an update: load it */
#define MSR_FIDVID_CTL   0xC0010041UL
#define MSR_FIDVID_STAT  0xC0010042UL
#define MSR_SPECCYCBASE  0xC0010103UL
#define MSR_UPPERADDR    0xC0010104UL
#define MSR_MOBILDEBUG   0xC0011014UL    /* debug MSR, needs the key in EDI */

#define MOBILDEBUG_NOMAX 0x08UL          /* no MaxFID limit */
#define MOBILDEBUG_FIDEN 0x10UL          /* C001_0041 and C001_0042 open */
#define MOBILDEBUG_OPEN  (MOBILDEBUG_NOMAX | MOBILDEBUG_FIDEN)

#define ARM_CODE         0x00070002UL    /* special cycle code: FID_Change */

#define FID_PORT         0x0084          /* no function; a dword write also hits 85h..87h */
#define FID_WRITES       4               /* the NB takes the 4th write before the arm */
#define LAG_PORT         0x0087          /* DMA channel 0 page register: stores and reads back */

#define UPPERADDR_MASK   0x3UL           /* writable bits of C001_0104 */
#define UPPERADDR_PA32   0x1UL           /* C001_0104[0] = PA[32] of special cycles and I/O */

#define NB_E4_FIDCHG_EN  0x10000000UL    /* 0:0.0 +E4 bit 28 */

#define CR4_PSE          0x10UL
#define CR4_PAE          0x20UL
#define CPUID1_PSE36     0x00020000UL    /* CPUID 1 EDX bit 17 */
#define PD_SELFMAP_VA    0xC0300000UL    /* non-PAE x86 Windows: the page directory, mapped onto itself */
#define PD_SELFMAP_INDEX 0x300           /* its own entry (VA C0000000) */
#define PD_KERNEL_FIRST  0x200           /* entries for VA 80000000 and up */
#define PD_ENTRIES       0x400
#define PDE_LARGE_UC     0x9BUL          /* present, writable, PWT, PCD, 4 MB page */

#define UCODE_TAG        'cdiF'

C_ASSERT(sizeof(FIDCHG_UCODE) == 960);
C_ASSERT(FIELD_OFFSET(FIDCHG_STATUS, FidAccess) == FIDCHG_STATUS_V1_SIZE);

static PDEVICE_OBJECT g_DevObj;
static KMUTEX         g_Lock;         /* one request at a time */
static unsigned long  g_FidAccess;    /* FIDCHG_FID_*, set by PrepareCpu */
static unsigned long  g_Ucode;        /* FIDCHG_UCODE_*, set by PrepareCpu */
static int            g_NoMax;        /* the MaxFID limit does not apply: bit 3 of C001_1014 */
static unsigned long  g_ArmMode;      /* FIDCHG_ARM_* */
static PVOID          g_ArmVa;        /* FIDCHG_ARM_MAPPED: uncached mapping of the arm page */
static kc_u64         g_ArmPhys;      /* its physical address */
static unsigned long  g_UpperAddr;    /* C001_0104 when the driver loaded */
static unsigned long  g_SpecCycBase;  /* C001_0103 when the driver loaded */
static UNICODE_STRING g_DosName;

/* NB 0:0.0 configuration through CF8/CFC. */
static unsigned long NbRead(unsigned char off)
{
    kc_outl(0x0CF8, 0x80000000UL | ((unsigned long)(off & 0xFC)));
    return kc_inl(0x0CFC);
}

static void NbWrite(unsigned char off, unsigned long val)
{
    kc_outl(0x0CF8, 0x80000000UL | ((unsigned long)(off & 0xFC)));
    kc_outl(0x0CFC, val);
}

static unsigned long MeasureLag(void);

/* CPUID fields only: safe on any CPU. */
static void FillCpuid(FIDCHG_STATUS *s)
{
    unsigned long c[4];

    kc_cpuid(0, c);
    s->CpuidMaxStd    = c[0];
    s->CpuidVendorEbx = c[1];
    s->CpuidVendorEdx = c[3];
    s->CpuidVendorEcx = c[2];
    kc_cpuid(1, c);
    s->Cpuid1Eax = c[0];
    kc_cpuid(0x80000000UL, c);
    if (c[0] >= 0x80000007UL && c[0] < 0x80010000UL) {
        kc_cpuid(0x80000007UL, c);
        s->Cpuid8007Edx = c[3];
    }
}

/* PatchId of the microcode update in the CPU, 0 = none. */
static unsigned long UcodeLevel(void)
{
    volatile unsigned long id = 0;

    __try {
        id = (unsigned long)kc_rdmsr(MSR_PATCH_LEVEL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        id = 0;
    }
    return id;
}

/*
 * Loads the update for this core. Only when the FID MSRs are open to every
 * program: from then on CPUID says that they can be read.
 */
static unsigned long UcodeLoad(const FIDCHG_UCODE *u)
{
    FIDCHG_UCODE *copy;
    unsigned long c[4];
    unsigned long level = UcodeLevel();

    if (level == u->PatchId)
        return FIDCHG_UCODE_LOADED;
    if (level != 0)
        return FIDCHG_UCODE_BUSY;

    /* A page of its own, so the update does not cross a page boundary. */
    copy = (FIDCHG_UCODE *)ExAllocatePoolWithTag(NonPagedPool, PAGE_SIZE, UCODE_TAG);
    if (!copy)
        return FIDCHG_UCODE_FAILED;
    *copy = *u;
    __try {
        kc_wrmsr(MSR_PATCH_LOADER, (unsigned long)(ULONG_PTR)copy);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        NOTHING;    /* refused; the level below shows it */
    }
    ExFreePoolWithTag(copy, UCODE_TAG);     /* the CPU has its own copy */

    if (UcodeLevel() != u->PatchId)
        return FIDCHG_UCODE_FAILED;
    kc_cpuid(0x80000007UL, c);
    return (c[3] & 0x2) ? FIDCHG_UCODE_LOADED : FIDCHG_UCODE_FAILED;
}

/*
 * Finds out how to get to the FID MSRs of this CPU and, on a locked core, loads
 * the microcode update for it. Sets g_FidAccess, g_NoMax and g_Ucode.
 *
 * CPUID alone is not trusted: C001_0042 must really be readable. If it is not,
 * C001_1014 is tried: both bits must hold and C001_0042 must become readable.
 * A #GP is expected only here and in UcodeLoad, at PASSIVE_LEVEL; later accesses
 * rely on the result. Runs when the driver loads and before every request: after
 * standby the CPU has lost both the bits and the update.
 */
static void PrepareCpu(const FIDCHG_STATUS *cpu)
{
    const FIDCHG_UCODE *u;
    volatile unsigned long saved = 0;
    volatile int written = 0, open = 0;

    g_FidAccess = FIDCHG_FID_NONE;
    g_Ucode     = FIDCHG_UCODE_NONE;
    g_NoMax     = 0;
    if (!FidchgIsK7(cpu))
        return;

    u = FidchgUcodeFor(cpu->Cpuid1Eax);
    if ((cpu->Cpuid8007Edx & 0x2) && !(u && UcodeLevel() == u->PatchId)) {
        __try {
            (void)kc_rdmsr(MSR_FIDVID_STAT);
            open = 1;
            g_NoMax = ((unsigned long)kc_rdmsr_debug(MSR_MOBILDEBUG) & MOBILDEBUG_NOMAX) != 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_NoMax = 0;    /* C001_0042 or C001_1014 is not there; open tells which */
        }
        if (open) {
            g_FidAccess = FIDCHG_FID_NATIVE;
            return;
        }
    }

    __try {
        saved = (unsigned long)kc_rdmsr_debug(MSR_MOBILDEBUG);
        kc_wrmsr_debug(MSR_MOBILDEBUG, saved | MOBILDEBUG_OPEN);
        written = 1;
        if (((unsigned long)kc_rdmsr_debug(MSR_MOBILDEBUG) & MOBILDEBUG_OPEN) == MOBILDEBUG_OPEN) {
            (void)kc_rdmsr(MSR_FIDVID_STAT);
            open = 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        open = 0;
    }
    if (open) {
        g_FidAccess = FIDCHG_FID_DEBUG;
        g_NoMax     = 1;
        if (FidchgNbKnown(NbRead(0x00)))    /* on another board SETFID refuses: leave CPUID alone */
            g_Ucode = u ? UcodeLoad(u) : FIDCHG_UCODE_NO_CORE;
    }
    if (written && g_Ucode != FIDCHG_UCODE_LOADED)
        kc_wrmsr_debug(MSR_MOBILDEBUG, saved);
}

/* Puts C001_1014 back to what it was; nothing to do on a CPU with FID control. */
static void FidClose(unsigned long saved)
{
    if (g_FidAccess == FIDCHG_FID_DEBUG)
        kc_wrmsr_debug(MSR_MOBILDEBUG, saved);
}

/*
 * Makes C001_0041 and C001_0042 accessible until FidClose. Returns 0 if they
 * stay locked: an access would raise #GP. Interrupts must be off in between.
 */
static int FidOpen(unsigned long *saved)
{
    *saved = 0;
    if (g_FidAccess != FIDCHG_FID_DEBUG)
        return g_FidAccess == FIDCHG_FID_NATIVE;
    *saved = (unsigned long)kc_rdmsr_debug(MSR_MOBILDEBUG);
    kc_wrmsr_debug(MSR_MOBILDEBUG, *saved | MOBILDEBUG_OPEN);
    if (((unsigned long)kc_rdmsr_debug(MSR_MOBILDEBUG) & MOBILDEBUG_OPEN) == MOBILDEBUG_OPEN)
        return 1;
    FidClose(*saved);
    return 0;
}

static int ReadFidVidStatus(kc_u64 *m)
{
    unsigned long saved;
    KIRQL irql;
    int ok;

    KeRaiseIrql(HIGH_LEVEL, &irql);
    kc_cli();
    ok = FidOpen(&saved);
    if (ok) {
        *m = kc_rdmsr(MSR_FIDVID_STAT);
        FidClose(saved);
    }
    kc_sti();
    KeLowerIrql(irql);
    return ok;
}

static void FillStatus(FIDCHG_STATUS *s)
{
    kc_u64 m;

    RtlZeroMemory(s, sizeof(*s));
    s->IfaceVersion = FIDCHG_IFACE_VERSION;
    s->ArmMode      = g_ArmMode;
    s->Cr4          = kc_read_cr4();
    s->ArmPhysLo    = (unsigned long)g_ArmPhys;
    s->ArmPhysHi    = (unsigned long)(g_ArmPhys >> 32);

    FillCpuid(s);
    PrepareCpu(s);
    FillCpuid(s);               /* the update changes 8000_0007 */
    s->FidAccess = g_FidAccess;
    s->Ucode     = g_Ucode;
    if (!FidchgCpuOk(s))
        return;     /* the MSRs below may not exist: reading them would raise #GP */
    if (!ReadFidVidStatus(&m)) {
        s->FidAccess = FIDCHG_FID_NONE;
        return;
    }
    s->Msr0042Lo   = (unsigned long)m;
    s->Msr0042Hi   = (unsigned long)(m >> 32);
    s->MaxFid      = g_NoMax ? FID_TOP : FIDVID_MAXFID(s->Msr0042Lo);
    s->UpperAddr   = (unsigned long)kc_rdmsr(MSR_UPPERADDR);
    s->SpecCycBase = (unsigned long)kc_rdmsr(MSR_SPECCYCBASE);

    s->NbVenDev = NbRead(0x00);
    s->NbE0     = NbRead(0xE0);
    s->NbE4     = NbRead(0xE4);

    {   /* port 87h is restored: the lag check writes it */
        unsigned char saved87 = kc_inb(LAG_PORT);
        s->Lag = MeasureLag();
        kc_outb(LAG_PORT, saved87);
    }
}

/* Returns FIDCHG_ERR_OK if the transition may go ahead. */
static unsigned long ValidateTransition(const FIDCHG_STATUS *s, unsigned long fid, unsigned long sgtc)
{
    if (!FidchgIsK7(s))                              return FIDCHG_ERR_NOT_K7;
    if (!FidchgCpuOk(s))                             return FIDCHG_ERR_LOCKED;
    if (!FidchgNbKnown(s->NbVenDev))                 return FIDCHG_ERR_NB;
    if ((s->UpperAddr & UPPERADDR_MASK) != UPPERADDR_PA32 || s->UpperAddr != g_UpperAddr)
                                                     return FIDCHG_ERR_UPPERADDR;
    if ((s->SpecCycBase & (PAGE_SIZE - 1)) != 0 || s->SpecCycBase != g_SpecCycBase)
                                                     return FIDCHG_ERR_SPECCYC;
    if (g_ArmMode == FIDCHG_ARM_NONE)                return FIDCHG_ERR_ARM_UNMAPPED;
    if (fid >= 32 || FidMult(fid) < FID_MIN_MULT)    return FIDCHG_ERR_FID_RANGE;
    if (!FidAllowed(fid, s->MaxFid))                 return FIDCHG_ERR_FID_MAX;
    if (sgtc < FIDCHG_SGTC_MIN || sgtc > FIDCHG_SGTC_MAX)
                                                     return FIDCHG_ERR_SGTC;
    return FIDCHG_ERR_OK;
}

/*
 * I/O lag check: write 16 distinct values to port 87h, reading each back.
 * Returns the shift between written and read values (0 = correct), or
 * 0xFFFFFFFF if no shift up to 6 fits.
 */
static unsigned long MeasureLag(void)
{
    unsigned char w[16], r[16];
    int i, s;

    for (i = 0; i < 16; i++) {
        w[i] = (unsigned char)(0x10 + i);
        kc_outb(LAG_PORT, w[i]);
        r[i] = kc_inb(LAG_PORT);
    }
    for (s = 0; s <= 6; s++) {
        int ok = 1;
        for (i = s; i < 16; i++) {
            if (r[i] != w[i - s]) { ok = 0; break; }
        }
        if (ok)
            return (unsigned long)s;
    }
    return 0xFFFFFFFFUL;
}

/*
 * PSE-36 usable for the arm page? Non-PAE paging, CPU with PSE-36, and the
 * page directory really mapped onto itself at PD_SELFMAP_VA (its own entry
 * points to CR3). Read-only; called at load.
 */
static int Pse36Usable(void)
{
    unsigned long c[4];
    volatile unsigned long *pd = (volatile unsigned long *)PD_SELFMAP_VA;

    if (kc_read_cr4() & CR4_PAE)
        return 0;
    kc_cpuid(1, c);
    if ((c[3] & CPUID1_PSE36) == 0)
        return 0;
    if ((g_ArmPhys >> 36) != 0)
        return 0;
    return (pd[PD_SELFMAP_INDEX] & 0xFFFFF001UL) == ((kc_read_cr3() & 0xFFFFF000UL) | 1);
}

/* Free (not present) kernel-half page directory entry, or 0 if none. Call with interrupts off. */
static unsigned long Pse36FreeSlot(void)
{
    volatile unsigned long *pd = (volatile unsigned long *)PD_SELFMAP_VA;
    unsigned long i;
    for (i = PD_ENTRIES - 1; i >= PD_KERNEL_FIRST; i--)
        if (i != PD_SELFMAP_INDEX && (pd[i] & 1) == 0)
            return i;
    return 0;
}

static unsigned long DoTransition(unsigned long fid, unsigned long sgtc, FIDCHG_SETFID_OUT *out)
{
    volatile unsigned long *pd = (volatile unsigned long *)PD_SELFMAP_VA;
    volatile unsigned long *arm = (volatile unsigned long *)g_ArmVa;
    unsigned long nbFid = NbFid(fid);
    unsigned long e4, saved, slot = 0, oldPde = 0, cr4 = 0;
    kc_u64 ctl, t0, t1, m;
    KIRQL irql;
    unsigned char saved87;
    int k;

    e4 = NbRead(0xE4);
    if ((e4 & NB_E4_FIDCHG_EN) == 0)
        NbWrite(0xE4, e4 | NB_E4_FIDCHG_EN);

    saved87 = kc_inb(LAG_PORT);   /* the dword writes to 84h also hit 85h..87h */
    ctl = ((kc_u64)sgtc << 32) | (0x00010000UL | (fid & 0x1F));  /* FIDC = 1, VIDC = 0 */

    KeRaiseIrql(HIGH_LEVEL, &irql);
    kc_cli();

    if (!FidOpen(&saved)) {
        kc_sti();
        KeLowerIrql(irql);
        return FIDCHG_ERR_LOCKED;
    }

    if (g_ArmMode == FIDCHG_ARM_PSE36) {
        slot = Pse36FreeSlot();
        if (slot == 0) {
            FidClose(saved);
            kc_sti();
            KeLowerIrql(irql);
            return FIDCHG_ERR_ARM_NOSLOT;
        }
        cr4 = kc_read_cr4();
        if ((cr4 & CR4_PSE) == 0)
            kc_write_cr4(cr4 | CR4_PSE);
        arm = (volatile unsigned long *)((slot << 22) | ((unsigned long)g_ArmPhys & 0x3FFFFFUL));
        oldPde = pd[slot];
        pd[slot] = ((unsigned long)g_ArmPhys & 0xFFC00000UL)
                 | ((unsigned long)(g_ArmPhys >> 32) << 13) | PDE_LARGE_UC;
        kc_invlpg(arm);
    }

    for (k = 0; k < FID_WRITES; k++)
        kc_outl(FID_PORT, nbFid);

    *arm = ARM_CODE;
    kc_wbarrier();

    kc_wrmsr(MSR_UPPERADDR, g_UpperAddr & ~UPPERADDR_PA32);
    t0 = kc_rdtsc();
    kc_wrmsr(MSR_FIDVID_CTL, ctl);
    t1 = kc_rdtsc();
    kc_wrmsr(MSR_UPPERADDR, g_UpperAddr);

    if (g_ArmMode == FIDCHG_ARM_PSE36) {
        pd[slot] = oldPde;
        kc_invlpg(arm);
        if ((cr4 & CR4_PSE) == 0)
            kc_write_cr4(cr4);
    }

    m = kc_rdmsr(MSR_FIDVID_STAT);
    FidClose(saved);

    kc_sti();
    KeLowerIrql(irql);

    kc_outb(LAG_PORT, saved87);

    RtlZeroMemory(out, sizeof(*out));
    out->Status    = FIDCHG_ERR_OK;
    out->PdeSlot   = slot;
    out->NbFid     = nbFid;
    out->Sgtc      = sgtc;
    out->Msr0042Lo = (unsigned long)m;
    out->Msr0042Hi = (unsigned long)(m >> 32);
    out->NbE0      = NbRead(0xE0);
    out->NbE4      = NbRead(0xE4);
    out->Lag       = MeasureLag();
    out->WrmsrTscLo = (unsigned long)(t1 - t0);
    out->WrmsrTscHi = (unsigned long)((t1 - t0) >> 32);

    kc_outb(LAG_PORT, saved87);
    return FIDCHG_ERR_OK;
}

static NTSTATUS NTAPI DispCreateClose(PDEVICE_OBJECT dev, PIRP irp)
{
    UNREFERENCED_PARAMETER(dev);
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI DispDeviceControl(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR info = 0;
    ULONG inLen  = sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID buf = irp->AssociatedIrp.SystemBuffer;

    UNREFERENCED_PARAMETER(dev);

    /* Several programs may have the device open. */
    KeWaitForSingleObject(&g_Lock, Executive, KernelMode, FALSE, NULL);

    switch (sp->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_FIDCHG_STATUS:
        if (outLen >= FIDCHG_STATUS_V1_SIZE) {
            FIDCHG_STATUS st;

            FillStatus(&st);
            info = outLen < sizeof(st) ? FIDCHG_STATUS_V1_SIZE : sizeof(st);
            RtlCopyMemory(buf, &st, info);
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_BUFFER_TOO_SMALL;
        }
        break;

    case IOCTL_FIDCHG_SETFID:
        if (inLen >= sizeof(FIDCHG_SETFID_IN) && outLen >= sizeof(FIDCHG_SETFID_OUT)) {
            FIDCHG_SETFID_IN in = *(FIDCHG_SETFID_IN *)buf;  /* copy: the buffer is reused for output */
            FIDCHG_SETFID_OUT out;
            FIDCHG_STATUS st;

            RtlZeroMemory(&out, sizeof(out));
            if (in.IfaceVersion != FIDCHG_IFACE_VERSION) {
                out.Status = FIDCHG_ERR_IFACE;
            } else {
                FillStatus(&st);
                out.Status = ValidateTransition(&st, in.Fid, in.Sgtc);
                if (out.Status == FIDCHG_ERR_OK)
                    out.Status = DoTransition(in.Fid, in.Sgtc, &out);
            }
            *(FIDCHG_SETFID_OUT *)buf = out;
            info = sizeof(FIDCHG_SETFID_OUT);
            status = STATUS_SUCCESS;  /* the result is in out.Status */
        } else {
            status = STATUS_BUFFER_TOO_SMALL;
        }
        break;

    default:
        break;
    }

    KeReleaseMutex(&g_Lock, FALSE);

    irp->IoStatus.Status = status;
    irp->IoStatus.Information = info;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

/* The microcode update and the bits of C001_1014 stay: programs may rely on what CPUID told them. */
static VOID NTAPI DriverUnload(PDRIVER_OBJECT drv)
{
    UNREFERENCED_PARAMETER(drv);
    IoDeleteSymbolicLink(&g_DosName);
    if (g_ArmVa) {
        MmUnmapIoSpace(g_ArmVa, PAGE_SIZE);
        g_ArmVa = NULL;
    }
    if (g_DevObj)
        IoDeleteDevice(g_DevObj);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING reg)
{
    NTSTATUS st;
    UNICODE_STRING devName;
    PHYSICAL_ADDRESS pa;
    FIDCHG_STATUS cpu;

    UNREFERENCED_PARAMETER(reg);

    KeInitializeMutex(&g_Lock, 0);
    RtlInitUnicodeString(&devName, FIDCHG_NT_DEVICE_NAME);
    RtlInitUnicodeString(&g_DosName, FIDCHG_DOS_DEVICE_NAME);

    st = IoCreateDevice(drv, 0, &devName, FIDCHG_DEVICE_TYPE,
                        FILE_DEVICE_SECURE_OPEN, FALSE, &g_DevObj);
    if (!NT_SUCCESS(st))
        return st;

    st = IoCreateSymbolicLink(&g_DosName, &devName);
    if (!NT_SUCCESS(st)) {
        IoDeleteDevice(g_DevObj);
        g_DevObj = NULL;
        return st;
    }

    g_DevObj->Flags |= DO_BUFFERED_IO;

    /* Arm page from the CPU's own special-cycle address. Not mapped if the
     * CPU is not supported (its MSRs are not read then) or the MSRs do not
     * look as expected; SETFID then refuses with the reason.
     * MmMapIoSpace returns NULL above 4 GB without /PAE. */
    RtlZeroMemory(&cpu, sizeof(cpu));
    FillCpuid(&cpu);
    PrepareCpu(&cpu);
    cpu.FidAccess = g_FidAccess;
    if (FidchgCpuOk(&cpu)) {
        g_UpperAddr   = (unsigned long)kc_rdmsr(MSR_UPPERADDR);
        g_SpecCycBase = (unsigned long)kc_rdmsr(MSR_SPECCYCBASE);
    }
    g_ArmPhys     = ((kc_u64)(g_UpperAddr & UPPERADDR_PA32) << 32) | g_SpecCycBase;
    if ((g_UpperAddr & UPPERADDR_MASK) == UPPERADDR_PA32 && (g_SpecCycBase & (PAGE_SIZE - 1)) == 0) {
        if ((g_ArmPhys >> 32) == 0 || (kc_read_cr4() & CR4_PAE)) {
            pa.QuadPart = (LONGLONG)g_ArmPhys;
            g_ArmVa = MmMapIoSpace(pa, PAGE_SIZE, MmNonCached);
            if (g_ArmVa)
                g_ArmMode = FIDCHG_ARM_MAPPED;
        } else if (Pse36Usable()) {
            g_ArmMode = FIDCHG_ARM_PSE36;
        }
    }

    drv->MajorFunction[IRP_MJ_CREATE]         = DispCreateClose;
    drv->MajorFunction[IRP_MJ_CLOSE]          = DispCreateClose;
    drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispDeviceControl;
    drv->DriverUnload = DriverUnload;

    g_DevObj->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
