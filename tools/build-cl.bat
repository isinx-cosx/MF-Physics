@echo off
REM build-cl.bat -- build mf_physics.dll by calling cl.exe directly (no CMake).
REM
REM Why this path exists:
REM   CMake's Visual Studio generator (MSBuild) and Ninja both use CreatePipe to
REM   capture child-process output. On Windows, CreatePipe is implemented on top
REM   of named pipes. Under a restricted sandbox named pipes are denied, so both
REM   build tools SILENTLY HANG: the process stays alive at 0% CPU, stuck after
REM   "Checking Build System" or "Detecting CXX compiler ABI info".
REM   Calling cl.exe directly only inherits the parent's already-open file
REM   handles and creates no pipes, so it works everywhere.
REM
REM The source list is shared with CMakeLists.txt via MF_Physics\sources.txt.
REM
REM NOTE: keep this file pure ASCII. cmd.exe reads .bat in the OEM codepage;
REM multi-byte UTF-8 comments get split into bogus commands on cp936 systems.
REM
REM Usage:  tools\build-cl.bat          incremental build
REM         tools\build-cl.bat clean    wipe build\ then full rebuild
setlocal enabledelayedexpansion

set "ROOT=%~dp0.."
set "SRC=%ROOT%\MF_Physics"
set "BUD=%SRC%\build"
set "OBJ=%BUD%\obj"
set "BIN=%BUD%\bin"
set "LIBD=%BUD%\lib"

if /I "%~1"=="clean" (
    echo [clean] rmdir "%BUD%"
    if exist "%BUD%" rmdir /s /q "%BUD%"
)
if not exist "%OBJ%"  mkdir "%OBJ%"
if not exist "%BIN%"  mkdir "%BIN%"
if not exist "%LIBD%" mkdir "%LIBD%"

REM ---- Visual Studio environment -------------------------------------------
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
)
if not defined VSPATH (
    if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" set "VSPATH=C:\Program Files\Microsoft Visual Studio\18\Community"
)
if not defined VSPATH (
    echo [ERROR] Visual Studio with C++ tools not found.
    exit /b 1
)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] vcvars64.bat failed
    exit /b 1
)
echo [env] MSVC x64 ready

REM ---- read the shared source list -----------------------------------------
REM Build both the .cpp list and an explicit .obj list.
REM Never link with *.obj: test objects live in the same directory, and the
REM wildcard would pull their main() into the DLL.
set "CORE_SRCS="
set "CORE_OBJS="
for /f "usebackq eol=# tokens=* delims=" %%f in ("%SRC%\sources.txt") do (
    set "line=%%f"
    if not "!line!"=="" (
        set "CORE_SRCS=!CORE_SRCS! "%SRC%\!line!""
        set "CORE_OBJS=!CORE_OBJS! %%~nf.obj"
    )
)
if not defined CORE_SRCS (
    echo [ERROR] %SRC%\sources.txt is empty or missing
    exit /b 1
)

set "CFLAGS=/nologo /c /std:c++17 /EHsc /utf-8 /O2 /W4 /MD /I"%SRC%""

pushd "%OBJ%"

REM ---- compile core (no MF_BUILD_DLL) --------------------------------------
echo [cc] core
cl %CFLAGS% %CORE_SRCS%
if errorlevel 1 goto fail_core

REM ---- compile api.cpp (the only TU that defines MF_BUILD_DLL) -------------
echo [cc] api.cpp  (MF_BUILD_DLL)
cl %CFLAGS% /DMF_BUILD_DLL "%SRC%\api.cpp"
if errorlevel 1 goto fail_api

REM ---- link the DLL --------------------------------------------------------
echo [ld] mf_physics.dll
link /nologo /DLL /OUT:"%BIN%\mf_physics.dll" /IMPLIB:"%LIBD%\mf_physics.lib" %CORE_OBJS% api.obj
if errorlevel 1 goto fail_dll

