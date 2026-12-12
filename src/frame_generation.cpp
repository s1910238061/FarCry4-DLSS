#include "frame_generation.h"
#include "import_hook.h"
#include "log.h"
#include "screenshots.h"
#include "speed_test.h"

#include <math.h>
#include <psapi.h>
#include <string.h>
#include <wchar.h>

#include "sl.h"           // NVIDIA Streamline
#include "sl_consts.h"
#include "sl_dlss_g.h"    // "DLSS-G" is NVIDIA's name for frame generation
#include "sl_pcl.h"
#include "sl_reflex.h"
#include "sl_security.h"

static const char* const PROJECT_ID = "7b0b6c1e-5d0f-4b7e-9a53-2f1c8e64d4f4";  // a random number, the same as in upscaler.cpp
static const sl::ViewportHandle VIEWPORT(0);
static const int SCENES_BEFORE_START = 4;        // in a row, after a menu or a loading screen
static const int FRAMES_BEFORE_CLEANUP = 600;    // after it was switched off

// The functions we use from sl.interposer.dll.
static struct
{
    PFun_slInit* init;
    PFun_slShutdown* shutdown;
    PFun_slIsFeatureSupported* is_supported;
    PFun_slGetFeatureFunction* get_function;
    PFun_slSetD3DDevice* set_device;
    PFun_slUpgradeInterface* make_stand_in;
    PFun_slGetNativeInterface* get_real_object;
    PFun_slGetNewFrameToken* new_token;
    PFun_slSetConstants* set_constants;
    PFun_slSetTagForFrame* set_textures;
    PFun_slFreeResources* free_resources;

    PFun_slDLSSGSetOptions* set_generation_options;
    PFun_slDLSSGGetState* get_generation_state;
    PFun_slReflexSetOptions* set_reflex_options;
    PFun_slReflexSleep* reflex_sleep;
    PFun_slPCLSetMarker* set_marker;
} streamline;

static FrameGenerationStatus status = FrameGenerationStatus::Dx12Off;
static CrashGuard crash_guard("fg_starting");
static bool started = false;
static bool is_generating = false;
static bool uses_memory = false;          // its textures are still on the graphics card
static int most_generated_frames = 1;
static int scenes_in_a_row = 0;

// A "token" is Streamline's name tag for one frame.
static sl::FrameToken* token;
static uint32_t frame_number;


FrameGenerationStatus frame_generation_status() { return status; }
void frame_generation_set_status(FrameGenerationStatus new_status) { status = new_status; }
int frame_generation_most() { return most_generated_frames; }
bool frame_generation_is_running() { return started && is_generating; }

static int wanted_frames()
{
    if (speed_test_is_running() || screenshots_are_running()) return 0;  // they compare real frames
    return settings.generated_frames < most_generated_frames ? settings.generated_frames : most_generated_frames;
}


// ---- Messages ----

static bool succeeded(sl::Result result, const char* step)
{
    if (result == sl::Result::eOk) return true;
    static int times_logged = 0;
    if (times_logged++ < 40) log_line("frame generation: %s failed, result %d", step, (int)result);
    return false;
}

// Streamline calls this with its own messages.
static void on_streamline_message(sl::LogType type, const char* message)
{
    static int times_logged = 0;
    const bool important = type != sl::LogType::eInfo && times_logged < 60;
    if (!important && !settings.log_streamline) return;
    ++times_logged;

    char line[400];
    strncpy_s(line, message, _TRUNCATE);
    line[strcspn(line, "\r\n")] = 0;  // it brings its own line break
    log_line("streamline: %s", line);
}


// ---- Starting ----

// Returns the path of the folder "framegen", with an optional file name after it.
static void framegen_path(wchar_t (&path)[MAX_PATH], const wchar_t* file)
{
    wchar_t mod_folder[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, settings_folder(), -1, mod_folder, MAX_PATH);
    swprintf_s(path, L"%sframegen%s", mod_folder, file);
}

bool frame_generation_files_exist()
{
    wchar_t dll[MAX_PATH];
    framegen_path(dll, L"\\sl.interposer.dll");
    return GetFileAttributesW(dll) != INVALID_FILE_ATTRIBUTES;
}

template <class Function> static bool find_function(HMODULE library, const char* name, Function*& function)
{
    function = (Function*)GetProcAddress(library, name);
    return function != nullptr;
}

