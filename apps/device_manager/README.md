# 边缘设备状态采集与配置一致性平台 - Stage 5

## 项目目标

Stage 5 在现有 muduo 风格网络库之上完成设备接入、注册、心跳保活、超时下线、状态上报和真实 Linux Agent 接入闭环：

- 设备通过 TCP 连接到 `DeviceServer`；
- 应用层按长度字段恢复消息边界；
- Mock Device Agent 发送注册信息并接收 `register_ack`；
- 注册成功的会话进入在线设备表；
- 设备发送 `heartbeat` 刷新 `lastSeen` 并接收 `heartbeat_ack`；
- 服务端通过 `TimerQueue` 周期扫描超时设备并关闭连接；
- 设备发送 `status_report` 上报最新运行状态并接收 `status_ack`；
- `raspi_device_agent` 可在树莓派或普通 Linux 上采集真实系统状态并周期上报；
- `raspi_device_agent` 周期采集 hostname、默认路由、DNS、接口和邻居并上报配置快照；
- 重复 `device_id` 被拒绝；
- 连接断开后按连接身份清理在线状态。

当前已实现设备接入、注册、心跳、TimerQueue 超时下线、状态上报和 Linux 设备侧 Agent。
`config_snapshot` 已完成纯数据模型、Body 编解码和 ACK 格式；设备侧也已完成真实
`NetworkStatus` 到 `ConfigSnapshotRequest` 的转换和周期发送。DeviceServer 校验并接收快照，
`DeviceSession` 线程安全地保存最新一份快照并返回 ACK，Agent 校验 ACK。当前已经完成
真实 Linux 设备到服务端的内存态配置快照上报闭环，但仍不包含配置下发或持久化。
服务端现可通过 `--baseline-dir` 在启动时加载按设备 ID 区分的期望网络配置基线；当前阶段
已将纯业务 `ConfigDiffEngine` 接入快照处理链路，能输出基线缺失、配置一致和逐字段漂移结果。
未传 `--baseline-dir` 时跳过诊断，原有保存和 ACK 行为保持不变。

通过 `--web-port` 可启用本机 HTTP 管理页面，展示设备在线状态、运行指标、网络快照和字段差异，
并编辑当前进程内的预期 DNS。设备上报仍使用原 TCP 协议；操作预期 DNS 不修改设备网络。
启动、接口、自动化验证与面试演示见 [HTTP 管理与演示](../../docs/management-http.md)。

## 架构与边界

```text
Mock Device Agent
  -> TCP
  -> TcpServer / TcpConnection / Buffer
  -> DeviceMessageCodec
  -> DeviceProtocol
  -> DeviceServer
  -> DeviceSession + DeviceRegistry
```

真实树莓派/Linux 设备接入时，把上图左侧的 `Mock Device Agent` 换成 `apps/device_agent/raspi_device_agent`。

网络库负责 epoll Reactor、连接生命周期、IO 线程池和字节缓冲。
`apps/device_manager` 负责消息分帧、Body 解析、设备会话和在线设备表。
`tcp_lab/` 是独立学习实验目录，用来手动观察 socket、epoll、LT/ET、半包粘包和 4 字节长度字段。
主工程不依赖 `tcp_lab/`，后续业务开发应继续基于现有的 `TcpServer`、`TcpConnection`、`Buffer` 和
`DeviceMessageCodec`，不要把 `tcp_lab/` 里的 `accept`、`epoll_wait`、`recv/send` 示例复制成第二套网络框架。
网络核心原本只有优雅关闭写端的 `shutdown()`。为确保非法长度和心跳超时连接不等待对端退出，
项目为 `TcpConnection` 增加线程安全的 `forceClose()`，将实际关闭投递到连接所属
EventLoop；心跳、`lastSeen` 和超时扫描逻辑均位于应用层。

仓库没有现成 JSON 库，因此 Body 暂时使用逐行 `key=value` 格式。
Codec 与 Body 解析已解耦，后续可以替换为 JSON；当前实现和简历描述均不声称支持 JSON。

## 消息协议

每个 TCP 消息帧：

