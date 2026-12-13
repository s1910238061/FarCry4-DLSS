// Runs NVIDIA's DLSS and DLAA. They are the same AI: DLSS enlarges a small picture, DLAA
// gets a picture that already has the full size and only smooths its edges.
#pragma once
#include "camera.h"
#include "common.h"
#include "settings.h"

// ---- Quality levels of DLSS ----

const int QUALITY_LEVELS = 4;
const char* quality_name(int quality);
float quality_scale(int quality);                          // 0.5 = half the width and half the height
Size quality_render_size(int quality, Size output_size);

// ---- State ----

enum class UpscalerStatus { Waiting, Running, Failed, FileMissing, BlockedByDxvk };
UpscalerStatus upscaler_status();

bool upscaler_has_failed();
bool upscaler_is_wanted();    // switched on by the player, and it has not failed
bool upscaler_is_active();    // the frame being drawn will go through it

void choose_mode(Mode mode);
void toggle_mode();           // between "Off" and whatever was on last

// How long the graphics card needs for it, 0 = not known. Only measured while switched on.
void upscaler_measure(bool on);
float upscaler_gpu_time();

// ---- Work, in the order of a frame ----

// The game draws how far every pixel moved. Called with that texture.
void upscaler_remember_motion(ID3D11RenderTargetView* motion_target);

// DLAA: improves the scene. The result goes into "target", which may be the same texture as
// "color". The two camera matrices can be null. Returns false if nothing was done.
bool upscaler_run_dlaa(ID3D11DeviceContext* context, ID3D11RenderTargetView* target, ID3D11ShaderResourceView* color,
                       ID3D11ShaderResourceView* depth, const float* camera = nullptr, const float* previous_camera = nullptr);

// DLSS needs two steps. After the scene is drawn, its depth and motion are copied:
bool upscaler_keep_scene(ID3D11DeviceContext* context, ID3D11ShaderResourceView* color, ID3D11ShaderResourceView* depth,
                         Size render_size, Size output_size);
// ... and when the game has finished its small picture, DLSS writes the large one:
void upscaler_run_dlss(ID3D11Texture2D* small_picture, ID3D11Texture2D* large_picture);

void upscaler_end_frame();

// ---- For frame generation ----

struct UpscaledFrame
{
    ID3D11Texture2D* depth = nullptr;
    ID3D11Texture2D* motion = nullptr;
    ID3D11Texture2D* result = nullptr;
    Size render_size;       // of depth and motion
    Size output_size;       // of the result
    Jitter jitter;
    bool used_dlss = false;         // false = DLAA
    bool history_is_broken = false; // the last frame has nothing to do with this one
};
bool upscaler_take_frame(UpscaledFrame& frame);  // false = it did not run in this frame


// A texture that belongs to the mod, readable and writable by our shaders.
struct OwnTexture
{
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> input;
    ComPtr<ID3D11UnorderedAccessView> output;

    bool create(ID3D11Device* device, DXGI_FORMAT format, Size size);
};
