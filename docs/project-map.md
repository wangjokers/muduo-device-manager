# 项目地图

创建日期：2026-06-18

本文档用于记录 `muduo-device-manager` 的整体结构、核心流程和后续阅读路线。维护规则：以后每次修改代码后，都要检查本文件和 `docs/learning-notes.md` 是否需要同步更新。

## 1. 目录结构

```text
.
├── CMakeLists.txt
├── README.md
├── apps/
│   ├── device_manager/
│       ├── CMakeLists.txt
│       ├── BaselineLoader.h/.cc
│       ├── ConfigSnapshot.h
│       ├── ConfigSnapshotProtocol.h/.cc
│       ├── DeviceMessageCodec.h/.cc
│       ├── DeviceProtocol.h/.cc
│       ├── DeviceRegistry.h/.cc
│       ├── DeviceServer.h/.cc
│       ├── DeviceSession.h/.cc
│       ├── ExpectedNetworkConfig.h
│       ├── README.md
│       ├── device_server_main.cc
│       ├── mock_device_agent.cc
│       └── tests/
│           ├── ConfigSnapshotProtocolTest.cc
│           ├── DeviceMessageCodecTest.cc
│           └── integration_test.py
│   └── device_agent/
│       ├── CMakeLists.txt
│       ├── ConfigSnapshotAdapter.h/.cc
│       ├── NetworkStatus.h/.cc
│       ├── SystemStatus.h/.cc
│       ├── raspi_device_agent.cc
│       └── tests/
│           └── SystemStatusTest.cc
├── docs/
│   ├── network_arch.md
│   ├── resume_evidence.md
│   ├── project-map.md
│   ├── learning-notes.md
│   ├── 项目阶段小结-2026-08-04.md
│   └── 项目阶段小结-2026-08-04.docx
├── example/
│   ├── CMakeLists.txt
│   ├── testserver.cc
│   ├── http_health_server.cc
│   └── framed_echo_server.cc
├── include/
│   ├── Acceptor.h
│   ├── Buffer.h
│   ├── Callbacks.h
│   ├── Channel.h
│   ├── CurrentThread.h
│   ├── EPollPoller.h
│   ├── EventLoop.h
│   ├── EventLoopThread.h
│   ├── EventLoopThreadPool.h
│   ├── InetAddress.h
│   ├── LengthHeaderCodec.h
│   ├── Logger.h
│   ├── Poller.h
│   ├── Socket.h
│   ├── TcpConnection.h
│   ├── TcpServer.h
│   ├── Thread.h
│   ├── Timestamp.h
│   └── noncopyable.h
├── lib/
└── src/
    ├── Acceptor.cc
    ├── Buffer.cc
    ├── Channel.cc
    ├── CurrentThread.cc
    ├── DefaultPoller.cc
    ├── EPollPoller.cc
    ├── EventLoop.cc
    ├── EventLoopThread.cc
    ├── EventLoopThreadPool.cc
    ├── InetAddress.cc
    ├── LengthHeaderCodec.cc
    ├── Logger.cc
    ├── Poller.cc
    ├── Socket.cc
    ├── TcpConnection.cc
    ├── TcpServer.cc
    ├── Thread.cc
    └── Timestamp.cc
```

说明：

- `include/` 和 `src/` 是教学版 muduo 风格 TCP 网络库。
- `example/` 是网络库示例：echo、最小 HTTP health、长度字段 echo。
- `apps/device_manager/` 是设备管理服务端应用层，复用网络库实现设备注册、心跳、状态上报和在线表。
- `apps/device_agent/` 是设备侧 Linux Agent，可在树莓派或普通 Linux 上采集真实系统状态并上报。
- `docs/network_arch.md` 偏网络库架构说明；本文件偏全项目索引和阅读路线。
- `docs/resume_evidence.md` 记录 Stage 1 简历证据和口径限制。
- `docs/项目阶段小结-2026-08-04.md/.docx` 汇总当前已实现能力、测试证据、WSL
  实采结果、简历差距和后续实施路线；Markdown 是维护源，DOCX 用于直接阅读。
- `build/` 和 `lib/` 是构建产物目录，不作为阅读入口。

## 2. 构建目标

顶层 `CMakeLists.txt` 启用 C++11、CTest，并添加四个子目录：