static bool load_streamline()
{
    wchar_t dll[MAX_PATH];
    framegen_path(dll, L"\\sl.interposer.dll");

    // Only run the file if it really comes from NVIDIA.
    if (!sl::security::verifyEmbeddedSignature(dll))
    {
        log_line("frame generation: sl.interposer.dll is not signed by NVIDIA, not used");
        return false;
    }
    crash_guard.begin();

    HMODULE library = LoadLibraryExW(dll, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!library)
    {
        log_line("frame generation: sl.interposer.dll could not be loaded, error %lu", GetLastError());
        return false;
    }

    const bool all_found = find_function(library, "slInit", streamline.init) &&
                           find_function(library, "slShutdown", streamline.shutdown) &&
                           find_function(library, "slIsFeatureSupported", streamline.is_supported) &&
                           find_function(library, "slGetFeatureFunction", streamline.get_function) &&
                           find_function(library, "slSetD3DDevice", streamline.set_device) &&
                           find_function(library, "slUpgradeInterface", streamline.make_stand_in) &&
                           find_function(library, "slGetNativeInterface", streamline.get_real_object) &&
                           find_function(library, "slGetNewFrameToken", streamline.new_token) &&
                           find_function(library, "slSetConstants", streamline.set_constants) &&
                           find_function(library, "slSetTagForFrame", streamline.set_textures) &&
                           find_function(library, "slFreeResources", streamline.free_resources);
    if (!all_found) log_line("frame generation: this sl.interposer.dll is too old");
    return all_found;
}

static bool initialise_streamline()
{
    wchar_t folder[MAX_PATH];
    framegen_path(folder, L"");
    const wchar_t* folders[] = { folder };
    const sl::Feature features[] = { sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL };

    sl::Preferences preferences{};
    preferences.logLevel = settings.log_streamline ? sl::LogLevel::eVerbose : sl::LogLevel::eDefault;
    preferences.logMessageCallback = on_streamline_message;
    preferences.pathsToPlugins = folders;
    preferences.numPathsToPlugins = 1;
    preferences.featuresToLoad = features;
    preferences.numFeaturesToLoad = 3;
    preferences.engine = sl::EngineType::eCustom;
    preferences.engineVersion = "1.0";
    preferences.projectId = PROJECT_ID;
    preferences.renderAPI = sl::RenderAPI::eD3D12;
    // Streamline could also look for updates on the internet. That needs two more flags,
    // which are left out here on purpose.
    preferences.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking |
                        sl::PreferenceFlags::eUseFrameBasedResourceTagging;

    return succeeded(streamline.init(preferences, sl::kSDKVersion), "start");
}

static bool graphics_card_is_supported(IDXGIAdapter* graphics_card)
{
    DXGI_ADAPTER_DESC description;
    graphics_card->GetDesc(&description);
    sl::AdapterInfo info{};
    info.deviceLUID = (uint8_t*)&description.AdapterLuid;
    info.deviceLUIDSizeInBytes = sizeof(LUID);
    return succeeded(streamline.is_supported(sl::kFeatureDLSS_G, info), "support check") &&
           succeeded(streamline.is_supported(sl::kFeatureReflex, info), "Reflex support check");
}

bool frame_generation_load(IDXGIAdapter* graphics_card)
{
    if (!frame_generation_files_exist())
    {
        status = FrameGenerationStatus::FilesMissing;
        return false;
    }

    status = FrameGenerationStatus::Failed;
    if (crash_guard.crashed_last_time())
    {
        settings.generated_frames = 0;
        settings_save("framegen", 0);
        log_line("frame generation: the game closed while it was starting last time, so it is left out this time");
        return false;
    }
    if (!load_streamline() || !initialise_streamline()) return false;
    if (!graphics_card_is_supported(graphics_card))
    {
        status = FrameGenerationStatus::Unsupported;
        crash_guard.end();
        return false;
    }
    return true;
}

bool frame_generation_wrap(ID3D12Device* device, IDXGIFactory5* factory, StreamlineObjects& wrapped)
{
    if (!succeeded(streamline.set_device(device), "device")) return false;

    StreamlineObjects stand_ins = { device, factory };
    if (!succeeded(streamline.make_stand_in((void**)&stand_ins.queue_maker), "stand-in for the device")) return false;
    if (!succeeded(streamline.make_stand_in((void**)&stand_ins.swap_chain_maker), "stand-in for the factory")) return false;
    wrapped = stand_ins;
    return true;
}

