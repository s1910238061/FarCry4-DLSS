# Far Cry 4 DLSS mod: notes for Claude

A mod that adds DLSS, DLAA, frame generation, a frame limiter and an overlay to Far Cry 4
(DirectX 11, Dunia 2 engine). It is one file, `dinput8.dll`, which the player drops into the
game's `bin` folder. It is published on GitHub and Nexus Mods, and this repo is public.

- `README.md` is for players. `docs/how-it-works.md` is the tour for people new to the code.
- This file holds the rest: the exact numbers, the reasons, and what was already tried.
- `CLAUDE.local.md` (not in git, may be missing) has notes about the owner's own PC.

If you change how something works, update this file and `docs/how-it-works.md` too.

## Rules

- **Never commit, push, publish or upload without being asked.** The owner does that.
- **No NVIDIA files in the repo or the release zip.** No SDK headers, `.lib` or `.dll`. They are
  in `.gitignore`, and everyone downloads them from NVIDIA. No unofficial frame generation
  files either, and don't describe them in the readme beyond what is there.
- No personal data in the code, the dll or the docs: no names, emails or `C:\Users\...` paths.
- **The code must be readable for a beginner.** Whole words as names, small functions, one
  statement per line, comments that explain *why* in plain words. Look at the existing files.
- The readme is in the owner's own casual voice. Keep it short and don't make it sound like an AI.
- Say honestly what was tested and what wasn't. "Works in my test program" is not "works in the game".

Decided already, don't reopen unless asked:

- No installer, no DXVK support, no CPU/affinity fix in the mod, no SMAA in our menu.
- The menu is Dear ImGui. The last choice in it is remembered. Mode and overlay are off at first,
  the default sharpness is 5. F6, F7 and F8 only work with "Developer keys" on.
- The player has to turn off the game's anti-aliasing and motion blur. No motion blur code in the mod.
- The near blur looks like 1080p in every mode. The fur fix is good enough. Sharper textures stay on.
- DLSS models offered: K (default), M, L, J, F, E. M took 17 ms at 1440p on an RTX 3060, so K stays the default and
  M and L are marked as being for RTX 40 and 50. They need DLSS 310.4 or newer. NVIDIA's header says an unknown model
  falls back to the default, but that was not tried with an older dll.

## Building

`build.bat` makes `build\dinput8.dll`. From Git Bash: `cmd //c '.\build.bat'`.

- Needs Visual Studio Build Tools, plus `third_party\DLSS` and `third_party\Streamline` (see README).
- It compiles every `src\*.cpp`, so new files need no extra step. It also links every `build\*.obj`,
  so after deleting a source file, delete its old `.obj`.
- There should be no warnings (`/W4`).
- The version number is in `src/version.rc`.
- The release zip has four files: `dinput8.dll`, `LICENSE.txt`, `THIRD-PARTY.txt`, `README.txt`.
  It is put together by hand. `THIRD-PARTY.txt` and `README.txt` aren't in the repo, take them from the
  last release zip. Before a release, check that the dll contains no private paths or test text.

## How the rendering works

### Getting in

1. The game loads our `dinput8.dll`. `dinput8_exports.cpp` passes everything on to Windows' real one,
   which has to be loaded by its full system path, or we would load ourselves forever.
2. `main.cpp` only does something if the program is `FarCry4.exe`. It starts a thread that loads the
   settings and installs the hooks.
3. `fur_motion` and `ground_detail` hook the *creation* of shaders. This must happen early.
4. `present_hook` hooks `CreateRenderTargetView` of the device (slot 9), also early. When the game prepares the
   picture of its window, `GetParent` of that picture gives the game's swap chain. That one gets a function table of
   its own with our `Present` (slot 8) and `Present1` (slot 22). The mod begins 3 seconds after the window appears.
5. `context_hooks` hooks five functions of the immediate context: `PSSetSamplers` 10, `Map` 14,
   `Unmap` 15, `OMSetRenderTargets` 33, `OMSetRenderTargetsAndUnorderedAccessViews` 34.

DirectX swaps some entries of the context's function table while running (12, 13, 20, 21, 38-42, 46-54
and more). The five above stay put, so only hook slots that do. The hooks are checked again
every frame and after our own drawing. The game only uses the immediate context.