| 子目录 | 目标 | 说明 |
|---|---|---|
| `src/` | `muduo_core` | 网络库共享库 |
| `example/` | `testserver` | TCP echo server，默认监听 `127.0.0.1:8080` |
| `example/` | `http_health_server` | 最小 HTTP health server，默认监听 `127.0.0.1:8081` |
| `example/` | `framed_echo_server` | `4 字节长度 + Body` echo，默认监听 `127.0.0.1:8082` |
| `apps/device_manager/` | `device_manager_core` | 设备管理核心静态库 |
| `apps/device_manager/` | `device_server` | 设备接入服务端，默认参数由命令行传入 |
| `apps/device_manager/` | `mock_device_agent` | Linux socket 模拟设备 Agent |
| `apps/device_manager/` | `device_message_codec_test` | Codec 单元测试 |
| `apps/device_manager/` | `config_snapshot_protocol_test` | 配置快照 Body 往返与非法输入单元测试 |
| `apps/device_manager/` | `baseline_loader_test` | 期望配置基线目录加载、严格字段校验和重复设备测试 |
| `apps/device_manager/` | `config_diff_engine_test` | 默认路由、有序 DNS、接口状态和可选 IPv4 差异测试 |
| `apps/device_manager/` | `device_config_snapshot_test` | 配置快照会话保存与真实 TCP 服务端处理测试 |
| `apps/device_manager/tests` | `device_manager_integration_test` | 端到端集成测试，由 CTest 调用 Python |
| `apps/device_agent/` | `device_agent_core` | 设备侧系统状态采集静态库 |
| `apps/device_agent/` | `raspi_device_agent` | 树莓派/Linux 真实设备 Agent |
| `apps/device_agent/tests` | `raspi_config_snapshot_integration_test` | 真实 Linux 采集、TCP 上报、服务端保存和 ACK 端到端测试 |
| `apps/device_agent/tests` | `system_status_test` | `/proc`、`/sys` 状态解析轻量测试 |

常用命令：

```bash
cmake -S . -B build
cmake --build build -j2
cd build
ctest --output-on-failure
```

## 3. 核心模块职责

### 3.1 网络库核心

| 模块 | 文件 | 职责 |
|---|---|---|
| `EventLoop` | `include/EventLoop.h`, `src/EventLoop.cc` | Reactor 事件循环；持有 `Poller`；执行活跃 `Channel` 回调；通过 `eventfd` 支持跨线程唤醒 |
| `Channel` | `include/Channel.h`, `src/Channel.cc` | 封装一个 fd 的关注事件、实际事件和回调；不拥有 fd |
| `Poller` | `include/Poller.h`, `src/Poller.cc` | IO 复用抽象基类；维护 fd 到 `Channel*` 的映射 |
| `EPollPoller` | `include/EPollPoller.h`, `src/EPollPoller.cc` | Linux `epoll_create1`、`epoll_ctl`、`epoll_wait` 的具体实现 |
| `DefaultPoller` | `src/DefaultPoller.cc` | 创建默认 `Poller`，当前默认返回 `EPollPoller` |
| `Acceptor` | `include/Acceptor.h`, `src/Acceptor.cc` | 持有监听 socket 和监听 `Channel`；有新连接时执行 `NewConnectionCallback` |
| `Socket` | `include/Socket.h`, `src/Socket.cc` | RAII 封装 socket fd；负责 bind/listen/accept/shutdown/setsockopt |
| `TcpServer` | `include/TcpServer.h`, `src/TcpServer.cc` | 服务端门面；管理 `Acceptor`、IO 线程池和所有连接 |
| `TcpConnection` | `include/TcpConnection.h`, `src/TcpConnection.cc` | 单条 TCP 连接；读写 Buffer；连接状态机；关闭和异常关闭 |
| `Buffer` | `include/Buffer.h`, `src/Buffer.cc` | 输入/输出缓冲区；支持半包保留、粘包拆分所需的字节级读取 |
| `Timer` / `TimerId` / `TimerQueue` | `include/Timer*.h`, `src/Timer*.cc` | 基于 `timerfd` 的 EventLoop 定时器；支持 `runAfter`、`runEvery` 和取消 |
| `EventLoopThread` | `include/EventLoopThread.h`, `src/EventLoopThread.cc` | 在线程中创建并运行一个 `EventLoop` |
| `EventLoopThreadPool` | `include/EventLoopThreadPool.h`, `src/EventLoopThreadPool.cc` | one loop per thread 线程池；新连接 round-robin 分配 |
| `Thread` / `CurrentThread` | `include/Thread.h`, `src/Thread.cc`, `include/CurrentThread.h`, `src/CurrentThread.cc` | `std::thread` 封装和 Linux tid 缓存 |
| `InetAddress` | `include/InetAddress.h`, `src/InetAddress.cc` | IPv4 地址和端口封装 |
| `Timestamp` | `include/Timestamp.h`, `src/Timestamp.cc` | 当前微秒级时间、秒级读取和格式化输出 |
| `Logger` | `include/Logger.h`, `src/Logger.cc` | 简单同步日志宏和单例 Logger |
| `LengthHeaderCodec` | `include/LengthHeaderCodec.h`, `src/LengthHeaderCodec.cc` | 通用长度字段分帧工具，示例 `framed_echo_server` 使用 |

