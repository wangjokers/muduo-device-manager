#pragma once

#include <string>

#include "Callbacks.h"
#include "Timestamp.h"
#include "noncopyable.h"

class DeviceSession : noncopyable
{
public:
    DeviceSession(
        const TcpConnectionPtr &connection,
        const Timestamp &connectedAt);

    const std::string &deviceId() const { return deviceId_; }
    const std::string &deviceType() const { return deviceType_; }
    const std::string &softwareVersion() const { return softwareVersion_; }
    const TcpConnectionPtr &connection() const { return connection_; }
    bool registered() const { return registered_; }
    const Timestamp &connectedAt() const { return connectedAt_; }

    void completeRegistration(
        const std::string &deviceId,
        const std::string &deviceType,
        const std::string &softwareVersion);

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
    bool registered_;
    Timestamp connectedAt_;
};
