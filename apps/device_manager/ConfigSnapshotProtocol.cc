#include "ConfigSnapshotProtocol.h"

#include <arpa/inet.h>

#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <set>
#include <sstream>

namespace
{

void setError(std::string *error, const std::string &message)
{
    if (error != nullptr)
    {
        *error = message;
    }
}

bool isValidProtocolValue(const std::string &value)
{
    return !value.empty() &&
           value.size() <= ConfigSnapshotRequest::kMaxFieldValueLength &&
           value.find('\n') == std::string::npos &&
           value.find('\r') == std::string::npos &&
           value.find('=') == std::string::npos;
}

bool isValidIpv4Address(const std::string &value)
{
    struct in_addr address;
    return ::inet_pton(AF_INET, value.c_str(), &address) == 1;
}

bool isValidIpAddress(const std::string &value)
{
    struct in_addr ipv4;
    struct in6_addr ipv6;
    return ::inet_pton(AF_INET, value.c_str(), &ipv4) == 1 ||
           ::inet_pton(AF_INET6, value.c_str(), &ipv6) == 1;
}

bool isValidMacAddress(const std::string &value)
{
    if (value.size() != 17)
    {
        return false;
    }
    for (size_t index = 0; index < value.size(); ++index)
    {
        if ((index + 1) % 3 == 0)
        {
            if (value[index] != ':')
            {
                return false;
            }
        }
        else if (!std::isxdigit(static_cast<unsigned char>(value[index])))
        {
            return false;
        }
    }
    return true;
}

bool readRequiredField(
    const DeviceFields &fields,
    const std::string &name,
    std::string *value,
    std::string *error)
{
    const DeviceFields::const_iterator it = fields.find(name);
    if (it == fields.end() || !isValidProtocolValue(it->second))
    {
        setError(error, "missing_or_invalid_config_snapshot_field:" + name);
        return false;
    }
    *value = it->second;
    return true;
}

std::string readOptionalField(
    const DeviceFields &fields,
    const std::string &name)
{
    const DeviceFields::const_iterator it = fields.find(name);
    return it == fields.end() ? std::string() : it->second;
}

bool parseUnsigned(
    const std::string &raw,
    uint64_t *value)
{
    if (raw.empty() || raw[0] == '-')
    {
        return false;
    }

    char *end = nullptr;
    errno = 0;
    const unsigned long long parsed = ::strtoull(raw.c_str(), &end, 10);
    if (errno != 0 || end == raw.c_str() || *end != '\0')
    {
        return false;
    }
    *value = static_cast<uint64_t>(parsed);
    return true;
}

bool readBoundedCount(
    const DeviceFields &fields,
    const std::string &name,
    size_t maximum,
    size_t *count,
    std::string *error)
{
    std::string raw;
    if (!readRequiredField(fields, name, &raw, error))
    {
        return false;
    }

    uint64_t parsed = 0;
    if (!parseUnsigned(raw, &parsed) || parsed > maximum)
    {
        setError(error, "invalid_config_snapshot_count:" + name);
        return false;
    }
    *count = static_cast<size_t>(parsed);
    return true;
}

bool readTimestamp(
    const DeviceFields &fields,
    uint64_t *timestamp,
    std::string *error)
{
    std::string raw;
    if (!readRequiredField(
            fields,
            "collected_at_epoch_seconds",
            &raw,
            error))
    {
        return false;
    }
    if (!parseUnsigned(raw, timestamp) || *timestamp == 0)
    {
        setError(error, "invalid_config_snapshot_timestamp");
        return false;
    }
    return true;
}

std::string indexedName(
    const std::string &prefix,
    size_t index,
    const std::string &suffix = std::string())
{
    return prefix + std::to_string(index) + suffix;
}

bool validateRequest(
    const ConfigSnapshotRequest &request,
    std::string *error)
{
    if (!isValidProtocolValue(request.deviceId))
    {
        setError(error, "invalid_config_snapshot_value:device_id");
        return false;
    }
    if (!isValidProtocolValue(request.hostname))
    {
        setError(error, "invalid_config_snapshot_value:hostname");
        return false;
    }
    if (request.collectedAtEpochSeconds == 0)
    {
        setError(error, "invalid_config_snapshot_timestamp");
        return false;
    }
    if (request.defaultRouteDev.empty() != request.defaultRouteVia.empty() ||
        (!request.defaultRouteDev.empty() &&
         (!isValidProtocolValue(request.defaultRouteDev) ||
          !isValidProtocolValue(request.defaultRouteVia) ||
          !isValidIpv4Address(request.defaultRouteVia))))
    {
        setError(error, "invalid_config_snapshot_default_route");
        return false;
    }
    if (request.dnsServers.size() > ConfigSnapshotRequest::kMaxDnsServers ||
        request.interfaces.size() > ConfigSnapshotRequest::kMaxInterfaces ||
        request.neighbors.size() > ConfigSnapshotRequest::kMaxNeighbors)
    {
        setError(error, "config_snapshot_collection_too_large");
        return false;
    }

    for (size_t index = 0; index < request.dnsServers.size(); ++index)
    {
        if (!isValidProtocolValue(request.dnsServers[index]) ||
            !isValidIpAddress(request.dnsServers[index]))
        {
            setError(error, "invalid_config_snapshot_value:dns");
            return false;
        }
    }

    std::set<std::string> interfaceNames;
    for (size_t index = 0; index < request.interfaces.size(); ++index)
    {
        const NetworkInterfaceSnapshot &interface = request.interfaces[index];
        if (!isValidProtocolValue(interface.name) ||
            (!interface.ipv4.empty() &&
             (!isValidProtocolValue(interface.ipv4) ||
              !isValidIpv4Address(interface.ipv4))))
        {
            setError(error, "invalid_config_snapshot_interface");
            return false;
        }
        if (!interfaceNames.insert(interface.name).second)
        {
            setError(error, "duplicate_config_snapshot_interface:" + interface.name);
            return false;
        }
    }

    for (size_t index = 0; index < request.neighbors.size(); ++index)
    {
        const NetworkNeighborSnapshot &neighbor = request.neighbors[index];
        if (!isValidProtocolValue(neighbor.ipAddress) ||
            !isValidIpv4Address(neighbor.ipAddress) ||
            !isValidProtocolValue(neighbor.macAddress) ||
            !isValidMacAddress(neighbor.macAddress) ||
            !isValidProtocolValue(neighbor.interfaceName) ||
            (!neighbor.state.empty() &&
             !isValidProtocolValue(neighbor.state)))
        {
            setError(error, "invalid_config_snapshot_neighbor");
            return false;
        }
    }
    return true;
}

void appendField(
    std::ostringstream *body,
    const std::string &key,
    const std::string &value)
{
    if (body->tellp() > 0)
    {
        *body << '\n';
    }
    *body << key << '=' << value;
}

void appendField(
    std::ostringstream *body,
    const std::string &key,
    uint64_t value)
{
    appendField(body, key, std::to_string(value));
}

} // namespace

