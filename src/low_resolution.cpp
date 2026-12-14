// Far Cry 4 can draw its 3D scene at a lower resolution and enlarge it before the
// interface is drawn. The game calls this "SubResolution". It was made for consoles; the
// PC version still contains the code but offers no way to switch it on. We switch it on by
// writing three numbers into the game's own settings in memory.
#include "low_resolution.h"
#include "log.h"

#include <stddef.h>
#include <string.h>

// The part of the game's video settings that we know.
struct GameVideoSettings
{
    BYTE unknown_1[0x20];
    int window_width;
    int window_height;
    BYTE unknown_2[0x38];
    int sub_resolution_enabled;
    int sub_resolution_width;
    int sub_resolution_height;
};
static_assert(offsetof(GameVideoSettings, window_width) == 0x20, "must match the game");
static_assert(offsetof(GameVideoSettings, sub_resolution_enabled) == 0x60, "must match the game");

static GameVideoSettings** game_settings;  // where the game keeps the address of its settings
static bool searched;

// Finds the settings by looking for the machine code that reads them:
//     mov rdx, [address of the settings]
//     ...
//     cmp dword ptr [rdx+60h], 0
//     mov r8d, [rdx+64h]
//     mov r9d, [rdx+68h]
// Searching, instead of using a fixed address, also works if an update moved the code.
static void find_game_settings()
{
    if (searched) return;
    searched = true;

    BYTE* game = (BYTE*)GetModuleHandleA("FC64.dll");
    if (!game) return;

    static const BYTE READS_SUB_RESOLUTION[] = { 0x83, 0x7a, 0x60, 0x00, 0x44, 0x8b, 0x42, 0x64, 0x44, 0x8b, 0x4a, 0x68 };
    const size_t LENGTH = sizeof READS_SUB_RESOLUTION;

    auto* headers = (IMAGE_NT_HEADERS*)(game + ((IMAGE_DOS_HEADER*)game)->e_lfanew);
    auto* section = IMAGE_FIRST_SECTION(headers);
    BYTE* found = nullptr;
    int times_found = 0;

    for (int i = 0; i < headers->FileHeader.NumberOfSections; ++i, ++section)
    {
        if (memcmp(section->Name, ".text", 6) != 0) continue;  // ".text" is where the code is
        BYTE* position = game + section->VirtualAddress;
        BYTE* end = position + section->Misc.VirtualSize - LENGTH;
        for (; position < end; ++position)
        {
            position = (BYTE*)memchr(position, READS_SUB_RESOLUTION[0], end - position);
            if (!position) break;
            if (memcmp(position, READS_SUB_RESOLUTION, LENGTH) == 0) { found = position; ++times_found; }
        }
    }

    // Only trust a unique match. Then go back to the "mov rdx, [...]" in front of it. It
    // stores the address as a distance from the next instruction.
    if (times_found == 1)
        for (BYTE* code = found - 7; code > found - 48; --code)
            if (code[0] == 0x48 && code[1] == 0x8b && code[2] == 0x15)
            {
                const int distance = *(int*)(code + 3);
                game_settings = (GameVideoSettings**)(code + 7 + distance);
                break;
            }

    if (game_settings) log_line("lower resolution: found the game's setting");
    else log_line("lower resolution: not found in this version of the game (%d places)", times_found);
}

bool low_resolution_is_possible()
{
    find_game_settings();
    return game_settings != nullptr;
}

void low_resolution_set(Size render_size, Size window_size)
{
    static bool switched_on_by_us = false;

    find_game_settings();
    if (!game_settings || !*game_settings) return;
    GameVideoSettings& game = **game_settings;

    if (render_size.is_empty())
    {
        if (switched_on_by_us) game.sub_resolution_enabled = 0;
        switched_on_by_us = false;
        return;
    }

    // A safety check: if we look at the right memory, it contains the size of the window.
    if (game.window_width != (int)window_size.width || game.window_height != (int)window_size.height)
    {
        static int times_logged = 0;
        if (times_logged++ < 3)
            log_line("lower resolution: the game's setting says %dx%d, the picture is %ux%u",
                     game.window_width, game.window_height, window_size.width, window_size.height);

        // The game is changing its resolution. Our old numbers would leave a small picture in the corner.
        if (switched_on_by_us) game.sub_resolution_enabled = 0;
        switched_on_by_us = false;
        return;
    }

    game.sub_resolution_width = render_size.width;
    game.sub_resolution_height = render_size.height;
    game.sub_resolution_enabled = 1;
    switched_on_by_us = true;
}

void low_resolution_use_fake_game(int** settings_pointer)
{
    game_settings = (GameVideoSettings**)settings_pointer;
    searched = true;
}
