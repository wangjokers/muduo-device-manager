#include "SystemStatus.h"

#include <errno.h>
#include <stdlib.h>
#include <sys/statvfs.h>

#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

namespace
{

uint64_t idleTime(const CpuSample &sample)
{
    return sample.idle + sample.iowait;
}

uint64_t nonIdleTime(const CpuSample &sample)
{
    return sample.user +
           sample.nice +
           sample.system +
           sample.irq +
           sample.softirq +
           sample.steal;
}

bool readWholeFile(const std::string &path, std::string *content)
{
    std::ifstream input(path.c_str());
    if (!input)
    {
        return false;
    }

    std::ostringstream out;
    out << input.rdbuf();
    *content = out.str();
    return true;
}

bool parseUint64(const std::string &value, uint64_t *result)
{
    if (value.empty() || value[0] == '-')
    {
        return false;
    }

    char *end = nullptr;
    errno = 0;
    const unsigned long long parsed =
        ::strtoull(value.c_str(), &end, 10);
    if (errno != 0 || end == value.c_str() || *end != '\0')
    {
        return false;
    }

    *result = static_cast<uint64_t>(parsed);
    return true;
}

} // namespace

bool parseCpuSampleLine(const std::string &line, CpuSample *sample)
{
    if (sample == nullptr)
    {
        return false;
    }

    std::istringstream input(line);
    std::string label;
    CpuSample parsed;
    input >> label >>
        parsed.user >>
        parsed.nice >>
        parsed.system >>
        parsed.idle >>
        parsed.iowait >>
        parsed.irq >>
        parsed.softirq >>
        parsed.steal;

    if (label != "cpu" || !input)
    {
        return false;
    }

    *sample = parsed;
    return true;
}

double calculateCpuUsage(const CpuSample &previous, const CpuSample &current)
{
    const uint64_t previousIdle = idleTime(previous);
    const uint64_t currentIdle = idleTime(current);
    const uint64_t previousTotal = previousIdle + nonIdleTime(previous);
    const uint64_t currentTotal = currentIdle + nonIdleTime(current);

    if (currentTotal <= previousTotal)
    {
        return 0.0;
    }

    const uint64_t totalDiff = currentTotal - previousTotal;
    const uint64_t idleDiff =
        currentIdle >= previousIdle ? currentIdle - previousIdle : 0;
    if (totalDiff == 0 || idleDiff >= totalDiff)
    {
        return 0.0;
    }

    return 100.0 * static_cast<double>(totalDiff - idleDiff) /
           static_cast<double>(totalDiff);
}

bool parseMeminfo(const std::string &content, double *memoryUsage)
{
    if (memoryUsage == nullptr)
    {
        return false;
    }

    std::istringstream input(content);
    std::string key;
    std::string unit;
    uint64_t value = 0;
    uint64_t memTotal = 0;
    uint64_t memAvailable = 0;

    while (input >> key >> value >> unit)
    {
        if (key == "MemTotal:")
        {
            memTotal = value;
        }
        else if (key == "MemAvailable:")
        {
            memAvailable = value;
        }
    }

    if (memTotal == 0 || memAvailable > memTotal)
    {
        return false;
    }

    *memoryUsage =
        100.0 * static_cast<double>(memTotal - memAvailable) /
        static_cast<double>(memTotal);
    return true;
}

bool parseUptime(const std::string &content, uint64_t *uptimeSeconds)
{
    if (uptimeSeconds == nullptr)
    {
        return false;
    }

    std::istringstream input(content);
    double uptime = 0.0;
    input >> uptime;
    if (!input || uptime < 0.0 || !std::isfinite(uptime))
    {
        return false;
    }

    *uptimeSeconds = static_cast<uint64_t>(uptime);
    return true;
}

bool parseTemperatureMilliCelsius(
    const std::string &content,
    double *temperature)
{
    if (temperature == nullptr)
    {
        return false;
    }

    std::string trimmed;
    std::istringstream input(content);
    input >> trimmed;

    uint64_t raw = 0;
    if (!parseUint64(trimmed, &raw))
    {
        return false;
    }

    *temperature = static_cast<double>(raw) / 1000.0;
    return true;
}

bool readCpuSample(CpuSample *sample)
{
    std::ifstream input("/proc/stat");
    std::string line;
    return input && std::getline(input, line) &&
           parseCpuSampleLine(line, sample);
}

double readMemoryUsage()
{
    std::string content;
    double usage = 0.0;
    return readWholeFile("/proc/meminfo", &content) &&
           parseMeminfo(content, &usage)
        ? usage
        : 0.0;
}

double readDiskUsage(const std::string &path)
{
    struct statvfs stat;
    if (::statvfs(path.c_str(), &stat) != 0 || stat.f_blocks == 0)
    {
        return 0.0;
    }

    const uint64_t total = stat.f_blocks;
    const uint64_t available = stat.f_bavail;
    if (available > total)
    {
        return 0.0;
    }

    return 100.0 * static_cast<double>(total - available) /
           static_cast<double>(total);
}

double readTemperature()
{
    std::string content;
    double temperature = -1.0;
    return readWholeFile(
               "/sys/class/thermal/thermal_zone0/temp",
               &content) &&
           parseTemperatureMilliCelsius(content, &temperature)
        ? temperature
        : -1.0;
}

uint64_t readUptimeSeconds()
{
    std::string content;
    uint64_t uptimeSeconds = 0;
    return readWholeFile("/proc/uptime", &content) &&
           parseUptime(content, &uptimeSeconds)
        ? uptimeSeconds
        : 0;
}

SystemStatus collectSystemStatus(const CpuSample &previousCpu)
{
    SystemStatus status;
    CpuSample currentCpu;
    if (readCpuSample(&currentCpu))
    {
        status.cpuUsage = calculateCpuUsage(previousCpu, currentCpu);
    }
    status.memoryUsage = readMemoryUsage();
    status.diskUsage = readDiskUsage("/");
    status.temperature = readTemperature();
    status.uptimeSeconds = readUptimeSeconds();
    return status;
}

StatusReportRequest buildStatusReport(
    const std::string &deviceId,
    const SystemStatus &status)
{
    StatusReportRequest report;
    report.deviceId = deviceId;
    report.cpuUsage = status.cpuUsage;
    report.memoryUsage = status.memoryUsage;
    report.diskUsage = status.diskUsage;
    report.temperature = status.temperature;
    report.uptimeSeconds = status.uptimeSeconds;
    return report;
}
