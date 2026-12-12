// Frame generation: NVIDIA's AI adds one or two pictures between the game's real frames.
//
// This uses NVIDIA's "Streamline" library from the folder "framegen" next to the mod. The
// player has to put it there; without it, everything else still works.
//
// It only works with DirectX 12, so dx12_presenter.cpp shows the game's frames that way.
#pragma once
#include "camera.h"
#include "upscaler.h"

#include <d3d12.h>
#include <dxgi1_6.h>

enum class FrameGenerationStatus { Dx12Off, Fullscreen, FilesMissing, Unsupported, Failed, Ready };
FrameGenerationStatus frame_generation_status();
void frame_generation_set_status(FrameGenerationStatus status);

int frame_generation_most();          // how many pictures it can add per real frame
bool frame_generation_is_running();   // is it adding pictures right now?
bool frame_generation_files_exist();

// ---- Starting, in this order. If one step fails, go on without frame generation. ----

bool frame_generation_load(IDXGIAdapter* graphics_card);

// Streamline gives us stand-ins for two DirectX objects. What is created through them
// passes through Streamline, so that it can add its pictures.
struct StreamlineObjects
{
    ID3D12Device* queue_maker = nullptr;
    IDXGIFactory5* swap_chain_maker = nullptr;
};
bool frame_generation_wrap(ID3D12Device* device, IDXGIFactory5* factory, StreamlineObjects& wrapped);

// Returns the real swap chain behind Streamline's stand-in.
IDXGISwapChain3* frame_generation_real_swap_chain(IDXGISwapChain3* stand_in);
bool frame_generation_start();

// ---- In every frame ----

// Everything that frame generation wants to know about a frame.
struct GenerationInput
{
    UpscaledFrame frame;
    CameraView camera;
    ID3D12Resource* depth = nullptr;
    ID3D12Resource* motion = nullptr;
    ID3D12Resource* picture_without_interface = nullptr;  // may be null
};

// input: null if the frame has no 3D scene.
// Returns how many pictures will be added to this frame; 0 = none.
int frame_generation_prepare(ID3D12GraphicsCommandList* commands, const GenerationInput* input);

void frame_generation_before_present();
void frame_generation_after_present();
void frame_generation_begin_frame();   // the game starts with its next frame
void frame_generation_pause();         // needed before the size of the window changes
