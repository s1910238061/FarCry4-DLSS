#include "fullscreen.h"
#include "dx12_presenter.h"
#include "log.h"

typedef HRESULT (STDMETHODCALLTYPE* SetFullscreenFunction)(IDXGISwapChain*, BOOL, IDXGIOutput*);
typedef HRESULT (STDMETHODCALLTYPE* GetFullscreenFunction)(IDXGISwapChain*, BOOL*, IDXGIOutput**);
typedef HRESULT (STDMETHODCALLTYPE* ResizeTargetFunction)(IDXGISwapChain*, const DXGI_MODE_DESC*);
static SetFullscreenFunction original_set_fullscreen;
static GetFullscreenFunction original_get_fullscreen;
static ResizeTargetFunction original_resize_target;

static bool game_wants_fullscreen = false;

// How the window was before it filled the screen.
static LONG_PTR style_before;
static RECT area_before;

static void change_window(HWND window, LONG_PTR style, const RECT& area)
{
    // "Async": don't wait for the window, because its thread could be waiting for this one.
    const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS;
    if (GetWindowLongPtrA(window, GWL_STYLE) != style) SetWindowLongPtrA(window, GWL_STYLE, style);
    SetWindowPos(window, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top, flags);
}

static void fill_screen(HWND window)
{
    MONITORINFO screen = { sizeof screen };
    if (!GetMonitorInfoA(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &screen)) return;

    style_before = GetWindowLongPtrA(window, GWL_STYLE);
    GetWindowRect(window, &area_before);
    change_window(window, style_before & ~(WS_CAPTION | WS_THICKFRAME), screen.rcMonitor);
}

static HWND window_of(IDXGISwapChain* swap_chain)
{
    DXGI_SWAP_CHAIN_DESC description = {};
    swap_chain->GetDesc(&description);
    return description.OutputWindow;
}


// ---- What the game calls ----

static HRESULT STDMETHODCALLTYPE our_set_fullscreen(IDXGISwapChain* swap_chain, BOOL fullscreen, IDXGIOutput* screen)
{
    if (!dx12_shows_pictures_of(swap_chain)) return original_set_fullscreen(swap_chain, fullscreen, screen);

    const bool wanted = fullscreen != FALSE;
    if (wanted == game_wants_fullscreen) return S_OK;
    game_wants_fullscreen = wanted;
    log_line("dx12: the game %s", wanted ? "wants fullscreen, it gets a borderless window" : "leaves fullscreen");

    if (wanted) fill_screen(window_of(swap_chain));
    else change_window(window_of(swap_chain), style_before, area_before);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE our_get_fullscreen(IDXGISwapChain* swap_chain, BOOL* fullscreen, IDXGIOutput** screen)
{
    if (!game_wants_fullscreen || !dx12_shows_pictures_of(swap_chain)) return original_get_fullscreen(swap_chain, fullscreen, screen);
    if (fullscreen) *fullscreen = TRUE;
    return screen ? swap_chain->GetContainingOutput(screen) : S_OK;
}

// In real fullscreen this changes the resolution of the screen. Here it would only make the
// window smaller, so leave it as big as the screen.
static HRESULT STDMETHODCALLTYPE our_resize_target(IDXGISwapChain* swap_chain, const DXGI_MODE_DESC* mode)
{
    if (game_wants_fullscreen && dx12_shows_pictures_of(swap_chain)) return S_OK;
    return original_resize_target(swap_chain, mode);
}


// ---- For the rest of the mod ----

void fullscreen_hook_install(void** function_table)
{
    const int SET_FULLSCREEN = 10, GET_FULLSCREEN = 11, RESIZE_TARGET = 14;  // positions in the table
    replace_pointer(&function_table[SET_FULLSCREEN], (void*)&our_set_fullscreen, (void**)&original_set_fullscreen);
    replace_pointer(&function_table[GET_FULLSCREEN], (void*)&our_get_fullscreen, (void**)&original_get_fullscreen);
    replace_pointer(&function_table[RESIZE_TARGET], (void*)&our_resize_target, (void**)&original_resize_target);
}

void fullscreen_leave_if_real(IDXGISwapChain* game_swap_chain)
{
    BOOL is_real = FALSE;
    if (FAILED(original_get_fullscreen(game_swap_chain, &is_real, nullptr)) || !is_real) return;

    const HRESULT result = original_set_fullscreen(game_swap_chain, FALSE, nullptr);
    static int logged = 0;  // if it fails, this comes again in every frame
    if (logged++ < 3) log_line("dx12: left real fullscreen: %08lx", result);
    our_set_fullscreen(game_swap_chain, TRUE, nullptr);
}
