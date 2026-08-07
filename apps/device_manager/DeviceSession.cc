#include "DeviceSession.h"

DeviceSession::DeviceSession(
    const TcpConnectionPtr &connection,
    const Timestamp &connectedAt)
    : connection_(connection)
    , registered_(false)
    , connectedAt_(connectedAt)
    , lastSeen_(connectedAt)
{
}

std::string DeviceSession::deviceId() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return deviceId_;
}

std::string DeviceSession::deviceType() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return deviceType_;
}

std::string DeviceSession::softwareVersion() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return softwareVersion_;
}

TcpConnectionPtr DeviceSession::connection() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return connection_;
}

bool DeviceSession::registered() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return registered_;
}

Timestamp DeviceSession::connectedAt() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return connectedAt_;
}

Timestamp DeviceSession::lastSeen() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return lastSeen_;
}

DeviceStatusSnapshot DeviceSession::latestStatus() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return latestStatus_;
}

DeviceConfigSnapshotState DeviceSession::latestConfigSnapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return latestConfigSnapshot_;
}

bool DeviceSession::expired(const Timestamp &now, int timeoutSeconds) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return registered_ &&
           timeoutSeconds > 0 &&
           now.secondsSinceEpoch() - lastSeen_.secondsSinceEpoch() >=
               timeoutSeconds;
}

void DeviceSession::completeRegistration(
    const std::string &deviceId,
    const std::string &deviceType,
    const std::string &softwareVersion)
{
    std::lock_guard<std::mutex> lock(mutex_);

    // 这三个字段和 registered_ 一起更新。该函数只在 Registry 成功确认
    // device_id 没有重复后调用，防止未注册连接被误认为在线设备。
    deviceId_ = deviceId;
    deviceType_ = deviceType;
    softwareVersion_ = softwareVersion;
    registered_ = true;
    lastSeen_ = Timestamp::now();
}

void DeviceSession::updateLastSeen(const Timestamp &seenAt)
{
    std::lock_guard<std::mutex> lock(mutex_);
    lastSeen_ = seenAt;
}

void DeviceSession::updateStatus(
    const StatusReportRequest &status,
    const Timestamp &reportedAt)
{
    std::lock_guard<std::mutex> lock(mutex_);
    latestStatus_.valid = true;
    latestStatus_.cpuUsage = status.cpuUsage;
    latestStatus_.memoryUsage = status.memoryUsage;
    latestStatus_.diskUsage = status.diskUsage;
    latestStatus_.temperature = status.temperature;
    latestStatus_.uptimeSeconds = status.uptimeSeconds;
    latestStatus_.reportedAt = reportedAt;
    lastSeen_ = reportedAt;
}

void DeviceSession::updateConfigSnapshot(
    const ConfigSnapshotRequest &snapshot,
    const Timestamp &receivedAt)
{
    std::lock_guard<std::mutex> lock(mutex_);
    latestConfigSnapshot_.valid = true;
    latestConfigSnapshot_.snapshot = snapshot;
    latestConfigSnapshot_.receivedAt = receivedAt;

    // 合法配置快照同样证明设备仍然活跃，因此刷新统一的 lastSeen。
    lastSeen_ = receivedAt;
}
