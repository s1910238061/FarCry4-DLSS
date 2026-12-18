// The menu is drawn with the library "Dear ImGui". With it there are no buttons that exist
// for a long time. Instead the whole menu is described again in every frame, and a function
// like ImGui::Checkbox both draws the box and returns true if it was clicked just now.
#include "menu.h"
#include "frame_generation.h"
#include "input.h"
#include "low_resolution.h"
#include "overlay.h"
#include "scene_finder.h"
#include "screenshots.h"
#include "settings.h"
#include "speed_test.h"
#include "upscaler.h"

#include "imgui.h"
#include "imgui_impl_dx11.h"

#include <stdio.h>
#include <string.h>

static const ImVec4 RED(1, 0.45f, 0.35f, 1), GREEN(0.5f, 0.9f, 0.5f, 1), YELLOW(1, 0.8f, 0.35f, 1), GREY(0.7f, 0.7f, 0.7f, 1);

// The rows of the menu. The arrow keys act on the selected one.
enum Row { ROW_MODE, ROW_QUALITY, ROW_SHARPNESS, ROW_MODEL, ROW_FRAME_GENERATION, ROW_FRAME_LIMIT, ROW_OVERLAY, ROW_DEVELOPER_KEYS, ROW_COUNT };
static int selected_row = ROW_MODE;

static const struct { Mode mode; const char* name; } MODES[] = { { Mode::Off, "Off" }, { Mode::DLAA, "DLAA" }, { Mode::DLSS, "DLSS" } };
static const int MODE_COUNT = 3;

// The newer models M and L cost about four times as much as K. That is fine on an RTX 40 or 50,
// but on an RTX 30 they can take longer than the frame itself. So K stays the default.
// NVIDIA made M for Performance and L for Ultra Performance. Both need DLSS 310.4 or newer.
static const struct { int number; const char* name; } MODELS[] = {
    { 11, "K: best quality (default)" },
    { 13, "M: newer, for RTX 40 and 50" },
    { 12, "L: newer, for Ultra Performance" },
    { 10, "J: less ghosting, more flicker" },
    { 6, "F: older and lighter" },
    { 5, "E: older and lighter" },
};
static const int MODEL_COUNT = 6;

static const char* const FRAME_GENERATION_NAMES[] = { "Off", "2x", "3x" };
static const int MOST_GENERATED_FRAMES = 2;

static const int FRAME_LIMITS[] = { 0, 30, 40, 50, 60, 72, 75, 80, 90, 100, 110, 120, 130, 138, 144, 160, 165, 200, 240 };
static const int FRAME_LIMIT_COUNT = sizeof FRAME_LIMITS / sizeof FRAME_LIMITS[0];

static ULONGLONG message_until = 0;  // a short message is shown until then
static const ULONGLONG MESSAGE_MS = 2500;


// ---- Changing settings ----

static bool mode_is_possible(Mode mode)
{
    return mode != Mode::DLSS || (low_resolution_is_possible() && !scene_finder_game_uses_msaa());
}

static void set_mode(Mode mode)
{
    choose_mode(mode);
    settings_save("enabled", (int)mode);
}

static void set_quality(int quality)
{
    if (quality < 0 || quality >= QUALITY_LEVELS) return;
    settings.quality = quality;
    settings_save("quality", quality);
}

static void set_sharpness(int sharpness)
{
    if (sharpness < 0 || sharpness > 10) return;
    settings.sharpness = sharpness;
    settings_save("sharpness", sharpness);
}

static int current_model_index()
{
    for (int i = 0; i < MODEL_COUNT; ++i)
        if (MODELS[i].number == settings.model) return i;
    return 0;
}

static void set_model(int index)
{
    if (index < 0 || index >= MODEL_COUNT) return;
    settings.model = MODELS[index].number;
    settings_save("model", settings.model);
}

static bool frame_generation_is_ready() { return frame_generation_status() == FrameGenerationStatus::Ready; }

static void set_generated_frames(int frames)
{
    if (frames < 0 || frames > MOST_GENERATED_FRAMES || frames > frame_generation_most()) return;
    if (frames > 0 && !frame_generation_is_ready()) return;
    settings.generated_frames = frames;
    settings_save("framegen", frames);
}

