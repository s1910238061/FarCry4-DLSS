// Takes pictures to compare the kinds of anti-aliasing. They are saved as PNG files in the
// folder "screenshots", next to the game, without our menu and overlay.
//
// The game's own anti-aliasing can only be changed in the game's options. So the player
// chooses it there and presses F6 (a developer key). The file gets the name of what was on,
// for example "SMAA.png". If the game's anti-aliasing is off, pictures with DLAA and DLSS
// are taken right after it.
#pragma once
#include "common.h"

void screenshots_start();
bool screenshots_are_running();

// Called once per frame, before the menu is drawn.
void screenshots_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context);

// For the player, for example "Saved SMAA.png". Null if there is nothing to say.
const char* screenshots_message();
