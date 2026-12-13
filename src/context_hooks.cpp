// A DirectX object starts with a table of pointers to its functions (the "vtable"). The
// game calls DirectX through this table, so replacing an entry makes the game call us.
#include "context_hooks.h"
#include "camera.h"
#include "context_state.h"
#include "ground_detail.h"
#include "log.h"
#include "scene_finder.h"
#include "texture_detail.h"
#include "upscaler.h"

#include <intrin.h>
#include <string.h>

// Positions in the table, in the order in which DirectX declares the functions.
enum
{
    PS_SET_SAMPLERS = 10,
    MAP = 14,
    UNMAP = 15,
    OM_SET_RENDER_TARGETS = 33,
    OM_SET_RENDER_TARGETS_AND_UAVS = 34,
};

typedef void (STDMETHODCALLTYPE* SetSamplersFunction)(ID3D11DeviceContext*, UINT, UINT, ID3D11SamplerState* const*);
typedef HRESULT (STDMETHODCALLTYPE* MapFunction)(ID3D11DeviceContext*, ID3D11Resource*, UINT, D3D11_MAP, UINT, D3D11_MAPPED_SUBRESOURCE*);
typedef void (STDMETHODCALLTYPE* UnmapFunction)(ID3D11DeviceContext*, ID3D11Resource*, UINT);
typedef void (STDMETHODCALLTYPE* SetTargetsFunction)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);
typedef void (STDMETHODCALLTYPE* SetTargetsAndUavsFunction)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*,
                                                            UINT, UINT, ID3D11UnorderedAccessView* const*, const UINT*);

static SetSamplersFunction original_set_samplers;
static MapFunction original_map;
static UnmapFunction original_unmap;
static SetTargetsFunction original_set_targets;
static SetTargetsAndUavsFunction original_set_targets_and_uavs;

static ID3D11DeviceContext* hooked_context;


// ---- Camera buffers ----
//
// To send numbers to the graphics card, the game calls Map, which gives it a piece of
// memory, writes the numbers there, and calls Unmap. For buffers that may contain a camera we
// give the game our own memory instead. At Unmap we can then change the numbers before
// copying them to the real place. (Reading them back from the real memory would be slow.)

struct BorrowedBuffer
{
    ID3D11Resource* buffer = nullptr;  // null = this entry is free
    void* real_memory = nullptr;
    UINT size = 0;
    alignas(16) float numbers[LARGEST_CAMERA_BUFFER / sizeof(float)];
};
static BorrowedBuffer borrowed_buffers[16];

// Returns 0 if it is not a constant buffer.
static UINT constant_buffer_size(ID3D11Resource* resource)
{
    if (!resource) return 0;
    D3D11_RESOURCE_DIMENSION kind;
    resource->GetType(&kind);
    if (kind != D3D11_RESOURCE_DIMENSION_BUFFER) return 0;

    D3D11_BUFFER_DESC description;
    ((ID3D11Buffer*)resource)->GetDesc(&description);
    return (description.BindFlags & D3D11_BIND_CONSTANT_BUFFER) ? description.ByteWidth : 0;
}

static HRESULT STDMETHODCALLTYPE our_map(ID3D11DeviceContext* context, ID3D11Resource* resource, UINT part, D3D11_MAP type,
                                         UINT flags, D3D11_MAPPED_SUBRESOURCE* mapped)
{
    const HRESULT result = original_map(context, resource, part, type, flags, mapped);

    const bool game_will_write = SUCCEEDED(result) && mapped && type == D3D11_MAP_WRITE_DISCARD;
    if (!game_will_write || mod_is_drawing || !upscaler_is_active()) return result;

    const UINT size = constant_buffer_size(resource);
    if (!camera_wants_buffer(size)) return result;

    for (BorrowedBuffer& borrowed : borrowed_buffers)
    {
        if (borrowed.buffer) continue;
        borrowed.buffer = resource;
        borrowed.real_memory = mapped->pData;
        borrowed.size = size;
        mapped->pData = borrowed.numbers;
        break;
    }
    return result;
}

