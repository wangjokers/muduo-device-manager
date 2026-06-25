# muduo-core 网络库架构梳理

本文档梳理当前 `muduo-core` 项目的核心网络模块和调用关系，为后续在此基础上实现 E1 配置生效一致性校验服务做准备。

## 1. 项目结构

当前网络库主要分为三层：

- `include/`：对外头文件，定义 `EventLoop`、`Channel`、`TcpServer`、`TcpConnection`、`Buffer` 等核心接口。
- `src/`：网络库实现，封装 epoll、socket、线程、连接生命周期、缓冲区读写等逻辑。
- `example/`：示例程序，当前已有 EchoServer，本次新增最小 HTTP Health Server。

核心模块位置：

| 模块 | 头文件 | 实现文件 | 职责 |
|---|---|---|---|
| `EventLoop` | `include/EventLoop.h` | `src/EventLoop.cc` | Reactor 事件循环，持有 Poller，分发活跃 Channel |
| `Channel` | `include/Channel.h` | `src/Channel.cc` | fd 与事件回调的封装 |
| `Poller` | `include/Poller.h` | `src/Poller.cc` | IO 复用抽象基类 |
| `EPollPoller` | `include/EPollPoller.h` | `src/EPollPoller.cc` | epoll 实现 |
| `Acceptor` | `include/Acceptor.h` | `src/Acceptor.cc` | 监听 socket，接受新连接 |
| `TcpServer` | `include/TcpServer.h` | `src/TcpServer.cc` | 对外服务器封装，管理连接和线程池 |
| `TcpConnection` | `include/TcpConnection.h` | `src/TcpConnection.cc` | 单条 TCP 连接的读写和关闭 |
| `Buffer` | `include/Buffer.h` | `src/Buffer.cc` | 输入/输出缓冲区 |
| `TimerQueue` | `include/TimerQueue.h` | `src/TimerQueue.cc` | 基于 timerfd 的 EventLoop 定时器队列 |
| `EventLoopThreadPool` | `include/EventLoopThreadPool.h` | `src/EventLoopThreadPool.cc` | one loop per thread 线程池 |
| `Logger` | `include/Logger.h` | `src/Logger.cc` | 基础日志宏 |

## 2. Reactor 模型

当前项目采用 Reactor 模型：

```text
EventLoop::loop()
  -> Poller::poll()
  -> EPollPoller::epoll_wait()
  -> 返回活跃 Channel 列表
  -> Channel::handleEvent()
  -> 调用读/写/关闭/错误回调
```

其中：

- `EventLoop` 是事件循环的调度者。
- `Poller` 是 IO 复用抽象。
- `EPollPoller` 使用 Linux `epoll` 实现事件等待。
- `Channel` 表示一个 fd 及其感兴趣的事件和回调。

应用层不直接操作 epoll，而是通过 `TcpServer` 注册连接回调、消息回调和写完成回调。

定时器也走同一条 Reactor 路径：

```text
EventLoop::runEvery()
  -> TimerQueue::addTimer()
  -> timerfd_settime()
  -> epoll_wait() 返回 timerfd 对应 Channel
  -> Channel::handleEvent()
  -> TimerQueue::handleRead()
  -> 执行到期回调
```

这意味着 socket 读写事件和定时事件都被 `EventLoop` 统一调度。

## 3. EventLoop 和 Channel 的关系

`EventLoop` 持有一个 `Poller`，`Poller` 内部维护 fd 到 `Channel*` 的映射。

`Channel` 不拥有 fd，只负责描述：

- fd；
- 关注的事件 `events_`；
- 实际发生的事件 `revents_`；
- 读、写、关闭、错误回调；
- 所属 `EventLoop*`。

调用关系：

```text
Channel::enableReading()
  -> Channel::update()
  -> EventLoop::updateChannel()
  -> Poller::updateChannel()
  -> EPollPoller::update()
  -> epoll_ctl()
```

当 epoll 返回事件时：

```text
EPollPoller::fillActiveChannels()
  -> activeChannels.push_back(channel)
EventLoop::loop()
  -> channel->handleEvent()
  -> readCallback_ / writeCallback_ / closeCallback_ / errorCallback_
```

`TcpConnection` 创建后会调用 `channel_->tie(shared_from_this())`，避免连接对象已经释放但 Channel 回调仍被触发的问题。

## 4. 连接生命周期

连接建立流程：

```text
main()
  -> 创建 EventLoop
  -> 创建 TcpServer
  -> TcpServer::start()
  -> Acceptor::listen()
  -> listenfd 注册到 baseLoop

客户端连接到来
  -> acceptChannel_ 可读
  -> Acceptor::handleRead()
  -> Socket::accept()
  -> TcpServer::newConnection()
  -> EventLoopThreadPool::getNextLoop()
  -> 创建 TcpConnection
  -> TcpConnection::connectEstablished()
  -> Channel::enableReading()
```

数据读取流程：

```text
connfd 可读
  -> TcpConnection::handleRead()
  -> inputBuffer_.readFd()
  -> messageCallback_(conn, &inputBuffer_, receiveTime)
  -> 应用层处理请求
```

数据发送流程：

