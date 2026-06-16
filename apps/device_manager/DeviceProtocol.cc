#include "DeviceProtocol.h"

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

std::string buildRegisterRequest(const RegisterRequest &request)
{
    std::ostringstream body;
    body << "type=register\n"
         << "device_id=" << request.deviceId << "\n"
         << "device_type=" << request.deviceType << "\n"
         << "software_version=" << request.softwareVersion;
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