REM ---- tests and probe (exercise the real DLL boundary) --------------------
echo [cc] tests
cl %CFLAGS% "%SRC%\tests\test_contract.cpp" "%SRC%\tests\test_physics.cpp" "%SRC%\tests\test_compute.cpp" "%SRC%\tests\test_physics3d.cpp" "%SRC%\tests\probe_call.cpp"
if errorlevel 1 goto fail_testcc

echo [ld] test_contract.exe
link /nologo /OUT:"%BIN%\test_contract.exe" test_contract.obj "%LIBD%\mf_physics.lib"
if errorlevel 1 goto fail_testld

echo [ld] test_physics.exe
link /nologo /OUT:"%BIN%\test_physics.exe" test_physics.obj "%LIBD%\mf_physics.lib"
if errorlevel 1 goto fail_physld

REM test_compute / test_physics3d ??????????? DLL
echo [ld] test_compute.exe
link /nologo /OUT:"%BIN%\test_compute.exe" test_compute.obj
if errorlevel 1 goto fail_compld

echo [ld] test_physics3d.exe
link /nologo /OUT:"%BIN%\test_physics3d.exe" test_physics3d.obj
if errorlevel 1 goto fail_phys3dld

echo [ld] probe_call.exe
link /nologo /OUT:"%BIN%\probe_call.exe" probe_call.obj "%LIBD%\mf_physics.lib"
if errorlevel 1 goto fail_probeld

REM ---- renderer probe (D3D11, S0) ------------------------------------------
REM Renderer lives outside MF_Physics on purpose: the engine must stay free of
REM GPU/window dependencies so it can be tested headless.
echo [cc] render probe
cl %CFLAGS% "%ROOT%\MF_Render\render_d3d11.cpp" "%SRC%\tests\probe_render.cpp" /Fo"%OBJ%\\"
if errorlevel 1 goto fail_rendcc

echo [ld] probe_render.exe
link /nologo /OUT:"%BIN%\probe_render.exe" render_d3d11.obj probe_render.obj d3d11.lib dxgi.lib user32.lib gdi32.lib
if errorlevel 1 goto fail_rendld

REM ---- mf_render.dll (loaded by the Rust host) -----------------------------
REM Renderer must be a real DLL with an import library: the host links against
REM it at build time, so no libloading / dlopen at runtime.
echo [ld] mf_render.dll
cl %CFLAGS% /DMF_RENDER_BUILD "%ROOT%\MF_Render\render_d3d11.cpp" /Fo"%OBJ%\render_dll.obj"
link /nologo /DLL /OUT:"%BIN%\mf_render.dll" /IMPLIB:"%LIBD%\mf_render.lib" /DEF:"%ROOT%\MF_Render\mf_render.def" "%OBJ%\render_dll.obj" d3d11.lib dxgi.lib d3dcompiler.lib user32.lib gdi32.lib
if errorlevel 1 goto fail_renddll

popd
echo.
echo [ok] output: %BIN%
dir /b "%BIN%"
exit /b 0

:fail_core
popd
echo [ERROR] core compile failed
exit /b 1
:fail_api
popd
echo [ERROR] api compile failed
exit /b 1
:fail_dll
popd
echo [ERROR] dll link failed
exit /b 1
:fail_testcc
popd
echo [ERROR] test compile failed
exit /b 1
:fail_testld
popd
echo [ERROR] test link failed
exit /b 1
:fail_physld
popd
echo [ERROR] physics test link failed
exit /b 1
:fail_phys3dld
popd
echo [ERROR] physics3d test link failed
exit /b 1
:fail_compld
popd
echo [ERROR] compute test link failed
exit /b 1
:fail_probeld
popd
echo [ERROR] probe link failed
exit /b 1
:fail_renddll
popd
echo [ERROR] render dll link failed
exit /b 1
:fail_rendcc
popd
echo [ERROR] render probe compile failed
exit /b 1
:fail_rendld
popd
echo [ERROR] render probe link failed
exit /b 1
