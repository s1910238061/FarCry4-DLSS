@echo off
rem Runs all checks with build\dinput8.dll. See README.md in this folder.
setlocal
cd /d "%~dp0..\build\tests" || exit /b 1

if not exist nvngx_dlss.dll (
    echo nvngx_dlss.dll is missing in build\tests. Copy it there from the "bin" folder of the game.
    exit /b 1
)
copy /y ..\dinput8.dll . >nul

rem The same as "Disable fullscreen optimizations" in the properties of a program. Without it Windows
rem changes the window of every FarCry4.exe, and DirectX 12 needs the inner window (src\inner_window.cpp).
set __COMPAT_LAYER=DISABLEDXMAXIMIZEDWINDOWEDMODE

set FAILED=
for %%c in (picture-dlaa picture-quality picture-performance picture-ultra picture-performance-m picture-ultra-l state-dlaa state-dlss numbers-dlaa numbers-dlss textures-dlaa textures-dlss pace pace-dx12 fullscreen-dx12 swap-chains menu) do (
    .\FarCry4.exe %%c
    if errorlevel 1 call set "FAILED=%%FAILED%% %%c"
)

echo Without "Disable fullscreen optimizations":
set __COMPAT_LAYER=
for %%c in (pace-dx12 fullscreen-dx12) do (
    .\FarCry4.exe %%c
    if errorlevel 1 call set "FAILED=%%FAILED%% %%c-inner-window"
)
echo.
if defined FAILED (
    echo FAILED:%FAILED%
    exit /b 1
)
echo Everything passed.
