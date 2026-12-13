#include "texture_detail.h"
#include "log.h"
#include "upscaler.h"

#include <math.h>
#include <unordered_map>

// The levels of detail are the quality levels of DLSS and one more, FULL_RESOLUTION.
static const int DETAIL_LEVELS = QUALITY_LEVELS + 1;
static_assert(FULL_RESOLUTION == QUALITY_LEVELS, "must be the last level");

// A sampler of the game and our sharper copies, one for each level of detail.
struct SamplerVersions
{
    ID3D11SamplerState* original = nullptr;
    ID3D11SamplerState* sharper[DETAIL_LEVELS] = {};
};

// Finds the versions by any of them, so a copy that is already set is recognised as well.
// Nothing in here is ever released, so an address always belongs to the same sampler.
static std::unordered_map<ID3D11SamplerState*, SamplerVersions>& known_samplers = *new std::unordered_map<ID3D11SamplerState*, SamplerVersions>;
static const size_t MOST_SAMPLERS = 700;

static int current_detail = NORMAL_DETAIL;

// Only samplers for the surfaces of objects should be changed. They blend between the sizes
// of a texture and repeat it. Others are used for shadows and for effects.
static bool is_for_surfaces(const D3D11_SAMPLER_DESC& sampler)
{
    const bool special = sampler.Filter >= 0x80;           // shadow comparison, minimum, maximum
    const bool blends_sizes = (sampler.Filter & 1) != 0;
    const bool uses_sizes = sampler.MaxLOD >= 1 && sampler.MinLOD < sampler.MaxLOD;
    if (special || !blends_sizes || !uses_sizes) return false;

    return sampler.Filter == D3D11_FILTER_ANISOTROPIC || sampler.AddressU == D3D11_TEXTURE_ADDRESS_WRAP ||
           sampler.AddressU == D3D11_TEXTURE_ADDRESS_MIRROR;
}

static SamplerVersions create_versions(ID3D11DeviceContext* context, ID3D11SamplerState* original)
{
    original->AddRef();
    SamplerVersions versions;
    versions.original = original;
    for (auto*& sharper : versions.sharper) sharper = original;

    D3D11_SAMPLER_DESC description;
    original->GetDesc(&description);
    if (!is_for_surfaces(description)) return versions;

    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);

    // Anisotropic filtering keeps surfaces sharp that you see at a flat angle, like a road. The
    // game never uses more than 8x. Leave the ones that don't repeat their texture: they read
    // small pieces out of a large picture, and 16x could reach into the piece next to it.
    if (description.Filter == D3D11_FILTER_ANISOTROPIC && description.AddressU != D3D11_TEXTURE_ADDRESS_CLAMP)
        description.MaxAnisotropy = D3D11_REQ_MAXANISOTROPY;  // 16

    const float own_bias = description.MipLODBias;
    for (int detail = 0; detail < DETAIL_LEVELS; ++detail)
    {
        const float scale = detail == FULL_RESOLUTION ? 1.0f : quality_scale(detail);
        // Half the resolution means one size larger, and so on. The tiny extra number makes
        // sure that DirectX creates a new object instead of returning one of the game's.
        description.MipLODBias = own_bias + log2f(scale) - 0.0007f;
        ID3D11SamplerState* created = nullptr;
        if (description.MipLODBias >= -16 && SUCCEEDED(device->CreateSamplerState(&description, &created)))
            versions.sharper[detail] = created;
    }
    return versions;
}

static ID3D11SamplerState* current_version(ID3D11DeviceContext* context, ID3D11SamplerState* sampler)
{
    if (!sampler) return nullptr;

    auto found = known_samplers.find(sampler);
    if (found == known_samplers.end())
    {
        if (known_samplers.size() > MOST_SAMPLERS) return sampler;
        const SamplerVersions versions = create_versions(context, sampler);
        for (ID3D11SamplerState* sharper : versions.sharper) known_samplers[sharper] = versions;
        found = known_samplers.insert_or_assign(sampler, versions).first;
    }
    const SamplerVersions& versions = found->second;
    return current_detail == NORMAL_DETAIL ? versions.original : versions.sharper[current_detail];
}

bool texture_detail_replace(ID3D11DeviceContext* context, UINT count, ID3D11SamplerState* const* samplers, ID3D11SamplerState** replaced)
{
    if (current_detail == NORMAL_DETAIL) return false;
    for (UINT i = 0; i < count; ++i) replaced[i] = current_version(context, samplers[i]);
    return true;
}

void texture_detail_set(ID3D11DeviceContext* context, int detail)
{
    if (detail == current_detail || !context) return;

    // Also change the samplers that are already set.
    const UINT COUNT = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;
    ID3D11SamplerState* before[COUNT] = {};
    ID3D11SamplerState* after[COUNT];
    context->PSGetSamplers(0, COUNT, before);
    current_detail = detail;
    for (UINT i = 0; i < COUNT; ++i) after[i] = current_version(context, before[i]);
    context->PSSetSamplers(0, COUNT, after);

    for (ID3D11SamplerState* sampler : before)
        if (sampler) sampler->Release();
}