`mod_is_drawing` is true while the mod itself calls DirectX, so that the hooks ignore our own calls.

### One frame

`scene_finder.cpp` recognises the steps by what the game draws into:

| Step | How it is recognised | What the mod does |
|---|---|---|
| Objects | 5 to 8 targets at once | Remembers target 5 (index 4): the game's motion, `R16G16_FLOAT` |
| 3D scene | one `R16G16B16A16_TYPELESS` target + `R32G8X24_TYPELESS` depth, at window or DLSS size | Remembers the last one |
| Scene finished | next target is a depth copy (`R32_TYPELESS`, same size) or a quarter of the size | **DLAA runs here.** DLSS: copies depth and motion |
| Effects, colours | DLSS: two targets, small `B8G8R8A8` picture | Remembers the small picture |
| Enlarging | DLSS: one `B8G8R8A8` target at window size | Lets the game do it, then **DLSS overwrites the result** |
| Interface | anything after that | Nothing, so it stays sharp |
| `Present` | | Menu and overlay, frame limiter, then the picture is shown |

So DLAA and DLSS work on different pictures:

- **DLAA** gets the unfinished HDR scene at full size, before the game's effects. Flags: HDR, auto exposure.
- **DLSS** gets the finished normal picture (LDR) at low resolution, after the effects but before the
  interface. That's why film grain, near blur and motion blur have to be dealt with: they are
  already in the picture that gets enlarged.

### DLSS conventions (checked by measuring, don't change by guessing)

- Depth is reversed: 1 is near, 0 is far.
- Motion is *previous minus current position*, in render pixels, low resolution. The game's
  motion texture has the same direction, but 1 means the whole screen.
- Jitter is in render pixels, y goes down. `+x` means the picture moves right by x. In the camera
  matrix that is `2 * x / width` and `-2 * y / height`.
