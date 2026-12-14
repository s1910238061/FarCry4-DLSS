#include "scene.h"

#include <math.h>
#include <string.h>

// The same places as in src/camera.cpp. SLIDE is only used by the test game.
enum { POSITION = 8, PREVIOUS_POSITION = 9, PROJECTION = 30, VIEW_PROJECTION = 40, LOCAL_VIEW_PROJECTION = 44,
       PREVIOUS_LOCAL_VIEW_PROJECTION = 48, RENDER_SIZE = 52, SLIDE = 56 };

struct Direction { double x, y, z; };

static Direction cross(Direction a, Direction b)
{
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}

static Direction with_length_1(Direction a)
{
    const double length = sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    return { a.x / length, a.y / length, a.z / length };
}

ViewNumbers scene_camera(double time, Size size, double shift_x, double shift_y)
{
    // These were recorded in Far Cry 4: the lens, and how depth is calculated (1 = near, 0 = far).
    const double LENS_X = 0.9065738, LENS_Y = 1.611687;
    const double DEPTH_SCALE = 1.250016e-5, DEPTH_OFFSET = 0.1000013;

    const double position[3] = { -2986 + 0.02 * time, -847 + 0.035 * time, 271.7 };
    const double turn = 0.3 + 0.004 * time, tilt = -0.12 + 0.0007 * time;
    const Direction forward = with_length_1({ cos(turn) * cos(tilt), sin(turn) * cos(tilt), sin(tilt) });
    const Direction right = with_length_1(cross(forward, { 0, 0, 1 }));
    const Direction up = cross(right, forward);

    double camera[4][4] = {
        { LENS_X * right.x, LENS_X * right.y, LENS_X * right.z, 0 },
        { LENS_Y * up.x, LENS_Y * up.y, LENS_Y * up.z, 0 },
        { -DEPTH_SCALE * forward.x, -DEPTH_SCALE * forward.y, -DEPTH_SCALE * forward.z, DEPTH_OFFSET },
        { forward.x, forward.y, forward.z, 0 },
    };
    const double move_x = 2 * shift_x / size.width, move_y = -2 * shift_y / size.height;
    for (int i = 0; i < 4; ++i)
    {
        camera[0][i] += move_x * camera[3][i];
        camera[1][i] += move_y * camera[3][i];
    }

    ViewNumbers numbers;
    auto& at = numbers.at;
    for (int row = 0; row < 4; ++row)
    {
        double from_zero = camera[row][3];
        for (int i = 0; i < 4; ++i) at[LOCAL_VIEW_PROJECTION + row][i] = (float)camera[row][i];
        for (int i = 0; i < 3; ++i)
        {
            at[VIEW_PROJECTION + row][i] = (float)camera[row][i];
            from_zero -= camera[row][i] * position[i];
        }
        at[VIEW_PROJECTION + row][3] = (float)from_zero;
    }
    for (int i = 0; i < 3; ++i) at[POSITION][i] = (float)position[i];

    at[PROJECTION][0] = (float)LENS_X;
    at[PROJECTION][2] = (float)-move_x;
    at[PROJECTION + 1][1] = (float)LENS_Y;
    at[PROJECTION + 1][2] = (float)-move_y;
    at[PROJECTION + 2][2] = (float)DEPTH_SCALE;
    at[PROJECTION + 2][3] = (float)DEPTH_OFFSET;
    at[PROJECTION + 3][2] = -1;

    at[RENDER_SIZE][0] = (float)size.width;
    at[RENDER_SIZE][1] = (float)size.height;
    at[RENDER_SIZE][2] = 1.0f / size.width;
    at[RENDER_SIZE][3] = 1.0f / size.height;
    at[SLIDE][0] = (float)(1.5 * sin(time * 0.06));

    scene_set_previous(numbers, numbers);
    return numbers;
}

void scene_set_previous(ViewNumbers& now, const ViewNumbers& before)
{
    const ViewNumbers copy = before;  // "now" and "before" may be the same
    memcpy(now.at[PREVIOUS_POSITION], copy.at[POSITION], sizeof copy.at[0]);
    memcpy(now.at[PREVIOUS_LOCAL_VIEW_PROJECTION], copy.at[LOCAL_VIEW_PROJECTION], 4 * sizeof copy.at[0]);
    now.at[SLIDE][1] = copy.at[SLIDE][0];
}
