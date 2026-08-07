#include "NetworkStatus.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>

#include <stdint.h>

#include <algorithm>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>

namespace
{

const size_t kMaxDnsServers = 2;
const size_t kMaxNeighbors = 256;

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

std::string readHostname()
{
    char buffer[256];
    if (::gethostname(buffer, sizeof(buffer)) != 0)
    {
        return "unknown";
    }
    buffer[sizeof(buffer) - 1] = '\0';
    return buffer[0] == '\0' ? "unknown" : std::string(buffer);
}

bool parseHexUint32(const std::string &value, uint32_t *parsed)
{
    if (value.empty() || parsed == nullptr)
    {
        return false;
    }

    std::istringstream input(value);
    uint32_t result = 0;
    input >> std::hex >> result;
    if (!input || !input.eof())
    {
        return false;
    }

    *parsed = result;
    return true;
}

std::string procRouteHexToIpv4(const std::string &value)
{
    uint32_t raw = 0;
    if (!parseHexUint32(value, &raw))
    {
        return "0.0.0.0";
    }

    std::ostringstream out;
    out << (raw & 0xff) << "."
        << ((raw >> 8) & 0xff) << "."
        << ((raw >> 16) & 0xff) << "."
        << ((raw >> 24) & 0xff);
    return out.str();
}

bool isCommentOrEmpty(const std::string &line)
{
    for (size_t index = 0; index < line.size(); ++index)
    {
        const char ch = line[index];
        if (ch == ' ' || ch == '\t' || ch == '\r')
        {
            continue;
        }
        return ch == '#' || ch == ';';
    }
    return true;
}

std::vector<NetworkInterfaceStatus> collectInterfaces(
    const std::string &preferredName)
{
    std::map<std::string, NetworkInterfaceStatus> byName;
    struct ifaddrs *addresses = nullptr;
    if (::getifaddrs(&addresses) != 0)
    {
        return std::vector<NetworkInterfaceStatus>();
    }

    for (struct ifaddrs *it = addresses; it != nullptr; it = it->ifa_next)
    {
        if (it->ifa_name == nullptr ||
            it->ifa_addr == nullptr ||
            it->ifa_addr->sa_family != AF_INET)
        {
            continue;
        }

        char addressBuffer[INET_ADDRSTRLEN];
        const sockaddr_in *addr =
            reinterpret_cast<const sockaddr_in *>(it->ifa_addr);
        if (::inet_ntop(
                AF_INET,
                &addr->sin_addr,
                addressBuffer,
                sizeof(addressBuffer)) == nullptr)
        {
            continue;
        }

        NetworkInterfaceStatus &status = byName[it->ifa_name];
        status.name = it->ifa_name;
        status.up = (it->ifa_flags & IFF_UP) != 0;
        if (status.ipv4.empty())
        {
            status.ipv4 = addressBuffer;
        }
    }

    ::freeifaddrs(addresses);

    std::vector<NetworkInterfaceStatus> interfaces;
    for (std::map<std::string, NetworkInterfaceStatus>::const_iterator it =
             byName.begin();
         it != byName.end();
         ++it)
    {
        interfaces.push_back(it->second);
    }

    std::stable_sort(
        interfaces.begin(),
        interfaces.end(),
        [&preferredName](
            const NetworkInterfaceStatus &left,
            const NetworkInterfaceStatus &right) {
            if (!preferredName.empty())
            {
                const bool leftPreferred = left.name == preferredName;
                const bool rightPreferred = right.name == preferredName;
                if (leftPreferred != rightPreferred)
                {
                    return leftPreferred;
                }
            }

            const bool leftLoopback = left.name == "lo";
            const bool rightLoopback = right.name == "lo";
            if (leftLoopback != rightLoopback)
            {
                return !leftLoopback;
            }
            return left.name < right.name;
        });
    return interfaces;
}

} // namespace

