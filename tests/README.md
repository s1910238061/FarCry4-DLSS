# Tests

A small program that behaves like Far Cry 4, so the mod can be tested without starting the game.
It draws its own 3D scene in the same steps and with the same kinds of textures as the game. There
is nothing from Ubisoft or NVIDIA in this folder.

## Running them

You need an RTX card.

1. Run `build.bat` in the main folder, then `build_tests.bat` in this one.
2. Copy `nvngx_dlss.dll` into `build\tests`.
3. Run `run_tests.bat`. It takes about two and a half minutes. The window is outside of the screen, so you won't see it.

At the end it says what failed. To run only one check, start `FarCry4.exe` in `build\tests` with its
name, for example `FarCry4.exe state-dlss`. The mod's log is there too, in `dlaa.log`.
`run_tests.bat` does the DirectX 12 checks twice, with and without Windows' "Disable fullscreen optimizations".

## What is checked

| Check | What it looks at |
|---|---|
| `picture-...` | How far DLSS and DLAA are from a perfect picture, standing still and moving. Also that the interface stays untouched. |
| `state-...` | Does the mod put DirectX back the way it was? Also finds the mistake that stopped RTSS in version 0.2. |
| `numbers-...` | The numbers for shadows, lamps, simulated fur and blur that the mod changes. |
| `textures-...` | Are textures as sharp as at full resolution? |
| `swap-chains` | Does the mod only touch the game's own swap chain? If not, Steam's overlay and the mod call each other until the game crashes. |
| `fullscreen-dx12` | With DirectX 12, does the game get a borderless window instead of real fullscreen? (You see it for a moment.) |
| `pace`, `pace-dx12` | Does the frame limiter give even frames, with DirectX 11 and 12? |
| `menu` | Only saves `menu.bmp`, so you can look at it. |

The picture limits in `main.cpp` are about 10% above what version 0.2.1 reached on an RTX 3060 with model K. If
NVIDIA changes its files they can be a bit off.

**What it can't check:** the game's own shaders (normal fur and the ground), frame
generation, mouse and keyboard, screenshots, and whether the game still draws in the order that the test program copies. For
those you have to play the game.

## The files

| File | What it does |
|---|---|
| `main.cpp` | Start, the list of all checks |
| `game` | The stand-in for the game: window, textures, the steps of a frame |
| `scene` | The 3D scene and its camera |
| `check_...` | The checks |
| `txaa_stand_in.cpp` | An empty file with the name of the game's TXAA library, because the mod waits for it |
