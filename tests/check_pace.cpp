// The game's processor needs a different time for every frame here. With the frame limit, the
// pictures still have to appear evenly.
#include "checks.h"
#include "game.h"

#include <math.h>
#include <share.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void keep_processor_busy(double ms)
{
    const double began = time_in_ms();
    while (time_in_ms() - began < ms) YieldProcessor();
}

bool check_pace()
{
    const int FRAMES = 300, WARM_UP = 100;
    const ViewNumbers view = scene_camera(0, game_render_size());
    auto measure = mod_function<void (*)(int)>("hud_test");

    double previous = 0, sum = 0, sum_of_squares = 0;
    for (int i = -WARM_UP; i < FRAMES; ++i)
    {
        if (i == 0) measure(1);
        keep_processor_busy(5 + 7.0 * rand() / RAND_MAX);
        game_draw_frame(view);
        game_show();

        const double now = time_in_ms();
        if (i >= 0)
        {
            sum += now - previous;
            sum_of_squares += (now - previous) * (now - previous);
        }
        previous = now;
    }
    measure(0);  // prints what the mod itself has measured

    const double average = sum / FRAMES;
    const double spread = sqrt(fmax(0, sum_of_squares / FRAMES - average * average));
    printf("   %.2f fps (want 60), spread %.2f ms (want less than 1)\n", 1000 / average, spread);
    return fabs(1000 / average - 60) < 0.6 && spread < 1;
}

// If DirectX 12 can't be used, the mod goes on with DirectX 11. Only its log tells.
static bool log_contains(const char* text)
{
    FILE* file = _fsopen("dlaa.log", "r", _SH_DENYNO);  // the mod still has it open
    if (!file) return false;
    char line[500];
    bool found = false;
    while (!found && fgets(line, sizeof line, file)) found = strstr(line, text) != nullptr;
    fclose(file);
    return found;
}

bool check_pace_dx12()
{
    const bool even = check_pace();
    const bool used_dx12 = log_contains("showing the game through D3D12");
    if (!used_dx12) printf("   DirectX 12 WAS NOT USED, see dlaa.log\n");
    return even && used_dx12;
}
