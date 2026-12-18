#include "settings.h"
#include "log.h"

#include <windows.h>
#include <stdio.h>
#include <string.h>

Settings settings;

static char mod_folder[MAX_PATH];
static char ini_path[MAX_PATH + 16];

static const char* const INI_SECTION = "dlaa";

static const struct { const char* name; int key; } KEYS[] = {
    { "Insert", VK_INSERT }, { "Delete", VK_DELETE }, { "Home", VK_HOME }, { "End", VK_END },
    { "PageUp", VK_PRIOR }, { "PageDown", VK_NEXT },
    { "F1", VK_F1 }, { "F2", VK_F2 }, { "F3", VK_F3 }, { "F4", VK_F4 }, { "F5", VK_F5 }, { "F6", VK_F6 },
    { "F7", VK_F7 }, { "F8", VK_F8 }, { "F9", VK_F9 }, { "F10", VK_F10 }, { "F11", VK_F11 }, { "F12", VK_F12 },
};

const char* key_name(int key)
{
    for (const auto& entry : KEYS)
        if (entry.key == key) return entry.name;
    return "?";
}

static int read_key(const char* name, int key_if_missing)
{
    char text[32];
    GetPrivateProfileStringA(INI_SECTION, name, "", text, sizeof text, ini_path);
    for (const auto& entry : KEYS)
        if (!_stricmp(entry.name, text)) return entry.key;
    return key_if_missing;
}

int settings_read(const char* name, int value_if_missing)
{
    return (int)GetPrivateProfileIntA(INI_SECTION, name, value_if_missing, ini_path);
}

void settings_save(const char* name, int value)
{
    char text[16];
    sprintf_s(text, "%d", value);
    WritePrivateProfileStringA(INI_SECTION, name, text, ini_path);
}

const char* settings_folder() { return mod_folder; }

// Reads a number that must lie between lowest and highest. Anything else counts as missing.
static int read_in_range(const char* name, int lowest, int highest, int value_if_missing)
{
    const int value = settings_read(name, value_if_missing);
    return value >= lowest && value <= highest ? value : value_if_missing;
}

void settings_load(const char* folder)
{
    strcpy_s(mod_folder, folder);
    sprintf_s(ini_path, "%sdlaa.ini", folder);

    settings.mode = (Mode)read_in_range("enabled", 0, 2, 0);
    if (settings.mode != Mode::Off) settings.last_active_mode = settings.mode;

    settings.quality = read_in_range("quality", 0, 3, 0);
    settings.sharpness = read_in_range("sharpness", 0, 10, 5);
    settings.model = settings_read("model", 11);
    const bool model_is_offered = settings.model == 5 || settings.model == 6 || settings.model == 10 ||
                                  settings.model == 12 || settings.model == 13;
    if (!model_is_offered) settings.model = 11;
    settings.frame_limit = read_in_range("fps_limit", 20, 1000, 0);
    settings.generated_frames = read_in_range("framegen", 0, 2, 0);
    settings.show_overlay = settings_read("hud", 0) != 0;
    settings.developer_keys = settings_read("dev", 0) != 0;

    settings.menu_key = read_key("menu_key", VK_INSERT);
    settings.compare_key = read_key("toggle_key", VK_F8);
    settings.sharper_textures = settings_read("textures", 1) != 0;
    settings.reflex_limits_frames = settings_read("fg_limiter", 0) != 0;
    settings.log_streamline = settings_read("fg_log", 0) != 0;
}


// ---- CrashGuard ----

static const int GOOD_FRAMES_NEEDED = 300;

bool CrashGuard::crashed_last_time()
{
    if (!settings_read(note, 0)) return false;
    settings_save(note, 0);
    return true;
}

void CrashGuard::begin()
{
    running = true;
    good_frames = 0;
    settings_save(note, 1);
}

void CrashGuard::count_good_frame()
{
    if (running && ++good_frames > GOOD_FRAMES_NEEDED) end();
}

void CrashGuard::end()
{
    if (!running) return;
    running = false;
    settings_save(note, 0);
}
