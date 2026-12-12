# Far Cry 4 DLSS and DLAA

A mod for Far Cry 4 that adds DLSS 4, DLAA and Framegen.

![Far Cry 4 running with DLAA](docs/images/dlaa.jpg)

*Far Cry 4 with DLAA at 1440p*

**This is a beta.** I haven't tested every level, so you may run into bugs.

- **DLAA and DLSS:** nice temporal anti-aliasing, the kind with barely any ghosting or flickering
- **Frame limiter**
- **Overlay** with fps, frame pacing and CPU load
- **Frame generation** for RTX 40 and newer, not tested on those cards yet
- Everything is in one menu inside the game, press **Insert** to open it

It will not fix the performance of Far Cry 4 on modern PCs. That's more of a CPU than a GPU issue, I think. [PCGamingWiki](https://www.pcgamingwiki.com/wiki/Far_Cry_4) can help with that, or maybe [this mod on Nexus](https://www.nexusmods.com/farcry4/mods/171?tab=description).

To be clear: this mod was built about 99% by Claude.

**[Install](#install)** · **[How to use it](#how-to-use-it)** · **[Problems](#problems)** · **[How it works](docs/how-it-works.md)**

## Comparison

![No AA, SMAA, MSAA 8x, TXAA 4x, DLAA and DLSS Quality, zoomed in on leaves](docs/images/comparison-leaves.png)

Plants are where MSAA doesn't help much, even at 8x. It only smooths the edges of 3D models, and these leaves are flat pictures with see-through parts. Far Cry 4 is full of them.

<details>
<summary>More comparisons: power lines and a hut</summary>

![No AA, MSAA 8x, TXAA 4x, DLAA and DLSS Quality, zoomed in on some power lines](docs/images/comparison-wires.png)

![The same five, zoomed in on a hut, poles and leaves](docs/images/comparison-hut.png)

</details>

Zoomed in 4x, taken at 1440p with sharpness 4. The leaves, clouds and light moved a bit between the shots. You can't see flickering in a still picture, and that's where DLAA and DLSS help the most.

## Install

You need an RTX card, Windows 10 or 11, and the game in borderless or windowed mode.

1. Put `dinput8.dll` into the `bin` folder of the game, next to `FarCry4.exe`.
2. Get `nvngx_dlss.dll` from [NVIDIA](https://github.com/NVIDIA/DLSS/tree/main/lib/Windows_x86_64/rel) and put it in the same folder. I can't include it because it's theirs.
3. Start the game. The mod is off until you turn it on, see below.

No game files get replaced. To uninstall, delete the two files again, plus `dlaa.ini`, `dlaa.log` and the folders `framegen` and `screenshots` if you have them.

If there's already a `dinput8.dll` in there, it's from another mod, and you can only use one of them.

## How to use it

1. Go to the game's video options and turn the anti-aliasing off.
2. Load a save and press **Insert**. The menu opens.
3. Set Mode to DLSS or DLAA. The line at the bottom turns green when it's running.
4. Press Insert again to close the menu.

You can use the mouse or the arrow keys. Your choices are remembered for the next start.

| Setting | What it does |
|---|---|
| Mode | DLAA looks best. DLSS is faster, because the game renders at a lower resolution. Off means the game's own anti-aliasing. |
| DLSS quality | Quality looks best, Performance is fastest. Only for DLSS. |
| Sharpness | 0 to 10. 5 is the default. |
| DLSS model | Leave it on K. J has a bit less ghosting but flickers more. E and F are older and lighter. |
| Frame generation | 2x or 3x. Needs extra files, see below. |
| Frame limit | Pick something your PC can hold all the time, then it feels smoother. |
| Overlay | Shows fps, frame pacing and CPU load. |
| Developer keys | Turns on F8 (mod on/off to compare), F7 (speed test) and F6 (screenshots). |

Is Insert taken, or not on your keyboard? Open `dlaa.ini` in the `bin` folder and add a line like `menu_key=Home` under `[dlaa]`. Delete, End, PageUp, PageDown and F1 to F12 work too.

### Frame generation

Make a folder `framegen` in `bin` and put these files from NVIDIA's [Streamline](https://github.com/NVIDIA-RTX/Streamline/releases) download (`bin/x64`) into it:

`sl.interposer.dll`, `sl.common.dll`, `sl.dlss_g.dll`, `sl.reflex.dll`, `sl.pcl.dll`, `nvngx_dlssg.dll`

## Problems

- Doesn't work together with DXVK.
- If the game crashes while DLSS starts, the mod stays off the next time. You can turn it back on in the menu.
- Only use it in single player. I don't know what happens online.
- For anything else, open an issue and attach `dlaa.log` from the `bin` folder.

## Make your own comparison

Turn on the developer keys, stand still and press F6. The pictures end up in `bin\screenshots`. If the game's anti-aliasing is off, you get three: no AA, DLAA and DLSS. For SMAA, MSAA or TXAA, pick it in the game's options and press F6 again.

[tools/compare.ps1](tools/compare.ps1) cuts the same spot out of all of them and zooms in.

## Building it yourself

1. Install [Visual Studio Build Tools](https://visualstudio.microsoft.com/downloads/) with "Desktop development with C++".
2. In this folder, run:
   ```
   git clone --depth 1 https://github.com/NVIDIA/DLSS third_party/DLSS
   git clone --depth 1 https://github.com/NVIDIA-RTX/Streamline third_party/Streamline
   ```
3. Run `build.bat`. You get `build\dinput8.dll`.

If you want to read the code, start with [docs/how-it-works.md](docs/how-it-works.md). It's written so you can follow it without knowing much programming.

## License

My code is MIT, see [LICENSE](LICENSE). The menu uses [Dear ImGui](https://github.com/ocornut/imgui) (also MIT). The finished `dinput8.dll` also contains a part of NVIDIA's DLSS SDK, and that part is under [NVIDIA's license](https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt). This software contains source code provided by NVIDIA Corporation.

The idea came from HenDGS's fc5-dlss. No code from it is used.

Not made or approved by Ubisoft or NVIDIA. Far Cry is a trademark of Ubisoft, DLSS and RTX are trademarks of NVIDIA. Use it at your own risk.
