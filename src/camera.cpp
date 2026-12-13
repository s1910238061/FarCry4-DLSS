#include "camera.h"
#include "log.h"
#include "settings.h"

#include <math.h>

// Constant buffers are divided into registers of four numbers each.
typedef float Register[4];

// Where things are in the game's largest camera buffer, the "view buffer". The numbers are
// registers. They were found by comparing what the game sends in different situations.
namespace view_buffer
{
    const UINT SIZE = 960;  // bytes

    enum
    {
        POSITION = 8,
        PREVIOUS_POSITION = 9,
        SHORT_VIEW_PROJECTION = 10,           // only its rows x, y and w: registers 10, 11 and 13
        INVERSE_PROJECTION = 22,
        PROJECTION = 30,
        VIEW_PROJECTION = 40,
        LOCAL_VIEW_PROJECTION = 44,           // as if the camera were at 0,0,0
        PREVIOUS_LOCAL_VIEW_PROJECTION = 48,
        RENDER_SIZE = 52,                     // width, height, 1/width, 1/height
    };
}

// Distances on the screen can be measured in pixels or, as the graphics card does it, from
// -1 (left or bottom) to +1 (right or top). "Shift" below always means the second kind.
struct Shift { float x = 0, y = 0; };

static Size render_size, output_size;
static Jitter jitter;
static unsigned frame_number;

static int view_buffers_seen, view_buffers_shifted;  // in this frame
static int inverse_matrices_shifted;
static int fur_cameras_shifted;

static bool game_shift_known;        // in this frame
static Shift game_shift;             // the game's SMAA may move the camera as well
static Shift previous_game_shift;

// The lenses of the last few main cameras, to recognise the matrices that belong to them.
struct Lens { float x = 0, y = 0; };
static Lens known_lenses[4];
static int next_lens;

// The cameras of this frame. The world and the weapon in the player's hands use different
// lenses, so there is more than one.
struct SeenCamera
{
    float lens;
    int times_used;
    CameraView view;
};
static const int MAX_CAMERAS = 6;
static SeenCamera seen_cameras[MAX_CAMERAS];
static int seen_camera_count;


static bool nearly_equal(float a, float b) { return fabsf(a - b) <= 1e-3f * fabsf(b); }

void camera_set_sizes(Size new_render_size, Size new_output_size)
{
    render_size = new_render_size;
    output_size = new_output_size;
}

Jitter camera_jitter() { return jitter; }
bool camera_was_shifted() { return view_buffers_shifted > 0; }

void camera_forget_frame()
{
    view_buffers_seen = 0;
    view_buffers_shifted = 0;
}

// The Halton sequence: numbers between 0 and 1 that look random but fill the range evenly.
static float halton(int index, int base)
{
    float result = 0, fraction = 1;
    for (; index > 0; index /= base)
    {
        fraction /= base;
        result += fraction * (index % base);
    }
    return result;
}

static void choose_next_jitter()
{
    ++frame_number;

    // NVIDIA's advice: 8 different positions for every pixel of the output.
    int positions = 16;
    if (render_size.width && output_size.width > render_size.width)
    {
        const float scale = (float)output_size.width / render_size.width;
        positions = (int)ceilf(8 * scale * scale);
    }
    const int index = frame_number % positions + 1;
    jitter.x = halton(index, 2) - 0.5f;
    jitter.y = halton(index, 3) - 0.5f;
}

void camera_next_frame()
{
    static int times_logged = 0;
    if (frame_number % 600 == 0 || times_logged < 5)
    {
        ++times_logged;
        log_line("frame %u: jitter %+.3f %+.3f, view buffers %d (shifted %d), shadow and light matrices %d, simulated fur %d",
                 frame_number, jitter.x, jitter.y, view_buffers_seen, view_buffers_shifted, inverse_matrices_shifted, fur_cameras_shifted);
    }
    view_buffers_seen = view_buffers_shifted = inverse_matrices_shifted = fur_cameras_shifted = 0;
    game_shift_known = false;
    choose_next_jitter();
}

// How far a camera still has to be moved, so that the game's own shift and ours together
// are exactly our jitter.
static Shift missing_shift()
{
    Shift shift;
    shift.x = 2 * jitter.x / render_size.width - game_shift.x;
    shift.y = -2 * jitter.y / render_size.height - game_shift.y;
    return shift;
}


// ---- Remembering the camera for frame generation ----

