#pragma once

#include <map>
#include <stdint.h>
#include <string>

struct RegisterRequest
{
    std::string deviceId;
    std::string deviceType;
    std::string softwareVersion;
};

struct HeartbeatRequest
{
    std::string deviceId;
};

struct StatusReportRequest
{
    std::string deviceId;
    double cpuUsage;
    double memoryUsage;
    double diskUsage;
    double temperature;
    uint64_t uptimeSeconds;

    StatusReportRequest()
        : cpuUsage(0.0)
        , memoryUsage(0.0)
        , diskUsage(0.0)
        , temperature(0.0)
        , uptimeSeconds(0)
    {
    }
};

using DeviceFields = std::map<std::string, std::string>;

// Body 解析与 TCP 分帧故意分开：
// Codec 负责拿到完整 Body，本文件只负责理解 Body 中的业务字段。
bool parseDeviceBody(
    const std::string &body,
    DeviceFields *fields,
    std::string *error);
bool parseRegisterRequest(
    const DeviceFields &fields,
    RegisterRequest *request,
    std::string *error);
bool parseHeartbeatRequest(
    const DeviceFields &fields,
    HeartbeatRequest *request,
    std::string *error);
bool parseStatusReportRequest(
    const DeviceFields &fields,
    StatusReportRequest *request,
    std::string *error);

std::string buildRegisterRequest(const RegisterRequest &request);
std::string buildHeartbeatRequest(const HeartbeatRequest &request);
std::string buildStatusReportRequest(const StatusReportRequest &request);
std::string buildRegisterAck(
    const std::string &status,
    const std::string &deviceId,
    size_t onlineDevices,
    const std::string &reason = std::string());
std::string buildHeartbeatAck(
    const std::string &deviceId,
    const std::string &serverTime);
std::string buildStatusAck(
    const std::string &deviceId,
    const std::string &serverTime);
std::string buildErrorResponse(
    const std::string &code,
    const std::string &message);
