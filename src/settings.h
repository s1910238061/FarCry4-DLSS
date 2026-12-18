// The player's settings. They are stored in dlaa.ini, next to the game.
#pragma once

enum class Mode
{
    Off = 0,   // the game's own anti-aliasing
    DLAA = 1,  // full resolution, best picture
    DLSS = 2,  // lower resolution, enlarged by NVIDIA's AI; faster
};

struct Settings
{
    Mode mode = Mode::Off;
    Mode last_active_mode = Mode::DLAA;  // what the compare key switches back on
    int quality = 0;                     // DLSS: 0 = Quality, 1 = Balanced, 2 = Performance, 3 = Ultra Performance
    int sharpness = 5;                   // 0 to 10
    int model = 11;                      // which of NVIDIA's AI models: 1 = A, 2 = B, ... 11 = K, 12 = L, 13 = M
    int frame_limit = 0;                 // frames per second, 0 = no limit
    int generated_frames = 0;            // per real frame: 0 = off, 1 = "2x", 2 = "3x"
    bool show_overlay = false;
    bool developer_keys = false;

    // These are not in the menu. They can only be changed in dlaa.ini.
    int menu_key = 0;
    int compare_key = 0;
    bool sharper_textures = true;        // see texture_detail.h
    bool reflex_limits_frames = false;   // let NVIDIA Reflex do the frame limit during frame generation
    bool log_streamline = false;         // write everything that NVIDIA's Streamline reports to the log
};

extern Settings settings;

void settings_load(const char* mod_folder);
const char* settings_folder();  // the folder of the mod, with a "\" at the end

int settings_read(const char* name, int value_if_missing);
void settings_save(const char* name, int value);

const char* key_name(int key);  // for example "Insert"


// Protects players from a game that crashes at every start.
//
// The last choice in the menu is remembered. If starting DLSS crashed the game, it would
// crash again at every launch. So a note is written to dlaa.ini before something risky
// starts, and removed after 300 good frames. If the note is still there at the next
// launch, the game must have crashed, and the risky part stays off.
class CrashGuard
{
public:
    explicit CrashGuard(const char* note) : note(note) {}

    bool crashed_last_time();  // also removes the note
    void begin();
    void count_good_frame();
    void end();

private:
    const char* note;
    bool running = false;
    int good_frames = 0;
};
