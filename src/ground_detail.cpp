#include "ground_detail.h"
#include "log.h"
#include "shader_code.h"

// The first number of an input or output of an instruction says what it is.
enum : UINT32
{
    WRITE_XY = 0x00100032,        // r0.xy, written
    WRITE_ZW = 0x001000c2,        // r0.zw, written
    WRITE_ALL = 0x001000f2,       // r0.xyzw, written
    READ_ALL = 0x00100e46,        // r0.xyzw, read
    BUFFER = 0x00208e46,          // cb0[...], declared
    BUFFER_READ_X = 0x00208006,   // cb0[0].x, read four times
};

// Is this a constant buffer, no matter which of its letters (x, y, z, w) are read?
static bool is_buffer(UINT32 number) { return (number & 0xfffff00f) == 0x00208006; }

// Our number is in a constant buffer. The game's shaders use the places 0 to 8, DirectX has 14.
static const UINT OUR_BUFFER = 13;

static ID3D11Buffer* our_buffer;  // never released, like everything that the game may still use

struct GroundPlaces
{
    size_t first_buffer = 0;  // where the first constant buffer is declared
    size_t slopes = 0;        // behind the instructions that measure how fast the texture moves
    UINT32 variable = 0;      // the variable with the result
};

// The shaders of the ground are recognised by how they choose the size:
//     mad r4.xy, ..., cb5[0].xy, cb5[0].zw     the place in the huge texture
//     deriv_rtx_coarse r5.xy, r4.xy            how far it moves from one pixel to the next
//     deriv_rty_coarse r5.zw, r4.xy            and from one line to the next
// Only the first two letters of r4 differ, the compiler uses whatever is free.
static bool find_places(const Numbers& shader, size_t code, GroundPlaces& places)
{
    const size_t end = shader_code_end(shader, code);
    size_t before = 0;
    int times_found = 0;
    for (size_t at = code + 4; at < end;)
    {
        const UINT32 kind = kind_of(shader[at]);
        const size_t length = shader_instruction_length(shader, at, end);
        if (length == 0) return false;

        if (kind == DECLARE_CONSTANT_BUFFER)
        {
            if (!places.first_buffer) places.first_buffer = at;
            if (shader[at + 2] == OUR_BUFFER) return false;
        }

        const size_t next = at + length;
        if (kind == DERIV_RTX_COARSE && length == 5 && next + 5 <= end && before)
        {
            const UINT32* place = &shader[before];
            const UINT32* along_x = &shader[at];
            const UINT32* along_y = &shader[next];
            const bool is_place = kind_of(place[0]) == MAD && (place[0] >> 24) == 11 && is_buffer(place[5]) && is_buffer(place[8]) &&
                                  place[6] == place[9] && place[7] == 0 && place[10] == 0;
            const bool is_x = along_x[1] == WRITE_XY && along_x[4] == place[2];
            const bool is_y = kind_of(along_y[0]) == DERIV_RTY_COARSE && along_y[1] == WRITE_ZW && along_y[2] == along_x[2] && along_y[4] == along_x[4];
            if (is_place && is_x && is_y)
            {
                places.slopes = next + 5;
                places.variable = along_x[2];
                ++times_found;
            }
        }
        before = at;
        at = next;
    }
    return times_found == 1 && places.first_buffer;
}

static bool correct_shader(Numbers& shader)
{
    if (shader.empty()) return false;
    const size_t code = shader_find_code(shader);
    GroundPlaces places;
    if (!code || !find_places(shader, code, places)) return false;

    // mad r5, r5, ours, r5
    // This is r5 * (1 + ours). So if our number is missing, which counts as 0, nothing changes.
    const UINT32 r = places.variable;
    const UINT32 make_smaller[] = { instruction(MAD, 10), WRITE_ALL, r, READ_ALL, r, BUFFER_READ_X, OUR_BUFFER, 0, READ_ALL, r };
    const UINT32 declare[] = { instruction(DECLARE_CONSTANT_BUFFER, 4), BUFFER, OUR_BUFFER, 1 };

    // The later one first, so that the other place doesn't move.
    shader.insert(shader.begin() + places.slopes, make_smaller, make_smaller + 10);
    shader.insert(shader.begin() + places.first_buffer, declare, declare + 4);
    shader_finish(shader, code, 14);
    return true;
}


// ---- Our number ----

void ground_detail_keep(ID3D11DeviceContext* context)
{
    if (our_buffer) context->PSSetConstantBuffers(OUR_BUFFER, 1, &our_buffer);
}

void ground_detail_set(ID3D11DeviceContext* context, float scale)
{
    static float current_scale = 1;
    if (!context || scale == current_scale) return;

    const float numbers[4] = { scale - 1 };
    if (!our_buffer)
    {
        ComPtr<ID3D11Device> device;
        context->GetDevice(&device);
        const CD3D11_BUFFER_DESC description(sizeof numbers, D3D11_BIND_CONSTANT_BUFFER);
        if (FAILED(device->CreateBuffer(&description, nullptr, &our_buffer))) return;
    }
    context->UpdateSubresource(our_buffer, 0, nullptr, numbers, 0, 0);
    current_scale = scale;
    ground_detail_keep(context);
}


// ---- Installing ----

typedef HRESULT (STDMETHODCALLTYPE* CreatePixelShaderFunction)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11PixelShader**);
static CreatePixelShaderFunction original_create_pixel_shader;

static HRESULT STDMETHODCALLTYPE our_create_pixel_shader(ID3D11Device* device, const void* code, SIZE_T size, ID3D11ClassLinkage* linkage,
                                                         ID3D11PixelShader** result)
{
    Numbers shader = shader_read(code, size);
    if (result && correct_shader(shader))
    {
        const HRESULT created = original_create_pixel_shader(device, shader.data(), shader.size() * 4, linkage, result);
        static bool was_logged;
        if (!was_logged || FAILED(created)) log_line("corrected the detail of the ground in a shader: %s", SUCCEEDED(created) ? "done" : "failed, using the game's own");
        was_logged = true;
        if (SUCCEEDED(created)) return created;
    }
    return original_create_pixel_shader(device, code, size, linkage, result);
}

void ground_detail_install()
{
    const int CREATE_PIXEL_SHADER = 15;  // position in the function table
    shader_hook_creation(CREATE_PIXEL_SHADER, (void*)&our_create_pixel_shader, (void**)&original_create_pixel_shader);
}