### 3.2 设备管理应用

| 模块 | 文件 | 职责 |
|---|---|---|
| `DeviceMessageCodec` | `apps/device_manager/DeviceMessageCodec.h/.cc` | 设备协议分帧：`uint32_t 网络序 Body 长度 + Body`；处理半包、粘包、非法长度 |
| `DeviceProtocol` | `apps/device_manager/DeviceProtocol.h/.cc` | Body 业务解析和响应构造；当前格式是一行一个 `key=value` |
| `ConfigSnapshot` | `apps/device_manager/ConfigSnapshot.h` | 配置快照纯数据模型：设备、采集时间、默认路由、DNS、接口和邻居 |
| `ConfigSnapshotProtocol` | `apps/device_manager/ConfigSnapshotProtocol.h/.cc` | `config_snapshot` Body 编解码、列表数量边界、严格字段校验和 ACK 构造 |
| `ExpectedNetworkConfig` | `apps/device_manager/ExpectedNetworkConfig.h` | 按设备建模期望默认路由、DNS 和关键接口，接口 IPv4 可选 |
| `BaselineLoader` | `apps/device_manager/BaselineLoader.h/.cc` | 按文件名加载 `.conf` 基线，严格校验字段并拒绝重复设备 ID |
| `DeviceSession` | `apps/device_manager/DeviceSession.h/.cc` | 单连接设备会话；保存连接、注册态、`lastSeen`、最新状态和最新配置快照 |
| `DeviceRegistry` | `apps/device_manager/DeviceRegistry.h/.cc` | 线程安全在线设备表：`device_id -> DeviceSession` |
| `DeviceServer` | `apps/device_manager/DeviceServer.h/.cc` | 业务服务端；串联 Codec、Session、Registry、心跳、状态上报、配置快照和超时扫描 |
| `device_server_main` | `apps/device_manager/device_server_main.cc` | 解析启动参数，忽略 `SIGPIPE`，创建 `EventLoop` 和 `DeviceServer` |
| `mock_device_agent` | `apps/device_manager/mock_device_agent.cc` | 原生 socket 客户端；发送固定注册、心跳和状态上报帧，验证服务端行为 |
| `DeviceMessageCodecTest` | `apps/device_manager/tests/DeviceMessageCodecTest.cc` | 单测 Codec 的完整帧、半包、粘包、非法长度和编码边界 |
| `DeviceConfigSnapshotTest` | `apps/device_manager/tests/DeviceConfigSnapshotTest.cc` | 测试最新快照保存及未注册、正常、ID 不一致、非法快照 TCP 场景 |
| `integration_test.py` | `apps/device_manager/tests/integration_test.py` | 当前覆盖注册、并发接入、重复 ID、半包/粘包、非法长度和异常后恢复 |

### 3.3 设备侧 Agent

| 模块 | 文件 | 职责 |
|---|---|---|
| `SystemStatus` | `apps/device_agent/SystemStatus.h/.cc` | 从 Linux 系统接口采集 CPU、内存、磁盘、温度和 uptime |
| `NetworkStatus` | `apps/device_agent/NetworkStatus.h/.cc` | 采集 hostname、默认路由、DNS、IPv4 接口、ARP 邻居和双格式采集时间 |
| `ConfigSnapshotAdapter` | `apps/device_agent/ConfigSnapshotAdapter.h/.cc` | 把采集模型映射为协议无关的 `ConfigSnapshotRequest`，不做序列化或网络发送 |
| `raspi_device_agent` | `apps/device_agent/raspi_device_agent.cc` | 注册后周期发送心跳、真实 `status_report` 和 `config_snapshot`，失败后重连 |
| `SystemStatusTest` | `apps/device_agent/tests/SystemStatusTest.cc` | 测试 CPU、内存、温度、uptime 等解析函数 |

设备侧 Agent 不依赖 muduo 网络库，直接使用 Linux socket。这样它可以独立放到树莓派上编译运行，
通过同一套 `4 字节网络序长度 + key=value Body` 协议接入服务端。

当前应用层能力边界：

- 已有：设备注册、在线表、心跳/超时、状态上报，以及真实 Linux 网络配置采集、周期快照上报、服务端校验保存和 ACK 校验闭环。
- 已有：服务端启动时可选加载、严格校验并保存按设备 ID 区分的期望网络配置基线。
- 已有：合法快照保存后执行默认路由、有序 DNS、关键接口状态和可选 IPv4 字段级诊断。
- 当前 Body 不是 JSON，而是 `key=value` 行格式。
- 当前没有 `TcpClient`、持久化、HTTP API、配置下发、漂移状态机或重复日志抑制。
- `apps/device_manager/README.md` 中写有心跳和状态上报手动验证用例；CTest 覆盖状态上报主路径和错误路径。

