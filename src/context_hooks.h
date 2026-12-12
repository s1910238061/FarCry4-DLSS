// Listens to what the game tells DirectX 11, and changes a little of it.
#pragma once
#include "common.h"

// Puts our functions in front of five functions of this context. Can be called every frame;
// it only does something if a hook is missing.
void context_hooks_install(ID3D11DeviceContext* context);
