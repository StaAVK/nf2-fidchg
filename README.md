# fidchg

Multiplier (FID) control for mobile AMD K7 processors on NVIDIA nForce2 boards, from Windows.

The standard PowerNow! FID transition does not work on nForce2: the northbridge either does not respond to the
FID_Change special cycle, or, once it is enabled, corrupts subsequent I/O to the south bridge. `fidchg` performs
the transition with a different bus sequence that avoids both. Details: [docs/how-it-works.md](docs/how-it-works.md).

## Requirements

- NVIDIA nForce2 northbridge, PCI ID `10DE:01E0`. The driver refuses any other.
- Mobile AMD K7 processor.
- Windows XP, 32-bit.

Tested on ASUS A7N8X-X rev 2.00 only.

## Usage

Download `fidchg.exe` and `fidchg.sys` from [Releases](../../releases) and put them in one folder:

```
fidchg status      CPU, northbridge, clock and allowed multipliers
fidchg set 7.5     switch to 7.5x
```

The driver is loaded for the duration of the command only. Details: [docs/usage.md](docs/usage.md).

## Warnings

`fidchg` does not change the core voltage. A multiplier above the boot one runs at the boot voltage and may be
unstable.

A failed transition hangs the system; recovery is a reset or a power cycle.

Error messages: [docs/troubleshooting.md](docs/troubleshooting.md).

## Building

WDK 7.1: [docs/build.md](docs/build.md).

## License

GPL-2.0-only. See [LICENSE](LICENSE).
