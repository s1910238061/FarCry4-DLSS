// Measures how many pictures reach the screen and how even they are. Nothing here is
// estimated: every picture is counted at the moment it is handed over, generated ones too.
#pragma once
#include "common.h"

#include <atomic>

// Remembers the moments of the last pictures.
class Timeline
{
public:
    static const int CAPACITY = 1024;

    void add_now();
    int count() const { return added; }
    double interval(int steps_back) const;  // in ms; 0 = between the last two
    double time_of(int steps_back) const;

private:
    double times[CAPACITY] = {};
    std::atomic<int> added{ 0 };
};

struct Statistics
{
    double fps = 0;
    double average_ms = 0;
    double spread_ms = 0;   // how far a typical interval is away from the average ("standard deviation")
    double slowest_ms = 0;
};
Statistics calculate_statistics(const Timeline& timeline, double seconds);

extern Timeline real_frames;        // finished by the game
extern Timeline shown_pictures;     // handed over to the screen, generated ones included
extern Timeline monitor_refreshes;  // only while watched, see below

void statistics_count_real_frame();
void statistics_count_shown_picture();

// With frame generation the graphics card holds the pictures back until it is their turn.
// So the moment they are handed over says little about what you see. The monitor does: with
// a variable refresh rate (G-Sync, FreeSync) it refreshes once for every picture.
void statistics_watch_monitor(bool on);

// How busy each core of the processor was since the last call, from 0 to 1.
const int MOST_CORES = 64;
int measure_cores(float (&usage)[MOST_CORES]);  // returns the number of cores
