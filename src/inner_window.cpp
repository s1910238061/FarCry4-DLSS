#include "inner_window.h"

static HWND outer_window;
static HWND inner_window;
static HANDLE creation_finished;

// Windows sends messages to every window, and somebody has to answer them. The game doesn't
// know this window, so it gets a thread of its own.
static DWORD WINAPI run_window(void*)
{
    // "Disabled": mouse and keyboard go through to the game's window.
    const DWORD style = WS_CHILD | WS_VISIBLE | WS_DISABLED;
    RECT area = {};
    GetClientRect(outer_window, &area);
    inner_window = CreateWindowExA(WS_EX_NOPARENTNOTIFY, "STATIC", "", style, 0, 0, area.right, area.bottom, outer_window, nullptr, nullptr, nullptr);
    SetEvent(creation_finished);

    MSG message;
    while (inner_window && GetMessageA(&message, nullptr, 0, 0) > 0) DispatchMessageA(&message);
    return 0;
}

HWND inner_window_create(HWND game_window)
{
    outer_window = game_window;
    creation_finished = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, run_window, nullptr, 0, nullptr);
    if (!thread) return nullptr;
    CloseHandle(thread);
    return WaitForSingleObject(creation_finished, 2000) == WAIT_OBJECT_0 ? inner_window : nullptr;
}

void inner_window_follow()
{
    RECT outer, inner;
    if (!inner_window || !GetClientRect(outer_window, &outer) || !GetClientRect(inner_window, &inner)) return;
    if (EqualRect(&outer, &inner) || IsRectEmpty(&outer)) return;  // empty: the game is minimized
    SetWindowPos(inner_window, nullptr, 0, 0, outer.right, outer.bottom, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}
