#include "BaselineLoader.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <string.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "DeviceProtocol.h"

namespace
{

const size_t kMaxBaselineFileSize = 64 * 1024;

void setError(std::string *error, const std::string &message)
{
    if (error != nullptr)
    {
        *error = message;
    }
}

bool hasConfSuffix(const std::string &name)
{
    const std::string suffix = ".conf";
    return name.size() >= suffix.size() &&
           name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string joinPath(
    const std::string &directory,
    const std::string &name)
{
    if (!directory.empty() && directory[directory.size() - 1] == '/')
    {
        return directory + name;
    }
    return directory + "/" + name;
}

bool isValidValue(const std::string &value)
{
    return !value.empty() &&
           value.size() <= ExpectedNetworkConfig::kMaxFieldValueLength &&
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

bool readRequiredField(
    const DeviceFields &fields,
    const std::string &name,
    std::string *value,
    std::string *error)
{
    const DeviceFields::const_iterator it = fields.find(name);
    if (it == fields.end() || !isValidValue(it->second))
    {
        setError(error, "missing_or_invalid_baseline_field:" + name);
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

bool parseUnsigned(const std::string &raw, size_t *value)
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
    *value = static_cast<size_t>(parsed);
    return static_cast<unsigned long long>(*value) == parsed;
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

    if (!parseUnsigned(raw, count) || *count > maximum)
    {
        setError(error, "invalid_baseline_count:" + name);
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

bool parseBaselineFields(
    const DeviceFields &fields,
    ExpectedNetworkConfig *config,
    std::string *error)
{
    ExpectedNetworkConfig parsed;
    if (!readRequiredField(fields, "device_id", &parsed.deviceId, error))
    {
        return false;
    }

    parsed.defaultRouteDev = readOptionalField(fields, "default_route_dev");
    parsed.defaultRouteVia = readOptionalField(fields, "default_route_via");
    if (parsed.defaultRouteDev.empty() != parsed.defaultRouteVia.empty() ||
        (!parsed.defaultRouteDev.empty() &&
         (!isValidValue(parsed.defaultRouteDev) ||
          !isValidValue(parsed.defaultRouteVia) ||
          !isValidIpv4Address(parsed.defaultRouteVia))))
    {
        setError(error, "invalid_baseline_default_route");
        return false;
    }

    size_t dnsCount = 0;
    size_t interfaceCount = 0;
    if (!readBoundedCount(
            fields,
            "dns_count",
            ExpectedNetworkConfig::kMaxDnsServers,
            &dnsCount,
            error) ||
        !readBoundedCount(
            fields,
            "interface_count",
            ExpectedNetworkConfig::kMaxInterfaces,
            &interfaceCount,
            error))
    {
        return false;
    }

    std::set<std::string> allowedFields;
    allowedFields.insert("device_id");
    allowedFields.insert("default_route_dev");
    allowedFields.insert("default_route_via");
    allowedFields.insert("dns_count");
    allowedFields.insert("interface_count");

    parsed.dnsServers.reserve(dnsCount);
    for (size_t index = 0; index < dnsCount; ++index)
    {
        const std::string field = indexedName("dns_", index);
        std::string dns;
        if (!readRequiredField(fields, field, &dns, error))
        {
            return false;
        }
        if (!BaselineLoader::validateDns(std::vector<std::string>(1, dns), error))
        {
            setError(error, "invalid_baseline_dns:" + field);
            return false;
        }
        parsed.dnsServers.push_back(dns);
        allowedFields.insert(field);
    }

    std::set<std::string> interfaceNames;
    parsed.interfaces.reserve(interfaceCount);
    for (size_t index = 0; index < interfaceCount; ++index)
    {
        ExpectedNetworkInterface interface;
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
            setError(error, "invalid_baseline_boolean:" + upField);
            return false;
        }

        const DeviceFields::const_iterator ipv4 = fields.find(ipv4Field);
        if (ipv4 != fields.end())
        {
            if (!isValidValue(ipv4->second) ||
                !isValidIpv4Address(ipv4->second))
            {
                setError(error, "invalid_baseline_interface_ipv4:" + ipv4Field);
                return false;
            }
            interface.hasIpv4 = true;
            interface.ipv4 = ipv4->second;
        }

        if (!interfaceNames.insert(interface.name).second)
        {
            setError(error, "duplicate_baseline_interface:" + interface.name);
            return false;
        }
        parsed.interfaces.push_back(interface);
        allowedFields.insert(nameField);
        allowedFields.insert(upField);
        allowedFields.insert(ipv4Field);
    }

    for (DeviceFields::const_reference field : fields)
    {
        if (allowedFields.find(field.first) == allowedFields.end())
        {
            setError(error, "unexpected_baseline_field:" + field.first);
            return false;
        }
    }

    *config = parsed;
    return true;
}

bool readBaselineFile(
    const std::string &path,
    ExpectedNetworkConfig *config,
    std::string *error)
{
    std::ifstream input(path.c_str(), std::ios::binary);
    if (!input.is_open())
    {
        setError(error, "baseline_file_open_failed:" + path);
        return false;
    }

    std::ostringstream contents;
    contents << input.rdbuf();
    if ((!input.good() && !input.eof()))
    {
        setError(error, "baseline_file_read_failed:" + path);
        return false;
    }
    const std::string body = contents.str();
    if (body.size() > kMaxBaselineFileSize)
    {
        setError(error, "baseline_file_too_large:" + path);
        return false;
    }

    DeviceFields fields;
    std::string parseError;
    if (!parseDeviceBody(body, &fields, &parseError) ||
        !parseBaselineFields(fields, config, &parseError))
    {
        setError(error, "baseline_file_invalid:" + path + ":" + parseError);
        return false;
    }
    return true;
}

} // namespace

bool BaselineLoader::loadDirectory(
    const std::string &directory,
    ExpectedNetworkConfigMap *configs,
    std::string *error)
{
    if (configs == nullptr)
    {
        setError(error, "baseline_output_is_null");
        return false;
    }
    configs->clear();
    if (error != nullptr)
    {
        error->clear();
    }

    struct stat directoryStatus;
    if (::stat(directory.c_str(), &directoryStatus) != 0)
    {
        if (errno == ENOENT)
        {
            setError(error, "baseline_directory_not_found:" + directory);
        }
        else
        {
            setError(
                error,
                "baseline_directory_stat_failed:" + directory + ":" +
                    ::strerror(errno));
        }
        return false;
    }
    if (!S_ISDIR(directoryStatus.st_mode))
    {
        setError(error, "baseline_path_is_not_directory:" + directory);
        return false;
    }

    DIR *dir = ::opendir(directory.c_str());
    if (dir == nullptr)
    {
        setError(
            error,
            "baseline_directory_open_failed:" + directory + ":" +
                ::strerror(errno));
        return false;
    }

    std::vector<std::string> filenames;
    int readDirectoryError = 0;
    while (true)
    {
        errno = 0;
        struct dirent *entry = ::readdir(dir);
        if (entry == nullptr)
        {
            readDirectoryError = errno;
            break;
        }
        const std::string name = entry->d_name;
        if (!hasConfSuffix(name))
        {
            continue;
        }
        const std::string path = joinPath(directory, name);
        struct stat fileStatus;
        if (::lstat(path.c_str(), &fileStatus) != 0)
        {
            const std::string reason = ::strerror(errno);
            ::closedir(dir);
            setError(error, "baseline_entry_stat_failed:" + path + ":" + reason);
            return false;
        }
        if (S_ISREG(fileStatus.st_mode))
        {
            filenames.push_back(name);
        }
    }
    ::closedir(dir);
    if (readDirectoryError != 0)
    {
        setError(
            error,
            "baseline_directory_read_failed:" + directory + ":" +
                ::strerror(readDirectoryError));
        return false;
    }

    std::sort(filenames.begin(), filenames.end());
    ExpectedNetworkConfigMap loaded;
    for (size_t index = 0; index < filenames.size(); ++index)
    {
        ExpectedNetworkConfig config;
        const std::string path = joinPath(directory, filenames[index]);
        if (!readBaselineFile(path, &config, error))
        {
            return false;
        }
        if (loaded.find(config.deviceId) != loaded.end())
        {
            setError(
                error,
                "duplicate_baseline_device_id:" + config.deviceId + ":" +
                    filenames[index]);
            return false;
        }
        loaded[config.deviceId] = config;
    }

    *configs = loaded;
    return true;
}

bool BaselineLoader::validateDns(const std::vector<std::string> &dns, std::string *error) {
    if (dns.size() > ExpectedNetworkConfig::kMaxDnsServers) {
        if (error) *error="DNS 列表最多允许 8 项";
        return false;
    }
    for (size_t i=0;i<dns.size();++i) {
        if (dns[i].find('\0') != std::string::npos || !isValidIpAddress(dns[i])) {
            if (error) *error="DNS 第 " + std::to_string(i+1) + " 项必须是合法 IPv4 或 IPv6 地址";
            return false;
        }
    }
    return true;
}
