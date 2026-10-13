# 当前源码的网络架构与容量验证（2026-09-18）

本报告以当前工作区源码（含原有未提交管理页面等修改）为准，不用旧压测替代本次数据。
源码/二进制 SHA256、命令、PID、进程启动 tick、原始日志和采样均在
`build-capacity-20260918/capacity-run/`；重新构建 Release，未修改生产网络或业务实现。
本项目使用仓库内 `src/`、`include/` 的 Muduo 风格实现，结论不外推到上游 Muduo 所有版本。

## A. 架构和真实调用链

```mermaid
flowchart TD
    C[client TCP 长连接] --> K[内核监听 socket / accept 队列]
    K --> M[主线程 EventLoop::loop]
    M --> MP[EPollPoller::poll / epoll_wait]
    MP --> AC[acceptChannel / Channel::handleEvent]
    AC --> A[Acceptor::handleRead / Socket::accept / accept4]
    A --> N[TcpServer::newConnection]
    N --> RR[EventLoopThreadPool::getNextLoop 轮询]
    RR --> TC[TcpConnection + Socket + Channel + 两个 Buffer]
    TC --> Q[ioLoop::runInLoop / queueInLoop / eventfd]
    Q --> CE[TcpConnection::connectEstablished]
    CE --> REG[Channel::enableReading / epoll_ctl ADD]
    CE --> CB[DeviceServer::onConnection 创建 DeviceSession]
    C --> DATA[已建立连接上的 heartbeat / status 字节]
    DATA --> IO[I/O EventLoop::loop]
    IO --> P[Poller / EPollPoller::poll / epoll_wait]
    P --> CH[Channel::handleEvent / handleEventWithGuard]
    CH --> READ[TcpConnection::handleRead / Buffer::readFd / readv]
    READ --> CODEC[messageCallback / DeviceMessageCodec::onMessage / decode]
    CODEC --> FRAME[DeviceServer::onFrame / parseDeviceBody]
    FRAME --> B[handleRegister / handleHeartbeat / handleStatusReport]
    B --> STATE[Session / Registry / ManagementState]
    B --> ACK[codec.send / TcpConnection::send / sendInLoop / write]
    ACK --> OUT[写不完则 outputBuffer + EPOLLOUT / handleWrite]
    B --> LOG[同步 Logger mutex + cout + endl flush]
```

accept 与后续读事件是两条阶段链；不是每条消息都重新 accept，也不是每个连接创建一个 EventLoop。

| 组件 | 文件、关键函数 | 当前行为 |
|---|---|---|
| 启动与线程数 | [device_server_main.cc](../apps/device_manager/device_server_main.cc)，`main` | `threads=3`，可用 `--threads` 覆盖；主线程创建 EventLoop、DeviceServer，再 `loop.loop()` |
| 回调安装 | [DeviceServer.cc](../apps/device_manager/DeviceServer.cc)，构造函数 | connection callback → `onConnection`；message callback → `codec_.onMessage`；codec 完整帧 → `onFrame`，非法长度 → `onFrameError` |
| 连接管理 | [TcpServer.cc](../src/TcpServer.cc)，`start/newConnection/removeConnectionInLoop` | 启动线程池，主 loop 接收/分配连接，保存 `connections_`；移除操作回投主 loop |
| one loop per thread | [EventLoopThread.cc](../src/EventLoopThread.cc)，`threadFunc`；[EventLoopThreadPool.cc](../src/EventLoopThreadPool.cc)，`start/getNextLoop` | 每个 I/O 线程栈上创建一个 EventLoop；新连接轮询分配，一旦分配不迁移；0 个 I/O 线程时全部回退主 loop |
| 事件循环 | [EventLoop.cc](../src/EventLoop.cc)，`loop/runInLoop/queueInLoop/doPendingFunctors` | poll → 逐个 Channel callback → pending callbacks；跨线程队列由 mutex 保护，以 eventfd 唤醒 |
| Poller 实现 | [DefaultPoller.cc](../src/DefaultPoller.cc)，`newDefaultPoller`；[EPollPoller.cc](../src/EPollPoller.cc)，`poll/fillActiveChannels/update` | 默认 EPollPoller，`epoll_wait` 返回 `data.ptr` 中的 Channel；`epoll_ctl` 增删改；设置 `MUDUO_USE_POLL` 的分支返回 nullptr，并没有 poll 实现 |
| LT 就绪分派 | [Channel.cc](../src/Channel.cc)，`handleEvent/handleEventWithGuard` | `EPOLLIN|EPOLLPRI`，未设置 EPOLLET，属于 LT；调用 read/write/close/error callback |
| accept | [Acceptor.cc](../src/Acceptor.cc)，`handleRead`；[Socket.cc](../src/Socket.cc)，`accept` | 每次就绪回调 accept 一次；`accept4(SOCK_NONBLOCK|SOCK_CLOEXEC)` |
| 收发与生命期 | [TcpConnection.cc](../src/TcpConnection.cc)，构造、`connectEstablished/handleRead/sendInLoop/handleWrite/handleClose` | 持有 socket、Channel、收发 Buffer 和回调；Channel tie 用 weak_ptr，在事件期间提升 shared_ptr 保活 |
| 分帧与业务 | [DeviceMessageCodec.cc](../apps/device_manager/DeviceMessageCodec.cc)，`decode/onMessage`；[DeviceProtocol.cc](../apps/device_manager/DeviceProtocol.cc)，`parseDeviceBody` | 4 字节网络序长度 + key=value 文本；支持半包/多帧，body 上限 64 KiB；不是设备 JSON 协议 |

