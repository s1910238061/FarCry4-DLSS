#include "game.h"
#include "checks.h"

#include <d3dcompiler.h>
#include <share.h>
#include <stdio.h>
#include <string.h>

// A texture with everything that can be done with it. The views are null if they aren't needed.
struct Target
{
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> output;
    ComPtr<ID3D11ShaderResourceView> input;
    ComPtr<ID3D11DepthStencilView> depth;
};

struct Game
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> swap_chain;
    Size render_size;

    // What the game draws into. The formats are the ones of Far Cry 4.
    Target scene, scene_depth, unused[3], motion;
    Target depth_copy;
    Target small_picture, small_picture_extra;
    Target large_picture, interface_depth;  // the large picture is the one of the window

    ComPtr<ID3D11VertexShader> point_shader, whole_screen_shader;
    ComPtr<ID3D11PixelShader> surface_shader, colors_shader, enlarge_shader, add_shader;
    ComPtr<ID3D11Buffer> view_buffer, hidden_view_buffer, enlarge_buffer;
    ComPtr<ID3D11DepthStencilState> nearest_is_visible, no_depth;
    ComPtr<ID3D11RasterizerState> all_sides;
    ComPtr<ID3D11BlendState> add_up;
    ComPtr<ID3D11SamplerState> soft_sampler;
};
static Game& game = *new Game;  // never deleted, see src/common.h

// Stands for the settings in the game's memory, see src/low_resolution.cpp.
static int video_settings[64];
static int* video_settings_address = video_settings;
enum { WINDOW_WIDTH = 0x20 / 4, WINDOW_HEIGHT, LOW_RESOLUTION = 0x60 / 4, LOW_WIDTH, LOW_HEIGHT };

static const D3D11_RECT INTERFACE_BOX = { (LONG)WINDOW_SIZE.width - 200, (LONG)WINDOW_SIZE.height - 100,
                                          (LONG)WINDOW_SIZE.width - 100, (LONG)WINDOW_SIZE.height - 50 };

ID3D11Device* game_device() { return game.device.Get(); }
ID3D11DeviceContext* game_context() { return game.context.Get(); }
IDXGISwapChain* game_swap_chain() { return game.swap_chain.Get(); }
Size game_render_size() { return game.render_size; }
bool game_low_resolution_is_on() { return video_settings[LOW_RESOLUTION] != 0; }

// A test makes no sense if something can't be created, so just stop.
static void must_work(HRESULT result, const char* what)
{
    if (SUCCEEDED(result)) return;
    printf("%s failed: %08lx\n", what, result);
    ExitProcess(2);
}


// ---- Creating ----

static ComPtr<ID3DBlob> compile(const char* function, const char* kind)
{
    ComPtr<ID3DBlob> program, errors;
    const HRESULT result = D3DCompile(SCENE_SHADERS, strlen(SCENE_SHADERS), nullptr, nullptr, nullptr, function, kind, 0, 0, &program, &errors);
    if (FAILED(result) && errors) printf("%s\n", (const char*)errors->GetBufferPointer());
    must_work(result, function);
    return program;
}

static ComPtr<ID3D11VertexShader> compile_vertex_shader(const char* function)
{
    ComPtr<ID3DBlob> program = compile(function, "vs_5_0");
    ComPtr<ID3D11VertexShader> shader;
    must_work(game.device->CreateVertexShader(program->GetBufferPointer(), program->GetBufferSize(), nullptr, &shader), function);
    return shader;
}

ComPtr<ID3D11PixelShader> game_compile_pixel_shader(const char* function)
{
    ComPtr<ID3DBlob> program = compile(function, "ps_5_0");
    ComPtr<ID3D11PixelShader> shader;
    must_work(game.device->CreatePixelShader(program->GetBufferPointer(), program->GetBufferSize(), nullptr, &shader), function);
    return shader;
}

ComPtr<ID3D11Buffer> game_create_buffer(UINT size)
{
    const CD3D11_BUFFER_DESC description(size, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE);
    ComPtr<ID3D11Buffer> buffer;
    must_work(game.device->CreateBuffer(&description, nullptr, &buffer), "buffer");
    return buffer;
}

