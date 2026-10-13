#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "ManagementState.h"
#include "DeviceMessageCodec.h"
#include "DeviceProtocol.h"
#include "DeviceRegistry.h"
#include "ExpectedNetworkConfig.h"
#include "TimerId.h"
#include "TcpServer.h"
#include "noncopyable.h"

class DeviceSession;

class DeviceServer : noncopyable
{
public:
    DeviceServer(
        EventLoop *loop,
        const InetAddress &listenAddress,
        int ioThreads,
        int heartbeatTimeoutSeconds = 0,
        int heartbeatScanSeconds = 1,
        const ExpectedNetworkConfigMap &expectedConfigs =
            ExpectedNetworkConfigMap(),
        bool baselineDiagnosticsEnabled = false);
    ~DeviceServer();

    void start();
    ManagementState &managementState() { return management_; }

private:
    // 这是"所有 TCP 连接的会话表"，键使用 TcpConnection 的唯一 name。
    // 它与 registry_ 不同：新连接尚未注册时也会先存在于这里。
    using SessionMap =
        std::unordered_map<std::string, std::shared_ptr<DeviceSession>>;

    void onConnection(const TcpConnectionPtr &connection);
    void onFrame(
        const TcpConnectionPtr &connection,
        const std::string &body,
        Timestamp receiveTime);
    void onFrameError(
        const TcpConnectionPtr &connection,
        uint32_t bodyLength);
    void handleRegister(
        const TcpConnectionPtr &connection,
        const std::shared_ptr<DeviceSession> &session,
        const std::string &body);
    void handleHeartbeat(
        const TcpConnectionPtr &connection,
        const std::shared_ptr<DeviceSession> &session,
        const DeviceFields &fields,
        Timestamp receiveTime);
    void handleStatusReport(
        const TcpConnectionPtr &connection,
        const std::shared_ptr<DeviceSession> &session,
        const DeviceFields &fields,
        Timestamp receiveTime);
    void handleConfigSnapshot(
        const TcpConnectionPtr &connection,
        const std::shared_ptr<DeviceSession> &session,
        const DeviceFields &fields,
        Timestamp receiveTime);
    std::shared_ptr<DeviceSession> findSession(
        const TcpConnectionPtr &connection) const;
    void sendError(
        const TcpConnectionPtr &connection,
        const std::string &code,
        const std::string &message);
    void startTimeoutScanner();
    void stopTimeoutScanner();
    void checkHeartbeatTimeouts();

    EventLoop *loop_;
    TcpServer server_;//网络库提供的服务器
    DeviceMessageCodec codec_;//我写的协议拆帧器

    // registry_ 只保存注册成功、业务意义上在线的设备。
    DeviceRegistry registry_;

    // 显式区分“未传 --baseline-dir”和“启用了 baseline 但目录为空”。
    // 基线与展示快照由 ManagementState 的互斥锁统一保护。
    bool baselineDiagnosticsEnabled_;
    ManagementState management_;

    // sessionsByConnection_ 会被多个 IO 线程的连接回调访问，需要单独加锁。
    mutable std::mutex sessionsMutex_;
    SessionMap sessionsByConnection_;

    // 多 IO 线程都会更新计数，因此使用 atomic 避免普通整数的数据竞争。
    std::atomic<uint64_t> receivedFrames_;
    std::atomic<uint64_t> rejectedFrames_;
    int heartbeatTimeoutSeconds_;
    int heartbeatScanSeconds_;
    bool timeoutScannerStarted_;
    TimerId timeoutScannerTimerId_;
};
