// Limits the frame rate, and shows the frames at even intervals.
#pragma once

// Waits until it is time for the next frame. Called right before a frame is shown.
// pictures: how many pictures will be shown for this frame; more than 1 with frame generation.
void frame_limiter_wait(int pictures);
