// DirectX remembers what was set last, and the game relies on it. This check sets as much as
// possible, lets the mod do its work and looks whether anything is different afterwards.
#include "checks.h"
#include "game.h"

#include <stdio.h>
#include <string.h>
#include <vector>

static const UINT CONSTANTS = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
static const UINT TEXTURES = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
static const UINT SAMPLERS = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;

struct State
{
    std::vector<void*> objects;
    std::vector<BYTE> numbers;

    // DirectX counts who uses an object. We only compare the addresses, so give it back at once.
    void add(IUnknown* object)
    {
        objects.push_back(object);
        if (object) object->Release();
    }
    template <class T, UINT COUNT> void add_all(T* (&list)[COUNT])
    {
        for (T* object : list) add(object);
    }
    template <class T> void add_number(const T& number)
    {
        numbers.insert(numbers.end(), (const BYTE*)&number, (const BYTE*)&number + sizeof number);
    }
};

// All six shader steps have the same functions, only the first two letters differ.
#define READ_STEP(XX, SHADER)                                          \
    {                                                                  \
        SHADER* shader = nullptr;                                      \
        ID3D11Buffer* constants[CONSTANTS] = {};                       \
        ID3D11ShaderResourceView* textures[TEXTURES] = {};             \
        ID3D11SamplerState* samplers[SAMPLERS] = {};                   \
        context->XX##GetShader(&shader, nullptr, nullptr);             \
        context->XX##GetConstantBuffers(0, CONSTANTS, constants);      \
        context->XX##GetShaderResources(0, TEXTURES, textures);        \
        context->XX##GetSamplers(0, SAMPLERS, samplers);               \
        state.add(shader);                                             \
        state.add_all(constants);                                      \
        state.add_all(textures);                                       \
        state.add_all(samplers);                                       \
    }

static State read_state(ID3D11DeviceContext* context)
{
    State state;
    READ_STEP(VS, ID3D11VertexShader)
    READ_STEP(HS, ID3D11HullShader)
    READ_STEP(DS, ID3D11DomainShader)
    READ_STEP(GS, ID3D11GeometryShader)
    READ_STEP(PS, ID3D11PixelShader)
    READ_STEP(CS, ID3D11ComputeShader)

    ID3D11UnorderedAccessView* outputs[D3D11_PS_CS_UAV_REGISTER_COUNT] = {};
    context->CSGetUnorderedAccessViews(0, ARRAYSIZE(outputs), outputs);
    state.add_all(outputs);

    ID3D11InputLayout* layout = nullptr;
    ID3D11Buffer* index_buffer = nullptr;
    DXGI_FORMAT index_format;
    UINT index_offset;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    context->IAGetInputLayout(&layout);
    context->IAGetIndexBuffer(&index_buffer, &index_format, &index_offset);
    context->IAGetPrimitiveTopology(&topology);
    state.add(layout);
    state.add(index_buffer);
    state.add_number(index_format);
    state.add_number(index_offset);
    state.add_number(topology);

    ID3D11RasterizerState* surfaces = nullptr;
    ID3D11BlendState* blend = nullptr;
    ID3D11DepthStencilState* depth = nullptr;
    float blend_factor[4];
    UINT blend_mask, stencil;
    context->RSGetState(&surfaces);
    context->OMGetBlendState(&blend, blend_factor, &blend_mask);
    context->OMGetDepthStencilState(&depth, &stencil);
    state.add(surfaces);
    state.add(blend);
    state.add(depth);
    state.add_number(blend_factor);
    state.add_number(blend_mask);
    state.add_number(stencil);

    const UINT MOST = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    UINT viewport_count = MOST, rectangle_count = MOST;
    D3D11_VIEWPORT viewports[MOST] = {};
    D3D11_RECT rectangles[MOST] = {};
    context->RSGetViewports(&viewport_count, viewports);
    context->RSGetScissorRects(&rectangle_count, rectangles);
    state.add_number(viewport_count);
    state.add_number(viewports);
    state.add_number(rectangle_count);
    state.add_number(rectangles);
    return state;
}

// Things to set. What they contain doesn't matter.
struct Fillers
{
    ComPtr<ID3D11Buffer> constants, index_buffer;
    ComPtr<ID3D11ShaderResourceView> texture;
    ComPtr<ID3D11UnorderedAccessView> output;
    ComPtr<ID3D11SamplerState> sampler;
};

