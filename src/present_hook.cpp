#include "present_hook.h"
#include "common.h"
#include "context_hooks.h"
#include "dx12_presenter.h"
#include "frame_generation.h"
#include "frame_limiter.h"
#include "frame_statistics.h"
#include "log.h"
#include "menu.h"
#include "scene_finder.h"
#include "speed_test.h"

#include <dxgi1_6.h>

typedef HRESULT (STDMETHODCALLTYPE* Present1Function)(IDXGISwapChain*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
static PresentFunction original_present;
static Present1Function original_present1;

static double last_present_ms = 0;  // how long showing the last picture took

// Everything that the mod does between two frames of the game.
static void finish_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context)
{
    // With the game's TXAA, the mod is called from txaa_hook.cpp instead.
    static int frames_without_txaa = 0;
    frames_without_txaa = scene_finder_game_uses_txaa() ? 0 : frames_without_txaa + 1;
    if (frames_without_txaa > 3)
    {
        scene_finder_begin_frame();
        context_hooks_watch_targets(true);
        context_hooks_install(context);
    }

    DXGI_SWAP_CHAIN_DESC description = {};
    swap_chain->GetDesc(&description);
    speed_test_frame(last_present_ms);
    scene_finder_end_frame(context, { description.BufferDesc.Width, description.BufferDesc.Height });
    menu_frame(swap_chain, context);
}

static HRESULT show_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context, UINT sync_interval, UINT flags)
{
    HRESULT result = S_OK;
    double began = time_in_ms();
    if (!context || !dx12_present(swap_chain, context, sync_interval, original_present, result))
    {
        frame_limiter_wait(1);
        began = time_in_ms();
        result = original_present(swap_chain, sync_interval, flags);
        statistics_count_shown_picture();
    }
    last_present_ms = time_in_ms() - began;
    return result;
}

static HRESULT STDMETHODCALLTYPE our_present(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags)
{
    if (flags & DXGI_PRESENT_TEST) return original_present(swap_chain, sync_interval, flags);  // only a question, shows nothing

    if (dx12_is_own_swap_chain(swap_chain))
    {
        // Streamline is showing one of our pictures, maybe on a thread of its own. It would
        // allow tearing (showing parts of two pictures at once), we don't.
        statistics_count_shown_picture();
        return original_present(swap_chain, sync_interval, flags & ~DXGI_PRESENT_ALLOW_TEARING);
    }

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    if (SUCCEEDED(swap_chain->GetDevice(IID_PPV_ARGS(&device)))) device->GetImmediateContext(&context);

    if (context) finish_frame(swap_chain, context.Get());
    const HRESULT result = show_frame(swap_chain, context.Get(), sync_interval, flags);

    frame_generation_begin_frame();
    statistics_count_real_frame();
    return result;
}

// A newer version of the same function. The game doesn't use it, but Streamline may.
static HRESULT STDMETHODCALLTYPE our_present1(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags, const DXGI_PRESENT_PARAMETERS* parameters)
{
    if (dx12_is_own_swap_chain(swap_chain) && !(flags & DXGI_PRESENT_TEST))
    {
        statistics_count_shown_picture();
        flags &= ~DXGI_PRESENT_ALLOW_TEARING;
    }
    return original_present1(swap_chain, sync_interval, flags, parameters);
}


// ---- Installing ----

static BOOL CALLBACK check_window(HWND window, LPARAM result)
{
    DWORD owner;
    RECT area;
    GetWindowThreadProcessId(window, &owner);
    const bool is_game_window = owner == GetCurrentProcessId() && IsWindowVisible(window) && GetClientRect(window, &area) && area.right >= 640;
    if (!is_game_window) return TRUE;  // look at the next one
    *(HWND*)result = window;
    return FALSE;
}

static void wait_for_game_window()
{
    HWND window = nullptr;
    while (!window)
    {
        Sleep(500);
        EnumWindows(check_window, (LPARAM)&window);
    }
    Sleep(3000);  // let the game finish setting up DirectX
}

// All swap chains of a program share one function table. So we create a small one of our own,
// change the table, and the game's swap chain is covered too.
void present_hook_install()
{
    wait_for_game_window();

    HWND window = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, nullptr, nullptr);
    DXGI_SWAP_CHAIN_DESC description = {};
    description.BufferDesc.Width = 16;
    description.BufferDesc.Height = 16;
    description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = 1;
    description.OutputWindow = window;
    description.Windowed = TRUE;

    ComPtr<IDXGISwapChain> swap_chain;
    ComPtr<ID3D11Device> device;
    const HRESULT result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                                         &description, &swap_chain, &device, nullptr, nullptr);
    if (SUCCEEDED(result))
    {
        const int PRESENT = 8, PRESENT1 = 22;  // positions in the function table
        void** table = *(void***)swap_chain.Get();
        replace_pointer(&table[PRESENT1], (void*)&our_present1, (void**)&original_present1);
        replace_pointer(&table[PRESENT], (void*)&our_present, (void**)&original_present);
    }
    else log_line("could not hook Present: %08lx", result);
    DestroyWindow(window);
}
