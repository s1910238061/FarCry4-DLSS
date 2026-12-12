// Functions for a test program that stands in for the game. The game itself never calls them.
// Their public names are set in exports.def.
#include "frame_statistics.h"
#include "input.h"
#include "low_resolution.h"
#include "menu.h"
#include "speed_test.h"
#include "upscaler.h"

#include <math.h>
#include <stdio.h>
#include <algorithm>

extern "C" void test_toggle_mode() { toggle_mode(); }
extern "C" void test_press_key(int key) { input_simulate_key(key); }
extern "C" void test_move_mouse(int x, int y, int button) { menu_simulate_mouse(x, y, button != 0); }
extern "C" void test_use_fake_game(int** settings_pointer) { low_resolution_use_fake_game(settings_pointer); }
extern "C" void test_start_speed_test(int) { speed_test_start(); }

// start = 1 begins to count. start = 0 prints how even the shown pictures were since then.
extern "C" void test_measure_frames(int start)
{
    static int first = 0;
    if (start) { first = shown_pictures.count(); return; }

    const int counted = shown_pictures.count() - first;
    const int intervals = std::min(counted, Timeline::CAPACITY - 2) - 1;
    if (intervals < 2) return;

    double sum = 0, shortest = 1e9, longest = 0;
    for (int i = 0; i < intervals; ++i)
    {
        const double ms = shown_pictures.interval(i);
        sum += ms;
        shortest = std::min(shortest, ms);
        longest = std::max(longest, ms);
    }
    const double average = sum / intervals;

    double sum_of_squares = 0;
    int uneven = 0;
    for (int i = 0; i < intervals; ++i)
    {
        const double difference = shown_pictures.interval(i) - average;
        sum_of_squares += difference * difference;
        if (fabs(difference) > 1) ++uneven;
    }

    const Statistics monitor = calculate_statistics(monitor_refreshes, 2);
    printf("monitor %.2f fps, spread %.3f, slowest %.2f\n", monitor.fps, monitor.spread_ms, monitor.slowest_ms);
    printf("counted %d, shown: %.2f fps, %.3f ms, spread %.3f, shortest %.3f, longest %.3f, more than 1 ms off: %d of %d\n", counted,
           1000 / average, average, sqrt(sum_of_squares / intervals), shortest, longest, uneven, intervals);
    fflush(stdout);
}
