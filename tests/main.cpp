// Start here. One run of this program does one check:
//
//     FarCry4.exe picture-dlaa
//
// run_tests.bat does all of them. The mod only starts in a program with the name FarCry4.exe.
#include "checks.h"
#include "game.h"

#include <stdio.h>
#include <string.h>

// The picture limits are a little above what version 0.2.1 reaches with model K.
static const struct { const char* name; const char* ini; bool (*run)(); } CHECKS[] = {
    { "picture-dlaa", "enabled=1\nsharpness=0", [] { return check_picture(0.014, 0.020); } },
    { "picture-quality", "enabled=2\nquality=0\nsharpness=0", [] { return check_picture(0.020, 0.029); } },
    { "picture-performance", "enabled=2\nquality=2\nsharpness=0", [] { return check_picture(0.022, 0.027); } },
    { "picture-ultra", "enabled=2\nquality=3\nsharpness=0", [] { return check_picture(0.023, 0.032); } },
    // The newer models, each with the quality NVIDIA made it for. Same limits as K, they should not be worse.
    { "picture-performance-m", "enabled=2\nquality=2\nsharpness=0\nmodel=13", [] { return check_picture(0.022, 0.027); } },
    { "picture-ultra-l", "enabled=2\nquality=3\nsharpness=0\nmodel=12", [] { return check_picture(0.023, 0.032); } },
    { "state-dlaa", "enabled=1", check_state },
    { "state-dlss", "enabled=2\nquality=2", check_state },
    { "numbers-dlaa", "enabled=1", check_numbers },
    { "numbers-dlss", "enabled=2\nquality=2", check_numbers },
    { "textures-dlaa", "enabled=1", [] { return check_textures(3); } },
    { "textures-dlss", "enabled=2\nquality=2", [] { return check_textures(2); } },
    { "pace", "enabled=2\nquality=2\nfps_limit=60", check_pace },
    { "pace-dx12", "enabled=2\nquality=2\nfps_limit=60\ndx12=1", check_pace_dx12 },
    { "fullscreen-dx12", "enabled=2\nquality=2\ndx12=1", check_fullscreen },
    { "swap-chains", "enabled=2\nquality=2", check_swap_chains },
    { "menu", "enabled=2\nquality=2\nhud=1", check_menu },
};

int main(int count, char** arguments)
{
    for (const auto& check : CHECKS)
    {
        if (count != 2 || strcmp(arguments[1], check.name) != 0) continue;
        if (!game_start(check.ini)) return 2;

        bool passed = check.run();
        const HRESULT device = game_device()->GetDeviceRemovedReason();
        if (FAILED(device))
        {
            printf("   the graphics card stopped working: %08lx\n", device);
            passed = false;
        }
        printf("%s %s\n", passed ? "PASSED" : "FAILED", check.name);
        fflush(stdout);
        ExitProcess(passed ? 0 : 1);
    }

    printf("Use it with one of these:\n");
    for (const auto& check : CHECKS) printf("   %s\n", check.name);
    return 2;
}
