#pragma once

#include <stdint.h>

#include <string>
#include <vector>

// config_snapshot 的纯业务数据模型，不负责 TCP 分帧，也不负责 key=value
// 序列化。后续 Agent 采集、服务端会话保存和配置差异检测都复用这组结构。
struct NetworkInterfaceSnapshot
{
    std::string name;
    bool up;
    std::string ipv4;

    NetworkInterfaceSnapshot()
        : up(false)
    {
    }
};

struct NetworkNeighborSnapshot
{
    std::string ipAddress;
    std::string macAddress;
    std::string interfaceName;
    std::string state;
};

struct ConfigSnapshotRequest
{
    // 数量上限既约束协议复杂度，也避免恶意 count 让服务端进行过量循环。
    enum
    {
        kMaxDnsServers = 8,
        kMaxInterfaces = 64,
        kMaxNeighbors = 256,
        kMaxFieldValueLength = 1024
    };

    std::string deviceId;
    std::string hostname;
    uint64_t collectedAtEpochSeconds;
    std::string defaultRouteDev;
    std::string defaultRouteVia;
    std::vector<std::string> dnsServers;
    std::vector<NetworkInterfaceSnapshot> interfaces;
    std::vector<NetworkNeighborSnapshot> neighbors;

    ConfigSnapshotRequest()
        : collectedAtEpochSeconds(0)
    {
    }
};
