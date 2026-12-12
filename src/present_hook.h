// The heartbeat of the mod. "Present" is the DirectX function that a game calls when a frame
// is finished and should be shown. We take its place and do our work once per frame.
#pragma once

// Waits for the game's window first, so call it on a thread of its own.
void present_hook_install();