static Fillers create_fillers()
{
    ID3D11Device* device = game_device();
    Fillers fillers;
    fillers.constants = game_create_buffer(64);

    const CD3D11_BUFFER_DESC index_buffer(64, D3D11_BIND_INDEX_BUFFER);
    device->CreateBuffer(&index_buffer, nullptr, &fillers.index_buffer);

    const CD3D11_TEXTURE2D_DESC description(DXGI_FORMAT_R8G8B8A8_UNORM, 16, 16, 1, 1, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS);
    ComPtr<ID3D11Texture2D> for_reading, for_writing;
    device->CreateTexture2D(&description, nullptr, &for_reading);
    device->CreateTexture2D(&description, nullptr, &for_writing);
    device->CreateShaderResourceView(for_reading.Get(), nullptr, &fillers.texture);
    device->CreateUnorderedAccessView(for_writing.Get(), nullptr, &fillers.output);

    const CD3D11_SAMPLER_DESC sampler(D3D11_DEFAULT);
    device->CreateSamplerState(&sampler, &fillers.sampler);
    return fillers;
}

static void fill_state(ID3D11DeviceContext* context, const Fillers& fillers)
{
    ID3D11Buffer* constants[CONSTANTS];
    ID3D11ShaderResourceView* textures[TEXTURES];
    ID3D11SamplerState* samplers[SAMPLERS];
    for (auto& entry : constants) entry = fillers.constants.Get();
    for (auto& entry : textures) entry = fillers.texture.Get();
    for (auto& entry : samplers) entry = fillers.sampler.Get();

    // The last place for constants belongs to the mod, see src/ground_detail.cpp. The game never uses it.
#define FILL_STEP(XX)                                              \
    context->XX##SetConstantBuffers(0, CONSTANTS - 1, constants);  \
    context->XX##SetShaderResources(0, TEXTURES, textures);        \
    context->XX##SetSamplers(0, SAMPLERS, samplers);
    FILL_STEP(VS)
    FILL_STEP(HS)
    FILL_STEP(DS)
    FILL_STEP(GS)
    FILL_STEP(PS)
    FILL_STEP(CS)

    context->CSSetUnorderedAccessViews(1, 1, fillers.output.GetAddressOf(), nullptr);
    context->IASetIndexBuffer(fillers.index_buffer.Get(), DXGI_FORMAT_R16_UINT, 4);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    const D3D11_RECT rectangle = { 1, 2, 3, 4 };
    context->RSSetScissorRects(1, &rectangle);
}

// Returns how many things are different after the step.
static int count_changes(ID3D11DeviceContext* context, const Fillers& fillers, void (*step)())
{
    fill_state(context, fillers);
    const State before = read_state(context);
    step();
    const State after = read_state(context);

    int changes = 0;
    for (size_t i = 0; i < before.objects.size(); ++i) changes += before.objects[i] != after.objects[i];
    for (size_t i = 0; i < before.numbers.size(); ++i) changes += before.numbers[i] != after.numbers[i];
    return changes;
}

// RTSS (MSI Afterburner) stops working if the device also answers as DirectX 10.
static bool looks_like_directx_10()
{
    static const GUID DIRECTX_10_DEVICE = { 0x9b7e4c0f, 0x342c, 0x4106, { 0xa1, 0x9f, 0x4f, 0x27, 0x04, 0xf6, 0x89, 0xf0 } };
    ComPtr<IUnknown> found;
    return SUCCEEDED(game_device()->QueryInterface(DIRECTX_10_DEVICE, &found));
}

bool check_state()
{
    ID3D11DeviceContext* context = game_context();
    const Fillers fillers = create_fillers();
    const ViewNumbers view = scene_camera(0, game_render_size());

    // DLSS is created in the first frame, which touches much more than the later ones.
    int changes_first = 0, changes_later = 0;
    for (int frame = 0; frame < 40; ++frame)
    {
        int& changes = frame == 0 ? changes_first : changes_later;
        game_draw_scene(view);
        changes += count_changes(context, fillers, game_scene_is_finished);
        game_finish_colors();
        game_enlarge();
        changes += count_changes(context, fillers, game_start_interface);
        game_draw_interface();
        game_show();
    }
    const bool directx_10 = looks_like_directx_10();
    printf("   changes in the first frame: %d, in later frames: %d, looks like DirectX 10: %s\n", changes_first, changes_later, directx_10 ? "YES" : "no");
    return changes_first == 0 && changes_later == 0 && !directx_10;
}
