// Why this mod is called "dinput8.dll"
//
// Far Cry 4 uses DirectInput for mouse and keyboard, so it loads a file called dinput8.dll.
// Windows looks for it in the game's folder first. Normally there is none, and Windows takes
// its own. If our file is there, it is loaded instead. That way the mod gets into the game
// without changing or replacing any of its files.
//
// In return we have to do what the real dinput8.dll does. That is easy: the functions below
// pass every call on to it. The names that other programs see are set in exports.def.
#include <windows.h>
#include <string.h>

static FARPROC real_function(const char* name)
{
    static HMODULE real_dinput8 = nullptr;
    if (!real_dinput8)
    {
        // The full path is important. With just "dinput8.dll" we would find ourselves.
        char path[MAX_PATH + 16];
        const UINT length = GetSystemDirectoryA(path, MAX_PATH);
        strcpy_s(path + length, sizeof path - length, "\\dinput8.dll");
        real_dinput8 = LoadLibraryA(path);
    }
    return real_dinput8 ? GetProcAddress(real_dinput8, name) : nullptr;
}

extern "C" HRESULT WINAPI our_DirectInput8Create(HINSTANCE program, DWORD version, REFIID interface_id, void** result, IUnknown* outer)
{
    typedef HRESULT (WINAPI* Function)(HINSTANCE, DWORD, REFIID, void**, IUnknown*);
    const auto real = (Function)real_function("DirectInput8Create");
    return real ? real(program, version, interface_id, result, outer) : E_FAIL;
}

extern "C" HRESULT WINAPI our_DllGetClassObject(REFCLSID class_id, REFIID interface_id, void** result)
{
    typedef HRESULT (WINAPI* Function)(REFCLSID, REFIID, void**);
    const auto real = (Function)real_function("DllGetClassObject");
    return real ? real(class_id, interface_id, result) : E_FAIL;
}

extern "C" HRESULT WINAPI our_DllCanUnloadNow()
{
    return S_FALSE;  // "no": the mod has to stay until the game closes
}
