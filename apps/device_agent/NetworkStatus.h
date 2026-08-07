#pragma once

#include <stddef.h>
#include <stdint.h>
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

struct NetworkNeighborStatus
{
    std::string ipAddress;
    std::string macAddress;
    std::string interfaceName;
    std::string state;
};

struct NetworkStatus
{
    std::string hostname;
    std::string defaultRouteDev;
    std::string defaultRouteVia;
    std::vector<std::string> dnsServers;
    std::vector<NetworkInterfaceStatus> interfaces;
    std::vector<NetworkNeighborStatus> neighbors;
    uint64_t collectedAtEpochSeconds;
    std::string snapshotTime;

    NetworkStatus()
        : collectedAtEpochSeconds(0)
    {
    }
};

bool parseDefaultRoute(
    const std::string &content,
    std::string *defaultRouteDev,
    std::string *defaultRouteVia);
std::vector<std::string> parseDnsServers(
    const std::string &content,
    size_t maxServers);
std::vector<NetworkNeighborStatus> parseArpNeighbors(
    const std::string &content,
    size_t maxNeighbors);
std::string formatSnapshotTime(time_t now);

NetworkStatus collectNetworkStatus();
