#include <sys/time.h>
#include <time.h>

#include "Timestamp.h"

Timestamp::Timestamp() : microSecondsSinceEpoch_(0)
{
}

Timestamp::Timestamp(int64_t microSecondsSinceEpoch)
    : microSecondsSinceEpoch_(microSecondsSinceEpoch)
{
}

Timestamp Timestamp::now()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    const int64_t seconds = tv.tv_sec;
    return Timestamp(
        seconds * Timestamp::kMicroSecondsPerSecond + tv.tv_usec);
}
std::string Timestamp::toString() const
{
    char buf[128] = {0};
    const time_t seconds =
        static_cast<time_t>(secondsSinceEpoch());
    tm tm_time;
    localtime_r(&seconds, &tm_time);
    snprintf(buf, 128, "%4d/%02d/%02d %02d:%02d:%02d",
             tm_time.tm_year + 1900,
             tm_time.tm_mon + 1,
             tm_time.tm_mday,
             tm_time.tm_hour,
             tm_time.tm_min,
             tm_time.tm_sec);
    return buf;
}

Timestamp addTime(Timestamp timestamp, double seconds)
{
    const int64_t delta =
        static_cast<int64_t>(seconds * Timestamp::kMicroSecondsPerSecond);
    return Timestamp(timestamp.microSecondsSinceEpoch() + delta);
}

// #include <iostream>
// int main() {
//     std::cout << Timestamp::now().toString() << std::endl;
//     return 0;
// }
