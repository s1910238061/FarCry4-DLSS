#include "present_hook.h"
#include "common.h"
#include "context_hooks.h"
#include "dx12_presenter.h"
#include "frame_generation.h"
#include "frame_limiter.h"
#include "frame_statistics.h"
#include "fullscreen.h"
#include "log.h"
#include "menu.h"
#include "scene_finder.h"
#include "screenshots.h"
#include "speed_test.h"

#include <dxgi1_6.h>
#include <string.h>
#include <atomic>

typedef HRESULT (STDMETHODCALLTYPE* Present1Function)(IDXGISwapChain*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
static PresentFunction original_present;
static Present1Function original_present1;

static double last_present_ms = 0;  // how long showing the last picture took

// Everything that the mod does between two frames of the game.
static void finish_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context)
{
    scene_finder_begin_frame();
    context_hooks_install(context);

    DXGI_SWAP_CHAIN_DESC description = {};
    swap_chain->GetDesc(&description);
    speed_test_frame(last_present_ms);
    scene_finder_end_frame(context, { description.BufferDesc.Width, description.BufferDesc.Height });
    screenshots_frame(swap_chain, context);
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
//
// All swap chains of a program share one table with the addresses of their functions. It would
// be easy to write our functions into it, but Steam's overlay reads the same table. It would
// take our Present for the real one and hook it too. Then we call Steam, Steam calls us, and so
// on until the game crashes.
//
// So only the swap chains that we care about get a table of their own, a copy with our functions
// in it. To find the game's swap chain, the shared table has to be changed once, but only for
// the moment until the game shows its next frame. Steam must not look at it in that moment, so
// keep it short.

static const int RELEASE = 2, PRESENT = 8, PRESENT1 = 22;  // positions in the table

// DirectX itself may use more entries than the 41 that are documented, and the compiler keeps
// one in front of the table. So copy generously.
static const int IN_FRONT = 1, TABLE_SIZE = 128;

static void** shared_table;
static void* copied_entries[IN_FRONT + TABLE_SIZE];
static void** const own_table = copied_entries + IN_FRONT;

typedef ULONG (STDMETHODCALLTYPE* ReleaseFunction)(IUnknown*);
static ReleaseFunction original_release;
static std::atomic<IUnknown*> game_swap_chain = nullptr;

// The game could throw its swap chain away and make a new one. Then we have to search again.
static ULONG STDMETHODCALLTYPE our_release(IUnknown* swap_chain)
{
    const ULONG users_left = original_release(swap_chain);
    if (users_left == 0 && swap_chain == game_swap_chain) game_swap_chain = nullptr;
    return users_left;
}

void present_hook_attach(IDXGISwapChain* swap_chain)
{
    // The first entry of every DirectX object is the address of its table.
    void*** table = (void***)swap_chain;
    if (*table == shared_table) InterlockedExchangePointer((void**)table, own_table);
}

static bool is_game_window(HWND window)
{
    DWORD owner = 0;
    RECT area;
    GetWindowThreadProcessId(window, &owner);
    return owner == GetCurrentProcessId() && IsWindowVisible(window) && GetClientRect(window, &area) && area.right >= 640;
}

// Takes the place of Present in the shared table until the game calls it.
static HRESULT STDMETHODCALLTYPE find_game_swap_chain(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags)
{
    DXGI_SWAP_CHAIN_DESC description = {};
    swap_chain->GetDesc(&description);
    if (!is_game_window(description.OutputWindow)) return original_present(swap_chain, sync_interval, flags);

    replace_pointer(&shared_table[PRESENT], (void*)original_present);
    present_hook_attach(swap_chain);
    game_swap_chain = swap_chain;
    return our_present(swap_chain, sync_interval, flags);
}

static BOOL CALLBACK check_window(HWND window, LPARAM result)
{
    if (!is_game_window(window)) return TRUE;  // look at the next one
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

// Creates a small swap chain of our own, only to learn where the shared table is.
static bool find_shared_table()
{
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
    if (SUCCEEDED(result)) shared_table = *(void***)swap_chain.Get();
    else log_line("could not hook Present: %08lx", result);
    swap_chain.Reset();
    DestroyWindow(window);
    return shared_table != nullptr;
}

void present_hook_install()
{
    wait_for_game_window();
    if (!find_shared_table()) return;

    memcpy(copied_entries, shared_table - IN_FRONT, sizeof copied_entries);
    original_present = (PresentFunction)own_table[PRESENT];
    original_present1 = (Present1Function)own_table[PRESENT1];
    original_release = (ReleaseFunction)own_table[RELEASE];
    own_table[RELEASE] = (void*)&our_release;
    own_table[PRESENT] = (void*)&our_present;
    own_table[PRESENT1] = (void*)&our_present1;
    fullscreen_hook_install(own_table);

    const DWORD SEARCH_MS = 100, PAUSE_MS = 400;
    for (;; Sleep(PAUSE_MS))
    {
        if (game_swap_chain) continue;
        replace_pointer(&shared_table[PRESENT], (void*)&find_game_swap_chain);
        for (DWORD waited = 0; waited < SEARCH_MS && !game_swap_chain; ++waited) Sleep(1);
        replace_pointer(&shared_table[PRESENT], (void*)original_present);
    }
}
