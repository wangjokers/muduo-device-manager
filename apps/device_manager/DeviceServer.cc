#include "DeviceServer.h"

#include "DeviceProtocol.h"
#include "DeviceSession.h"
#include "Logger.h"
#include "TcpConnection.h"

DeviceServer::DeviceServer(
    EventLoop *loop,
    const InetAddress &listenAddress,
    int ioThreads)
    : server_(loop, listenAddress, "DeviceServer", TcpServer::kReusePort)
    , codec_(
          std::bind(
              &DeviceServer::onFrame,
              this,
              std::placeholders::_1,
              std::placeholders::_2,
              std::placeholders::_3),
          std::bind(
              &DeviceServer::onFrameError,
              this,
              std::placeholders::_1,
              std::placeholders::_2))
    , receivedFrames_(0)
    , rejectedFrames_(0)
{
    // TcpServer 的 connection callback 在连接建立和断开时都会调用，
    // 通过 connection->connected() 区分当前是哪一种事件。
    server_.setConnectionCallback(
        std::bind(
            &DeviceServer::onConnection,
            this,
            std::placeholders::_1));

    // 网络库每次从 socket 读到字节后，先交给 Codec，而不是直接交给
    // DeviceServer::onFrame。Codec 只有拼出完整帧后才会调用 onFrame。
    server_.setMessageCallback(
        std::bind(
            &DeviceMessageCodec::onMessage,
            &codec_,
            std::placeholders::_1,
            std::placeholders::_2,
            std::placeholders::_3));
    server_.setThreadNum(ioThreads);
}

void DeviceServer::start()
{
    server_.start();
}

void DeviceServer::onConnection(const TcpConnectionPtr &connection)
{
    if (connection->connected())
    {
        // 建连时先创建"未注册 Session"。此时在线设备数仍不会增加；
        // 必须收到合法 register，并成功加入 registry_ 后才算设备在线。
        const std::shared_ptr<DeviceSession> session(
            new DeviceSession(connection, Timestamp::now()));
        {
            // 锁只保护 map 的增删查，日志和其他业务不放在锁内，
            // 尽量缩短临界区，减少多个 IO 线程互相等待。
            std::lock_guard<std::mutex> lock(sessionsMutex_);
            sessionsByConnection_[connection->name()] = session;
        }
        LOG_INFO(
            "device_connection_up connection=%s peer=%s online_devices=%zu",
            connection->name().c_str(),
            connection->peerAddress().toIpPort().c_str(),
            registry_.size());
        return;
    }

    std::shared_ptr<DeviceSession> session;
    {
        // 断开时先从"连接会话表"取出并删除 Session。
        // 局部 shared_ptr session 暂时保活对象，供锁外继续做 Registry 清理。
        std::lock_guard<std::mutex> lock(sessionsMutex_);
        SessionMap::iterator it =
            sessionsByConnection_.find(connection->name());
        if (it != sessionsByConnection_.end())
        {
            session = it->second;
            sessionsByConnection_.erase(it);
        }
    }

    bool removed = false;
    std::string deviceId = "unregistered";
    if (session && session->registered())
    {
        // 未完成注册的连接不在 Registry 中，无需删除。
        // Registry::remove 还会核对 connection，避免误删同 ID 的其他连接。
        deviceId = session->deviceId();
        removed = registry_.remove(deviceId, connection);
    }

    LOG_INFO(
        "device_connection_down connection=%s device_id=%s registry_removed=%s "
        "online_devices=%zu received_frames=%llu rejected_frames=%llu",
        connection->name().c_str(),
        deviceId.c_str(),
        removed ? "true" : "false",
        registry_.size(),
        static_cast<unsigned long long>(receivedFrames_.load()),
        static_cast<unsigned long long>(rejectedFrames_.load()));
}

