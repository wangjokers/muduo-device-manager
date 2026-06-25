#include <cstdlib>
#include <iostream>

#include "EventLoop.h"
#include "TimerId.h"

namespace
{

int failures = 0;

void expect(bool condition, const std::string &message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "FAIL: " << message << "\n";
    }
}

} // namespace

int main()
{
    EventLoop loop;
    int onceCount = 0;
    int repeatCount = 0;

    TimerId repeatTimer;
    loop.runAfter(
        0.05,
        [&onceCount]() {
            ++onceCount;
        });
    repeatTimer = loop.runEvery(
        0.03,
        [&loop, &repeatTimer, &repeatCount]() {
            ++repeatCount;
            if (repeatCount >= 3)
            {
                loop.cancel(repeatTimer);
                loop.quit();
            }
        });

    loop.runAfter(
        2.0,
        [&loop]() {
            expect(false, "timer test timed out");
            loop.quit();
        });

    loop.loop();

    expect(onceCount == 1, "runAfter fires exactly once");
    expect(repeatCount == 3, "runEvery fires until canceled");

    if (failures != 0)
    {
        std::cerr << failures << " timer test assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "TimerQueue tests passed: runAfter and runEvery\n";
    return EXIT_SUCCESS;
}
