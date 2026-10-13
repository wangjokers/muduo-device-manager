# Raspberry Pi / Linux Device Agent

`raspi_device_agent` 是设备侧程序，可以运行在树莓派或普通 Linux 上。它会连接
`DeviceServer`，注册设备，周期发送心跳，并从 Linux 系统接口采集真实运行状态和网络配置，
分别通过 `status_report` 与 `config_snapshot` 上报。

网络配置侧目前已经能够采集 hostname、默认路由、DNS、IPv4 接口和 ARP 邻居，
通过 `ConfigSnapshotAdapter` 转换为 `ConfigSnapshotRequest`，按配置周期编码和发送。
服务端校验并保存最新快照、返回 `config_snapshot_ack`，Agent 会校验 ACK 类型、状态和
设备 ID。当前已经形成内存态端到端上报闭环；服务端已能从本地目录加载并严格校验
期望配置基线，并对实际快照执行默认路由、DNS、关键接口状态和可选 IPv4 的字段级比较。
当前没有持久化、配置下发或漂移告警状态机。服务端可选的 HTTP 管理页面展示采集和诊断结果，
详见 [HTTP 管理与演示](../../docs/management-http.md)。

## 协议

Agent 继续使用当前设备协议：

```text
4 字节网络序 Body 长度 + key=value Body
```

启动后发送：

1. `register`：上报 `device_id`、`device_type`、`software_version`。
2. `heartbeat`：周期保活。
3. `status_report`：周期上报 CPU、内存、磁盘、温度和 uptime。
4. `config_snapshot`：周期上报 hostname、默认路由、DNS、接口和邻居，并等待 ACK。

## 采集来源

| 字段 | 来源 |
|---|---|
| `cpu_usage` | `/proc/stat` 两次采样差值 |
| `memory_usage` | `/proc/meminfo` 的 `MemTotal` 和 `MemAvailable` |
| `disk_usage` | `statvfs("/")` |
| `temperature` | `/sys/class/thermal/thermal_zone0/temp`，不存在时为 `-1` |
| `uptime_seconds` | `/proc/uptime` |

网络配置采集来源：

| 字段 | 来源 |
|---|---|
| hostname | `gethostname()` |
| 默认路由接口和网关 | `/proc/net/route` |
| DNS | `/etc/resolv.conf` |
| IPv4 接口和 UP 状态 | `getifaddrs()` |
| IPv4 邻居、MAC 和接口 | `/proc/net/arp` |
| 快照 epoch 时间 | `time()` |

采集层到协议模型的转换关系：

```text
collectNetworkStatus()
  -> NetworkStatus
  -> convertNetworkStatusToConfigSnapshot(deviceId, ...)
  -> ConfigSnapshotRequest
  -> buildConfigSnapshotRequest() + 4 字节网络序长度帧 + TCP send
  -> DeviceServer 校验并保存 + config_snapshot_ack
  -> Agent 校验 ACK 的 type/status/device_id
```

`/proc/net/arp` 的 `0x2` 表示 ARP 条目已完成地址解析，当前映射为 `complete`；其他
条目映射为 `incomplete`。这和 rtnetlink 邻居状态 `NUD_REACHABLE` 不是同一个概念。

## 本机编译

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --target raspi_device_agent system_status_test network_status_test -j2
```

含义：

- `cmake -S . -B build`：用当前仓库生成构建目录。
- `--target raspi_device_agent system_status_test`：只编译设备 Agent 和系统状态测试。
- `-j2`：最多并行使用 2 个编译任务。

## 本机手动验证

终端一启动服务端：

```bash
./build/apps/device_manager/device_server \
  --host 127.0.0.1 \
  --port 9000 \
  --threads 1 \
  --heartbeat-timeout-seconds 15 \
  --heartbeat-scan-seconds 1
```

终端二启动 Agent：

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

预期 Agent 日志：

```text
agent connected host=127.0.0.1 port=9000
agent register_ok device_id=raspi-local-001 online_devices=1
agent heartbeat_ok device_id=raspi-local-001 ...
agent status_ok device_id=raspi-local-001 cpu=... memory=... disk=... temperature=... uptime_seconds=...
agent config_snapshot_ok device_id=raspi-local-001 hostname=... default_route_dev=... dns=... interfaces=... neighbors=...
```

预期服务端日志：

```text
device_registered device_id=raspi-local-001
device_heartbeat device_id=raspi-local-001
device_status_report device_id=raspi-local-001
device_config_snapshot device_id=raspi-local-001 hostname=... dns=... interfaces=... neighbors=...
```

## 树莓派运行

在树莓派上克隆仓库后直接编译 Agent：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target raspi_device_agent -j2
```

服务端如果运行在电脑或网关机器上，要监听局域网地址：

```bash
./build/apps/device_manager/device_server \
  --host 0.0.0.0 \
  --port 9000 \
  --threads 3 \
  --heartbeat-timeout-seconds 30 \
  --heartbeat-scan-seconds 5
```

树莓派 Agent 的 `--host` 填服务端机器的局域网 IP：

```bash
./build/apps/device_agent/raspi_device_agent \
  --host 192.168.1.100 \
  --port 9000 \
  --device-id raspi-001 \
  --heartbeat-interval-ms 5000 \
  --status-interval-ms 5000 \
  --config-interval-ms 30000 \
  --reconnect-interval-ms 3000
```
服务端已能加载期望配置基线，并对实际快照执行字段级一致性诊断；当前仍没有持久化、漂移状态机或配置下发。