```text
+-------------------------------+------------------+
| uint32_t Body Length (网络序) | Body             |
+-------------------------------+------------------+
| 4 bytes                       | Body Length bytes|
+-------------------------------+------------------+
```

- Body 长度必须在 `1..65536` 字节内；
- 不足一帧的数据保留在 `Buffer` 中；
- 同一 Buffer 中的多个完整帧通过循环逐一解析；
- 长度为 0 或大于 64 KiB 时记录错误并立即关闭异常连接。

注册请求：

```text
type=register
device_id=device-001
device_type=edge-sensor
software_version=1.0.0
```

成功响应：

```text
type=register_ack
status=ok
device_id=device-001
online_devices=1
```

重复 ID 响应包含：

```text
status=rejected
reason=duplicate_device_id
```

心跳请求：

```text
type=heartbeat
device_id=device-001
```

心跳响应：

```text
type=heartbeat_ack
status=ok
device_id=device-001
server_time=2026/06/18 12:00:00
```

状态上报请求：

```text
type=status_report
device_id=device-001
cpu_usage=12.5
memory_usage=45.0
disk_usage=60.2
temperature=48.6
uptime_seconds=3600
```

状态上报响应：

```text
type=status_ack
status=ok
device_id=device-001
server_time=2026/06/24 12:00:00
```

配置快照请求：

```text
type=config_snapshot
device_id=raspi-001
hostname=raspberrypi
collected_at_epoch_seconds=1785686400
default_route_dev=eth0
default_route_via=192.168.1.1
dns_count=2
dns_0=192.168.1.1
dns_1=1.1.1.1
interface_count=1
interface_0_name=eth0
interface_0_up=true
interface_0_ipv4=192.168.1.20
neighbor_count=1
neighbor_0_ip=192.168.1.1
neighbor_0_mac=02:00:00:00:00:01
neighbor_0_interface=eth0
neighbor_0_state=complete
```

配置快照响应格式：

```text
type=config_snapshot_ack
status=ok
device_id=raspi-001
server_time=2026/08/02 12:00:00
```

协议层约束：DNS 最多 8 个、接口最多 64 个、邻居最多 256 个；列表通过
`*_count` 和从 0 开始的索引字段编码。默认路由的接口和网关必须同时存在或同时缺失，
接口 UP 状态只接受 `true`/`false`。解析器拒绝超过声明 count 的隐藏字段和换行、
回车、`=` 分隔符注入，并校验 IPv4/IPv6 DNS、IPv4 路由/接口/邻居地址及标准
六字节冒号分隔 MAC 格式。

## 注册流程

1. 连接建立时创建未注册的 `DeviceSession`。
2. `DeviceMessageCodec` 从连接输入 `Buffer` 中恢复完整 Body。
3. `DeviceProtocol` 解析 `type` 和注册字段。
4. `DeviceRegistry::add` 在互斥锁保护下检查重复 ID。
5. 注册成功后会话才进入在线设备表，并返回 `register_ack`。
6. 注册成功、收到合法心跳或收到合法状态上报时更新 `DeviceSession::lastSeen`。
7. 心跳必须来自已注册连接，且 `device_id` 必须与会话注册 ID 一致。
8. 状态上报必须来自已注册连接，且 `device_id` 必须与会话注册 ID 一致。
9. `TimerQueue` 定期查找超过心跳超时时间的会话，并通过 `forceClose()` 关闭连接。
10. 连接断开时，Registry 仅在设备 ID 和连接对象同时匹配时删除会话。

配置快照处理流程：

1. 未注册连接发送 `config_snapshot` 时返回 `unregistered_device`。
2. `ConfigSnapshotProtocol` 校验字段、数量、索引以及 IP/MAC 等语义。
3. 快照 `device_id` 必须与当前已注册会话一致。
4. 合法快照覆盖 `DeviceSession` 中的上一份快照，并记录服务端接收时间、刷新 `lastSeen`。
5. 服务端返回 `config_snapshot_ack`；当前数据仅保存在内存，连接结束后不会持久化。

## 期望配置基线（第一阶段）