## 4. 主程序启动流程

### 4.1 Echo 示例

```text
example/testserver.cc main()
  -> EventLoop loop
  -> InetAddress addr(8080)
  -> EchoServer server(&loop, addr, "EchoServer")
       -> TcpServer server_
       -> setConnectionCallback(EchoServer::onConnection)
       -> setMessageCallback(EchoServer::onMessage)
       -> setThreadNum(3)
  -> server.start()
       -> TcpServer::start()
       -> EventLoopThreadPool::start()
       -> baseLoop.runInLoop(Acceptor::listen)
  -> loop.loop()
```

### 4.2 HTTP Health 示例

```text
example/http_health_server.cc main()
  -> EventLoop loop
  -> HttpHealthServer server(8081)
  -> server.start()
  -> loop.loop()
```

请求进入 `HttpHealthServer::onMessage` 后，先等待 `\r\n\r\n`，只支持 `GET /health`，然后发送 JSON 响应并 `shutdown()`。

### 4.3 Framed Echo 示例

```text
example/framed_echo_server.cc main()
  -> EventLoop loop
  -> FramedEchoServer server(8082)
       -> LengthHeaderCodec codec_(onFrame, onParseError)
       -> TcpServer::setMessageCallback(LengthHeaderCodec::onMessage)
  -> server.start()
  -> loop.loop()
```

应用层只看到完整消息 Body，分帧逻辑由 `LengthHeaderCodec` 负责。

### 4.4 Device Server

```text
apps/device_manager/device_server_main.cc main(argc, argv)
  -> 解析 --host / --port / --threads
  -> 解析 --heartbeat-timeout-seconds / --heartbeat-scan-seconds
  -> 可选解析 --baseline-dir
       -> BaselineLoader 按文件名加载 *.conf
       -> 任一目录、字段或重复 device_id 错误时在监听前退出
  -> signal(SIGPIPE, SIG_IGN)
  -> EventLoop loop
  -> InetAddress address(port, host)
  -> DeviceServer server(..., expectedConfigs)
       -> TcpServer server_(..., "DeviceServer", kReusePort)
       -> DeviceMessageCodec codec_(onFrame, onFrameError)
       -> 保存诊断启用状态和只读期望配置集合
       -> setConnectionCallback(DeviceServer::onConnection)
       -> setMessageCallback(DeviceMessageCodec::onMessage)
       -> setThreadNum(ioThreads)
  -> server.start()
       -> startTimeoutScanner()   # heartbeatTimeoutSeconds > 0 时注册 EventLoop::runEvery()
       -> TcpServer::start()
  -> loop.loop()
```

### 4.5 Raspberry Pi / Linux Agent

```text
apps/device_agent/raspi_device_agent.cc main(argc, argv)
  -> 解析 --host / --port / --device-id 等参数
  -> signal(SIGPIPE, SIG_IGN)
  -> connect(DeviceServer)
  -> send register
  -> register_ack status=ok 后进入循环
       -> 到 heartbeat 时间：发送 heartbeat，等待 heartbeat_ack
       -> 到 status 时间：采集 SystemStatus，发送 status_report，等待 status_ack
       -> 到 config 时间：采集 NetworkStatus，转换并发送 config_snapshot，等待并校验 ACK
  -> 连接断开或请求失败
       -> close socket
       -> 等待 --reconnect-interval-ms
       -> 重新连接并重新注册
```

树莓派端真正运行的是 `raspi_device_agent`。服务端可以运行在本机、云主机或同一局域网中的网关机器上；
两者通过 TCP 连接和当前设备协议交互。

## 5. muduo 网络事件循环相关流程

### 5.1 Reactor 主循环

```text
EventLoop::loop()
  -> poller_->poll(kPollTimeMs, &activeChannels_)
      -> EPollPoller::poll()
          -> epoll_wait()
          -> fillActiveChannels()
  -> for channel in activeChannels_
       channel->handleEvent(pollReturnTime)
         -> handleEventWithGuard()
         -> read/write/close/error callback
  -> doPendingFunctors()
```

关键点：

- 每个线程最多创建一个 `EventLoop`，由 `__thread EventLoop *t_loopInThisThread` 检查。
- `EventLoop` 构造时创建 `eventfd` 和 `wakeupChannel_`，用于跨线程唤醒。
- `Channel::tie(shared_ptr)` 用 `weak_ptr` 防止连接对象已经释放后仍执行回调。

### 5.2 新连接接入

