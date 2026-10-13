# 本轮学习复盘

## 真实调用链

连接：`EventLoop::loop → EPollPoller::poll → Channel::handleEventWithGuard → Acceptor::handleRead → TcpServer::newConnection → EventLoopThreadPool::getNextLoop → TcpConnection::connectEstablished → DeviceServer::onConnection`。

消息：`load_devices.run_load.device → exchange → StreamWriter.write → TCP → TcpConnection::handleRead → Buffer::readFd → DeviceMessageCodec::onMessage/decode → DeviceServer::onFrame`。

分发：`handleRegister → DeviceRegistry::add / DeviceSession::completeRegistration`；`handleHeartbeat → DeviceSession::updateLastSeen`；`handleStatusReport → DeviceSession::updateStatus`；`handleConfigSnapshot → DeviceSession::updateConfigSnapshot`。

响应：handler → `DeviceMessageCodec::send → TcpConnection::send → sendInLoop`；客户端 `readexactly(4) → readexactly(length) → parse_ack`。

关闭：`TcpConnection::handleRead` 读到 EOF → `handleClose → DeviceServer::onConnection` 清 Session/Registry → `TcpServer::removeConnection → removeConnectionInLoop → TcpConnection::connectDestroyed`。

真实设备：`raspi_device_agent.cc` 的 `main → runSession → requestAndParse`，状态/快照经 `collectSystemStatus`、`collectNetworkStatus`。现有 Mock 是一个阻塞连接，依次发送有限心跳和状态；本轮不启动数百个 Mock 进程。

## 核心文件职责

| 文件 | 为什么存在；输入 → 输出 | 线程 / 生命周期 |
| --- | --- | --- |
| load_devices.py | 复用集成测试分帧/注册构造；参数 → 协议消息、ACK/字节/RTT/调度统计 JSON | 单 asyncio loop，每设备一协程；writer 在 finally 关闭，一个设备等待不阻塞其他设备 |
| run_performance_baseline.py | 防止将启动 N 个任务当成功；参数 → `/proc` 样本、日志核验、fail-stop 结果 | 单线程控制两个子进程；每档新 server，finally 只终止自己创建的进程 |
| test_load_devices.py | 防止工具报假绿；边界/异步假 ACK → unittest 断言 | unittest 独立事件循环，假服务仅测工具；真实兼容性另做 C++ smoke |
| BaselineLoaderTest.cc / 两处应用 CMakeLists.txt | 避免临时文件写出仓库；TMPDIR → build/test-tmp | 原测试 fixture 生命周期，保留原断言和析构清理 |

## 今天必须掌握的 5 点

1. TCP 是字节流，一次 read 不等于一条消息。4 字节网络序长度、64 KiB body 上限、缓存半包和循环消费粘包；Python 也要 readexactly。
2. 多 Reactor 不是每连接一线程。主 loop 接入，线程池轮询分配 I/O loop；同一连接回调在所属 loop，跨连接并发，Registry 需要同步。不同线程日志可乱序，不能用最后一行在线数判断泄漏。
3. epoll 就绪不代表请求完成。`poll → Channel → handleRead` 后还有解析、锁、业务、日志和 ACK；CPU 低不证明无延迟。
4. 连接规模不等于吞吐极限。N 个设备两类 5 s 周期消息只供给 0.4N 请求/s；稳态不含建连爬升，限速建连不是风暴测试。
5. 指标必须说明口径。无 request ID 时用单在途 ACK 关联响应；RTT 端到端，CPU 100% 指一核，RSS 非净堆，fd 回落只证明本次描述符回收。

## 5 个面试问题

1. TCP 粘包/半包怎么处理？→ 长度头收齐、校验上限、等待完整 body，一次可解多帧。→ `DeviceMessageCodec::decode/onMessage`、`load_devices.exchange`。
2. 500 连接要 500 线程吗？→ 主 Reactor 接入，固定 I/O loop 复用 epoll；每连接保存 Session，回调不宜阻塞。→ `TcpServer::newConnection`、`EventLoopThreadPool::getNextLoop`。
3. 测出 200 msg/s 就是最大吞吐吗？→ 可能仅是 500 设备的负载供给；需提高消息率并观察漏发、CPU、尾延迟定位极限。→ `run_load` 中 due/phase/missed_deadlines。
4. 如何证明已注册且消息被处理？→ 校验 ACK type/status/device_id，再与 server 注册、收帧、类型事件核对，失败停档。→ `parse_ack`、`run_step.checks`。
5. fd 回落但 RSS 未回落一定泄漏吗？→ 不能，分配器/线程栈可保留；需同进程循环建连、长时趋势和内存工具。→ `sample/summarize`、`DeviceServer::onConnection`、`TcpServer::removeConnectionInLoop`。

本轮工具自身发现并修复了三处错误：浮点累加会误判窗口终点，应按序号乘间隔计算相对时间并明确右开区间；并发关闭日志不能取最后一行，应核对 add/remove 和归零证据；日志前缀可能紧贴事件名，事件解析不能假定时间戳后总有空格。对应测试为 `test_exclusive_window_end_tolerates_float_roundoff`、`test_out_of_order_close_logs_are_reconciled_by_removal`、`test_interleaved_timestamp_does_not_hide_event`。

## 3 个必须亲自操作的任务

1. 跑 10 客户端，稳态用 `ss -tnp` 看端口，用 `ls /proc/<server-pid>/fd` 对比连接前中后。解释 loopback 两端 socket 数为何不同于 server fd。
2. 算 100/500 客户端理论 msg/s，再从 load.json 用 steady_messages / duration 重算；解释 total 为什么更多，以及 ACK 为何不另算业务请求。
3. 从 `TcpServer::newConnection` 找 callback 绑定，跟到 `DeviceServer::handleHeartbeat` 和 ACK；解释一档 P99、generator 调度延迟和日志增长，并列出证据不支持的结论。
