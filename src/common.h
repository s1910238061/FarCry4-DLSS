// Small helpers that almost every other file uses.
#pragma once

#define NOMINMAX
#include <windows.h>
#include <d3d11_1.h>
#include <wrl/client.h>

// DirectX objects count how many people use them. ComPtr does that counting for us:
// it gives its object back automatically when the variable disappears.
//
// Objects that live as long as the game are kept in structs created with "new" and never
// deleted. That is on purpose: when the game closes, DirectX may already be gone, and
// giving objects back at that point can crash.
using Microsoft::WRL::ComPtr;

struct Size
{
    UINT width = 0;
    UINT height = 0;

    bool operator==(const Size& other) const { return width == other.width && height == other.height; }
    bool operator!=(const Size& other) const { return !(*this == other); }
    bool is_empty() const { return width == 0 || height == 0; }
};

// A precise clock. Only the difference between two calls means anything.
double time_in_ms();

// Is the game the window the player is using right now?
bool game_is_in_front();

// Replaces a function pointer in memory that is normally read-only. This is how the mod
// "hooks" a function: the caller believes it calls the original, but reaches us first.
// The old pointer is stored in *original before the new one becomes active.
bool replace_pointer(void** location, void* replacement, void** original = nullptr);

// Returns the texture behind a view together with its description, or null.
ComPtr<ID3D11Texture2D> texture_behind(ID3D11View* view, D3D11_TEXTURE2D_DESC& description);
