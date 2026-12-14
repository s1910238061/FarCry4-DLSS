// The heartbeat of the mod. "Present" is the DirectX function that a game calls when a frame
// is finished and should be shown. We take its place and do our work once per frame.
#pragma once
#include <dxgi.h>

// Call this early, before the game prepares the picture of its window.
void present_hook_install();

// Waits until the game is ready and then lets the mod begin. This takes a while, so call it on a
// thread of its own.
void present_hook_start();

// From now on the mod also notices when this swap chain shows a picture.
void present_hook_attach(IDXGISwapChain* swap_chain);
