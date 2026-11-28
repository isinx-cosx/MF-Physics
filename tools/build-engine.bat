@echo off
REM build-engine.bat -- build mf_physics.dll with Ninja + MSVC (x64, Release)
REM
REM Why Ninja instead of the Visual Studio generator:
REM   MSBuild spawns a tree of node processes that talk over named pipes.
REM   Under restricted-sandbox environments those pipes are denied and every
REM   node blocks forever ("1>Checking Build System" then nothing).
REM   Ninja is a single process driving cl.exe directly -- no IPC at all.
REM
REM Usage:  tools\build-engine.bat            (configure + build)
REM         tools\build-engine.bat clean      (remove build dir, then rebuild)
setlocal enabledelayedexpansion

set "ROOT=%~dp0.."
set "SRC=%ROOT%\MF_Physics"
set "BUD=%ROOT%\MF_Physics\build"

if /I "%~1"=="clean" (
    echo [clean] removing "%BUD%"
    if exist "%BUD%" rmdir /s /q "%BUD%"
)

REM ---- locate Visual Studio -------------------------------------------------
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
)
if not defined VSPATH (
    if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" set "VSPATH=C:\Program Files\Microsoft Visual Studio\18\Community"
)
if not defined VSPATH (
    echo [ERROR] Visual Studio with C++ tools not found. Install "Desktop development with C++".
    exit /b 1
)

set "VCVARS=%VSPATH%\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo [ERROR] vcvars64.bat not found at "%VCVARS%"
    exit /b 1
)
echo [env] %VCVARS%
call "%VCVARS%" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] vcvars64.bat failed
    exit /b 1
)

REM ---- locate cmake ---------------------------------------------------------
set "CMAKE=cmake"
where cmake >nul 2>&1
if errorlevel 1 (
    if exist "C:\Program Files\CMake\bin\cmake.exe" set "CMAKE=C:\Program Files\CMake\bin\cmake.exe"
)
echo [env] cmake = %CMAKE%
"%CMAKE%" --version

REM ---- configure ------------------------------------------------------------
"%CMAKE%" -S "%SRC%" -B "%BUD%" -G Ninja -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 (
    echo [ERROR] configure failed
    exit /b 1
)

REM ---- build ----------------------------------------------------------------
"%CMAKE%" --build "%BUD%"
if errorlevel 1 (
    echo [ERROR] build failed
    exit /b 1
)

echo.
echo [ok] artifacts:
dir /b "%BUD%\bin\*.dll" "%BUD%\bin\*.exe" 2>nul
exit /b 0
