// Shows the game's finished frames with DirectX 12 instead of DirectX 11.
//
// The game keeps drawing with DirectX 11. Only the last step, bringing the finished picture
// to the screen, is taken over, because NVIDIA's frame generation needs DirectX 12 for it.
#pragma once
#include "common.h"

typedef HRESULT (STDMETHODCALLTYPE* PresentFunction)(IDXGISwapChain*, UINT sync_interval, UINT flags);

// Shows the picture that the game wants to show. Returns false if the caller must show it
// itself in the normal way. original_present: the real function of DirectX.
bool dx12_present(IDXGISwapChain* game_swap_chain, ID3D11DeviceContext* context, UINT sync_interval,
                  PresentFunction original_present, HRESULT& result);

// True if Streamline is showing one of our pictures, and not the game.
bool dx12_is_own_swap_chain(IDXGISwapChain* swap_chain);

// True for the game's swap chain, if its pictures are shown with DirectX 12 right now.
bool dx12_shows_pictures_of(IDXGISwapChain* swap_chain);

// The game's window, or null until a few frames have been shown this way.
HWND dx12_window();