IDXGISwapChain3* frame_generation_real_swap_chain(IDXGISwapChain3* stand_in)
{
    void* real = nullptr;
    if (!succeeded(streamline.get_real_object(stand_in, &real), "real swap chain")) return nullptr;
    return (IDXGISwapChain3*)real;
}


// ---- Switching on and off ----

static void set_generated_frames(int frames)
{
    static int current = -1;
    if (frames == current) return;
    current = frames;

    sl::DLSSGOptions options{};
    options.mode = frames ? sl::DLSSGMode::eOn : sl::DLSSGMode::eOff;
    options.numFramesToGenerate = frames ? frames : 1;
    options.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;  // makes it quick to switch on again
    succeeded(streamline.set_generation_options(VIEWPORT, options), "options");

    is_generating = frames != 0;
    static int times_logged = 0;
    if (times_logged++ < 60)
    {
        if (is_generating) log_line("frame generation: on, %dx", frames + 1);
        else log_line("frame generation: off");
    }

    if (!is_generating) return;
    uses_memory = true;
    static bool first_time = true;
    if (first_time) crash_guard.begin();
    first_time = false;
}

// Reflex is NVIDIA's technique for a short input delay. Frame generation requires it.
static void set_reflex(bool on)
{
    const int frame_limit = on && settings.reflex_limits_frames ? settings.frame_limit : 0;

    static int current_on = -1, current_limit = -1;
    if (current_on == (int)on && current_limit == frame_limit) return;
    current_on = on;
    current_limit = frame_limit;

    sl::ReflexOptions options{};
    options.mode = on ? sl::ReflexMode::eLowLatency : sl::ReflexMode::eOff;
    options.frameLimitUs = frame_limit ? (uint32_t)lround(1e6 / frame_limit) : 0;
    succeeded(streamline.set_reflex_options(options), "Reflex options");
}

void frame_generation_pause()
{
    if (!started) return;
    set_generated_frames(0);
    scenes_in_a_row = 0;
}


// ---- Closing the game ----

// NVIDIA's library crashes if it is still running when the game closes. The game doesn't
// know about it and can't shut it down. But a program normally closes by calling the
// Windows function ExitProcess, so we redirect that one and shut Streamline down first.

static DWORD WINAPI shut_down_streamline(void*)
{
    streamline.shutdown();
    return 0;
}

static void WINAPI our_exit_process(UINT exit_code)
{
    static LONG already_called = 0;
    if (started && !InterlockedExchange(&already_called, 1))
    {
        started = false;
        HANDLE thread = CreateThread(nullptr, 0, shut_down_streamline, nullptr, 0, nullptr);
        const bool finished = thread && WaitForSingleObject(thread, 4000) == WAIT_OBJECT_0;
        if (!finished) TerminateProcess(GetCurrentProcess(), exit_code);  // it hangs, so don't wait any longer
        crash_guard.end();
    }
    ExitProcess(exit_code);
}

static void redirect_exit_process()
{
    HMODULE ourselves = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (const char*)&our_exit_process, &ourselves);

    const DWORD MOST_MODULES = 512;
    static HMODULE modules[MOST_MODULES];
    DWORD bytes = 0;
    if (!EnumProcessModules(GetCurrentProcess(), modules, sizeof modules, &bytes)) return;

    int redirected = 0;
    for (DWORD i = 0; i < bytes / sizeof(HMODULE) && i < MOST_MODULES; ++i)
        if (modules[i] != ourselves) redirected += redirect_import(modules[i], "ExitProcess", (void*)&our_exit_process);
    log_line("frame generation: %d ways out of the game covered", redirected);
}


// ---- The last step of starting ----

static bool get_new_token()
{
    const uint32_t number = ++frame_number;
    if (!succeeded(streamline.new_token(token, &number), "frame token")) token = nullptr;
    return token != nullptr;
}

template <class Function> static bool find_feature_function(sl::Feature feature, const char* name, Function*& function)
{
    void* address = nullptr;
    if (!succeeded(streamline.get_function(feature, name, address), name)) return false;
    function = (Function*)address;
    return function != nullptr;
}

