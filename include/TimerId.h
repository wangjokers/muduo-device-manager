#pragma once

#include <stdint.h>

class Timer;

class TimerId
{
public:
    TimerId()
        : timer_(nullptr)
        , sequence_(0)
    {
    }

private:
    friend class TimerQueue;

    TimerId(Timer *timer, int64_t sequence)
        : timer_(timer)
        , sequence_(sequence)
    {
    }

    Timer *timer_;
    int64_t sequence_;
};