static void set_frame_limit(int fps)
{
    settings.frame_limit = fps;
    settings_save("fps_limit", fps);
}

static void set_overlay(bool on)
{
    settings.show_overlay = on;
    settings_save("hud", on);
}

static void set_developer_keys(bool on)
{
    settings.developer_keys = on;
    settings_save("dev", on);
}


// ---- Keyboard ----

static HWND window_of(IDXGISwapChain* swap_chain)
{
    DXGI_SWAP_CHAIN_DESC description = {};
    swap_chain->GetDesc(&description);
    return description.OutputWindow;
}

static void open_or_close(bool open, HWND window)
{
    if (open) message_until = 0;
    input_set_menu_open(open, window);
}

// Goes to the next larger or smaller limit. The current one may be a number that is not in
// the list, because it can also be typed into dlaa.ini.
static void step_frame_limit(int step)
{
    if (step > 0)
    {
        for (int i = 0; i < FRAME_LIMIT_COUNT; ++i)
            if (FRAME_LIMITS[i] > settings.frame_limit) { set_frame_limit(FRAME_LIMITS[i]); return; }
    }
    else
    {
        for (int i = FRAME_LIMIT_COUNT - 1; i >= 0; --i)
            if (FRAME_LIMITS[i] < settings.frame_limit) { set_frame_limit(FRAME_LIMITS[i]); return; }
    }
}

// step: 1 = right arrow key, -1 = left arrow key
static void change_selected_row(int step)
{
    switch (selected_row)
    {
    case ROW_MODE:
    {
        const int mode = (int)settings.mode + step;
        if (mode >= 0 && mode < MODE_COUNT && mode_is_possible((Mode)mode)) set_mode((Mode)mode);
        break;
    }
    case ROW_QUALITY: set_quality(settings.quality + step); break;
    case ROW_SHARPNESS: set_sharpness(settings.sharpness + step); break;
    case ROW_MODEL: set_model(current_model_index() + step); break;
    case ROW_FRAME_GENERATION: set_generated_frames(settings.generated_frames + step); break;
    case ROW_FRAME_LIMIT: step_frame_limit(step); break;
    case ROW_OVERLAY: set_overlay(step > 0); break;
    case ROW_DEVELOPER_KEYS: set_developer_keys(step > 0); break;
    }
}

static void handle_keys(IDXGISwapChain* swap_chain)
{
    // Ask for all keys every time, even if the answer isn't needed. Otherwise a key that was
    // pressed before the menu opened would count as pressed afterwards.
    const bool compare = input_key_pressed(settings.compare_key);
    const bool speed_test = input_key_pressed(VK_F7);
    const bool screenshots = input_key_pressed(VK_F6);
    const bool open = input_key_pressed(settings.menu_key);
    const bool up = input_key_pressed(VK_UP, true), down = input_key_pressed(VK_DOWN, true);
    const bool left = input_key_pressed(VK_LEFT, true), right = input_key_pressed(VK_RIGHT, true);

    if (settings.developer_keys && speed_test && !screenshots_are_running()) speed_test_start();
    if (settings.developer_keys && screenshots) screenshots_start();
    if (settings.developer_keys && compare)
    {
        toggle_mode();
        message_until = GetTickCount64() + MESSAGE_MS;
    }
    if (open) open_or_close(!input_menu_is_open(), window_of(swap_chain));
    if (!input_menu_is_open()) return;

    if (up) selected_row = (selected_row + ROW_COUNT - 1) % ROW_COUNT;
    if (down) selected_row = (selected_row + 1) % ROW_COUNT;
    if (left != right) change_selected_row(right ? 1 : -1);
}


// ---- The line that tells how DLSS is doing ----

struct StatusLine
{
    char text[200];
    ImVec4 color;
};

