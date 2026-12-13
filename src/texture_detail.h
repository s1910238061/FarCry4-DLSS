// Keeps textures sharp when the game draws at a lower resolution.
//
// Every texture exists in several sizes, and the graphics card picks a smaller one the fewer
// pixels it covers. With DLSS the scene has fewer pixels, so it would pick blurry textures,
// and DLSS can't bring back detail that was never drawn. NVIDIA's advice is to tell the card
// to pick a larger size than it normally would. This is done while the 3D scene is drawn;
// effects and interface stay as they are.
//
// It also raises the anisotropic filtering from 8x to 16x, for DLAA as well.
#pragma once
#include "common.h"

// detail: a DLSS quality level, or one of these.
const int NORMAL_DETAIL = -1;   // leave everything as the game wants it
const int FULL_RESOLUTION = 4;  // only raise the filtering
void texture_detail_set(ID3D11DeviceContext* context, int detail);

// The choice of size is stored in a "sampler". Called when the game sets up to 16 samplers.
// Returns false if they can stay as they are, otherwise "replaced" holds the new ones.
bool texture_detail_replace(ID3D11DeviceContext* context, UINT count, ID3D11SamplerState* const* samplers,
                            ID3D11SamplerState** replaced);
