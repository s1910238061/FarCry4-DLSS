// Programs can read the mouse and the keyboard in several ways. Far Cry 4 uses DirectInput
// while you play. Its menus also use window messages. So both are covered here.
#define DIRECTINPUT_VERSION 0x0800
#define INITGUID
#include "input.h"
#include "common.h"
#include "log.h"
#include "settings.h"

#include <dinput.h>
#include <string.h>
#include <initializer_list>

static volatile bool menu_is_open = false;
static int menu_key_for_directinput;  // DirectInput has its own numbers for keys

// Mouse movement, collected separately for each way. The same movement often arrives in
// several ways, and must not be counted twice.
static volatile LONG directinput_x, directinput_y, directinput_wheel;
static volatile LONG raw_input_x, raw_input_y, message_wheel;
static volatile bool directinput_is_used = false;

bool input_menu_is_open() { return menu_is_open; }

MouseMotion input_take_mouse_motion()
{
    const int x1 = InterlockedExchange(&directinput_x, 0), x2 = InterlockedExchange(&raw_input_x, 0);
    const int y1 = InterlockedExchange(&directinput_y, 0), y2 = InterlockedExchange(&raw_input_y, 0);
    const int wheel1 = InterlockedExchange(&directinput_wheel, 0), wheel2 = InterlockedExchange(&message_wheel, 0);

    MouseMotion motion;
    motion.x = directinput_is_used ? x1 : x2;
    motion.y = directinput_is_used ? y1 : y2;
    motion.wheel = wheel1 ? wheel1 : wheel2;
    return motion;
}


// ---- Keys for our own menu ----

static int simulated_key = 0;
void input_simulate_key(int key) { simulated_key = key; }

bool input_key_pressed(int key, bool repeat)
{
    const ULONGLONG FIRST_REPEAT_MS = 350, NEXT_REPEATS_MS = 90;
    static struct { bool is_down; ULONGLONG repeat_at; } keys[256];

    if (simulated_key == key)
    {
        simulated_key = 0;
        return true;
    }

    auto& state = keys[key];
    const bool was_down = state.is_down;
    state.is_down = game_is_in_front() && (GetAsyncKeyState(key) & 0x8000);
    if (!state.is_down) return false;

    const ULONGLONG now = GetTickCount64();
    if (!was_down)
    {
        state.repeat_at = now + FIRST_REPEAT_MS;
        return true;
    }
    if (repeat && now >= state.repeat_at)
    {
        state.repeat_at = now + NEXT_REPEATS_MS;
        return true;
    }
    return false;
}


// ---- DirectInput ----

static const BYTE PRESSED = 0x80;  // DirectInput marks a pressed key or button with this bit

static bool menu_uses_directinput_key(DWORD key)
{
    return key == DIK_UP || key == DIK_DOWN || key == DIK_LEFT || key == DIK_RIGHT || (int)key == menu_key_for_directinput;
}

typedef HRESULT (STDMETHODCALLTYPE* GetStateFunction)(IDirectInputDevice8A*, DWORD, void*);
typedef HRESULT (STDMETHODCALLTYPE* GetDataFunction)(IDirectInputDevice8A*, DWORD, DIDEVICEOBJECTDATA*, DWORD*, DWORD);

// Mouse and keyboard may have different function tables, so there can be several.
struct HookedDevice
{
    void** function_table;
    GetStateFunction get_state;
    GetDataFunction get_data;
};
static const int MOST_DEVICES = 4;
static HookedDevice hooked_devices[MOST_DEVICES];
static int hooked_device_count = 0;

static const HookedDevice& original_functions_of(IDirectInputDevice8A* device)
{
    void** table = *(void***)device;
    for (int i = 0; i < hooked_device_count; ++i)
        if (hooked_devices[i].function_table == table) return hooked_devices[i];
    return hooked_devices[0];
}

static int type_of(IDirectInputDevice8A* device)
{
    DIDEVCAPS capabilities = { sizeof capabilities };
    return SUCCEEDED(device->GetCapabilities(&capabilities)) ? GET_DIDEVICE_TYPE(capabilities.dwDevType) : 0;
}

