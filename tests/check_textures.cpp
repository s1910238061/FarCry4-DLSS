// Every texture exists in several sizes. This check uses a texture whose sizes contain only
// their own number (0 = the largest), so the picture shows which one the graphics card picked.
#include "checks.h"
#include "game.h"

#include <math.h>
#include <stdio.h>
#include <vector>

static const UINT SIZES = 9, LARGEST = 256;
static const Size SMALL_TARGET = { 16, 16 };

static ComPtr<ID3D11ShaderResourceView> create_numbered_texture()
{
    const CD3D11_TEXTURE2D_DESC description(DXGI_FORMAT_R32_FLOAT, LARGEST, LARGEST, 1, SIZES, D3D11_BIND_SHADER_RESOURCE);
    ComPtr<ID3D11Texture2D> texture;
    game_device()->CreateTexture2D(&description, nullptr, &texture);
    for (UINT i = 0; i < SIZES; ++i)
    {
        const UINT width = LARGEST >> i;
        const std::vector<float> numbers((size_t)width * width, (float)i);
        game_context()->UpdateSubresource(texture.Get(), i, nullptr, numbers.data(), width * sizeof(float), 0);
    }
    ComPtr<ID3D11ShaderResourceView> view;
    game_device()->CreateShaderResourceView(texture.Get(), nullptr, &view);
    return view;
}

static ComPtr<ID3D11SamplerState> create_sampler(D3D11_TEXTURE_ADDRESS_MODE address)
{
    CD3D11_SAMPLER_DESC description(D3D11_DEFAULT);
    description.AddressU = description.AddressV = address;
    ComPtr<ID3D11SamplerState> sampler;
    game_device()->CreateSamplerState(&description, &sampler);
    return sampler;
}

// Draws the texture with this sampler and returns the number in the middle.
static float picked_size(ID3D11PixelShader* shader, ID3D11ShaderResourceView* texture, ID3D11SamplerState* sampler)
{
    ID3D11DeviceContext* context = game_context();
    CD3D11_TEXTURE2D_DESC description(DXGI_FORMAT_R32_FLOAT, SMALL_TARGET.width, SMALL_TARGET.height, 1, 1, D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11Texture2D> target, readable;
    ComPtr<ID3D11RenderTargetView> output;
    game_device()->CreateTexture2D(&description, nullptr, &target);
    game_device()->CreateRenderTargetView(target.Get(), nullptr, &output);
    description.BindFlags = 0;
    description.Usage = D3D11_USAGE_STAGING;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    game_device()->CreateTexture2D(&description, nullptr, &readable);

    context->OMSetRenderTargets(1, output.GetAddressOf(), nullptr);
    context->PSSetShaderResources(1, 1, &texture);
    context->PSSetSamplers(5, 1, &sampler);
    game_draw_whole_screen(shader, SMALL_TARGET);
    context->CopyResource(readable.Get(), target.Get());

    D3D11_MAPPED_SUBRESOURCE memory;
    context->Map(readable.Get(), 0, D3D11_MAP_READ, 0, &memory);
    const float number = ((const float*)((const BYTE*)memory.pData + 8 * memory.RowPitch))[8];
    context->Unmap(readable.Get(), 0);
    return number;
}

static bool is_size(const char* when, const char* what, float picked, double expected)
{
    const bool correct = fabs(picked - expected) < 0.05;
    printf("   %-16s %-10s size %.2f (want %.2f)%s\n", when, what, picked, expected, correct ? "" : "  WRONG");
    return correct;
}

bool check_textures(double expected_size)
{
    const double NORMAL_SIZE = 3;  // ShowTextureSize skips 8 pixels at a time, and 2 * 2 * 2 = 8
    ComPtr<ID3D11PixelShader> shader = game_compile_pixel_shader("ShowTextureSize");
    ComPtr<ID3D11ShaderResourceView> texture = create_numbered_texture();
    ComPtr<ID3D11SamplerState> for_surfaces = create_sampler(D3D11_TEXTURE_ADDRESS_WRAP);
    ComPtr<ID3D11SamplerState> for_effects = create_sampler(D3D11_TEXTURE_ADDRESS_CLAMP);
    game_run_frames(30);

    // The mod changes the size while the scene is drawn, and only for surfaces.
    const float scene_surface = picked_size(shader.Get(), texture.Get(), for_surfaces.Get());
    const float scene_effect = picked_size(shader.Get(), texture.Get(), for_effects.Get());
    game_draw_frame(scene_camera(0, game_render_size()));
    const float later_surface = picked_size(shader.Get(), texture.Get(), for_surfaces.Get());
    game_show();

    bool correct = is_size("in the scene", "surface", scene_surface, expected_size);
    correct &= is_size("in the scene", "effect", scene_effect, NORMAL_SIZE);
    correct &= is_size("after the scene", "surface", later_surface, NORMAL_SIZE);
    return correct;
}
