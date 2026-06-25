#include "Timer.h"

std::atomic<int64_t> Timer::numCreated_(0);

Timer::Timer(
    const TimerCallback &callback,
    Timestamp when,
    double interval)
    : callback_(callback)
    , expiration_(when)
    , interval_(interval)
    , repeat_(interval > 0.0)
    , sequence_(++numCreated_)
{
}

void Timer::restart(Timestamp now)
{
    if (repeat_)
    {
        expiration_ = addTime(now, interval_);
    }
    else
    {
        expiration_ = Timestamp();
    }
}
