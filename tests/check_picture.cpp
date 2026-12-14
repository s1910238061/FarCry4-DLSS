// Compares the picture with a perfect one, once standing still and once moving.
#include "checks.h"
#include "game.h"

#include <math.h>
#include <stdio.h>

static const int FRAMES = 90;  // DLSS needs some frames until its picture is complete

// 0 = the same, 1 = as different as black and white. The edges and the line with the interface
// are left out.
static double difference(const Picture& a, const Picture& b)
{
    double sum = 0;
    size_t counted = 0;
    for (UINT y = 20; y < a.size.height - 120; ++y)
        for (UINT x = 40; x < a.size.width - 40; ++x)
            for (int color = 0; color < 3; ++color)
            {
                const double d = (a.pixel(x, y)[color] - b.pixel(x, y)[color]) / 255.0;
                sum += d * d;
                ++counted;
            }
    return sqrt(sum / counted);
}

static Picture draw(bool moving)
{
    ViewNumbers before;
    for (int i = 0; i < FRAMES; ++i)
    {
        ViewNumbers view = scene_camera(moving ? i : 0, game_render_size());
        const ViewNumbers unchanged = view;
        if (i > 0) scene_set_previous(view, before);
        before = unchanged;
        if (i > 0) game_show();
        game_draw_frame(view);
    }
    Picture picture = game_read_picture();
    game_show();
    return picture;
}

static bool compare(bool moving, double limit)
{
    const char* name = moving ? "moving" : "still";
    const Picture perfect = game_perfect_picture(moving ? FRAMES - 1 : 0);

    auto toggle_mode = mod_function<void (*)()>("dlaa_toggle");
    const Picture with_mod = draw(moving);
    toggle_mode();
    const Picture without_mod = draw(moving);
    toggle_mode();

    char file[40];
    sprintf_s(file, "%s_mod.bmp", name);
    save_picture(with_mod, file);
    sprintf_s(file, "%s_perfect.bmp", name);
    save_picture(perfect, file);

    const double error = difference(with_mod, perfect);
    const bool does_something = difference(with_mod, without_mod) > 0.001;
    const bool interface_is_fine = picture_has_interface(with_mod);
    printf("   %-6s error %.4f (limit %.4f), without the mod %.4f, interface %s%s\n", name, error, limit, difference(without_mod, perfect),
           interface_is_fine ? "fine" : "OVERWRITTEN", does_something ? "" : ", THE MOD DID NOTHING");
    return error <= limit && does_something && interface_is_fine;
}

bool check_picture(double still_limit, double moving_limit)
{
    printf("   %ux%u to %ux%u\n", game_render_size().width, game_render_size().height, WINDOW_SIZE.width, WINDOW_SIZE.height);
    const bool still_is_fine = compare(false, still_limit);
    const bool moving_is_fine = compare(true, moving_limit);
    return still_is_fine && moving_is_fine;
}

bool check_menu()
{
    mod_function<void (*)(int)>("menu_test_key")(VK_INSERT);
    game_run_frames(200);
    save_picture(game_read_window(), "menu.bmp");
    printf("   look at menu.bmp\n");
    return true;
}