// The game creates most textures without a fixed format ("typeless") and chooses it in the view.
static Target create_target(Size size, DXGI_FORMAT texture_format, DXGI_FORMAT view_format)
{
    const CD3D11_TEXTURE2D_DESC description(texture_format, size.width, size.height, 1, 1, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
    const CD3D11_RENDER_TARGET_VIEW_DESC output(D3D11_RTV_DIMENSION_TEXTURE2D, view_format);
    const CD3D11_SHADER_RESOURCE_VIEW_DESC input(D3D11_SRV_DIMENSION_TEXTURE2D, view_format, 0, 1);
    Target target;
    must_work(game.device->CreateTexture2D(&description, nullptr, &target.texture), "texture");
    must_work(game.device->CreateRenderTargetView(target.texture.Get(), &output, &target.output), "output");
    must_work(game.device->CreateShaderResourceView(target.texture.Get(), &input, &target.input), "input");
    return target;
}

static Target create_depth(Size size, DXGI_FORMAT texture_format, DXGI_FORMAT view_format, UINT extra_use = 0)
{
    const CD3D11_TEXTURE2D_DESC description(texture_format, size.width, size.height, 1, 1, D3D11_BIND_DEPTH_STENCIL | extra_use);
    const CD3D11_DEPTH_STENCIL_VIEW_DESC view(D3D11_DSV_DIMENSION_TEXTURE2D, view_format);
    Target target;
    must_work(game.device->CreateTexture2D(&description, nullptr, &target.texture), "depth texture");
    must_work(game.device->CreateDepthStencilView(target.texture.Get(), &view, &target.depth), "depth");
    return target;
}

static void create_targets()
{
    const Size size = game.render_size;
    game.scene = create_target(size, DXGI_FORMAT_R16G16B16A16_TYPELESS, DXGI_FORMAT_R16G16B16A16_FLOAT);
    game.scene_depth = create_depth(size, DXGI_FORMAT_R32G8X24_TYPELESS, DXGI_FORMAT_D32_FLOAT_S8X24_UINT, D3D11_BIND_SHADER_RESOURCE);
    for (Target& target : game.unused) target = create_target(size, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM);
    game.motion = create_target(size, DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_FLOAT);
    game.depth_copy = create_target(size, DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT);
    game.small_picture = create_target(size, DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM);
    game.small_picture_extra = create_target(size, DXGI_FORMAT_R8_TYPELESS, DXGI_FORMAT_R8_UNORM);
    game.interface_depth = create_depth(WINDOW_SIZE, DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_D24_UNORM_S8_UINT);
}

static void create_states()
{
    CD3D11_DEPTH_STENCIL_DESC depth(D3D11_DEFAULT);
    depth.DepthFunc = D3D11_COMPARISON_GREATER;  // the game counts backwards: 1 is near, 0 is far
    game.device->CreateDepthStencilState(&depth, &game.nearest_is_visible);
    depth.DepthEnable = FALSE;
    game.device->CreateDepthStencilState(&depth, &game.no_depth);

    CD3D11_RASTERIZER_DESC surfaces(D3D11_DEFAULT);
    surfaces.CullMode = D3D11_CULL_NONE;
    game.device->CreateRasterizerState(&surfaces, &game.all_sides);

    CD3D11_BLEND_DESC blend(D3D11_DEFAULT);
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = blend.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    game.device->CreateBlendState(&blend, &game.add_up);

    const CD3D11_SAMPLER_DESC sampler(D3D11_DEFAULT);
    game.device->CreateSamplerState(&sampler, &game.soft_sampler);
}

static void create_shaders()
{
    game.point_shader = compile_vertex_shader("DrawPoint");
    game.whole_screen_shader = compile_vertex_shader("WholeScreen");
    game.surface_shader = game_compile_pixel_shader("DrawSurface");
    game.colors_shader = game_compile_pixel_shader("FinishColors");
    game.enlarge_shader = game_compile_pixel_shader("Enlarge");
    game.add_shader = game_compile_pixel_shader("AddPart");

    game.view_buffer = game_create_buffer(sizeof(ViewNumbers));
    game.hidden_view_buffer = game_create_buffer(1024);  // the mod doesn't look at buffers of this size
    game.enlarge_buffer = game_create_buffer(16);
}

static void create_window_and_device()
{
    // Far outside of the screen, and it never becomes the active window.
    HWND window = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "STATIC", "test game", WS_POPUP | WS_VISIBLE, -9000, 0,
                                  WINDOW_SIZE.width, WINDOW_SIZE.height, nullptr, nullptr, nullptr, nullptr);
    DXGI_SWAP_CHAIN_DESC description = {};
    description.BufferDesc.Width = WINDOW_SIZE.width;
    description.BufferDesc.Height = WINDOW_SIZE.height;
    description.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = 1;
    description.OutputWindow = window;
    description.Windowed = TRUE;
    must_work(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &description,
                                            &game.swap_chain, &game.device, nullptr, &game.context), "window");
}