服务端可在监听端口前加载一个基线目录。目录中的普通 `.conf` 文件按文件名排序读取，
每个文件使用严格的 `key=value` 格式并描述一台设备：

```text
device_id=raspi-001
default_route_dev=wlan0
default_route_via=192.168.22.26
dns_count=1
dns_0=192.168.22.26
interface_count=1
interface_0_name=wlan0
interface_0_up=true
interface_0_ipv4=192.168.22.100
```

`device_id`、`dns_count` 和 `interface_count` 必填；默认路由的接口和网关必须同时出现，
接口 IPv4 可省略。DNS 最多 8 个、接口最多 64 个，加载器拒绝非法 IP、重复设备 ID、
重复接口、未知字段、隐藏索引和非 `true/false` 的接口状态。示例见
`config/baselines/raspi-001.conf.example`。

启动时指定目录：

```bash
./build/apps/device_manager/device_server \
  --host 0.0.0.0 \
  --port 9000 \
  --threads 3 \
  --baseline-dir ./config/baselines
```

加载失败时服务端打印 `baseline_load_failed` 并在开始监听前退出。未传
`--baseline-dir` 时行为与原来完全相同。当前基线只保存在 `DeviceServer` 内存中，
`ConfigDiffEngine` 在合法快照保存后同步生成字段级差异；当前没有漂移/恢复状态或日志去重。

诊断日志格式：

```text
config_baseline_missing device_id=raspi-002
config_consistent device_id=raspi-001
config_drift device_id=raspi-001 differences=2
config_difference device_id=raspi-001 field=dns expected=[192.168.1.1] actual=[8.8.8.8]
```

## 编译

```bash
cmake -S . -B build
cmake --build build -j2
```

生成目标：

```text
build/apps/device_manager/device_server
build/apps/device_manager/mock_device_agent
build/apps/device_manager/device_message_codec_test
build/apps/device_manager/config_snapshot_protocol_test
build/apps/device_manager/baseline_loader_test
build/apps/device_manager/config_diff_engine_test
build/apps/device_manager/device_config_snapshot_test
build/apps/device_agent/raspi_device_agent
build/apps/device_agent/system_status_test
```

## 运行

启动服务端：

```bash
./build/apps/device_manager/device_server \
  --host 127.0.0.1 \
  --port 9000 \
  --threads 3 \
  --heartbeat-timeout-seconds 30 \
  --heartbeat-scan-seconds 5
```

启动一个 Agent：

```bash
./build/apps/device_manager/mock_device_agent \
    --host 127.0.0.1 \
    --port 9000 \
    --device-id device-001 \
    --heartbeat-count 3 \
    --heartbeat-interval-ms 1000 \
    --status-count 2 \
    --status-interval-ms 1000 \
    --hold-seconds 5
```

启动真实 Linux/树莓派 Agent：

```bash
./build/apps/device_agent/raspi_device_agent \
  --host 127.0.0.1 \
  --port 9000 \
  --device-id raspi-local-001 \
  --heartbeat-interval-ms 5000 \
  --status-interval-ms 5000 \
  --config-interval-ms 30000 \
  --reconnect-interval-ms 3000
```

如果服务端和树莓派不在同一台机器，服务端建议监听 `0.0.0.0` 或局域网 IP，Agent 的
`--host` 填服务端所在机器的局域网地址。

同时启动 5 个不同设备：

```bash
for i in 1 2 3 4 5; do
  ./build/apps/device_manager/mock_device_agent \
    --host 127.0.0.1 \
    --port 9000 \
    --device-id "device-00${i}" \
    --hold-seconds 5 &
done
wait
```

## 测试

执行全部可重复测试：

```bash
cd build
ctest --output-on-failure
```

单独运行 Codec 测试：

```bash
./build/apps/device_manager/device_message_codec_test
```

单独运行配置快照协议测试：

```bash
./build/apps/device_manager/config_snapshot_protocol_test
```

单独运行期望配置基线加载测试：

```bash
./build/apps/device_manager/baseline_loader_test
```

运行配置快照服务端链路测试：

```bash
./build/apps/device_manager/device_config_snapshot_test
```

