#include "log.h"

#include <windows.h>
#include <share.h>
#include <stdarg.h>
#include <stdio.h>

static FILE* log_file;

void log_open(const char* mod_folder)
{
    char path[MAX_PATH + 16];
    sprintf_s(path, "%sdlaa.log", mod_folder);
    log_file = _fsopen(path, "w", _SH_DENYWR);  // others may read it while the game runs
}

void log_line(const char* format, ...)
{
    if (!log_file) return;

    va_list values;
    va_start(values, format);
    vfprintf(log_file, format, values);
    va_end(values);

    fputc('\n', log_file);
    fflush(log_file);  // so that the last lines are there even if the game crashes
}
