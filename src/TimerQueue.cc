#include "TimerQueue.h"

#include <errno.h>
#include <string.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <algorithm>
#include <functional>

#include "EventLoop.h"
#include "Logger.h"

namespace
{

int createTimerfd()
{
    int timerfd = ::timerfd_create(
        CLOCK_MONOTONIC,
        TFD_NONBLOCK | TFD_CLOEXEC);
    if (timerfd < 0)
    {
        LOG_FATAL("timerfd_create error:%d\n", errno);
    }
    return timerfd;
}

void readTimerfd(int timerfd)
{
    uint64_t howmany = 0;
    const ssize_t n = ::read(timerfd, &howmany, sizeof(howmany));
    if (n != sizeof(howmany))
    {
        LOG_ERROR("TimerQueue::handleRead() reads %ld bytes instead of 8\n", n);
    }
}

struct timespec howMuchTimeFromNow(Timestamp when)
{
    int64_t microseconds =
        when.microSecondsSinceEpoch() -
        Timestamp::now().microSecondsSinceEpoch();
    if (microseconds < 100)
    {
        microseconds = 100;
    }

    struct timespec ts;
    ::memset(&ts, 0, sizeof(ts));
    ts.tv_sec =
        static_cast<time_t>(microseconds / Timestamp::kMicroSecondsPerSecond);
    ts.tv_nsec =
        static_cast<long>(
            (microseconds % Timestamp::kMicroSecondsPerSecond) * 1000);
    return ts;
}

void resetTimerfd(int timerfd, Timestamp expiration)
{
    struct itimerspec newValue;
    ::memset(&newValue, 0, sizeof(newValue));
    newValue.it_value = howMuchTimeFromNow(expiration);

    if (::timerfd_settime(timerfd, 0, &newValue, nullptr) < 0)
    {
        LOG_ERROR("timerfd_settime error:%d\n", errno);
    }
}

} // namespace

TimerQueue::TimerQueue(EventLoop *loop)
    : loop_(loop)
    , timerfd_(createTimerfd())
    , timerfdChannel_(new Channel(loop, timerfd_))
    , callingExpiredTimers_(false)
{
    timerfdChannel_->setReadCallback(
        std::bind(
            &TimerQueue::handleRead,
            this,
            std::placeholders::_1));
    timerfdChannel_->enableReading();
}

TimerQueue::~TimerQueue()
{
    timerfdChannel_->disableAll();
    timerfdChannel_->remove();
    ::close(timerfd_);

    for (TimerList::const_reference timer : timers_)
    {
        delete timer.second;
    }
}

TimerId TimerQueue::addTimer(
    const TimerCallback &callback,//回调函数，要执行的逻辑
    Timestamp when,                     //回调的绝对时间
    double interval)                    //重复间隔
{
    Timer *timer = new Timer(callback, when, interval);//创建对象timer
    loop_->runInLoop(                                   //确保在eventloop线程中执行
        std::bind(&TimerQueue::addTimerInLoop, this, timer));
    return TimerId(timer, timer->sequence());//返回timerid对象给调用者，方便后续的取消
}

void TimerQueue::cancel(TimerId timerId)
{
    loop_->runInLoop(
        std::bind(&TimerQueue::cancelInLoop, this, timerId));
}

void TimerQueue::addTimerInLoop(Timer *timer)
{
    const bool earliestChanged = insert(timer);
    if (earliestChanged)
    {
        resetTimerfd(timerfd_, timer->expiration());
    }
}

void TimerQueue::cancelInLoop(TimerId timerId)
{
    const ActiveTimer timer(timerId.timer_, timerId.sequence_);
    ActiveTimerSet::iterator activeIt = activeTimers_.find(timer);
    if (activeIt != activeTimers_.end())
    {
        TimerList::iterator timerIt = timers_.begin();
        for (; timerIt != timers_.end(); ++timerIt)
        {
            if (timerIt->second == timerId.timer_)
            {
                break;
            }
        }
        if (timerIt != timers_.end())
        {
            delete timerIt->second;
            timers_.erase(timerIt);
        }
        activeTimers_.erase(activeIt);
    }
    else if (callingExpiredTimers_)
    {
        cancelingTimers_.insert(timer);
    }
}

void TimerQueue::handleRead(Timestamp receiveTime)
{
    readTimerfd(timerfd_);

    const std::vector<Entry> expired = getExpired(receiveTime);

    callingExpiredTimers_ = true;
    cancelingTimers_.clear();
    for (const Entry &entry : expired)
    {
        entry.second->run();
    }
    callingExpiredTimers_ = false;

    reset(expired, receiveTime);
}

std::vector<TimerQueue::Entry> TimerQueue::getExpired(Timestamp now)
{
    std::vector<Entry> expired;
    TimerList::iterator end = timers_.begin();
    while (end != timers_.end() && !(now < end->first))
    {
        ++end;
    }
    std::copy(timers_.begin(), end, std::back_inserter(expired));
    timers_.erase(timers_.begin(), end);

    for (const Entry &entry : expired)
    {
        activeTimers_.erase(
            ActiveTimer(entry.second, entry.second->sequence()));
    }

    return expired;
}

void TimerQueue::reset(const std::vector<Entry> &expired, Timestamp now)
{
    for (const Entry &entry : expired)
    {
        ActiveTimer activeTimer(entry.second, entry.second->sequence());
        if (entry.second->repeat() &&
            cancelingTimers_.find(activeTimer) == cancelingTimers_.end())
        {
            entry.second->restart(now);
            insert(entry.second);
        }
        else
        {
            delete entry.second;
        }
    }

    if (!timers_.empty())
    {
        resetTimerfd(timerfd_, timers_.begin()->second->expiration());
    }
}

bool TimerQueue::insert(Timer *timer)
{
    bool earliestChanged = false;
    const Timestamp when = timer->expiration();
    TimerList::iterator it = timers_.begin();
    if (it == timers_.end() || when < it->first)
    {
        earliestChanged = true;
    }

    timers_.insert(Entry(when, timer));
    activeTimers_.insert(ActiveTimer(timer, timer->sequence()));
    return earliestChanged;//此时timer还没有插入进入？
}
