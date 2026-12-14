// Other programs, like Steam's overlay, look at every new swap chain. If they find a function of
// the mod in it, they hook it, and then both call each other until the game crashes.
#include "checks.h"
#include "game.h"

#include <stdio.h>

static ComPtr<IDXGISwapChain> create_swap_chain()
{
    ComPtr<IDXGIFactory> factory;
    game_swap_chain()->GetParent(IID_PPV_ARGS(&factory));

    DXGI_SWAP_CHAIN_DESC description = {};
    game_swap_chain()->GetDesc(&description);
    description.OutputWindow = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "STATIC", "second window", WS_POPUP | WS_VISIBLE, -9000, 0,
                                               1280, 720, nullptr, nullptr, nullptr, nullptr);
    ComPtr<IDXGISwapChain> swap_chain;
    factory->CreateSwapChain(game_device(), &description, &swap_chain);
    return swap_chain;
}

static bool belongs_to_mod(IDXGISwapChain* swap_chain)
{
    const int PRESENT = 8;
    const void* function = (*(void***)swap_chain)[PRESENT];
    HMODULE owner = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (const char*)function, &owner);
    return owner == GetModuleHandleA("dinput8.dll");
}

static bool expect(bool is_right, const char* what)
{
    printf("   %s: %s\n", what, is_right ? "yes" : "NO");
    return is_right;
}

bool check_swap_chains()
{
    game_run_frames(60);
    ComPtr<IDXGISwapChain> other = create_swap_chain();
    if (!expect(other != nullptr, "a second swap chain was created")) return false;
    bool passed = expect(!belongs_to_mod(other.Get()), "it is left alone");
    passed &= expect(belongs_to_mod(game_swap_chain()), "the mod has the one of the game");

    // A long pause, like when the game is loading.
    Sleep(4000);
    ComPtr<IDXGISwapChain> after_pause = create_swap_chain();
    passed &= expect(after_pause && !belongs_to_mod(after_pause.Get()), "another one after a pause is left alone");

    passed &= expect(game_mod_still_works(), "the mod works");
    passed &= expect(game_low_resolution_stops(), "the low resolution stops while the game changes its own");

    // Overlays can hold on to the old one for a while.
    ComPtr<IDXGISwapChain> old_one = game_swap_chain();
    game_replace_swap_chain();
    for (int i = 0; i < 200 && !belongs_to_mod(game_swap_chain()); ++i)
    {
        game_show();
        Sleep(10);
    }
    passed &= expect(belongs_to_mod(game_swap_chain()), "the mod finds a new one of the game");
    passed &= expect(game_mod_still_works(), "the mod still works with the new one");

    ComPtr<IDXGISwapChain> last = create_swap_chain();
    passed &= expect(last && !belongs_to_mod(last.Get()), "and leaves others alone again");
    passed &= expect(!game_shared_table_was_changed(), "the shared table never changed, not even for a moment");
    return passed;
}
