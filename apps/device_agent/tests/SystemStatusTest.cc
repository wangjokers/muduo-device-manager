#include <cstdlib>
#include <iostream>
#include <string>

#include "SystemStatus.h"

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

void testCpuParsing()
{
    CpuSample sample;
    expect(
        parseCpuSampleLine("cpu  100 20 30 850 5 1 2 3", &sample),
        "cpu sample parses");
    expect(sample.user == 100, "cpu user");
    expect(sample.nice == 20, "cpu nice");
    expect(sample.system == 30, "cpu system");
    expect(sample.idle == 850, "cpu idle");
    expect(sample.iowait == 5, "cpu iowait");
}

void testCpuUsage()
{
    CpuSample previous;
    previous.user = 100;
    previous.system = 50;
    previous.idle = 850;

    CpuSample current;
    current.user = 150;
    current.system = 100;
    current.idle = 950;

    const double usage = calculateCpuUsage(previous, current);
    expect(usage > 49.0 && usage < 51.0, "cpu usage calculates diff");
}

void testMeminfoParsing()
{
    const std::string content =
        "MemTotal:        1000 kB\n"
        "MemFree:          100 kB\n"
        "MemAvailable:     250 kB\n";
    double usage = 0.0;
    expect(parseMeminfo(content, &usage), "meminfo parses");
    expect(usage > 74.0 && usage < 76.0, "memory usage calculates");
}

void testUptimeParsing()
{
    uint64_t uptime = 0;
    expect(parseUptime("12345.67 999.00\n", &uptime), "uptime parses");
    expect(uptime == 12345, "uptime seconds truncates");
}

void testTemperatureParsing()
{
    double temperature = 0.0;
    expect(
        parseTemperatureMilliCelsius("52600\n", &temperature),
        "temperature parses");
    expect(
        temperature > 52.5 && temperature < 52.7,
        "temperature converts milli celsius");
}

} // namespace

int main()
{
    testCpuParsing();
    testCpuUsage();
    testMeminfoParsing();
    testUptimeParsing();
    testTemperatureParsing();

    if (failures != 0)
    {
        std::cerr << failures << " system status test assertion(s) failed\n";
        return EXIT_FAILURE;
    }

    std::cout << "SystemStatus tests passed\n";
    return EXIT_SUCCESS;
}