默认及本次都是 **1 主线程 + 3 I/O 线程 = 4 个 EventLoop**。主线程负责 listen/accept、新建 TcpConnection、轮询分配、连接表移除，以及启用后的心跳超时扫描。I/O 线程负责该连接的 Channel、实际读写、拆帧、业务更新、ACK 和日志；没有另外一个业务线程池。本次未启用 `--web-port`，但 ManagementState 仍会更新；默认心跳超时为 0（关闭），本次显式设置超时 30 秒、扫描 1 秒。若开启管理 HTTP，[ManagementHttp.cc](../apps/device_manager/ManagementHttp.cc) 构造中 `setThreadNum(0)`，其 HTTP 回调和 JSON 输出使用主 loop，会影响主线程工作。

具体业务路径：

* 注册：`onFrame → handleRegister → parseRegisterRequest → registry_.add → session.completeRegistration → management_.registered → buildRegisterAck → codec_.send`。`onFrame` 和 `handleRegister` 都解析一次 body，这是代码事实。
* 心跳：`onFrame → handleHeartbeat → parseHeartbeatRequest → device_id 校验 → session.updateLastSeen → management_.heartbeat → buildHeartbeatAck → codec_.send → LOG_INFO`。
* 状态：`onFrame → handleStatusReport → parseStatusReportRequest → device_id 校验 → session.updateStatus → management_.status → buildStatusAck → codec_.send → LOG_INFO`。
* 关闭：`handleRead(n=0)/Channel close callback → TcpConnection::handleClose → DeviceServer::onConnection(false)` 清理 Session、Registry 并发布离线；随后 `TcpServer::removeConnection → 主 loop removeConnectionInLoop → I/O loop connectDestroyed`，最终 Socket 析构 close fd。
* 配置快照：`handleConfigSnapshot → session.updateConfigSnapshot → ManagementState::config → 有基线时 compare → 诊断日志 → ACK`。compare 位于 ManagementState 锁内；本次无基线，不会执行比较，不能用本次成绩代表重配置诊断负载。

## 每连接对象与共享状态

每连接一个 TcpConnection（shared_ptr 管理），拥有一个 Socket、一个 Channel、input/output 两个 Buffer；连接成功 callback 创建一个 DeviceSession。TcpServer 连接表与 Session 均可持有 connection；session map 保存所有连接，Registry 只保存成功注册的 session。ManagementState 额外保存值类型的状态/配置副本，不持有 Session 或 TcpConnection。

本机构建 `sizeof` 实测：TcpConnection=360 B（已含两个 Buffer 对象）、Channel=176 B、Socket=4 B、Buffer=40 B、DeviceSession=456 B、ManagedDevice=384 B。两个 Buffer 的初始 vector 各分配 `1024+8=1032 B`，合计 2064 B。上述对象及初始字节数组算术合计 3444 B，但**不是每连接完整内存占用**：未计 map 节点、string 动态内容、shared_ptr 控制块、分配器开销、快照列表、增长后的 Buffer，以及内核 socket 内存。测量程序见 `build-capacity-20260918/object-sizes.cc`。

