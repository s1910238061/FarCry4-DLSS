// The checks. Each one returns true if everything is as it should be, and prints what it found.
#pragma once

bool log_contains(const char* text);  // has the mod written this into dlaa.log?

bool check_picture(double still_limit, double moving_limit);  // the limits are the largest allowed errors
bool check_state();     // does the mod put DirectX back the way it was?
bool check_numbers();   // does the mod change the game's numbers correctly?
bool check_textures(double expected_size);  // are textures as sharp as at full resolution?
bool check_pace();      // does the frame limit of 60 give even frames?
bool check_pace_dx12();  // the same, shown through DirectX 12
bool check_fullscreen();  // does the window fill the screen if the game wants fullscreen with DirectX 12?
bool check_swap_chains();  // does the mod only touch the game's swap chain? Steam's overlay needs that
bool check_menu();      // saves a picture of the menu to look at
