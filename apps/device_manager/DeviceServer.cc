#include "DeviceServer.h"

#include "ConfigDiffEngine.h"
#include "ConfigSnapshotProtocol.h"
#include "DeviceProtocol.h"
#include "DeviceSession.h"
#include "EventLoop.h"
#include "Logger.h"
#include "TcpConnection.h"

DeviceServer::DeviceServer(
    EventLoop *loop,
    const InetAddress &listenAddress,
    int ioThreads,
    int heartbeatTimeoutSeconds,
    int heartbeatScanSeconds,
    const ExpectedNetworkConfigMap &expectedConfigs,
    bool baselineDiagnosticsEnabled)
    : loop_(loop)
    , server_(loop, listenAddress, "DeviceServer", TcpServer::kReusePort)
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
              std::placeholders::_2))//创建 codec_ 时，告诉 Codec：解析出完整真实调用on frame，不完整真实调用on frame error。
    , baselineDiagnosticsEnabled_(baselineDiagnosticsEnabled)
    , management_(expectedConfigs)
    , receivedFrames_(0)
    , rejectedFrames_(0)
    , heartbeatTimeoutSeconds_(heartbeatTimeoutSeconds)
    , heartbeatScanSeconds_(heartbeatScanSeconds < 1 ? 1 : heartbeatScanSeconds)
    , timeoutScannerStarted_(false)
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
    startTimeoutScanner();
    server_.start();
}

