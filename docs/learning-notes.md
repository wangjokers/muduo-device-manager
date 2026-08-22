# 学习笔记

创建日期：2026-06-18

本文档记录学习 `muduo-device-manager` 时遇到的知识点、修改代码时的知识总结、易错点和调试经验。维护规则：以后每次修改代码后，都要检查本文件和 `docs/project-map.md` 是否需要同步更新。

## 1. C++ 语法和工程实践

### 1.1 RAII 和不可拷贝

- `noncopyable` 用私有继承禁止复制，适合管理 fd、线程、事件循环这类资源对象。
- `Socket::~Socket()` 中 `close(sockfd_)` 是 RAII：对象析构时自动释放 fd。
- `std::lock_guard<std::mutex>` 是锁的 RAII：构造加锁，离开作用域自动解锁，适合 `DeviceRegistry` 和 `DeviceSession`。
- `std::unique_ptr` 表达唯一所有权，例如 `TcpServer::acceptor_`、`TcpConnection::socket_`、`TcpConnection::channel_`。
- `std::shared_ptr` 表达共享生命周期，例如 `TcpConnectionPtr` 和 `DeviceSession`。

### 1.2 `enable_shared_from_this` 和生命周期

`TcpConnection` 继承 `std::enable_shared_from_this<TcpConnection>`，可以在成员函数中拿到当前对象的 `shared_ptr`：

```cpp
messageCallback_(shared_from_this(), &inputBuffer_, receiveTime);
```

目的：

- 回调执行期间连接对象保持存活。
- 跨线程投递任务时，排队期间对象不会提前析构。
- `forceClose()` 中使用 `shared_from_this()` 保护关闭任务。

注意：

- 只有对象已经被 `shared_ptr` 管理后才能调用 `shared_from_this()`。
- 构造函数里不能安全调用 `shared_from_this()`。

### 1.3 `weak_ptr` 和 `Channel::tie`

`Channel` 不拥有 `TcpConnection`，但它保存了指向连接的回调。如果连接已销毁而 epoll 仍返回该 fd 的事件，直接执行回调会有悬空风险。

当前做法：

```text
TcpConnection::connectEstablished()
  -> channel_->tie(shared_from_this())

Channel::handleEvent()
  -> tie_.lock()
  -> 成功才 handleEventWithGuard()
```

这是一种典型的“回调执行前提升弱引用”的生命周期保护。

### 1.4 `std::bind` 和回调

项目大量使用：

```cpp
std::bind(&Class::method, this, std::placeholders::_1)
```

含义：

- 把成员函数和对象指针绑定成可调用对象。
- `_1`、`_2`、`_3` 表示未来调用时传入的参数位置。

易错点：

- `this` 被绑定后，必须确保对象生命周期长于回调。
- 跨线程延迟执行时，绑定裸指针比绑定 `shared_ptr` 风险更高。
- `TcpConnection::send()` 在非所属 loop 线程中绑定 `buf.c_str()` 存在潜在生命周期风险：如果原字符串先析构，排队回调里的指针可能悬空。当前业务大多在 IO 线程内发送，后续若跨线程调用 `send()` 应重点检查。

### 1.5 原子、互斥和线程安全

项目中的线程安全手段：

- `std::atomic_bool`：`EventLoop::quit_`、`callingPendingFunctors_`、`DeviceServer::timeoutScannerRunning_`。
- `std::atomic<uint64_t>`：`DeviceServer::receivedFrames_`、`rejectedFrames_`。
- `std::mutex`：保护 `pendingFunctors_`、`sessionsByConnection_`、`DeviceRegistry::sessions_`、`DeviceSession` 内字段。
- `std::condition_variable`：`EventLoopThread::startLoop()` 等待子线程创建出 `EventLoop`。

原则：

- 普通 `unordered_map` 不是线程安全的，跨 IO 线程访问必须加锁。
- 锁内只做必要的 map 操作，日志和业务处理尽量放锁外，减少阻塞。
- 返回 `shared_ptr` 副本可以让锁外继续安全使用对象。

### 1.6 字节序和二进制拷贝

长度字段协议使用：

