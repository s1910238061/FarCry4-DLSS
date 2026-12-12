// The wait is placed right before a frame is shown. The frame is finished at that point and
// waits for its turn. So the pictures appear evenly, even if the game needs a different time
// for each of them. (Many limiters wait after showing a frame. That only makes it even when
// the game *starts* to work on a frame.)
#include "frame_limiter.h"
#include "common.h"
#include "settings.h"
#include "speed_test.h"

// Sleeping is not exact, so wake up a little earlier and wait for the rest in a loop.
static const double WAKE_UP_EARLY_MS = 0.7;

static void sleep_for(double ms)
{
    static HANDLE timer = nullptr;
    if (!timer)
    {
        timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);  // Windows before 2018
    }
    if (!timer || ms <= 0) return;

    LARGE_INTEGER duration;
    duration.QuadPart = -(LONGLONG)(ms * 10000);  // in 100 nanoseconds; negative means "from now"
    if (SetWaitableTimer(timer, &duration, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 100);
}

void frame_limiter_wait(int pictures)
{
    static double next_frame = 0;  // when the next frame may be shown

    const bool reflex_does_it = pictures > 1 && settings.reflex_limits_frames;
    if (!settings.frame_limit || speed_test_is_running() || reflex_does_it)
    {
        next_frame = 0;
        return;
    }

    const double interval = 1000.0 * pictures / settings.frame_limit;
    const double now = time_in_ms();
    if (!next_frame || now >= next_frame)
    {
        // This frame is late. Show it at once and count from here. Trying to catch up would
        // only make the next frames uneven as well.
        next_frame = now + interval;
        return;
    }

    sleep_for(next_frame - now - WAKE_UP_EARLY_MS);
    while (time_in_ms() < next_frame) YieldProcessor();
    next_frame += interval;
}