```text
TcpServer::start()
  -> threadPool_->start()
  -> baseLoop.runInLoop(Acceptor::listen)

listenfd 可读
  -> Channel::handleEvent()
  -> Acceptor::handleRead()
  -> Socket::accept()
  -> TcpServer::newConnection(sockfd, peerAddr)
       -> EventLoopThreadPool::getNextLoop()
       -> new TcpConnection(ioLoop, ...)
       -> connections_[connName] = conn
       -> conn->setConnectionCallback(...)
       -> conn->setMessageCallback(...)
       -> conn->setCloseCallback(TcpServer::removeConnection)
       -> ioLoop->runInLoop(TcpConnection::connectEstablished)

TcpConnection::connectEstablished()
  -> state = kConnected
  -> channel_->tie(shared_from_this())
  -> channel_->enableReading()
  -> connectionCallback_(conn)
```

线程模型：

- `baseLoop` 负责监听和 accept。
- `subLoop` 负责连接 fd 的读写事件。
- `getNextLoop()` 按 round-robin 分配新连接。
- `numThreads == 0` 时所有连接直接落在 `baseLoop`。

### 5.3 读事件和消息回调

```text
connfd EPOLLIN
  -> Channel::handleEvent()
  -> TcpConnection::handleRead(receiveTime)
       -> inputBuffer_.readFd(fd, &savedErrno)
          -> readv(fd, buffer writable area + stack extrabuf)
       -> messageCallback_(conn, &inputBuffer_, receiveTime)
```

对 `device_server` 来说：

```text
messageCallback_
  -> DeviceMessageCodec::onMessage(conn, buffer, receiveTime)
       -> decode(buffer, messages, invalidLength)
       -> for each complete body:
            DeviceServer::onFrame(conn, body, receiveTime)
```

### 5.4 写事件和发送缓冲

```text
应用层 conn->send(string)
  -> TcpConnection::send()
  -> TcpConnection::sendInLoop(data, len)
       -> 如果 outputBuffer_ 为空，先直接 write()
       -> 未写完的部分 append 到 outputBuffer_
       -> channel_->enableWriting()

connfd EPOLLOUT
  -> TcpConnection::handleWrite()
       -> outputBuffer_.writeFd()
       -> retrieve(n)
       -> outputBuffer_ 清空后 disableWriting()
       -> writeCompleteCallback_()
       -> 如果 state == kDisconnecting，shutdownInLoop()
```

`shutdown()` 只关闭写端，通常会等发送缓冲清空后 `shutdownWrite()`。`forceClose()` 用于异常协议或心跳超时，把实际关闭投递到连接所属 `EventLoop`，复用 `handleClose()` 清理路径。

### 5.5 关闭流程

```text
对端关闭 / forceCloseInLoop()
  -> TcpConnection::handleClose()
       -> state = kDisconnected
       -> channel_->disableAll()
       -> connectionCallback_(conn)       # 应用层感知 down
       -> closeCallback_(conn)            # TcpServer::removeConnection

TcpServer::removeConnection(conn)
  -> baseLoop.runInLoop(removeConnectionInLoop)
  -> connections_.erase(conn->name())
  -> ioLoop.queueInLoop(TcpConnection::connectDestroyed)

TcpConnection::connectDestroyed()
  -> channel_->remove()
```

### 5.6 跨线程任务

```text
EventLoop::runInLoop(cb)
  -> 如果在本 loop 线程：直接 cb()
  -> 否则：queueInLoop(cb)

EventLoop::queueInLoop(cb)
  -> pendingFunctors_.push_back(cb)
  -> 必要时 wakeup()

EventLoop::wakeup()
  -> write(wakeupFd_, uint64_t one)
  -> epoll_wait 被唤醒
  -> wakeupChannel_ 可读
  -> EventLoop::handleRead()
  -> doPendingFunctors()
```

## 6. 设备管理数据结构和业务流程

### 6.1 协议帧

```text
+-------------------------------+------------------+
| uint32_t Body Length (网络序) | Body             |
+-------------------------------+------------------+
| 4 bytes                       | Body Length bytes|
+-------------------------------+------------------+
```

规则：

- Body 长度范围：`1..65536`。
- 不足一帧时不消费 Buffer，等待下一次读事件补齐。
- 同一个 Buffer 中有多个完整帧时循环解析。
- 长度为 0 或超过上限时清空 Buffer，记录错误，并 `forceClose()` 异常连接。

### 6.2 Body 格式

当前 Body 是文本行：

```text
type=register
device_id=device-001
device_type=edge-sensor
software_version=1.0.0
```

心跳：

```text
type=heartbeat
device_id=device-001
```

当前解析由 `DeviceProtocol` 完成：

- `parseDeviceBody()`：按行解析 `key=value`，拒绝空字段、非法字段和重复字段。
- `parseRegisterRequest()`：要求 `device_id`、`device_type`、`software_version`。
- `parseHeartbeatRequest()`：要求 `device_id`。
- `buildRegisterAck()` / `buildHeartbeatAck()` / `buildErrorResponse()`：构造响应 Body。

