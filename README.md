# fidchg

Multiplier (FID) control for mobile and desktop AMD K7 processors on NVIDIA nForce2 boards, from Windows.

It solves two separate problems:

1. **nForce2, any processor.** The standard PowerNow! FID transition does not work on nForce2: the northbridge
   either does not respond to the FID_Change special cycle, or, once it is enabled, corrupts subsequent I/O to the
   south bridge. `fidchg` performs the transition with a different bus sequence that avoids both. Details:
   [docs/how-it-works.md](docs/how-it-works.md).
2. **Desktop processors only.** Their PowerNow! multiplier control is locked. `fidchg` opens it through the
   MobilDebug MSR and loads a small microcode update, so that CPUID reports it to other programs. Details and
   warnings: [docs/desktop-cpus.md](docs/desktop-cpus.md).

A mobile processor needs only the first part, a desktop one needs both.

## Requirements

- NVIDIA nForce2 Ultra 400 northbridge, PCI ID `10DE:01E0`. The driver refuses any other.
- AMD K7 processor:
  - mobile, with PowerNow! multiplier control;
  - desktop: Athlon XP or Duron on a [tested core](docs/desktop-cpus.md#tested-processors). Thunderbird and
    Spitfire are not supported.
- Windows XP, 32-bit.

Tested on ASUS A7N8X-X rev 2.00 only.

## Usage

Download `fidchg.exe` and `fidchg.sys` from [Releases](../../releases) and put them in one folder:

```
fidchg status      CPU, northbridge, clock and allowed multipliers
fidchg set 7.5     switch to 7.5x
```

Details: [docs/usage.md](docs/usage.md).

## Building

WDK 7.1: [docs/build.md](docs/build.md).

## License

GPL-2.0-only. See [LICENSE](LICENSE).
