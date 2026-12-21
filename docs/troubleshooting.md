# Troubleshooting

## The driver does not load

| Message | Cause |
|---|---|
| `fidchg.sys not found next to the exe` | Put both files in the same folder. |
| `OpenSCManager 5` | The account has no administrator rights. |
| `StartService 2` | The `.sys` file was moved or deleted while running. |
| `StartService 127` | The driver needs a kernel function this Windows does not have. Please report it with the Windows version and service pack. |
| `StartService 577` or `1275` | Windows refused to load the driver. This happens on 64-bit Windows, which is not supported. |
| `driver interface version N, expected M` | `fidchg.exe` and `fidchg.sys` come from different builds. Use the pair from one build. |

## `set` is refused

Before the driver is asked, the utility itself rejects a value that is not a K7 multiplier at all:
`ERROR: '13.3' is not a K7 multiplier`. Everything below is printed as `REFUSED: <reason> (code N)`.

| Message | Cause |
|---|---|
| `not an AMD K7 with FID control` | Not a mobile K7, or the CPU does not report multiplier control. |
| `northbridge not supported` | Not the tested nForce2 northbridge. See [Requirements](../README.md#requirements). |
| `unknown multiplier or below 5x` | Below 5x. |
| `multiplier above the CPU maximum (MaxFID)` | The CPU's own maximum is lower. `fidchg status` shows it. |
| `MSR C001_0104 bits 1:0 are not 01, or changed` | Something else (BIOS, another tool) changed the bus address MSRs. Reboot. |
| `MSR C001_0103 not page aligned, or changed` | Same. |
| `arm page not reachable (no PSE-36 and no PAE)` | The driver cannot reach the address it needs: the CPU lacks PSE-36 and Windows was not started with `/PAE`. Add `/PAE` to `boot.ini`. |
| `no free page directory entry for the arm page` | Very unlikely. Try again; if it persists, boot with `/PAE`. |

## `set` prints `WARN`

The transition ran, but the result is wrong.

| Message | Meaning |
|---|---|
| `current FID X, requested Y` | The CPU did not switch to the requested multiplier. |
| `I/O lag N (expected 0)` | Writes to the south bridge are shifted and Windows will crash. Press the reset button. |