// The last steps of a frame are drawn directly into the picture of the window.
static void prepare_window_picture()
{
    game.large_picture = {};
    must_work(game.swap_chain->GetBuffer(0, IID_PPV_ARGS(&game.large_picture.texture)), "picture of the window");
    must_work(game.device->CreateRenderTargetView(game.large_picture.texture.Get(), nullptr, &game.large_picture.output), "output");
}

// All swap chains share one table with the addresses of their functions. This looks at Present in
// it all the time, from before the mod is loaded.
static volatile bool shared_table_was_changed = false;
bool game_shared_table_was_changed() { return shared_table_was_changed; }

static DWORD WINAPI watch_shared_table(void* table)
{
    const int PRESENT = 8;
    void* volatile* present = (void* volatile*)table + PRESENT;
    void* const original = *present;
    for (;; Sleep(1))
        if (*present != original) shared_table_was_changed = true;
}

void game_replace_swap_chain(Size size)
{
    ComPtr<IDXGIFactory> factory;
    DXGI_SWAP_CHAIN_DESC description = {};
    must_work(game.swap_chain->GetParent(IID_PPV_ARGS(&factory)), "factory");
    game.swap_chain->GetDesc(&description);
    description.BufferDesc.Width = size.width;
    description.BufferDesc.Height = size.height;

    game.large_picture = {};
    game.swap_chain.Reset();
    game.context->ClearState();
    game.context->Flush();  // DirectX may wait with the deletion until here
    must_work(factory->CreateSwapChain(game.device.Get(), &description, &game.swap_chain), "new swap chain");
    prepare_window_picture();
}


// ---- Starting ----

bool log_contains(const char* text)
{
    FILE* file = _fsopen("dlaa.log", "r", _SH_DENYNO);  // the mod still has it open
    if (!file) return false;
    char line[500];
    bool found = false;
    while (!found && fgets(line, sizeof line, file)) found = strstr(line, text) != nullptr;
    fclose(file);
    return found;
}

// The mod waits a few seconds before it begins.
static bool mod_is_ready() { return log_contains("watching the game's DirectX 11 context"); }

static void write_ini(const char* ini)
{
    FILE* file = nullptr;
    if (fopen_s(&file, "dlaa.ini", "w")) return;
    fprintf(file, "[dlaa]\n%s\n", ini);
    fclose(file);
}

bool game_start(const char* ini)
{
    write_ini(ini);
    DeleteFileA("dlaa.log");
    create_window_and_device();
    CreateThread(nullptr, 0, watch_shared_table, *(void**)game.swap_chain.Get(), 0, nullptr);

    // Without a path Windows would maybe take its own dinput8.dll.
    char folder[MAX_PATH], mod[MAX_PATH + 16];
    GetCurrentDirectoryA(MAX_PATH, folder);
    sprintf_s(mod, "%s\\dinput8.dll", folder);
    if (!LoadLibraryA("GFSDK_TXAA.win64.dll") || !LoadLibraryA(mod))
    {
        printf("dinput8.dll or the TXAA stand-in is missing\n");
        return false;
    }

    // The real game loads the mod before it prepares anything. Here the mod only gets a moment.
    Sleep(1000);
    prepare_window_picture();

    for (const double began = time_in_ms(); !mod_is_ready();)
    {
        if (time_in_ms() - began > 20000) { printf("the mod did not start, see dlaa.log\n"); return false; }
        game_show();
        Sleep(10);
    }

    video_settings[WINDOW_WIDTH] = WINDOW_SIZE.width;
    video_settings[WINDOW_HEIGHT] = WINDOW_SIZE.height;
    mod_function<void (*)(int**)>("subres_test")(&video_settings_address);

    // Now the mod asks for the resolution it wants.
    for (int i = 0; i < 5; ++i) game_show();
    game.render_size = WINDOW_SIZE;
    if (game_low_resolution_is_on()) game.render_size = { (UINT)video_settings[LOW_WIDTH], (UINT)video_settings[LOW_HEIGHT] };

    create_targets();
    create_states();
    create_shaders();
    return true;
}

bool game_low_resolution_stops()
{
    video_settings[WINDOW_WIDTH] = 1920;
    game_show();
    const bool stopped = !game_low_resolution_is_on();
    video_settings[WINDOW_WIDTH] = WINDOW_SIZE.width;
    game_show();
    return stopped && game_low_resolution_is_on();
}

// While DLSS is on, the mod asks for the low resolution again in every frame.
bool game_mod_still_works()
{
    video_settings[LOW_RESOLUTION] = 0;
    game_show();
    return game_low_resolution_is_on();
}


// ---- Drawing ----

