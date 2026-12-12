// Writes messages to dlaa.log, next to the game. Players can attach it to a bug report.
#pragma once

void log_open(const char* mod_folder);

// Works like printf and adds the line break itself.
void log_line(const char* format, ...);
