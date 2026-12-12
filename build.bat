@echo off
rem Builds the mod. The result is build\dinput8.dll. See README.md for what you need first.
setlocal
cd /d "%~dp0"

rem ---- Are the libraries there? ----
if not exist third_party\DLSS\include\nvsdk_ngx.h (
    echo NVIDIA's DLSS SDK is missing in third_party\DLSS. See README.md, "Building it yourself".
    exit /b 1
)
if not exist third_party\Streamline\include\sl.h (
    echo NVIDIA's Streamline SDK is missing in third_party\Streamline. See README.md, "Building it yourself".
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
rem /O2 = fast code, /W4 = show many warnings (but not about unused bytes, /wd4324), /MD = use Microsoft's shared C++ library,
rem /external = show no warnings for code that isn't ours
if not exist build\imgui mkdir build\imgui
set OPTIONS=/nologo /O2 /MD /EHsc /std:c++17 /MP /DNDEBUG /DIMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS /DIMGUI_DISABLE_WIN32_FUNCTIONS
set LIBRARIES=/external:W0 /external:I third_party\imgui /external:I third_party\DLSS\include /external:I third_party\Streamline\include

if not exist build\imgui\imgui.obj cl %OPTIONS% /c third_party\imgui\*.cpp /Fo:build\imgui\ || exit /b 1
cl %OPTIONS% /W4 /wd4324 %LIBRARIES% /c src\*.cpp /Fo:build\ || exit /b 1
rc /nologo /fo build\version.res src\version.rc || exit /b 1

rem ---- Put everything together into one file ----
link /nologo /DLL /DEF:src\exports.def /OUT:build\dinput8.dll build\*.obj build\imgui\*.obj build\version.res ^
    third_party\DLSS\lib\Windows_x86_64\x64\nvsdk_ngx_d.lib ^
    d3d11.lib dxgi.lib d3dcompiler.lib dxguid.lib user32.lib advapi32.lib shell32.lib psapi.lib ole32.lib || exit /b 1
echo Done: build\dinput8.dll
