#include "overlay.h"
#include "frame_generation.h"
#include "frame_statistics.h"
#include "settings.h"

#include "imgui.h"

#include <math.h>
#include <stdio.h>
#include <algorithm>

static const ImVec4 GREEN(0.5f, 0.9f, 0.5f, 1), YELLOW(1, 0.8f, 0.35f, 1), RED(1, 0.45f, 0.35f, 1);
static const int MOST_SHOWN_CORES = 8;

// What the overlay shows. Calculated twice a second, so that it can be read.
struct Content
{
    Statistics real, shown;
    bool has_generated_pictures = false;

    Statistics pacing;                      // what "Pacing" and the line are about
    const Timeline* line = &shown_pictures;
    double line_scale = 1;

    float core_usage[MOST_CORES] = {};
    int shown_cores[MOST_SHOWN_CORES] = {};
    int shown_core_count = 0;
};
static Content content;


// ---- Collecting ----

static void choose_source_of_pacing()
{
    const Statistics monitor = calculate_statistics(monitor_refreshes, 1);
    const bool monitor_follows = monitor.fps > 0 && fabs(monitor.fps / content.shown.fps - 1) < 0.04;
    content.line_scale = 1;

    if (monitor_follows)
    {
        // The best source: the monitor refreshes once for every picture.
        content.line = &monitor_refreshes;
        content.pacing = monitor;
        if (content.has_generated_pictures) content.shown = monitor;
    }
    else if (content.has_generated_pictures)
    {
        // Use the real frames, divided by the number of pictures shown for each one.
        content.line = &real_frames;
        content.pacing = content.real;
        content.line_scale = content.real.fps / content.shown.fps;
        content.pacing.average_ms *= content.line_scale;
        content.pacing.spread_ms *= content.line_scale;
        content.pacing.slowest_ms *= content.line_scale;
    }
    else
    {
        content.line = &shown_pictures;
        content.pacing = content.shown;
    }
}

// If someone limited the game to a few cores, show those. Otherwise the four busiest.
static void choose_cores(int core_count)
{
    DWORD_PTR allowed_cores = 0, all_cores = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &allowed_cores, &all_cores);

    int allowed[MOST_CORES], everyone[MOST_CORES];
    int allowed_count = 0;
    for (int i = 0; i < core_count; ++i)
    {
        everyone[i] = i;
        if ((allowed_cores >> i) & 1) allowed[allowed_count++] = i;
    }

    if (allowed_count <= MOST_SHOWN_CORES && allowed_count < core_count)
    {
        content.shown_core_count = allowed_count;
        std::copy(allowed, allowed + allowed_count, content.shown_cores);
        return;
    }

    const int count = std::min(core_count, 4);
    std::partial_sort(everyone, everyone + count, everyone + core_count,
                      [](int a, int b) { return content.core_usage[a] > content.core_usage[b]; });
    std::sort(everyone, everyone + count);
    content.shown_core_count = count;
    std::copy(everyone, everyone + count, content.shown_cores);
}

static void update_content()
{
    static ULONGLONG next_update = 0;
    const ULONGLONG now = GetTickCount64();
    if (now < next_update) return;
    next_update = now + 500;

    content.real = calculate_statistics(real_frames, 1);
    content.shown = calculate_statistics(shown_pictures, 1);
    content.has_generated_pictures = content.shown.fps > content.real.fps * 1.2;
    choose_source_of_pacing();
    choose_cores(measure_cores(content.core_usage));
}


// ---- Drawing ----

static void draw_frame_rates(float column_2, float column_3)
{
    ImGui::TextUnformatted("Real");
    ImGui::SameLine(column_2);
    ImGui::Text("%.0f fps", content.real.fps);
    ImGui::SameLine(column_3);
    ImGui::TextDisabled("%.1f ms", content.real.average_ms);

    ImGui::TextUnformatted("With fakes");
    ImGui::SameLine(column_2);
    if (content.has_generated_pictures)
    {
        ImGui::Text("%.0f fps", content.shown.fps);
        ImGui::SameLine(column_3);
        ImGui::TextDisabled("%.1f ms  (%.0fx)", content.shown.average_ms, content.shown.fps / content.real.fps);
    }
    else if (!settings.generated_frames || frame_generation_status() != FrameGenerationStatus::Ready) ImGui::TextDisabled("frame generation off");
    else if (!frame_generation_is_running()) ImGui::TextDisabled("paused (no 3D scene)");
    else if (!game_is_in_front()) ImGui::TextDisabled("paused (window not active)");  // NVIDIA does this
    else ImGui::TextColored(RED, "on, but none arrive");

    const double unevenness = content.pacing.average_ms > 0 ? content.pacing.spread_ms / content.pacing.average_ms : 0;
    const ImVec4 color = unevenness < 0.12 ? GREEN : unevenness < 0.3 ? YELLOW : RED;
    ImGui::TextUnformatted("Pacing");
    ImGui::SameLine(column_2);
    ImGui::TextColored(color, "+-%.1f ms", content.pacing.spread_ms);
    ImGui::SameLine(column_3);
    ImGui::TextDisabled("slowest %.1f ms", content.pacing.slowest_ms);
}

