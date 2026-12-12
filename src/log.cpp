#include "log.h"

#include <windows.h>
#include <share.h>
#include <stdarg.h>
#include <stdio.h>
#include <mutex>
#include <string>

static FILE* log_file;
static char log_path[MAX_PATH + 16];
static std::mutex& one_at_a_time = *new std::mutex;  // several threads write messages

// Ubisoft Connect makes the game start itself a second time. The second copy would normally
// inherit all open files of the first one, also this one, and then it could not open the file
// itself. The "N" below prevents that. For a moment both copies run, and until the file is free,
// messages wait here.
static std::string& waiting_messages = *new std::string;
static const size_t MOST_WAITING = 100000;  // characters

static void try_to_open()
{
    if (log_file || !log_path[0]) return;
    log_file = _fsopen(log_path, "wN", _SH_DENYWR);  // N: see above. Others may read the file while the game runs
    if (!log_file) return;
    fputs(waiting_messages.c_str(), log_file);
    waiting_messages.clear();
}

void log_open(const char* mod_folder)
{
    std::lock_guard<std::mutex> lock(one_at_a_time);
    sprintf_s(log_path, "%sdlaa.log", mod_folder);
    try_to_open();
}

void log_line(const char* format, ...)
{
    char text[2048];
    va_list values;
    va_start(values, format);
    _vsnprintf_s(text, _TRUNCATE, format, values);
    va_end(values);

    std::lock_guard<std::mutex> lock(one_at_a_time);
    try_to_open();
    if (log_file)
    {
        fprintf(log_file, "%s\n", text);
        fflush(log_file);  // so that the last lines are there even if the game crashes
    }
    else if (waiting_messages.size() < MOST_WAITING) waiting_messages += std::string(text) + "\n";
}