DeviceServer::~DeviceServer()
{
    stopTimeoutScanner();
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
        // Publish offline before freeing the ID for a new registration.
        management_.disconnected(deviceId, connection->name());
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
    Timestamp receiveTime)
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
    else if (type->second == "heartbeat")
    {
        // heartbeat 只更新会话活跃时间，不改变设备注册身份。
        handleHeartbeat(connection, session, fields, receiveTime);
    }
    else if (type->second == "status_report")
    {
        // status_report 更新设备最新运行状态，也代表设备仍然活跃。
        handleStatusReport(connection, session, fields, receiveTime);
    }
    else if (type->second == "config_snapshot")
    {
        // config_snapshot 保存设备当前网络实配，也代表设备仍然活跃。
        handleConfigSnapshot(connection, session, fields, receiveTime);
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

    management_.registered(request.deviceId, connection->name());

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

void DeviceServer::handleHeartbeat(
    const TcpConnectionPtr &connection,
    const std::shared_ptr<DeviceSession> &session,
    const DeviceFields &fields,
    Timestamp receiveTime)
{
    if (!session->registered())//1. 未注册的连接不允许发送 heartbeat，2. 只有注册成功的设备才会在 Registry 中，才能被管理和监控。
    {
        rejectedFrames_.fetch_add(1);
        sendError(
            connection,
            "unregistered_device",
            "heartbeat requires successful registration");
        return;
    }

    HeartbeatRequest request;
    std::string error;
    if (!parseHeartbeatRequest(fields, &request, &error))//2. 解析 heartbeat 请求
    {
        rejectedFrames_.fetch_add(1);
        sendError(connection, "invalid_heartbeat", error);
        return;
    }

    if (request.deviceId != session->deviceId())//3. 设备 ID 一致性检验，防止恶意或误操作的设备冒充其他设备发送 heartbeat。
    {
        rejectedFrames_.fetch_add(1);
        sendError(
            connection,
            "heartbeat_device_mismatch",
            "heartbeat device_id does not match registered session");
        return;
    }

    session->updateLastSeen(receiveTime);//4. 更新会话的最后活跃时间戳，表示设备仍然在线。
    management_.heartbeat(request.deviceId, connection->name(), receiveTime);//5. 通知管理状态，记录设备的心跳信息，便于监控和统计。
    codec_.send(//6. 构造 heartbeat_ack 报文并发送给设备，确认收到心跳。
        connection,
        buildHeartbeatAck(request.deviceId, Timestamp::now().toString()));
    LOG_INFO(
        "device_heartbeat device_id=%s connection=%s last_seen=%s",
        request.deviceId.c_str(),
        connection->name().c_str(),
        session->lastSeen().toString().c_str());
}

void DeviceServer::handleStatusReport(
    const TcpConnectionPtr &connection,
    const std::shared_ptr<DeviceSession> &session,
    const DeviceFields &fields,
    Timestamp receiveTime)
{
    if (!session->registered())
    {
        rejectedFrames_.fetch_add(1);
        sendError(
            connection,
            "unregistered_device",
            "status_report requires successful registration");
        return;
    }

    StatusReportRequest request;
    std::string error;
    if (!parseStatusReportRequest(fields, &request, &error))
    {
        rejectedFrames_.fetch_add(1);
        sendError(connection, "invalid_status_report", error);
        return;
    }

    if (request.deviceId != session->deviceId())
    {
        rejectedFrames_.fetch_add(1);
        sendError(
            connection,
            "status_device_mismatch",
            "status_report device_id does not match registered session");
        return;
    }

    session->updateStatus(request, receiveTime);
    management_.status(request.deviceId, connection->name(), session->latestStatus());
    codec_.send(
        connection,
        buildStatusAck(request.deviceId, Timestamp::now().toString()));
    LOG_INFO(
        "device_status_report device_id=%s cpu=%.1f memory=%.1f disk=%.1f "
        "temperature=%.1f uptime_seconds=%llu reported_at=%s",
        request.deviceId.c_str(),
        request.cpuUsage,
        request.memoryUsage,
        request.diskUsage,
        request.temperature,
        static_cast<unsigned long long>(request.uptimeSeconds),
        receiveTime.toString().c_str());
}

void DeviceServer::handleConfigSnapshot(
    const TcpConnectionPtr &connection,
    const std::shared_ptr<DeviceSession> &session,
    const DeviceFields &fields,
    Timestamp receiveTime)
{
    if (!session->registered()) // 未注册的连接不允许发送 config_snapshot
    {
        rejectedFrames_.fetch_add(1);
        sendError(
            connection,
            "unregistered_device",
            "config_snapshot requires successful registration");
        return;
    }

    ConfigSnapshotRequest request;
    std::string error;
    if (!parseConfigSnapshotRequest(fields, &request, &error))//解析config_snapshot请求
    {
        rejectedFrames_.fetch_add(1);
        sendError(connection, "invalid_config_snapshot", error);
        return;
    }

    if (request.deviceId != session->deviceId())//设备id一致性检验
    {
        rejectedFrames_.fetch_add(1);
        sendError(
            connection,
            "config_snapshot_device_mismatch",
            "config snapshot device_id does not match registered session");
        return;
    }

    session->updateConfigSnapshot(request, receiveTime);    //合法报文，更新会话的最新网络配置快照
    const ConfigDiagnosis diagnosis = management_.config(
        request.deviceId, connection->name(), session->latestConfigSnapshot());
    if (baselineDiagnosticsEnabled_)
    {
        if (!diagnosis.hasBaseline)
        {
            LOG_ERROR(
                "config_baseline_missing device_id=%s",
                request.deviceId.c_str());
        }
        else
        {
            const std::vector<ConfigDifference> differences =
                diagnosis.differences;
            if (differences.empty())
            {
                LOG_INFO(
                    "config_consistent device_id=%s",
                    request.deviceId.c_str());
            }
            else
            {
                LOG_ERROR(
                    "config_drift device_id=%s differences=%zu",
                    request.deviceId.c_str(),
                    differences.size());
                for (std::vector<ConfigDifference>::const_iterator it =
                         differences.begin();
                     it != differences.end();
                     ++it)
                {
                    LOG_ERROR(
                        "config_difference device_id=%s field=%s "
                        "expected=%s actual=%s",
                        request.deviceId.c_str(),
                        it->field.c_str(),
                        it->expected.c_str(),
                        it->actual.c_str());
                }
            }
        }
    }
    codec_.send(        //构造config_snapshot_ack报文并发送
        connection,
        buildConfigSnapshotAck(
            request.deviceId,
            Timestamp::now().toString()));
    LOG_INFO(
        "device_config_snapshot device_id=%s hostname=%s "
        "collected_at_epoch_seconds=%llu dns=%zu interfaces=%zu "
        "neighbors=%zu received_at=%s",
        request.deviceId.c_str(),
        request.hostname.c_str(),
        static_cast<unsigned long long>(request.collectedAtEpochSeconds),
        request.dnsServers.size(),
        request.interfaces.size(),
        request.neighbors.size(),
        receiveTime.toString().c_str());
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

void DeviceServer::startTimeoutScanner()
{
    if (heartbeatTimeoutSeconds_ <= 0)
    {
        return;
    }
    if (timeoutScannerStarted_)
    {
        return;
    }
    timeoutScannerStarted_ = true;
    timeoutScannerTimerId_ = loop_->runEvery(
        heartbeatScanSeconds_,
        std::bind(&DeviceServer::checkHeartbeatTimeouts, this));
    LOG_INFO(
        "device_timeout_scanner_started timeout_seconds=%d scan_seconds=%d",
        heartbeatTimeoutSeconds_,
        heartbeatScanSeconds_);
}

void DeviceServer::stopTimeoutScanner()
{
    if (!timeoutScannerStarted_)
    {
        return;
    }
    timeoutScannerStarted_ = false;
    loop_->cancel(timeoutScannerTimerId_);
}

void DeviceServer::checkHeartbeatTimeouts()
{
    const Timestamp now = Timestamp::now();
    const std::vector<std::shared_ptr<DeviceSession>> expired =
        registry_.expiredSessions(now, heartbeatTimeoutSeconds_);
    for (const std::shared_ptr<DeviceSession> &session : expired)
    {
        if (!session->expired(Timestamp::now(), heartbeatTimeoutSeconds_))
        {
            continue;
        }
        const TcpConnectionPtr connection = session->connection();
        if (!connection)
        {
            continue;
        }
        LOG_ERROR(
            "device_timeout device_id=%s connection=%s last_seen=%s "
            "timeout_seconds=%d",
            session->deviceId().c_str(),
            connection->name().c_str(),
            session->lastSeen().toString().c_str(),
            heartbeatTimeoutSeconds_);
        connection->forceClose();
    }
}
