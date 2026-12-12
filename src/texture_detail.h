// Keeps textures sharp when the game draws at a lower resolution.
//
// Every texture exists in several sizes, and the graphics card picks a smaller one the fewer
// pixels it covers. With DLSS the scene has fewer pixels, so it would pick blurry textures,
// and DLSS can't bring back detail that was never drawn. NVIDIA's advice is to tell the card
// to pick a larger size than it normally would. This is done while the 3D scene is drawn;
// effects and interface stay as they are.
#pragma once
#include "common.h"

// quality: a DLSS quality level, or NORMAL_DETAIL.
const int NORMAL_DETAIL = -1;
void texture_detail_set(ID3D11DeviceContext* context, int quality);

// The choice of size is stored in a "sampler". Called when the game sets up to 16 samplers.
// Returns false if they can stay as they are, otherwise "replaced" holds the new ones.
bool texture_detail_replace(ID3D11DeviceContext* context, UINT count, ID3D11SamplerState* const* samplers,
                            ID3D11SamplerState** replaced);
