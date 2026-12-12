// Moves the game's camera by a tiny, invisible amount in every frame ("jitter").
//
// DLSS and DLAA build a sharp picture out of several frames. That only works if every frame
// looks at slightly different points, so the camera is shifted by less than a pixel, in a
// different direction each time. DLSS is told about the shift and takes it out again.
#pragma once
#include "common.h"
#include "matrix.h"

struct Jitter
{
    float x = 0;  // in pixels, between -0.5 and 0.5
    float y = 0;
};

// render_size: what the game draws. output_size: what DLSS makes of it.
void camera_set_sizes(Size render_size, Size output_size);

Jitter camera_jitter();               // the shift of the frame being drawn
bool camera_was_shifted();            // did the game send a camera that we could shift?
void camera_next_frame();             // chooses the next shift
void camera_forget_frame();           // this frame isn't used for DLSS

// The game sends its cameras to the graphics card in "constant buffers", small blocks of
// numbers. These two are called for each of them, just before it is sent.
bool camera_wants_buffer(UINT size_in_bytes);
void camera_edit_buffer(float* numbers, UINT size_in_bytes);

const UINT LARGEST_CAMERA_BUFFER = 1664;  // bytes

// The camera that drew the world in the last frame, without our shift. For frame generation.
struct CameraView
{
    Matrix projection;                // from the camera's point of view to the screen
    Matrix view_projection;           // from the world to the screen; the camera is at 0,0,0
    Matrix previous_view_projection;  // the same for the frame before
    double position[3] = {};
    double previous_position[3] = {};
};
bool camera_take_main_view(CameraView& view);  // false = no camera was seen in this frame