- `htonl()`：本机字节序转网络字节序。
- `ntohl()`：网络字节序转本机字节序。
- `memcpy()`：从 Buffer 的 `char*` 取 4 字节到 `uint32_t`。

为什么不用强转：

```cpp
uint32_t len = *reinterpret_cast<const uint32_t*>(buf->peek());
```

这种写法可能遇到内存未对齐问题；`memcpy()` 更稳妥。

### 1.7 字符串和 Buffer

`Buffer` 内部是 `std::vector<char>`，用两个下标描述可读区：

```text
| prependable | readable | writable |
              ^          ^
        readerIndex  writerIndex
```

学习点：

- `retrieve(len)` 消费一部分可读数据。
- `retrieveAll()` 重置读写下标。
- `retrieveAsString(len)` 取出字符串并消费对应字节。
- `ensureWritableBytes(len)` 空间不够时扩容或搬移可读区。

## 2. Linux 编程知识

### 2.1 非阻塞 socket

监听 socket：

```cpp
socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP)
```

连接 socket：

```cpp
accept4(sockfd, ..., SOCK_NONBLOCK | SOCK_CLOEXEC)
```

学习点：

- Reactor 模型要求 fd 非阻塞，否则一个连接的读写可能卡住整个 loop。
- `SOCK_CLOEXEC` 防止 exec 后 fd 泄漏到新进程。

### 2.2 epoll

使用链路：

```text
epoll_create1(EPOLL_CLOEXEC)
epoll_ctl(ADD/MOD/DEL)
epoll_wait()
```

当前项目使用 LT 思路；事件由 `EPollPoller` 返回给 `EventLoop`，再交给 `Channel` 分发。

`Channel::events_` 是感兴趣事件，`revents_` 是 epoll 实际返回事件。

### 2.3 eventfd

`EventLoop` 创建 `wakeupFd_`：

```cpp
eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)
```

用途：

- 其他线程调用 `queueInLoop()` 后，通过写 `eventfd` 唤醒阻塞在 `epoll_wait()` 的 loop。
- `wakeupChannel_` 监听 `eventfd` 可读事件，读出 8 字节计数值。

这是 muduo 跨线程任务投递的关键机制。

### 2.4 readv/write 和短读短写

`Buffer::readFd()` 用 `readv()` 一次性读入两块内存：

- 第一块：Buffer 当前可写区。
- 第二块：栈上 `extrabuf[65536]`。

好处：

- Buffer 空间够时不扩容。
- 空间不够时，额外数据先落在栈上，再 append 回 Buffer。

`mock_device_agent` 的 `sendAll()` 和 `receiveAll()` 体现了 TCP 编程常识：

- `send()` 成功也可能只写一部分。
- `recv()` 成功也可能只读一部分。
- 固定长度 header/body 必须循环读写。

### 2.5 shutdown、close 和 SIGPIPE

- `TcpConnection::shutdown()` 调用 `shutdown(fd, SHUT_WR)`，表示关闭写端。
- `forceClose()` 走 `handleClose()` 路径，用于协议异常和心跳超时。
- 对端关闭后继续写可能触发 `SIGPIPE`，默认会终止进程；`device_server_main.cc` 和 `mock_device_agent.cc` 都调用 `signal(SIGPIPE, SIG_IGN)`。

### 2.6 常见 setsockopt

当前 `Socket` 支持：

- `TCP_NODELAY`：关闭 Nagle 算法。
- `SO_REUSEADDR`：地址复用。
- `SO_REUSEPORT`：端口复用。
- `SO_KEEPALIVE`：TCP keepalive。

注意：当前 `Socket::setReusePort()` 没检查 `setsockopt` 返回值；`Acceptor` 构造函数也没有实际使用传入的 `reuseport` 参数，而是直接 `setReusePort(true)`。

### 2.7 时间函数

当前 `Timestamp::now()` 使用 `time(NULL)`，实际是秒级时间。成员名 `microSecondsSinceEpoch_` 带有“微秒”字样，但当前保存的是秒。

`Timestamp::toString()` 使用 `localtime_r()`，比 `localtime()` 更适合多线程环境。

## 3. muduo 网络库知识

### 3.1 Reactor 模型

核心角色：

