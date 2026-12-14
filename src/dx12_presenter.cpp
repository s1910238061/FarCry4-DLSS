// How a picture gets from DirectX 11 to DirectX 12:
//
//   1. DirectX 11 copies it into a shared texture. Both versions can use such a texture.
//   2. DirectX 12 copies it from there into its own swap chain and shows it.
//
// A "swap chain" is a set of pictures that take turns: one is on the screen while the next
// one is being drawn. A "fence" is a counter that the graphics card raises when it has
// finished something. With fences the two versions wait for each other.
#include "dx12_presenter.h"
#include "camera.h"
#include "frame_generation.h"
#include "frame_limiter.h"
#include "frame_statistics.h"
#include "fullscreen.h"
#include "inner_window.h"
#include "log.h"
#include "present_hook.h"
#include "scene_finder.h"
#include "settings.h"

#include <d3d11_4.h>

static const UINT PICTURES = 3;  // in the swap chain

// A texture that both versions of DirectX can use.
struct SharedTexture
{
    ComPtr<ID3D11Texture2D> dx11;
    ComPtr<ID3D12Resource> dx12;
    Size size;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
};

struct SharedFence
{
    ComPtr<ID3D11Fence> dx11;
    ComPtr<ID3D12Fence> dx12;
};

struct Presenter
{
    ComPtr<ID3D11Device5> device11;
    ComPtr<ID3D11DeviceContext4> context11;
    ComPtr<ID3D12Device> device12;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGIFactory5> factory;

    HWND window = nullptr;
    Size size;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    ComPtr<IDXGISwapChain3> swap_chain;
    IDXGISwapChain3* real_swap_chain = nullptr;  // with Streamline, "swap_chain" is only a stand-in
    bool has_frame_generation = false;

    // One of these for every picture in the swap chain.
    struct Picture
    {
        ComPtr<ID3D12Resource> texture;
        ComPtr<ID3D12CommandAllocator> memory;
        ComPtr<ID3D12GraphicsCommandList> commands;
        UINT64 used_by_frame = 0;
    };
    Picture pictures[PICTURES];

    SharedTexture picture, depth, motion, picture_without_interface;
    SharedFence dx11_finished, dx12_finished;    // count frames
    HANDLE fence_event = nullptr;
    UINT64 frame = 0;
};
static Presenter& presenter = *new Presenter;  // never deleted, see common.h

enum class State { Undecided, Running, Off };
static State state = State::Undecided;


bool dx12_is_own_swap_chain(IDXGISwapChain* swap_chain) { return swap_chain && swap_chain == presenter.real_swap_chain; }

bool dx12_shows_pictures_of(IDXGISwapChain* swap_chain)
{
    if (state != State::Running || swap_chain == presenter.swap_chain.Get() || dx12_is_own_swap_chain(swap_chain)) return false;
    DXGI_SWAP_CHAIN_DESC description = {};
    swap_chain->GetDesc(&description);
    return description.OutputWindow == presenter.window;
}

HWND dx12_window() { return presenter.frame > 120 ? presenter.window : nullptr; }

static bool succeeded(HRESULT result, const char* step)
{
    if (SUCCEEDED(result)) return true;
    log_line("dx12: %s failed %08lx", step, result);
    return false;
}

static void wait_until_dx12_finished(UINT64 frame)
{
    ID3D12Fence* fence = presenter.dx12_finished.dx12.Get();
    if (!fence || fence->GetCompletedValue() >= frame) return;
    fence->SetEventOnCompletion(frame, presenter.fence_event);
    WaitForSingleObject(presenter.fence_event, 2000);
}


// ---- Starting ----

static bool create_shared_texture(SharedTexture& shared, Size size, DXGI_FORMAT format)
{
    if (shared.dx12 && shared.size == size && shared.format == format) return true;
    wait_until_dx12_finished(presenter.frame);
    shared = SharedTexture();

    D3D11_TEXTURE2D_DESC description = {};
    description.Width = size.width;
    description.Height = size.height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    description.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;

    ComPtr<IDXGIResource1> resource;
    if (!succeeded(presenter.device11->CreateTexture2D(&description, nullptr, &shared.dx11), "shared texture")) return false;
    if (!succeeded(shared.dx11.As(&resource), "shared resource")) return false;

    HANDLE handle = nullptr;
    if (!succeeded(resource->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &handle), "shared handle")) return false;
    const HRESULT result = presenter.device12->OpenSharedHandle(handle, IID_PPV_ARGS(&shared.dx12));
    CloseHandle(handle);
    if (!succeeded(result, "opening the shared texture")) return false;

    shared.size = size;
    shared.format = format;
    return true;
}