static void remember_camera(const Register* registers)
{
    using namespace view_buffer;
    const float lens = registers[PROJECTION][0];

    for (int i = 0; i < seen_camera_count; ++i)
        if (seen_cameras[i].lens == lens) { ++seen_cameras[i].times_used; return; }
    if (seen_camera_count == MAX_CAMERAS) return;

    SeenCamera& camera = seen_cameras[seen_camera_count++];
    camera.lens = lens;
    camera.times_used = 1;
    CameraView& view = camera.view;

    for (int row = 0; row < 4; ++row)
        for (int i = 0; i < 4; ++i)
        {
            view.projection.at[row][i] = registers[PROJECTION + row][i];
            view.view_projection.at[row][i] = registers[LOCAL_VIEW_PROJECTION + row][i];
            view.previous_view_projection.at[row][i] = registers[PREVIOUS_LOCAL_VIEW_PROJECTION + row][i];
        }

    // Take the game's own shift out again. Row 0 is x, row 1 is y, row 3 is w.
    const float now[2] = { game_shift.x, game_shift.y };
    const float before[2] = { previous_game_shift.x, previous_game_shift.y };
    for (int row = 0; row < 2; ++row)
        for (int i = 0; i < 4; ++i)
        {
            view.projection.at[row][i] -= now[row] * registers[PROJECTION + 3][i];
            view.view_projection.at[row][i] -= now[row] * registers[LOCAL_VIEW_PROJECTION + 3][i];
            view.previous_view_projection.at[row][i] -= before[row] * registers[PREVIOUS_LOCAL_VIEW_PROJECTION + 3][i];
        }

    for (int i = 0; i < 3; ++i)
    {
        view.position[i] = registers[POSITION][i];
        view.previous_position[i] = registers[PREVIOUS_POSITION][i];
    }
}

bool camera_take_main_view(CameraView& view)
{
    // The world is drawn in several steps and the weapon in one, so the camera used most
    // often is the world's. If two are equal, take the one that sees more.
    const SeenCamera* main = nullptr;
    for (int i = 0; i < seen_camera_count; ++i)
    {
        const SeenCamera& camera = seen_cameras[i];
        if (!main || camera.times_used > main->times_used ||
            (camera.times_used == main->times_used && camera.lens < main->lens))
            main = &camera;
    }
    if (main) view = main->view;
    seen_camera_count = 0;
    return main != nullptr;
}


// ---- Shifting the cameras ----

static void remember_lens(const Register* registers)
{
    using namespace view_buffer;
    const Lens lens = { 1 / registers[PROJECTION][0], 1 / registers[PROJECTION + 1][1] };
    for (const Lens& known : known_lenses)
        if (known.x == lens.x && known.y == lens.y) return;
    known_lenses[next_lens] = lens;
    next_lens = (next_lens + 1) % 4;
}

// Shifts a camera matrix. The last step of drawing divides x and y by w, so adding
// "shift * w" to them moves the whole picture by "shift".
static void shift_matrix(float* row_x, float* row_y, const float* row_w, Shift shift)
{
    for (int i = 0; i < 4; ++i)
    {
        row_x[i] += shift.x * row_w[i];
        row_y[i] += shift.y * row_w[i];
    }
}

