// The heartbeat of the mod. "Present" is the DirectX function that a game calls when a frame
// is finished and should be shown. We take its place and do our work once per frame.
#pragma once
#include <dxgi.h>

// Waits for the game's window first and then watches over the hook, so it never returns. Call it
// on a thread of its own.
void present_hook_install();

// From now on the mod also notices when this swap chain shows a picture.
void present_hook_attach(IDXGISwapChain* swap_chain);
