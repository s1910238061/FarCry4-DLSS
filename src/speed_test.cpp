#include "speed_test.h"
#include "common.h"
#include "log.h"
#include "settings.h"
#include "upscaler.h"

#include <stdio.h>

static const struct { Mode mode; int quality; const char* name; } STEPS[] = {
    { Mode::Off, 0, "Off" },
    { Mode::DLAA, 0, "DLAA" },
    { Mode::DLSS, 0, "DLSS Quality" },
    { Mode::DLSS, 2, "DLSS Performance" },
    { Mode::DLSS, 3, "DLSS Ultra Performance" },
};
static const int STEP_COUNT = 5;
static const int ROUNDS = 2;
static const int NOT_RUNNING = -1;

static const double SETTLING_MS = 1500;         // ignore the time right after a change
static const double TEST_STEP_MS = 4000;
static const double NORMAL_REPORT_MS = 15000;

static int step = NOT_RUNNING;
static Mode mode_before;
static int quality_before;

bool speed_test_is_running() { return step != NOT_RUNNING; }
const char* speed_test_current_mode() { return speed_test_is_running() ? STEPS[step % STEP_COUNT].name : nullptr; }

static void use_step(int number)
{
    settings.quality = STEPS[number % STEP_COUNT].quality;
    choose_mode(STEPS[number % STEP_COUNT].mode);
}

void speed_test_start()
{
    if (speed_test_is_running()) return;
    log_line("speed test started, model %c", 'A' + settings.model - 1);
    mode_before = settings.mode;
    quality_before = settings.quality;
    step = 0;
    use_step(step);
}

static void go_to_next_step()
{
    if (++step < STEP_COUNT * ROUNDS) { use_step(step); return; }

    step = NOT_RUNNING;
    settings.quality = quality_before;
    choose_mode(mode_before);
    log_line("speed test finished");
    MessageBeep(MB_ICONASTERISK);
}

void speed_test_frame(double present_ms)
{
    struct Measurement
    {
        double changed_at = 0;    // when the mode was chosen
        double began_at = 0;
        double last_frame = 0;
        int frames = 0;
        double time_in_present = 0;
        double slowest_frame = 0;
    };
    static Measurement measurement;
    static Mode measured_mode;
    static int measured_quality;

    const double now = time_in_ms();
    if (!measurement.changed_at || settings.mode != measured_mode || settings.quality != measured_quality)
    {
        measured_mode = settings.mode;
        measured_quality = settings.quality;
        measurement = Measurement();
        measurement.changed_at = measurement.last_frame = now;
        return;
    }

    const double frame_time = now - measurement.last_frame;
    measurement.last_frame = now;
    if (now - measurement.changed_at < SETTLING_MS) return;
    if (!measurement.began_at) { measurement.began_at = now; return; }

    ++measurement.frames;
    measurement.time_in_present += present_ms;
    if (frame_time > measurement.slowest_frame) measurement.slowest_frame = frame_time;

    const double duration = now - measurement.began_at;
    if (duration < (speed_test_is_running() ? TEST_STEP_MS : NORMAL_REPORT_MS)) return;

    const char* mode = settings.mode == Mode::Off ? "Off" : settings.mode == Mode::DLAA ? "DLAA" : "DLSS";
    const char* quality = settings.mode == Mode::DLSS ? quality_name(settings.quality) : "";

    // Only measured while the menu is open or the speed test runs.
    char dlss_time[40] = "not measured";
    if (upscaler_gpu_time() > 0) sprintf_s(dlss_time, "%.2f ms", upscaler_gpu_time());

    log_line("speed%s: %s%s%s, %.1f fps, slowest frame %.1f ms, of %.2f ms per frame %.2f waiting in Present, DLSS on the graphics card: %s",
             speed_test_is_running() ? " test" : "", mode, *quality ? " " : "", quality, measurement.frames * 1000 / duration, measurement.slowest_frame,
             duration / measurement.frames, measurement.time_in_present / measurement.frames, dlss_time);

    measurement = Measurement();
    if (speed_test_is_running()) go_to_next_step();
}
