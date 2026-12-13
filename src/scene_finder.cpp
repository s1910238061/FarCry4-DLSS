#include "scene_finder.h"
#include "context_state.h"
#include "ground_detail.h"
#include "log.h"
#include "low_resolution.h"
#include "settings.h"
#include "texture_detail.h"
#include "upscaler.h"

// What the game is about to draw into.
struct Target
{
    ComPtr<ID3D11Texture2D> texture;
    D3D11_TEXTURE2D_DESC info = {};
    UINT count = 0;          // it can draw into several textures at once
    bool has_depth = false;
};

struct FrameState
{
    // Steps 1 and 2
    ComPtr<ID3D11Texture2D> scene, scene_depth;
    Size scene_size;
    bool scene_is_finished = false;
    bool dlaa_ran = false;

    // Step 3: the picture before SMAA, and what SMAA makes of it
    ComPtr<ID3D11Texture2D> picture, smaa_result;
    bool smaa_found_edges = false;

    // Which of the game's own anti-aliasing we saw
    bool smaa_ran = false;
    bool txaa_ran = false;
    UINT msaa_samples = 1;

    // Step 4
    bool waiting_for_dlss = false;   // depth and motion were kept
    ComPtr<ID3D11Texture2D> small_picture, large_picture;
};
static FrameState& frame = *new FrameState;  // never deleted, see common.h

static Size window_size;
static bool upscaler_worked_last_frame = false;
static bool last_frame_used_txaa = false;
static bool last_frame_used_smaa = false;
static UINT last_frame_msaa_samples = 1;

static OwnTexture& clean_picture = *new OwnTexture;
static Size clean_picture_size;
static bool has_clean_picture = false;


Size scene_finder_window_size() { return window_size; }
void scene_finder_note_txaa() { frame.txaa_ran = true; }
bool scene_finder_game_uses_msaa() { return last_frame_msaa_samples > 1; }

const char* scene_finder_game_anti_aliasing()
{
    switch (last_frame_msaa_samples)
    {
    case 1: return last_frame_used_smaa ? "SMAA" : "No AA";
    case 2: return last_frame_used_txaa ? "TXAA 2x" : "MSAA 2x";
    case 4: return last_frame_used_txaa ? "TXAA 4x" : "MSAA 4x";
    case 8: return "MSAA 8x";
    default: return "MSAA";
    }
}

static Size size_of(const D3D11_TEXTURE2D_DESC& info) { return { info.Width, info.Height }; }

static bool is_normal_picture(const D3D11_TEXTURE2D_DESC& info)
{
    return info.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS || info.Format == DXGI_FORMAT_B8G8R8A8_UNORM;
}


// ---- A clean picture for frame generation ----

ID3D11Texture2D* scene_finder_take_clean_picture()
{
    const bool available = has_clean_picture;
    has_clean_picture = false;
    return available ? clean_picture.texture.Get() : nullptr;
}

static void copy_clean_picture(ID3D11DeviceContext* context)
{
    D3D11_TEXTURE2D_DESC info;
    frame.picture->GetDesc(&info);
    const Size size = size_of(info);
    if (size != window_size) return;

    if (clean_picture_size != size)
    {
        ComPtr<ID3D11Device> device;
        context->GetDevice(&device);
        clean_picture_size = {};
        if (!clean_picture.create(device.Get(), DXGI_FORMAT_B8G8R8A8_UNORM, size)) return;
        clean_picture_size = size;
    }
    context->CopyResource(clean_picture.texture.Get(), frame.picture.Get());
    has_clean_picture = true;
}


// ---- Messages for the log, if the scene can't be found ----

static int frames_without_scene;
static bool listing_targets;

static void list_targets_if_nothing_is_found()
{
    static int lists_written = 0;

    if (listing_targets) log_line("end of list");
    listing_targets = false;

    if (!upscaler_is_wanted() || frame.scene_is_finished) { frames_without_scene = 0; return; }
    if (++frames_without_scene != 120 || lists_written == 3) return;
    ++lists_written;
    listing_targets = true;
    log_line("DLSS or DLAA is on but found no 3D scene. The game draws into these textures in the next frame:");
}

static void list_target(const Target& target, ID3D11DepthStencilView* depth)
{
    if (!listing_targets || target.info.Width < 640) return;
    D3D11_TEXTURE2D_DESC depth_info;
    texture_behind(depth, depth_info);
    log_line("  %u textures: %ux%u format %u samples %u flags %x | depth %ux%u format %u samples %u flags %x | scene %s",
             target.count, target.info.Width, target.info.Height, target.info.Format, target.info.SampleDesc.Count,
             target.info.BindFlags, depth_info.Width, depth_info.Height, depth_info.Format, depth_info.SampleDesc.Count,
             depth_info.BindFlags, frame.scene ? "found" : "not found yet");
}


