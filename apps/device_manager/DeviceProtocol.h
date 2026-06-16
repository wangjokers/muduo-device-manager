#pragma once

#include <map>
#include <string>

struct RegisterRequest
{
    std::string deviceId;
    std::string deviceType;
    std::string softwareVersion;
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

std::string buildRegisterRequest(const RegisterRequest &request);
std::string buildRegisterAck(
    const std::string &status,
    const std::string &deviceId,
    size_t onlineDevices,
    const std::string &reason = std::string());
std::string buildErrorResponse(
    const std::string &code,
    const std::string &message);
