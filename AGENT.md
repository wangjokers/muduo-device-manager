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

### 2026-07-21 跨线程 send 生命周期修复

目标：复现并修复非连接线程调用 `TcpConnection::send()` 时，延迟任务仅保存
`buf.c_str()` 和裸 `this` 导致的字符串悬空与连接对象 use-after-free。

已修改：

- `TcpConnection::send()` 的跨线程分支按值保存 `std::string`，并通过
  `shared_from_this()` 保持连接存活；`sendInLoop()` 改为接收
  `const std::string &`，断开状态直接放弃发送。
- 新增 `cross_thread_send_test`：使用 `socketpair`、独立 I/O EventLoop 和同步屏障，
  分别验证临时字符串生命周期及调用者释放最后一个连接引用的场景。
- 新增 VSCode `Day5: cross-thread TcpConnection::send` 调试入口。
- 新增 `docs/bugfix-cross-thread-send.md`，记录复现、修复、ASan 验证与面试要点。

验证记录：修复前 ASan 稳定报告 `heap-use-after-free`；修复后 ASan 单次及连续
20 次通过，普通 Debug fresh build 的 8 项 CTest 全部通过。当前环境未安装 Valgrind。

### 2026-07-20 VSCode Day 3 连接生命周期调试配置

目标：用 VSCode 图形断点观察 `Acceptor -> TcpServer -> TcpConnection` 的连接建立、I/O loop 分配和关闭清理链路，减少手工输入 GDB 命令的负担。

已修改：

- `.vscode/launch.json`
  - 新增 `Day3: device_server connection lifecycle`。
  - 服务端监听 `0.0.0.0:19220`，使用 2 个 I/O 线程，便于观察轮询分配。
  - 继续复用本地 GDB 15 包装脚本和 `/tmp/muduo-device-manager-debug` Debug 构建。
- `.vscode/tasks.json`
  - 新增 `Day3: Run Mock Agent (normal close)`。
  - Mock Agent 完成注册、一次心跳、一次状态上报，并保持 10 秒后正常关闭连接。

使用顺序：先选择 Day 3 服务端配置并按 F5；服务端继续运行后，再从 `Terminal -> Run Task` 启动 Day 3 Mock Agent。没有修改业务代码或网络协议。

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