void DeviceServer::onFrame(
    const TcpConnectionPtr &connection,
    const std::string &body,
    Timestamp)
{
    // fetch_add 是原子自增，多 IO 线程同时执行也不会产生数据竞争。
    receivedFrames_.fetch_add(1);
    const std::shared_ptr<DeviceSession> session =
        findSession(connection);
    if (!session)
    {
        rejectedFrames_.fetch_add(1);
        sendError(connection, "session_not_found", "connection session is missing");
        return;
    }

    DeviceFields fields;
    std::string error;
    if (!parseDeviceBody(body, &fields, &error))
    {
        rejectedFrames_.fetch_add(1);
        sendError(connection, "invalid_body", error);
        return;
    }

    const DeviceFields::const_iterator type = fields.find("type");
    if (type == fields.end())
    {
        rejectedFrames_.fetch_add(1);
        sendError(connection, "missing_type", "message type is required");
    }
    else if (type->second == "register")
    {
        // onFrame 负责按 type 分发，注册细节放在 handleRegister 中。
        handleRegister(connection, session, body);
    }
    else
    {
        rejectedFrames_.fetch_add(1);
        LOG_ERROR(
            "unknown_message_type connection=%s type=%s",
            connection->name().c_str(),
            type->second.c_str());
        sendError(
            connection,
            "unknown_message_type",
            "unsupported message type: " + type->second);
    }
}

void DeviceServer::onFrameError(
    const TcpConnectionPtr &connection,
    uint32_t bodyLength)
{
    rejectedFrames_.fetch_add(1);
    LOG_ERROR(
        "invalid_frame_length connection=%s peer=%s body_length=%u max=%u",
        connection->name().c_str(),
        connection->peerAddress().toIpPort().c_str(),
        bodyLength,
        codec_.maxBodyLength());
}

void DeviceServer::handleRegister(
    const TcpConnectionPtr &connection,
    const std::shared_ptr<DeviceSession> &session,
    const std::string &body)
{
    // 同一条 TCP 连接只允许注册一次。即使第二条 register 使用另一个 ID，
    // 也不能让一个 connection 在 Registry 中代表多个设备。
    if (session->registered())
    {
        rejectedFrames_.fetch_add(1);
        codec_.send(
            connection,
            buildRegisterAck(
                "rejected",
                session->deviceId(),
                registry_.size(),
                "connection_already_registered"));
        return;
    }

    DeviceFields fields;
    std::string error;
    RegisterRequest request;
    if (!parseDeviceBody(body, &fields, &error) ||
        !parseRegisterRequest(fields, &request, &error))
    {
        rejectedFrames_.fetch_add(1);
        codec_.send(
            connection,
            buildRegisterAck(
                "rejected",
                request.deviceId.empty() ? "unknown" : request.deviceId,
                registry_.size(),
                error));
        return;
    }

    if (!registry_.add(
            session,
            request.deviceId,
            request.deviceType,
            request.softwareVersion))
    {
        // add 在同一把锁内完成"检查是否存在 + 插入"，因此两个 IO 线程
        // 同时注册相同 ID 时，也只会有一个成功。
        rejectedFrames_.fetch_add(1);
        codec_.send(
            connection,
            buildRegisterAck(
                "rejected",
                request.deviceId,
                registry_.size(),
                "duplicate_device_id"));
        LOG_ERROR(
            "device_register_rejected device_id=%s reason=duplicate_device_id "
            "online_devices=%zu",
            request.deviceId.c_str(),
            registry_.size());
        connection->shutdown();
        return;
    }

    // 注册成功后再读取在线数，并把结果放进 ACK，便于 Agent 和日志观察。
    const size_t onlineDevices = registry_.size();
    codec_.send(
        connection,
        buildRegisterAck(
            "ok",
            request.deviceId,
            onlineDevices));
    LOG_INFO(
        "device_registered device_id=%s device_type=%s software_version=%s "
        "online_devices=%zu",
        request.deviceId.c_str(),
        request.deviceType.c_str(),
        request.softwareVersion.c_str(),
        onlineDevices);
}

std::shared_ptr<DeviceSession> DeviceServer::findSession(
    const TcpConnectionPtr &connection) const
{
    // 返回 shared_ptr 副本后，即使 map 随后删除该元素，本次业务处理期间
    // DeviceSession 仍然存活，不会出现悬空指针。
    std::lock_guard<std::mutex> lock(sessionsMutex_);
    SessionMap::const_iterator it =
        sessionsByConnection_.find(connection->name());
    return it == sessionsByConnection_.end()
        ? std::shared_ptr<DeviceSession>()
        : it->second;
}

void DeviceServer::sendError(
    const TcpConnectionPtr &connection,
    const std::string &code,
    const std::string &message)
{
    codec_.send(connection, buildErrorResponse(code, message));
}
