// The mod's menu. It also draws everything else that the mod shows on top of the game.
#pragma once
#include "common.h"

// Called once per frame, when the game has finished its picture.
void menu_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context);

// For automated tests: use this mouse instead of the real one.
void menu_simulate_mouse(int x, int y, bool button_is_down);
