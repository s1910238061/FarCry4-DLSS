// Redirects a function that a DLL has imported from another DLL.
//
// Every program file contains a table with the addresses of the functions it uses from
// other files. If we change an address in that table, the program calls us instead.
#pragma once
#include <windows.h>

// Makes "module" call "replacement" instead of the imported function "function_name".
// Returns how many entries were changed (0 = the module does not import it).
//
// A few programs import functions by number instead of by name. To find those as well, pass
// the function's real address in "original".
int redirect_import(HMODULE module, const char* function_name, void* replacement, void* original = nullptr);
