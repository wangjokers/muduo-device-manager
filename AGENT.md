# AGENT.md

## 协作约定

- `AGENT.md` 是本项目面向 Codex 的项目级全局规则文档，地位类似 `CLAUDE.md`。
- Codex 今后每次开始执行本仓库任务前，必须先参考本文件中的规则和最近变更记录。
- Codex 每次修改代码后，必须同步更新对应的相关文档。
- 协议、运行命令、边界说明优先更新对应 README。
- 开发过程、决策原因、阶段性改动清单记录在本文件。
- 不允许把 `tcp_lab/` 代码复制或合并进主工程。
- 不允许新增第二套 epoll/socket/accept/read/write 网络框架。
- 服务端改动必须继续基于现有 `EventLoop`、`Poller`、`Channel`、`TcpConnection` 和 `DeviceMessageCodec`。
- 当前协议保持为 4 字节网络序长度字段加 key=value Body。

## MVP 变更记录

### 2026-07-08 Agent 网络状态摘要采集

目标：把 Agent 从只上报系统健康状态推进到能采集最小网络设备实配摘要，为后续 `config_snapshot` 链路做准备。

已修改：

- 新增 `apps/device_agent/NetworkStatus.h`
  - 定义 `NetworkStatus` 和 `NetworkInterfaceStatus`。
  - 覆盖字段包括 `hostname`、`defaultRouteDev`、`defaultRouteVia`、DNS 列表、接口列表和 `snapshotTime`。
- 新增 `apps/device_agent/NetworkStatus.cc`
  - 使用 `gethostname()` 采集 hostname。
  - 读取 `/proc/net/route` 解析默认路由接口和下一跳。
  - 读取 `/etc/resolv.conf` 解析最多两个 DNS。
  - 使用 `getifaddrs()` 枚举 IPv4 接口状态。
  - 生成本地时间格式的 `snapshotTime`。
- 新增 `apps/device_agent/tests/NetworkStatusTest.cc`
  - 覆盖默认路由解析、缺失默认路由、DNS 解析和时间格式。
- 修改 `apps/device_agent/CMakeLists.txt`
  - 将 `NetworkStatus.cc` 加入 `device_agent_core`。
  - 新增 `network_status_test` 测试目标。

和网关/AP/路由器设备管理面的关系：

- 默认路由接口和下一跳对应设备当前出口路径。
- DNS 服务器对应设备当前解析配置。
- IPv4 接口状态对应设备当前三层接口实配状态。
- 这些字段是后续配置一致性校验里“设备当前实际配置”的最小快照。

验证记录：

- 已尝试构建 `network_status_test`。
- 当前环境的 `build/CMakeCache.txt` 指向旧源码目录，无法直接复用。
- 当前环境缺少 C++ 编译器组件：没有 `g++`，`gcc` 缺 `cc1plus`，因此未能在本环境完成编译运行。

建议验证命令：

```bash
cmake -S . -B build
cmake --build build --target network_status_test raspi_device_agent -j2
./build/apps/device_agent/network_status_test
```