运行真实 Linux Agent 配置快照端到端测试：

```bash
python3 apps/device_agent/tests/RaspiConfigSnapshotIntegrationTest.py \
  --server ./build/apps/device_manager/device_server \
  --agent ./build/apps/device_agent/raspi_device_agent
```

单独运行跨线程发送生命周期测试：

```bash
./build/apps/device_manager/cross_thread_send_test
```

该测试从非连接线程调用 `TcpConnection::send()`，覆盖异步任务对消息字符串和
`TcpConnection` 对象的生命周期持有。问题复现、ASan 命令和修复说明见
`docs/bugfix-cross-thread-send.md`。

单独运行集成测试：

```bash
python3 apps/device_manager/tests/integration_test.py \
  --server ./build/apps/device_manager/device_server \
  --agent ./build/apps/device_manager/mock_device_agent
```

现有集成脚本保持 Stage 1 覆盖范围，实际启动 DeviceServer 和 Mock Agent，并覆盖：

- 单设备注册及断开清理；
- 5 个 Agent 并发接入；
- 两个 Agent 使用相同 `device_id`；
- 注册帧拆为两次 `send`；
- 一次 `send` 发送注册帧和未知类型帧；
- Body Length 为 0 和 65537；
- 非法连接关闭后再次接入正常设备。

心跳能力可以按下面的手动用例验证。

### ST2-01 正常心跳

目的：验证注册成功后，设备发送 heartbeat，服务端返回 heartbeat_ack 并刷新 lastSeen。

启动服务端：

```bash
./build/apps/device_manager/device_server \
  --host 127.0.0.1 \
  --port 9000 \
  --threads 3 \
  --heartbeat-timeout-seconds 10 \
  --heartbeat-scan-seconds 1
```

另开终端启动 Agent：

```bash
./build/apps/device_manager/mock_device_agent \
  --host 127.0.0.1 \
  --port 9000 \
  --device-id st2-normal-001 \
  --heartbeat-count 3 \
  --heartbeat-interval-ms 1000 \
  --hold-seconds 1
```

预期 Agent 输出：

```text
register_ack device_id=st2-normal-001 status=ok online_devices=1
heartbeat_ack device_id=st2-normal-001 status=ok server_time=...
heartbeat_ack device_id=st2-normal-001 status=ok server_time=...
heartbeat_ack device_id=st2-normal-001 status=ok server_time=...
```

预期服务端日志包含：

```text
device_registered device_id=st2-normal-001
device_heartbeat device_id=st2-normal-001
device_connection_down connection=... device_id=st2-normal-001 registry_removed=true
```

### ST2-02 未注册心跳

目的：验证连接还没 register 就发 heartbeat 会被拒绝。

```bash
./build/apps/device_manager/mock_device_agent \
  --host 127.0.0.1 \
  --port 9000 \
  --device-id st2-unregistered-001 \
  --skip-register
```

预期 Agent 输出：

```text
heartbeat_error device_id=st2-unregistered-001 code=unregistered_device message=heartbeat requires successful registration
```

该命令预期返回非 0，因为它收到了服务端 error 响应。

### ST2-03 心跳 device_id 不匹配

目的：验证同一条连接注册成 A 后，不能用 B 的 device_id 发送 heartbeat。

```bash
./build/apps/device_manager/mock_device_agent \
  --host 127.0.0.1 \
  --port 9000 \
  --device-id st2-mismatch-001 \
  --heartbeat-device-id another-device \
  --heartbeat-count 1 \
  --hold-seconds 0
```

预期 Agent 输出：

```text
register_ack device_id=st2-mismatch-001 status=ok online_devices=1
heartbeat_error device_id=another-device code=heartbeat_device_mismatch message=heartbeat device_id does not match registered session
```

### ST2-04 多设备并发心跳

目的：验证多个设备同时注册和心跳时，Registry 与 lastSeen 更新仍然可用。

```bash
for i in 1 2 3 4 5; do
  ./build/apps/device_manager/mock_device_agent \
    --host 127.0.0.1 \
    --port 9000 \
    --device-id "st2-batch-00${i}" \
    --heartbeat-count 2 \
    --heartbeat-interval-ms 500 \
    --hold-seconds 1 &
done
wait
```