static StatusLine describe_status()
{
    StatusLine line = {};
    const char* name = settings.mode == Mode::DLSS ? "DLSS" : "DLAA";

    if (settings.mode == Mode::Off)
    {
        strcpy_s(line.text, "Off: the game's own anti-aliasing setting applies.");
        line.color = GREY;
        return line;
    }

    switch (upscaler_status())
    {
    case UpscalerStatus::BlockedByDxvk:
        sprintf_s(line.text, "%s does not work with DXVK. Remove DXVK to use it.", name);
        line.color = RED;
        break;
    case UpscalerStatus::FileMissing:
        strcpy_s(line.text, "nvngx_dlss.dll is missing. Put it next to FarCry4.exe (see the readme).");
        line.color = RED;
        break;
    case UpscalerStatus::Failed:
        sprintf_s(line.text, "%s could not start. The reason is in dlaa.log.", name);
        line.color = RED;
        break;
    case UpscalerStatus::Running:
    {
        char time[40] = "";
        if (upscaler_gpu_time() > 0) sprintf_s(time, ": %.1f ms per frame", upscaler_gpu_time());
        sprintf_s(line.text, "%s is running%s", name, time);
        line.color = GREEN;
        break;
    }
    case UpscalerStatus::Waiting:
        if (scene_finder_game_uses_msaa()) sprintf_s(line.text, "%s needs the game's own anti-aliasing to be Off.", name);
        else sprintf_s(line.text, "%s is waiting for the 3D picture. If this stays, set the game's own anti-aliasing to Off.", name);
        line.color = YELLOW;
        break;
    }
    return line;
}


// ---- Drawing the menu ----
//
// Every row has its own function. "##" starts a name that ImGui needs but doesn't show.

struct Layout
{
    float text_size;
    float column;  // where the right part of each row begins
};

static void draw_label(Row row, const char* text, const Layout& layout)
{
    ImGui::AlignTextToFramePadding();
    if (row == selected_row) ImGui::TextColored(ImGui::GetStyle().Colors[ImGuiCol_SliderGrabActive], "> %s", text);
    else ImGui::Text("   %s", text);
    ImGui::SameLine(layout.column);
}

static void use_rest_of_line(const Layout& layout) { ImGui::SetNextItemWidth(-layout.text_size / 2); }

static void draw_mode_row(const Layout& layout)
{
    draw_label(ROW_MODE, "Mode", layout);
    for (int i = 0; i < MODE_COUNT; ++i)
    {
        if (i > 0) ImGui::SameLine(0, layout.text_size);
        ImGui::BeginDisabled(!mode_is_possible(MODES[i].mode));
        if (ImGui::RadioButton(MODES[i].name, settings.mode == MODES[i].mode))
        {
            selected_row = ROW_MODE;
            set_mode(MODES[i].mode);
        }
        ImGui::EndDisabled();
    }
}

static void draw_quality_row(const Layout& layout)
{
    char names[QUALITY_LEVELS][64];
    const char* name_list[QUALITY_LEVELS];
    for (int i = 0; i < QUALITY_LEVELS; ++i)
    {
        const Size size = quality_render_size(i, scene_finder_window_size());
        sprintf_s(names[i], "%s (%u x %u)", quality_name(i), size.width, size.height);
        name_list[i] = names[i];
    }

    ImGui::BeginDisabled(settings.mode != Mode::DLSS);
    draw_label(ROW_QUALITY, "DLSS quality", layout);
    use_rest_of_line(layout);
    int quality = settings.quality;
    if (ImGui::Combo("##quality", &quality, name_list, QUALITY_LEVELS))
    {
        selected_row = ROW_QUALITY;
        set_quality(quality);
    }
    ImGui::EndDisabled();
}

static void draw_sharpness_row(const Layout& layout)
{
    ImGui::BeginDisabled(settings.mode == Mode::Off);
    draw_label(ROW_SHARPNESS, "Sharpness", layout);
    use_rest_of_line(layout);
    int sharpness = settings.sharpness;
    if (ImGui::SliderInt("##sharpness", &sharpness, 0, 10, "%d", ImGuiSliderFlags_AlwaysClamp))
    {
        selected_row = ROW_SHARPNESS;
        set_sharpness(sharpness);
    }
    ImGui::EndDisabled();
}

