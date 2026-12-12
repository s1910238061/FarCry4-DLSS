#include "screenshots.h"
#include "log.h"
#include "scene_finder.h"
#include "settings.h"
#include "speed_test.h"
#include "upscaler.h"

#include <wincodec.h>
#include <stdio.h>
#include <string.h>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

static const struct { Mode mode; int quality; const char* name; } STEPS[] = {
    { Mode::Off, 0, nullptr },  // the name depends on what is chosen in the game
    { Mode::DLAA, 0, "DLAA" },
    { Mode::DLSS, 0, "DLSS Quality" },
};
static const int STEP_COUNT = 3;
static const int NOT_RUNNING = -1;

static const double SETTLING_MS = 2000;  // these techniques need many frames until the picture is complete
static const double MESSAGE_MS = 4000;

static int step = NOT_RUNNING;
static double step_began_at;
static Mode mode_before;
static int quality_before;

static std::string message;
static double message_until = 0;
static std::atomic<bool> writing_failed = false;


// ---- Writing the file ----

// A copy of the picture in normal memory. Every pixel has four bytes: blue, green, red, unused.
struct Picture
{
    UINT width = 0;
    UINT height = 0;
    std::vector<BYTE> pixels;
};

static bool is_red_first(DXGI_FORMAT format)
{
    return format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
}

static bool is_blue_first(DXGI_FORMAT format)
{
    return format == DXGI_FORMAT_B8G8R8A8_UNORM || format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

// The picture is in the memory of the graphics card, which we can't read directly. So it is
// copied to a "staging" texture first.
static bool read_picture(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context, Picture& picture)
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Texture2D> shown, copy;
    context->GetDevice(&device);
    if (FAILED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&shown)))) return false;

    D3D11_TEXTURE2D_DESC info;
    shown->GetDesc(&info);
    if (info.SampleDesc.Count != 1 || !(is_red_first(info.Format) || is_blue_first(info.Format))) return false;

    const bool swap_red_and_blue = is_red_first(info.Format);
    info.Usage = D3D11_USAGE_STAGING;
    info.BindFlags = 0;
    info.MiscFlags = 0;
    info.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&info, nullptr, &copy))) return false;
    context->CopyResource(copy.Get(), shown.Get());

    D3D11_MAPPED_SUBRESOURCE memory;
    if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &memory))) return false;
    picture.width = info.Width;
    picture.height = info.Height;
    picture.pixels.resize((size_t)info.Width * info.Height * 4);
    for (UINT y = 0; y < info.Height; ++y)
    {
        BYTE* row = &picture.pixels[(size_t)y * info.Width * 4];
        memcpy(row, (const BYTE*)memory.pData + (size_t)y * memory.RowPitch, (size_t)info.Width * 4);
        if (!swap_red_and_blue) continue;
        for (UINT x = 0; x < info.Width; ++x) std::swap(row[x * 4], row[x * 4 + 2]);
    }
    context->Unmap(copy.Get(), 0);
    return true;
}

// Windows can write PNG files by itself. That part of Windows is called WIC.
static bool write_png(Picture& picture, const std::wstring& path)
{
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICStream> file;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> image;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;

    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
           SUCCEEDED(factory->CreateBitmapFromMemory(picture.width, picture.height, GUID_WICPixelFormat32bppBGR, picture.width * 4,
                                                     (UINT)picture.pixels.size(), picture.pixels.data(), &bitmap)) &&
           SUCCEEDED(factory->CreateStream(&file)) &&
           SUCCEEDED(file->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
           SUCCEEDED(encoder->Initialize(file.Get(), WICBitmapEncoderNoCache)) &&
           SUCCEEDED(encoder->CreateNewFrame(&image, nullptr)) &&
           SUCCEEDED(image->Initialize(nullptr)) &&
           SUCCEEDED(image->SetSize(picture.width, picture.height)) &&
           SUCCEEDED(image->SetPixelFormat(&format)) &&
           SUCCEEDED(image->WriteSource(bitmap.Get(), nullptr)) &&
           SUCCEEDED(image->Commit()) &&
           SUCCEEDED(encoder->Commit());
}

static std::wstring to_wide_text(const std::string& text)
{
    std::wstring wide(MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, nullptr, 0), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, &wide[0], (int)wide.size());
    wide.pop_back();  // the zero at the end
    return wide;
}

// Runs on a thread of its own, because packing a PNG file takes longer than a frame.
static void write_in_background(Picture picture, std::string path)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool written = write_png(picture, to_wide_text(path));
    if (SUCCEEDED(com)) CoUninitialize();

    if (!written) writing_failed = true;
    log_line("screenshot %s: %s", written ? "saved" : "could not be saved", path.c_str());
}


// ---- The steps ----

static void show_message(const std::string& text)
{
    message = text;
    message_until = time_in_ms() + MESSAGE_MS;
}

const char* screenshots_message()
{
    if (writing_failed.exchange(false)) show_message("The screenshot could not be saved. Is the game's folder write-protected?");
    if (!screenshots_are_running() && time_in_ms() > message_until) return nullptr;
    return message.c_str();
}

bool screenshots_are_running() { return step != NOT_RUNNING; }

static void use_step(int number)
{
    step = number;
    step_began_at = time_in_ms();
    settings.quality = STEPS[number].quality;
    choose_mode(STEPS[number].mode);
}

void screenshots_start()
{
    if (screenshots_are_running() || speed_test_is_running()) return;
    mode_before = settings.mode;
    quality_before = settings.quality;
    use_step(0);
    message = "Taking screenshots. Please stand still.";
}

static void finish(const std::string& result)
{
    step = NOT_RUNNING;
    settings.quality = quality_before;
    choose_mode(mode_before);
    show_message(result);
}

static bool save_screenshot(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context, const std::string& name)
{
    Picture picture;
    if (!read_picture(swap_chain, context, picture)) return false;

    const std::string folder = std::string(settings_folder()) + "screenshots";
    CreateDirectoryA(folder.c_str(), nullptr);
    std::thread(write_in_background, std::move(picture), folder + "\\" + name + ".png").detach();
    return true;
}

// The player switched to another mode while the pictures were being taken. Keep that choice.
static void cancel()
{
    step = NOT_RUNNING;
    show_message("Screenshots cancelled, because the mode was changed.");
}

void screenshots_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context)
{
    if (!screenshots_are_running()) return;
    if (settings.mode != STEPS[step].mode || settings.quality != STEPS[step].quality) { cancel(); return; }
    if (time_in_ms() - step_began_at < SETTLING_MS) return;

    static std::string result;  // what the player is told at the end
    const std::string game_anti_aliasing = scene_finder_game_anti_aliasing();
    const std::string name = STEPS[step].name ? STEPS[step].name : game_anti_aliasing;
    if (step == 0) result.clear();

    // Without this check, a picture without DLAA could end up in the file "DLAA.png".
    const bool can_be_taken = STEPS[step].mode == Mode::Off || upscaler_status() == UpscalerStatus::Running;
    const bool taken = can_be_taken && save_screenshot(swap_chain, context, name);
    if (!result.empty()) result += "\n";
    result += taken ? "Saved " + name + ".png" : !can_be_taken ? "No picture of " + name + ", because it is not running" : "Could not read the picture of " + name;

    // DLAA and DLSS replace the game's own anti-aliasing, so once is enough for them.
    const bool is_last = step + 1 == STEP_COUNT || (step == 0 && game_anti_aliasing != "No AA");
    if (is_last) finish(result);
    else use_step(step + 1);
}
