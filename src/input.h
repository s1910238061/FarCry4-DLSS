// Keyboard and mouse for the mod's menu. While the menu is open, the game doesn't get the
// mouse and the keys that the menu uses. Otherwise you would look around and shoot while
// changing settings.
#pragma once
#include <windows.h>

// Call it when the menu opens or closes. The game's input is only touched once it opens.
void input_set_menu_open(bool open, HWND game_window);
bool input_menu_is_open();

// Was the key pressed just now? repeat: also true again and again while it is held down.
bool input_key_pressed(int key, bool repeat = false);

// How far the mouse has moved since the last call.
struct MouseMotion
{
    int x = 0;
    int y = 0;
    int wheel = 0;
};
MouseMotion input_take_mouse_motion();

// For automated tests: the next question for this key is answered with "pressed".
void input_simulate_key(int key);
