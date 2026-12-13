#include "context_state.h"

bool mod_is_drawing = false;

void clear_compute_textures(ID3D11DeviceContext* context)
{
    static ID3D11ShaderResourceView* const no_textures[32] = {};
    static ID3D11UnorderedAccessView* const no_outputs[8] = {};
    context->CSSetUnorderedAccessViews(0, 8, no_outputs, nullptr);
    context->CSSetShaderResources(0, 32, no_textures);
}

template <class T, UINT COUNT> static void release_all(T* (&objects)[COUNT])
{
    for (T* object : objects)
        if (object) object->Release();
}


// ---- Everything ----

// DirectX draws in several steps, and each step has a shader of its own. All steps have the
// same kinds of settings, only the functions have other names.
struct ShaderStep
{
    void (STDMETHODCALLTYPE ID3D11DeviceContext::*get_constants)(UINT, UINT, ID3D11Buffer**);
    void (STDMETHODCALLTYPE ID3D11DeviceContext::*set_constants)(UINT, UINT, ID3D11Buffer* const*);
    void (STDMETHODCALLTYPE ID3D11DeviceContext::*get_textures)(UINT, UINT, ID3D11ShaderResourceView**);
    void (STDMETHODCALLTYPE ID3D11DeviceContext::*set_textures)(UINT, UINT, ID3D11ShaderResourceView* const*);
    void (STDMETHODCALLTYPE ID3D11DeviceContext::*get_samplers)(UINT, UINT, ID3D11SamplerState**);
    void (STDMETHODCALLTYPE ID3D11DeviceContext::*set_samplers)(UINT, UINT, ID3D11SamplerState* const*);
};

typedef ID3D11DeviceContext Context;
static const ShaderStep SHADER_STEPS[] =
{
    { &Context::VSGetConstantBuffers, &Context::VSSetConstantBuffers, &Context::VSGetShaderResources, &Context::VSSetShaderResources, &Context::VSGetSamplers, &Context::VSSetSamplers },
    { &Context::HSGetConstantBuffers, &Context::HSSetConstantBuffers, &Context::HSGetShaderResources, &Context::HSSetShaderResources, &Context::HSGetSamplers, &Context::HSSetSamplers },
    { &Context::DSGetConstantBuffers, &Context::DSSetConstantBuffers, &Context::DSGetShaderResources, &Context::DSSetShaderResources, &Context::DSGetSamplers, &Context::DSSetSamplers },
    { &Context::GSGetConstantBuffers, &Context::GSSetConstantBuffers, &Context::GSGetShaderResources, &Context::GSSetShaderResources, &Context::GSGetSamplers, &Context::GSSetSamplers },
    { &Context::PSGetConstantBuffers, &Context::PSSetConstantBuffers, &Context::PSGetShaderResources, &Context::PSSetShaderResources, &Context::PSGetSamplers, &Context::PSSetSamplers },
    { &Context::CSGetConstantBuffers, &Context::CSSetConstantBuffers, &Context::CSGetShaderResources, &Context::CSSetShaderResources, &Context::CSGetSamplers, &Context::CSSetSamplers },
};

// What one shader uses.
struct ShaderInputs
{
    static const UINT CONSTANTS = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
    static const UINT TEXTURES = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
    static const UINT SAMPLERS = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;
    ID3D11Buffer* constants[CONSTANTS] = {};
    ID3D11ShaderResourceView* textures[TEXTURES] = {};
    ID3D11SamplerState* samplers[SAMPLERS] = {};

    void save(ID3D11DeviceContext* context, const ShaderStep& step)
    {
        (context->*step.get_constants)(0, CONSTANTS, constants);
        (context->*step.get_textures)(0, TEXTURES, textures);
        (context->*step.get_samplers)(0, SAMPLERS, samplers);
    }

    void restore(ID3D11DeviceContext* context, const ShaderStep& step)
    {
        (context->*step.set_constants)(0, CONSTANTS, constants);
        (context->*step.set_textures)(0, TEXTURES, textures);
        (context->*step.set_samplers)(0, SAMPLERS, samplers);
        release_all(constants);
        release_all(textures);
        release_all(samplers);
    }
};

// DirectX has a function that saves everything at once, SwapDeviceContextState. Don't use it:
// once its state object exists, the game looks like a DirectX 10 program to others for good.
// The overlay of RTSS (MSI Afterburner) then tries to draw with DirectX 10 and disappears.
struct DrawingState
{
    ShaderInputs inputs[ARRAYSIZE(SHADER_STEPS)];
    ComPtr<ID3D11VertexShader> vertex_shader;
    ComPtr<ID3D11HullShader> hull_shader;
    ComPtr<ID3D11DomainShader> domain_shader;
    ComPtr<ID3D11GeometryShader> geometry_shader;
    ComPtr<ID3D11PixelShader> pixel_shader;

