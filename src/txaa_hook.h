// Takes over when the game uses its own TXAA anti-aliasing.
#pragma once

// Returns false if the mod should not run at all: this is not Far Cry 4, or an older
// version of the mod is installed. Waits until the game has loaded its files.
bool txaa_hook_install();