static void edit_view_buffer(Register* registers)
{
    using namespace view_buffer;
    ++view_buffers_seen;

    // The game also has cameras for shadows, reflections and the interface. The main ones
    // show perspective and draw at exactly the size DLSS works with.
    const float* projection_w = registers[PROJECTION + 3];
    const bool has_perspective = projection_w[0] == 0 && projection_w[1] == 0 && projection_w[2] == -1 && projection_w[3] == 0;
    const bool has_our_size = registers[RENDER_SIZE][0] == (float)render_size.width && registers[RENDER_SIZE][1] == (float)render_size.height;
    if (!has_perspective || !has_our_size || registers[PROJECTION][0] == 0) return;

    // A shift made by the game shows up, with the opposite sign, in the third column.
    const Shift shift_in_buffer = { -registers[PROJECTION][2], -registers[PROJECTION + 1][2] };
    if (!game_shift_known)
    {
        game_shift_known = true;
        previous_game_shift = game_shift;
        game_shift = shift_in_buffer;
    }

    if (settings.generated_frames) remember_camera(registers);
    remember_lens(registers);

    Shift shift;
    shift.x = 2 * jitter.x / render_size.width - shift_in_buffer.x;
    shift.y = -2 * jitter.y / render_size.height - shift_in_buffer.y;

    Register* r = registers;
    shift_matrix(r[SHORT_VIEW_PROJECTION], r[SHORT_VIEW_PROJECTION + 1], r[SHORT_VIEW_PROJECTION + 3], shift);
    shift_matrix(r[PROJECTION], r[PROJECTION + 1], r[PROJECTION + 3], shift);
    shift_matrix(r[VIEW_PROJECTION], r[VIEW_PROJECTION + 1], r[VIEW_PROJECTION + 3], shift);
    shift_matrix(r[LOCAL_VIEW_PROJECTION], r[LOCAL_VIEW_PROJECTION + 1], r[LOCAL_VIEW_PROJECTION + 3], shift);

    // The game measures how far things moved by comparing this frame's matrix with the last
    // one's. Both get the same shift, so it cancels out and doesn't look like movement.
    const Shift previous_shift = { shift.x + shift_in_buffer.x - previous_game_shift.x,
                                   shift.y + shift_in_buffer.y - previous_game_shift.y };
    shift_matrix(r[PREVIOUS_LOCAL_VIEW_PROJECTION], r[PREVIOUS_LOCAL_VIEW_PROJECTION + 1],
                 r[PREVIOUS_LOCAL_VIEW_PROJECTION + 3], previous_shift);

    // The inverse has to undo the shift.
    r[INVERSE_PROJECTION][3] -= r[INVERSE_PROJECTION][0] * shift.x;
    r[INVERSE_PROJECTION + 1][3] -= r[INVERSE_PROJECTION + 1][1] * shift.y;

    ++view_buffers_shifted;
}

// Three smaller buffers contain the inverse of the camera: it turns a pixel and its depth
// back into a place in the world. Shadows, lamps and ambient light are looked up with it, so
// it must be shifted too. Otherwise they would wobble by half a pixel in every frame.
static void shift_inverse_matrix(Register* matrix)
{
    // Is it such a matrix at all? The first two numbers of the last row must be (almost) zero ...
    for (int i = 0; i < 2; ++i)
        if (matrix[3][i] != 0 && fabsf(matrix[3][i]) > 1e-5f * fabsf(matrix[3][3])) return;

    // ... and the first two columns must be at right angles. Their lengths are the lens,
    // no matter which way the camera looks.
    float length_x = 0, length_y = 0, product = 0;
    for (int row = 0; row < 3; ++row)
    {
        length_x += matrix[row][0] * matrix[row][0];
        length_y += matrix[row][1] * matrix[row][1];
        product += matrix[row][0] * matrix[row][1];
    }
    length_x = sqrtf(length_x);
    length_y = sqrtf(length_y);
    if (!(length_x > 0 && length_y > 0) || fabsf(product) > 1e-3f * length_x * length_y) return;

    // Only change it if it belongs to one of the main cameras.
    for (const Lens& lens : known_lenses)
    {
        if (!(lens.x > 0) || !nearly_equal(length_x, lens.x) || !nearly_equal(length_y, lens.y)) continue;
        const Shift shift = missing_shift();
        for (int row = 0; row < 4; ++row)
            matrix[row][3] -= matrix[row][0] * shift.x + matrix[row][1] * shift.y;
        ++inverse_matrices_shifted;
        return;
    }
}

// Simulated fur is drawn by NVIDIA's HairWorks. It doesn't use the game's camera buffers, it
// has one of its own, which starts with the camera matrix. Without the shift the fur would
// stay where it is while everything else moves, and DLSS would see it shake in every frame.
static void shift_fur_camera(Register* matrix)
{
    // HairWorks stores its matrices the other way round than the game: the columns, not the
    // rows, are x, y, z and w. Compare the directions of x, y and w.
    float xx = 0, yy = 0, ww = 0, xw = 0, yw = 0;
    for (int row = 0; row < 3; ++row)
    {
        const float x = matrix[row][0], y = matrix[row][1], w = matrix[row][3];
        xx += x * x;
        yy += y * y;
        ww += w * w;
        xw += x * w;
        yw += y * w;
    }
    if (!(ww > 0)) return;  // no perspective: the fur's shadow is being drawn

    // Without a shift, x and y are at right angles to w. So what they have in common with w
    // is a shift made by the game, and what is left is the lens.
    const Shift shift_in_matrix = { xw / ww, yw / ww };
    const float lens_x = sqrtf(ww / (xx - xw * shift_in_matrix.x));
    const float lens_y = sqrtf(ww / (yy - yw * shift_in_matrix.y));

    // Only change it if it belongs to one of the main cameras.
    for (const Lens& lens : known_lenses)
    {
        if (!(lens.x > 0) || !nearly_equal(lens_x, lens.x) || !nearly_equal(lens_y, lens.y)) continue;
        const float shift_x = 2 * jitter.x / render_size.width - shift_in_matrix.x;
        const float shift_y = -2 * jitter.y / render_size.height - shift_in_matrix.y;
        for (int row = 0; row < 4; ++row)
        {
            matrix[row][0] += shift_x * matrix[row][3];
            matrix[row][1] += shift_y * matrix[row][3];
        }
        ++fur_cameras_shifted;
        return;
    }
}