void game_send_numbers(ID3D11Buffer* buffer, const void* numbers, UINT size)
{
    D3D11_MAPPED_SUBRESOURCE memory;
    must_work(game.context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &memory), "Map");
    memcpy(memory.pData, numbers, size);
    game.context->Unmap(buffer, 0);
}

static void set_target(const Target& target, const Target* depth = nullptr)
{
    game.context->OMSetRenderTargets(1, target.output.GetAddressOf(), depth ? depth->depth.Get() : nullptr);
}

static void set_viewport(Size size)
{
    const CD3D11_VIEWPORT viewport(0.0f, 0.0f, (float)size.width, (float)size.height);
    game.context->RSSetViewports(1, &viewport);
}

static void draw_objects(ID3D11Buffer* view_buffer, Size size)
{
    ID3D11DeviceContext* context = game.context.Get();
    set_viewport(size);
    context->VSSetShader(game.point_shader.Get(), nullptr, 0);
    context->PSSetShader(game.surface_shader.Get(), nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &view_buffer);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->RSSetState(game.all_sides.Get());
    context->OMSetDepthStencilState(game.nearest_is_visible.Get(), 0);
    context->DrawInstanced(SCENE_POINTS, SCENE_OBJECTS, 0, 0);
}

void game_draw_whole_screen(ID3D11PixelShader* shader, Size size)
{
    ID3D11DeviceContext* context = game.context.Get();
    set_viewport(size);
    context->VSSetShader(game.whole_screen_shader.Get(), nullptr, 0);
    context->PSSetShader(shader, nullptr, 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->RSSetState(game.all_sides.Get());
    context->OMSetDepthStencilState(game.no_depth.Get(), 0);
    context->Draw(3, 0);
}

static void draw_picture(ID3D11PixelShader* shader, const Target& input, Size size)
{
    ID3D11ShaderResourceView* nothing = nullptr;
    game.context->PSSetShaderResources(0, 1, input.input.GetAddressOf());
    game_draw_whole_screen(shader, size);
    game.context->PSSetShaderResources(0, 1, &nothing);  // it can't be drawn into while it is set as an input
}

static const float SKY[4] = { 0.35f, 0.5f, 0.9f, 1 };
static const float NO_MOTION[4] = {};

void game_draw_scene(const ViewNumbers& view)
{
    game_send_numbers(game.view_buffer.Get(), &view, sizeof view);

    ID3D11RenderTargetView* targets[5] = { game.scene.output.Get(), game.unused[0].output.Get(), game.unused[1].output.Get(),
                                           game.unused[2].output.Get(), game.motion.output.Get() };
    game.context->OMSetRenderTargets(5, targets, game.scene_depth.depth.Get());
    game.context->ClearRenderTargetView(targets[0], SKY);
    game.context->ClearRenderTargetView(targets[4], NO_MOTION);
    game.context->ClearDepthStencilView(game.scene_depth.depth.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0, 0);
    draw_objects(game.view_buffer.Get(), game.render_size);

    // The last thing that the game draws into the scene uses only this one texture.
    set_target(game.scene, &game.scene_depth);
}

void game_scene_is_finished() { set_target(game.depth_copy); }

void game_finish_colors()
{
    ID3D11RenderTargetView* targets[2] = { game.small_picture.output.Get(), game.small_picture_extra.output.Get() };
    game.context->OMSetRenderTargets(2, targets, nullptr);
    draw_picture(game.colors_shader.Get(), game.scene, game.render_size);
}

void game_enlarge()
{
    const float numbers[4] = { (float)WINDOW_SIZE.width, (float)WINDOW_SIZE.height };
    game_send_numbers(game.enlarge_buffer.Get(), numbers, sizeof numbers);
    set_target(game.large_picture);
    game.context->PSSetConstantBuffers(1, 1, game.enlarge_buffer.GetAddressOf());
    game.context->PSSetSamplers(0, 1, game.soft_sampler.GetAddressOf());
    draw_picture(game.enlarge_shader.Get(), game.small_picture, WINDOW_SIZE);
}

void game_start_interface() { set_target(game.large_picture, &game.interface_depth); }

void game_draw_interface()
{
    const float pink[4] = { 1, 0, 1, 1 };
    ComPtr<ID3D11DeviceContext1> context;
    must_work(game.context.As(&context), "DirectX 11.1");
    context->ClearView(game.large_picture.output.Get(), pink, &INTERFACE_BOX, 1);
}

void game_show()
{
    must_work(game.swap_chain->Present(0, 0), "Present");

    MSG message;
    while (PeekMessageA(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageA(&message);
}

void game_draw_frame(const ViewNumbers& view)
{
    game_draw_scene(view);
    game_scene_is_finished();
    game_finish_colors();
    game_enlarge();
    game_start_interface();
    game_draw_interface();
}

void game_run_frames(int count)
{
    const ViewNumbers view = scene_camera(0, game.render_size);
    for (int i = 0; i < count; ++i)
    {
        game_draw_frame(view);
        game_show();
    }
}


// ---- Pictures ----

static Picture read_texture(ID3D11Texture2D* texture)
{
    D3D11_TEXTURE2D_DESC description;
    texture->GetDesc(&description);
    Picture picture;
    picture.size = { description.Width, description.Height };
    picture.bytes.resize((size_t)description.Width * description.Height * 4);

    // The processor can only read textures that were made for it, so copy it into one.
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = description.MiscFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> readable;
    must_work(game.device->CreateTexture2D(&description, nullptr, &readable), "readable texture");
    game.context->CopyResource(readable.Get(), texture);

    D3D11_MAPPED_SUBRESOURCE memory;
    must_work(game.context->Map(readable.Get(), 0, D3D11_MAP_READ, 0, &memory), "reading a texture");
    const size_t line = (size_t)description.Width * 4;
    for (UINT y = 0; y < description.Height; ++y) memcpy(&picture.bytes[y * line], (BYTE*)memory.pData + (size_t)y * memory.RowPitch, line);
    game.context->Unmap(readable.Get(), 0);
    return picture;
}

Picture game_read_picture() { return read_texture(game.large_picture.texture.Get()); }

Picture game_read_window()
{
    ComPtr<ID3D11Texture2D> window_picture;
    must_work(game.swap_chain->GetBuffer(0, IID_PPV_ARGS(&window_picture)), "picture of the window");
    return read_texture(window_picture.Get());
}

// The mod must not touch these pictures. So they use formats that the game never uses.
Picture game_perfect_picture(double time)
{
    const DXGI_FORMAT format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    const Target part = create_target(WINDOW_SIZE, format, format);
    const Target part_depth = create_depth(WINDOW_SIZE, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_D32_FLOAT);
    const Target sum = create_target(WINDOW_SIZE, format, format);
    const Target result = create_target(WINDOW_SIZE, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM);
    const float black[4] = {};
    game.context->ClearRenderTargetView(sum.output.Get(), black);

    for (int i = 0; i < 64; ++i)  // 8 x 8 points within every pixel
    {
        const ViewNumbers view = scene_camera(time, WINDOW_SIZE, (i % 8 + 0.5) / 8 - 0.5, (i / 8 + 0.5) / 8 - 0.5);
        game_send_numbers(game.hidden_view_buffer.Get(), &view, sizeof view);
        set_target(part, &part_depth);
        game.context->ClearRenderTargetView(part.output.Get(), SKY);
        game.context->ClearDepthStencilView(part_depth.depth.Get(), D3D11_CLEAR_DEPTH, 0, 0);
        draw_objects(game.hidden_view_buffer.Get(), WINDOW_SIZE);

        set_target(sum);
        game.context->OMSetBlendState(game.add_up.Get(), nullptr, 0xffffffff);
        draw_picture(game.add_shader.Get(), part, WINDOW_SIZE);
        game.context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    }
    set_target(result);
    draw_picture(game.colors_shader.Get(), sum, WINDOW_SIZE);
    return read_texture(result.texture.Get());
}

bool picture_has_interface(const Picture& picture)
{
    const BYTE* pixel = picture.pixel((INTERFACE_BOX.left + INTERFACE_BOX.right) / 2, (INTERFACE_BOX.top + INTERFACE_BOX.bottom) / 2);
    return pixel[0] == 255 && pixel[1] == 0 && pixel[2] == 255;
}

void save_picture(const Picture& picture, const char* file_name)
{
    BITMAPINFOHEADER info = { sizeof info };
    info.biWidth = picture.size.width;
    info.biHeight = -(LONG)picture.size.height;  // negative: the first line is at the top
    info.biPlanes = 1;
    info.biBitCount = 32;

    BITMAPFILEHEADER header = {};
    header.bfType = 0x4d42;  // "BM"
    header.bfOffBits = sizeof header + sizeof info;
    header.bfSize = header.bfOffBits + (DWORD)picture.bytes.size();

    FILE* file = nullptr;
    if (fopen_s(&file, file_name, "wb")) return;
    fwrite(&header, sizeof header, 1, file);
    fwrite(&info, sizeof info, 1, file);
    fwrite(picture.bytes.data(), 1, picture.bytes.size(), file);
    fclose(file);
}