- `EventLoop`：事件循环调度者。
- `Poller` / `EPollPoller`：IO 多路复用。
- `Channel`：fd 和事件回调的绑定。
- `TcpConnection`：连接对象，拥有 socket 和 channel。
- `TcpServer`：服务端连接管理门面。

主路径：

```text
epoll_wait()
  -> active Channels
  -> Channel::handleEvent()
  -> TcpConnection::handleRead()/handleWrite()/handleClose()
  -> 用户设置的 connection/message/writeComplete callback
```

### 3.2 one loop per thread

`EventLoopThread::threadFunc()` 在线程栈上创建 `EventLoop loop`，然后 `loop.loop()`。

`EventLoopThread::startLoop()`：

- 启动线程。
- 等待条件变量，直到子线程设置 `loop_`。
- 返回子线程里的 `EventLoop*`。

`EventLoopThreadPool::getNextLoop()`：

- 如果没有 subLoop，返回 `baseLoop_`。
- 如果有 subLoop，round-robin 返回下一个 loop。

### 3.3 连接生命周期

```text
Acceptor accept
  -> TcpServer::newConnection
  -> new TcpConnection
  -> ioLoop->runInLoop(connectEstablished)
  -> Channel enableReading
  -> connectionCallback(up)

对端关闭或 forceClose
  -> TcpConnection::handleClose
  -> connectionCallback(down)
  -> closeCallback
  -> TcpServer::removeConnection
  -> connectDestroyed
  -> Channel remove
```

关键点：

- `TcpServer::connections_` 保存 `TcpConnectionPtr`，防止连接对象提前析构。
- `TcpConnection::connectDestroyed()` 最终把 `Channel` 从 `Poller` 删除。
- `closeCallback_` 必须在 `handleClose()` 最后执行，因为它会触发连接表移除。

### 3.4 Buffer 和应用层协议

TCP 是字节流，没有天然消息边界。项目用两种方式演示上层协议：

- HTTP health 示例：等待 `\r\n\r\n`。
- Length Header 示例和设备管理：`4 字节网络序长度 + Body`。

分帧层原则：

- 半包不消费。
- 粘包循环拆。
- 非法长度立即关闭异常连接。
- Codec 不理解业务字段，业务解析单独放在 Protocol 层。

## 4. 本项目特有设计

### 4.1 Codec 和 Protocol 解耦

`DeviceMessageCodec` 只处理消息边界，不处理 `device_id`、`type` 等字段。

`DeviceProtocol` 只处理 Body 文本，不关心 TCP 半包和粘包。

好处：

- 后续从 `key=value` 切换到 JSON 时，不需要重写分帧。
- 分帧逻辑可单测，不依赖真实网络连接。

#### 4.1.1 config_snapshot 再拆成模型和协议

配置快照不是直接塞进 `DeviceProtocol` 的一个大字符串，而是再拆成两部分：

```text
ConfigSnapshot.h
  -> 纯 C++ 数据结构，不知道 key=value，也不知道 socket

ConfigSnapshotProtocol.cc
  -> ConfigSnapshotRequest <-> 完整 key=value Body

DeviceMessageCodec.cc
  -> 完整 Body <-> 4 字节网络序长度帧
```

一次完整发送在概念上是：

```text
Linux 采集结果
  -> ConfigSnapshotRequest
  -> buildConfigSnapshotRequest()
  -> key=value Body
  -> DeviceMessageCodec::encode()
  -> [4-byte length][Body]
  -> TCP byte stream
```

分层的价值是变化原因不同：数据模型会因业务字段变化，Body 编解码会因序列化格式变化，
长度帧只会因传输协议变化。三者独立后，未来把 `key=value` 换成 JSON 不需要改 TCP
半包/粘包处理，后续配置差异引擎也可以直接比较模型而不依赖网络连接。

列表不能在文本协议中凭空表达边界，因此当前使用 `dns_count`、`interface_count`、
`neighbor_count` 加索引字段。解析 count 后必须先检查上限，再 `reserve()` 和循环读取；
否则攻击者可以伪造极大的 count 消耗 CPU。解析器还拒绝 count 之外的索引字段，避免
发送方声称 `interface_count=0` 却偷偷附带 `interface_0_name`，造成不同实现对同一报文
产生不同理解。