static void STDMETHODCALLTYPE our_unmap(ID3D11DeviceContext* context, ID3D11Resource* resource, UINT part)
{
    for (BorrowedBuffer& borrowed : borrowed_buffers)
    {
        if (borrowed.buffer != resource) continue;
        camera_edit_buffer(borrowed.numbers, borrowed.size);
        memcpy(borrowed.real_memory, borrowed.numbers, borrowed.size);
        borrowed.buffer = nullptr;
        break;
    }
    original_unmap(context, resource, part);
}


// ---- Drawing targets ----

// NVIDIA's TXAA is a file of its own that also calls DirectX. If the caller is inside that
// file, TXAA must be switched on in the game.
static void look_for_txaa(void* caller)
{
    static BYTE* const begin = (BYTE*)GetModuleHandleA("GFSDK_TXAA.win64.dll");
    if (!begin) return;
    static const DWORD size = ((IMAGE_NT_HEADERS*)(begin + ((IMAGE_DOS_HEADER*)begin)->e_lfanew))->OptionalHeader.SizeOfImage;
    if (caller >= begin && caller < begin + size) scene_finder_note_txaa();
}

static void before_targets_change(ID3D11DeviceContext* context, UINT count, ID3D11RenderTargetView* const* targets, ID3D11DepthStencilView* depth)
{
    // When the game draws its objects it fills five textures at once. The fifth one
    // receives how far every pixel has moved since the last frame.
    if (targets && count >= 5 && count <= 8)
    {
        upscaler_remember_motion(targets[4]);
        ground_detail_keep(context);
    }

    if (scene_finder_target_changed(context, count, targets, depth))
        context_hooks_install(context);  // our own drawing can remove the hooks
}

static void STDMETHODCALLTYPE our_set_targets(ID3D11DeviceContext* context, UINT count, ID3D11RenderTargetView* const* targets,
                                              ID3D11DepthStencilView* depth)
{
    look_for_txaa(_ReturnAddress());
    before_targets_change(context, count, targets, depth);
    original_set_targets(context, count, targets, depth);
}

static void STDMETHODCALLTYPE our_set_targets_and_uavs(ID3D11DeviceContext* context, UINT count, ID3D11RenderTargetView* const* targets,
                                                       ID3D11DepthStencilView* depth, UINT first_uav, UINT uav_count,
                                                       ID3D11UnorderedAccessView* const* uavs, const UINT* counters)
{
    look_for_txaa(_ReturnAddress());
    before_targets_change(context, count, targets, depth);
    original_set_targets_and_uavs(context, count, targets, depth, first_uav, uav_count, uavs, counters);
}


// ---- Samplers ----

static void STDMETHODCALLTYPE our_set_samplers(ID3D11DeviceContext* context, UINT first, UINT count, ID3D11SamplerState* const* samplers)
{
    ID3D11SamplerState* replaced[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
    if (samplers && count <= D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT && texture_detail_replace(context, count, samplers, replaced))
        samplers = replaced;
    original_set_samplers(context, first, count, samplers);
}


// ---- Installing ----

template <class Function> static void install(void** table, int position, Function our_function, Function& original)
{
    if (table[position] == (void*)our_function) return;
    replace_pointer(&table[position], (void*)our_function, (void**)&original);
}

void context_hooks_install(ID3D11DeviceContext* context)
{
    if (!hooked_context)
    {
        hooked_context = context;
        log_line("watching the game's DirectX 11 context");
    }
    if (context != hooked_context) return;

    void** table = *(void***)context;
    install(table, PS_SET_SAMPLERS, &our_set_samplers, original_set_samplers);
    install(table, MAP, &our_map, original_map);
    install(table, UNMAP, &our_unmap, original_unmap);
    install(table, OM_SET_RENDER_TARGETS, &our_set_targets, original_set_targets);
    install(table, OM_SET_RENDER_TARGETS_AND_UAVS, &our_set_targets_and_uavs, original_set_targets_and_uavs);
}
