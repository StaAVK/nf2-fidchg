@echo off
rem SPDX-License-Identifier: GPL-2.0-only
rem Builds fidchg.sys and fidchg.exe with WDK 7.1 (Windows XP x86, free build)
rem and copies them to bin\.
rem WDK location: set WDKROOT, default C:\WinDDK\7600.16385.1.
setlocal
if "%WDKROOT%"=="" set WDKROOT=C:\WinDDK\7600.16385.1
if not exist "%WDKROOT%\bin\setenv.bat" (
    echo WDK 7.1 not found in "%WDKROOT%". Set WDKROOT.
    exit /b 1
)
set SRCROOT=%~dp0
rem setenv.bat does not accept a quoted root; the WDK path must not contain spaces.
call %WDKROOT%\bin\setenv.bat %WDKROOT%\ fre WXP no_oacr
cd /d "%SRCROOT%"
build -cZ
if errorlevel 1 exit /b 1
if not exist "%SRCROOT%bin" mkdir "%SRCROOT%bin"
copy /y "%SRCROOT%driver\objfre_wxp_x86\i386\fidchg.sys" "%SRCROOT%bin\" >nul || exit /b 1
copy /y "%SRCROOT%app\objfre_wxp_x86\i386\fidchg.exe" "%SRCROOT%bin\" >nul || exit /b 1
echo Output: %SRCROOT%bin\fidchg.sys, %SRCROOT%bin\fidchg.exe