bool parseConfigSnapshotRequest(
    const DeviceFields &fields,
    ConfigSnapshotRequest *request,
    std::string *error)
{
    if (request == nullptr)
    {
        setError(error, "config_snapshot_request_is_null");
        return false;
    }

    ConfigSnapshotRequest parsed;
    std::string type;
    if (!readRequiredField(fields, "type", &type, error) ||
        type != "config_snapshot")
    {
        setError(error, "invalid_config_snapshot_type");
        return false;
    }
    if (!readRequiredField(fields, "device_id", &parsed.deviceId, error) ||
        !readRequiredField(fields, "hostname", &parsed.hostname, error) ||
        !readTimestamp(fields, &parsed.collectedAtEpochSeconds, error))
    {
        return false;
    }

    parsed.defaultRouteDev = readOptionalField(fields, "default_route_dev");
    parsed.defaultRouteVia = readOptionalField(fields, "default_route_via");
    if (parsed.defaultRouteDev.empty() != parsed.defaultRouteVia.empty())
    {
        setError(error, "invalid_config_snapshot_default_route");
        return false;
    }

    size_t dnsCount = 0;
    size_t interfaceCount = 0;
    size_t neighborCount = 0;
    if (!readBoundedCount(
            fields,
            "dns_count",
            ConfigSnapshotRequest::kMaxDnsServers,
            &dnsCount,
            error) ||
        !readBoundedCount(
            fields,
            "interface_count",
            ConfigSnapshotRequest::kMaxInterfaces,
            &interfaceCount,
            error) ||
        !readBoundedCount(
            fields,
            "neighbor_count",
            ConfigSnapshotRequest::kMaxNeighbors,
            &neighborCount,
            error))
    {
        return false;
    }

    std::set<std::string> allowedFields;
    allowedFields.insert("type");
    allowedFields.insert("device_id");
    allowedFields.insert("hostname");
    allowedFields.insert("collected_at_epoch_seconds");
    allowedFields.insert("default_route_dev");
    allowedFields.insert("default_route_via");
    allowedFields.insert("dns_count");
    allowedFields.insert("interface_count");
    allowedFields.insert("neighbor_count");

    parsed.dnsServers.reserve(dnsCount);
    for (size_t index = 0; index < dnsCount; ++index)
    {
        const std::string name = indexedName("dns_", index);
        std::string value;
        if (!readRequiredField(fields, name, &value, error))
        {
            return false;
        }
        parsed.dnsServers.push_back(value);
        allowedFields.insert(name);
    }

    parsed.interfaces.reserve(interfaceCount);
    for (size_t index = 0; index < interfaceCount; ++index)
    {
        NetworkInterfaceSnapshot interface;
        const std::string prefix = indexedName("interface_", index);
        const std::string nameField = prefix + "_name";
        const std::string upField = prefix + "_up";
        const std::string ipv4Field = prefix + "_ipv4";
        std::string up;
        if (!readRequiredField(fields, nameField, &interface.name, error) ||
            !readRequiredField(fields, upField, &up, error))
        {
            return false;
        }
        if (up == "true")
        {
            interface.up = true;
        }
        else if (up == "false")
        {
            interface.up = false;
        }
        else
        {
            setError(error, "invalid_config_snapshot_boolean:" + upField);
            return false;
        }
        interface.ipv4 = readOptionalField(fields, ipv4Field);
        parsed.interfaces.push_back(interface);
        allowedFields.insert(nameField);
        allowedFields.insert(upField);
        allowedFields.insert(ipv4Field);
    }

    parsed.neighbors.reserve(neighborCount);
    for (size_t index = 0; index < neighborCount; ++index)
    {
        NetworkNeighborSnapshot neighbor;
        const std::string prefix = indexedName("neighbor_", index);
        const std::string ipField = prefix + "_ip";
        const std::string macField = prefix + "_mac";
        const std::string interfaceField = prefix + "_interface";
        const std::string stateField = prefix + "_state";
        if (!readRequiredField(fields, ipField, &neighbor.ipAddress, error) ||
            !readRequiredField(fields, macField, &neighbor.macAddress, error) ||
            !readRequiredField(
                fields,
                interfaceField,
                &neighbor.interfaceName,
                error))
        {
            return false;
        }
        neighbor.state = readOptionalField(fields, stateField);
        parsed.neighbors.push_back(neighbor);
        allowedFields.insert(ipField);
        allowedFields.insert(macField);
        allowedFields.insert(interfaceField);
        allowedFields.insert(stateField);
    }

    for (DeviceFields::const_reference field : fields)
    {
        if (allowedFields.find(field.first) == allowedFields.end())
        {
            setError(
                error,
                "unexpected_config_snapshot_field:" + field.first);
            return false;
        }
    }

    if (!validateRequest(parsed, error))
    {
        return false;
    }
    *request = parsed;
    return true;
}
/*把采集好的网络信息结构体（ConfigSnapshotRequest），序列化成一段文本报文（body），
给后面 TCP 发送用。不是发请求，是组装【网络配置快照上报报文】。*/
bool buildConfigSnapshotRequest(
    const ConfigSnapshotRequest &request,
    std::string *body,
    std::string *error)
{
    if (body == nullptr)
    {
        setError(error, "config_snapshot_body_is_null");
        return false;
    }
    if (!validateRequest(request, error))
    {
        return false;
    }

    std::ostringstream output;
    appendField(&output, "type", "config_snapshot");
    appendField(&output, "device_id", request.deviceId);
    appendField(&output, "hostname", request.hostname);
    appendField(
        &output,
        "collected_at_epoch_seconds",
        request.collectedAtEpochSeconds);
    if (!request.defaultRouteDev.empty())
    {
        appendField(&output, "default_route_dev", request.defaultRouteDev);
        appendField(&output, "default_route_via", request.defaultRouteVia);
    }

    appendField(&output, "dns_count", request.dnsServers.size());
    for (size_t index = 0; index < request.dnsServers.size(); ++index)
    {
        appendField(
            &output,
            indexedName("dns_", index),
            request.dnsServers[index]);
    }

    appendField(&output, "interface_count", request.interfaces.size());
    for (size_t index = 0; index < request.interfaces.size(); ++index)
    {
        const NetworkInterfaceSnapshot &interface = request.interfaces[index];
        const std::string prefix = indexedName("interface_", index);
        appendField(&output, prefix + "_name", interface.name);
        appendField(&output, prefix + "_up", interface.up ? "true" : "false");
        if (!interface.ipv4.empty())
        {
            appendField(&output, prefix + "_ipv4", interface.ipv4);
        }
    }

    appendField(&output, "neighbor_count", request.neighbors.size());
    for (size_t index = 0; index < request.neighbors.size(); ++index)
    {
        const NetworkNeighborSnapshot &neighbor = request.neighbors[index];
        const std::string prefix = indexedName("neighbor_", index);
        appendField(&output, prefix + "_ip", neighbor.ipAddress);
        appendField(&output, prefix + "_mac", neighbor.macAddress);
        appendField(&output, prefix + "_interface", neighbor.interfaceName);
        if (!neighbor.state.empty())
        {
            appendField(&output, prefix + "_state", neighbor.state);
        }
    }

    *body = output.str();
    return true;
}

std::string buildConfigSnapshotAck(
    const std::string &deviceId,
    const std::string &serverTime)
{
    std::ostringstream body;
    body << "type=config_snapshot_ack\n"
         << "status=ok\n"
         << "device_id=" << deviceId << "\n"
         << "server_time=" << serverTime;
    return body.str();
}
