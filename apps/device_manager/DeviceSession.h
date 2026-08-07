#pragma once

#include <mutex>
#include <string>

#include "Callbacks.h"
#include "ConfigSnapshot.h"
#include "DeviceProtocol.h"
#include "Timestamp.h"
#include "noncopyable.h"

struct DeviceStatusSnapshot
{
    bool valid;
    double cpuUsage;
    double memoryUsage;
    double diskUsage;
    double temperature;
    uint64_t uptimeSeconds;
    Timestamp reportedAt;

    DeviceStatusSnapshot()
        : valid(false)
        , cpuUsage(0.0)
        , memoryUsage(0.0)
        , diskUsage(0.0)
        , temperature(0.0)
        , uptimeSeconds(0)
    {
    }
};

struct DeviceConfigSnapshotState
{
    bool valid;
    ConfigSnapshotRequest snapshot;
    Timestamp receivedAt;

    DeviceConfigSnapshotState()
        : valid(false)
    {
    }
};

class DeviceSession : noncopyable
{
public:
    DeviceSession(
        const TcpConnectionPtr &connection,
        const Timestamp &connectedAt);

    std::string deviceId() const;
    std::string deviceType() const;
    std::string softwareVersion() const;
    TcpConnectionPtr connection() const;
    bool registered() const;
    Timestamp connectedAt() const;
    Timestamp lastSeen() const;
    DeviceStatusSnapshot latestStatus() const;
    DeviceConfigSnapshotState latestConfigSnapshot() const;
    bool expired(const Timestamp &now, int timeoutSeconds) const;

    void completeRegistration(
        const std::string &deviceId,
        const std::string &deviceType,
        const std::string &softwareVersion);
    void updateLastSeen(const Timestamp &seenAt);
    void updateStatus(
        const StatusReportRequest &status,
        const Timestamp &reportedAt);
    void updateConfigSnapshot(
        const ConfigSnapshotRequest &snapshot,
        const Timestamp &receivedAt);

private:
    // TCP 连接刚建立时只有 connection_ 和 connectedAt_ 有值。
    // deviceId_ 等字段要等 register 校验成功后才写入。
    std::string deviceId_;
    std::string deviceType_;
    std::string softwareVersion_;

    // TcpConnectionPtr 是 shared_ptr<TcpConnection>。Session 持有它可避免
    // 业务仍在使用连接时 TcpConnection 已经被释放，造成悬空指针。
    TcpConnectionPtr connection_;

    // "TCP 已连接" 不等于 "设备在线"。只有注册成功才会变为 true，
    // 并允许 Session 进入 DeviceRegistry。
    mutable std::mutex mutex_;
    bool registered_;
    Timestamp connectedAt_;
    Timestamp lastSeen_;
    DeviceStatusSnapshot latestStatus_;
    DeviceConfigSnapshotState latestConfigSnapshot_;
};