// The game asks: what is the state of the device right now?
static HRESULT STDMETHODCALLTYPE our_get_state(IDirectInputDevice8A* device, DWORD size, void* state)
{
    const HRESULT result = original_functions_of(device).get_state(device, size, state);
    if (!menu_is_open || FAILED(result) || !state) return result;

    const int type = type_of(device);
    if (type == DI8DEVTYPE_MOUSE && size >= sizeof(DIMOUSESTATE))
    {
        const DIMOUSESTATE* mouse = (DIMOUSESTATE*)state;
        directinput_is_used = true;
        InterlockedAdd(&directinput_x, mouse->lX);
        InterlockedAdd(&directinput_y, mouse->lY);
        InterlockedAdd(&directinput_wheel, mouse->lZ);
        memset(state, 0, size);  // the game sees a mouse that doesn't move
    }
    else if (type == DI8DEVTYPE_KEYBOARD && size == 256)
    {
        BYTE* keys = (BYTE*)state;
        for (DWORD key = 0; key < 256; ++key)
            if (menu_uses_directinput_key(key)) keys[key] = 0;
    }
    return result;
}

// Returns true if the game must not see this event.
static bool take_mouse_event(const DIDEVICEOBJECTDATA& event, bool game_only_looks)
{
    const bool is_movement = event.dwOfs <= DIMOFS_Z;
    if (is_movement && !game_only_looks)
    {
        directinput_is_used = true;
        volatile LONG* sum = event.dwOfs == DIMOFS_X ? &directinput_x : event.dwOfs == DIMOFS_Y ? &directinput_y : &directinput_wheel;
        InterlockedAdd(sum, (LONG)event.dwData);
    }
    // Let the game know when a button is released. Otherwise it would think it is still held.
    return is_movement || (event.dwData & PRESSED);
}

// The game asks: what has happened since my last question?
static HRESULT STDMETHODCALLTYPE our_get_data(IDirectInputDevice8A* device, DWORD event_size, DIDEVICEOBJECTDATA* events,
                                              DWORD* count, DWORD flags)
{
    const HRESULT result = original_functions_of(device).get_data(device, event_size, events, count, flags);
    if (!menu_is_open || FAILED(result) || !events || !count || event_size < 16) return result;

    const int type = type_of(device);
    if (type != DI8DEVTYPE_MOUSE && type != DI8DEVTYPE_KEYBOARD) return result;

    // Go through the list and keep only the events that are meant for the game.
    const bool game_only_looks = (flags & DIGDD_PEEK) != 0;
    DWORD kept = 0;
    for (DWORD i = 0; i < *count; ++i)
    {
        auto* event = (DIDEVICEOBJECTDATA*)((BYTE*)events + i * event_size);
        const bool is_for_menu = type == DI8DEVTYPE_MOUSE
            ? take_mouse_event(*event, game_only_looks)
            : menu_uses_directinput_key(event->dwOfs) && (event->dwData & PRESSED);
        if (is_for_menu) continue;
        if (kept != i) memmove((BYTE*)events + kept * event_size, event, event_size);
        ++kept;
    }
    *count = kept;
    return result;
}

static void hook_device(IDirectInputDevice8A* device)
{
    const int GET_DEVICE_STATE = 9, GET_DEVICE_DATA = 10;  // positions in the function table
    void** table = *(void***)device;
    for (int i = 0; i < hooked_device_count; ++i)
        if (hooked_devices[i].function_table == table) return;
    if (hooked_device_count == MOST_DEVICES) return;

    HookedDevice& hooked = hooked_devices[hooked_device_count++];
    hooked.function_table = table;
    hooked.get_state = (GetStateFunction)table[GET_DEVICE_STATE];
    hooked.get_data = (GetDataFunction)table[GET_DEVICE_DATA];
    replace_pointer(&table[GET_DEVICE_STATE], (void*)&our_get_state);
    replace_pointer(&table[GET_DEVICE_DATA], (void*)&our_get_data);
}

