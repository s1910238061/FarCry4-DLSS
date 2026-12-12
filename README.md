# Far Cry 4 DLSS and DLAA

A mod for Far Cry 4 that adds DLSS 4, DLAA and Framegen.

To be clear: this mod was built about 99% by Claude.

It will not fix the performance of Far Cry 4 on modern PCs. That's more of a CPU than a GPU issue, I think. [PCGamingWiki](https://www.pcgamingwiki.com/wiki/Far_Cry_4) can help with that, or maybe [this mod on Nexus](https://www.nexusmods.com/farcry4/mods/171?tab=description).

What you do get is nice anti-aliasing, if you like good temporal AA: the kind with barely any ghosting or flickering. There's also a frame limiter, an fps overlay and frame generation (RTX 40 and newer, not tested on those cards yet).

## Install

You need an RTX card, Windows 10 or 11, and the game in borderless or windowed mode.

1. Put `dinput8.dll` into the `bin` folder of the game, next to `FarCry4.exe`.
2. Get `nvngx_dlss.dll` from [NVIDIA](https://github.com/NVIDIA/DLSS/tree/main/lib/Windows_x86_64/rel) and put it in the same folder. I can't include it because it's theirs.
3. Start the game and press Insert.

Turn off the game's own anti-aliasing, otherwise only DLAA works.

No game files get replaced. To uninstall, delete the two files again, plus `dlaa.ini` and `dlaa.log`.

If there's already a `dinput8.dll` in there, it's from another mod, and you can only use one of them.

### Frame generation

Make a folder `framegen` in `bin` and put these files from NVIDIA's [Streamline](https://github.com/NVIDIA-RTX/Streamline/releases) download (`bin/x64`) into it:

`sl.interposer.dll`, `sl.common.dll`, `sl.dlss_g.dll`, `sl.reflex.dll`, `sl.pcl.dll`, `nvngx_dlssg.dll`

## Problems

- Doesn't work together with DXVK.
- If the game crashes while DLSS starts, the mod stays off the next time. You can turn it back on in the menu.
- Only use it in single player. I don't know what happens online.
- For anything else, open an issue and attach `dlaa.log` from the `bin` folder.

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
