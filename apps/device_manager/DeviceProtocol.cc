#include "DeviceProtocol.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace
{

bool isValidValue(const std::string &value)
{
    return !value.empty() &&
           value.find('\n') == std::string::npos &&
           value.find('\r') == std::string::npos &&
           value.find('=') == std::string::npos;
}

std::string fieldValue(const DeviceFields &fields, const std::string &name)
{
    const DeviceFields::const_iterator it = fields.find(name);
    return it == fields.end() ? std::string() : it->second;
}

bool parseDoubleField(
    const DeviceFields &fields,
    const std::string &name,
    double *value,
    std::string *error,
    bool allowNegative = false)
{
    const std::string raw = fieldValue(fields, name);
    if (raw.empty())
    {
        if (error != nullptr)
        {
            *error = "missing_status_field";
        }
        return false;
    }
    if (!allowNegative && !raw.empty() && raw[0] == '-')
    {
        if (error != nullptr)
        {
            *error = "invalid_numeric_field:" + name;
        }
        return false;
    }

    char *end = nullptr;
    errno = 0;
    const double parsed = ::strtod(raw.c_str(), &end);
    if (errno != 0 || end == raw.c_str() || *end != '\0' ||
        !std::isfinite(parsed))
    {
        if (error != nullptr)
        {
            *error = "invalid_numeric_field:" + name;
        }
        return false;
    }

    *value = parsed;
    return true;
}

bool parsePercentageField(
    const DeviceFields &fields,
    const std::string &name,
    double *value,
    std::string *error)
{
    if (!parseDoubleField(fields, name, value, error))
    {
        return false;
    }
    if (*value < 0.0 || *value > 100.0)
    {
        if (error != nullptr)
        {
            *error = "numeric_field_out_of_range:" + name;
        }
        return false;
    }
    return true;
}

bool parseUint64Field(
    const DeviceFields &fields,
    const std::string &name,
    uint64_t *value,
    std::string *error)
{
    const std::string raw = fieldValue(fields, name);
    if (raw.empty())
    {
        if (error != nullptr)
        {
            *error = "missing_status_field";
        }
        return false;
    }

    char *end = nullptr;
    errno = 0;
    const unsigned long long parsed = ::strtoull(raw.c_str(), &end, 10);
    if (errno != 0 || end == raw.c_str() || *end != '\0')
    {
        if (error != nullptr)
        {
            *error = "invalid_numeric_field:" + name;
        }
        return false;
    }

    *value = static_cast<uint64_t>(parsed);
    return true;
}

std::string doubleToString(double value)
{
    std::ostringstream out;
    out << std::fixed << std::setprecision(1) << value;
    return out.str();
}

} // namespace

bool parseDeviceBody(
    const std::string &body,
    DeviceFields *fields,
    std::string *error)
{
    fields->clear();
    std::istringstream input(body);
    std::string line;

    // 当前 Stage 1 没有 JSON 依赖，Body 使用一行一个 key=value。
    // getline 每次取一行，再以第一个 '=' 拆分键和值。
    while (std::getline(input, line))
    {
        // 兼容以 "\r\n" 结尾的文本行，getline 只会去掉 '\n'。
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        const size_t separator = line.find('=');
        if (separator == std::string::npos || separator == 0 ||
            separator + 1 >= line.size())
        {
            if (error != nullptr)
            {
                *error = "malformed_field";
            }
            return false;
        }

        const std::string key = line.substr(0, separator);
        const std::string value = line.substr(separator + 1);

        // 拒绝重复字段，避免同一消息中出现两个 device_id 时含义不明确。
        if (!isValidValue(key) || !isValidValue(value) ||
            fields->find(key) != fields->end())
        {
            if (error != nullptr)
            {
                *error = "invalid_or_duplicate_field";
            }
            return false;
        }
        (*fields)[key] = value;
    }

    if (fields->empty())
    {
        if (error != nullptr)
        {
            *error = "empty_body";
        }
        return false;
    }
    return true;
}

