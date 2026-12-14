// The game sends its camera in several buffers. If the mod shifts one of them and not the
// others, shadows or fur shake. This check fills such buffers and looks at what arrives on the
// graphics card. The blur near the camera is checked as well.
#include "checks.h"
#include "game.h"
#include "../src/matrix.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

const int MOST_REGISTERS = 416;  // of the largest buffer
struct Numbers
{
    float at[MOST_REGISTERS / 4][4];
};

static Numbers read_buffer(ID3D11Buffer* buffer, UINT size)
{
    const CD3D11_BUFFER_DESC description(size, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
    ComPtr<ID3D11Buffer> readable;
    game_device()->CreateBuffer(&description, nullptr, &readable);
    game_context()->CopyResource(readable.Get(), buffer);

    Numbers numbers = {};
    D3D11_MAPPED_SUBRESOURCE memory;
    game_context()->Map(readable.Get(), 0, D3D11_MAP_READ, 0, &memory);
    memcpy(&numbers, memory.pData, size);
    game_context()->Unmap(readable.Get(), 0);
    return numbers;
}

// Sends the numbers like the game does and returns what the mod made of them.
static Numbers send_and_read(const void* numbers, UINT size)
{
    ComPtr<ID3D11Buffer> buffer = game_create_buffer(size);
    game_send_numbers(buffer.Get(), numbers, size);
    return read_buffer(buffer.Get(), size);
}

static Numbers some_numbers()
{
    Numbers numbers;
    for (int i = 0; i < MOST_REGISTERS; ++i) numbers.at[i / 4][i % 4] = i * 0.37f + 1;
    return numbers;
}

static Matrix camera_matrix(const float (*registers)[4])
{
    const int LOCAL_VIEW_PROJECTION = 44;
    Matrix matrix;
    for (int i = 0; i < 16; ++i) matrix.at[i / 4][i % 4] = registers[LOCAL_VIEW_PROJECTION + i / 4][i % 4];
    return matrix;
}

static Matrix inverse_of(const Matrix& matrix)
{
    Matrix inverse;
    invert(matrix, inverse);
    return inverse;
}

static Matrix with_rows_as_columns(const Matrix& matrix)
{
    Matrix result;
    for (int i = 0; i < 16; ++i) result.at[i / 4][i % 4] = matrix.at[i % 4][i / 4];
    return result;
}

// Puts "matrix" into a buffer of this size and compares what arrives with "expected".
static bool check_matrix(const char* name, UINT size, int first_register, const Matrix& matrix, const Matrix& expected)
{
    Numbers sent = some_numbers();
    for (int i = 0; i < 16; ++i) sent.at[first_register + i / 4][i % 4] = (float)matrix.at[i / 4][i % 4];
    const Numbers arrived = send_and_read(&sent, size);

    double largest = 0, error = 0, needed_change = 0;
    for (int i = 0; i < 16; ++i)
    {
        const double number = arrived.at[first_register + i / 4][i % 4], want = expected.at[i / 4][i % 4];
        largest = fmax(largest, fabs(want));
        error = fmax(error, fabs(number - want));
        needed_change = fmax(needed_change, fabs(matrix.at[i / 4][i % 4] - want));
    }

    int other_changes = 0;
    for (int i = 0; i < (int)size / 4; ++i)
    {
        const bool is_matrix = i / 4 >= first_register && i / 4 < first_register + 4;
        if (!is_matrix && arrived.at[i / 4][i % 4] != sent.at[i / 4][i % 4]) ++other_changes;
    }

    const bool correct = error < needed_change / 50 && other_changes == 0;
    printf("   %-14s error %.1e, without the mod %.1e, other numbers changed: %d%s\n", name, error / largest, needed_change / largest,
           other_changes, correct ? "" : "  WRONG");
    return correct;
}

static bool check_near_blur()
{
    const Size size = game_render_size();
    const float radius = 4200.0f / size.height;  // how the game calculates it; 4200 differs from scene to scene
    Numbers sent = some_numbers();
    sent.at[2][0] = radius / (size.width / 2.0f);
    sent.at[2][1] = radius / (size.height / 2.0f);
    sent.at[2][2] = radius;
    const Numbers arrived = send_and_read(&sent, 128);

    // The same part of the picture as at 1080p.
    const float expected = 4200.0f / 1080;
    const bool correct = fabsf(arrived.at[2][2] - expected) < 0.01f && fabsf(arrived.at[2][1] - expected / 540) < 0.0001f;
    printf("   near blur      %.3f (want %.3f)%s\n", arrived.at[2][2], expected, correct ? "" : "  WRONG");
    return correct;
}

static bool check_shadow_smoothing()
{
    const Size size = game_render_size();
    Numbers sent = some_numbers();
    const float screen[4] = { (float)size.width, (float)size.height, 1.0f / size.width, 1.0f / size.height };
    memcpy(sent.at[5], screen, sizeof screen);
    sent.at[6][1] = 0.1f;
    const bool correct = send_and_read(&sent, 128).at[6][1] == 1;
    printf("   shadow smoothing %s\n", correct ? "is off" : "IS STILL ON");
    return correct;
}

bool check_numbers()
{
    game_run_frames(20);

    bool correct = true;
    for (int frame = 0; frame < 3; ++frame)
    {
        // The other buffers have to fit the shifted camera of the same frame.
        const ViewNumbers view = scene_camera(frame, game_render_size());
        game_draw_scene(view);
        const Numbers shifted_view = send_and_read(&view, sizeof view);
        const Matrix camera = camera_matrix(view.at), shifted = camera_matrix(shifted_view.at);
        const Matrix inverse = inverse_of(camera), shifted_inverse = inverse_of(shifted);

        correct &= check_matrix("depth", 176, 0, inverse, shifted_inverse);
        correct &= check_matrix("ambient light", 192, 3, inverse, shifted_inverse);
        correct &= check_matrix("lamps", 1664, 2, inverse, shifted_inverse);
        correct &= check_matrix("simulated fur", 368, 0, with_rows_as_columns(camera), with_rows_as_columns(shifted));
        correct &= check_near_blur();
        correct &= check_shadow_smoothing();

        game_scene_is_finished();
        game_finish_colors();
        game_enlarge();
        game_start_interface();
        game_draw_interface();
        game_show();
    }
    return correct;
}
