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

### 2026-08-21 配置差异服务端接入

目标：把已完成的纯业务 `ConfigDiffEngine` 接入合法配置快照处理，在不改变 Agent、TCP
协议、Codec 或 ACK 的前提下形成配置一致性诊断闭环。

已修改：

- `DeviceServer` 新增显式 `baselineDiagnosticsEnabled` 状态，由主程序现有的
  `baselineDirectorySpecified` 传入，区分未启用基线和已启用但缺少设备配置。
- 合法快照保存后、ACK 发送前按 `device_id` 查找期望配置；缺失基线输出
  `config_baseline_missing`，一致时输出 `config_consistent`，漂移时输出汇总及逐字段日志。
- 未传 `--baseline-dir` 时跳过诊断，原有快照保存、ACK 和协议行为保持不变。

验证记录：`device_server` 编译成功；默认沙箱因禁止创建 socket 导致 6 项网络测试失败，
允许正常网络系统调用后完整 13/13 CTest 通过，总耗时约 8.07 秒。使用本机真实 Linux Agent
和现有基线完成回环验证，Agent 收到 `config_snapshot_ack`，服务端稳定输出 4 项配置漂移。

边界：当前每次快照都会同步比较并重复记录相同漂移，没有状态机、日志去重、告警、持久化、
配置下发或 Logger 重构。

### 2026-08-21 配置差异纯业务引擎

目标：在不接入 `DeviceServer`、不改变 Agent、协议或网络库的前提下，先建立可独立测试的
配置一致性比较能力。

已修改：

- 新增 `ConfigDiffEngine`，比较默认路由、有序 DNS、基线声明接口的存在性和 UP 状态，
  并仅在基线声明 IPv4 时比较地址；忽略实际快照中的额外接口。
- 差异顺序固定为默认路由、DNS、接口存在/状态、IPv4；DNS 使用有序列表整体表示。
- 新增 `config_diff_engine_test`，覆盖一致配置、各类单字段差异、可选 IPv4、额外接口和
  多差异稳定顺序，CTest 数量断言从 12 更新为 13。

验证记录：先登记测试并确认因缺少 `ConfigDiffEngine.cc` 配置失败，再实现纯业务层；目标
编译成功，`config_diff_engine_test` 通过。本阶段按要求未运行完整 CTest。

边界：差异引擎尚未接入 `DeviceServer::handleConfigSnapshot()`，运行中的服务端不会输出
配置一致或漂移结果；没有漂移状态机、告警、持久化或日志重构。

### 2026-08-16 期望网络配置基线加载第一阶段

目标：在不进入差异引擎、漂移状态或 Agent/网络协议改动的前提下，为服务端建立可严格校验的
按设备期望配置输入，为后续配置一致性比较提供稳定数据源。

已修改：

- 新增 `ExpectedNetworkConfig` 和 `BaselineLoader`，按文件名加载目录中的普通 `.conf`，
  建模默认路由、DNS 和关键接口，接口 IPv4 可选。
- 加载器拒绝目录/文件错误、非法或未知字段、越界/隐藏索引、非法 IP/布尔值、重复接口和
  跨文件重复 `device_id`；任一文件失败时不返回部分结果。
- `device_server` 新增可选 `--baseline-dir`，在监听前加载基线；未传参数时保持原行为。
  `DeviceServer` 当前只保存只读基线集合，未参与 `config_snapshot` 处理或 ACK。
- 新增 `baseline_loader_test` 和基线示例，CTest 数量断言从 11 更新为 12，并同步相关文档。

验证记录：先登记测试并确认因缺少 `BaselineLoader.h` 编译失败，再实现功能；加载器 11 组
测试通过。使用 `/tmp/muduo-baseline-fresh-w8QIWn` 完成 Debug fresh configure/build，68 个
构建步骤成功。首次 12/12 CTest 通过；最终复跑时既有 `device_status_report_test` 曾在并发
清理阶段偶发一次段错误，该测试不经过 BaselineLoader，随后单项连续 20 次通过，最终完整
12/12 CTest 再次通过，总耗时约 8.05 秒。缺失目录验证返回退出码 2 和明确
`baseline_load_failed`；有效目录在监听前输出 `baseline_loaded ... devices=1`。