// ---- Step 1: the scene ----

static bool is_possible_scene_size(Size size)
{
    if (size == window_size) return true;
    return settings.mode == Mode::DLSS && !window_size.is_empty() && size == quality_render_size(settings.quality, window_size);
}

// With MSAA the game draws the scene with several samples for every pixel.
static void look_for_msaa(const Target& target)
{
    const bool is_scene_with_samples = target.has_depth && target.info.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS &&
                                       target.info.SampleDesc.Count > 1 && is_possible_scene_size(size_of(target.info));
    if (is_scene_with_samples) frame.msaa_samples = target.info.SampleDesc.Count;
}

static bool is_scene(const D3D11_TEXTURE2D_DESC& info)
{
    return info.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS && info.SampleDesc.Count == 1 &&
           is_possible_scene_size(size_of(info)) && (info.BindFlags & D3D11_BIND_SHADER_RESOURCE);
}

// Remembers the target if it looks like the scene. The last one before step 2 counts.
static void remember_scene(const Target& target, ID3D11DepthStencilView* depth)
{
    D3D11_TEXTURE2D_DESC info;
    ComPtr<ID3D11Texture2D> depth_texture = texture_behind(depth, info);
    const bool depth_fits = depth_texture && size_of(info) == size_of(target.info) && info.SampleDesc.Count == 1 &&
                            info.Format == DXGI_FORMAT_R32G8X24_TYPELESS && (info.BindFlags & D3D11_BIND_SHADER_RESOURCE);
    if (!depth_fits) return;

    frame.scene = target.texture;
    frame.scene_depth = depth_texture;
    frame.scene_size = size_of(target.info);
}


// ---- Step 2: the scene is finished ----

static bool is_first_step_after_scene(const D3D11_TEXTURE2D_DESC& info)
{
    const bool is_depth_copy = size_of(info) == frame.scene_size && info.Format == DXGI_FORMAT_R32_TYPELESS;
    const bool is_quarter_size = info.Width == frame.scene_size.width / 4 && info.Height == frame.scene_size.height / 4;
    return is_depth_copy || is_quarter_size;
}

// Returns true if the mod did some drawing.
static bool use_finished_scene(ID3D11DeviceContext* context)
{
    frame.scene_is_finished = true;
    texture_detail_set(context, NORMAL_DETAIL);

    // While the resolution is being switched, a few frames still have the old size. Skip them.
    const bool scene_is_small = frame.scene_size.width != window_size.width;
    if (settings.mode == Mode::Off || scene_is_small != (settings.mode == Mode::DLSS)) return false;

    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);

    const CD3D11_RENDER_TARGET_VIEW_DESC as_target(D3D11_RTV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R16G16B16A16_FLOAT);
    const CD3D11_SHADER_RESOURCE_VIEW_DESC as_color(D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R16G16B16A16_FLOAT, 0, 1);
    const CD3D11_SHADER_RESOURCE_VIEW_DESC as_depth(D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS, 0, 1);
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> color, depth;
    if (FAILED(device->CreateRenderTargetView(frame.scene.Get(), &as_target, &target)) ||
        FAILED(device->CreateShaderResourceView(frame.scene.Get(), &as_color, &color)) ||
        FAILED(device->CreateShaderResourceView(frame.scene_depth.Get(), &as_depth, &depth)))
    {
        static bool logged = false;
        if (!logged) log_line("found the scene, but could not read it");
        logged = true;
        return false;
    }

    if (scene_is_small) frame.waiting_for_dlss = upscaler_keep_scene(context, color.Get(), depth.Get(), frame.scene_size, window_size);
    else frame.dlaa_ran = upscaler_run_dlaa(context, target.Get(), color.Get(), depth.Get());
    if (frame.dlaa_ran) upscaler_worked_last_frame = true;
    return true;
}


// ---- Step 3: SMAA ----

// The game runs SMAA after DLAA, which would only blur the picture a second time. So the
// picture from before SMAA is put back.
//
// SMAA is recognised by its steps: first the game draws the finished picture (together with
// a second texture), then the edges that SMAA found, then the smoothed picture.
static void undo_smaa(ID3D11DeviceContext* context, const Target& target)
{
    const bool same_size = !target.has_depth && size_of(target.info) == frame.scene_size && target.info.SampleDesc.Count == 1;
    const bool is_picture = target.info.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS;
    const bool is_edges = target.info.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS;

    if (same_size && target.count == 2 && is_picture)
    {
        frame.picture = target.texture;
        frame.smaa_found_edges = false;
    }
    else if (same_size && target.count == 1 && is_edges && frame.picture)
    {
        frame.smaa_found_edges = true;
    }
    else if (same_size && target.count == 1 && is_picture && frame.smaa_found_edges)
    {
        frame.smaa_result = target.texture;
        frame.smaa_ran = true;
    }
    else if (frame.smaa_result)
    {
        // The game goes on to something else, so SMAA is finished.
        if (frame.dlaa_ran && frame.picture != frame.smaa_result) context->CopyResource(frame.smaa_result.Get(), frame.picture.Get());
        frame.smaa_result.Reset();
        frame.picture.Reset();
        frame.smaa_found_edges = false;
    }
}


