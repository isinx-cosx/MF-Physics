@echo off
REM build-host.bat -- build the Rust/Tauri desktop host.
REM
REM Keep this file pure ASCII: cmd.exe reads .bat in the OEM codepage and
REM multi-byte UTF-8 comments get split into bogus commands on cp936 systems.
REM
REM Prerequisites (checked below, each one is only a warning):
REM   MF_Physics\build\bin\mf_physics.dll          -> tools\build-cl.bat
REM   MF_UI\MFPhysics.UI.React\dist\index.html     -> npm run build
REM build.rs copies both next to the exe. Missing them is not fatal: the host
REM still starts and just reports the engine as unavailable.
REM
REM Usage:  tools\build-host.bat            debug build
REM         tools\build-host.bat release    release build
setlocal

set "ROOT=%~dp0.."
set "HOST=%ROOT%\MF_Physics.Host.Rust"

if /I "%~1"=="release" (set "PROFILE=--release") else (set "PROFILE=")

echo [check] engine dll
if exist "%ROOT%\MF_Physics\build\bin\mf_physics.dll" (
    echo         ok
) else (
    echo         MISSING -- run tools\build-cl.bat first ^(host will start but cannot compute^)
)

echo [check] frontend dist
if exist "%ROOT%\MF_UI\MFPhysics.UI.React\dist\index.html" (
    echo         ok
) else (
    echo         MISSING -- run "npm run build" in MF_UI\MFPhysics.UI.React
)

cd /d "%HOST%" || (echo [ERROR] cannot cd to %HOST% & exit /b 1)

echo [cargo] building %PROFILE%
cargo build %PROFILE%
if errorlevel 1 (
    echo [ERROR] cargo build failed
    exit /b 1
)

if /I "%~1"=="release" (set "OUTDIR=%HOST%\target\release") else (set "OUTDIR=%HOST%\target\debug")
echo.
echo [ok] %OUTDIR%\mf-physics-host.exe
dir /b "%OUTDIR%\mf-physics-host.exe" "%OUTDIR%\mf_physics.dll" 2>nul
exit /b 0
