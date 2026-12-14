// Start here. Windows calls DllMain when the game loads the mod.
#include "common.h"
#include "fur_motion.h"
#include "ground_detail.h"
#include "log.h"
#include "present_hook.h"
#include "settings.h"

#include <string.h>

static char mod_folder[MAX_PATH];

// "C:\Games\Far Cry 4\bin\FarCry4.exe" becomes "FarCry4.exe"
static char* file_name_in(char* path)
{
    char* last_backslash = strrchr(path, '\\');
    return last_backslash ? last_backslash + 1 : path;
}

static bool is_far_cry_4()
{
    char program[MAX_PATH];
    GetModuleFileNameA(nullptr, program, MAX_PATH);
    return _stricmp(file_name_in(program), "FarCry4.exe") == 0;
}

static void remember_mod_folder(HINSTANCE mod)
{
    GetModuleFileNameA(mod, mod_folder, MAX_PATH);
    *file_name_in(mod_folder) = 0;  // end the text where the file name begins
}

static void stay_off_after_crash()
{
    CrashGuard guard("starting");
    if (!guard.crashed_last_time()) return;
    settings.mode = Mode::Off;
    settings_save("enabled", 0);
    log_line("the game closed while DLSS or DLAA was starting last time, so it stays off; switch it on in the menu to try again");
}

// Early versions of this mod were installed in place of the game's TXAA file. Two at once
// would get in each other's way, so this one leaves the work to the old one.
static bool old_version_is_installed()
{
    HMODULE txaa = nullptr;
    for (int attempt = 0; attempt < 600 && !txaa; ++attempt)  // wait until the game has loaded it
    {
        if (attempt > 0) Sleep(100);
        txaa = GetModuleHandleA("GFSDK_TXAA.win64.dll");
    }
    return txaa && GetProcAddress(txaa, "dlaa_toggle");
}

// Runs next to the game, so that the game doesn't have to wait for us.
static DWORD WINAPI start_mod(void*)
{
    if (old_version_is_installed()) return 0;

    log_open(mod_folder);
    settings_load(mod_folder);
    stay_off_after_crash();
    log_line("mod started, %s", settings.mode == Mode::Off ? "off" : "on (last choice in the menu)");

    present_hook_install();
    fur_motion_install();
    ground_detail_install();
    present_hook_start();
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE mod, DWORD reason, void*)
{
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(mod);

    // Other programs in the same folder, such as the map editor, load this file as well. For
    // them it only passes on the calls to dinput8.dll.
    if (!is_far_cry_4()) return TRUE;

    remember_mod_folder(mod);

    // Windows allows very little inside DllMain. Everything else happens on a new thread.
    HANDLE thread = CreateThread(nullptr, 0, start_mod, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
    return TRUE;
}
