#include "context_state.h"

bool mod_is_drawing = false;

void clear_compute_textures(ID3D11DeviceContext* context)
{
    static ID3D11ShaderResourceView* const no_textures[32] = {};
    static ID3D11UnorderedAccessView* const no_outputs[8] = {};
    context->CSSetUnorderedAccessViews(0, 8, no_outputs, nullptr);
    context->CSSetShaderResources(0, 32, no_textures);
}

SavedState::SavedState(ID3D11DeviceContext1* context, ID3DDeviceContextState* own_state) : context(context)
{
    mod_is_drawing = true;
    if (own_state) context->SwapDeviceContextState(own_state, &whole_state);
    else save_compute_and_targets();
}

void SavedState::save_compute_and_targets()
{
    context->CSGetShader(&shader, nullptr, nullptr);
    context->CSGetConstantBuffers(0, CONSTANTS, constants);
    context->CSGetShaderResources(0, TEXTURES, textures);
    context->CSGetSamplers(0, SAMPLERS, samplers);
    context->CSGetUnorderedAccessViews(0, OUTPUTS, outputs);

    // Drawing targets and "unordered access" outputs share the same eight places: targets
    // come first, outputs use the places after the last target.
    context->OMGetRenderTargets(TARGETS, targets, &depth);
    for (UINT i = 0; i < TARGETS; ++i)
        if (targets[i]) first_target_output = i + 1;
    if (first_target_output < TARGETS)
        context->OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, first_target_output,
                                                           TARGETS - first_target_output, target_outputs);

    context->OMSetRenderTargets(0, nullptr, nullptr);
    clear_compute_textures(context);
}

template <class T, UINT COUNT> static void release_all(T* (&objects)[COUNT])
{
    for (T* object : objects)
        if (object) object->Release();
}

SavedState::~SavedState()
{
    if (whole_state)
    {
        ComPtr<ID3DDeviceContextState> ours;
        context->ClearState();
        context->SwapDeviceContextState(whole_state.Get(), &ours);
        // After a switch, DirectX uses temporary functions until the next Flush. Flush now,
        // so that our hooks can be put back onto the real ones (see context_hooks.cpp).
        context->Flush();
    }
    else restore_compute_and_targets();
    mod_is_drawing = false;
}

void SavedState::restore_compute_and_targets()
{
    clear_compute_textures(context);

    const UINT keep = ~0u;  // keep the hidden counters of the outputs as they are
    const UINT keep_counters[OUTPUTS] = { keep, keep, keep, keep, keep, keep, keep, keep };

    context->CSSetShader(shader.Get(), nullptr, 0);
    context->CSSetConstantBuffers(0, CONSTANTS, constants);
    context->CSSetSamplers(0, SAMPLERS, samplers);
    context->CSSetUnorderedAccessViews(0, OUTPUTS, outputs, keep_counters);
    context->CSSetShaderResources(0, TEXTURES, textures);

    bool has_target_outputs = false;
    for (auto* output : target_outputs) has_target_outputs |= output != nullptr;
    if (has_target_outputs)
        context->OMSetRenderTargetsAndUnorderedAccessViews(first_target_output, targets, depth.Get(), first_target_output,
                                                           TARGETS - first_target_output, target_outputs, keep_counters);
    else
        context->OMSetRenderTargets(TARGETS, targets, depth.Get());

    release_all(constants);
    release_all(textures);
    release_all(samplers);
    release_all(outputs);
    release_all(targets);
    release_all(target_outputs);
}
