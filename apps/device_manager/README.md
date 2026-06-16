# 边缘设备状态采集与配置一致性平台 - Stage 1

## 项目目标

Stage 1 在现有 muduo 风格网络库之上完成最小设备接入闭环：

- 设备通过 TCP 连接到 `DeviceServer`；
- 应用层按长度字段恢复消息边界；
- Mock Device Agent 发送注册信息并接收 `register_ack`；
- 注册成功的会话进入在线设备表；
- 重复 `device_id` 被拒绝；
- 连接断开后按连接身份清理在线状态。

当前只实现设备接入和注册，不包含心跳、状态采集、配置快照或配置差异检测。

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

网络库负责 epoll Reactor、连接生命周期、IO 线程池和字节缓冲。
`apps/device_manager` 负责消息分帧、Body 解析、设备会话和在线设备表。
网络核心原本只有优雅关闭写端的 `shutdown()`。为确保非法长度连接不等待对端退出，
本轮仅为 `TcpConnection` 增加线程安全的 `forceClose()`，将实际关闭投递到连接所属
EventLoop；其余 Stage 1 逻辑均位于应用层。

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

## 注册流程

1. 连接建立时创建未注册的 `DeviceSession`。
2. `DeviceMessageCodec` 从连接输入 `Buffer` 中恢复完整 Body。
3. `DeviceProtocol` 解析 `type` 和注册字段。
4. `DeviceRegistry::add` 在互斥锁保护下检查重复 ID。
5. 注册成功后会话才进入在线设备表，并返回 `register_ack`。
6. 连接断开时，Registry 仅在设备 ID 和连接对象同时匹配时删除会话。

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
```

## 运行

启动服务端：

```bash
./build/apps/device_manager/device_server \
  --host 127.0.0.1 \
  --port 9000 \
  --threads 3
```

启动一个 Agent：

```bash
./build/apps/device_manager/mock_device_agent \
  --host 127.0.0.1 \
  --port 9000 \
  --device-id device-001 \
  --hold-seconds 5
```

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

单独运行集成测试：

```bash
python3 apps/device_manager/tests/integration_test.py \
  --server ./build/apps/device_manager/device_server \
  --agent ./build/apps/device_manager/mock_device_agent
```

集成脚本实际启动 DeviceServer 和 Mock Agent，并覆盖：

- 单设备注册及断开清理；
- 5 个 Agent 并发接入；
- 两个 Agent 使用相同 `device_id`；
- 注册帧拆为两次 `send`；
- 一次 `send` 发送注册帧和未知类型帧；
- Body Length 为 0 和 65537；
- 非法连接关闭后再次接入正常设备。

## 2026-06-15 实测结果

环境：GCC 9.4.0、CMake/CTest 3.16.3、Linux 本机回环地址。

```text
DeviceMessageCodec tests passed: 6 scenarios
integration passed: max_concurrent_devices=5 successful_registrations=10
duplicate_rejected=1 partial_frame=1 sticky_frames=2
sent_valid_frames=12 parsed_frames=12 invalid_lengths_closed=2
final_online_devices=0
```

`ctest --output-on-failure` 结果为 2/2 测试通过。这里的 10 次成功注册和
12 个有效帧是整个集成脚本多个场景的累计值，不是并发连接规模或性能数据。

## 已完成

- 4 字节网络序长度字段协议；
- 半包保留和粘包循环解析；
- 64 KiB Body 上限和非法长度关闭；
- DeviceServer、DeviceSession、线程安全 DeviceRegistry；
- 注册成功/拒绝响应和未知消息错误响应；
- 重复设备 ID 拒绝；
- 按连接匹配的断开清理；
- Linux socket Mock Device Agent；
- Codec 单测和端到端集成测试。

## 尚未完成

- JSON Body；
- 心跳、空闲超时和离线判定；
- 设备状态周期采集；
- 配置快照与版本管理；
- 配置差异检测和告警；
- 持久化、HTTP API 和前端页面；
- 高并发或性能压测。

## 后续规划

Stage 2 可增加心跳消息、最后活跃时间和超时下线；随后增加状态上报模型，
再实现期望配置、设备实配快照和字段级差异检测。每一步继续保持业务协议与
网络库核心解耦，并为新增状态迁移补充可重复测试。
