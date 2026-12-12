// Measures how long the graphics card works on something.
#pragma once
#include "common.h"

class GpuTimer
{
public:
    void switch_on(bool on);              // measuring costs a little, so only do it when someone looks
    void start(ID3D11DeviceContext* context);
    void stop(ID3D11DeviceContext* context);
    float milliseconds() const { return average; }  // 0 = not known yet
    void reset() { average = 0; }

private:
    // The graphics card is always a few frames behind. Instead of waiting for an answer we
    // ask six questions in turn and pick up each answer when its turn comes again.
    static const int QUESTIONS = 6;
    struct Question
    {
        ComPtr<ID3D11Query> clock_speed, begin, end;
        bool asked = false;
    };
    Question questions[QUESTIONS];
    int current = 0;
    bool enabled = false;
    float average = 0;

    void read_answer(ID3D11DeviceContext* context, Question& question);
};