    // The triangles
    static const UINT VERTEX_BUFFERS = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
    ID3D11Buffer* vertex_buffers[VERTEX_BUFFERS] = {};
    UINT vertex_sizes[VERTEX_BUFFERS] = {}, vertex_offsets[VERTEX_BUFFERS] = {};
    ComPtr<ID3D11Buffer> index_buffer;
    DXGI_FORMAT index_format = DXGI_FORMAT_UNKNOWN;
    UINT index_offset = 0;
    ComPtr<ID3D11InputLayout> layout;
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;

    // Buffers that receive the finished triangles ("stream output")
    ID3D11Buffer* triangle_outputs[D3D11_SO_BUFFER_SLOT_COUNT] = {};

    // Where on the screen, and how the pixels are written
    static const UINT AREAS = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT viewports[AREAS];
    D3D11_RECT scissors[AREAS];
    UINT viewport_count = AREAS, scissor_count = AREAS;
    ComPtr<ID3D11RasterizerState> rasterizer;
    ComPtr<ID3D11BlendState> blend;
    float blend_factor[4] = {};
    UINT sample_mask = 0;
    ComPtr<ID3D11DepthStencilState> depth_state;
    UINT stencil_value = 0;

    // Draw only if an earlier question to the graphics card was answered with yes
    ComPtr<ID3D11Predicate> condition;
    BOOL condition_value = FALSE;

    void save(ID3D11DeviceContext* context)
    {
        for (UINT i = 0; i < ARRAYSIZE(SHADER_STEPS); ++i) inputs[i].save(context, SHADER_STEPS[i]);
        context->VSGetShader(&vertex_shader, nullptr, nullptr);
        context->HSGetShader(&hull_shader, nullptr, nullptr);
        context->DSGetShader(&domain_shader, nullptr, nullptr);
        context->GSGetShader(&geometry_shader, nullptr, nullptr);
        context->PSGetShader(&pixel_shader, nullptr, nullptr);

        context->IAGetVertexBuffers(0, VERTEX_BUFFERS, vertex_buffers, vertex_sizes, vertex_offsets);
        context->IAGetIndexBuffer(&index_buffer, &index_format, &index_offset);
        context->IAGetInputLayout(&layout);
        context->IAGetPrimitiveTopology(&topology);
        context->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT, triangle_outputs);

        context->RSGetViewports(&viewport_count, viewports);
        context->RSGetScissorRects(&scissor_count, scissors);
        context->RSGetState(&rasterizer);
        context->OMGetBlendState(&blend, blend_factor, &sample_mask);
        context->OMGetDepthStencilState(&depth_state, &stencil_value);
        context->GetPredication(&condition, &condition_value);
    }

    void restore(ID3D11DeviceContext* context)
    {
        for (UINT i = 0; i < ARRAYSIZE(SHADER_STEPS); ++i) inputs[i].restore(context, SHADER_STEPS[i]);
        context->VSSetShader(vertex_shader.Get(), nullptr, 0);
        context->HSSetShader(hull_shader.Get(), nullptr, 0);
        context->DSSetShader(domain_shader.Get(), nullptr, 0);
        context->GSSetShader(geometry_shader.Get(), nullptr, 0);
        context->PSSetShader(pixel_shader.Get(), nullptr, 0);

        context->IASetVertexBuffers(0, VERTEX_BUFFERS, vertex_buffers, vertex_sizes, vertex_offsets);
        context->IASetIndexBuffer(index_buffer.Get(), index_format, index_offset);
        context->IASetInputLayout(layout.Get());
        context->IASetPrimitiveTopology(topology);
        const UINT end = ~0u;  // go on where the last triangle ended
        const UINT keep_positions[D3D11_SO_BUFFER_SLOT_COUNT] = { end, end, end, end };
        context->SOSetTargets(D3D11_SO_BUFFER_SLOT_COUNT, triangle_outputs, keep_positions);
        release_all(vertex_buffers);
        release_all(triangle_outputs);

        context->RSSetViewports(viewport_count, viewports);
        context->RSSetScissorRects(scissor_count, scissors);
        context->RSSetState(rasterizer.Get());
        context->OMSetBlendState(blend.Get(), blend_factor, sample_mask);
        context->OMSetDepthStencilState(depth_state.Get(), stencil_value);
        context->SetPredication(condition.Get(), condition_value);
    }
};


// ---- Saving and restoring ----

SavedState::SavedState(ID3D11DeviceContext1* context, SaveWhat what) : context(context)
{
    mod_is_drawing = true;
    if (what == SaveWhat::Everything)
    {
        drawing = std::make_unique<DrawingState>();
        drawing->save(context);
    }
    save_compute_and_targets();  // also takes them off, so it has to come last
    if (drawing) context->ClearState();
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

SavedState::~SavedState()
{
    if (drawing) context->ClearState();
    restore_compute_and_targets();
    if (drawing) drawing->restore(context);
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