bool frame_generation_start()
{
    const bool all_found = find_feature_function(sl::kFeatureDLSS_G, "slDLSSGSetOptions", streamline.set_generation_options) &&
                           find_feature_function(sl::kFeatureDLSS_G, "slDLSSGGetState", streamline.get_generation_state) &&
                           find_feature_function(sl::kFeatureReflex, "slReflexSetOptions", streamline.set_reflex_options) &&
                           find_feature_function(sl::kFeatureReflex, "slReflexSleep", streamline.reflex_sleep) &&
                           find_feature_function(sl::kFeaturePCL, "slPCLSetMarker", streamline.set_marker);
    if (!all_found) return false;

    sl::DLSSGState state{};
    if (succeeded(streamline.get_generation_state(VIEWPORT, state, nullptr), "state") && state.numFramesToGenerateMax)
        most_generated_frames = (int)state.numFramesToGenerateMax;

    log_line("frame generation: ready, up to %dx", most_generated_frames + 1);
    status = FrameGenerationStatus::Ready;
    started = true;
    set_generated_frames(0);
    set_reflex(false);
    get_new_token();
    redirect_exit_process();
    return true;
}


// ---- Describing a frame ----

// Streamline multiplies from the other side than the game, so rows and columns are swapped.
static sl::float4x4 to_streamline(const Matrix& matrix)
{
    sl::float4x4 result;
    for (int row = 0; row < 4; ++row)
        result[row] = { (float)matrix.at[0][row], (float)matrix.at[1][row], (float)matrix.at[2][row], (float)matrix.at[3][row] };
    return result;
}

// The first three numbers of a matrix row, as a direction with the length 1.
static sl::float3 direction_of(const double* row)
{
    const double length = sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
    if (!(length > 0)) return { 0, 0, 0 };
    return { (float)(row[0] / length), (float)(row[1] / length), (float)(row[2] / length) };
}

static bool describe_camera(const CameraView& camera, sl::Constants& constants)
{
    // Each of the two view matrices treats its own camera as the centre of the world. Add
    // how far the camera has moved, so that both mean the same world.
    Matrix previous = camera.previous_view_projection;
    for (int row = 0; row < 4; ++row)
        for (int axis = 0; axis < 3; ++axis)
            previous.at[row][3] += previous.at[row][axis] * (camera.position[axis] - camera.previous_position[axis]);

    Matrix inverse_projection, screen_to_world, to_this_screen;
    if (!invert(camera.projection, inverse_projection) || !invert(camera.view_projection, screen_to_world)) return false;
    const Matrix to_previous_screen = multiply(previous, screen_to_world);
    if (!invert(to_previous_screen, to_this_screen)) return false;

    constants.cameraViewToClip = to_streamline(camera.projection);
    constants.clipToCameraView = to_streamline(inverse_projection);
    constants.clipToPrevClip = to_streamline(to_previous_screen);
    constants.prevClipToClip = to_streamline(to_this_screen);
    Matrix identity;
    for (int i = 0; i < 4; ++i) identity.at[i][i] = 1;
    constants.clipToLensClip = to_streamline(identity);

    constants.cameraPos = { (float)camera.position[0], (float)camera.position[1], (float)camera.position[2] };
    constants.cameraRight = direction_of(camera.view_projection.at[0]);
    constants.cameraUp = direction_of(camera.view_projection.at[1]);
    constants.cameraFwd = direction_of(camera.view_projection.at[3]);
    constants.cameraPinholeOffset = { 0, 0 };

    const double lens_x = camera.projection.at[0][0], lens_y = camera.projection.at[1][1];
    constants.cameraFOV = (float)(2 * atan(1 / lens_y));
    constants.cameraAspectRatio = (float)(lens_y / lens_x);

    // The nearest and the farthest distance that the camera shows.
    const double depth_scale = camera.projection.at[2][2], depth_offset = camera.projection.at[2][3];
    constants.cameraNear = (float)(depth_offset / (1 + depth_scale));
    constants.cameraFar = depth_scale > 0 ? (float)(depth_offset / depth_scale) : 100000.0f;
    return true;
}

// history_is_broken: the last frame has nothing to do with this one.
static bool describe_frame(const GenerationInput& input, bool history_is_broken)
{
    const UpscaledFrame& frame = input.frame;
    sl::Constants constants{};
    if (!describe_camera(input.camera, constants)) return false;

    constants.jitterOffset = { frame.jitter.x, frame.jitter.y };
    constants.mvecScale = { 1.0f / frame.render_size.width, 1.0f / frame.render_size.height };  // our motion is in pixels
    constants.depthInverted = sl::Boolean::eTrue;
    constants.cameraMotionIncluded = sl::Boolean::eTrue;
    constants.motionVectors3D = sl::Boolean::eFalse;
    constants.motionVectorsJittered = sl::Boolean::eFalse;
    constants.reset = history_is_broken ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    succeeded(streamline.set_constants(constants, *token, VIEWPORT), "constants");
    return true;
}

