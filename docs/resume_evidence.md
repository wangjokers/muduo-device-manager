# Stage 1 简历证据

项目：边缘设备状态采集与配置一致性平台

记录日期：2026-06-15（下文 Stage 1 保留历史口径；2026-09-13 补测见文末）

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

Stage 1 当时仓库没有 `TcpClient`、`TimerQueue` 或 JSON 库。Mock Agent 因此使用 Linux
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


## 2026-09-13 面试收尾性能补测

本节补充上文 Stage 1 历史记录，不把已有 EventLoop、epoll、TcpServer、TcpConnection、Buffer 和 I/O 线程池写为本轮新增。项目后续已增加 TimerQueue 等能力，上文“当时没有”只描述 2026-06-15 状态。

本轮新增工作是 Logger 最小并发正确性修复、复用压测 runner 的同进程多轮核验、退出采样竞态修复及性能证据整理；未增加业务功能，也未部署树莓派。

简历候选描述（按岗位篇幅选择）：

1. 基于已有 muduo 风格 TCP 网络库构建设备管理应用，复用真实协议压测工具验证 500 条模拟长连接；在 PC WSL2 同机回环、60 s 稳态条件下实际完成 1,000 请求/s，ACK RTT P99 0.924 ms，无错误或漏发。
2. 扩展已有压测 runner，完成同一服务端进程 30.46 分钟、50 轮各 500 设备的注册/上报/正常断开验证，累计 353,713 请求与 ACK 一致，每轮在线清空、fd 从 516 回到 16，并记录 RSS 随轮次变化。
3. 修复 Logger 共享调用级别的数据竞争和日志交错，通过级别参数化与整条同步输出互斥完成最小修复，8 线程、16,000 条日志完整性/级别核验及 14 项 CTest 通过。

限制：0.5 秒档完成约 1,999.967 请求/s，但有 1 次漏发及 1 条窗口外 ACK，按零漏发规则停止，0.2 秒未执行。这不能作为最大吞吐或服务端饱和证据。首次持续测试在第 19 轮遇到采样器退出竞态；修复后从新进程重新计满 30 分钟，失败记录保留。最终关闭后 RSS 为 6,600→6,752 KiB，不据此判断泄漏，也不写“无内存泄漏”。无修改前后 A/B 性能提升证据，不写真实树莓派接入或生产容量。

环境、代码/工作区版本、完整命令、逐轮表和原始证据路径见 [本机性能补测](performance-supplement-2026-09-13.md)，可随代码保存的数据见 [2026-09-13 JSON](performance-results/2026-09-13.json)。


## 2026-09-14 树莓派真实设备正常通信证据

候选描述：基于已有 TCP 网络库与设备管理应用，在 ARM64 树莓派本机编译运行真实 Linux Agent，完成到 PC/WSL 服务端约 30 分 7 秒的注册、心跳、系统状态和网络配置上报验证；两端日志共 778 次成功请求/ACK 按类型对齐，61 次配置基线诊断一致，主动停止后服务端在线记录清空。

本轮是已有业务的真实设备部署与验证，不是新增 Reactor/网络库或新增心跳实现。尚未完成配置差异、短时断网和服务端重启恢复验证；未测实机 RTT；断开后的较晚 fd 采样为 16，但没有连接前 fd 样本，不写自动恢复通过或无内存泄漏。详见 [真实设备阶段报告](raspi-e2e-2026-09-14.md)。