bool parseRegisterRequest(
    const DeviceFields &fields,
    RegisterRequest *request,
    std::string *error)
{
    request->deviceId = fieldValue(fields, "device_id");
    request->deviceType = fieldValue(fields, "device_type");
    request->softwareVersion = fieldValue(fields, "software_version");

    if (request->deviceId.empty() ||
        request->deviceType.empty() ||
        request->softwareVersion.empty())
    {
        if (error != nullptr)
        {
            *error = "missing_register_field";
        }
        return false;
    }
    return true;
}

bool parseHeartbeatRequest(
    const DeviceFields &fields,
    HeartbeatRequest *request,
    std::string *error)
{
    request->deviceId = fieldValue(fields, "device_id");

    if (request->deviceId.empty())
    {
        if (error != nullptr)
        {
            *error = "missing_heartbeat_field";
        }
        return false;
    }
    return true;
}

bool parseStatusReportRequest(
    const DeviceFields &fields,
    StatusReportRequest *request,
    std::string *error)
{
    request->deviceId = fieldValue(fields, "device_id");
    if (request->deviceId.empty())
    {
        if (error != nullptr)
        {
            *error = "missing_status_field";
        }
        return false;
    }

    return parsePercentageField(
               fields, "cpu_usage", &request->cpuUsage, error) &&
           parsePercentageField(
               fields, "memory_usage", &request->memoryUsage, error) &&
           parsePercentageField(
               fields, "disk_usage", &request->diskUsage, error) &&
           parseDoubleField(
               fields,
               "temperature",
               &request->temperature,
               error,
               true) &&
           parseUint64Field(
               fields, "uptime_seconds", &request->uptimeSeconds, error);
}

std::string buildRegisterRequest(const RegisterRequest &request)
{
    std::ostringstream body;
    body << "type=register\n"
         << "device_id=" << request.deviceId << "\n"
         << "device_type=" << request.deviceType << "\n"
         << "software_version=" << request.softwareVersion;
    return body.str();
}

std::string buildHeartbeatRequest(const HeartbeatRequest &request)
{
    std::ostringstream body;
    body << "type=heartbeat\n"
         << "device_id=" << request.deviceId;
    return body.str();
}

std::string buildStatusReportRequest(const StatusReportRequest &request)
{
    std::ostringstream body;
    body << "type=status_report\n"
         << "device_id=" << request.deviceId << "\n"
         << "cpu_usage=" << doubleToString(request.cpuUsage) << "\n"
         << "memory_usage=" << doubleToString(request.memoryUsage) << "\n"
         << "disk_usage=" << doubleToString(request.diskUsage) << "\n"
         << "temperature=" << doubleToString(request.temperature) << "\n"
         << "uptime_seconds=" << request.uptimeSeconds;
    return body.str();
}

std::string buildRegisterAck(
    const std::string &status,
    const std::string &deviceId,
    size_t onlineDevices,
    const std::string &reason)
{
    std::ostringstream body;
    body << "type=register_ack\n"
         << "status=" << status << "\n"
         << "device_id=" << deviceId << "\n"
         << "online_devices=" << onlineDevices;
    if (!reason.empty())
    {
        body << "\nreason=" << reason;
    }
    return body.str();
}

std::string buildHeartbeatAck(
    const std::string &deviceId,
    const std::string &serverTime)
{
    std::ostringstream body;
    body << "type=heartbeat_ack\n"
         << "status=ok\n"
         << "device_id=" << deviceId << "\n"
         << "server_time=" << serverTime;
    return body.str();
}

std::string buildStatusAck(
    const std::string &deviceId,
    const std::string &serverTime)
{
    std::ostringstream body;
    body << "type=status_ack\n"
         << "status=ok\n"
         << "device_id=" << deviceId << "\n"
         << "server_time=" << serverTime;
    return body.str();
}

std::string buildErrorResponse(
    const std::string &code,
    const std::string &message)
{
    std::ostringstream body;
    body << "type=error\n"
         << "code=" << code << "\n"
         << "message=" << message;
    return body.str();
}
