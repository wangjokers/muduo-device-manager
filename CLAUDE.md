# CLAUDE.md

本文档帮助 Claude Code (claude.ai/code) 理解本仓库的代码结构和约定。

## 构建与测试

```bash
# fresh 完整构建并运行 11 项 CTest；build-dev 必须不存在或为空
./scripts/verify_build.sh

# 已有 build-dev 的增量构建
./scripts/dev-build.sh

# 单独运行某个单元测试
./build-dev/apps/device_manager/device_message_codec_test
./build-dev/apps/device_manager/timer_queue_test
./build-dev/apps/device_manager/device_server_timeout_test

# 运行集成测试
python3 apps/device_manager/tests/integration_test.py \
  --server ./build-dev/apps/device_manager/device_server \
  --agent ./build-dev/apps/device_manager/mock_device_agent

# 运行示例服务器（共享库需要 LD_LIBRARY_PATH）
LD_LIBRARY_PATH=./build-dev/lib ./build-dev/example/testserver
LD_LIBRARY_PATH=./build-dev/lib ./build-dev/example/http_health_server
LD_LIBRARY_PATH=./build-dev/lib ./build-dev/example/framed_echo_server
```

所有新编译产物均在 `build-dev/`，库位于 `build-dev/lib/`；不得使用仓库中旧
`build/`、`lib/` 或 `example/` 二进制判断当前源码状态。

## 总体架构

### 两层结构：网络核心 + 设备应用

**网络核心层** (`include/` + `src/`)：基于 muduo 风格的 C++11 Reactor 网络库。默认单线程事件循环，支持 `one loop per thread` 多 IO 线程模式。

**设备应用层** (`apps/device_manager/`)：在核心库之上构建的边缘设备状态采集与配置一致性平台。

### Reactor 事件循环

```
EventLoop::loop()
  -> Poller::poll()               // epoll_wait 等待事件
  -> Channel::handleEvent()       // 分发读/写/关闭等事件到回调
  -> doPendingFunctors()          // 执行跨线程投递的任务队列
```

每个 `EventLoop` 拥有一个 `Poller`（epoll）、一个 `TimerQueue`（基于 timerfd）、以及一个 `wakeupFd`（eventfd，用于跨线程唤醒）。

### 核心类一览

| 类 | 职责 |
|---|---|
| `EventLoop` | Reactor 事件循环，驱动 poll + 事件分发 + 跨线程任务执行 |
| `Channel` | 封装一个 fd 及其感兴趣的事件和对应的回调 |
| `Poller` / `EPollPoller` | IO 多路复用抽象层（epoll 实现） |
| `Acceptor` | 监听 socket，接受新连接 |
| `TcpServer` | 服务器对外接口：acceptor + 线程池 + 连接表 |
| `TcpConnection` | 单条 TCP 连接：状态机、输入/输出缓冲区、读写关闭 |
| `Buffer` | 带 prependable 空间的非连续读写缓冲区 |
| `TimerQueue` | 基于 Linux `timerfd` + `std::set` 按到期时间排序的定时器管理 |
| `EventLoopThreadPool` | 轮询算法将连接分发到各个 sub-EventLoop |
| `Logger` | 基础日志宏（FATAL / ERROR / INFO / DEBUG） |

### 多 Reactor 线程模型

```
mainLoop (Acceptor: 监听 listen fd)
    |
    |-- 轮询分配 --> subLoop1 (EventLoop，管理部分 TcpConnection)
    |-- 轮询分配 --> subLoop2 (EventLoop，管理部分 TcpConnection)
    |-- 轮询分配 --> subLoop3 (EventLoop，管理部分 TcpConnection)
```

每条连接在其生命周期内固定属于一个 EventLoop。跨线程操作通过 `EventLoop::runInLoop()` / `queueInLoop()` 实现——向目标 loop 的 eventfd 写入数据，唤醒其 epoll_wait。

### 设备应用层数据入站链路

```
TcpServer / TcpConnection / Buffer     (网络核心层：连接管理、字节流)
        |
DeviceMessageCodec                     (长度字段分帧：[4字节网络序 Body长度][Body])
        |
DeviceProtocol                         (Body 解析：key=value 逐行格式，提取 type/device_id 等)
        |
DeviceServer                           (业务逻辑：注册、心跳、会话生命周期)
        |
DeviceSession + DeviceRegistry         (连接级会话、线程安全的设备在线表)
```

### 定时器机制

- `TimerQueue` 使用 Linux `timerfd_create(CLOCK_MONOTONIC)` 将定时任务转化为文件描述符的可读事件，统一纳入 epoll 事件循环。
- 定时器按到期时间存储在 `std::set<std::pair<Timestamp, Timer*>>` 中。
- 对外接口：`EventLoop::runAt()`（绝对时间）、`runAfter()`（相对秒数）、`runEvery()`（重复定时器）。
- 设备应用层的心跳超时扫描依赖 `runEvery()` 在主 EventLoop 上定期执行。

### 关键设计决策

- **每个线程唯一一个 EventLoop**：通过 `__thread EventLoop* t_loopInThisThread` 防止同一线程创建多个 EventLoop。
- **跨线程调用安全**：`EventLoop::runInLoop()` 检查线程身份；若在非所属线程调用，则将回调加入队列并通过 `eventfd` 唤醒目标线程。
- **TcpConnection::forceClose()**：在原始 muduo 基础上新增的线程安全强制关闭接口，用于心跳超时等场景。通过 `queueInLoop()` 将关闭操作投递到连接所属 EventLoop。
- **编解码分离**：`DeviceMessageCodec` 只处理 TCP 分帧；`DeviceProtocol` 处理业务字段解析。后续将 Body 格式改为 JSON 时只需替换协议层。
- **DeviceRegistry 线程安全**：所有读写操作由 `std::mutex` 保护，因为多个 IO 线程可能同时注册/注销设备。
- **无 JSON 库依赖**：Body 使用 key=value 逐行格式，JSON 支持待后续添加。
- **sendfile 零拷贝**：`TcpConnection::sendFile()` / `sendFileInLoop()` 支持通过 `sendfile` 系统调用直接发送文件内容。
