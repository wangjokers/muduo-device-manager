# Raspberry Pi / Linux Device Agent

`raspi_device_agent` 是设备侧程序，可以运行在树莓派或普通 Linux 上。它会连接
`DeviceServer`，注册设备，周期发送心跳，并从 Linux 系统接口采集真实状态后通过
`status_report` 上报。

## 协议

Agent 继续使用当前设备协议：

```text
4 字节网络序 Body 长度 + key=value Body
```

启动后发送：

1. `register`：上报 `device_id`、`device_type`、`software_version`。
2. `heartbeat`：周期保活。
3. `status_report`：周期上报 CPU、内存、磁盘、温度和 uptime。

## 采集来源

| 字段 | 来源 |
|---|---|
| `cpu_usage` | `/proc/stat` 两次采样差值 |
| `memory_usage` | `/proc/meminfo` 的 `MemTotal` 和 `MemAvailable` |
| `disk_usage` | `statvfs("/")` |
| `temperature` | `/sys/class/thermal/thermal_zone0/temp`，不存在时为 `-1` |
| `uptime_seconds` | `/proc/uptime` |

## 本机编译

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --target raspi_device_agent system_status_test -j2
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
  --reconnect-interval-ms 3000
```

预期 Agent 日志：

```text
agent connected host=127.0.0.1 port=9000
agent register_ok device_id=raspi-local-001 online_devices=1
agent heartbeat_ok device_id=raspi-local-001 ...
agent status_ok device_id=raspi-local-001 cpu=... memory=... disk=... temperature=... uptime_seconds=...
```

预期服务端日志：

```text
device_registered device_id=raspi-local-001
device_heartbeat device_id=raspi-local-001
device_status_report device_id=raspi-local-001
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
  --reconnect-interval-ms 3000
```

当前 Agent 还不是后台服务，没有 systemd 单元、TLS、鉴权、配置下发或本地缓存。
下一阶段可以增加 `config_update`，让服务端向设备端下发配置并由 Agent 返回 `config_ack`。
