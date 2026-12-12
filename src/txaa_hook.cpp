// TXAA is an older anti-aliasing technique by NVIDIA. It comes as a file of its own,
// GFSDK_TXAA.win64.dll, with a function that receives everything DLAA needs. If TXAA is
// selected in the game, we let DLAA do that work instead.
#include "txaa_hook.h"
#include "common.h"
#include "context_hooks.h"
#include "import_hook.h"
#include "scene_finder.h"
#include "settings.h"
#include "upscaler.h"

// The parameters were found by looking at the machine code of the game's file.
typedef UINT_PTR (*TxaaFunction)(void* txaa, ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
                                 ID3D11ShaderResourceView* color, ID3D11ShaderResourceView* depth, ID3D11ShaderResourceView* unknown_texture,
                                 UINT unknown_mode, float width, float height, float unknown_1, float unknown_2, float unknown_3,
                                 float unknown_4, const float* camera, const float* previous_camera);
static TxaaFunction original_txaa;

static UINT_PTR our_txaa(void* txaa, ID3D11DeviceContext* context, ID3D11RenderTargetView* target, ID3D11ShaderResourceView* color,
                         ID3D11ShaderResourceView* depth, ID3D11ShaderResourceView* unknown_texture, UINT unknown_mode, float width,
                         float height, float unknown_1, float unknown_2, float unknown_3, float unknown_4, const float* camera,
                         const float* previous_camera)
{
    scene_finder_note_txaa();
    context_hooks_watch_targets(false);

    bool dlaa_did_it = false;
    if (context && camera && previous_camera)
    {
        // DLSS is not possible here, because TXAA always works at the full resolution.
        if (settings.mode == Mode::DLAA) dlaa_did_it = upscaler_run_dlaa(context, target, color, depth, camera, previous_camera);
        context_hooks_install(context);
    }
    if (dlaa_did_it) return 0;
    return original_txaa(txaa, context, target, color, depth, unknown_texture, unknown_mode, width, height, unknown_1, unknown_2,
                         unknown_3, unknown_4, camera, previous_camera);
}

bool txaa_hook_install()
{
    HMODULE game = nullptr, txaa = nullptr;
    for (int attempt = 0; attempt < 600 && !(game && txaa); ++attempt)
    {
        if (attempt > 0) Sleep(100);
        game = GetModuleHandleA("FC64.dll");
        txaa = GetModuleHandleA("GFSDK_TXAA.win64.dll");
    }
    if (!game || !txaa) return false;

    // Early versions of this mod were installed in place of the TXAA file. Two at once would
    // get in each other's way, so leave the work to that one.
    if (GetProcAddress(txaa, "dlaa_toggle")) return false;

    original_txaa = (TxaaFunction)GetProcAddress(txaa, "TxaaResolveDX");
    return original_txaa && redirect_import(game, "TxaaResolveDX", (void*)&our_txaa, (void*)original_txaa) > 0;
}
