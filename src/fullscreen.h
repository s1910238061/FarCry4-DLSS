// Keeps the game out of real fullscreen while the mod shows it through DirectX 12.
//
// In real fullscreen Windows only shows the pictures of the game's own swap chain. The mod
// shows its pictures in a second one, so the screen would stay black. Instead the window is
// made as big as the screen, and the game is told that it got its fullscreen.
#pragma once
#include "common.h"

// function_table: the one that present_hook.cpp makes for the game's swap chain
void fullscreen_hook_install(void** function_table);

// Call this before a frame is shown through DirectX 12. Windows can also switch to
// fullscreen without asking the functions above, for example with Alt+Enter.
void fullscreen_leave_if_real(IDXGISwapChain* game_swap_chain);
