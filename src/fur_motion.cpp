#include "fur_motion.h"
#include "log.h"
#include "shader_code.h"

#include <string.h>

// The first number of an input or output of an instruction says what it is.
enum : UINT32
{
    TEMPORARY_WRITE_XYZ = 0x00100072,   // r0.xyz, written
    TEMPORARY_READ_XYZ = 0x00100246,    // r0.xyz, read
    TEMPORARY_READ_W = 0x00100ff6,      // r0.w, read four times
    TEMPORARY_READ_ONLY_W = 0x0010003a, // r0.w, read once
    OUTPUT_WRITE_W = 0x00102082,        // o0.w, written
    OUTPUT_WRITE_X = 0x00102012,        // o0.x, written
};

// Returns the number of the output with this name (the 3 in "o3"), or -1.
static int find_output(const Numbers& shader, const char* name)
{
    const size_t part = shader_find_part(shader, "OSGN");
    if (!part) return -1;

    const char* text = (const char*)&shader[part + 2];
    const size_t text_size = shader[part + 1];
    const UINT32 count = shader[part + 2];
    for (UINT32 i = 0; i < count; ++i)
    {
        const size_t entry = part + 4 + i * 6;  // six numbers for each output
        if (entry + 6 > shader.size()) return -1;
        const size_t name_at = shader[entry];
        if (name_at + strlen(name) < text_size && strcmp(text + name_at, name) == 0) return (int)shader[entry + 4];
    }
    return -1;
}

// The two places in the shader that have to be changed, and the one with the number of its
// temporary variables ("r0", "r1", ...).
struct FurPlaces
{
    size_t temporaries = 0;
    size_t layer = 0;              // where it stores how far out this layer is, in r(layer_variable).w
    size_t previous_position = 0;  // where it starts to calculate the previous position on the screen
    UINT32 layer_variable = 0;
    UINT32 previous_variable = 0;
};

static bool find_places(const Numbers& shader, size_t code, UINT32 layer_output, UINT32 previous_output, FurPlaces& places)
{
    const size_t end = shader_code_end(shader, code);
    for (size_t at = code + 4; at < end;)
    {
        const UINT32 kind = kind_of(shader[at]);
        const size_t length = shader_instruction_length(shader, at, end);
        if (length == 0) return false;
        const UINT32* n = &shader[at];

        if (kind == DECLARE_TEMPORARIES) places.temporaries = at;

        // mov o3.w, r0.w
        if (kind == MOV && length == 5 && n[1] == OUTPUT_WRITE_W && n[2] == layer_output && n[3] == TEMPORARY_READ_ONLY_W)
        {
            places.layer = at;
            places.layer_variable = n[4];
        }
        // dp4 o4.x, r0.xyzw, (camera)
        if (!places.previous_position && length > 5 && n[1] == OUTPUT_WRITE_X && n[2] == previous_output && n[3] == 0x00100e46)
        {
            places.previous_position = at;
            places.previous_variable = n[4];
        }
        at += length;
    }
    return places.temporaries && places.layer && places.previous_position > places.layer;
}

// At "layer" the shader still knows the way from the skin to the layer:
//     r0.xyz = direction and length of the hair, r0.w = how far out the layer is (0 to 1)
// We keep it in a variable of our own and add it to the previous position later.
static bool correct_shader(Numbers& shader)
{
    if (shader.empty()) return false;

    const int layer_output = find_output(shader, "_furTextureDepth");
    const int previous_output = find_output(shader, "_projectedPosition_Previous");
    if (layer_output < 0 || previous_output < 0) return false;

    const size_t code = shader_find_code(shader);
    FurPlaces places;
    if (!code || !find_places(shader, code, layer_output, previous_output, places)) return false;

    const UINT32 ours = shader[places.temporaries + 1]++;  // one more variable; the last one is ours

    // mul ours.xyz, r0.xyz, r0.w
    const UINT32 keep_way[] = { instruction(MUL, 7), TEMPORARY_WRITE_XYZ, ours,
                                TEMPORARY_READ_XYZ, places.layer_variable, TEMPORARY_READ_W, places.layer_variable };
    // add r0.xyz, r0.xyz, ours.xyz
    const UINT32 add_way[] = { instruction(ADD, 7), TEMPORARY_WRITE_XYZ, places.previous_variable,
                               TEMPORARY_READ_XYZ, places.previous_variable, TEMPORARY_READ_XYZ, ours };

    // The later one first, so that the other place doesn't move.
    shader.insert(shader.begin() + places.previous_position, add_way, add_way + 7);
    shader.insert(shader.begin() + places.layer, keep_way, keep_way + 7);

    shader_finish(shader, code, 14);
    return true;
}


// ---- Installing ----

typedef HRESULT (STDMETHODCALLTYPE* CreateVertexShaderFunction)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11VertexShader**);
static CreateVertexShaderFunction original_create_vertex_shader;

static HRESULT STDMETHODCALLTYPE our_create_vertex_shader(ID3D11Device* device, const void* code, SIZE_T size, ID3D11ClassLinkage* linkage,
                                                          ID3D11VertexShader** result)
{
    Numbers shader = shader_read(code, size);
    if (result && correct_shader(shader))
    {
        const HRESULT created = original_create_vertex_shader(device, shader.data(), shader.size() * 4, linkage, result);
        log_line("corrected the movement of fur in a shader: %s", SUCCEEDED(created) ? "done" : "failed, using the game's own");
        if (SUCCEEDED(created)) return created;
    }
    return original_create_vertex_shader(device, code, size, linkage, result);
}

void fur_motion_install()
{
    const int CREATE_VERTEX_SHADER = 12;  // position in the function table
    shader_hook_creation(CREATE_VERTEX_SHADER, (void*)&our_create_vertex_shader, (void**)&original_create_vertex_shader);
}