`Buffer::readFd` 的 64 KiB extrabuf 是回调栈上的临时数组，不是每连接常驻 64 KiB；`highWaterMark_=64 MiB` 是阈值，不是预分配空间，也不是发送队列硬上限。

| 多线程可见数据 | 同步措施与证据 |
|---|---|
| DeviceServer session map | `sessionsMutex_`；`onConnection/findSession` 在锁内增删查 |
| DeviceRegistry 在线设备表 | [DeviceRegistry.cc](../apps/device_manager/DeviceRegistry.cc) 的 `mutex_`；检查重复与插入同一临界区；扫描时持表锁并读取 session |
| DeviceSession 身份、lastSeen、状态、快照 | [DeviceSession.cc](../apps/device_manager/DeviceSession.cc) 的 `mutex_`；I/O 写、主 loop 扫描读 |
| ManagementState 设备展示、基线、离线队列 | [ManagementState.cc](../apps/device_manager/ManagementState.cc) 的 `mutex_`；heartbeat/status 更新时间和副本；config 在锁内 compare；json 在锁内复制、锁外序列化 |
| 收帧/拒绝计数 | DeviceServer 的 `atomic<uint64_t>`；TcpConnection state 也是 atomic |
| EventLoop pending callbacks | mutex + eventfd；不是 eventfd 自动保护 C++ 容器 |
| TcpServer connections_、每 loop Poller/Channel | 依靠所属线程串行执行；不是为每次读写加全局锁 |
| Logger 输出 | [Logger.cc](../src/Logger.cc) `Logger::log` 持 `outputMutex_`，同步 `std::cout << ... << std::endl` |

日志没有专用后台线程。主 loop 的 accept/扫描日志在主线程；I/O 的 epoll、Channel、heartbeat/status 日志在相应 I/O 线程。`EPollPoller::poll` 和 `Channel::handleEventWithGuard` 也输出 INFO，因此成本不仅是每消息一条业务日志。磁盘/终端变慢或者抢锁会直接拖住 EventLoop；这是已确认的执行方式，是否已成为主瓶颈需 profiling，不能仅凭代码断定。

## 选择 Muduo 的设计理由（机制分析，不冒充历史决策记录）

业务是设备长连接上的注册、周期心跳和状态上报，大多数连接在两次上报之间等待。one connection one thread 会令线程数量随连接数增长，引入线程栈/线程内核资源和调度成本；并不是说本项目曾实测过线程版更慢。

epoll 管理关注集合并返回就绪事件，让少量 EventLoop 线程服务大量等待中的连接；nonblocking socket 避免 read/write 在等待网络进展时占住线程。one loop per thread 将同一连接的 Channel/Buffer 操作串行化，多 loop 可并行处理不同连接。在本项目中直接对应轮询分配和跨线程任务投递。