### 6.3 会话表和在线表

`DeviceServer` 中有两张表：

```text
sessionsByConnection_:
  connection->name() -> DeviceSession
  含义：所有 TCP 连接的会话表，未注册连接也在这里。

DeviceRegistry::sessions_:
  device_id -> DeviceSession
  含义：业务意义上的在线设备表，只保存注册成功的设备。
```

`DeviceSession` 保存：

- `TcpConnectionPtr connection_`
- `deviceId_`
- `deviceType_`
- `softwareVersion_`
- `registered_`
- `connectedAt_`
- `lastSeen_`
- `latestStatus_`
- `latestConfigSnapshot_`
- `mutex_`

`DeviceRegistry` 保存：

- `std::unordered_map<std::string, std::shared_ptr<DeviceSession>> sessions_`
- `std::mutex mutex_`

并提供：

- `add()`：检查重复 ID，成功后调用 `session->completeRegistration()` 并插入在线表。
- `remove()`：同时匹配 `device_id` 和 `TcpConnectionPtr` 指向的原始连接对象，避免旧连接断开误删新连接。
- `find()` / `size()` / `summaries()`。
- `expiredSessions()`：按 `lastSeen` 找出心跳超时会话。

### 6.4 注册流程

```text
TCP 连接建立
  -> DeviceServer::onConnection(conn connected)
  -> 创建未注册 DeviceSession
  -> sessionsByConnection_[conn->name()] = session

收到完整 register Body
  -> DeviceServer::onFrame()
  -> parseDeviceBody()
  -> type == register
  -> DeviceServer::handleRegister()
       -> 拒绝同连接重复注册
       -> parseRegisterRequest()
       -> DeviceRegistry::add()
            -> 加锁检查 device_id 是否已存在
            -> session->completeRegistration()
            -> sessions_[device_id] = session
       -> codec_.send(register_ack)
```

重复 ID：

```text
DeviceRegistry::add() 返回 false
  -> register_ack status=rejected reason=duplicate_device_id
  -> connection->shutdown()
```

### 6.5 心跳流程

```text
收到完整 heartbeat Body
  -> DeviceServer::onFrame()
  -> type == heartbeat
  -> DeviceServer::handleHeartbeat()
       -> 必须已经注册
       -> parseHeartbeatRequest()
       -> request.deviceId 必须等于 session->deviceId()
       -> session->updateLastSeen(receiveTime)
       -> codec_.send(heartbeat_ack)
```

拒绝场景：

- 未注册连接发心跳：`error code=unregistered_device`。
- 心跳缺少 `device_id`：`error code=invalid_heartbeat`。
- 心跳 `device_id` 和注册设备不一致：`error code=heartbeat_device_mismatch`。

### 6.6 状态上报流程

```text
收到完整 status_report Body
  -> DeviceServer::onFrame()
  -> type == status_report
  -> DeviceServer::handleStatusReport()
       -> 必须已经注册
       -> parseStatusReportRequest()
       -> request.deviceId 必须等于 session->deviceId()
       -> session->updateStatus(request, receiveTime)
       -> codec_.send(status_ack)
```

拒绝场景：

- 未注册连接发状态上报：`error code=unregistered_device`。
- 状态上报缺少或包含非法数值字段：`error code=invalid_status_report`。
- 状态上报 `device_id` 和注册设备不一致：`error code=status_device_mismatch`。

### 6.7 配置快照上报流程

```text
收到完整 config_snapshot Body
  -> DeviceServer::onFrame()
  -> type == config_snapshot
  -> DeviceServer::handleConfigSnapshot()
       -> 必须已经注册
       -> parseConfigSnapshotRequest()
       -> request.deviceId 必须等于 session->deviceId()
       -> session->updateConfigSnapshot(request, receiveTime)
       -> codec_.send(config_snapshot_ack)
```

`collectedAtEpochSeconds` 是设备采集时间，`receivedAt` 是服务端收包时间，二者不可混用。
当前只保存最新一份内存快照，新快照会覆盖旧快照；合法快照同时刷新 `lastSeen`。

拒绝场景：未注册返回 `unregistered_device`，字段非法返回 `invalid_config_snapshot`，
设备 ID 不匹配返回 `config_snapshot_device_mismatch`。

### 6.8 心跳超时扫描

```text
DeviceServer::start()
  -> startTimeoutScanner()
       -> heartbeatTimeoutSeconds_ > 0 时注册 EventLoop::runEvery()

TimerQueue::handleRead()
  -> DeviceServer::checkHeartbeatTimeouts()
  -> registry_.expiredSessions(Timestamp::now(), heartbeatTimeoutSeconds_)
  -> 二次检查 session->expired()
  -> session->connection()->forceClose()

连接关闭回调
  -> DeviceServer::onConnection(conn disconnected)
  -> sessionsByConnection_.erase(conn->name())
  -> 如果 session 已注册：registry_.remove(deviceId, conn)
```

