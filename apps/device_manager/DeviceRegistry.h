#pragma once

#include <memory>
#include <mutex>
#include <stdint.h>
#include <string>
#include <unordered_map>
#include <vector>

#include "Callbacks.h"
#include "Timestamp.h"
#include "noncopyable.h"

class DeviceSession;

struct DeviceSummary
{
    std::string deviceId;
    std::string deviceType;
    std::string softwareVersion;
    std::string peerAddress;
    std::string connectedAt;
    std::string lastSeen;
    bool hasStatus;
    double cpuUsage;
    double memoryUsage;
    double diskUsage;
    double temperature;
    uint64_t uptimeSeconds;
    std::string reportedAt;

    DeviceSummary()
        : hasStatus(false)
        , cpuUsage(0.0)
        , memoryUsage(0.0)
        , diskUsage(0.0)
        , temperature(0.0)
        , uptimeSeconds(0)
    {
    }
};

class DeviceRegistry : noncopyable
{
public:
    bool add(
        const std::shared_ptr<DeviceSession> &session,
        const std::string &deviceId,
        const std::string &deviceType,
        const std::string &softwareVersion);
    bool remove(
        const std::string &deviceId,
        const TcpConnectionPtr &connection);
    std::shared_ptr<DeviceSession> find(const std::string &deviceId) const;
    size_t size() const;
    std::vector<DeviceSummary> summaries() const;
    std::vector<std::shared_ptr<DeviceSession>> expiredSessions(
        const Timestamp &now,
        int timeoutSeconds) const;

private:
    // Registry 是业务意义上的在线设备表：
    //   device_id -> 已完成注册的 DeviceSession
    // 未注册的 TCP 连接不会放入这里。
    using SessionMap =
        std::unordered_map<std::string, std::shared_ptr<DeviceSession>>;

    // TcpServer 可以有多个 IO 线程，不同线程可能同时注册或断开设备。
    // unordered_map 本身不是线程安全的，因此所有访问都由此 mutex_ 保护。
    // mutable 允许 size/find 这类 const 函数仍然加锁，但不改变业务数据。
    mutable std::mutex mutex_;
    SessionMap sessions_;
};