static void draw_model_row(const Layout& layout)
{
    const char* names[MODEL_COUNT];
    for (int i = 0; i < MODEL_COUNT; ++i) names[i] = MODELS[i].name;

    ImGui::BeginDisabled(settings.mode == Mode::Off);
    draw_label(ROW_MODEL, "DLSS model", layout);
    use_rest_of_line(layout);
    int index = current_model_index();
    if (ImGui::Combo("##model", &index, names, MODEL_COUNT))
    {
        selected_row = ROW_MODEL;
        set_model(index);
    }
    ImGui::EndDisabled();
}

static const char* why_no_frame_generation()
{
    switch (frame_generation_status())
    {
    case FrameGenerationStatus::Dx12Off: return "Needs dx12=1 in dlaa.ini.";
    case FrameGenerationStatus::Fullscreen: return "Needs the game's Borderless or Windowed mode.";
    case FrameGenerationStatus::FilesMissing: return "Needs the files in the folder bin\\framegen (see the readme).";
    case FrameGenerationStatus::Unsupported: return "This graphics card, driver or Windows setting does not support it.";
    case FrameGenerationStatus::Failed: return "Could not start. The reason is in dlaa.log.";
    case FrameGenerationStatus::Ready: break;
    }
    return "";
}

static void draw_frame_generation_row(const Layout& layout)
{
    const bool ready = frame_generation_is_ready();
    const int selected = ready ? settings.generated_frames : 0;

    ImGui::BeginDisabled(!ready);
    draw_label(ROW_FRAME_GENERATION, "Frame generation", layout);
    ImGui::PushID("frame generation");  // the first row also has a button called "Off"
    for (int i = 0; i <= MOST_GENERATED_FRAMES; ++i)
    {
        if (i > 0) ImGui::SameLine(0, layout.text_size);
        ImGui::BeginDisabled(i > frame_generation_most());
        if (ImGui::RadioButton(FRAME_GENERATION_NAMES[i], i == selected))
        {
            selected_row = ROW_FRAME_GENERATION;
            set_generated_frames(i);
        }
        ImGui::EndDisabled();
    }
    ImGui::PopID();
    ImGui::EndDisabled();

    if (!ready)
    {
        ImGui::SetCursorPosX(layout.column);
        ImGui::PushTextWrapPos();
        ImGui::TextDisabled("%s", why_no_frame_generation());
        ImGui::PopTextWrapPos();
    }
    else if (settings.generated_frames && settings.mode == Mode::Off)
    {
        ImGui::SetCursorPosX(layout.column);
        ImGui::TextColored(YELLOW, "Works with Mode DLSS or DLAA.");
    }
}

// For example "60 fps", or with frame generation "120 fps (60 real)".
static void describe_frame_limit(int fps, char (&text)[32])
{
    const int pictures_per_frame = frame_generation_is_ready() ? settings.generated_frames + 1 : 1;
    if (fps == 0) strcpy_s(text, "Off");
    else if (pictures_per_frame == 1) sprintf_s(text, "%d fps", fps);
    else sprintf_s(text, "%d fps (%d real)", fps, (fps + pictures_per_frame - 1) / pictures_per_frame);
}

static void draw_frame_limit_row(const Layout& layout)
{
    draw_label(ROW_FRAME_LIMIT, "Frame limit", layout);
    use_rest_of_line(layout);

    char text[32];
    describe_frame_limit(settings.frame_limit, text);
    if (!ImGui::BeginCombo("##limit", text)) return;
    for (int fps : FRAME_LIMITS)
    {
        describe_frame_limit(fps, text);
        if (ImGui::Selectable(text, fps == settings.frame_limit))
        {
            selected_row = ROW_FRAME_LIMIT;
            set_frame_limit(fps);
        }
    }
    ImGui::EndCombo();
}

static void draw_overlay_row(const Layout& layout)
{
    draw_label(ROW_OVERLAY, "Overlay", layout);
    bool on = settings.show_overlay;
    if (ImGui::Checkbox("frame rate, pacing and CPU", &on))
    {
        selected_row = ROW_OVERLAY;
        set_overlay(on);
    }
}

