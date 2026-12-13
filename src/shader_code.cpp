#include "shader_code.h"
#include "log.h"
#include "shader_checksum.h"

#include <string.h>

Numbers shader_read(const void* code, SIZE_T size)
{
    if (!code || size < 32 || size % 4 != 0 || memcmp(code, "DXBC", 4) != 0) return Numbers();
    return Numbers((const UINT32*)code, (const UINT32*)code + size / 4);
}

size_t shader_find_part(const Numbers& shader, const char* name)
{
    const UINT32 count = shader[7];
    for (UINT32 i = 0; i < count && 8 + i < shader.size(); ++i)
    {
        const size_t start = shader[8 + i] / 4;
        if (start + 2 <= shader.size() && memcmp(&shader[start], name, 4) == 0 && start + 2 + shader[start + 1] / 4 <= shader.size()) return start;
    }
    return 0;
}

size_t shader_find_code(const Numbers& shader)
{
    const size_t code = shader_find_part(shader, "SHDR");
    return code ? code : shader_find_part(shader, "SHEX");
}

size_t shader_code_end(const Numbers& shader, size_t code) { return code + 2 + shader[code + 1] / 4; }

size_t shader_instruction_length(const Numbers& shader, size_t at, size_t end)
{
    const size_t length = kind_of(shader[at]) == CUSTOM_DATA && at + 1 < end ? shader[at + 1] : (shader[at] >> 24) & 0x7f;
    return at + length <= end ? length : 0;
}

void shader_finish(Numbers& shader, size_t code, UINT32 added_numbers)
{
    const UINT32 added_bytes = added_numbers * 4;
    const UINT32 code_start = (UINT32)code * 4;
    for (UINT32 i = 0; i < shader[7]; ++i)
        if (shader[8 + i] > code_start) shader[8 + i] += added_bytes;  // parts behind the code moved
    shader[code + 1] += added_bytes;     // size of the part, in bytes
    shader[code + 3] += added_numbers;   // length of the program, in numbers
    shader[6] = (UINT32)shader.size() * 4;
    shader_update_checksum(shader.data());
}

bool shader_hook_creation(int position_in_table, void* our_function, void** original_function)
{
    static ComPtr<ID3D11Device>& device = *new ComPtr<ID3D11Device>;  // never deleted, see common.h
    if (!device)
    {
        const HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr);
        if (FAILED(result)) { log_line("could not correct the game's shaders: %08lx", result); return false; }
    }
    void** table = *(void***)device.Get();
    replace_pointer(&table[position_in_table], our_function, original_function);
    return true;
}
