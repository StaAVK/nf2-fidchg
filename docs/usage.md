# Usage

Copy `fidchg.exe` and `fidchg.sys` into one folder. Run the commands from a command prompt under an
account with administrator rights.

Each run installs `fidchg.sys` as a kernel service, uses it and removes it again. Nothing stays installed.
If a run was interrupted, the next run cleans up the leftover service.

## Commands

### `fidchg status`

Shows the current state. The multiplier does not change. On a desktop CPU the driver also opens multiplier control
and loads its microcode update, here and in every other command (see
[PowerNow! on desktop processors](desktop-cpus.md)). Example for a mobile CPU (the values depend on the machine):

```
fidchg 1.1.0
CPU     : AuthenticAMD  CPUID 1 EAX=000006A0  8000_0007 EDX=00000007 (FID control)
FidVid  : C001_0042=00000000001F0000  current 11x  start 11x  max 24x
Clock   : 1102.5 MHz, FSB 100.2 MHz, SGTC 2710
SysBus  : C001_0104=11  C001_0103=F8000000
NB 0:0.0: ID=01E010DE  E0=00470176 (FID 00)  E4=10003016
I/O lag : 0
Arm page: 1_F8000000 via PSE-36 4 MB page  (CR4=00000690)
Allowed : 5x 5.5x 6x 6.5x 7x ... 22x 23x 24x
```

| Line | Meaning |
|---|---|
| `CPU` | Processor ID. `(FID control)`: open, as on a mobile CPU. `(FID control locked, opened through MSR C001_1014)`: a desktop CPU, now usable. `(NO FID control)`: not supported, the output ends here. |
| `Ucode` | Desktop CPU only: the microcode update, see below. |
| `FidVid` | Current, boot and maximum multiplier. `(limit off, up to 24x)`: the maximum does not apply. |
| `Clock` | Measured core clock, the bus clock derived from it, and the SGTC `set` would use. |
| `SysBus` | Bus MSRs the transition depends on. |
| `NB 0:0.0` | Northbridge ID and its multiplier registers. `FID` is the multiplier code the northbridge latched. |
| `I/O lag` | Must be `0`. Anything else means writes to the south bridge are shifted: press the reset button. |
| `Arm page` | How the driver reaches the address it needs. `mapped` or `via PSE-36` both work. `NOT reachable` means `set` will refuse. |
| `Allowed` | Multipliers `set` accepts on this CPU. |

`Ucode` can be:

| Text | Meaning |
|---|---|
| `loaded, CPUID reports FID control until a reset` | Other programs can read the current multiplier. |
| `none for this core, other programs see it locked` | The driver has no update for this CPU. `set` works. |
| `not loaded, another update is active` | The BIOS or another program loaded an update. `set` works. |
| `not accepted by the CPU` | The update did not load. `set` works. |
| `not loaded, northbridge not supported` | Not the tested nForce2 northbridge. `set` is refused. |

### `fidchg set <multiplier>`

Changes the multiplier. Accepts `7`, `7.5`, `7.5x` and similar. The core voltage does not change: a multiplier
above the boot one may be unstable.

```
SGTC 2710 for FSB 100.2 MHz
set 7.5x (FID 09):
  -> current 7.5x (FID 09), NB FID 09, E0=24470176, E4=10003016, lag 0, WRMSR 103512 TSC, SGTC 2710, PSE-36
     arm page via page directory entry 3FF (VA FFC00000)
```

The second line appears only when the driver uses the temporary PSE-36 page (see
[How it works](how-it-works.md#step-3-fid_change-from-the-driver)).

After the change the utility reads back the current multiplier and checks the I/O lag. It warns if either
is wrong.

### `fidchg test <N> [--max M]`

Makes N transitions to random allowed multipliers and checks each one. It stops at the first failure.

By default it stays between 5x and the boot multiplier. `--max M` raises the upper limit.

## Options

| Option | Meaning |
|---|---|
| `--max M` | `test` only: highest multiplier to use. |
| `--sgtc HEX` | PLL settle time in bus clocks, hex, `1000` to `FFFFF`. By default it is picked from the bus clock: `2710` for 100 MHz, `3415` for 133, `411A` for 166, `4E20` for 200 (about 100 us). |

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Done. |
| 1 | Bad arguments, the driver could not be loaded, its status could not be read, or it is from a different build. |
| 2 | The driver call failed. |
| 3 | The driver refused the transition. The message says why. |
| 4 | The transition ran, but the multiplier or the I/O lag is wrong. |
| 5 | `test` failed. |
