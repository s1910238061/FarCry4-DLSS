// Keeps the ground sharp when the game draws at a lower resolution.
//
// This does the same as texture_detail.h, but for the ground. The ground is one huge texture,
// far too large for the memory. The game paints the parts that are visible, in the sizes
// ("mipmaps") that are needed. The shaders of the ground choose the size on their own, so the
// setting that texture_detail.h changes has no effect there. With DLSS they choose a size that
// is too small, and because every size is painted separately, tracks in the mud even disappear.
//
// This adds one instruction to these shaders, while the game creates them. Nothing on the disk
// is changed.
#pragma once
#include "common.h"

// Must be called before the game creates its shaders, so as early as possible.
void ground_detail_install();

// scale: the resolution of the scene compared to the screen. 0.5 = half the width and half the
// height, 1 = leave the ground as it is.
void ground_detail_set(ID3D11DeviceContext* context, float scale);

// Our number for the shaders is easily lost when the game clears its settings, so this is
// called often.
void ground_detail_keep(ID3D11DeviceContext* context);
