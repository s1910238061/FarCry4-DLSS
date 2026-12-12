#include "import_hook.h"
#include "common.h"

#include <string.h>

int redirect_import(HMODULE module, const char* function_name, void* replacement, void* original)
{
    BYTE* base = (BYTE*)module;
    auto* headers = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& directory = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.Size) return 0;

    int changed = 0;
    auto* imported_dll = (IMAGE_IMPORT_DESCRIPTOR*)(base + directory.VirtualAddress);
    for (; imported_dll->Name; ++imported_dll)
    {
        if (!imported_dll->OriginalFirstThunk) continue;

        // Two lists side by side: the names of the functions and their addresses.
        auto* name = (IMAGE_THUNK_DATA*)(base + imported_dll->OriginalFirstThunk);
        auto* address = (IMAGE_THUNK_DATA*)(base + imported_dll->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++address)
        {
            bool is_wanted = original && (void*)address->u1.Function == original;
            const bool has_name = !IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal);
            if (has_name)
            {
                auto* import = (IMAGE_IMPORT_BY_NAME*)(base + name->u1.AddressOfData);
                is_wanted |= strcmp(import->Name, function_name) == 0;
            }
            if (is_wanted && replace_pointer((void**)&address->u1.Function, replacement)) ++changed;
        }
    }
    return changed;
}
