# PowerNow! on desktop processors

This page is about the CPU only. It describes how `fidchg` makes multiplier control available on desktop K7
processors, where it is locked. The transition itself is a separate matter and is the same for every CPU:
see [How it works](how-it-works.md).

Mobile processors do not need anything on this page. The driver finds multiplier control open and leaves the
CPU as it is.

## What is locked

Mobile K7 processors change the multiplier through two MSRs, `C001_0041` and `C001_0042`, and report this in
CPUID function `8000_0007`. The tested desktop processors have the same MSRs, but:

- reading or writing either of them raises #GP;
- a multiplier above MaxFID, is cut down to MaxFID;
- CPUID `8000_0007` returns EDX = 1 (temperature sensor only), so programs do not look for multiplier control.

## Step 1: open the MSRs

MSR `C001_1014`, named MobilDebug in AMD's debugging tools, lifts the first two restrictions. An access to it
raises #GP unless register EDI holds the key `9C5A203A`.

| Bit | Mask | Effect when set |
|---|---|---|
| 3 | `08` | MaxFID is no longer a limit. |
| 4 | `10` | `C001_0041` and `C001_0042` can be accessed. |

The driver sets both bits, reads them back and checks that `C001_0042` has become readable. If not, `set` is
refused. This step alone is enough for `fidchg` to change the multiplier.

## Step 2: change the CPUID answer

Other programs, such as CPU-Z, read the current multiplier from `C001_0042` only if CPUID says that the CPU has
multiplier control. The driver loads a small microcode update that changes one answer: CPUID `8000_0007` returns
EDX = 7 (temperature sensor, multiplier control, voltage control), as on a mobile CPU. Nothing else in CPUID
changes: signature and name stay the same.

- The update fits one core only. The driver has one for each core in the table below and selects it by the
  signature (CPUID 1 EAX).
- Step 1 always comes first. As soon as CPUID reports multiplier control, other programs start reading `C001_0042`.
  If it were still locked, that read would raise #GP and could crash Windows.
- Without the update `fidchg` still works, but other programs may not handle a multiplier change correctly. For
  example, CPU-Z keeps showing the boot multiplier and calculates a wrong bus clock.

Both changes stay after `fidchg` exits and are lost at a reset or power-off. Nothing is written permanently.

## Tested processors

| CPUID | Core | Tested on |
|---|---|---|
| `0662` | Palomino | Athlon XP |
| `0670` | Morgan | Duron |
| `0680` | Thoroughbred | Athlon XP |
| `0681` | Applebred | Duron |
| `06A0` | Barton | Athlon XP |

One CPU of each kind was tested, all on ASUS A7N8X-X rev 2.00. Another CPU with the same CPUID uses the same
update but was not tested.

Not supported: Thunderbird (CPUID `0642`) and Spitfire (`0631`). They do not have these MSRs, so there is nothing
to open. Other processors are not tested. `fidchg status` shows whether the CPU can be used.