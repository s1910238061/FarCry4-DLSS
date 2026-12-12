// The small programs that run on the graphics card, written in Microsoft's language HLSL.
// They are compiled when DLSS starts. Each one handles a single pixel and is run for all of
// them at once.
#pragma once

// The numbers the programs get from us. Must have the same order as "Constants" below.
struct ShaderConstants
{
    float to_previous_screen[16] = {};  // turns a place on this screen into the place on the last one
    float render_size[2] = {};
    float jitter[2] = {};
    float camera_is_still = 1;
    float has_game_motion = 0;
    float sharpness = 0;
    float is_finished_picture = 0;      // 1 = normal colours (DLSS), 0 = the bright, unfinished scene (DLAA)
    float output_size[2] = {};
    float unused[2] = {};
};

static const char* const SHADER_SOURCE = R"(
cbuffer Constants : register(b0)
{
    row_major float4x4 to_previous_screen;
    float2 render_size;
    float2 jitter;
    float camera_is_still;
    float has_game_motion;
    float sharpness;
    float is_finished_picture;
    float2 output_size;
    float2 unused;
};

RWTexture2D<float4> color_output : register(u0);
RWTexture2D<float> depth_output : register(u1);
RWTexture2D<float2> motion_output : register(u2);


// ---- PrepareFrame: copies colour, depth and motion into the textures that DLSS reads ----

// With the game's MSAA or TXAA every pixel consists of several samples.
#if MULTISAMPLED
Texture2DMS<float4> game_color : register(t0);
Texture2DMS<float> game_depth : register(t1);
Texture2DMS<float2> game_motion : register(t2);
#define READ(texture, pixel, sample) texture.Load(pixel, sample)
#else
Texture2D<float4> game_color : register(t0);
Texture2D<float> game_depth : register(t1);
Texture2D<float2> game_motion : register(t2);
#define READ(texture, pixel, sample) texture[pixel]
#endif

float brightest_channel(float3 color) { return max(color.r, max(color.g, color.b)); }

[numthreads(8, 8, 1)]
void PrepareFrame(uint2 pixel : SV_DispatchThreadID)
{
    uint width, height, samples = 1;
#if MULTISAMPLED
    game_color.GetDimensions(width, height, samples);
#else
    game_color.GetDimensions(width, height);
#endif
    if (pixel.x >= width || pixel.y >= height) return;

    // Average the samples. Very bright ones count less, or a single one would make a
    // jagged edge. Also find the sample that is nearest to the camera.
    float4 color_sum = 0;
    float weight_sum = 0;
    float nearest_depth = -1;
    uint nearest_sample = 0;
    for (uint i = 0; i < samples; ++i)
    {
        float4 color = READ(game_color, pixel, i);
        color = (color == color) ? clamp(color, 0, 60000) : 0;  // "not a number" becomes black
        float weight = 1 / (1 + brightest_channel(color.rgb));
        color_sum += color * weight;
        weight_sum += weight;

        float depth = READ(game_depth, pixel, i);
        if (depth > nearest_depth)  // this game counts backwards: 1 is near, 0 is far
        {
            nearest_depth = depth;
            nearest_sample = i;
        }
    }
    color_output[pixel] = color_sum / weight_sum;
    depth_output[pixel] = nearest_depth;

    // Where was this point in the last frame? First the answer for a world in which only
    // the camera moves.
    float2 position = pixel + 0.5 - jitter;
    float2 on_screen = position / render_size * float2(2, -2) + float2(-1, 1);
    float4 before = mul(float4(on_screen, nearest_depth, 1), to_previous_screen);
    float2 previous_position = (before.xy / before.w * float2(0.5, -0.5) + 0.5) * render_size;

    // Hands and weapon move together with the camera. Almost nothing else is closer than
    // about 0.9 metres, so everything that close counts as standing still on the screen.
    bool is_weapon = nearest_depth > 0.111;
    bool nothing_moves = camera_is_still > 0 || is_weapon || !(before.w > 0);
    float2 motion = nothing_moves ? 0 : previous_position - position;

    // Better: the game's own answer. It also knows about animals, people and leaves.
    if (has_game_motion > 0)
    {
        float2 screens = READ(game_motion, pixel, nearest_sample);  // 1 = the width of the screen
        if (all(abs(screens) < 4)) motion = screens * render_size;  // also skips "not a number"
    }
    motion_output[pixel] = motion;
}


// ---- LoadPicture: copies the game's finished low-resolution picture for DLSS ----

Texture2D<float4> first_input : register(t0);
Texture2D<float4> second_input : register(t1);

[numthreads(8, 8, 1)]
void LoadPicture(uint2 pixel : SV_DispatchThreadID)
{
    color_output[pixel] = float4(saturate(first_input[pixel].rgb), 1);
}


// ---- Finish: sharpens what DLSS made ----

// The unfinished scene has no upper limit for brightness. This brings it into the range from
// 0 to 1, where sharpening works well. "Finish" undoes it at the end.
float3 read_squeezed(uint2 pixel, int2 offset)
{
    int2 position = clamp(int2(pixel) + offset, 0, int2(output_size) - 1);
    float3 color = max(first_input[position].rgb, 0);
    return is_finished_picture ? color : color / (1 + brightest_channel(color));
}

// Moves each pixel away from the average of its four neighbours, but only as far as no
// colour leaves the range from 0 to 1. The same idea as AMD's "RCAS".
float3 sharpen(uint2 pixel, float3 center)
{
    float3 above = read_squeezed(pixel, int2(0, -1));
    float3 left = read_squeezed(pixel, int2(-1, 0));
    float3 right = read_squeezed(pixel, int2(1, 0));
    float3 below = read_squeezed(pixel, int2(0, 1));

    float3 darkest = min(min(above, left), min(right, below));
    float3 brightest = max(max(above, left), max(right, below));
    float3 limit = max(-min(darkest, center) / max(4 * brightest, 1e-5),
                       (1 - max(brightest, center)) / min(4 * darkest - 4, -1e-5));

    float weight = max(-0.1875, min(brightest_channel(limit), 0)) * sharpness;
    return saturate((weight * (above + left + right + below) + center) / (4 * weight + 1));
}

[numthreads(8, 8, 1)]
void Finish(uint2 pixel : SV_DispatchThreadID)
{
    float3 color = read_squeezed(pixel, 0);
    if (sharpness > 0) color = sharpen(pixel, color);

    if (is_finished_picture)
    {
        color_output[pixel] = float4(saturate(color), 1);
        return;
    }
    float3 original_range = color / max(1 - brightest_channel(color), 1e-4);
    color_output[pixel] = float4(original_range, second_input[pixel].a);  // keep the game's own alpha
}
)";