// ---- Step 4: the small picture is enlarged ----

// Returns true if the game is about to enlarge its picture.
static bool watch_for_enlarging(const Target& target)
{
    if (!frame.waiting_for_dlss || frame.large_picture || !is_normal_picture(target.info)) return false;
    const Size size = size_of(target.info);

    if (!frame.small_picture && !target.has_depth && target.count == 2 && size == frame.scene_size)
    {
        frame.small_picture = target.texture;
        return false;
    }
    if (frame.small_picture && target.count == 1 && size == window_size)
    {
        frame.large_picture = target.texture;
        return true;
    }
    return false;
}

// The game has enlarged its picture and goes on to the next step. Now DLSS replaces it.
static bool run_dlss_if_enlarged()
{
    if (!frame.large_picture) return false;

    const bool can_run = frame.waiting_for_dlss && frame.small_picture && !upscaler_has_failed();
    if (can_run)
    {
        frame.waiting_for_dlss = false;
        upscaler_run_dlss(frame.small_picture.Get(), frame.large_picture.Get());
        upscaler_worked_last_frame = !upscaler_has_failed();
    }
    frame.large_picture.Reset();
    frame.small_picture.Reset();
    return can_run;
}


// ---- All steps together ----

bool scene_finder_target_changed(ID3D11DeviceContext* context, UINT count, ID3D11RenderTargetView* const* targets,
                                 ID3D11DepthStencilView* depth)
{
    if (mod_is_drawing || upscaler_has_failed() || !targets || count == 0 || count > 8 || !targets[0]) return false;

    Target target;
    target.texture = texture_behind(targets[0], target.info);
    target.has_depth = depth != nullptr;
    for (UINT i = 0; i < count; ++i)
        if (targets[i]) ++target.count;  // the game may pass more places than it uses
    list_target(target, depth);
    look_for_msaa(target);

    bool mod_has_drawn = run_dlss_if_enlarged();

    if (!frame.scene_is_finished)
    {
        if (target.count != 1) return mod_has_drawn;
        if (target.has_depth && is_scene(target.info)) remember_scene(target, depth);
        else if (frame.scene && !target.has_depth && target.texture && target.texture != frame.scene && is_first_step_after_scene(target.info))
            mod_has_drawn |= use_finished_scene(context);
        return mod_has_drawn;
    }

    const bool picture_is_complete = frame.dlaa_ran && frame.picture && frame.picture != target.texture;
    if (settings.generated_frames && picture_is_complete && !has_clean_picture) copy_clean_picture(context);

    if (!watch_for_enlarging(target)) undo_smaa(context, target);
    return mod_has_drawn;
}

void scene_finder_begin_frame()
{
    if (frame.waiting_for_dlss)
    {
        static int times_logged = 0;
        if (times_logged++ < 3) log_line("DLSS: the game did not enlarge this frame");
        upscaler_end_frame();
    }
    list_targets_if_nothing_is_found();
    last_frame_used_smaa = frame.smaa_ran;
    last_frame_used_txaa = frame.txaa_ran;
    last_frame_msaa_samples = frame.msaa_samples;
    frame = FrameState();
}

void scene_finder_end_frame(ID3D11DeviceContext* context, Size new_window_size)
{
    run_dlss_if_enlarged();
    window_size = new_window_size;

    // Ask the game for the resolution that the next frames need.
    const bool use_dlss = settings.mode == Mode::DLSS && !upscaler_has_failed() && !scene_finder_game_uses_msaa();
    const Size render_size = use_dlss ? quality_render_size(settings.quality, window_size) : Size();
    if (!window_size.is_empty() && (use_dlss || settings.mode != Mode::DLSS)) low_resolution_set(render_size, window_size);

    // Sharper textures only help if DLSS or DLAA really works.
    const bool sharper = upscaler_worked_last_frame && use_dlss && settings.sharper_textures;
    if (sharper) texture_detail_set(context, settings.quality);
    else texture_detail_set(context, upscaler_worked_last_frame ? FULL_RESOLUTION : NORMAL_DETAIL);
    ground_detail_set(context, sharper ? quality_scale(settings.quality) : 1.0f);
    upscaler_worked_last_frame = false;
}