static void draw_developer_keys_row(const Layout& layout)
{
    draw_label(ROW_DEVELOPER_KEYS, "Developer keys", layout);
    char text[80];
    sprintf_s(text, "%s compare, F7 speed test, F6 screenshots", key_name(settings.compare_key));
    bool on = settings.developer_keys;
    if (ImGui::Checkbox(text, &on))
    {
        selected_row = ROW_DEVELOPER_KEYS;
        set_developer_keys(on);
    }
}

static void draw_menu(float text_size)
{
    const Layout layout = { text_size, text_size * 9 };
    bool stays_open = true;

    ImGui::SetNextWindowPos(ImVec2(text_size * 2, text_size * 2), ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(text_size * 27, 0));
    if (ImGui::Begin("Far Cry 4 DLSS", &stays_open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse))
    {
        draw_mode_row(layout);
        draw_quality_row(layout);
        draw_sharpness_row(layout);
        draw_model_row(layout);
        draw_frame_generation_row(layout);
        draw_frame_limit_row(layout);
        draw_overlay_row(layout);
        draw_developer_keys_row(layout);

        ImGui::Separator();
        const StatusLine status = describe_status();
        ImGui::PushTextWrapPos();
        ImGui::TextColored(status.color, "%s", status.text);
        ImGui::PopTextWrapPos();
        ImGui::TextDisabled("%.0f fps    %s: close    Mouse or arrow keys", ImGui::GetIO().Framerate, key_name(settings.menu_key));
        ImGui::TextDisabled("Unofficial fan mod. Uses NVIDIA DLSS.");
    }
    ImGui::End();

    if (!stays_open) open_or_close(false, nullptr);  // the small x was clicked
}

// A short message in the corner, after a developer key.
static void draw_message(float text_size)
{
    ImGui::SetNextWindowPos(ImVec2(text_size * 2, text_size * 2));
    ImGui::Begin("##message", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoSavedSettings);

    // DLSS needs a moment to start, so don't show "waiting" in the first second.
    const bool just_switched = message_until > GetTickCount64() + MESSAGE_MS - 1000;
    const char* last_name = settings.last_active_mode == Mode::DLSS ? "DLSS" : "DLAA";

    if (speed_test_is_running()) ImGui::Text("Speed test: %s. Please stand still.", speed_test_current_mode());
    else if (const char* text = screenshots_message()) ImGui::TextUnformatted(text);
    else if (settings.mode == Mode::Off) ImGui::Text("%s off", last_name);
    else if (just_switched || upscaler_status() == UpscalerStatus::Running) ImGui::TextUnformatted(last_name);
    else
    {
        const StatusLine status = describe_status();
        ImGui::TextColored(status.color, "%s", status.text);
    }
    ImGui::End();
}


// ---- Mouse ----

static struct { bool is_used; float x, y; bool button_is_down; } simulated_mouse;

void menu_simulate_mouse(int x, int y, bool button_is_down) { simulated_mouse = { true, (float)x, (float)y, button_is_down }; }

static float limit_to(float value, float highest) { return value < 0 ? 0 : value > highest ? highest : value; }

static void pass_mouse_to_imgui(HWND window, float width, float height)
{
    static float x = width / 4, y = height / 4;
    const MouseMotion motion = input_take_mouse_motion();
    bool button_is_down = game_is_in_front() && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);

    // In the game's own menus you can see the Windows cursor, so use its position. While
    // playing, it is hidden and held in place. Then we draw a cursor and move it ourselves.
    CURSORINFO cursor = { sizeof cursor };
    const bool cursor_is_visible = !simulated_mouse.is_used && GetCursorInfo(&cursor) && (cursor.flags & CURSOR_SHOWING);
    RECT area;
    if (simulated_mouse.is_used)
    {
        x = simulated_mouse.x;
        y = simulated_mouse.y;
        button_is_down = simulated_mouse.button_is_down;
    }
    else if (cursor_is_visible && ScreenToClient(window, &cursor.ptScreenPos) && GetClientRect(window, &area) && area.right && area.bottom)
    {
        x = cursor.ptScreenPos.x * width / area.right;
        y = cursor.ptScreenPos.y * height / area.bottom;
    }
    else
    {
        x += motion.x;
        y += motion.y;
    }
    x = limit_to(x, width - 1);
    y = limit_to(y, height - 1);

    ImGuiIO& io = ImGui::GetIO();
    io.MouseDrawCursor = input_menu_is_open() && !cursor_is_visible;
    io.AddMousePosEvent(x, y);
    io.AddMouseButtonEvent(0, button_is_down);
    if (motion.wheel) io.AddMouseWheelEvent(0, motion.wheel / 120.0f);
}