采集时间使用 Unix epoch 秒而不是本地格式化时间，原因是设备和服务端可能处于不同时区，
epoch 更适合比较新旧顺序；日志展示时再转换为人类可读时间。

#### 4.1.2 采集模型为什么还需要 Adapter

`NetworkStatus` 是 Linux 采集层模型，字段来自 `/proc`、`getifaddrs()` 和系统时间；
`ConfigSnapshotRequest` 是协议层模型，字段要满足消息数量上限并携带业务 `device_id`。
虽然当前字段相似，也不直接让采集函数返回协议模型，而是使用：

```text
Linux files/API
  -> collectNetworkStatus()
  -> NetworkStatus
  -> ConfigSnapshotAdapter
  -> ConfigSnapshotRequest
  -> ConfigSnapshotProtocol
  -> key=value Body
```

这样单机诊断工具可以复用 `NetworkStatus` 而不依赖设备协议；未来协议字段改名或新增版本号，
也只需要调整 Adapter，不必修改 `/proc` 解析代码。Adapter 当前负责 device ID、epoch 时间、
默认路由成对约束和集合数量边界，并逐项复制接口与邻居结构。

邻居暂时读取 `/proc/net/arp`：ARP flags 的 `0x2` 表示地址解析完成，映射为
`complete/incomplete`。它不能宣称等同于 netlink 的 `NUD_REACHABLE`；如果后续需要
完整的 reachable/stale/delay/probe 状态，再把采集实现升级为 rtnetlink。

### 4.2 “TCP 已连接”不等于“设备在线”

项目中有两个阶段：

```text
TCP connected:
  sessionsByConnection_ 中存在 DeviceSession
  registered_ == false

register 成功:
  DeviceRegistry 中存在 device_id -> DeviceSession
  registered_ == true
```

这样可以拒绝未注册连接发送心跳，也可以在断开时区分未注册连接和在线设备。

### 4.3 重复 ID 拒绝

`DeviceRegistry::add()` 在同一把锁内完成：

```text
检查 device_id 是否存在
  -> 不存在才 completeRegistration()
  -> 插入 sessions_
```

这避免多个 IO 线程同时注册同一个 ID 时发生覆盖。

### 4.4 按连接身份删除

断开清理不是只按 `device_id` 删除，而是同时比较连接对象：

```cpp
it->second->connection().get() == connection.get()
```

原因：旧连接断开回调可能延迟到达，如果同 ID 已被新连接占用，只按 ID 会误删新会话。

### 4.5 心跳和超时下线

当前心跳路径：

```text
heartbeat frame
  -> parseHeartbeatRequest
  -> 校验已注册
  -> 校验 device_id 和 session 一致
  -> updateLastSeen(receiveTime)
  -> heartbeat_ack
```

当前超时路径：

```text
timerfd 到期
  -> EPollPoller::poll()
  -> Channel::handleEvent()
  -> TimerQueue::handleRead()
  -> DeviceServer::checkHeartbeatTimeouts()
  -> registry_.expiredSessions(now, timeoutSeconds)
  -> connection->forceClose()
```

边界：当前已经接入 `TimerQueue`，但还没有做复杂取消场景、跨线程压力和大量定时器性能测试。

### 4.6 设备状态上报

当前状态上报路径：

```text
status_report frame
  -> parseStatusReportRequest
  -> 校验已注册
  -> 校验 device_id 和 session 一致
  -> 校验数值字段格式
  -> updateStatus(request, receiveTime)
  -> status_ack
```

状态上报和心跳的关系：

- `heartbeat` 是轻量保活，只刷新 `lastSeen`。
- `status_report` 携带 CPU、内存、磁盘、温度和 uptime，也会刷新 `lastSeen`。
- TimerQueue 超时扫描仍然只看 `lastSeen`，不关心上一次活跃来自心跳还是状态上报。

### 4.7 Linux/树莓派设备 Agent

Stage 5 新增 `apps/device_agent/raspi_device_agent`，它和 `mock_device_agent` 的区别：

- `mock_device_agent` 发送命令行指定的固定数值，主要用于服务端协议测试。
- `raspi_device_agent` 读取真实 Linux 系统状态和网络配置，可以部署到树莓派或普通 Linux 设备上。

