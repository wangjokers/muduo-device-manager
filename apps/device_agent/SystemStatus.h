#pragma once

#include <stdint.h>

#include <string>

#include "DeviceProtocol.h"

struct CpuSample
{
    uint64_t user;
    uint64_t nice;
    uint64_t system;
    uint64_t idle;
    uint64_t iowait;
    uint64_t irq;
    uint64_t softirq;
    uint64_t steal;

    CpuSample()
        : user(0)
        , nice(0)
        , system(0)
        , idle(0)
        , iowait(0)
        , irq(0)
        , softirq(0)
        , steal(0)
    {
    }
};

struct SystemStatus
{
    double cpuUsage;
    double memoryUsage;
    double diskUsage;
    double temperature;
    uint64_t uptimeSeconds;

    SystemStatus()
        : cpuUsage(0.0)
        , memoryUsage(0.0)
        , diskUsage(0.0)
        , temperature(-1.0)
        , uptimeSeconds(0)
    {
    }
};

bool parseCpuSampleLine(const std::string &line, CpuSample *sample);
double calculateCpuUsage(const CpuSample &previous, const CpuSample &current);
bool parseMeminfo(const std::string &content, double *memoryUsage);
bool parseUptime(const std::string &content, uint64_t *uptimeSeconds);
bool parseTemperatureMilliCelsius(
    const std::string &content,
    double *temperature);

bool readCpuSample(CpuSample *sample);
double readMemoryUsage();
double readDiskUsage(const std::string &path);
double readTemperature();
uint64_t readUptimeSeconds();

SystemStatus collectSystemStatus(const CpuSample &previousCpu);
StatusReportRequest buildStatusReport(
    const std::string &deviceId,
    const SystemStatus &status);
