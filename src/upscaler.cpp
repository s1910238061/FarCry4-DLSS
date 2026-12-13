#include "upscaler.h"
#include "context_state.h"
#include "gpu_timer.h"
#include "log.h"
#include "shaders.h"

#include <d3dcompiler.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <initializer_list>

#include "nvsdk_ngx_helpers.h"  // NVIDIA's library. It calls itself "NGX".

// Identifies this mod to NVIDIA's driver. It is a random number.
static const char* const PROJECT_ID = "7b0b6c1e-5d0f-4b7e-9a53-2f1c8e64d4f4";

static const struct { const char* name; float scale; NVSDK_NGX_PerfQuality_Value ngx_value; } QUALITIES[QUALITY_LEVELS] = {
    { "Quality", 1 / 1.5f, NVSDK_NGX_PerfQuality_Value_MaxQuality },
    { "Balanced", 0.58f, NVSDK_NGX_PerfQuality_Value_Balanced },
    { "Performance", 0.5f, NVSDK_NGX_PerfQuality_Value_MaxPerf },
    { "Ultra Performance", 1 / 3.0f, NVSDK_NGX_PerfQuality_Value_UltraPerformance },
};

static const int DLAA_QUALITY = -1;    // used in place of a DLSS quality level
static const int NOTHING_CREATED = -2;

struct Upscaler
{
    // DirectX
    ComPtr<ID3D11Device1> device;
    ComPtr<ID3D11DeviceContext1> context;
    ComPtr<ID3DDeviceContextState> own_state;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11ComputeShader> prepare_shader, prepare_multisampled_shader, load_picture_shader, finish_shader;

    // NVIDIA
    NVSDK_NGX_Parameter* ngx_parameters = nullptr;
    NVSDK_NGX_Handle* dlss = nullptr;

    // What DLSS was created for. If one of these changes it has to be created again.
    Size render_size, output_size;
    int quality = NOTHING_CREATED;
    int model = 0;

    // What DLSS reads and writes. "result" is the output after sharpening.
    OwnTexture color, depth, motion, dlss_output, result;

    ComPtr<ID3D11Resource> game_motion;  // where the game drew its motion in this frame
    bool had_game_motion = false;

    bool is_ready = false;
    bool has_failed = false;
    bool file_is_missing = false;
    bool runs_on_dxvk = false;
    bool restart_history = true;         // forget the old frames, for example after switching it on
    ULONGLONG last_success = 0;

    bool ran_in_this_frame = false;
    UpscaledFrame latest;

    GpuTimer timer;
    CrashGuard crash_guard{ "starting" };
};
static Upscaler& upscaler = *new Upscaler;  // never deleted, see common.h


// ---- Settings and state ----

const char* quality_name(int quality) { return QUALITIES[quality].name; }
float quality_scale(int quality) { return QUALITIES[quality].scale; }

Size quality_render_size(int quality, Size output_size)
{
    const float scale = QUALITIES[quality].scale;
    Size size;  // rounded to a multiple of 4
    size.width = ((UINT)(output_size.width * scale + 2)) & ~3u;
    size.height = ((UINT)(output_size.height * scale + 2)) & ~3u;
    return size;
}

bool upscaler_has_failed() { return upscaler.has_failed; }
bool upscaler_is_wanted() { return settings.mode != Mode::Off && !upscaler.has_failed; }
bool upscaler_is_active() { return upscaler_is_wanted() && upscaler.is_ready && !upscaler.render_size.is_empty(); }

UpscalerStatus upscaler_status()
{
    if (upscaler.runs_on_dxvk) return UpscalerStatus::BlockedByDxvk;
    if (upscaler.file_is_missing) return UpscalerStatus::FileMissing;
    if (upscaler.has_failed) return UpscalerStatus::Failed;
    return GetTickCount64() - upscaler.last_success < 500 ? UpscalerStatus::Running : UpscalerStatus::Waiting;
}