注意：当前超时扫描已经接入 `EventLoop::runEvery()`，触发源来自 `timerfd`，不是应用层独立线程。

### 6.9 Linux 设备 Agent 上报流程

```text
raspi_device_agent
  -> connect(host, port)
  -> register device_id/device_type/software_version
  -> heartbeat 周期保活
  -> SystemStatus 读取真实 Linux 状态
       CPU: /proc/stat 两次采样差值
       Memory: /proc/meminfo 的 MemTotal/MemAvailable
       Disk: statvfs("/")
       Temperature: /sys/class/thermal/thermal_zone0/temp，不存在则 -1
       Uptime: /proc/uptime
  -> status_report
  -> NetworkStatus 读取 hostname、默认路由、DNS、IPv4 接口和 ARP 邻居
  -> ConfigSnapshotAdapter 转换业务模型
  -> config_snapshot -> config_snapshot_ack
  -> 连接断开后按 reconnect interval 重连
```

这一步让项目从“服务端协议闭环 + mock 设备”推进到“真实 Linux/树莓派设备状态和配置接入”。

## 7. 重要类和函数索引

### 7.1 网络库

| 类/函数 | 文件 | 阅读重点 |
|---|---|---|
| `EventLoop::loop` | `src/EventLoop.cc` | Reactor 主循环 |
| `EventLoop::runInLoop` / `queueInLoop` / `wakeup` | `src/EventLoop.cc` | 跨线程投递任务和 `eventfd` 唤醒 |
| `EventLoop::runAfter` / `runEvery` / `cancel` | `src/EventLoop.cc` | 定时任务门面，内部转给 `TimerQueue` |
| `TimerQueue::handleRead` / `reset` | `src/TimerQueue.cc` | `timerfd` 可读后执行到期定时器并重置下一次到期 |
| `Channel::handleEvent` / `tie` | `src/Channel.cc` | fd 事件分发和生命周期保护 |
| `EPollPoller::poll` / `updateChannel` / `removeChannel` | `src/EPollPoller.cc` | `epoll_wait` 和 `epoll_ctl` |
| `Acceptor::listen` / `handleRead` | `src/Acceptor.cc` | listenfd 变成新连接 |
| `TcpServer::start` / `newConnection` / `removeConnectionInLoop` | `src/TcpServer.cc` | 服务端启动、连接创建和连接表清理 |
| `TcpConnection::connectEstablished` | `src/TcpConnection.cc` | 新连接进入可读监听 |
| `TcpConnection::handleRead` | `src/TcpConnection.cc` | socket 字节进入 `inputBuffer_` |
| `TcpConnection::sendInLoop` / `handleWrite` | `src/TcpConnection.cc` | 发送缓冲和 `EPOLLOUT` |
| `TcpConnection::shutdown` / `forceClose` / `handleClose` | `src/TcpConnection.cc` | 优雅关闭与异常关闭 |
| `Buffer::readFd` / `writeFd` | `src/Buffer.cc` | `readv`、栈上 `extrabuf` 和可读区消费 |
| `EventLoopThread::startLoop` / `threadFunc` | `src/EventLoopThread.cc` | 在线程内创建 `EventLoop` 并通过条件变量同步 |
| `EventLoopThreadPool::getNextLoop` | `src/EventLoopThreadPool.cc` | subLoop 轮询分配 |
| `LengthHeaderCodec::onMessage` / `send` | `src/LengthHeaderCodec.cc` | 通用长度字段协议 |

### 7.2 设备管理

