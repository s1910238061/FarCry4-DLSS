// Corrects a mistake in the game: its fur reports a wrong movement.
//
// Fur that is not simulated consists of many copies of the animal's skin, each a little
// larger than the one below. To tell how far such a layer has moved, the game compares its
// place now with the place of the *bare skin* in the last frame. So the outer layers seem to
// move by up to their whole distance from the skin, even when the animal stands still. DLSS
// then looks for the old picture of the fur in the wrong place, and the fur flickers.
//
// The calculation is part of two of the game's shaders. This changes them while the game
// creates them. Nothing on the disk is changed.
#pragma once

// Must be called before the game creates its shaders, so as early as possible.
void fur_motion_install();