该模型不解决慢业务、同步磁盘/日志阻塞、锁竞争、单连接热点、无限缓冲积压、fd 和内核内存限制、带宽、客户端发包能力，也不自动实现跨 loop 工作窃取或配置诊断卸载。epoll 的就绪通知不代表业务处理是 O(1)，也不代表线程绝不阻塞。Linux 机制参考 [epoll(7)](https://man7.org/linux/man-pages/man7/epoll.7.html)。

## 容量约束核对（存在机制 ≠ 已经触顶）

| 项目 | 已确认依据 | 尚未证实的容量风险 / 如何继续验证 |
|---|---|---|
| fd / ulimit | 每客户端服务端一个 socket fd，另有 listen、每 loop epoll/eventfd/timerfd 等；本机 soft/hard nofile 都 1048576；accept 的 EMFILE 分支只记录错误 | 不能只用 nofile 推导连接能力；还受系统 file-max、内存和客户端限制；原始环境保存 file-nr/file-max |
| listen backlog | `Socket::listen(...,1024)`，somaxconn=4096；`Acceptor::handleRead` 一次 accept；tcp_max_syn_backlog=512 | backlog 是等待 accept 的已完成连接队列，不是总连接上限；100/s 平滑建连未覆盖突发重连风暴 |
| 单连接内存 | 上述对象和两个初始 Buffer；Buffer 可增长，ManagementState 保存状态副本，最多保留 1000 条离线设备记录 | 不能把 RSS/连接数当精确对象大小，也不能把关闭后 RSS 未完全下降直接等同泄漏；需 heap profiling/长期多轮验证 |
| TCP socket buffer | Socket 未设置 SO_RCVBUF/SO_SNDBUF；本机 tcp_rmem=4096/131072/33554432，tcp_wmem=4096/16384/4194304 | sysctl 是调节参数，不是每 socket 实际已占用量；内核缓冲不计入进程 RSS，慢端要结合 `ss -m`/socket memory 观察 |
| 单 loop CPU | `EventLoop::loop` 串行执行所有 Channel、业务和 pending callback | 一个 loop 忙会拖延其所有连接；本次逐 TID CPU 和 5 秒窗口检测，未直接测 callback 执行耗时 |
| 多 I/O 负载均衡 | `getNextLoop` 按连接轮询，无按负载迁移 | 连接数均匀不保证消息量/CPU 均匀；本次均匀设备模型未覆盖热点连接 |
| 协议解析 | key=value，istringstream/getline/substr/std::map，状态数值转换，codec 拷贝完整帧；注册重复 parse | 没有设备 JSON 解析成本；管理 HTTP 的 JSON 生成是另一条路径，本次未开启 Web |
| ConfigDiff 等 callback | ConfigSnapshot parse/拷贝、ManagementState 锁内 compare、逐字段日志都在 I/O loop | 本次仅启动时一次无基线快照；不能推导大快照/大量漂移时吞吐 |
| mutex / shared state | sessions、Registry、Session、ManagementState、Logger 多把锁，主线程 O(N) 超时扫描持 Registry 锁 | 锁是否主导耗时需要锁等待/火焰图证据，增加线程不保证线性扩展 |
| 日志输出 | 每事件 INFO、全局锁、每条 flush；本次 stdout/stderr 写普通文件 | 日志量实测可量化；文件缓存、磁盘和终端差异会改变结果，本次没有关闭日志对照实验 |
| 带宽 | 每个请求有应用 ACK，TCP 有额外协议开销；本次使用 loopback | 未经过真实 NIC/交换机/互联网，不能声称验证物理链路容量；应用字节数不是线速字节数 |
| 客户端 | 一个 Python asyncio 进程；每设备单个在途请求，ACK 校验/RTT/列表保存也耗 CPU/内存 | 服务端与发包器共机；漏发、调度滞后或客户端单核满载可能先限制测试，需独立多进程/多机发包再分辨 |

backlog 与 SYN 队列区别据 [listen(2)](https://man7.org/linux/man-pages/man2/listen.2.html)；TCP 缓冲参数据 [tcp(7)](https://man7.org/linux/man-pages/man7/tcp.7.html)。所有“可能”只表示机制风险，不表示本次已经发生。

## 测试合同与复现

```bash
cmake -S . -B build-capacity-20260918 -DCMAKE_BUILD_TYPE=Release
cmake --build build-capacity-20260918 -j 4
python3 -B scripts/test_load_devices.py
ctest --test-dir build-capacity-20260918 --output-on-failure
python3 -B scripts/run_capacity_test.py \
  --server build-capacity-20260918/apps/device_manager/device_server \
  --output-dir build-capacity-20260918/capacity-run
```

输出目录必须全新，重跑改目录名，不覆盖已有证据。环境：WSL2 Linux x86_64，12 个可用逻辑 CPU，MemTotal=7805580 KiB（约 7.44 GiB），nofile soft/hard=1048576；当前 init.scope 的 cpu.max/memory.max 为 max。CPU 100% 表示一个逻辑 CPU，服务端 4 个线程不等于可以使用全部 12 核；另记录整机 busy%。

负载：100 → 500 → 1000 → 2000 → 5000，100 次/秒限速发起连接，所有建连尝试完成后统一 60 秒稳态；heartbeat/status 各 1 秒，按设备相位错开。启动阶段每设备额外一次 register 和一次 config_snapshot，建连等待期间保持心跳；它们在总帧核对中但不进入稳态消息速率。每设备等待 ACK 再发下一请求，因此 RTT 很高时会产生少发，不能当成严格开环满负载生成器。

复用原工具核对 sent=ACK=服务端收帧、各消息类型计数、全部注册/正常断开、无拒绝/超时/非法帧、Registry 清空、fd 回到基线；准备探针产生额外一个无业务 TCP 连接，单独计数。本次工具还采每 TID CPU/缺页/上下文切换、RSS、fd、按服务端端口筛选的 ESTABLISHED 和 TCP 队列、错误日志。采样约每 0.25 秒加采样耗时；`/proc` 数据非原子，CPU 用实际时间差归一化。进程 stat 缺页与线程上下文切换均取稳态首末差，上下文切换汇总所有线程而不是只看主线程。

停止升档：原工具任一核验失败/漏发；压测端平均 CPU≥90% 单核、服务端平均 CPU≥350% 或任一进程 RSS≥512 MiB；额外检测任线程 5 秒 CPU≥85%、整机平均 busy≥85%、fd≥soft limit 的 80%、60 秒 RSS 同时增长超过 16 MiB 和 20%、p99 相对 100 档同时超过 5 倍且高于 50 ms，或出现服务端 ERROR/FATAL。上述是保守的测试停止规则，不是预先定义出来的程序极限；短瞬时抖动、窗口端点漏发必须另外说明。

RTT 是客户端从发送到完整且合法 ACK 的应用往返，包含客户端调度，不是服务端独占处理时间。RTT 统计仅覆盖请求和 ACK 都落在稳态窗口内的消息；窗口最后一条若跨边界完成，会导致稳态速率略低，即使总 ACK 对账完全一致。

验证：fresh Release 构建成功，15/15 Python 工具测试、16/16 CTest 通过。第一次工具测试被默认沙箱禁止绑定 socket，保留失败记录；允许本地 socket 后通过。此限制属于执行环境，不是服务端故障。

## B. 实测结果

CPU 为稳态均值，100%=一个逻辑 CPU；max thread CPU 列是最忙 I/O 线程的稳态均值 / 最大连续约 5 秒窗口值。RSS/fd 为稳态采样峰值。msg rate 只数窗口内完成合法 ACK 的 heartbeat/status，不包括注册、预热或 ACK 帧本身。

| clients | msg/s | connected / registered | failed / unexpected disconnect | server CPU | max thread CPU（均值 / 5s） | RSS MiB | fd | errors（客户端 / 服务端） | 判定 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 100 | 200.00 | 100 / 100 | 0 / 0 | 4.98% | 1.69% / 1.95% | 5.00 | 116 | 0 / 0 | 通过 |
| 500 | 1000.00 | 500 / 500 | 0 / 0 | 22.55% | 7.59% / 8.19% | 6.92 | 516 | 0 / 0 | 通过 |
| 1000 | 2000.00 | 1000 / 1000 | 0 / 0 | 41.19% | 13.80% / 14.66% | 9.22 | 1016 | 0 / 0 | 通过 |
| 2000 | 3999.95 | 2000 / 2000 | 0 / 0 | 69.39% | 23.13% / 24.32% | 13.94 | 2016 | 0 / 0 | 通过 |
| 5000 | 8665.97 | 5000 / 5000 | 0 / 0 | 97.04% | 32.33% / 34.10% | 28.04 | 5016 | 0 / 0 | 触发停止规则：no_resource_pressure,no_missed_deadlines,generator_exit_ok,p99_gt_50ms_and_5x_baseline |

| clients | generator CPU / RSS MiB | RTT p50 / p95 / p99 / max ms | 调度滞后 p99 / max ms | missed deadlines | ESTABLISHED min–max |
|---:|---:|---:|---:|---:|---:|
| 100 | 7.89% / 24.44 | 0.432 / 0.786 / 0.929 / 1.338 | 3.088 / 3.779 | 0 | 100–100 |
| 500 | 31.81% / 31.65 | 0.366 / 0.660 / 0.853 / 10.167 | 2.164 / 9.380 | 0 | 500–500 |
| 1000 | 48.46% / 40.34 | 0.345 / 0.661 / 0.943 / 20.093 | 1.870 / 21.988 | 0 | 1000–1000 |
| 2000 | 65.17% / 58.09 | 0.264 / 0.728 / 2.317 / 40.920 | 4.670 / 43.462 | 0 | 2000–2000 |
| 5000 | 101.91% / 109.73 | 257.653 / 437.131 / 515.241 / 660.680 | 974.351 / 1129.801 | 76826 | 5000–5000 |

| clients | I/O TID: CPU 均值% | main CPU% | minflt / majflt 增量 | 全线程 voluntary / involuntary cs 增量 | 整机 busy% | 日志 MiB/s |
|---:|---|---:|---:|---:|---:|---:|
| 100 | 143991: 1.67; 143992: 1.69; 143993: 1.61 | 0.017 | 0 / 0 | 12025 / 66 | 3.19 | 0.063 |
| 500 | 144366: 7.41; 144367: 7.51; 144368: 7.59 | 0.033 | 0 / 0 | 61677 / 402 | 10.63 | 0.316 |
| 1000 | 144654: 13.67; 144655: 13.80; 144656: 13.70 | 0.017 | 0 / 0 | 177599 / 468 | 12.71 | 0.631 |
| 2000 | 144910: 23.11; 144911: 23.08; 144912: 23.13 | 0.050 | 2 / 0 | 397453 / 435 | 18.26 | 1.259 |
| 5000 | 145413: 32.30; 145414: 32.33; 145415: 32.33 | 0.118 | 7 / 0 | 668958 / 1241 | 25.97 | 1.905 |

| clients | 总 sent = ACK = server frames | 稳态完成 ACK / 计划消息数 | RSS 首→尾 KiB | fd 基线→峰值→关闭后 | 正常断开 / Registry 成功移除 |
|---:|---:|---:|---:|---:|---:|
| 100 | 12213 | 12000 / 12000 | 5116→5116 | 16→116→16 | 100 / 100 |
| 500 | 62142 | 60000 / 60000 | 7088→7088 | 16→516→16 | 500 / 500 |
| 1000 | 126896 | 120000 / 120000 | 9440→9440 | 16→1016→16 | 1000 / 1000 |
| 2000 | 264343 | 239997 / 240000 | 14264→14272 | 16→2016→16 | 2000 / 2000 |
| 5000 | 677169 | 519958 / 600000 | 28688→28716 | 16→5016→16 | 5000 / 5000 |

原始证据：[汇总 JSON](../build-capacity-20260918/capacity-run/capacity-summary.json)、每档 `samples.json`、`server.log`、`generator.log`、`load.json`、`capacity-result.json`、`errors.log`。便于归档的汇总副本见 [performance-results/2026-09-18-capacity.json](performance-results/2026-09-18-capacity.json)。

判定与边界：

* **真实测到：100/500/1000/2000 档通过**。每档 60 秒，连接成功率 100%，发送/ACK/业务事件逐类型核对通过，无异常断开、无拒绝、无服务端错误日志、无漏发；清理后 fd 均回到 16。
* **真实测到：5000 档只证明连接保持与已发消息闭环，不证明满足规定频率**。5000 个 ESTABLISHED 在整个采样窗口内保持；677169 条总请求全部 ACK，与服务端收帧一致；没有网络/协议错误，但稳态 ACK 仅 8665.97/s，相对目标 10000/s 只有 86.66%。因此“没有崩溃、连接都成功”不能作为容量通过结论。
* **真实测到：5000 档压测端约占满一个核**（进程均值 101.91%，/proc 多文件非原子和时钟计量下略超过 100%，不代表 Python 单线程能同时用两个核），调度滞后 p99=974.35 ms，ACK p99=515.24 ms，相对 2000 档 2.317 ms 大幅恶化。该档发包器只有一个线程；最忙服务端 I/O 线程均值 32.33%、最大 5 秒窗口 34.10%，服务端总 CPU 97.04%，整机 busy 25.97%。未观察到服务端 EventLoop 单核饱和或整机 CPU 饱和。
* **少发与消息失败要分开**：5000 档计划 600000 条，实际稳态调度发送 522497 条（`scheduling_lag_ms.count`，每次进入 exchange 前记录一次），少发 77503 条；窗口内完成 ACK 519958 条，另 2539 条在窗口外完成。工具 `missed_deadlines=76826` 是漏调度事件计数，不是精确的少发条数：窗口末尾 break 只加一次，没有枚举此设备所有剩余计划消息。因此报告同时给出原始计数和计划/实际差，不将少发写成服务端丢包。
* **资源观察**：5000 档服务端 RSS 首尾 28688→28716 KiB，60 秒增长 28 KiB；无 majflt，fd 峰值 5016 远离 1048576；没有大量断开或服务端 ERROR。客户端会保存每条 RTT/调度滞后样本，RSS 随测试进程内样本积累增长，这是工具代码可解释的额外占用。单轮短测不能证明无泄漏；ManagementState 还会保留最多 1000 条离线记录，不能把 fd 已回收但 RSS 不回到初值直接认作泄漏。
* **根据证据作出的机制判断**：压测端 CPU 和调度已形成明显限制；ACK RTT 同时包含客户端事件循环等待，不能将 515 ms 全算作服务端处理时间。服务端同步日志/锁等待仍可能贡献延迟，低 CPU 也不等于没有阻塞；本次未做 off-CPU/锁等待剖析，不能断言压测端是唯一瓶颈。
* **可对外表述的范围**：本次在当前机器、3 个 I/O 线程、INFO 同步文件日志、heartbeat/status 各 1 秒、每档 60 秒的条件下，完整负载要求验证到 **2000 个模拟设备长连接，约 4000 请求/s**。5000 个连接可以建立和维持，但测试系统未维持规定频率且时延恶化，标记不通过。**2000 不是已测出的服务端极限，5000 也不是已确认的服务端极限；更高并发是否支持仍未验证。**
* 只覆盖均匀小消息、同机回环、一个在途请求/设备、无 Web 轮询、无配置基线比较；没有覆盖异机网络、丢包、慢读端、突发重连、热连接、复杂配置快照或长时间稳定性。若未来最高档全部通过，应写“仅验证到 X 个连接，不能据此声称 X 是极限，也不能声称更高一定支持”；本次最高档未通过，故不使用“5000 完整通过”的措辞。


## C. 面试回答

1. **为什么选 Muduo？** 业务是大量设备 TCP 长连接，定期注册、心跳、状态上报，连接大多处于等待。epoll + nonblocking + Reactor 让少量线程处理就绪连接，避免线程数随连接数线性增长。本项目直接复用 EventLoop、TcpServer、TcpConnection、Channel 和 Codec 完成网络与业务分层；没有拿线程版做对照压测，所以这是设计机制理由。
2. **网络模型怎么工作？** 主 loop 经 epoll/acceptChannel 接收连接，accept4 获取非阻塞 fd，TcpServer 建立 TcpConnection 并轮询分配到 3 个 I/O loop。连接在所属 loop 注册 Channel；可读时 epoll → Channel → TcpConnection::handleRead → Codec 拆长度帧 → DeviceServer 按 type 分发，更新 session/管理状态并返回 ACK。同一连接回调串行，跨 loop 的共享设备表和日志仍要同步。
3. **当前实测并发能力是多少？** 本机 Release、3 个 I/O 线程、每设备每秒一次 heartbeat 和一次 status，100/500/1000/2000 档各 60 秒通过，2000 档约 4000 请求/s、ACK p99 2.317 ms。5000 个 TCP 连接都成功，但吞吐只有约 8666/s、发生少发与明显延迟恶化，不能称为 5000 设备完整负载验证通过。
4. **当前观察到的主要限制是什么？** 5000 档单进程 Python 发包器接近一核满载、调度 p99 接近 1 秒，是这套压测系统已观察到的限制；服务器每 I/O 线程约 32%，没有证据表明服务器 CPU/fd/内存已到极限。同步日志全局锁、业务共享锁和 I/O 线程内配置比较是源码确认的潜在扩展约束，但主导程度没有测定。
5. **下一步怎么优化？（未来工作，未实施）** 首先将发包器拆成多个进程或独立机器，保留唯一设备 ID、统一负载窗口、每端 CPU/漏发/ACK 对账，再在 2000–5000 间细分并重复测；把网络 RTT 与客户端调度耗时、服务端 callback 时间分开。随后以 profiling 验证热点，分别做“低层 INFO 改 DEBUG”“有界异步日志”的对照；不能悄悄改变日志条件后沿用旧结论。若共享锁明显，考虑按 loop 分片 session/设备状态或缩短锁持有时间；重 ConfigDiff 放到有界业务执行器，结果回投所属 loop并保持顺序和生命周期。再按测得瓶颈考虑增 I/O 线程、解析分配优化、发送缓冲硬上限和慢客户端背压、fd/backlog 调整及多实例分片，最后用复杂快照/重连/慢读/长时测试重新划定边界。