// Tells Streamline which textures to use. Without input it forgets the last ones.
static void pass_textures(ID3D12GraphicsCommandList* commands, const GenerationInput* input)
{
    static bool passed_before = false;
    if (!input && !passed_before) return;
    passed_before = input != nullptr;

    const uint32_t state = (uint32_t)D3D12_RESOURCE_STATE_COMMON;
    const auto until_shown = sl::ResourceLifecycle::eValidUntilPresent;
    sl::Resource depth(sl::ResourceType::eTex2d, input ? input->depth : nullptr, state);
    sl::Resource motion(sl::ResourceType::eTex2d, input ? input->motion : nullptr, state);
    sl::Resource picture(sl::ResourceType::eTex2d, input ? input->picture_without_interface : nullptr, state);
    const bool has_picture = input && input->picture_without_interface;

    const sl::ResourceTag textures[] = {
        { input ? &depth : nullptr, sl::kBufferTypeDepth, until_shown },
        { input ? &motion : nullptr, sl::kBufferTypeMotionVectors, until_shown },
        { has_picture ? &picture : nullptr, sl::kBufferTypeHUDLessColor, until_shown },
    };
    succeeded(streamline.set_textures(*token, VIEWPORT, textures, 3, commands), "textures");
}

static void free_memory_after_a_while(bool is_wanted)
{
    static int unused_frames = 0;
    if (is_wanted || !uses_memory) { unused_frames = 0; return; }
    if (++unused_frames <= FRAMES_BEFORE_CLEANUP) return;

    unused_frames = 0;
    uses_memory = false;
    streamline.free_resources(sl::kFeatureDLSS_G, VIEWPORT);
    log_line("frame generation: memory given back");
}

int frame_generation_prepare(ID3D12GraphicsCommandList* commands, const GenerationInput* input)
{
    if (!started || (!token && !get_new_token())) return 0;

    int frames = wanted_frames();
    free_memory_after_a_while(frames > 0);
    set_reflex(frames > 0);

    // Menus and loading screens have no 3D scene, so there is nothing to generate from.
    // Wait for a few good frames after one.
    scenes_in_a_row = input ? scenes_in_a_row + 1 : 0;
    if (scenes_in_a_row < SCENES_BEFORE_START) frames = 0;

    static bool generated_last_time = false;
    if (input)
    {
        const bool just_started = frames > 0 && !generated_last_time;
        if (!describe_frame(*input, input->frame.history_is_broken || just_started)) frames = 0;
    }
    generated_last_time = frames > 0;

    set_generated_frames(frames);
    pass_textures(commands, frames > 0 ? input : nullptr);
    return frames;
}


// ---- Around showing a frame ----

// Reflex wants to know when each part of a frame begins and ends.
static void mark(sl::PCLMarker marker)
{
    if (token) streamline.set_marker(marker, *token);
}

void frame_generation_before_present()
{
    if (!started) return;
    mark(sl::PCLMarker::eRenderSubmitEnd);
    mark(sl::PCLMarker::ePresentStart);
}

static void log_shown_frames(int shown)
{
    static int frames = 0, total = 0;
    total += shown;
    if (++frames < 600) return;
    log_line("frame generation: %.2f frames shown per real one", total / 600.0);
    frames = total = 0;
}

void frame_generation_after_present()
{
    if (!started) return;
    mark(sl::PCLMarker::ePresentEnd);
    token = nullptr;

    sl::DLSSGState state{};
    if (streamline.get_generation_state(VIEWPORT, state, nullptr) != sl::Result::eOk) return;
    crash_guard.count_good_frame();
    if (!is_generating) return;

    log_shown_frames((int)state.numFramesActuallyPresented);
    static int times_logged = 0;
    if (state.status != sl::DLSSGStatus::eOk && times_logged++ < 10) log_line("frame generation: status %x", (unsigned)state.status);
}

void frame_generation_begin_frame()
{
    if (!started || !get_new_token()) return;

    if (wanted_frames() > 0) succeeded(streamline.reflex_sleep(*token), "Reflex sleep");
    mark(sl::PCLMarker::eSimulationStart);
    mark(sl::PCLMarker::eSimulationEnd);
    mark(sl::PCLMarker::eRenderSubmitStart);
}
