#include "frame_statistics.h"
#include "dx12_presenter.h"

#include <dxgi1_6.h>
#include <math.h>
#include <algorithm>

Timeline real_frames, shown_pictures, monitor_refreshes;

void statistics_count_real_frame() { real_frames.add_now(); }
void statistics_count_shown_picture() { shown_pictures.add_now(); }


// ---- Timeline ----

// The list is a ring: when it is full, the oldest entry is overwritten.
void Timeline::add_now()
{
    times[added % CAPACITY] = time_in_ms();
    ++added;
}

double Timeline::time_of(int steps_back) const { return times[(added - 1 - steps_back) % CAPACITY]; }
double Timeline::interval(int steps_back) const { return time_of(steps_back) - time_of(steps_back + 1); }

Statistics calculate_statistics(const Timeline& timeline, double seconds)
{
    // Another thread may add entries while we read, so stay away from the oldest ones.
    static double intervals[Timeline::CAPACITY];
    const int available = std::min(timeline.count() - 1, Timeline::CAPACITY - 8);
    const double oldest = time_in_ms() - seconds * 1000;

    int count = 0;
    while (count < available && timeline.time_of(count + 1) >= oldest)
    {
        intervals[count] = timeline.interval(count);
        ++count;
    }

    Statistics result;
    if (count < 2) return result;

    for (int i = 0; i < count; ++i)
    {
        result.average_ms += intervals[i] / count;
        result.slowest_ms = std::max(result.slowest_ms, intervals[i]);
    }
    double sum_of_squares = 0;
    for (int i = 0; i < count; ++i)
    {
        const double difference = intervals[i] - result.average_ms;
        sum_of_squares += difference * difference;
    }
    result.spread_ms = sqrt(sum_of_squares / count);
    if (result.average_ms > 0) result.fps = 1000 / result.average_ms;
    return result;
}


// ---- Monitor ----

static std::atomic<bool> watching{ false };

static ComPtr<IDXGIOutput> find_monitor_of(HWND window)
{
    const HMONITOR wanted = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return nullptr;

    ComPtr<IDXGIAdapter1> graphics_card;
    for (UINT card = 0; factory->EnumAdapters1(card, graphics_card.ReleaseAndGetAddressOf()) == S_OK; ++card)
    {
        ComPtr<IDXGIOutput> monitor;
        for (UINT i = 0; graphics_card->EnumOutputs(i, monitor.ReleaseAndGetAddressOf()) == S_OK; ++i)
        {
            DXGI_OUTPUT_DESC description;
            if (SUCCEEDED(monitor->GetDesc(&description)) && description.Monitor == wanted) return monitor;
        }
    }
    return nullptr;
}

// Runs on its own thread, because it spends all its time waiting.
static DWORD WINAPI watch_monitor(void*)
{
    ComPtr<IDXGIOutput> monitor = find_monitor_of(dx12_window());
    if (!monitor) return 0;

    // The highest priority, or the game's threads would delay the measurement.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    while (watching && SUCCEEDED(monitor->WaitForVBlank())) monitor_refreshes.add_now();
    return 0;
}

void statistics_watch_monitor(bool on)
{
    static HANDLE thread = nullptr;
    if (on == watching || (on && !dx12_window())) return;

    if (thread)
    {
        watching = false;
        WaitForSingleObject(thread, 200);
        CloseHandle(thread);
        thread = nullptr;
    }
    watching = on;
    if (on) thread = CreateThread(nullptr, 0, watch_monitor, nullptr, 0, nullptr);
}


// ---- Processor ----

// How long a core did what, since Windows was started.
struct CoreTimes
{
    LARGE_INTEGER idle;
    LARGE_INTEGER kernel;  // includes idle
    LARGE_INTEGER user;
    LARGE_INTEGER unused[2];
    ULONG unused_count;
};

int measure_cores(float (&usage)[MOST_CORES])
{
    // Windows has no documented function for this, but programs have used this one for decades.
    typedef LONG (WINAPI* QueryFunction)(int, void*, ULONG, ULONG*);
    static const auto query = (QueryFunction)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQuerySystemInformation");
    const int PROCESSOR_TIMES = 8;

    static CoreTimes before[MOST_CORES];
    CoreTimes now[MOST_CORES];
    ULONG size = 0;
    if (!query || query(PROCESSOR_TIMES, now, sizeof now, &size) != 0) return 0;

    const int cores = (int)(size / sizeof(CoreTimes));
    for (int i = 0; i < cores; ++i)
    {
        const double idle = (double)(now[i].idle.QuadPart - before[i].idle.QuadPart);
        const double total = (double)(now[i].kernel.QuadPart - before[i].kernel.QuadPart + now[i].user.QuadPart - before[i].user.QuadPart);
        if (total > 0) usage[i] = (float)std::clamp(1 - idle / total, 0.0, 1.0);
        before[i] = now[i];
    }
    return cores;
}