void choose_mode(Mode mode)
{
    if (mode == settings.mode) return;
    if (mode != Mode::Off) settings.last_active_mode = mode;
    settings.mode = mode;
    upscaler.restart_history = true;

    const char* name = mode == Mode::Off ? "the game's own anti-aliasing" : mode == Mode::DLSS ? "DLSS" : "DLAA";
    log_line("switched to %s%s", name, mode != Mode::Off && upscaler.has_failed ? ", but it failed earlier (see above)" : "");
}

void toggle_mode() { choose_mode(settings.mode == Mode::Off ? settings.last_active_mode : Mode::Off); }

void upscaler_measure(bool on) { upscaler.timer.switch_on(on); }
float upscaler_gpu_time() { return upscaler.timer.milliseconds(); }


// From now on the game's own anti-aliasing is used. This is a clean end, not a crash.
static void give_up()
{
    upscaler.has_failed = true;
    upscaler.crash_guard.end();
}


// ---- Starting ----

bool OwnTexture::create(ID3D11Device* device, DXGI_FORMAT format, Size size)
{
    texture.Reset();
    input.Reset();
    output.Reset();

    D3D11_TEXTURE2D_DESC description = {};
    description.Width = size.width;
    description.Height = size.height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = format;
    description.SampleDesc.Count = 1;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;

    return SUCCEEDED(device->CreateTexture2D(&description, nullptr, &texture)) &&
           SUCCEEDED(device->CreateShaderResourceView(texture.Get(), nullptr, &input)) &&
           SUCCEEDED(device->CreateUnorderedAccessView(texture.Get(), nullptr, &output));
}

