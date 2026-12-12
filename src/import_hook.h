// Redirects a function that a DLL uses from another DLL, so that the DLL calls us instead.
#pragma once
#include <windows.h>

// Every program file contains a table with the addresses of the functions it uses from
// other files. This changes an address in that table. Returns how many entries were changed
// (0 = the module does not import a function with this name).
int redirect_import(HMODULE module, const char* function_name, void* replacement);
