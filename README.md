# Far Cry 4 DLSS, DLAA and Frame Generation

A mod for Far Cry 4 that adds DLSS 4, DLAA and Framegen.


![Far Cry 4 running with DLAA](docs/images/dlaa.jpg)

*Far Cry 4 with DLAA at 1440p*

**This is a beta.** I haven't tested every level, so you may run into bugs.

**DISCLOSURE**  this mod was created with an AI Tool (Claude)

- **DLAA and DLSS:** nice temporal anti-aliasing, the kind with barely any ghosting or flickering
- **Frame generation:** up to 2x the fps on RTX 40 and up to 3x on RTX 50. I only have an RTX 30 card, so it was only tested via an unofficial frame generation way. It's not tested on RTX 40 and 50 yet, so please tell me if it works for you
- **Overlay** with fps, frame pacing and CPU load
- **Frame limiter**
- Everything is in one menu inside the game, press **Insert** to open it

It will not fix the performance of Far Cry 4 on modern PCs. That's more of a CPU than a GPU issue, I think. [PCGamingWiki](https://www.pcgamingwiki.com/wiki/Far_Cry_4) can help with that, or maybe [this mod on Nexus](https://www.nexusmods.com/farcry4/mods/171?tab=description).



My code is open source. Use it, change it, put it in your own mod, whatever you like. That's only for my own code, the parts from NVIDIA and others have [their own licenses](#license).

**[Download](https://github.com/s1910238061/FarCry4-DLSS/releases)** · **[Install](#install)** · **[How to use it](#how-to-use-it)** · **[Problems](#problems)** · **[How it works](docs/how-it-works.md)**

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

1. Download the zip from [Releases](https://github.com/s1910238061/FarCry4-DLSS/releases) and put the `dinput8.dll` from it into the `bin` folder of the game, next to `FarCry4.exe`.
2. Get `nvngx_dlss.dll` from [NVIDIA](https://github.com/NVIDIA/DLSS/tree/main/lib/Windows_x86_64/rel) and put it in the same folder. I can't include it because it's theirs.
3. For frame generation (RTX 40 and newer, skip this if you don't want it): download `streamline-sdk-v...zip` from [NVIDIA's Streamline page](https://github.com/NVIDIA-RTX/Streamline/releases), the one without `arm64` or `aarch64` in the name. Make a folder `framegen` inside `bin` and copy these six files from the zip's `bin/x64` folder into it:
   - `sl.interposer.dll`
   - `sl.common.dll`
   - `sl.dlss_g.dll`
   - `sl.reflex.dll`
   - `sl.pcl.dll`
   - `nvngx_dlssg.dll`
4. Start the game. The mod is off until you turn it on, see below.

No game files get replaced. To uninstall, delete the two files again, plus `dlaa.ini`, `dlaa.log` and the folders `framegen` and `screenshots` if you have them.

If there's already a `dinput8.dll` in there, it's from another mod, and you can only use one of them.

## How to use it

**Important: the game's own anti-aliasing and motion blur have to be off.** You find the anti-aliasing in the video options, under Quality Settings:

<img src="docs/images/turn-off-aa.jpg" width="460" alt="The game's Quality Settings with Anti-Aliasing set to Off">

1. Set **Anti-Aliasing** to **Off**, like in the picture, and **Motion Blur** to **Off** too. Your other settings can stay as they are.
2. Load a save and press **Insert**. The menu opens.
3. Set Mode to DLSS or DLAA. The line at the bottom turns green when it's running.
4. If you want frame generation, set it to 2x or 3x.
5. Press Insert again to close the menu.

You can use the mouse or the arrow keys. Your choices are remembered for the next start.

| Setting | What it does |
|---|---|
| Mode | DLAA looks best. DLSS is faster, because the game renders at a lower resolution. Off means the game's own anti-aliasing. |
| DLSS quality | Quality looks best, Ultra Performance is fastest but a lot blurrier. Only for DLSS. |
| Sharpness | 0 to 10. 5 is the default. |
| DLSS model | Leave it on K. M and L are newer but cost a lot more, so only try them on an RTX 40 or 50 (M for Performance, L for Ultra Performance). They need a DLSS dll from 310.4 on. J has a bit less ghosting but flickers more. E and F are older and lighter. |
| Frame generation | 2x or 3x the frames. Needs the files from step 3 of the install, and "Hardware-accelerated GPU scheduling" turned on in the Windows graphics settings. |
| Frame limit | Pick something your PC can hold all the time, then it feels smoother. |
| Overlay | Shows fps, frame pacing and CPU load. |
| Developer keys | Turns on F8 (mod on/off to compare), F7 (speed test) and F6 (screenshots). |

Is Insert taken, or not on your keyboard? Open `dlaa.ini` in the `bin` folder and add a line like `menu_key=Home` under `[dlaa]`. Delete, End, PageUp, PageDown and F1 to F12 work too.

## Problems

- The line in the menu doesn't turn green? Check that the game's anti-aliasing is really off.
- Very blurry when you look around? Turn off the game's motion blur. With DLSS it smears the picture a lot, worst in Ultra Performance.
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

**My own code** (everything in `src`, `tools` and `tests`, the text in `docs`, and `build.bat`) is open source under the MIT license, see [LICENSE](LICENSE). You can use it, change it, share it: build your own better version with this code! Just keep the license text with it.

**The parts from others are not mine**, so that permission doesn't cover them:

- [Dear ImGui](https://github.com/ocornut/imgui), used for the menu, has [its own MIT license](third_party/imgui/LICENSE.txt).
- The screenshots in `docs/images` show Far Cry 4, which belongs to Ubisoft.
- NVIDIA's DLSS SDK and Streamline are under NVIDIA's licenses. They're not in this repo, but the finished `dinput8.dll` contains a part of the DLSS SDK. If you share that file or your own version of it, [NVIDIA's license](https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt) applies to that part.

This software contains source code provided by NVIDIA Corporation.

The idea came from HenDGS's fc5-dlss. No code from it is used.

Not made or approved by Ubisoft or NVIDIA. Far Cry is a trademark of Ubisoft, DLSS and RTX are trademarks of NVIDIA. Use it at your own risk.