边界：尚未实现 `ConfigDiffEngine`、字段级差异、漂移/恢复状态、Logger 重构、基线热更新或
实机诊断验证；Agent、TCP framing、`DeviceMessageCodec` 和网络库核心未因本功能修改。

### 2026-08-05 raspi Agent 配置快照端到端闭环

目标：补齐简历中“Agent 采集网络配置并上传”的核心缺口，让真实 Linux 采集结果经过协议和
TCP 到达 DeviceServer，而不再停留在 Adapter 或服务端独立测试。

已修改：

- `raspi_device_agent` 新增 `--config-interval-ms`，默认 30000 ms；注册后使用
  `steady_clock` 独立调度配置快照。
- `sendConfigSnapshot()` 串联 `collectNetworkStatus()`、Adapter、严格协议编码、现有
  4 字节长度帧发送，并校验 ACK 的 type、status 和 device ID。
- 新增 `raspi_config_snapshot_integration_test`，实际启动 DeviceServer 与真实 Agent，
  验证 Linux 采集、编码发送、服务端保存和 Agent ACK 校验。
- CTest 数量断言更新为 11，并同步 Agent/Manager README、项目地图和学习笔记。

验证记录：新增端到端测试在本机真实 Linux/WSL 采集环境通过。一次完整回归曾因用户暂停在
GDB 中的旧测试进程占用固定端口 19335 而超时；结束该调试进程并确认端口释放后，完整
11/11 CTest 通过，总耗时约 8.0 秒。

边界：配置快照上报已经形成内存态闭环，但尚未上树莓派实机验证，也没有期望配置基线、
字段级差异、漂移告警或持久化。

### 2026-08-05 config_snapshot 服务端接收与会话保存

目标：把已经完成的配置快照模型和协议接入 DeviceServer，先完成服务端半条链路，再单独推进
真实 Agent 周期采集和发送，便于逐层学习和断点验证。

已修改：

- `DeviceServer::onFrame()` 新增 `config_snapshot` 分发；处理函数依次校验注册态、严格解析
  Body、比对快照设备 ID 与会话注册 ID，成功后回复 `config_snapshot_ack`。
- `DeviceSession` 新增线程安全的最新配置快照状态，保存设备采集内容、服务端接收时间，
  并用合法快照刷新 `lastSeen`。
- 新增 `device_config_snapshot_test`，覆盖会话覆盖语义，以及未注册、正常、设备 ID 不匹配、
  非法 DNS 四种真实回环 TCP 场景。
- fresh build 测试数量断言从 9 更新为 10，并同步设备管理/Agent README、项目地图和学习笔记。

验证记录：`build-dev/` 增量构建成功；修正测试关闭最后一个客户端后过早退出 mainLoop 的
清理竞态，`device_config_snapshot_test` 连续运行 20 次全部通过；完整 10/10 CTest 通过，
总耗时约 7.6 秒。

边界：DeviceServer 已可接收并保存快照，但 `raspi_device_agent` 尚未调用采集、转换、编码和
发送逻辑，因此真实设备到服务端的配置快照闭环尚未完成；仍无持久化、基线和差异检测。

### 2026-08-04 NetworkStatus 到 ConfigSnapshotRequest 转换

目标：把设备侧真实 Linux 网络采集结果映射到已经定义的配置快照协议模型，同时补齐简历中
“邻居信息”和可跨时区比较的采集时间字段；本阶段仍不接入 TCP 发送。

已修改：

- `NetworkStatus` 新增 `collectedAtEpochSeconds` 和 `NetworkNeighborStatus` 列表；保留
  `snapshotTime` 仅用于人类可读展示。
