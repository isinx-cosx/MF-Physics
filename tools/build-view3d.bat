@echo off
REM build-view3d.bat -- build mf-view3d.exe with cl.exe (no CMake, no package manager).
REM ImGui is vendored under third_party\imgui and compiled from source here.
setlocal
set "ROOT=%~dp0.."

REM ---- locate MSVC and call vcvars64 (same approach as build-cl.bat) --------
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
if exist "%VSWHERE%" (
  for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
)
if not defined VSPATH (
  if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" set "VSPATH=C:\Program Files\Microsoft Visual Studio\18\Community"
)
if not defined VSPATH (
  echo [ERROR] ??? Visual Studio
  exit /b 1
)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
  echo [ERROR] vcvars64.bat ????
  exit /b 1
)

set "OUT=%ROOT%\MF_View3D\build"
set "OBJ=%OUT%\obj"
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OBJ%" mkdir "%OBJ%"
cd /d "%ROOT%"

echo [cc] view3d
cl /nologo /c /std:c++17 /EHsc /utf-8 /O2 /MD /W3 ^
   /I"third_party\imgui" /I"third_party\imgui\backends" ^
   /Fo"%OBJ%\\" ^
   MF_View3D\view3d.cpp ^
   third_party\imgui\imgui.cpp ^
   third_party\imgui\imgui_draw.cpp ^
   third_party\imgui\imgui_tables.cpp ^
   third_party\imgui\imgui_widgets.cpp ^
   third_party\imgui\backends\imgui_impl_win32.cpp ^
   third_party\imgui\backends\imgui_impl_dx11.cpp
if errorlevel 1 goto fail

echo [ld] mf-view3d.exe
link /nologo /OUT:"%OUT%\mf-view3d.exe" "%OBJ%\*.obj" d3d11.lib dxgi.lib d3dcompiler.lib user32.lib gdi32.lib dwmapi.lib
if errorlevel 1 goto fail

if exist "%ROOT%\MF_Physics\build\bin\mf_physics.dll" copy /y "%ROOT%\MF_Physics\build\bin\mf_physics.dll" "%OUT%\" >nul
if exist "%ROOT%\MF_View3D\icon.ico" copy /y "%ROOT%\MF_View3D\icon.ico" "%OUT%\" >nul

echo [ok] %OUT%\mf-view3d.exe
exit /b 0

:fail
echo [ERROR] build failed
exit /b 1

