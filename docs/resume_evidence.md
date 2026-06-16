# Stage 1 简历证据

项目：边缘设备状态采集与配置一致性平台

记录日期：2026-06-15

## 已有网络库能力

下列能力在本轮开始前已经存在。本轮应用复用了它们，不把它们列为个人新增业务实现。

| 能力 | 真实文件路径 | 本应用中的用途 |
|---|---|---|
| EventLoop | `include/EventLoop.h`, `src/EventLoop.cc` | 驱动服务端 Reactor 事件循环 |
| epoll | `include/EPollPoller.h`, `src/EPollPoller.cc` | 等待并分发 socket IO 事件 |
| TcpServer | `include/TcpServer.h`, `src/TcpServer.cc` | 监听端口、接收连接、分配 IO loop |
| TcpConnection | `include/TcpConnection.h`, `src/TcpConnection.cc` | 连接读写、发送响应、关闭写端 |
| Buffer | `include/Buffer.h`, `src/Buffer.cc` | 保存未消费字节，支持半包和粘包解析 |
| IO 线程池 | `include/EventLoopThreadPool.h`, `src/EventLoopThreadPool.cc` | 以 3 个 subloop 处理多连接回调 |
| 连接回调类型 | `include/Callbacks.h` | 接入连接、消息和断开事件 |

当前仓库没有 `TcpClient`、`TimerQueue` 或 JSON 库。Mock Agent 因此使用 Linux
原生 socket，Body 使用 `key=value` 行格式。

网络核心原本只有关闭写端的 `TcpConnection::shutdown()`。为满足非法协议连接必须
主动释放的要求，本轮在 `include/TcpConnection.h`、`src/TcpConnection.cc` 最小新增
`forceClose()`，把关闭动作投递到连接所属 EventLoop；集成测试覆盖了该路径。

## 本轮个人新增业务能力

| 新增能力 | 代码文件 |
|---|---|
| 4 字节网络序长度字段协议 | `apps/device_manager/DeviceMessageCodec.h/.cc` |
| 半包保留、粘包循环解析、64 KiB 上限 | `apps/device_manager/DeviceMessageCodec.cc` |
| Body 字段解析与响应构造 | `apps/device_manager/DeviceProtocol.h/.cc` |
| 设备接入和注册处理 | `apps/device_manager/DeviceServer.h/.cc` |
| 单连接设备会话 | `apps/device_manager/DeviceSession.h/.cc` |
| 线程安全在线设备表 | `apps/device_manager/DeviceRegistry.h/.cc` |
| 重复设备 ID 拒绝 | `DeviceServer::handleRegister`, `DeviceRegistry::add` |
| 按连接匹配的断开清理 | `DeviceServer::onConnection`, `DeviceRegistry::remove` |
| Linux socket Mock Agent | `apps/device_manager/mock_device_agent.cc` |
| Codec 和集成验证 | `apps/device_manager/tests/` |
| 非法连接立即关闭入口 | `include/TcpConnection.h`, `src/TcpConnection.cc` |

## 可验证证据

### 构建

```bash
cmake -S . -B build
cmake --build build -j2
```

实际结果：GCC 9.4.0 下 `muduo_core`、`device_manager_core`、`device_server`、
`mock_device_agent` 和 `device_message_codec_test` 均构建成功。

### Codec

代码：`apps/device_manager/DeviceMessageCodec.h/.cc`

测试：`apps/device_manager/tests/DeviceMessageCodecTest.cc`

```bash
./build/apps/device_manager/device_message_codec_test
```

实际结果：

```text
DeviceMessageCodec tests passed: 6 scenarios
```

覆盖完整单帧、分段 header/body、两帧粘包、尾部残留、零长度、超长消息和编码边界。

### 端到端注册

代码：`DeviceServer.cc`、`DeviceSession.cc`、`DeviceRegistry.cc`

测试：`apps/device_manager/tests/integration_test.py`

```bash
python3 apps/device_manager/tests/integration_test.py \
  --server ./build/apps/device_manager/device_server \
  --agent ./build/apps/device_manager/mock_device_agent
```

实际结果：

```text
integration passed: max_concurrent_devices=5 successful_registrations=10
duplicate_rejected=1 partial_frame=1 sticky_frames=2
sent_valid_frames=12 parsed_frames=12 invalid_lengths_closed=2
final_online_devices=0
```

证据解释：

- 5 个不同 ID 的 Agent 同时注册，服务端日志达到 `online_devices=5`；
- 两个相同 ID 的 Agent 中，后注册者收到 `reason=duplicate_device_id`；
- 半包第一次发送后未收到响应，补齐数据后收到成功 ACK；
- 一次发送两个完整帧，收到独立的 `register_ack` 和 `error`；
- 长度 0 和 65537 的连接均收到 EOF，服务端进程继续接收正常设备；
- 所有 Agent 退出后日志恢复为 `online_devices=0`；
- 12 个有效帧全部进入业务消息回调，没有残留错帧。

### CTest

```bash
cd build
ctest --output-on-failure
```

实际结果：2/2 测试通过，总耗时约 3.65 秒。

## 简历候选描述

1. 基于已有 muduo 风格 TCP 网络库实现边缘设备接入服务，通过 DeviceSession 和加锁 DeviceRegistry 管理注册态及在线设备，实测 5 个 Mock Agent 并发注册成功且全部断开后在线数恢复为 0。
2. 设计 4 字节网络序长度字段协议，在应用层 Buffer 上实现半包保留、粘包循环拆帧和 64 KiB 长度校验；6 组 Codec 场景全部通过，端到端发送的 12 个有效帧均被解析。
3. 实现设备注册 ACK、重复 device_id 拒绝和按连接身份清理，使用 Linux socket Agent 与自动化脚本验证重复注册拒绝 1 次、两类非法长度连接均关闭，且异常连接不影响后续正常设备注册。

## 口径限制

本轮没有实现 JSON、心跳、状态采集、配置差异检测、持久化或性能压测。
简历中不应写“生产级”“高性能”“万级连接”，也不应把原网络库模块描述为本轮新增。
