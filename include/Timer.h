#pragma once

#include <atomic>
#include <functional>

#include "Timestamp.h"
#include "noncopyable.h"

class Timer : noncopyable
{
public:
    using TimerCallback = std::function<void()>;

    Timer(
        const TimerCallback &callback,
        Timestamp when,
        double interval);

    void run() const { callback_(); }

    Timestamp expiration() const { return expiration_; }
    bool repeat() const { return repeat_; }
    int64_t sequence() const { return sequence_; }

    void restart(Timestamp now);

private:
    const TimerCallback callback_;//回调函数
    Timestamp expiration_;        //到期绝对时间
    const double interval_;        //重复间隔
    const bool repeat_;             //重复次数
    const int64_t sequence_;        //全局自增序号

    static std::atomic<int64_t> numCreated_;
};
