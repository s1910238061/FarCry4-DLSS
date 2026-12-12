// Finds out what the game is drawing right now.
//
// The game doesn't tell us "the 3D scene is finished". But before every step it tells
// DirectX where to draw next, and the order of these steps is always the same:
//
//   1. the 3D scene, into a texture with very bright colours and a depth texture
//   2. a copy of the depth, or a picture of a quarter of the size: the scene is finished!
//      DLAA runs here. For DLSS, depth and motion are kept for later.
//   3. effects and colours, into a normal picture; after that SMAA, if it is switched on
//   4. DLSS only: the game enlarges its small picture. We let it, and then put the
//      picture made by DLSS over it.
//   5. the interface
#pragma once
#include "common.h"

// Called whenever the game is about to draw somewhere else. Returns true if the mod did
// some drawing itself; the hooks must then be checked.
bool scene_finder_target_changed(ID3D11DeviceContext* context, UINT count, ID3D11RenderTargetView* const* targets,
                                 ID3D11DepthStencilView* depth);

void scene_finder_begin_frame();

// Called when a frame is finished, with the size of the game's window.
void scene_finder_end_frame(ID3D11DeviceContext* context, Size window_size);
Size scene_finder_window_size();

// With MSAA the game draws several samples for every pixel, and TXAA is built on top of
// that. DLSS and DLAA can't work with it, the player has to switch it off in the game.
bool scene_finder_game_uses_msaa();
void scene_finder_note_txaa();  // TXAA was seen in this frame

// What is chosen in the game's options: "No AA", "SMAA", "MSAA 4x" or "TXAA 4x". It is worked
// out from what the game draws, so it is only right while a 3D scene is visible.
const char* scene_finder_game_anti_aliasing();

// DLAA works on the scene before the game adds its colours. Frame generation needs the
// finished picture without the interface, so that one is copied too. Null if there is none.
ID3D11Texture2D* scene_finder_take_clean_picture();