// Our measurement of the monitor is not exact: it is off by up to 0.4 ms even if the
// pictures are perfectly even. Leave that much out, or the line would show our own error.
static double without_measuring_error(double ms)
{
    const double ERROR_MS = 0.4;
    const double difference = ms - content.pacing.average_ms;
    if (fabs(difference) < ERROR_MS) return content.pacing.average_ms;
    return difference > 0 ? ms - ERROR_MS : ms + ERROR_MS;
}

// A line through the intervals between the pictures, the newest at the right. Even frames
// make a straight line.
static void draw_line(float text_size)
{
    const int MOST_POINTS = 240;
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x, height = text_size * 3.2f;
    const double highest_ms = content.pacing.average_ms > 0 ? content.pacing.average_ms * 2.5 : 40;
    const auto y_of = [&](double ms) { return corner.y + height - (float)std::clamp(ms / highest_ms, 0.0, 1.0) * height; };
    ImGui::Dummy(ImVec2(width, height));

    ImDrawList* drawing = ImGui::GetWindowDrawList();
    const float average_y = y_of(content.pacing.average_ms);
    drawing->AddRectFilled(corner, ImVec2(corner.x + width, corner.y + height), IM_COL32(0, 0, 0, 110));
    drawing->AddLine(ImVec2(corner.x, average_y), ImVec2(corner.x + width, average_y), IM_COL32(255, 255, 255, 50));

    static ImVec2 points[MOST_POINTS];
    const int count = std::min(content.line->count() - 1, MOST_POINTS);
    for (int i = 0; i < count; ++i)
    {
        double ms = content.line->interval(i) * content.line_scale;
        if (content.line == &monitor_refreshes) ms = without_measuring_error(ms);
        points[i] = ImVec2(corner.x + width - width * i / (MOST_POINTS - 1), y_of(ms));
    }
    if (count > 1) drawing->AddPolyline(points, count, IM_COL32(120, 220, 130, 255), 0, std::max(1.0f, text_size / 14));
}

static void draw_cores(float text_size)
{
    const int PER_LINE = 4;
    const float gap = text_size * 0.3f;
    const float width = ImGui::GetContentRegionAvail().x / PER_LINE - gap;
    const float height = ImGui::GetTextLineHeight() + text_size * 0.2f;
    ImDrawList* drawing = ImGui::GetWindowDrawList();

    ImGui::TextUnformatted("CPU cores");
    for (int i = 0; i < content.shown_core_count; ++i)
    {
        const int position_in_line = i % PER_LINE;
        if (position_in_line > 0) ImGui::SameLine(text_size * 0.5f + position_in_line * (width + gap));

        const int core = content.shown_cores[i];
        const float usage = content.core_usage[core];
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        const ImU32 color = usage > 0.9f ? IM_COL32(200, 70, 50, 200) : IM_COL32(60, 130, 80, 200);
        drawing->AddRectFilled(corner, ImVec2(corner.x + width, corner.y + height), IM_COL32(255, 255, 255, 25));
        drawing->AddRectFilled(corner, ImVec2(corner.x + width * usage, corner.y + height), color);

        char text[16];
        sprintf_s(text, "%d: %.0f%%", core, usage * 100);
        drawing->AddText(ImVec2(corner.x + text_size * 0.15f, corner.y), IM_COL32_WHITE, text);
        ImGui::Dummy(ImVec2(width, height));
    }
}

void overlay_draw(float text_size, float screen_width)
{
    statistics_watch_monitor(true);
    update_content();

    // In the upper right corner, a little lower than NVIDIA's own overlay.
    ImGui::SetNextWindowPos(ImVec2(screen_width - text_size, text_size * 2.6f), ImGuiCond_Always, ImVec2(1, 0));
    ImGui::SetNextWindowSize(ImVec2(text_size * 17, 0));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##overlay", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);
    draw_frame_rates(text_size * 5.2f, text_size * 9.6f);
    draw_line(text_size);
    draw_cores(text_size);
    ImGui::End();
}

void overlay_switched_off() { statistics_watch_monitor(false); }
