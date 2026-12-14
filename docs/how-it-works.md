# How it works

A short tour through the code. You can read it next to the files in `src`.

## Getting into the game

Far Cry 4 loads a Windows file called `dinput8.dll` for mouse and keyboard. Windows looks in the game's folder first, so if our file has that name, the game loads it. Our file passes all the mouse and keyboard calls on to the real one ([dinput8_exports.cpp](../src/dinput8_exports.cpp)).

The code starts in [main.cpp](../src/main.cpp), with `DllMain`.

## Hooks

The mod has to notice what the game does. For that it swaps addresses in memory: the game thinks it calls a DirectX function, but it reaches one of ours. Ours does its work and then calls the real one. That's a hook. You can spot them by the names: `our_present` is ours, `original_present` is the real one.

| File | What it catches |
|---|---|
| [present_hook.cpp](../src/present_hook.cpp) | "This frame is finished, show it." Runs once per frame. |
| [context_hooks.cpp](../src/context_hooks.cpp) | Where the game draws, the camera data it sends, and its texture settings. |
| [fur_motion.cpp](../src/fur_motion.cpp) | Two of the game's shaders while they are created, to fix a mistake in the fur. |
| [ground_detail.cpp](../src/ground_detail.cpp) | The shaders of the ground while they are created, to keep the ground sharp. |
| [input.cpp](../src/input.cpp) | Mouse and keyboard, only while the menu is open. |

## One frame with DLSS

1. The game draws the 3D scene at a low resolution, because [low_resolution.cpp](../src/low_resolution.cpp) told it to.
2. While it does, [camera.cpp](../src/camera.cpp) shifts the camera by less than a pixel, differently in every frame. That way DLSS gets new detail each time.
3. [scene_finder.cpp](../src/scene_finder.cpp) notices that the scene is finished. Depth and motion get copied.
4. The game adds its effects and enlarges the picture.
5. [upscaler.cpp](../src/upscaler.cpp) gives the small picture, depth and motion to NVIDIA's DLSS, and puts the result over the game's enlarged picture.
6. The game draws its interface on top.
7. [present_hook.cpp](../src/present_hook.cpp) draws our menu and shows the frame. [frame_limiter.cpp](../src/frame_limiter.cpp) waits for the right moment first.

DLAA is simpler: the scene already has the full resolution, and DLAA runs right at step 3.

## Fur

Fur flickered for two reasons, one for each setting in the game:

- **Simulated** (NVIDIA HairWorks) has its own copy of the camera. The mod has to shift that one too, or the fur shakes against everything else. That's in `camera.cpp`.
- **Normal fur** tells DLSS a wrong movement, which is a mistake in the game. `fur_motion.cpp` corrects the two shaders that calculate it.

## Sharp textures

Every texture exists in several sizes, called mipmaps. The fewer pixels the game draws, the smaller the size it picks, so with DLSS everything would get blurry. `texture_detail.cpp` makes the graphics card pick the size it would use at full resolution. It also raises the anisotropic filtering from 8x to 16x, which keeps surfaces sharp that you see at a flat angle.

The ground is special. It's one huge texture that the game paints while you walk around, and its shaders pick the size on their own. So `ground_detail.cpp` adds one instruction to them.

## Blur and film grain

The game blurs things right in front of you, but how much depends on the resolution: at 720p the blur is four times as wide as at 1440p. With DLSS that means every quality setting looks different. `camera.cpp` corrects the numbers the game sends, so it always looks like it does at 1080p.

The game also adds film grain. DLSS enlarges it together with the picture, so `camera.cpp` makes it weaker first.

The game's motion blur should be off. The game smears the small picture before DLSS enlarges it, and DLSS can't bring back detail that is already gone.

## Frame generation

NVIDIA's frame generation needs DirectX 12, but the game uses DirectX 11. So [dx12_presenter.cpp](../src/dx12_presenter.cpp) copies each finished picture over to DirectX 12 and shows it there. [frame_generation.cpp](../src/frame_generation.cpp) talks to NVIDIA's Streamline library, which adds the extra pictures.

## All files

| File | What it does |
|---|---|
| `main` | Start |
| `dinput8_exports` | Passes calls on to the real dinput8.dll |
| `present_hook`, `context_hooks`, `import_hook` | Hooks |
| `scene_finder` | Finds out what the game is drawing right now |
| `camera` | Shifts the camera |
| `low_resolution` | Switches the game to a lower resolution |
| `fur_motion` | Corrects the movement of fur |
| `texture_detail`, `ground_detail` | Keep textures and the ground sharp at a lower resolution |
| `upscaler` | Runs DLSS and DLAA |
| `shaders.h` | Small programs for the graphics card: copying and sharpening |
| `context_state` | Puts DirectX back the way the game left it |
| `frame_limiter` | Frame limit and even pacing |
| `dx12_presenter`, `fullscreen`, `inner_window`, `frame_generation` | Frame generation |
| `menu`, `overlay`, `input` | What you see and click |
| `frame_statistics`, `speed_test`, `gpu_timer` | Measuring |
| `screenshots` | Takes pictures to compare the kinds of anti-aliasing |
| `settings`, `log` | dlaa.ini and dlaa.log |
| `shader_code`, `shader_checksum` | Help to change the game's shaders |
| `matrix`, `common` | Small helpers |
| `test_functions` | Only for automated tests |

## Words you'll run into

- **Texture**: a picture in the memory of the graphics card. It doesn't have to be one you'd look at. Depth is stored in textures too.
- **Depth**: how far away each pixel is.
- **Motion**: how far each pixel moved since the last frame.
- **Render target**: the texture the game draws into at the moment.
- **Shader**: a small program that runs on the graphics card.
- **Constant buffer**: a small block of numbers the game sends to the graphics card, for example the camera.
- **Matrix**: 16 numbers that describe a camera. You can treat them as a black box here.
- **Swap chain**: the two or three pictures that take turns on the screen.
