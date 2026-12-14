// Helps to change the game's compiled shaders while the game creates them.
//
// A compiled shader consists of numbers with 32 bits. We read and write them directly,
// because the game comes without the source code of its shaders. Microsoft describes the
// format in the file "d3d11TokenizedProgramFormat.hpp" of the Windows SDK.
#pragma once
#include "common.h"

#include <vector>

typedef std::vector<UINT32> Numbers;

// The instructions that matter to us
enum
{
    ADD = 0,
    DP2 = 15,
    MAD = 50,
    CUSTOM_DATA = 53,
    MOV = 54,
    MUL = 56,
    DECLARE_CONSTANT_BUFFER = 89,
    DECLARE_TEMPORARIES = 104,
    DERIV_RTX_COARSE = 122,
    DERIV_RTY_COARSE = 124,
};

inline UINT32 instruction(UINT32 kind, UINT32 length) { return kind | length << 24; }
inline UINT32 kind_of(UINT32 instruction) { return instruction & 0x7ff; }

// Makes a copy of a shader. The copy is empty if this is no shader.
Numbers shader_read(const void* code, SIZE_T size);

// Returns where a part of the shader begins, or 0. Every part has a name of four letters,
// then its size, then its content.
size_t shader_find_part(const Numbers& shader, const char* name);

// The instructions are one of the parts. The first one comes four numbers after its start.
size_t shader_find_code(const Numbers& shader);
size_t shader_code_end(const Numbers& shader, size_t code);
size_t shader_instruction_length(const Numbers& shader, size_t at, size_t end);  // 0 = the shader is broken

// Call this after inserting instructions. It corrects all sizes, and the checksum.
void shader_finish(Numbers& shader, size_t code, UINT32 added_numbers);

// Catches one of the functions of a DirectX device, such as the ones that create shaders. All devices of a program share
// one function table, so a device of our own is enough to reach the one the game will use.
bool device_hook_creation(int position_in_table, void* our_function, void** original_function);