static bool compile_shader(const char* function, ComPtr<ID3D11ComputeShader>& shader, const char* multisampled = "0")
{
    const D3D_SHADER_MACRO definitions[] = { { "MULTISAMPLED", multisampled }, { nullptr, nullptr } };
    ComPtr<ID3DBlob> program, errors;
    const HRESULT result = D3DCompile(SHADER_SOURCE, strlen(SHADER_SOURCE), nullptr, definitions, nullptr, function,
                                      "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &program, &errors);
    if (FAILED(result))
    {
        log_line("shader %s: %s", function, errors ? (const char*)errors->GetBufferPointer() : "could not be compiled");
        return false;
    }
    return SUCCEEDED(upscaler.device->CreateComputeShader(program->GetBufferPointer(), program->GetBufferSize(), nullptr, &shader));
}

// DXVK is a popular tool that translates DirectX to Vulkan. NVIDIA's library can't work with
// its devices, so recognise them by an interface that only DXVK has.
static bool is_dxvk(ID3D11Device* device)
{
    static const GUID VULKAN_INTEROP = { 0xe2ef5fa5, 0xdc21, 0x4af7, { 0x90, 0xc4, 0xf6, 0x7e, 0xf6, 0xa0, 0x93, 0x23 } };
    ComPtr<IUnknown> found;
    return SUCCEEDED(device->QueryInterface(VULKAN_INTEROP, &found));
}

static bool start_directx(ID3D11DeviceContext* game_context)
{
    ComPtr<ID3D11Device> device;
    game_context->GetDevice(&device);

    if (is_dxvk(device.Get()))
    {
        upscaler.runs_on_dxvk = true;
        log_line("the game runs on DXVK; DLSS and DLAA need normal DirectX 11");
        return false;
    }
    if (FAILED(device.As(&upscaler.device)) || FAILED(game_context->QueryInterface(IID_PPV_ARGS(&upscaler.context))))
    {
        log_line("DirectX 11.1 is missing");
        return false;
    }

    const D3D_FEATURE_LEVEL level = device->GetFeatureLevel();
    D3D_FEATURE_LEVEL level_received;
    const bool single_threaded = (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) != 0;
    if (FAILED(upscaler.device->CreateDeviceContextState(single_threaded ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0,
                                                         &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device1),
                                                         &level_received, &upscaler.own_state)))
    {
        log_line("could not create a context state");
        return false;
    }

    const D3D11_BUFFER_DESC buffer = { sizeof(ShaderConstants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    return SUCCEEDED(device->CreateBuffer(&buffer, nullptr, &upscaler.constants)) &&
           compile_shader("PrepareFrame", upscaler.prepare_shader) &&
           compile_shader("PrepareFrame", upscaler.prepare_multisampled_shader, "1") &&
           compile_shader("LoadPicture", upscaler.load_picture_shader) &&
           compile_shader("Finish", upscaler.finish_shader);
}

static bool start_nvidia_library()
{
    wchar_t folder[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, settings_folder(), -1, folder, MAX_PATH);
    const wchar_t* folders[] = { folder };
    NVSDK_NGX_FeatureCommonInfo info = {};
    info.PathListInfo.Path = folders;  // where it should look for nvngx_dlss.dll
    info.PathListInfo.Length = 1;

    NVSDK_NGX_Result result = NVSDK_NGX_D3D11_Init_with_ProjectID(PROJECT_ID, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0",
                                                                  folder, upscaler.device.Get(), &info);
    if (NVSDK_NGX_FAILED(result)) { log_line("NVIDIA's library could not start: %08x", result); return false; }

    result = NVSDK_NGX_D3D11_GetCapabilityParameters(&upscaler.ngx_parameters);
    if (NVSDK_NGX_FAILED(result)) { log_line("NVIDIA's library does not answer: %08x", result); return false; }

    int available = 0;
    upscaler.ngx_parameters->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &available);
    if (available) return true;

    char dll[MAX_PATH + 16];
    sprintf_s(dll, "%snvngx_dlss.dll", settings_folder());
    upscaler.file_is_missing = GetFileAttributesA(dll) == INVALID_FILE_ATTRIBUTES;
    if (upscaler.file_is_missing) log_line("nvngx_dlss.dll is missing next to FarCry4.exe");
    else log_line("DLSS is not available here: it needs an NVIDIA RTX card and a current driver");
    return false;
}

static bool start_if_needed(ID3D11DeviceContext* game_context)
{
    if (upscaler.is_ready) return true;

    upscaler.crash_guard.begin();
    upscaler.is_ready = start_directx(game_context) && start_nvidia_library();
    if (!upscaler.is_ready) give_up();
    return upscaler.is_ready;
}

static bool is_created_for(Size render_size, Size output_size, int quality)
{
    return upscaler.dlss && upscaler.render_size == render_size && upscaler.output_size == output_size &&
           upscaler.quality == quality && upscaler.model == settings.model;
}

// Creating DLSS needs the slow way of saving the game's state, running it doesn't.
static ID3DDeviceContextState* state_for_creating(Size render_size, Size output_size, int quality)
{
    return is_created_for(render_size, output_size, quality) ? nullptr : upscaler.own_state.Get();
}

// Creates DLSS, or DLAA if quality is DLAA_QUALITY, together with the textures it needs.
static bool create_dlss(Size render_size, Size output_size, int quality)
{
    if (is_created_for(render_size, output_size, quality)) return true;
    const bool is_dlaa = quality == DLAA_QUALITY;

    if (upscaler.dlss) NVSDK_NGX_D3D11_ReleaseFeature(upscaler.dlss);
    upscaler.dlss = nullptr;
    upscaler.render_size = render_size;
    upscaler.output_size = output_size;
    upscaler.quality = quality;
    upscaler.model = settings.model;
    upscaler.timer.reset();
    camera_set_sizes(render_size, output_size);

    const DXGI_FORMAT HDR = DXGI_FORMAT_R16G16B16A16_FLOAT;  // colours without an upper limit
    ID3D11Device* device = upscaler.device.Get();
    if (!upscaler.color.create(device, HDR, render_size) ||
        !upscaler.depth.create(device, DXGI_FORMAT_R32_FLOAT, render_size) ||
        !upscaler.motion.create(device, DXGI_FORMAT_R16G16_FLOAT, render_size) ||
        !upscaler.dlss_output.create(device, HDR, output_size) ||
        !upscaler.result.create(device, is_dlaa ? HDR : DXGI_FORMAT_B8G8R8A8_UNORM, output_size))
    {
        log_line("could not create the textures");
        return false;
    }

    NVSDK_NGX_DLSS_Create_Params request = {};
    request.Feature = { render_size.width, render_size.height, output_size.width, output_size.height,
                        is_dlaa ? NVSDK_NGX_PerfQuality_Value_DLAA : QUALITIES[quality].ngx_value };
    request.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted;
    if (is_dlaa) request.InFeatureCreateFlags |= NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;

    // The AI model can be chosen for every quality level separately. We use the same for all.
    for (const char* name : { NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality,
                              NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance,
                              NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance })
        upscaler.ngx_parameters->Set(name, (unsigned)settings.model);

    const NVSDK_NGX_Result result = NGX_D3D11_CREATE_DLSS_EXT(upscaler.context.Get(), &upscaler.dlss, upscaler.ngx_parameters, &request);
    if (NVSDK_NGX_FAILED(result)) { log_line("DLSS could not be created: %08x", result); return false; }

    log_line("%s created, %ux%u to %ux%u, model %c", is_dlaa ? "DLAA" : QUALITIES[quality].name, render_size.width, render_size.height,
             output_size.width, output_size.height, 'A' + settings.model - 1);
    upscaler.restart_history = true;
    return true;
}


// ---- Running ----

static void run_shader(ID3D11ComputeShader* shader, const ShaderConstants* constants, std::initializer_list<ID3D11ShaderResourceView*> inputs,
                       std::initializer_list<ID3D11UnorderedAccessView*> outputs, Size size)
{
    ID3D11DeviceContext1* context = upscaler.context.Get();
    if (constants) context->UpdateSubresource(upscaler.constants.Get(), 0, nullptr, constants, 0, 0);
    context->CSSetShader(shader, nullptr, 0);
    context->CSSetConstantBuffers(0, 1, upscaler.constants.GetAddressOf());
    context->CSSetShaderResources(0, (UINT)inputs.size(), inputs.begin());
    context->CSSetUnorderedAccessViews(0, (UINT)outputs.size(), outputs.begin(), nullptr);
    context->Dispatch((size.width + 7) / 8, (size.height + 7) / 8, 1);  // the shaders work on blocks of 8x8 pixels
    clear_compute_textures(context);
}

static ShaderConstants frame_constants()
{
    ShaderConstants constants;
    constants.render_size[0] = (float)upscaler.render_size.width;
    constants.render_size[1] = (float)upscaler.render_size.height;
    constants.output_size[0] = (float)upscaler.output_size.width;
    constants.output_size[1] = (float)upscaler.output_size.height;
    constants.is_finished_picture = upscaler.quality != DLAA_QUALITY;

    if (camera_was_shifted())
    {
        constants.jitter[0] = camera_jitter().x;
        constants.jitter[1] = camera_jitter().y;
    }
    // Every step on the slider makes fine detail stronger by the same amount, up to 4 times.
    if (settings.sharpness) constants.sharpness = (1 - 1 / (1 + 0.3f * settings.sharpness)) / 0.75f;
    return constants;
}

void upscaler_remember_motion(ID3D11RenderTargetView* motion_target)
{
    if (!motion_target || mod_is_drawing || !upscaler_is_active()) return;

    D3D11_RENDER_TARGET_VIEW_DESC view;
    motion_target->GetDesc(&view);
    const bool is_2d = view.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D || view.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2DMS;
    if (view.Format != DXGI_FORMAT_R16G16_FLOAT || !is_2d) return;

    D3D11_TEXTURE2D_DESC texture;
    ComPtr<ID3D11Texture2D> found = texture_behind(motion_target, texture);
    if (texture.Width != upscaler.render_size.width || texture.Height != upscaler.render_size.height) return;
    if (!(texture.BindFlags & D3D11_BIND_SHADER_RESOURCE)) return;
    upscaler.game_motion = found;
}

static ComPtr<ID3D11ShaderResourceView> view_of_game_motion(bool multisampled)
{
    ComPtr<ID3D11ShaderResourceView> view;
    if (!upscaler.game_motion) return view;

    D3D11_SHADER_RESOURCE_VIEW_DESC description = {};
    description.Format = DXGI_FORMAT_R16G16_FLOAT;
    description.ViewDimension = multisampled ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
    if (!multisampled) description.Texture2D.MipLevels = 1;
    upscaler.device->CreateShaderResourceView(upscaler.game_motion.Get(), &description, &view);
    return view;
}

// Copies colour, depth and motion of the scene into our own textures.
static void prepare_frame(ShaderConstants& constants, ID3D11ShaderResourceView* color, ID3D11ShaderResourceView* depth, bool multisampled)
{
    ComPtr<ID3D11ShaderResourceView> motion = view_of_game_motion(multisampled);
    constants.has_game_motion = motion != nullptr;
    upscaler.had_game_motion = motion != nullptr;

    run_shader(multisampled ? upscaler.prepare_multisampled_shader.Get() : upscaler.prepare_shader.Get(), &constants,
               { color, depth, motion.Get() },
               { upscaler.color.output.Get(), upscaler.depth.output.Get(), upscaler.motion.output.Get() }, upscaler.render_size);
}

// Lets DLSS work on our textures and sharpens what it made. It ends up in "result".
static bool run_dlss_and_sharpen(const ShaderConstants& constants)
{
    NVSDK_NGX_D3D11_DLSS_Eval_Params request = {};
    request.Feature.pInColor = upscaler.color.texture.Get();
    request.Feature.pInOutput = upscaler.dlss_output.texture.Get();
    request.pInDepth = upscaler.depth.texture.Get();
    request.pInMotionVectors = upscaler.motion.texture.Get();
    request.InJitterOffsetX = constants.jitter[0];
    request.InJitterOffsetY = constants.jitter[1];
    request.InRenderSubrectDimensions = { upscaler.render_size.width, upscaler.render_size.height };
    request.InMVScaleX = 1;
    request.InMVScaleY = 1;
    request.InReset = upscaler.restart_history;

    const NVSDK_NGX_Result result = NGX_D3D11_EVALUATE_DLSS_EXT(upscaler.context.Get(), upscaler.dlss, upscaler.ngx_parameters, &request);
    if (NVSDK_NGX_FAILED(result))
    {
        log_line("DLSS failed with %08x and is switched off", result);
        give_up();
        return false;
    }
    clear_compute_textures(upscaler.context.Get());
    run_shader(upscaler.finish_shader.Get(), &constants, { upscaler.dlss_output.input.Get(), upscaler.color.input.Get() },
               { upscaler.result.output.Get() }, upscaler.output_size);

    UpscaledFrame& frame = upscaler.latest;
    frame.depth = upscaler.depth.texture.Get();
    frame.motion = upscaler.motion.texture.Get();
    frame.result = upscaler.result.texture.Get();
    frame.render_size = upscaler.render_size;
    frame.output_size = upscaler.output_size;
    frame.jitter = { constants.jitter[0], constants.jitter[1] };
    frame.used_dlss = upscaler.quality != DLAA_QUALITY;
    frame.history_is_broken = upscaler.restart_history || !upscaler.had_game_motion;
    upscaler.ran_in_this_frame = true;

    upscaler.restart_history = false;
    upscaler.last_success = GetTickCount64();
    return true;
}

bool upscaler_take_frame(UpscaledFrame& frame)
{
    const bool ran = upscaler.ran_in_this_frame;
    upscaler.ran_in_this_frame = false;
    if (ran) frame = upscaler.latest;
    return ran;
}

void upscaler_end_frame()
{
    upscaler.crash_guard.count_good_frame();
    upscaler.game_motion.Reset();  // never use the motion of an old frame
    camera_next_frame();
}

// Fills in how the camera moved. Only used when the game provides no motion itself.
static void add_camera_motion(ShaderConstants& constants, const float* camera, const float* previous_camera)
{
    if (!camera || !previous_camera || memcmp(camera, previous_camera, 16 * sizeof(float)) == 0) return;

    Matrix now, before, back_to_world;
    for (int i = 0; i < 16; ++i)
    {
        now.at[i / 4][i % 4] = camera[i];
        before.at[i / 4][i % 4] = previous_camera[i];
    }
    if (!invert(now, back_to_world)) return;

    // From this screen back into the world, and from there onto the previous screen.
    const Matrix to_previous_screen = multiply(back_to_world, before);
    for (int i = 0; i < 16; ++i) constants.to_previous_screen[i] = (float)to_previous_screen.at[i / 4][i % 4];
    constants.camera_is_still = 0;
}

static bool dlaa_can_use(const D3D11_TEXTURE2D_DESC& target, const D3D11_TEXTURE2D_DESC& color)
{
    const bool fits = target.Width && target.Width == color.Width && target.Height == color.Height &&
                      target.SampleDesc.Count == 1 && target.MipLevels == 1 &&
                      (target.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS || target.Format == DXGI_FORMAT_R16G16B16A16_FLOAT);
    static bool logged = false;
    if (!fits && !logged)
    {
        logged = true;
        log_line("unexpected textures: target %ux%u format %u samples %u, colour %ux%u samples %u", target.Width, target.Height,
                 target.Format, target.SampleDesc.Count, color.Width, color.Height, color.SampleDesc.Count);
    }
    return fits;
}

bool upscaler_run_dlaa(ID3D11DeviceContext* context, ID3D11RenderTargetView* target, ID3D11ShaderResourceView* color,
                       ID3D11ShaderResourceView* depth, const float* camera, const float* previous_camera)
{
    D3D11_TEXTURE2D_DESC target_description, color_description;
    ComPtr<ID3D11Texture2D> target_texture = texture_behind(target, target_description);
    texture_behind(color, color_description);

    if (!upscaler_is_wanted() || !target || !color || !depth || !start_if_needed(context) ||
        !dlaa_can_use(target_description, color_description))
    {
        upscaler.game_motion.Reset();
        camera_forget_frame();
        return false;
    }

    const Size size = { target_description.Width, target_description.Height };
    bool succeeded = false;
    {
        SavedState saved(upscaler.context.Get(), state_for_creating(size, size, DLAA_QUALITY));
        if (create_dlss(size, size, DLAA_QUALITY))
        {
            ShaderConstants constants = frame_constants();
            add_camera_motion(constants, camera, previous_camera);

            upscaler.timer.start(upscaler.context.Get());
            prepare_frame(constants, color, depth, color_description.SampleDesc.Count > 1);
            succeeded = run_dlss_and_sharpen(constants);
            if (succeeded) upscaler.context->CopyResource(target_texture.Get(), upscaler.result.texture.Get());
            upscaler.timer.stop(upscaler.context.Get());
        }
        else give_up();
    }
    upscaler_end_frame();
    return succeeded;
}

bool upscaler_keep_scene(ID3D11DeviceContext* context, ID3D11ShaderResourceView* color, ID3D11ShaderResourceView* depth,
                         Size render_size, Size output_size)
{
    if (!start_if_needed(context)) return false;

    SavedState saved(upscaler.context.Get(), state_for_creating(render_size, output_size, settings.quality));
    const bool created = create_dlss(render_size, output_size, settings.quality);
    if (created)
    {
        ShaderConstants constants = frame_constants();
        prepare_frame(constants, color, depth, false);
    }
    else give_up();

    upscaler.game_motion.Reset();
    return created;
}

void upscaler_run_dlss(ID3D11Texture2D* small_picture, ID3D11Texture2D* large_picture)
{
    {
        SavedState saved(upscaler.context.Get());

        D3D11_SHADER_RESOURCE_VIEW_DESC description = {};
        description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        description.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        description.Texture2D.MipLevels = 1;
        ComPtr<ID3D11ShaderResourceView> view;
        if (SUCCEEDED(upscaler.device->CreateShaderResourceView(small_picture, &description, &view)))
        {
            upscaler.timer.start(upscaler.context.Get());
            run_shader(upscaler.load_picture_shader.Get(), nullptr, { view.Get() }, { upscaler.color.output.Get() }, upscaler.render_size);
            if (run_dlss_and_sharpen(frame_constants())) upscaler.context->CopyResource(large_picture, upscaler.result.texture.Get());
            upscaler.timer.stop(upscaler.context.Get());
        }
        else
        {
            static bool logged = false;
            if (!logged) log_line("DLSS: could not read the game's small picture");
            logged = true;
        }
    }
    upscaler_end_frame();
}