// ---- Dear ImGui ----

static void create_imgui(float text_size)
{
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // it would like to write files of its own
    io.LogFilename = nullptr;

    char font[MAX_PATH + 32];
    const UINT length = GetWindowsDirectoryA(font, MAX_PATH);
    strcpy_s(font + length, sizeof font - length, "\\Fonts\\segoeui.ttf");
    const bool font_exists = GetFileAttributesA(font) != INVALID_FILE_ATTRIBUTES;
    if (!font_exists || !io.Fonts->AddFontFromFileTTF(font, text_size)) io.Fonts->AddFontDefault();
}

static bool prepare_imgui(ID3D11Device* device, ID3D11DeviceContext* context, float text_size)
{
    static ID3D11Device* prepared_device = nullptr;
    static float prepared_text_size = 0;
    if (prepared_device == device && prepared_text_size == text_size) return true;

    if (!ImGui::GetCurrentContext()) create_imgui(text_size);
    if (prepared_device) ImGui_ImplDX11_Shutdown();
    prepared_device = nullptr;
    if (!ImGui_ImplDX11_Init(device, context)) return false;

    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    style.ScaleAllSizes(text_size / 14);
    style.FontSizeBase = text_size;
    ImGui::GetStyle() = style;

    prepared_device = device;
    prepared_text_size = text_size;
    return true;
}

static float seconds_since_last_frame()
{
    static double last = 0;
    const double now = time_in_ms();
    const double seconds = (now - last) / 1000;
    last = now;
    return seconds > 0.0001 && seconds < 1 ? (float)seconds : 1 / 60.0f;
}

// ImGui puts the game's DirectX state back itself, except for the drawing targets.
static void draw_with_imgui(ID3D11DeviceContext* context, ID3D11RenderTargetView* picture)
{
    const UINT COUNT = D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;
    ID3D11RenderTargetView* targets_before[COUNT];
    ComPtr<ID3D11DepthStencilView> depth_before;
    context->OMGetRenderTargets(COUNT, targets_before, &depth_before);

    context->OMSetRenderTargets(1, &picture, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    context->OMSetRenderTargets(COUNT, targets_before, depth_before.Get());
    for (ID3D11RenderTargetView* target : targets_before)
        if (target) target->Release();
}


// ---- Every frame ----

void menu_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context)
{
    handle_keys(swap_chain);
    upscaler_measure(input_menu_is_open() || speed_test_is_running());

    if (!settings.show_overlay) overlay_switched_off();
    const bool show_message = GetTickCount64() < message_until || speed_test_is_running() || screenshots_message();
    if (!input_menu_is_open() && !show_message && !settings.show_overlay) return;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Texture2D> picture;
    ComPtr<ID3D11RenderTargetView> target;
    context->GetDevice(&device);
    if (FAILED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&picture)))) return;
    if (FAILED(device->CreateRenderTargetView(picture.Get(), nullptr, &target))) return;

    // Make the text fit to the resolution: 24 pixels high at 1440p, but never below 14.
    D3D11_TEXTURE2D_DESC size;
    picture->GetDesc(&size);
    const float text_size = size.Height / 60 > 14 ? (float)(size.Height / 60) : 14;
    if (!prepare_imgui(device.Get(), context, text_size)) return;

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)size.Width, (float)size.Height);
    io.DeltaTime = seconds_since_last_frame();
    pass_mouse_to_imgui(window_of(swap_chain), io.DisplaySize.x, io.DisplaySize.y);

    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    if (settings.show_overlay) overlay_draw(text_size, io.DisplaySize.x);
    if (input_menu_is_open()) draw_menu(text_size);
    else if (show_message) draw_message(text_size);
    ImGui::Render();
    draw_with_imgui(context, target.Get());
}
