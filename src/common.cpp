#include "common.h"

double time_in_ms()
{
    static const double ticks_per_ms = []
    {
        LARGE_INTEGER ticks_per_second;
        QueryPerformanceFrequency(&ticks_per_second);
        return ticks_per_second.QuadPart / 1000.0;
    }();

    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);
    return ticks.QuadPart / ticks_per_ms;
}

bool game_is_in_front()
{
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    return owner == GetCurrentProcessId();
}

bool replace_pointer(void** location, void* replacement, void** original)
{
    DWORD old_protection;
    if (!VirtualProtect(location, sizeof(void*), PAGE_READWRITE, &old_protection)) return false;

    if (original) *original = *location;
    InterlockedExchangePointer(location, replacement);

    VirtualProtect(location, sizeof(void*), old_protection, &old_protection);
    return true;
}

ComPtr<ID3D11Texture2D> texture_behind(ID3D11View* view, D3D11_TEXTURE2D_DESC& description)
{
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    description = {};

    if (view) view->GetResource(&resource);
    if (resource) resource.As(&texture);
    if (texture) texture->GetDesc(&description);
    return texture;
}