bool parseDefaultRoute(
    const std::string &content,
    std::string *defaultRouteDev,
    std::string *defaultRouteVia)
{
    if (defaultRouteDev == nullptr || defaultRouteVia == nullptr)
    {
        return false;
    }

    std::istringstream input(content);
    std::string line;
    while (std::getline(input, line))
    {
        std::istringstream row(line);
        std::string iface;
        std::string destination;
        std::string gateway;
        row >> iface >> destination >> gateway;
        if (!row || iface == "Iface")
        {
            continue;
        }
        if (destination == "00000000")
        {
            *defaultRouteDev = iface;
            *defaultRouteVia = procRouteHexToIpv4(gateway);
            return true;
        }
    }
    return false;
}

std::vector<std::string> parseDnsServers(
    const std::string &content,
    size_t maxServers)
{
    std::vector<std::string> servers;
    std::istringstream input(content);
    std::string line;
    while (servers.size() < maxServers && std::getline(input, line))
    {
        if (isCommentOrEmpty(line))
        {
            continue;
        }

        std::istringstream row(line);
        std::string key;
        std::string value;
        row >> key >> value;
        if (key == "nameserver" && !value.empty())
        {
            servers.push_back(value);
        }
    }
    return servers;
}

std::vector<NetworkNeighborStatus> parseArpNeighbors(
    const std::string &content,
    size_t maxNeighbors)
{
    std::vector<NetworkNeighborStatus> neighbors;
    std::istringstream input(content);
    std::string line;
    while (neighbors.size() < maxNeighbors && std::getline(input, line))
    {
        std::istringstream row(line);
        std::string ipAddress;
        std::string hardwareType;
        std::string flagsText;
        std::string macAddress;
        std::string mask;
        std::string interfaceName;
        row >> ipAddress >> hardwareType >> flagsText >>
            macAddress >> mask >> interfaceName;
        if (!row || ipAddress == "IP")
        {
            continue;
        }

        uint32_t flags = 0;
        if (!parseHexUint32(flagsText, &flags))
        {
            continue;
        }

        NetworkNeighborStatus neighbor;
        neighbor.ipAddress = ipAddress;
        neighbor.macAddress = macAddress;
        neighbor.interfaceName = interfaceName;
        // /proc/net/arp 的 0x2 表示条目已经完成地址解析；它不是
        // rtnetlink 的 NUD_REACHABLE，因此这里使用 complete/incomplete。
        neighbor.state = (flags & 0x2U) != 0 ? "complete" : "incomplete";
        neighbors.push_back(neighbor);
    }
    return neighbors;
}

std::string formatSnapshotTime(time_t now)
{
    struct tm localTime;
    if (::localtime_r(&now, &localTime) == nullptr)
    {
        return "1970-01-01 00:00:00";
    }

    char buffer[32];
    if (::strftime(
            buffer,
            sizeof(buffer),
            "%Y-%m-%d %H:%M:%S",
            &localTime) == 0)
    {
        return "1970-01-01 00:00:00";
    }
    return buffer;
}

NetworkStatus collectNetworkStatus()
{
    NetworkStatus status;
    const time_t now = ::time(nullptr);
    status.hostname = readHostname();//调用本机的hostname

    std::string routeContent;//读取内核 路由表
    if (!readWholeFile("/proc/net/route", &routeContent) ||     
        !parseDefaultRoute(
            routeContent,
            &status.defaultRouteDev,
            &status.defaultRouteVia))
    {
        // 没有默认路由时两个字段同时留空，避免把 "unknown" 当作真实配置。
        status.defaultRouteDev.clear();
        status.defaultRouteVia.clear();
    }

    std::string resolvConf;
    if (readWholeFile("/etc/resolv.conf", &resolvConf))
    {
        status.dnsServers = parseDnsServers(resolvConf, kMaxDnsServers);//采集DNS服务器
    }

    status.interfaces = collectInterfaces(status.defaultRouteDev);//采集 所有的网络接口

    std::string arpContent;
    if (readWholeFile("/proc/net/arp", &arpContent))
    {
        status.neighbors = parseArpNeighbors(arpContent, kMaxNeighbors);
    }

    status.collectedAtEpochSeconds =
        now > 0 ? static_cast<uint64_t>(now) : 0;
    status.snapshotTime = formatSnapshotTime(now);//生成快照时间戳
    return status;
}