// The game smooths its shadows by mixing in the shadows of the last frame. It doesn't know
// about our shift, and the smoothing switches itself on and off at strong contrasts, which
// flickers at low resolutions. DLSS smooths much better, so tell the game to use only the
// new frame.
static void switch_off_shadow_smoothing(Register* registers)
{
    const float* size = registers[5];           // width, height, 1/width, 1/height
    float& share_of_new_frame = registers[6][1];

    const bool is_our_size = nearly_equal(size[0], (float)render_size.width) && nearly_equal(size[1], (float)render_size.height) &&
                             nearly_equal(size[2], 1.0f / render_size.width) && nearly_equal(size[3], 1.0f / render_size.height);
    if (is_our_size && share_of_new_frame > 0 && share_of_new_frame <= 1) share_of_new_frame = 1;
}

// Things close to the camera get blurred. The game makes the blur stronger at low resolutions
// and weaker at high ones, so every DLSS quality would look different. This gives all of them
// the blur of 1080p.
//
// The game sends three numbers for it: the width of the blur in parts of the picture (x and y)
// and in pixels (z). The last one also decides how much of the blur gets mixed into the sharp
// picture. Returns false if these are not the numbers of the blur.
static bool correct_near_blur(float* blur)
{
    // The blur works at half the resolution. The numbers belong together, that's how to
    // recognise them.
    const float width = render_size.width / 2.0f, height = render_size.height / 2.0f;
    if (!(blur[2] > 0) || !nearly_equal(blur[0] * width, blur[2]) || !nearly_equal(blur[1] * height, blur[2])) return false;

    // The game divides z by the height of the picture. x and y are divided by it once more, to
    // get from pixels to parts of the picture.
    const float correction = render_size.height / 1080.0f;
    blur[0] *= correction * correction;
    blur[1] *= correction * correction;
    blur[2] *= correction;
    return true;
}

// The last step puts the picture together. It needs the numbers of the blur as well.
static void correct_last_step(Register* registers)
{
    if (!correct_near_blur(registers[1])) return;

    // The game also adds film grain here. DLSS enlarges the picture afterwards, and the grain
    // with it. Make it weaker by the same amount, or it would stand out.
    float& film_grain = registers[19][1];
    film_grain *= (float)render_size.height / output_size.height;
}

// The game's smaller buffers are recognised by their size. It rounds sizes up to 64 bytes
// in some places, so there are two sizes for each.
static bool is_shadow_smoothing_buffer(UINT size) { return size == 112 || size == 128; }
static bool is_near_blur_buffer(UINT size) { return size == 112 || size == 128; }
static bool is_last_step_buffer(UINT size) { return size == 352 || size == 384; }
static bool is_lighting_buffer(UINT size) { return size == 1648 || size == 1664; }
static bool is_fur_buffer(UINT size) { return size == 368; }

bool camera_wants_buffer(UINT size)
{
    return size == view_buffer::SIZE || size == 176 || size == 192 || is_lighting_buffer(size) ||
           is_shadow_smoothing_buffer(size) || is_near_blur_buffer(size) || is_last_step_buffer(size) || is_fur_buffer(size);
}

void camera_edit_buffer(float* numbers, UINT size)
{
    Register* registers = (Register*)numbers;

    if (size == view_buffer::SIZE) edit_view_buffer(registers);
    else if (is_shadow_smoothing_buffer(size) || is_near_blur_buffer(size))  // both have the same size
    {
        switch_off_shadow_smoothing(registers);
        correct_near_blur(registers[2]);
    }
    else if (is_last_step_buffer(size)) correct_last_step(registers);
    else if (is_fur_buffer(size)) shift_fur_camera(registers);
    else if (is_lighting_buffer(size)) shift_inverse_matrix(registers + 2);
    else if (size == 176) shift_inverse_matrix(registers);      // used to rebuild positions from depth
    else if (size == 192)                                       // the same, or the ambient light; both have this size
    {
        shift_inverse_matrix(registers);
        shift_inverse_matrix(registers + 3);
    }
}