采集点：

- CPU 使用率不能只读一次 `/proc/stat`，必须读取两次采样并计算总时间差和空闲时间差。
- 内存使用率使用 `/proc/meminfo` 中的 `MemTotal` 和 `MemAvailable`。
- 磁盘使用率使用 `statvfs("/")`，这是 POSIX/Linux 常用文件系统容量接口。
- 温度优先读取 `/sys/class/thermal/thermal_zone0/temp`，普通虚拟机或 WSL 可能没有这个文件，所以用 `-1` 表示不可用。
- uptime 使用 `/proc/uptime` 的第一个字段。
- 配置快照使用独立的 `steady_clock` 调度点，避免系统时间校准导致周期提前或倒退；快照内容
  中的采集时间仍使用 Unix epoch，便于服务端比较新旧。
- 当前 Agent 按“发送一条请求、同步等待对应 ACK”工作，因此同一连接上不会出现心跳 ACK、
  状态 ACK 和配置 ACK 乱序；如果未来改为异步并发发送，需要加入 request ID 做响应关联。

设备端 Agent 当前直接使用 Linux socket，而不是复用服务端 muduo 网络库。原因是设备侧需求更简单：
它只需要主动连接、发送少量周期消息、断线重连；直接 socket 更容易在树莓派上独立编译和说明。
服务端仍然保留 muduo 风格网络库，用来体现 Reactor、epoll、Buffer、TimerQueue 和多连接管理能力。

## 5. 代码修改知识点总结

### 2026-06-18：新增学习文档

本次只新增文档：

- `docs/project-map.md`
- `docs/learning-notes.md`

涉及知识点：

- 如何从目录结构、构建目标、启动流程、事件循环、业务数据结构五个角度建立项目地图。
- 如何把网络库知识和设备管理应用层知识分开记录。
- 如何在文档中标注当前事实、能力边界和后续阅读路线。

### 当前工作区已体现的近期业务能力

以下内容来自当前源码状态，用于学习索引，不在本次文档创建中改动业务代码：

- `TcpConnection::forceClose()`：异常连接关闭要投递回所属 `EventLoop`，并用 `shared_from_this()` 保活。
- `DeviceProtocol` 心跳结构：新增 `HeartbeatRequest`、`parseHeartbeatRequest()`、`buildHeartbeatRequest()`、`buildHeartbeatAck()`。
- `DeviceSession::lastSeen()` 和 `expired()`：会话内部加锁读取和更新时间。
- `DeviceRegistry::expiredSessions()`：在锁内筛选超时会话，返回 `shared_ptr` 副本供锁外关闭。
- `TimerQueue`：使用 `timerfd` 把定时事件挂进 `epoll`，由 `EventLoop` 统一分发。
- `EventLoop::runAfter()` / `runEvery()`：对外提供一次性和重复定时任务接口。
- `DeviceServer::checkHeartbeatTimeouts()`：由 `runEvery()` 周期触发，扫描超时设备并调用 `forceClose()`。
- `DeviceProtocol` 状态结构：新增 `StatusReportRequest`、`parseStatusReportRequest()`、`buildStatusReportRequest()`、`buildStatusAck()`。
- `DeviceSession::updateStatus()`：保存每台设备的最新状态，并同步刷新 `lastSeen`。
- `DeviceServer::handleStatusReport()`：校验注册态、设备 ID 和数值字段，成功后返回 `status_ack`。
- `Timestamp::toString()` 使用 `localtime_r()`，减少多线程格式化时间风险。
- `apps/device_agent/SystemStatus.*`：采集真实 Linux CPU、内存、磁盘、温度和 uptime。
- `apps/device_agent/raspi_device_agent.cc`：设备侧连接、注册、周期心跳、状态/配置上报和断线重连。
- `DeviceProtocol::parseStatusReportRequest()`：允许 `temperature=-1`，表示设备侧没有可读温度传感器。
- `ConfigSnapshot.h`：定义设备配置快照、接口和邻居的纯数据模型。
- `ConfigSnapshotProtocol`：实现配置快照 Body 的严格编解码和 `config_snapshot_ack`。
- `ConfigSnapshotProtocolTest`：覆盖完整往返、空集合、模型非法值、畸形 count/索引和 ACK。
- `ConfigSnapshotAdapter`：把 `NetworkStatus` 逐字段转换为 `ConfigSnapshotRequest`。
- `NetworkStatus::parseArpNeighbors()`：解析 `/proc/net/arp` 并保留 complete/incomplete 语义。
- `DeviceSession::updateConfigSnapshot()`：在互斥锁内覆盖最新快照、记录服务端接收时间并刷新 `lastSeen`。
- `DeviceServer::handleConfigSnapshot()`：依次校验注册态、协议字段和设备身份，成功后保存并回复 ACK。
- `DeviceConfigSnapshotTest`：用真实回环 TCP 覆盖未注册、正常、身份不匹配和非法快照。
- `sendConfigSnapshot()`：串联真实采集、Adapter、协议编码、长度帧发送与 ACK 身份校验。
- `RaspiConfigSnapshotIntegrationTest.py`：实际启动 DeviceServer 与 Agent，验证真实 Linux
  网络配置完成端到端上报，不使用手工构造快照代替设备采集。
