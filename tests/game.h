// A stand-in for Far Cry 4. It loads the mod like the game does and goes through the same
// steps in every frame. The mod can't tell the difference, so it can be tested without the game.
#pragma once
#include "scene.h"

#include <vector>

const Size WINDOW_SIZE = { 2560, 1440 };

// Writes dlaa.ini, opens a window outside of the screen and loads the mod.
bool game_start(const char* ini);

ID3D11Device* game_device();
ID3D11DeviceContext* game_context();
IDXGISwapChain* game_swap_chain();
bool game_shared_table_was_changed();  // has the mod changed the functions of all swap chains, even for a moment?
void game_replace_swap_chain(Size size = WINDOW_SIZE);  // throws it away and makes a new one for the same window
Size game_render_size();         // the size that the mod asked for
bool game_low_resolution_stops(); // does the mod switch it off while the game has another resolution?
bool game_mod_still_works();     // does the mod take part in the next frame?
bool game_low_resolution_is_on();  // is the mod asking for a low resolution right now?

// ---- The steps of a frame, see "One frame" in CLAUDE.md ----

void game_draw_scene(const ViewNumbers& view);
void game_scene_is_finished();   // DLAA runs here
void game_finish_colors();
void game_enlarge();
void game_start_interface();     // DLSS runs here
void game_draw_interface();      // a small pink box
void game_show();                // ends the frame

void game_draw_frame(const ViewNumbers& view);  // all steps except the last one
void game_run_frames(int count);                // of a scene that stands still

// ---- For the checks ----

// Draws one triangle over the whole target with one of the programs in scene.h.
void game_draw_whole_screen(ID3D11PixelShader* shader, Size size);
ComPtr<ID3D11PixelShader> game_compile_pixel_shader(const char* function);

// Gives the numbers to the graphics card the way the game does, so that the mod sees them.
void game_send_numbers(ID3D11Buffer* buffer, const void* numbers, UINT size_in_bytes);
ComPtr<ID3D11Buffer> game_create_buffer(UINT size_in_bytes);

// A picture with four bytes for each pixel: blue, green, red and one that isn't used.
struct Picture
{
    Size size;
    std::vector<BYTE> bytes;
    const BYTE* pixel(UINT x, UINT y) const { return &bytes[(y * size.width + x) * 4]; }
};
Picture game_read_picture();     // what game_draw_frame made
Picture game_read_window();      // what was last shown, with the mod's menu
Picture game_perfect_picture(double time);  // 64 full pictures of the same moment added up
void save_picture(const Picture& picture, const char* file_name);

bool picture_has_interface(const Picture& picture);

// One of the functions that the mod has for tests, see src/exports.def.
template <class Function> Function mod_function(const char* name)
{
    return (Function)GetProcAddress(GetModuleHandleA("dinput8.dll"), name);
}
