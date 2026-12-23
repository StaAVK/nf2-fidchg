/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * kcompat.h - low-level CPU operations for the fidchg driver (x86, MSVC inline asm).
 *
 * WDK 7.1 has no <intrin.h>, and its x86 headers declare the port intrinsics
 * only for AMD64, so plain __asm blocks are used. Ports are accessed with
 * in/out directly, not through the HAL READ_PORT_x / WRITE_PORT_x routines:
 * every helper is a few instructions and safe at HIGH_LEVEL with interrupts
 * disabled.
 */
#ifndef KCOMPAT_H
#define KCOMPAT_H

typedef unsigned __int64 kc_u64;

static __forceinline void kc_outl(unsigned short p, unsigned long v)
{
    __asm { mov dx, p
            mov eax, v
            out dx, eax }
}

static __forceinline void kc_outb(unsigned short p, unsigned char v)
{
    __asm { mov dx, p
            mov al, v
            out dx, al }
}

static __forceinline unsigned long kc_inl(unsigned short p)
{
    unsigned long v;
    __asm { mov dx, p
            in eax, dx
            mov v, eax }
    return v;
}

static __forceinline unsigned char kc_inb(unsigned short p)
{
    unsigned char v;
    __asm { mov dx, p
            in al, dx
            mov v, al }
    return v;
}

static __forceinline kc_u64 kc_rdmsr(unsigned long m)
{
    unsigned long lo, hi;
    __asm { mov ecx, m
            rdmsr
            mov lo, eax
            mov hi, edx }
    return ((kc_u64)hi << 32) | lo;
}

static __forceinline void kc_wrmsr(unsigned long m, kc_u64 v)
{
    unsigned long lo = (unsigned long)v, hi = (unsigned long)(v >> 32);
    __asm { mov ecx, m
            mov eax, lo
            mov edx, hi
            wrmsr }
}

/* The debug MSRs C001_1xxx raise #GP unless EDI holds a fixed key. */
#define KC_DEBUG_MSR_KEY 0x9C5A203A

static __forceinline kc_u64 kc_rdmsr_debug(unsigned long m)
{
    unsigned long lo, hi;
    __asm { mov ecx, m
            mov edi, KC_DEBUG_MSR_KEY
            rdmsr
            mov lo, eax
            mov hi, edx }
    return ((kc_u64)hi << 32) | lo;
}

static __forceinline void kc_wrmsr_debug(unsigned long m, kc_u64 v)
{
    unsigned long lo = (unsigned long)v, hi = (unsigned long)(v >> 32);
    __asm { mov ecx, m
            mov eax, lo
            mov edx, hi
            mov edi, KC_DEBUG_MSR_KEY
            wrmsr }
}

static __forceinline kc_u64 kc_rdtsc(void)
{
    unsigned long lo, hi;
    __asm { rdtsc
            mov lo, eax
            mov hi, edx }
    return ((kc_u64)hi << 32) | lo;
}

static __forceinline void kc_cli(void) { __asm cli }
static __forceinline void kc_sti(void) { __asm sti }

/*
 * Write barrier. A locked operation is a full barrier on every x86. The
 * uncached arm write is ordered already, and the following WRMSR is
 * serializing, so this is only a precaution.
 */
static __forceinline void kc_wbarrier(void)
{
    __asm { lock or dword ptr [esp], 0 }
}

static __forceinline void kc_cpuid(unsigned long leaf, unsigned long out[4])
{
    unsigned long a, b, c, d;
    __asm { mov eax, leaf
            xor ecx, ecx
            cpuid
            mov a, eax
            mov b, ebx
            mov c, ecx
            mov d, edx }
    out[0] = a;
    out[1] = b;
    out[2] = c;
    out[3] = d;
}

/* Control registers and TLB, for the temporary arm-page mapping without PAE. */
static __forceinline unsigned long kc_read_cr3(void)
{
    unsigned long v;
    __asm { mov eax, cr3
            mov v, eax }
    return v;
}

static __forceinline unsigned long kc_read_cr4(void)
{
    unsigned long v;
    __asm { _emit 0x0F            /* mov eax, cr4 */
            _emit 0x20
            _emit 0xE0
            mov v, eax }
    return v;
}

static __forceinline void kc_write_cr4(unsigned long v)
{
    __asm { mov eax, v
            _emit 0x0F            /* mov cr4, eax */
            _emit 0x22
            _emit 0xE0 }
}

static __forceinline void kc_invlpg(const volatile void *va)
{
    __asm { mov eax, va
            invlpg [eax] }
}

#endif /* KCOMPAT_H */
