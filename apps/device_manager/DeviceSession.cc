#include "DeviceSession.h"

DeviceSession::DeviceSession(
    const TcpConnectionPtr &connection,
    const Timestamp &connectedAt)
    : connection_(connection)
    , registered_(false)
    , connectedAt_(connectedAt)
{
}

void DeviceSession::completeRegistration(
    const std::string &deviceId,
    const std::string &deviceType,
    const std::string &softwareVersion)
{
    // 这三个字段和 registered_ 一起更新。该函数只在 Registry 成功确认
    // device_id 没有重复后调用，防止未注册连接被误认为在线设备。
    deviceId_ = deviceId;
    deviceType_ = deviceType;
    softwareVersion_ = softwareVersion;
    registered_ = true;
}