// All devices of the same kind share one function table. So we create a mouse and a keyboard
// of our own, change their tables, and the game's devices are covered too.
static void hook_directinput()
{
    // Ask for Windows' own file. Our mod has the same name (see dinput8_exports.cpp).
    char path[MAX_PATH + 16];
    const UINT length = GetSystemDirectoryA(path, MAX_PATH);
    strcpy_s(path + length, sizeof path - length, "\\dinput8.dll");
    HMODULE library = GetModuleHandleA(path);
    if (!library) return;  // the game doesn't use it

    auto create = (decltype(&DirectInput8Create))GetProcAddress(library, "DirectInput8Create");
    if (!create) return;

    for (const IID& version : { IID_IDirectInput8A, IID_IDirectInput8W })  // the game may use either
    {
        ComPtr<IDirectInput8A> directinput;
        if (FAILED(create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, version, (void**)directinput.GetAddressOf(), nullptr))) continue;
        for (const GUID& kind : { GUID_SysMouse, GUID_SysKeyboard })
        {
            ComPtr<IDirectInputDevice8A> device;
            if (SUCCEEDED(directinput->CreateDevice(kind, &device, nullptr))) hook_device(device.Get());
        }
    }
    log_line("menu: hooked %d kinds of DirectInput device", hooked_device_count);
}


// ---- Window messages ----

static WNDPROC game_window_function;
static bool window_uses_unicode;

static bool menu_uses_key(int key)
{
    return key == VK_UP || key == VK_DOWN || key == VK_LEFT || key == VK_RIGHT || key == settings.menu_key;
}

// "Raw input" arrives as a message as well. Returns true if it is for the menu.
static bool take_raw_input(HRAWINPUT handle)
{
    RAWINPUT input;
    UINT size = sizeof input;
    if (GetRawInputData(handle, RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) == (UINT)-1) return false;

    if (input.header.dwType == RIM_TYPEKEYBOARD)
    {
        const bool is_release = (input.data.keyboard.Flags & RI_KEY_BREAK) != 0;
        return !is_release && menu_uses_key(input.data.keyboard.VKey);
    }
    if (input.header.dwType == RIM_TYPEMOUSE)
    {
        const RAWMOUSE& mouse = input.data.mouse;
        if (!(mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
        {
            InterlockedAdd(&raw_input_x, mouse.lLastX);
            InterlockedAdd(&raw_input_y, mouse.lLastY);
        }
        const USHORT releases = RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_UP | RI_MOUSE_MIDDLE_BUTTON_UP;
        return !(mouse.usButtonFlags & releases);
    }
    return false;
}

static bool message_is_for_menu(UINT message, WPARAM w, LPARAM l)
{
    switch (message)
    {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        return menu_uses_key((int)w);
    case WM_MOUSEWHEEL:
        InterlockedAdd(&message_wheel, GET_WHEEL_DELTA_WPARAM(w));
        return true;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDBLCLK:
        return true;
    case WM_INPUT:
        return take_raw_input((HRAWINPUT)l);
    }
    return false;
}

// Windows sends every message for the game's window here first.
static LRESULT CALLBACK our_window_function(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (menu_is_open && message_is_for_menu(message, w, l))
        return window_uses_unicode ? DefWindowProcW(window, message, w, l) : DefWindowProcA(window, message, w, l);

    return window_uses_unicode ? CallWindowProcW(game_window_function, window, message, w, l)
                               : CallWindowProcA(game_window_function, window, message, w, l);
}

static void hook_window(HWND window)
{
    window_uses_unicode = IsWindowUnicode(window) != 0;
    const auto get = window_uses_unicode ? GetWindowLongPtrW : GetWindowLongPtrA;
    const auto set = window_uses_unicode ? SetWindowLongPtrW : SetWindowLongPtrA;

    game_window_function = (WNDPROC)get(window, GWLP_WNDPROC);
    if (game_window_function) set(window, GWLP_WNDPROC, (LONG_PTR)&our_window_function);
}


// ---- Opening the menu ----

static int to_directinput_key(int key)
{
    const int number = MapVirtualKeyA(key, MAPVK_VK_TO_VSC) & 0x7f;
    // These keys exist a second time on the number pad. DirectInput adds 0x80 for the real ones.
    const bool exists_twice = key == VK_INSERT || key == VK_DELETE || key == VK_HOME || key == VK_END || key == VK_PRIOR || key == VK_NEXT;
    return exists_twice ? number | 0x80 : number;
}

void input_set_menu_open(bool open, HWND game_window)
{
    static bool is_hooked = false;
    if (open && !is_hooked && game_window)
    {
        is_hooked = true;
        menu_key_for_directinput = to_directinput_key(settings.menu_key);
        hook_window(game_window);
        hook_directinput();
    }
    input_take_mouse_motion();  // forget what happened before
    menu_is_open = open;
}