```text
应用层 conn->send(response)
  -> TcpConnection::sendInLoop()
  -> 优先直接 write()
  -> 未写完则追加到 outputBuffer_
  -> Channel::enableWriting()
  -> 后续 EPOLLOUT 触发 TcpConnection::handleWrite()
```

连接关闭流程：

```text
对端关闭或应用调用 shutdown()
  -> TcpConnection::handleClose() 或 shutdownInLoop()
  -> TcpServer::removeConnection()
  -> TcpServer::removeConnectionInLoop()
  -> TcpConnection::connectDestroyed()
  -> Channel::disableAll()
  -> Channel::remove()
```

## 5. Buffer 读写流程

`Buffer` 使用一个 `std::vector<char>` 管理连续内存，维护两个下标：

- `readerIndex_`：可读数据起点；
- `writerIndex_`：可写数据起点。

内存布局：

```text
| prependable | readable | writable |
              ^          ^
        readerIndex  writerIndex
```

读 socket：

```text
TcpConnection::handleRead()
  -> Buffer::readFd()
  -> readv(fd, vec, iovcnt)
  -> 优先写入 Buffer 可写区
  -> Buffer 空间不足时临时写入栈上 extrabuf
  -> 再 append 到 Buffer
```

写 socket：

```text
TcpConnection::handleWrite()
  -> Buffer::writeFd()
  -> write(fd, peek(), readableBytes())
  -> retrieve(n)
  -> 写完后 disableWriting()
```

这个设计避免频繁扩容，同时支持应用层发送速度快于内核发送速度的场景。

## 6. one loop per thread 线程模型

`EventLoopThreadPool` 实现 one loop per thread：

- baseLoop 运行在主线程，主要负责监听和接受新连接。
- 当 `setThreadNum(n)` 大于 0 时，线程池创建 n 个 `EventLoopThread`。
- 每个 `EventLoopThread` 在线程函数中创建一个独立 `EventLoop`。
- 新连接通过 `getNextLoop()` 轮询分配给某个 subLoop。

简化模型：

```text
baseLoop(main thread)
  -> Acceptor 监听 listenfd
  -> accept 新连接
  -> round-robin 选择 subLoop

subLoop(worker thread)
  -> 管理 TcpConnection 的 connfd
  -> 处理读写事件
```

跨线程投递任务通过：

```text
EventLoop::queueInLoop()
  -> pendingFunctors_
  -> EventLoop::wakeup()
  -> eventfd 唤醒目标 loop
  -> EventLoop::doPendingFunctors()
```

## 7. 当前能力边界

当前网络库已经具备构建 TCP 服务的基础能力：

- 非阻塞 socket；
- epoll Reactor；
- TCP 服务端；
- 多连接管理；
- IO 线程池；
- `timerfd` 定时器队列；
- 输入/输出缓冲区；
- 基础日志。

当前尚未提供：

- 完整 HTTP 请求解析；
- HTTP 路由；
- JSON 解析和序列化；
- 业务层状态模型；
- E1 Monitor/CLI 解析；
- verify 规则引擎。

因此第一阶段适合先在 `example/` 中实现一个最小 HTTP Health Server，验证网络库可以承载 HTTP/JSON 风格服务。后续再逐步扩展 `/status` 和 `/verify`，不要一开始把 JSON、CLI 解析和业务规则全部塞进网络库核心层。

## 8. 小型应用层扩展

### HTTP Health Server

`example/http_health_server.cc` 复用 `TcpServer` 的连接回调和消息回调。请求数据先进入 `TcpConnection` 的输入 `Buffer`，应用层等待 `\r\n\r\n` 完整到达后，再解析简单 GET 请求；因此 TCP 半包不会被提前当作错误请求处理。

该示例只支持 `GET /health`，未知路径返回 404，无法识别的请求返回 400。连接数、累计连接数、累计请求数和解析失败数由示例内的原子变量维护，没有把指标职责加入 `TcpServer` 或 `TcpConnection`。

### LengthHeaderCodec

`LengthHeaderCodec` 使用以下帧格式：

```text
4 字节网络字节序 Body Length + Body
```

消息回调每次触发时，Codec 从 `Buffer::peek()` 查看长度字段：

- 不足 4 字节时保留数据，等待后续数据；
- Body 尚未完整时不消费当前帧；
- 帧完整时消费长度和 Body，并触发一次消息回调；
- Buffer 中仍有数据时继续循环，从而拆分粘连的多个消息；
- 长度为 0 或超过上限时触发错误回调并关闭写端。

`example/framed_echo_server.cc` 只处理完整消息的回显和应用层指标，消息边界逻辑没有写死在 EchoServer 中。

### 当前阶段的协议边界

当前只建立可靠的 TCP 消息边界和最小可观测入口，不直接实现 ISUP 或 SIP。消息分帧解决的是传输层字节流如何还原成独立消息，而 ISUP 参数、SIP 事件、呼叫状态和协议映射属于更高层业务模型，二者应保持独立。

后续可以在 Codec 的完整消息回调之后逐层接入：

- `IsupMessage`：承载简化的消息类型和参数；
- `CallSession`：维护单次呼叫上下文；
- `CallStateMachine`：约束状态迁移和异常事件；
- `ProtocolMapper`：把内部呼叫事件映射到目标协议事件。