| 类/函数 | 文件 | 阅读重点 |
|---|---|---|
| `DeviceMessageCodec::decode` | `apps/device_manager/DeviceMessageCodec.cc` | 半包、粘包、非法长度 |
| `DeviceMessageCodec::onMessage` | `apps/device_manager/DeviceMessageCodec.cc` | Codec 到业务回调的桥接 |
| `parseDeviceBody` | `apps/device_manager/DeviceProtocol.cc` | `key=value` Body 解析规则 |
| `parseRegisterRequest` / `parseHeartbeatRequest` / `parseStatusReportRequest` | `apps/device_manager/DeviceProtocol.cc` | 业务字段校验 |
| `DeviceSession::completeRegistration` | `apps/device_manager/DeviceSession.cc` | 注册态和 `lastSeen` 初始化 |
| `DeviceSession::updateStatus` / `latestStatus` | `apps/device_manager/DeviceSession.cc` | 最新状态保存和读取 |
| `DeviceSession::updateConfigSnapshot` / `latestConfigSnapshot` | `apps/device_manager/DeviceSession.cc` | 最新配置快照的线程安全覆盖和读取 |
| `DeviceSession::expired` | `apps/device_manager/DeviceSession.cc` | 心跳超时判断 |
| `DeviceRegistry::add` | `apps/device_manager/DeviceRegistry.cc` | 原子化检查重复 ID 和插入在线表 |
| `DeviceRegistry::remove` | `apps/device_manager/DeviceRegistry.cc` | 按设备 ID 和连接身份双重删除 |
| `DeviceRegistry::expiredSessions` | `apps/device_manager/DeviceRegistry.cc` | 超时会话扫描 |
| `DeviceServer::onConnection` | `apps/device_manager/DeviceServer.cc` | TCP 连接上下线与 Session 生命周期 |
| `DeviceServer::onFrame` | `apps/device_manager/DeviceServer.cc` | 按 `type` 分发业务消息 |
| `DeviceServer::handleRegister` | `apps/device_manager/DeviceServer.cc` | 注册成功/拒绝逻辑 |
| `DeviceServer::handleHeartbeat` | `apps/device_manager/DeviceServer.cc` | 心跳合法性和 `lastSeen` 更新 |
| `DeviceServer::handleStatusReport` | `apps/device_manager/DeviceServer.cc` | 状态上报合法性和最新状态更新 |
| `DeviceServer::handleConfigSnapshot` | `apps/device_manager/DeviceServer.cc` | 配置快照注册态、协议和设备身份校验及 ACK |
| `DeviceServer::checkHeartbeatTimeouts` | `apps/device_manager/DeviceServer.cc` | 定时扫描超时设备并关闭连接 |
| `mock_device_agent` 的 `sendAll` / `receiveAll` | `apps/device_manager/mock_device_agent.cc` | TCP 短写、短读处理 |
| `SystemStatus::collectSystemStatus` | `apps/device_agent/SystemStatus.cc` | Linux 系统状态采集入口 |
| `parseCpuSampleLine` / `calculateCpuUsage` | `apps/device_agent/SystemStatus.cc` | `/proc/stat` 两次采样计算 CPU 使用率 |
| `raspi_device_agent` 的 `connectToServer` / `runSession` / `sendConfigSnapshot` | `apps/device_agent/raspi_device_agent.cc` | 设备侧连接、周期任务、配置快照上报和重连 |

## 8. 后续阅读路线

建议按以下顺序阅读：

1. 先读 `docs/network_arch.md`，建立 `EventLoop`、`Channel`、`Poller`、`TcpServer`、`TcpConnection` 的主干模型。
2. 运行 `example/testserver.cc`，从 echo 流程理解 `TcpServer` 对外暴露的回调接口。
3. 读 `Buffer` 和 `LengthHeaderCodec`，理解 TCP 字节流为什么需要应用层分帧。
4. 读 `EventLoopThread` 和 `EventLoopThreadPool`，理解 one loop per thread 和 subLoop 分配。
5. 读 `TcpConnection::sendInLoop`、`handleWrite`、`shutdown`、`forceClose`，理解写缓冲和关闭语义。
6. 读 `apps/device_manager/DeviceMessageCodec.*`，把通用分帧知识迁移到设备协议。
7. 读 `DeviceProtocol.*`，确认当前 Body 是 `key=value`，不是 JSON。
8. 读 `DeviceSession.*` 和 `DeviceRegistry.*`，理解 TCP 连接、注册会话、在线设备三者不是一回事。
9. 读 `DeviceServer.*`，串起连接回调、消息回调、注册、心跳、超时下线和断开清理。
10. 读 `apps/device_agent/SystemStatus.*` 和 `raspi_device_agent.cc`，理解树莓派/Linux 设备侧如何采集并上报。
11. 跑 `device_message_codec_test`、`system_status_test` 和 `integration_test.py`，再手动跑 `apps/device_agent/README.md` 中的 Agent 用例。

## 9. 后续演进候选

这些不是当前已完成能力，只是适合后续扩展的方向：

- 给 `TimerQueue` 补更完整的取消边界测试，例如跨线程取消和回调中新增定时器。
- 引入 JSON 库后，将 `DeviceProtocol` 的 Body 解析替换为 JSON，但保留 `DeviceMessageCodec` 分帧层。
- 增加服务端到设备端的 `config_update` 配置下发，并让 Agent 返回 `config_ack`。
- 在现有同步差异诊断之上增加漂移/恢复状态和重复日志抑制。
- 继续扩展心跳和超时路径的自动化集成测试，使 README 中更多手动用例变成 CTest 覆盖。
- 梳理网络库教学版遗留点，例如 `hasChannel` 声明未实现、`DefaultPoller` 的 poll 分支、日志线程安全等。