预期结果：

```text
每个 Agent 都输出 register_ack status=ok
每个 Agent 都输出 2 次 heartbeat_ack status=ok
服务端日志出现 online_devices=5
所有连接退出后，服务端日志最终出现 online_devices=0
```

### ST2-05 心跳超时下线

目的：验证注册后不再发送 heartbeat，超过超时时间后服务端主动关闭连接并清理在线表。

建议单独启动一个短超时服务端：

```bash
./build/apps/device_manager/device_server \
  --host 127.0.0.1 \
  --port 9001 \
  --threads 3 \
  --heartbeat-timeout-seconds 3 \
  --heartbeat-scan-seconds 1
```

另开终端启动不发送心跳、保持连接的 Agent：

```bash
./build/apps/device_manager/mock_device_agent \
  --host 127.0.0.1 \
  --port 9001 \
  --device-id st2-timeout-001 \
  --hold-seconds 8
```

预期服务端日志包含：

```text
device_registered device_id=st2-timeout-001
device_timeout device_id=st2-timeout-001
device_connection_down connection=... device_id=st2-timeout-001 registry_removed=true
```

## 测试记录

2026-06-15 的 Stage 1 环境：GCC 9.4.0、CMake/CTest 3.16.3、Linux 本机回环地址。

```text
DeviceMessageCodec tests passed: 6 scenarios
integration passed: max_concurrent_devices=5 successful_registrations=10
duplicate_rejected=1 partial_frame=1 sticky_frames=2
sent_valid_frames=12 parsed_frames=12 invalid_lengths_closed=2
final_online_devices=0
```

`ctest --output-on-failure` 结果为 2/2 测试通过。这里的 10 次成功注册和
12 个有效帧是整个集成脚本多个场景的累计值，不是并发连接规模或性能数据。

当前 CTest 共 13 项，覆盖 Codec、配置协议、基线加载、配置差异、TimerQueue、跨线程发送、设备超时、
状态/配置上报、系统/网络状态解析及两条端到端集成路径：

```text
device_message_codec_test
config_snapshot_protocol_test
baseline_loader_test
config_diff_engine_test
timer_queue_test
cross_thread_send_test
device_server_timeout_test
device_status_report_test
device_config_snapshot_test
device_manager_integration_test
system_status_test
network_status_test
raspi_config_snapshot_integration_test
```

## 已完成

- 4 字节网络序长度字段协议；
- 半包保留和粘包循环解析；
- 64 KiB Body 上限和非法长度关闭；
- DeviceServer、DeviceSession、线程安全 DeviceRegistry；
- 注册成功/拒绝响应和未知消息错误响应；
- 心跳请求、心跳响应和 `lastSeen` 更新；
- `TimerQueue` 心跳超时扫描和过期连接关闭；
- 状态上报请求、状态响应和最新状态保存；
- 真实 Linux/树莓派 Agent 系统状态采集和周期上报；
- 重复设备 ID 拒绝；
- 按连接匹配的断开清理；
- Linux socket Mock Device Agent；
- 启动时加载和严格校验按设备 ID 区分的期望网络配置基线；
- 纯业务层配置差异引擎，支持默认路由、有序 DNS、接口状态和可选 IPv4 比较；
- 合法配置快照保存后按设备 ID 执行一致性诊断并输出字段级结果；
- Codec、TimerQueue、超时下线、状态上报、系统状态解析和端到端集成测试。

## 尚未完成

- JSON Body；
- 配置下发和 Agent 侧配置应用；
- 配置快照与版本管理；
- 漂移/恢复状态和告警；
- 持久化；
- 面向外部用户的认证和远程管理部署；
- 生产环境容量验证（已有本机模拟连接压测，不作为生产容量结论）。

## 后续规划

下一阶段可在现有诊断结果之上实现漂移/恢复状态和重复日志抑制；后续才考虑
`config_update` 配置下发。每一步继续保持业务协议与网络库核心解耦，并为新增状态迁移补充可重复测试。
