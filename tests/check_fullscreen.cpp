// In real fullscreen the pictures that the mod shows with DirectX 12 would stay invisible. So
// the game should get a window as big as the screen, but believe that it is in fullscreen.
#include "checks.h"
#include "game.h"

#include <stdio.h>

static DXGI_SWAP_CHAIN_DESC describe()
{
    DXGI_SWAP_CHAIN_DESC description = {};
    game_swap_chain()->GetDesc(&description);
    return description;
}

static bool game_believes_fullscreen()
{
    BOOL fullscreen = FALSE;
    game_swap_chain()->GetFullscreenState(&fullscreen, nullptr);
    return fullscreen != FALSE;
}

static bool expect(bool is_right, const char* what)
{
    printf("   %s: %s\n", what, is_right ? "yes" : "NO");
    return is_right;
}

static RECT window_area()
{
    RECT area;
    GetWindowRect(describe().OutputWindow, &area);
    return area;
}

static RECT screen_area()
{
    MONITORINFO screen = { sizeof screen };
    GetMonitorInfoA(MonitorFromWindow(describe().OutputWindow, MONITOR_DEFAULTTONEAREST), &screen);
    return screen.rcMonitor;
}

// Reads what Windows really shows in the window, also if another window covers it.
static Picture read_visible_window()
{
    HWND window = describe().OutputWindow;
    RECT area;
    GetClientRect(window, &area);
    Picture picture = { { (UINT)area.right, (UINT)area.bottom } };
    picture.bytes.resize((size_t)area.right * area.bottom * 4);

    BITMAPINFO info = {};
    info.bmiHeader = { sizeof info.bmiHeader, area.right, -area.bottom, 1, 32, BI_RGB };  // minus: from top to bottom
    HDC screen = GetDC(nullptr), memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, area.right, area.bottom);
    HGDIOBJ before = SelectObject(memory, bitmap);
    const UINT INCLUDE_DIRECTX = 2;
    PrintWindow(window, memory, INCLUDE_DIRECTX);
    SelectObject(memory, before);
    GetDIBits(memory, bitmap, 0, area.bottom, picture.bytes.data(), &info, DIB_RGB_COLORS);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return picture;
}

static bool check_visible_picture()
{
    const Picture visible = read_visible_window();
    save_picture(visible, "visible.bmp");
    return expect(visible.size == WINDOW_SIZE && picture_has_interface(visible), "the picture is visible");
}

bool check_fullscreen()
{
    game_run_frames(60);
    bool passed = check_visible_picture();
    const RECT before = window_area();

    game_swap_chain()->SetFullscreenState(TRUE, nullptr);
    game_run_frames(60);
    const RECT during = window_area(), screen = screen_area();
    passed &= check_visible_picture();
    passed &= expect(describe().Windowed, "kept out of real fullscreen");
    passed &= expect(game_believes_fullscreen(), "the game believes in fullscreen");
    passed &= expect(EqualRect(&during, &screen), "the window fills the screen");

    // With another resolution the game makes a new swap chain. The mod must not go on showing the
    // last picture of the old one.
    ComPtr<IDXGISwapChain> old_one = game_swap_chain();
    game_replace_swap_chain({ 1920, 1080 });
    for (int i = 0; i < 60; ++i) game_show();
    passed &= expect(log_contains("dx12: new size 1920x1080"), "a new swap chain with a lower resolution is shown");
    game_replace_swap_chain();
    game_run_frames(60);
    passed &= expect(game_mod_still_works(), "and one with the old resolution again");
    passed &= check_visible_picture();

    game_swap_chain()->SetFullscreenState(FALSE, nullptr);
    game_run_frames(60);
    const RECT after = window_area();
    passed &= expect(!game_believes_fullscreen(), "the game left fullscreen");
    passed &= expect(EqualRect(&after, &before), "the window is back where it was");
    return passed;
}
