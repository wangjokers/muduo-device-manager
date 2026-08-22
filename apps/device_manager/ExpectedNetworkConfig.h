#pragma once

#include <map>
#include <string>
#include <vector>

#include "ConfigSnapshot.h"

struct ExpectedNetworkInterface
{
    std::string name;
    bool up;
    bool hasIpv4;
    std::string ipv4;

    ExpectedNetworkInterface()
        : up(false)
        , hasIpv4(false)
    {
    }
};

struct ExpectedNetworkConfig
{
    enum
    {
        kMaxDnsServers = ConfigSnapshotRequest::kMaxDnsServers,
        kMaxInterfaces = ConfigSnapshotRequest::kMaxInterfaces,
        kMaxFieldValueLength = ConfigSnapshotRequest::kMaxFieldValueLength
    };

    std::string deviceId;
    std::string defaultRouteDev;
    std::string defaultRouteVia;
    std::vector<std::string> dnsServers;
    std::vector<ExpectedNetworkInterface> interfaces;
};

using ExpectedNetworkConfigMap =
    std::map<std::string, ExpectedNetworkConfig>;