- `ExpectedNetworkConfig`：只描述需要长期保持的默认路由、DNS 和关键接口，不复制
  hostname、采集时间或 ARP 邻居等实际快照字段。
- `BaselineLoader`：服务端监听前按文件名加载 `.conf`，严格拒绝非法字段、重复接口和
  重复设备 ID；任一文件失败时不向调用者返回部分结果。
- `--baseline-dir`：未指定时保持原行为；指定后加载期望配置并启用服务端差异诊断。
- `ConfigDiffEngine`：纯业务函数比较期望配置和实际快照，稳定输出默认路由、有序 DNS、
  基线接口存在性/UP 状态和可选 IPv4 差异。
- 实际快照中的额外接口不属于基线约束，不生成差异；期望接口未声明 IPv4 时也不比较地址。
- `DeviceServer` 在保存合法快照后、发送 ACK 前同步调用差异引擎；缺少设备基线、一致和漂移
  分别输出结构化日志。当前没有状态机，因此相同漂移会随周期快照重复记录。

配置快照中的两个时间回答的是不同问题：`collectedAtEpochSeconds` 表示“设备何时采集”，
来自设备系统时钟；`receivedAt` 表示“服务端何时收到”，来自 Reactor 回调的 `receiveTime`。
网络延迟、离线重传或设备时钟漂移都会让二者不同。当前会话只保留最新一份快照，后续做
一致性比较时应以设备采集时间判断新旧，以服务端接收时间诊断链路延迟。

## 6. 易错点和调试经验

### 6.1 教学版网络库遗留点

- `Poller::hasChannel()` 在头文件声明，但 `src/Poller.cc` 实现被注释；`EventLoop::hasChannel()` 也声明但实现被注释。当前未使用，后续调用会有链接问题。
- `DefaultPoller.cc` 中如果设置环境变量 `MUDUO_USE_POLL` 会返回 `nullptr`，因为 poll 版本没有实现。
- `TcpServer::setThreadNum()` 内部有局部变量 `int numThreads_ = numThreads;`，遮蔽了成员变量；当前仍会把参数传给 `threadPool_`，但代码可读性容易误导。
- `Acceptor` 构造函数忽略 `reuseport` 参数，直接 `acceptSocket_.setReusePort(true)`。
- `Logger` 单例内部 `logLevel_` 是普通整数，多线程同时打日志时严格来说有数据竞争，输出也可能交错。

### 6.2 发送相关风险

- `TcpConnection::send()` 跨线程绑定 `buf.c_str()` 可能悬空；更稳妥的写法通常是复制 `std::string` 到回调中。
- `sendInLoop()` 直接 `write()` 后，未写完才进入 `outputBuffer_` 并关注 `EPOLLOUT`。
- `shutdown()` 不等于马上关闭 fd，它会等写缓冲清空后关闭写端。
- `forceClose()` 用于异常关闭，不适合替代所有正常关闭场景。
- `sendFileInLoop()` 当前采用继续 `queueInLoop()` 发送剩余数据的方式，后续如果用于大文件或慢连接，要重点检查忙等、偏移和背压。

