#pragma once

#include <stddef.h>
#include <time.h>

#include <string>
#include <vector>

struct NetworkInterfaceStatus
{
    std::string name;
    bool up;
    std::string ipv4;

    NetworkInterfaceStatus()
        : up(false)
    {
    }
};

struct NetworkStatus
{
    std::string hostname;
    std::string defaultRouteDev;
    std::string defaultRouteVia;
    std::vector<std::string> dnsServers;
    std::vector<NetworkInterfaceStatus> interfaces;
    std::string snapshotTime;
};

bool parseDefaultRoute(
    const std::string &content,
    std::string *defaultRouteDev,
    std::string *defaultRouteVia);
std::vector<std::string> parseDnsServers(
    const std::string &content,
    size_t maxServers);
std::string formatSnapshotTime(time_t now);

NetworkStatus collectNetworkStatus();