- Halton (2, 3): 16 positions for DLAA, `8 * scale²` for DLSS.
- The sharpening is our own (like AMD's RCAS), in `shaders.h`, after DLSS.

### Low resolution

The game has a hidden console feature, "SubResolution". `low_resolution.cpp` finds its settings in
memory by a pattern of machine code in `FC64.dll` and switches it on. It's read every frame, so
it can change at any time. Offsets: `0x20/0x24` window size, `0x60` on/off, `0x64/0x68` render size.

### Camera and other numbers (`camera.cpp`)

The game sends its numbers with `Map`/`Unmap`. We lend it our own memory at `Map` and change the
numbers at `Unmap`. Buffers are recognised by size in bytes **and** by their content, because
different buffers share a size. A register is four floats.

| Size | What it is | What we do |
|---|---|---|
| 960 | Camera ("view buffer"), layout in `namespace view_buffer` | Jitter, also in the previous matrix, so it cancels out of the motion |
| 176, 192, 1648/1664 | Inverse camera for shadows, ambient light, lamps | Same jitter, or shadows flicker |
| 112/128 | The game's shadow smoothing over time, register 6 `.y` | Set to 1 (off), it flickers with our jitter |
| 112/128, 352/384 | Near blur (`_BokehParams`), register 2 or 1 | Scaled to what 1080p has |
| 352/384 | Last step, film grain in register 19 `.y` | Weaker by render height / output height |
| 368 | NVIDIA HairWorks' own camera ("Simulated" fur) | Same jitter; its matrix is stored the other way round |

Only cameras with perspective and exactly our render size are changed. World and weapon have
different lenses, so there is more than one main camera per frame.

### Changed shaders

The game's compiled shaders are patched as numbers while the game creates them
(`shader_code.cpp`, checksum in `shader_checksum.cpp`).

- **Fur** (`fur_motion.cpp`): two vertex shaders forget how far a fur layer is from the skin
  when they calculate the previous position. That made false motion of up to 8 pixels.
- **Ground** (`ground_detail.cpp`): the ground is a virtual texture, and 765 pixel shaders pick the
  mip level on their own. We insert one `mad` with a number from constant buffer slot 13. The game uses
  slots 0 to 8. A missing number counts as 0, which changes nothing.

### Textures (`texture_detail.cpp`)

Samplers are swapped for copies with a mip bias of `log2(scale)` and 16x anisotropic filtering (the game uses
8x at most). Only samplers that repeat their texture get 16x. The ground stays at 4x, its
shaders limit it. Only while the scene is drawn, and only if DLSS or DLAA worked in the last frame.

### Saving the game's state (`context_state.cpp`)

Everything we change has to be put back. `SaveWhat::ComputeAndTargets` is the fast way for every frame,
`SaveWhat::Everything` is only for creating DLSS.

**Never use `SwapDeviceContextState` or `CreateDeviceContextState`.** Once such an object was created,
the device also answers as a DirectX 10 device, for good. RTSS (MSI Afterburner) then uses its DirectX 10
path and its overlay freezes. That was the bug fixed in 0.2.1. It was slow as well.

### Frame generation

- Needs DirectX 12, so `dx12_presenter.cpp` copies the finished picture through a shared texture into a
  DX12 swap chain in the same window. This is used if `framegen\sl.interposer.dll` exists, or with
  `dx12=1` in the ini. It's decided once, at the first frame. Not in exclusive fullscreen.
- **Steam's overlay crashed the game up to 0.2.1** (stack overflow, 0xc00000fd or 0xc0000005 in ntdll.dll, DINPUT8.dll or others).
  Our Present was in the function table that all swap chains share. Steam reads it at every new swap chain and hooked our
  function too, then both called each other. Turning the overlay off didn't help, it was loaded anyway.
  **Never write into that shared table, not even for a moment.** Two attempts changed it only briefly, to find the game's
  swap chain (until the next frame, then in pulses of 100 ms). Steam still caught it in the real game, both times.
  `swap-chains` in `tests/` watches the table all the time. framepacer showed up in the crashes too, but isn't the cause.
- **The game makes new swap chains** (seen with fullscreen and Alt+Tab), and the old one can live on because others still hold it. So
  `present_hook` follows the one that shows frames. A version that waited for the old one to go lost the game's frames: DLSS stopped,
  but the low resolution stayed on, and the 3D picture filled only a part of the screen with smeared edges.
- **"dx12: swap chain failed 80070005"** (access denied) in a player's log: Windows' "Optimizations for windowed games"
  has changed the game's old window to the newer "flip" kind, and only one of those is allowed per window. Windows does
  that for a list of games, going by the name of the program, and `GetDesc` still reports the old kind. Up to 0.2.1 the mod
  then went on with DirectX 11, without frame generation, unless the player ticked "Disable fullscreen optimizations" in the
  properties of `FarCry4.exe`. A player reported that this did not help on their PC, but turning off "Optimizations for windowed
  games" in the Windows graphics settings did. So recommend that one. Now `inner_window.cpp` makes a window inside the game's window and uses that one, but
  only after Windows has refused the normal way. Streamline still writes its own error line about the first attempt.
  Not tried in the real game yet. The test game can't show if pictures are added: it gets none either way.
- The game can start windowed and switch to fullscreen later. `dx12_presenter.cpp` checks for fullscreen only at the first
  frame, so the log says "fullscreen 0" even then. DLSS works in real fullscreen. But the pictures shown with DirectX 12 don't
  appear there: version 0.2.1 gave a black screen. Since then `fullscreen.cpp` gives the game a borderless window as big
  as the screen, and the game believes that it is in fullscreen.
- `frame_generation.cpp` talks to NVIDIA Streamline (DLSS-G, Reflex, PCL). It needs depth, motion, the
  camera without jitter, and the picture without interface. With DLSS that is the DLSS result, with DLAA
  `scene_finder` copies it.
- Streamline passes its own pictures through our `Present` hook as well. `dx12_is_own_swap_chain` tells them apart.
- Streamline crashes if it still runs when the game closes, so `ExitProcess` is redirected.
- It pauses in menus, and NVIDIA pauses it when the game's window isn't active.

### Frame limiter

It waits right *before* a picture is shown, not after. That makes the pictures even, not just the
start of the game's work. With frame generation it waits for all pictures of a real frame together.

## Settings and log

`dlaa.ini`, section `[dlaa]`, next to the dll: `enabled` (0 off, 1 DLAA, 2 DLSS), `quality` (0-3), `sharpness`,
`model` (5 E, 6 F, 10 J, 11 K, 12 L, 13 M), `fps_limit`, `framegen` (0-2 added pictures), `hud`, `dev`, `menu_key`, `toggle_key`,
`textures`, `dx12`, `fg_limiter` (1 = Reflex limits), `fg_log`. `starting` and `fg_starting` are written by the crash
guard: if one is still 1 at the next start, that part stays off.

`dlaa.log` is the first thing to look at. Good signs: "lower resolution: found the game's setting",
"... created, AxB to CxD", "view buffers n (shifted n)". "found no 3D scene" lists all big targets of a frame. It is
normal in menus. Ubisoft Connect starts the game twice, so the log file must not be inherited by the second copy (`log.cpp`).

## Testing

`tests/` has a stand-in for the game with its own scene, see `tests/README.md`. After a change to the code:

1. `cmd //c '.\build.bat'`
2. `cmd //c '.\tests\build_tests.bat'` (only if the tests changed or were never built)
3. `cmd //c '.\tests\run_tests.bat'`, about two and a half minutes. It needs `nvngx_dlss.dll` in `build\tests`.

It uses the functions exported by `src/test_functions.cpp`, so keep those. If the mod learns to change another of the
game's numbers, add it to `check_numbers.cpp`.

Error compared with a perfect picture at 2560x1440, version 0.2.1, model K (lower is better):

| | Still | Moving |
|---|---|---|
| DLAA | 0.0124 | 0.0178 |
| DLSS Quality | 0.0183 | 0.0264 |
| DLSS Performance | 0.0197 | 0.0246 |
| DLSS Ultra Performance | 0.0205 | 0.0290 |
| DLSS Performance, model M | 0.0177 | 0.0235 |
| DLSS Ultra Performance, model L | 0.0199 | 0.0268 |

The M and L rows were measured on 2026-12-18 with DLSS 310.9 (`picture-performance-m`, `picture-ultra-l`).

The same checks run on old releases find their known mistakes: 0.1 fails on simulated fur, near blur and RTSS, 0.2 on RTSS only.

Things only the real game can show: normal fur, ground, frame generation, and how it all looks. Ask the owner to test
those. The game has to be closed to replace the dll.

## What was tried and didn't work

- **Replacing the game's TXAA file** (the first version, `GFSDK_TXAA.win64.dll`). Needed a game file to be
  replaced. If that old version is installed, this one stays inactive.
- **Hooking the game's call to TXAA.** `FC64.dll` is packed, its import table is a dummy. We leave the
  protection alone. TXAA is recognised by calls that come from its dll. Don't rely on fixed addresses either.
- **RenderDoc.** The game froze. Look at frames with logging or a recording in a test build.
- **DXVK.** NVIDIA's library can't work with its device, and the game ran worse and crashed.
- **Correcting the game's motion blur.** The shader fix passed in a test program, but its constant
  buffer was never recognised in the real game. Removed.
- **Recognising the near blur by a fixed value.** The value changes with scene and weapon. Check that
  x, y and z fit together, as `correct_near_blur` does.
- **Scaling all three blur numbers the same.** x and y need the correction twice, z once.

## Known open points

- Frame generation worked on an RTX 30 card with unofficial files (2.00 pictures shown per real
  one with 2x). 3x gave only 1.9 to 2.4, but frame limits were on. **RTX 40 and 50 are untested.**
- Fur still jitters a little at the outline while the camera moves.
- Faint dotted patterns at far mountain edges with DLAA.
- Not every level was played.
- The game is limited by the CPU. DLSS barely helps when the graphics card isn't the limit.
- `upscaler.cpp` still has code for multisampled input and for motion from the camera alone, from the TXAA
  days. It isn't used in practice.

## History

| Version | What changed |
|---|---|
| before 0.1 | Started as a replacement for the game's TXAA, DLAA only. Then DLSS, limiter, overlay, frame generation. Rewritten to be readable, and moved to `dinput8.dll`. |
| 0.1 (2026-12-12) | First release. |
| 0.2 (2026-12-13) | Fur fixed, sharp ground, 16x filtering, same near blur in every mode, weaker film grain, Ultra Performance. |
| 0.2.1 (2026-12-13) | RTSS / MSI Afterburner overlay no longer freezes. |
| 0.2.2 (2026-12-14) | No crash with Steam's overlay. Fullscreen works with frame generation installed, and so does changing the resolution. Inner window against error 80070005. |
