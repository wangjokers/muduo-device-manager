#include "DeviceRegistry.h"

#include "DeviceSession.h"
#include "TcpConnection.h"

bool DeviceRegistry::add(
    const std::shared_ptr<DeviceSession> &session,
    const std::string &deviceId,
    const std::string &deviceType,
    const std::string &softwareVersion)
{
    // lock_guard 构造时自动加锁，离开当前函数作用域时自动解锁。
    // 即使中途 return，也不会忘记释放 mutex。
    std::lock_guard<std::mutex> lock(mutex_);

    // 重复 ID 必须拒绝，不能用 sessions_[deviceId] 直接覆盖原设备。
    if (sessions_.find(deviceId) != sessions_.end())
    {
        return false;
    }

    // 只有确认 ID 唯一后，才把 Session 标为已注册并加入在线表。
    session->completeRegistration(deviceId, deviceType, softwareVersion);
    sessions_[deviceId] = session;
    return true;
}

bool DeviceRegistry::remove(
    const std::string &deviceId,
    const TcpConnectionPtr &connection)
{
    std::lock_guard<std::mutex> lock(mutex_);
    SessionMap::iterator it = sessions_.find(deviceId);

    // 不能只按 device_id 删除。假设旧连接的断开回调延迟到达，而同 ID
    // 已经对应另一条连接，只按 ID 会误删新会话。因此还要比较连接对象地址。
    // shared_ptr::get() 返回其管理的原始指针，这里只用于比较身份，不负责释放。
    if (it == sessions_.end() ||
        it->second->connection().get() != connection.get())
    {
        return false;
    }
    sessions_.erase(it);
    return true;
}

std::shared_ptr<DeviceSession> DeviceRegistry::find(
    const std::string &deviceId) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    SessionMap::const_iterator it = sessions_.find(deviceId);
    return it == sessions_.end() ? std::shared_ptr<DeviceSession>() : it->second;
}

size_t DeviceRegistry::size() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return sessions_.size();
}

std::vector<DeviceSummary> DeviceRegistry::summaries() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<DeviceSummary> result;
    result.reserve(sessions_.size());
    for (SessionMap::const_reference item : sessions_)
    {
        DeviceSummary summary;
        summary.deviceId = item.second->deviceId();
        summary.deviceType = item.second->deviceType();
        summary.softwareVersion = item.second->softwareVersion();
        summary.peerAddress =
            item.second->connection()->peerAddress().toIpPort();
        summary.connectedAt = item.second->connectedAt().toString();
        summary.lastSeen = item.second->lastSeen().toString();
        const DeviceStatusSnapshot status = item.second->latestStatus();
        summary.hasStatus = status.valid;
        if (status.valid)
        {
            summary.cpuUsage = status.cpuUsage;
            summary.memoryUsage = status.memoryUsage;
            summary.diskUsage = status.diskUsage;
            summary.temperature = status.temperature;
            summary.uptimeSeconds = status.uptimeSeconds;
            summary.reportedAt = status.reportedAt.toString();
        }
        result.push_back(summary);
    }
    return result;
}

std::vector<std::shared_ptr<DeviceSession>> DeviceRegistry::expiredSessions(
    const Timestamp &now,
    int timeoutSeconds) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::shared_ptr<DeviceSession>> result;
    for (SessionMap::const_reference item : sessions_)
    {
        if (item.second->expired(now, timeoutSeconds))
        {
            result.push_back(item.second);
        }
    }
    return result;
}
