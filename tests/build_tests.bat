@echo off
rem Builds the test game into build\tests. Run build.bat in the folder above first. See README.md in this folder.
setlocal
cd /d "%~dp0.."

if not exist build\dinput8.dll (
    echo build\dinput8.dll is missing. Run build.bat first.
    exit /b 1
)

rem ---- Find Microsoft's C++ compiler ----
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS_FOLDER="
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_FOLDER=%%i"
if not defined VS_FOLDER (
    echo Microsoft's C++ compiler is missing. Install "Visual Studio Build Tools" with "Desktop development with C++".
    exit /b 1
)
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VS_FOLDER%\VC\Auxiliary\Build\vcvars64.bat" >nul

rem ---- Compile ----
if not exist build\tests\objects mkdir build\tests\objects
set OPTIONS=/nologo /O2 /MD /EHsc /std:c++17 /W4

cl %OPTIONS% /LD tests\txaa_stand_in.cpp /Fo:build\tests\objects\ /Fe:build\tests\GFSDK_TXAA.win64.dll || exit /b 1
cl %OPTIONS% tests\main.cpp tests\game.cpp tests\scene.cpp tests\check_*.cpp src\common.cpp src\matrix.cpp ^
    /Fo:build\tests\objects\ /Fe:build\tests\FarCry4.exe ^
    /link d3d11.lib dxgi.lib d3dcompiler.lib dxguid.lib user32.lib gdi32.lib || exit /b 1
echo Done: build\tests\FarCry4.exe
