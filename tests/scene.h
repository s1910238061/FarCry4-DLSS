// The 3D scene of the test game: 89 pillars on a floor with a checkerboard pattern. Every
// fourth pillar slides back and forth. Nothing in it comes from Far Cry 4.
//
// What is the same as in Far Cry 4 is the way it is drawn: the layout of the camera's numbers,
// the reversed depth, and the five textures that are filled at once.
#pragma once
#include "../src/common.h"

// The numbers that the game sends for its camera. They are divided into registers of four.
// The game sends 60 of them, see "view_buffer" in src/camera.cpp.
const int VIEW_REGISTERS = 60;
struct ViewNumbers
{
    float at[VIEW_REGISTERS][4] = {};
};

// Calculates the camera for a moment in time. The shift is measured in pixels of "size".
ViewNumbers scene_camera(double time, Size size, double shift_x = 0, double shift_y = 0);

// Copies the parts that describe the last frame. The scene's shader needs them for motion.
void scene_set_previous(ViewNumbers& now, const ViewNumbers& before);

// The scene is drawn without any model files, the shader works out all points by itself.
const UINT SCENE_POINTS = 36;    // of one box
const UINT SCENE_OBJECTS = 90;   // the floor and the pillars

static const char* const SCENE_SHADERS = R"(
cbuffer View : register(b0) { float4 view[60]; }

static const int POSITION = 8, PREVIOUS_POSITION = 9, CAMERA = 44, PREVIOUS_CAMERA = 48, SLIDE = 56;
static const float3 PLACE_IN_WORLD = float3(-2986, -847, 270);  // far from 0, like in the game

struct Point
{
    float4 screen : SV_Position;
    float3 place : PLACE;
    float3 normal : NORMAL;             // the direction that the surface faces
    float4 now : NOW;
    float4 before : BEFORE;
};

float4 to_screen(int camera, float3 place)
{
    float4 p = float4(place, 1);
    return float4(dot(view[camera], p), dot(view[camera + 1], p), dot(view[camera + 2], p), dot(view[camera + 3], p));
}

Point DrawPoint(uint id : SV_VertexID, uint object : SV_InstanceID)
{
    static const uint CORNERS[36] = { 0,1,2, 2,1,3,  4,6,5, 5,6,7,  0,4,1, 1,4,5,  2,3,6, 6,3,7,  0,2,4, 4,2,6,  1,5,3, 3,5,7 };
    static const float3 NORMALS[6] = { float3(0,0,-1), float3(0,0,1), float3(0,-1,0), float3(0,1,0), float3(-1,0,0), float3(1,0,0) };
    uint corner = CORNERS[id];
    float3 box = float3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);

    float3 place;
    if (object == 0) place = (box - float3(0.5, 0.5, 1)) * float3(400, 400, 1);
    else
    {
        float angle = object * 2.399, distance = 4 + object * 1.1;  // a spiral
        float height = 2 + frac(object * 0.37) * 4;
        place = float3(cos(angle), sin(angle), 0) * distance + (box - float3(0.5, 0.5, 0)) * float3(0.35, 0.35, height);
    }
    bool slides = object > 0 && object % 4 == 1;
    float3 direction = slides ? float3(-sin(0.3), cos(0.3), 0) : 0;

    Point result;
    result.now = to_screen(CAMERA, PLACE_IN_WORLD + place + direction * view[SLIDE].x - view[POSITION].xyz);
    result.before = to_screen(PREVIOUS_CAMERA, PLACE_IN_WORLD + place + direction * view[SLIDE].y - view[PREVIOUS_POSITION].xyz);
    result.screen = result.now;
    result.place = place;
    result.normal = NORMALS[id / 6];
    return result;
}

struct Textures
{
    float4 color : SV_Target0;
    float4 unused_1 : SV_Target1;
    float4 unused_2 : SV_Target2;
    float4 unused_3 : SV_Target3;
    float2 motion : SV_Target4;         // 1 = the width of the screen
};

Textures DrawSurface(Point input)
{
    Textures output = (Textures)0;
    output.motion = (input.before.xy / input.before.w - input.now.xy / input.now.w) * float2(0.5, -0.5);

    float3 side = abs(input.normal);
    float2 on_surface = side.z > 0.5 ? input.place.xy : side.x > 0.5 ? input.place.yz : input.place.xz;
    bool is_bright = (frac(on_surface.x * 0.5) < 0.5) != (frac(on_surface.y * 0.5) < 0.5);
    float light = 0.35 + 0.65 * saturate(dot(input.normal, normalize(float3(0.4, 0.3, 0.8))));
    output.color = float4(float3(1, 0.8, 0.6) * light * (is_bright ? 1.5 : 0.225), 1);
    return output;
}


// ---- Steps after the scene ----

Texture2D<float4> picture : register(t0);
SamplerState soft_sampler : register(s0);

// One triangle that covers the whole screen.
float4 WholeScreen(uint id : SV_VertexID) : SV_Position { return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1); }

// From the bright, unfinished colours to normal ones.
float4 FinishColors(float4 pixel : SV_Position) : SV_Target { return float4(sqrt(saturate(picture[pixel.xy].rgb / 1.6)), 1); }

// The game enlarges its picture in the simple way.
cbuffer EnlargeNumbers : register(b1) { float2 output_size; }
float4 Enlarge(float4 pixel : SV_Position) : SV_Target { return picture.SampleLevel(soft_sampler, pixel.xy / output_size, 0); }

// One of many pictures that are added up to a perfect one.
float4 AddPart(float4 pixel : SV_Position) : SV_Target { return picture[pixel.xy] / 64; }

// Shows which size of a texture is used: each size contains only its own number.
Texture2D<float> numbered_sizes : register(t1);
SamplerState tested_sampler : register(s5);
float4 ShowTextureSize(float4 pixel : SV_Position) : SV_Target { return numbered_sizes.Sample(tested_sampler, pixel.xy * 8 / 256); }
)";