- `NetworkStatus.cc` 新增 `/proc/net/arp` 解析，按 flags `0x2` 映射
  `complete/incomplete`；没有默认路由时改为两个字段同时留空，不再制造 `unknown` 配置值。
- 新增 `ConfigSnapshotAdapter.h/.cc`，把采集模型转换成 `ConfigSnapshotRequest`，校验
  device ID、hostname、epoch、默认路由成对关系和集合数量上限。
- 扩展 `network_status_test`，覆盖 ARP 完整/未完成条目、数量限制、完整字段映射、非法
  timestamp/默认路由，以及当前 Linux 环境的真实采集可转换性。
- 同步设备 Agent README、设备管理 README、项目地图和学习笔记。

验证记录：`build-dev/` 增量构建成功，`network_status_test` 独立运行通过；完整 9/9
CTest 通过，总耗时约 7.2 秒。

边界：当前链路结束在内存中的 `ConfigSnapshotRequest`；尚未调用
`buildConfigSnapshotRequest()`、发送 TCP 帧、接收服务端 ACK 或保存到 DeviceSession。

### 2026-08-02 config_snapshot 数据模型和协议编解码

目标：按简历配置一致性方向推进第一步，在不改变现有 TCP 长度帧的前提下，建立可独立测试的
配置快照模型和 Body 协议。

已修改：

- 新增 `ConfigSnapshot.h`，建模设备 ID、hostname、采集时间、默认路由、DNS、接口和邻居。
- 新增 `ConfigSnapshotProtocol.h/.cc`，实现 `config_snapshot` 请求的严格编码/解析及
  `config_snapshot_ack`；列表数量上限分别为 DNS 8、接口 64、邻居 256。
- 协议使用 Unix epoch 秒表达采集时间；默认路由字段成对出现，接口布尔值只接受
  `true/false`，拒绝越界 count、隐藏索引字段、重复接口和分隔符注入。
- 编码和解析共同校验 DNS IP、IPv4 路由/接口/邻居地址以及邻居 MAC 格式。
- 新增 `config_snapshot_protocol_test` 并接入 CTest，覆盖 5 组正常和异常场景。
- 同步 `apps/device_manager/README.md`、`docs/project-map.md`、
  `docs/learning-notes.md` 和 fresh build 的测试数量断言。

验证记录：`build-dev/` 增量构建成功，新增协议测试通过；随后使用独立空目录
`/tmp/muduo-config-snapshot-build-20260802` 完成 fresh configure/build，61 个构建步骤成功，
9/9 CTest 通过，总耗时约 7.1 秒。

边界：当前只完成纯模型与完整 Body 编解码，尚未接入 Agent 采集发送、DeviceServer 接收、
Session 保存、期望基线或差异检测，不能声称配置快照上报闭环已经完成。

### 2026-07-26 Day 01 可重复构建基线

目标：从 `4b2c191ac4ef437f5ce838241d1cb508778d0301` 建立不依赖仓库旧产物或
个人 GCC13 目录的可信构建基线。

已修改：

- 新建 `sprint/jd-alignment-2w` 分支，完整基线 SHA 记录在
  `docs/build-reproduction.md`；按要求未自动提交或创建标签。
- CMake 库和示例程序改为输出到所选构建树，不再覆盖 `lib/` 或 `example/`。
- 新增 `.gitignore` 和生成物清单；确认 Git 跟踪 148 个旧生成物，但不在本次删除。
- 新增 `scripts/verify_build.sh`，从空 `build-dev/` 保存环境、configure、build、
  测试清单和 CTest 日志。
- `scripts/dev-build.sh` 与 VSCode 构建/调试入口改用系统 PATH 工具链和
  `build-dev/`。

验证记录：原样 HEAD 临时干净快照 8/8 CTest 通过；隔离输出后的仓库内 fresh
`build-dev/` 再次 8/8 通过；Python 集成测试独立执行通过。未修改网络协议，pcap
不适用。详细命令、版本和逐项结果见 `docs/build-reproduction.md`。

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