### 6.3 协议解析风险

- 长度字段必须用网络序；忘记 `ntohl()` 会在小端机器上解析出错误长度。
- Body 长度为 0 当前被视为非法。
- 半包时不能提前 `retrieve()`，否则下次数据到来无法恢复完整帧。
- 非法长度后 Buffer 已经不可信，当前策略是 `retrieveAll()` 并关闭连接。
- `parseDeviceBody()` 拒绝重复字段，避免同一消息中多个 `device_id` 含义不明确。

### 6.4 设备管理并发风险

- `sessionsByConnection_` 和 `DeviceRegistry::sessions_` 是不同 map，含义不能混用。
- Registry 只表示在线设备，不保存未注册 TCP 连接。
- 删除在线设备必须同时匹配 `device_id` 和连接身份，避免旧连接误删新连接。
- `DeviceRegistry::summaries()` 在持有 Registry 锁时会调用 `DeviceSession` 方法并获取 Session 锁；后续新增代码要避免反向锁顺序造成死锁。
- 超时扫描拿到的是 `shared_ptr<DeviceSession>` 副本，关闭前又二次检查 `expired()`，可以降低刚收到心跳却被误关的概率。

### 6.5 Linux Agent 易错点

- 树莓派上的 Agent 连接电脑服务端时，`--host` 不能写 `127.0.0.1`，要写服务端电脑的局域网 IP。
- 服务端如果只监听 `127.0.0.1`，树莓派连不上；跨机器验证时服务端应监听 `0.0.0.0` 或具体局域网 IP。
- `/sys/class/thermal/thermal_zone0/temp` 不存在不是错误，普通 Linux 环境可用 `temperature=-1` 表示无温度数据。
- 设备端对端关闭后继续写可能收到 `SIGPIPE`，所以 Agent 和服务端一样忽略 `SIGPIPE`。
- 当前 Agent 是前台进程，适合学习和手动观察；真正部署时还需要 systemd、日志轮转、鉴权/TLS 和配置持久化。

### 6.6 测试和文档口径

- `apps/device_manager/README.md` 已写心跳、状态上报和真实 Linux Agent 接入相关说明。
- 当前 `apps/device_manager/tests/integration_test.py` 实际主要覆盖 Stage 1 注册和分帧场景，尚未自动覆盖 README 中列出的心跳与超时用例。
- `docs/resume_evidence.md` 是 Stage 1 简历证据，其中“未实现心跳”的口径和当前源码能力已有差异；阅读时要结合当前代码和 `apps/device_manager/README.md`。
- `Timestamp::secondsSinceEpoch()` 名称和实际语义一致，但底层字段仍叫 `microSecondsSinceEpoch_`，不要被字段名误导。

## 7. 调试清单

遇到连接收不到响应时：

1. 看 `DeviceMessageCodec::decode()` 是否因为半包没有产出消息。
2. 检查长度头是否用了 `htonl()`。
3. 检查 Body 是否为空或超过 64 KiB。
4. 检查 `type` 字段是否存在。
5. 检查服务端日志中的 `invalid_frame_length`、`unknown_message_type`、`rejected_frames`。

遇到在线设备数不归零时：

1. 看断开回调是否进入 `DeviceServer::onConnection()` 的 down 分支。
2. 看 Session 是否已注册，未注册连接不会进入 Registry。
3. 看 `DeviceRegistry::remove()` 是否因为连接对象不匹配而返回 false。
4. 看 Agent 是否还在 `hold-seconds` 期间保持连接。

遇到心跳超时不关闭时：

1. 确认启动参数 `--heartbeat-timeout-seconds` 大于 0。
2. 确认 `--heartbeat-scan-seconds` 大于等于 1。
3. 确认设备已经注册成功，否则不会在 Registry 中被扫描。
4. 看日志是否出现 `device_timeout`。
5. 看 `forceClose()` 是否投递到连接所属 `EventLoop`。

遇到 CTest 与 README 说法不一致时：

1. 先读 `apps/device_manager/tests/integration_test.py` 的实际断言。
2. 再读 `apps/device_manager/README.md` 的手动用例。
3. 把“已自动化测试”和“仅手动验证说明”分开记录。
