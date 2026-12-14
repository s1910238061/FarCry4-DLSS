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
#include "shader_code.h"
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

static bool is_game_swap_chain(IDXGISwapChain* swap_chain);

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
    if (!is_game_swap_chain(swap_chain)) return original_present(swap_chain, sync_interval, flags);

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
// on until the game crashes. Even a short moment is too long, so we never change that table.
//
// Instead, the game's swap chain gets a table of its own, a copy with our functions in it.
// To find that swap chain, we wait until the game prepares the picture of its window for
// drawing. Such a picture knows which swap chain it belongs to.

static const int RELEASE = 2, PRESENT = 8, PRESENT1 = 22;  // positions in the table

// DirectX itself may use more entries than the 41 that are documented, and the compiler keeps
// one in front of the table. So copy generously.
static const int IN_FRONT = 1, TABLE_SIZE = 128;

static void** shared_table;
static void* copied_entries[IN_FRONT + TABLE_SIZE];
static void** const own_table = copied_entries + IN_FRONT;

static std::atomic<bool> game_is_ready = false;
static std::atomic<IUnknown*> game_swap_chain = nullptr;

typedef ULONG (STDMETHODCALLTYPE* ReleaseFunction)(IUnknown*);
static ReleaseFunction original_release;

// A new swap chain could get the address of one that is gone. So forget the old one.
static ULONG STDMETHODCALLTYPE our_release(IUnknown* swap_chain)
{
    const ULONG users_left = original_release(swap_chain);
    if (users_left == 0 && swap_chain == game_swap_chain) game_swap_chain = nullptr;
    return users_left;
}

static bool copy_table(void** table)
{
    memcpy(copied_entries, table - IN_FRONT, sizeof copied_entries);
    original_present = (PresentFunction)own_table[PRESENT];
    original_present1 = (Present1Function)own_table[PRESENT1];
    original_release = (ReleaseFunction)own_table[RELEASE];
    own_table[RELEASE] = (void*)&our_release;
    own_table[PRESENT] = (void*)&our_present;
    own_table[PRESENT1] = (void*)&our_present1;
    fullscreen_hook_install(own_table);
    shared_table = table;
    return true;
}

void present_hook_attach(IDXGISwapChain* swap_chain)
{
    // The first entry of every DirectX object is the address of its table.
    void*** table = (void***)swap_chain;
    if (*table == own_table) return;

    static const bool copied = copy_table(*table);  // only the first time
    if (copied && *table == shared_table) InterlockedExchangePointer((void**)table, own_table);
}

static bool is_game_window(HWND window)
{
    DWORD owner = 0;
    RECT area;
    GetWindowThreadProcessId(window, &owner);
    return owner == GetCurrentProcessId() && IsWindowVisible(window) && GetClientRect(window, &area) && area.right >= 640;
}

static bool is_game_swap_chain(IDXGISwapChain* swap_chain)
{
    if (!game_is_ready) return false;
    if (swap_chain == game_swap_chain) return true;

    // The game can replace its swap chain, for example when it goes to fullscreen. Don't wait until
    // the old one is gone, because overlays may hold on to it. The one that shows frames counts.
    DXGI_SWAP_CHAIN_DESC description = {};
    swap_chain->GetDesc(&description);
    if (!is_game_window(description.OutputWindow)) return false;
    game_swap_chain = swap_chain;
    static int times_logged = 0;
    if (times_logged++ < 10) log_line("found the game's swap chain%s", times_logged > 1 ? " again, it made a new one" : "");
    return true;
}


// ---- Finding the game's swap chain ----

typedef HRESULT (STDMETHODCALLTYPE* CreateTargetViewFunction)(ID3D11Device*, ID3D11Resource*, const D3D11_RENDER_TARGET_VIEW_DESC*, ID3D11RenderTargetView**);
static CreateTargetViewFunction original_create_target_view;

// The game calls this once for every texture that it wants to draw into.
static HRESULT STDMETHODCALLTYPE our_create_target_view(ID3D11Device* device, ID3D11Resource* texture, const D3D11_RENDER_TARGET_VIEW_DESC* description,
                                                        ID3D11RenderTargetView** result)
{
    ComPtr<IDXGIResource> picture;
    ComPtr<IDXGISwapChain> swap_chain;
    if (texture) texture->QueryInterface(IID_PPV_ARGS(&picture));
    if (picture) picture->GetParent(IID_PPV_ARGS(&swap_chain));  // fails for normal textures
    if (swap_chain) present_hook_attach(swap_chain.Get());
    return original_create_target_view(device, texture, description, result);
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

void present_hook_install()
{
    const int CREATE_RENDER_TARGET_VIEW = 9;  // position in the function table
    device_hook_creation(CREATE_RENDER_TARGET_VIEW, (void*)&our_create_target_view, (void**)&original_create_target_view);
}

void present_hook_start()
{
    wait_for_game_window();
    game_is_ready = true;

    Sleep(60000);  // the game can take a while until it shows its first picture
    if (!game_swap_chain) log_line("could not find the game's swap chain, so the mod can't do anything");
}
