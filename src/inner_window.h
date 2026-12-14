// A second window inside the game's window, which covers it completely.
//
// Windows allows only one modern ("flip") swap chain for each window. Its "Optimizations for
// windowed games" turn the game's own swap chain into one, and then there is no place left for
// ours. A window inside the game's window is a place of its own.
#pragma once
#include "common.h"

HWND inner_window_create(HWND game_window);  // null if it didn't work
void inner_window_follow();                  // in every frame: keep it as big as the game's window
