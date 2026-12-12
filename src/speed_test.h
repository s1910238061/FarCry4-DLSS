// Measures the frame rate and writes it to the log.
#pragma once

// Called once per frame. present_ms: how long showing the last frame took.
void speed_test_frame(double present_ms);

// F7 (a developer key) compares all modes: four seconds each, two rounds.
void speed_test_start();
bool speed_test_is_running();
const char* speed_test_current_mode();  // null if it is not running