static bool create_shared_fence(SharedFence& shared)
{
    ID3D12Device* device = presenter.device12.Get();
    HANDLE handle = nullptr;
    if (!succeeded(device->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&shared.dx12)), "fence")) return false;
    if (!succeeded(device->CreateSharedHandle(shared.dx12.Get(), nullptr, GENERIC_ALL, nullptr, &handle), "fence handle")) return false;
    const HRESULT result = presenter.device11->OpenSharedFence(handle, IID_PPV_ARGS(&shared.dx11));
    CloseHandle(handle);
    return succeeded(result, "shared fence");
}

static bool create_devices(ID3D11DeviceContext* context)
{
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    if (!succeeded(device.As(&presenter.device11), "D3D11.4 device")) return false;
    if (!succeeded(context->QueryInterface(IID_PPV_ARGS(&presenter.context11)), "D3D11.4 context")) return false;

    // DirectX 12 has to use the same graphics card as the game.
    ComPtr<IDXGIDevice> dxgi_device;
    ComPtr<IDXGIAdapter> graphics_card;
    if (!succeeded(device.As(&dxgi_device), "DXGI device")) return false;
    if (!succeeded(dxgi_device->GetAdapter(&graphics_card), "graphics card")) return false;
    if (!succeeded(graphics_card->GetParent(IID_PPV_ARGS(&presenter.factory)), "factory")) return false;

    HMODULE d3d12 = LoadLibraryExA("d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto create_device = d3d12 ? (PFN_D3D12_CREATE_DEVICE)GetProcAddress(d3d12, "D3D12CreateDevice") : nullptr;
    if (!create_device) { log_line("dx12: this Windows has no DirectX 12"); return false; }

    // Streamline has to be loaded before the device is created.
    presenter.has_frame_generation = frame_generation_load(graphics_card.Get());
    const D3D_FEATURE_LEVEL level = presenter.has_frame_generation ? D3D_FEATURE_LEVEL_12_0 : D3D_FEATURE_LEVEL_11_0;
    return succeeded(create_device(graphics_card.Get(), level, IID_PPV_ARGS(&presenter.device12)), "D3D12 device");
}

static bool get_swap_chain_pictures()
{
    for (UINT i = 0; i < PICTURES; ++i)
        if (!succeeded(presenter.swap_chain->GetBuffer(i, IID_PPV_ARGS(&presenter.pictures[i].texture)), "picture of the swap chain"))
            return false;
    return true;
}

static bool create_swap_chain(IDXGIFactory5* factory)
{
    // Without the "allow tearing" flag Windows always shows whole pictures, even if vertical
    // synchronisation is off.
    DXGI_SWAP_CHAIN_DESC1 description = {};
    description.Width = presenter.size.width;
    description.Height = presenter.size.height;
    description.Format = presenter.format;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = PICTURES;
    description.Scaling = DXGI_SCALING_STRETCH;
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    description.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;

    ComPtr<IDXGISwapChain1> created;
    HRESULT result = factory->CreateSwapChainForHwnd(presenter.queue.Get(), presenter.window, &description, nullptr, nullptr, &created);
    if (result == E_ACCESSDENIED)
    {
        log_line("dx12: Windows refuses a second swap chain in the game's window, using a window inside of it");
        HWND inner_window = inner_window_create(presenter.window);
        if (inner_window) result = factory->CreateSwapChainForHwnd(presenter.queue.Get(), inner_window, &description, nullptr, nullptr, &created);
    }
    if (!succeeded(result, "swap chain")) return false;
    factory->MakeWindowAssociation(presenter.window, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    return succeeded(created.As(&presenter.swap_chain), "swap chain 3") && get_swap_chain_pictures();
}

static bool start(ID3D11DeviceContext* context)
{
    if (!create_devices(context)) return false;
    ID3D12Device* device = presenter.device12.Get();

    // With frame generation, the queue and the swap chain are created through Streamline.
    StreamlineObjects makers = { device, presenter.factory.Get() };
    if (presenter.has_frame_generation)
        presenter.has_frame_generation = frame_generation_wrap(device, presenter.factory.Get(), makers);

    const D3D12_COMMAND_LIST_TYPE type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    D3D12_COMMAND_QUEUE_DESC queue = {};
    queue.Type = type;
    if (!succeeded(makers.queue_maker->CreateCommandQueue(&queue, IID_PPV_ARGS(&presenter.queue)), "queue")) return false;

    presenter.fence_event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    if (!create_shared_texture(presenter.picture, presenter.size, presenter.format)) return false;
    if (!create_shared_fence(presenter.dx11_finished) || !create_shared_fence(presenter.dx12_finished)) return false;

    for (Presenter::Picture& picture : presenter.pictures)
    {
        if (!succeeded(device->CreateCommandAllocator(type, IID_PPV_ARGS(&picture.memory)), "command memory")) return false;
        if (!succeeded(device->CreateCommandList(0, type, picture.memory.Get(), nullptr, IID_PPV_ARGS(&picture.commands)), "command list")) return false;
        picture.commands->Close();
    }

    // This comes last, because from here on the window belongs to DirectX 12.
    if (!create_swap_chain(makers.swap_chain_maker)) return false;

    if (presenter.has_frame_generation)
    {
        presenter.real_swap_chain = frame_generation_real_swap_chain(presenter.swap_chain.Get());
        if (presenter.real_swap_chain) present_hook_attach(presenter.real_swap_chain);
        if (!presenter.real_swap_chain || !frame_generation_start()) frame_generation_set_status(FrameGenerationStatus::Failed);
    }
    log_line("dx12: showing the game through D3D12, %ux%u format %d", presenter.size.width, presenter.size.height, presenter.format);
    return true;
}

// Can the game's swap chain be replaced at all? Also remembers its size, format and window.
static bool is_possible_for(IDXGISwapChain* game_swap_chain, const DXGI_SWAP_CHAIN_DESC& description)
{
    if (!frame_generation_files_exist()) frame_generation_set_status(FrameGenerationStatus::FilesMissing);
    if (!settings_read("dx12", frame_generation_files_exist())) return false;

    BOOL is_fullscreen = FALSE;
    game_swap_chain->GetFullscreenState(&is_fullscreen, nullptr);
    const DXGI_MODE_DESC& picture = description.BufferDesc;
    log_line("dx12: the game's swap chain: %ux%u format %d, kind %d, %u buffers, samples %u, flags %x, fullscreen %d", picture.Width,
             picture.Height, picture.Format, description.SwapEffect, description.BufferCount, description.SampleDesc.Count,
             description.Flags, is_fullscreen);
    if (is_fullscreen)
    {
        frame_generation_set_status(FrameGenerationStatus::Fullscreen);
        log_line("dx12: needs the borderless or windowed mode, not used");
        return false;
    }

    DXGI_FORMAT format = picture.Format;
    if (format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) format = DXGI_FORMAT_R8G8B8A8_UNORM;
    const bool format_is_known = format == DXGI_FORMAT_B8G8R8A8_UNORM || format == DXGI_FORMAT_R8G8B8A8_UNORM;

    // Windows allows only one swap chain of the newer "flip" kind for each window.
    const bool is_flip_kind = description.SwapEffect >= DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    if (is_flip_kind || description.SampleDesc.Count != 1 || !format_is_known)
    {
        log_line("dx12: this kind of swap chain is not supported, not used");
        return false;
    }

    presenter.size = { picture.Width, picture.Height };
    presenter.format = format;
    presenter.window = description.OutputWindow;
    return true;
}

static bool change_size(Size size)
{
    frame_generation_pause();
    wait_until_dx12_finished(presenter.frame);

    for (Presenter::Picture& picture : presenter.pictures)
    {
        picture.texture.Reset();
        picture.used_by_frame = presenter.frame;
    }
    presenter.size = size;
    if (!succeeded(presenter.swap_chain->ResizeBuffers(PICTURES, size.width, size.height, presenter.format, 0), "resize")) return false;
    if (!get_swap_chain_pictures() || !create_shared_texture(presenter.picture, size, presenter.format)) return false;
    log_line("dx12: new size %ux%u", size.width, size.height);
    return true;
}


// ---- Every frame ----

// Copies everything that frame generation needs. Returns false if this frame can't be used
// for it, for example in a menu.
static bool copy_generation_input(GenerationInput& input)
{
    // Ask for all three, even if one is missing. Otherwise the next frame would find old data.
    const bool has_frame = upscaler_take_frame(input.frame);
    const bool has_camera = camera_take_main_view(input.camera);
    ID3D11Texture2D* clean_picture = scene_finder_take_clean_picture();
    if (!has_frame || !has_camera) return false;

    const UpscaledFrame& frame = input.frame;
    if (!create_shared_texture(presenter.depth, frame.render_size, DXGI_FORMAT_R32_FLOAT)) return false;
    if (!create_shared_texture(presenter.motion, frame.render_size, DXGI_FORMAT_R16G16_FLOAT)) return false;
    presenter.context11->CopyResource(presenter.depth.dx11.Get(), frame.depth);
    presenter.context11->CopyResource(presenter.motion.dx11.Get(), frame.motion);
    input.depth = presenter.depth.dx12.Get();
    input.motion = presenter.motion.dx12.Get();

    // The result of DLSS is already the finished picture without the interface.
    if (frame.used_dlss) clean_picture = frame.result;
    const bool can_use_picture = clean_picture && frame.output_size == presenter.size;
    if (can_use_picture && create_shared_texture(presenter.picture_without_interface, presenter.size, DXGI_FORMAT_B8G8R8A8_UNORM))
    {
        presenter.context11->CopyResource(presenter.picture_without_interface.dx11.Get(), clean_picture);
        input.picture_without_interface = presenter.picture_without_interface.dx12.Get();
    }
    return true;
}

static void copy_to_swap_chain(ID3D12GraphicsCommandList* commands, ID3D12Resource* target)
{
    // DirectX 12 wants to be told what a texture is used for next.
    D3D12_RESOURCE_BARRIER change = {};
    change.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    change.Transition.pResource = target;
    change.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    change.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    commands->ResourceBarrier(1, &change);

    commands->CopyResource(target, presenter.picture.dx12.Get());

    change.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    change.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    commands->ResourceBarrier(1, &change);
}

static HRESULT show_picture(ID3D11Texture2D* finished_picture, UINT sync_interval, PresentFunction original_present)
{
    ID3D11DeviceContext4* context = presenter.context11.Get();

    // DirectX 12 must be done with the last pictures before they are overwritten. This
    // makes the graphics card wait, not the processor.
    if (presenter.frame) context->Wait(presenter.dx12_finished.dx11.Get(), presenter.frame);

    GenerationInput input;
    const bool has_input = presenter.has_frame_generation && settings.generated_frames && copy_generation_input(input);
    context->CopyResource(presenter.picture.dx11.Get(), finished_picture);

    const UINT64 frame = ++presenter.frame;
    context->Signal(presenter.dx11_finished.dx11.Get(), frame);
    context->Flush();

    Presenter::Picture& picture = presenter.pictures[presenter.swap_chain->GetCurrentBackBufferIndex()];
    wait_until_dx12_finished(picture.used_by_frame);
    if (frame > 2) wait_until_dx12_finished(frame - 2);  // at most two frames wait in line, for a short input delay

    picture.memory->Reset();
    picture.commands->Reset(picture.memory.Get(), nullptr);
    copy_to_swap_chain(picture.commands.Get(), picture.texture.Get());
    int added_pictures = 0;
    if (presenter.has_frame_generation)
        added_pictures = frame_generation_prepare(picture.commands.Get(), has_input ? &input : nullptr);
    picture.commands->Close();

    ID3D12CommandList* commands[] = { picture.commands.Get() };
    presenter.queue->Wait(presenter.dx11_finished.dx12.Get(), frame);
    presenter.queue->ExecuteCommandLists(1, commands);

    frame_limiter_wait(1 + added_pictures);

    HRESULT result;
    if (presenter.has_frame_generation)
    {
        // Streamline spaces its pictures out by itself. Waiting for the screen would disturb it.
        frame_generation_before_present();
        result = presenter.swap_chain->Present(added_pictures ? 0 : sync_interval, 0);
        frame_generation_after_present();
    }
    else
    {
        result = original_present(presenter.swap_chain.Get(), sync_interval, 0);
        statistics_count_shown_picture();
    }

    presenter.queue->Signal(presenter.dx12_finished.dx12.Get(), frame);
    picture.used_by_frame = frame;
    return result;
}

bool dx12_present(IDXGISwapChain* game_swap_chain, ID3D11DeviceContext* context, UINT sync_interval,
                  PresentFunction original_present, HRESULT& result)
{
    if (state == State::Off) return false;
    DXGI_SWAP_CHAIN_DESC description = {};
    game_swap_chain->GetDesc(&description);

    // Decide only once, at the first frame: after a window has shown DirectX 12 pictures,
    // Windows may refuse to show the old kind in it.
    if (state == State::Undecided)
    {
        state = State::Off;
        if (!is_possible_for(game_swap_chain, description)) return false;
        if (!start(context)) { presenter.swap_chain.Reset(); return false; }
        state = State::Running;
    }
    if (description.OutputWindow != presenter.window) return false;
    fullscreen_leave_if_real(game_swap_chain);
    inner_window_follow();

    const Size size = { description.BufferDesc.Width, description.BufferDesc.Height };
    if (size != presenter.size && !change_size(size)) { state = State::Off; return false; }

    ComPtr<ID3D11Texture2D> finished_picture;
    if (FAILED(game_swap_chain->GetBuffer(0, IID_PPV_ARGS(&finished_picture)))) return false;
    result = show_picture(finished_picture.Get(), sync_interval, original_present);

    static int failures_logged = 0;
    if (FAILED(result) && failures_logged++ < 3)
        log_line("dx12: present failed %08lx, device %08lx", result, presenter.device12->GetDeviceRemovedReason());
    if (presenter.frame == 600) log_line("dx12: 600 frames shown");
    return true;
}
