#pragma once

#include <set>
#include <vector>
#include <memory>

#include "Channel.h"
#include "Timer.h"
#include "TimerId.h"
#include "Timestamp.h"
#include "noncopyable.h"

class EventLoop;

class TimerQueue : noncopyable
{
public:
    using TimerCallback = Timer::TimerCallback;

    explicit TimerQueue(EventLoop *loop);
    ~TimerQueue();

    TimerId addTimer(
        const TimerCallback &callback,
        Timestamp when,
        double interval);
    void cancel(TimerId timerId);

private:
    using Entry = std::pair<Timestamp, Timer *>;
    using TimerList = std::set<Entry>;
    using ActiveTimer = std::pair<Timer *, int64_t>;
    using ActiveTimerSet = std::set<ActiveTimer>;

    void addTimerInLoop(Timer *timer);
    void cancelInLoop(TimerId timerId);
    void handleRead(Timestamp receiveTime);
    std::vector<Entry> getExpired(Timestamp now);
    void reset(const std::vector<Entry> &expired, Timestamp now);
    bool insert(Timer *timer);

    EventLoop *loop_;
    const int timerfd_;
    std::unique_ptr<Channel> timerfdChannel_;
    TimerList timers_;
    ActiveTimerSet activeTimers_;
    bool callingExpiredTimers_;
    ActiveTimerSet cancelingTimers_;
};
