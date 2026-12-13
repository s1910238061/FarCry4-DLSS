// Compiled shaders contain a checksum. DirectX refuses a shader whose checksum is wrong, so
// it has to be calculated again after a change.
#pragma once
#include <windows.h>

// "shader" is the whole shader. Its size is read from the shader itself.
void shader_update_checksum(UINT32* shader);
