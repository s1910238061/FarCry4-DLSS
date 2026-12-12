// DirectX 11 remembers what was set last: which shader, which textures, where to draw. The
// game relies on that. So whenever the mod does its own work in the middle of a frame, it
// has to put everything back afterwards.
#pragma once
#include "common.h"

// True while the mod itself is using the graphics card. Our hooks then ignore the calls,
// because they are our own and not the game's.
extern bool mod_is_drawing;

// Saves the game's state when it is created and restores it when it goes out of scope.
class SavedState
{
public:
    // Without own_state it saves only what the mod changes itself: compute shaders and
    // drawing targets. This is the fast way, for every frame.
    //
    // With own_state it saves everything, by switching to that separate state. It is slower,
    // but needed when NVIDIA's library creates something: we can't know what it touches.
    explicit SavedState(ID3D11DeviceContext1* context, ID3DDeviceContextState* own_state = nullptr);

    ~SavedState();

    SavedState(const SavedState&) = delete;
    SavedState& operator=(const SavedState&) = delete;

private:
    void save_compute_and_targets();
    void restore_compute_and_targets();

    ID3D11DeviceContext1* context;
    ComPtr<ID3DDeviceContextState> whole_state;

    static const UINT CONSTANTS = 14, TEXTURES = 32, SAMPLERS = 16, OUTPUTS = 8, TARGETS = 8;
    ComPtr<ID3D11ComputeShader> shader;
    ID3D11Buffer* constants[CONSTANTS] = {};
    ID3D11ShaderResourceView* textures[TEXTURES] = {};
    ID3D11SamplerState* samplers[SAMPLERS] = {};
    ID3D11UnorderedAccessView* outputs[OUTPUTS] = {};
    ID3D11RenderTargetView* targets[TARGETS] = {};
    ID3D11UnorderedAccessView* target_outputs[TARGETS] = {};
    ComPtr<ID3D11DepthStencilView> depth;
    UINT first_target_output = 0;
};

// Takes our textures off the compute shader. A texture can't be read while it is still
// set as an output somewhere.
void clear_compute_textures(ID3D11DeviceContext* context);
