#pragma once

#include <stdint.h>

#include <iostream>
#include <string>

class Timestamp
{
public:
    Timestamp();
    explicit Timestamp(int64_t microSecondsSinceEpoch);
    static Timestamp now();
    std::string toString() const;
    int64_t microSecondsSinceEpoch() const { return microSecondsSinceEpoch_; }
    int64_t secondsSinceEpoch() const
    {
        return microSecondsSinceEpoch_ / kMicroSecondsPerSecond;
    }

    bool valid() const { return microSecondsSinceEpoch_ > 0; }

    static const int kMicroSecondsPerSecond = 1000 * 1000;

private:
    int64_t microSecondsSinceEpoch_;
};

inline bool operator<(const Timestamp &left, const Timestamp &right)
{
    return left.microSecondsSinceEpoch() < right.microSecondsSinceEpoch();
}

inline bool operator==(const Timestamp &left, const Timestamp &right)
{
    return left.microSecondsSinceEpoch() == right.microSecondsSinceEpoch();
}

Timestamp addTime(Timestamp timestamp, double seconds);
