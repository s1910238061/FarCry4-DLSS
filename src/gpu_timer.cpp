#include "gpu_timer.h"

void GpuTimer::switch_on(bool on)
{
    enabled = on;
    if (!on) average = 0;
}

void GpuTimer::read_answer(ID3D11DeviceContext* context, Question& question)
{
    question.asked = false;

    const UINT DONT_WAIT = D3D11_ASYNC_GETDATA_DONOTFLUSH;
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock;
    UINT64 begin, end;
    if (context->GetData(question.clock_speed.Get(), &clock, sizeof clock, DONT_WAIT) != S_OK) return;
    if (context->GetData(question.begin.Get(), &begin, sizeof begin, DONT_WAIT) != S_OK) return;
    if (context->GetData(question.end.Get(), &end, sizeof end, DONT_WAIT) != S_OK) return;
    if (clock.Disjoint) return;  // the card changed its clock speed in between

    const float ms = (float)((end - begin) * 1000.0 / clock.Frequency);
    average = average > 0 ? average * 0.95f + ms * 0.05f : ms;  // smoothed, so that it can be read
}

void GpuTimer::start(ID3D11DeviceContext* context)
{
    Question& question = questions[current];
    if (question.asked) read_answer(context, question);
    if (!enabled) return;

    if (!question.clock_speed)
    {
        ComPtr<ID3D11Device> device;
        context->GetDevice(&device);
        const D3D11_QUERY_DESC clock_speed = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
        const D3D11_QUERY_DESC timestamp = { D3D11_QUERY_TIMESTAMP, 0 };
        device->CreateQuery(&clock_speed, &question.clock_speed);
        device->CreateQuery(&timestamp, &question.begin);
        device->CreateQuery(&timestamp, &question.end);
    }
    if (!question.clock_speed || !question.begin || !question.end) return;

    context->Begin(question.clock_speed.Get());
    context->End(question.begin.Get());
    question.asked = true;
}

void GpuTimer::stop(ID3D11DeviceContext* context)
{
    Question& question = questions[current];
    if (question.asked)
    {
        context->End(question.end.Get());
        context->End(question.clock_speed.Get());
    }
    current = (current + 1) % QUESTIONS;
}
