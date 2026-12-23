# Building

The driver and the utility are both built with **WDK 7.1** (Windows Driver Kit 7.1.0, build 7600.16385.1).
It is the last kit that targets Windows XP. Nothing else is needed: no Visual Studio, no other compiler.
WDK 7.1 includes the compiler (`cl.exe` 15.00, same as Visual Studio 2008 SP1), linker and headers.

## Steps

1. Install WDK 7.1 into a path without spaces. The default is `C:\WinDDK\7600.16385.1`.
2. If it is somewhere else, set `WDKROOT` to that path.
3. Run `build.cmd` from the repository root, in a command prompt.

`build.cmd` sets up the WDK environment for Windows XP x86 (free build), runs `build -cZ` and copies the
results to `bin\`:

```
bin\fidchg.sys
bin\fidchg.exe
```

The full build log is `buildfre_wxp_x86.log`.

## Layout

```
common\     interface shared by the driver and the utility, multiplier tables, release version
driver\     fidchg.sys
ucode\      microcode updates built into fidchg.sys, one file per CPU core
app\        fidchg.exe
dirs        build root for WDK
build.cmd   build script
```
