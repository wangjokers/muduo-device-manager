# 多设备压力测试基线

范围：最小外部观测和模拟 TCP 长连接阶梯验证，不是生产容量认证。
所有结果来自 2026-09-05 本轮 fresh build，不引用旧 build 或历史日志。

## 观测口径

| 指标 | 分类 | 本轮获取方式 / 限制 |
| --- | --- | --- |
| 当前在线设备 | A 已存在且输出 | `DeviceRegistry::size()`；事件的 `online_devices` 是瞬时快照，不是查询接口；并发日志顺序不代表状态更新顺序 |
| 累计连接数 | C 极小外部统计 | `device_connection_up`；扣除一条不发消息的就绪探针 |
| 注册成功 | C 极小外部统计 | `device_registered` 与客户端成功 ACK 核对 |
| 注册失败 | C 极小外部统计 | 客户端注册阶段失败，连接失败单列；重复 ID 日志不能覆盖全部注册错误 |
| 总收帧 / 拒绝帧 | A 已存在且输出 | 原子量 `receivedFrames_` / `rejectedFrames_` 在断开时输出，取全日志最大值 |
| 各 message type | C 极小外部统计 | 成功业务事件数与客户端各类型 ACK 数核对 |
| 协议解析失败 | C 有限外部观测 | 非法长度、客户端坏 ACK、server rejected_frames 分列；后者含业务拒绝，不冒充纯解析错误 |
| 心跳超时 | C 极小外部统计 | `device_timeout`，不计 scanner_started |
| 收发字节 | C / D | 客户端应用层帧（含 4 字节头）；不是网卡流量，服务端 syscall 字节计数暂缓 |
| 当前 TCP Session | B 已有状态无独立输出 | `sessionsByConnection_`，不新增 metrics 接口 |
| CPU / RSS / fd / 线程 | C 外部读取 | 每 250 ms 采样两个进程的 `/proc`，CPU 单逻辑核为 100% |
| 日志增长 | C 外部读取 | stdout/stderr 写普通文件，采样长度，不改变日志行为 |

不增加 Metrics 类，不改生产 Reactor、协议、Session、Registry、Agent。

## 可复现步骤

输出目录必须在仓库内且不存在，结果独占创建以免覆盖证据。以下从仓库根目录运行：

```bash
mkdir build-perf-20260905
mkdir build-perf-20260905/test-tmp
TMPDIR="$PWD/build-perf-20260905/test-tmp" cmake -S . -B build-perf-20260905 -DCMAKE_BUILD_TYPE=Release
TMPDIR="$PWD/build-perf-20260905/test-tmp" cmake --build build-perf-20260905 -j2
ctest --test-dir build-perf-20260905 --output-on-failure -E integration
ctest --test-dir build-perf-20260905 --output-on-failure -R integration
python3 -B scripts/test_load_devices.py -v
python3 -B scripts/run_performance_baseline.py --server build-perf-20260905/apps/device_manager/device_server --output-dir build-perf-20260905/smoke --steps 2 --duration 2 --heartbeat-interval 0.2 --status-interval 0.2
python3 -B scripts/run_performance_baseline.py --server build-perf-20260905/apps/device_manager/device_server --output-dir build-perf-20260905/sanity --steps 10 --duration 10
python3 -B scripts/run_performance_baseline.py --server build-perf-20260905/apps/device_manager/device_server --output-dir build-perf-20260905/ladder --steps 10,50,100,200,500 --duration 30
```

独立工具支持 `--clients --connect-rate --heartbeat-interval --status-interval --duration --host --port --ack-timeout --output`。
仅连接你有权测试的服务。runner 固定 loopback，独立负载工具允许指定远端。

## 负载模型和验收

- 每档新 server，默认 3 个 I/O Reactor 和一个主 Reactor；超时扫描由主 loop 的 `runEvery` 定时器执行，无额外扫描线程。
- 默认最多 100 次/s 发起连接，不补发积压连接，不是同时连接风暴。
- 每设备 register → 一次合法合成 config_snapshot → 周期 heartbeat/status_report → 正常 close。
- 全部连接尝试及初始快照结束后进入公共稳态窗口；爬升期早连接设备继续发心跳。
- heartbeat/status 均为 5 s，按设备编号错开相位。理论请求率 `N/5 + N/5`；注册、初始快照、爬升心跳不计入稳态。
- 每设备一个在途请求，跨设备异步并发；ACK 超时 5 s，不重连。跟不上时计 missed_deadlines，不靠补发突发掩盖背压。
- RTT 是写请求到收齐并校验 ACK 的客户端往返耗时，含客户端调度和服务端耗时，不等于服务端处理时间；分位数用 nearest-rank。
- total 包含全部请求；稳态只计窗口内完成的周期请求 ACK，不把 ACK 再算一条业务消息。
- 全部注册、全窗存活、无漏发、请求/ACK 一致，server 收帧和各类型事件核对一致、无拒绝/超时、连接全关闭、Registry 回零、fd 回基线才继续升档。
- Registry 回零以注册数减成功移除数为零、移除设备 ID 去重数等于 N、已注册设备关闭事件出现 online_devices=0 三重证据核验；不把就绪探针的零值或最后一行当作结论。
- 就绪探针单独增加 1 条未注册连接；设备数不包含它。
- 等客户端关闭、fd 回落后 SIGTERM 本次启动的 server；退出码 -15 是清场，不代表已验证优雅退出。

CPU 均值由稳态内首末样本的 `(Δutime + Δstime) / CLK_TCK / Δwall × 100` 得到；峰值为相邻样本最大值。
RSS/fd/线程取稳态样本峰值。日志稳态速率也由首末稳态样本求差，total growth 则包含爬升及关闭、不含就绪探针。
`tx_application_bytes` 是客户端交给 writer 的帧字节，失败时不保证全部送达；`rx_application_bytes` 是实际读完的头/body 字节，均不含 TCP/IP 头或重传。

## 测试环境

- Linux `6.18.33.2-microsoft-standard-WSL2`、x86_64、glibc 2.39；仓库在 WSL ext4 文件系统。
- AMD Ryzen 5 4600H；进程可用 12 个逻辑 CPU；`MemTotal=7805592 KiB`。
- GNU C++ 13.3.0、CMake 3.28.3、Python 3.12.3，Release `-O3 -DNDEBUG -std=gnu++11`。
- `RLIMIT_NOFILE` soft/hard 均为 1048576，未修改限制；`CLK_TCK=100`。
- Server、generator、sampler 位于同一台 WSL2 主机，无 CPU 绑核，不隔离其他系统活动。
- 原提交 `94c2a239aa0cd144ee7a6864199ae37db9e3329c` 加当前工作树；保留用户在 Acceptor/Channel/EPollPoller 的注释修改与两份未跟踪阶段小结，没有 reset/checkout/stash。
- Server 参数：`--host 127.0.0.1 --port 19490 --threads 3 --heartbeat-timeout-seconds 30 --heartbeat-scan-seconds 1`；无 baseline-dir。
- Generator 正式参数：`--connect-rate 100 --heartbeat-interval 5 --status-interval 5 --duration 30 --ack-timeout 5`，clients 逐档变化。
- 日志写本次 build 下普通文件，保留现有 INFO 输出；未使用终端滚屏或禁用日志获得更漂亮数据。

## 构建与功能验证

1. 新建 `build-perf-20260905`，fresh configure/build 成功；只有 CMake 旧最低兼容版本弃用提示，没有安装依赖。
2. 单元测试首次沙箱内 7/11 通过，4 项因 socket 操作被禁止失败；最小 Python `socket(AF_INET, SOCK_STREAM)` 独立复现 `EPERM`。经权限审核放开本地网络限制后原有 **11/11 通过，4.08 s**，不是通过改断言修复。
3. 原有两项集成测试 **2/2 通过，3.88 s**；包含真实 Agent 配置快照链路。
4. 新工具契约测试最终 **13/13 通过**：长度头、ACK 类型/身份/格式、业务拒绝、ACK 超时、注册后断连、完整生命周期、分位数、窗口边界和并发日志解析。
5. 最终功能 smoke、10 客户端 sanity 和正式阶梯分别输出到 `smoke-log-parser`、`sanity-log-parser`、`ladder-final`。

CTest 日志：`build-perf-20260905/unit-tests.log`（沙箱失败）、`unit-tests-local-network.log`（成功）、`integration-tests.log`。
原始 server.log、load.json、samples.json、result.json、environment.json、summary.json 均保留在本次 build 子目录；build 目录按原 .gitignore 忽略。

## 开发中发现的异常（不隐去失败记录）

- `smoke/2`：44 请求/ACK 一致，但浮点累加使终点被误判为额外发送时刻，工具记录 1 个 missed_deadline，拒绝升档。改为按序号计算相对 deadline，并加右开区间边界回归测试。
- `sanity-final/10`：60 请求/ACK 一致、fd 回 16，但工具错误地把最后一行 online=2 当最终在线数。日志已先出现 online=0；这是多 I/O 线程状态读取和输出乱序。改为注册/移除/零值证据联合核验。
- `ladder/50`：700 请求/ACK 一致、全部移除、fd 回 16，但旧解析器计数 down=50/up=51，因此停档。完整日志包含被时间戳紧贴的 `11:16:03device_connection_down`；去掉事件名前不成立的单词边界要求后，原文件只读重解析得到 up/down 均为 51。仍保留旧失败结果，重新跑完整阶梯，不把旧结果改成通过。
- 三处工具修正都增加回归测试；合法服务端业务拒绝与坏 ACK 协议错误也已分开统计。没有为通过压测改服务端、关闭日志或放宽“全部注册/无错误/资源回收”条件。

## 阶梯结果

最终正式阶梯开始于 **2026-09-05 03:18:07 UTC（北京时间 11:18:07）**，5 档依次通过。仅使用 `ladder-final` 数据，1000 未执行。
可随代码保存的完整 JSON（含环境、哈希、逐档统计、功能验证、原测试日志和排除的失败尝试）见 [performance-results/2026-09-05.json](performance-results/2026-09-05.json)。

| requested | connected | registered | 注册失败 | 意外断连 | 全程请求 = ACK | 稳态消息 | msg/s | 稳态 / 客户端全程 s |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | 10 | 10 | 0 | 0 | 140 | 120 | 4.00 | 30 / 30.119 |
| 50 | 50 | 50 | 0 | 0 | 700 | 600 | 20.00 | 30 / 30.586 |
| 100 | 100 | 100 | 0 | 0 | 1400 | 1200 | 40.00 | 30 / 31.154 |
| 200 | 200 | 200 | 0 | 0 | 2800 | 2400 | 80.00 | 30 / 32.346 |
| 500 | 500 | 500 | 0 | 0 | 7067 | 6000 | 200.00 | 30 / 35.788 |

各档 connect_failed、客户端 protocol_errors、server_rejections、服务端 rejected_frames、invalid_frame_lengths、heartbeat_timeouts **均为 0**。
各档全部正常关闭，成功 Registry 移除数及唯一设备 ID 数均为 N，并有已注册连接关闭时 online_devices=0 的证据。
服务端累计连接建立/关闭均为 N+1（额外 1 是就绪探针），逐类型事件数与 ACK 全部一致。

500 档全程 7067 条包含 register 500、初始 config_snapshot 500、heartbeat 3067、status_report 3000；其中 67 条心跳属于爬升期。稳态为 heartbeat/status 各 3000，不把爬升期算入 200 msg/s。
本档客户端累计提交 764783 字节、读取 658257 字节，均为含长度头的应用层数据，不是链路带宽。

| clients | Server CPU 均值 / 采样峰值 % | RSS 基线 / 稳态峰值 / 关闭后 KiB | fd 基线 → 峰值 → 关闭后 | 线程 | 全程日志增量 bytes | 稳态日志 KiB/s |
| ---: | ---: | ---: | --- | ---: | ---: | ---: |
| 10 | 0.10 / 7.96 | 4396 / 4576 / 4576 | 16 → 26 → 16 | 4 | 67496 | 1.43 |
| 50 | 0.57 / 3.99 | 4424 / 4768 / 4768 | 16 → 66 → 16 | 4 | 313122 | 6.60 |
| 100 | 0.93 / 7.96 | 4432 / 4976 / 4980 | 16 → 116 → 16 | 4 | 620000 | 13.03 |
| 200 | 1.95 / 7.93 | 4376 / 5348 / 5348 | 16 → 216 → 16 | 4 | 1236647 | 25.93 |
| 500 | 4.96 / 11.85 | 4348 / 6536 / 6544 | 16 → 516 → 16 | 4 | 3118641 | 64.79 |

CPU 单逻辑核为 100%，不是整台 12 核机器的百分比；低 CPU 的离散采样峰值受 10 ms tick 量化影响。
RSS 关闭后未完全回到基线：500 档为 6544 KiB，不能据此判断泄漏，也不能声称“无内存泄漏”。本次直接支持的是 fd 全部回收、在线 Registry 清空。

| clients | ACK RTT P50 / P95 / P99 ms | Generator CPU 均值 % | Generator RSS 峰值 KiB | 调度延迟 P99 ms | missed_deadlines |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | 0.509 / 0.764 / 0.861 | 0.17 | 23656 | 2.626 | 0 |
| 50 | 0.473 / 0.867 / 1.168 | 0.87 | 24004 | 3.406 | 0 |
| 100 | 0.402 / 0.775 / 0.927 | 1.57 | 24432 | 2.769 | 0 |
| 200 | 0.443 / 0.808 / 0.986 | 3.32 | 25096 | 2.330 | 0 |
| 500 | 0.447 / 0.827 / 1.009 | 8.53 | 27908 | 3.024 | 0 |

最终功能 smoke：2/2 注册，44/44 请求/ACK，40 条稳态消息（2 s），全部关闭、fd 回基线。
最终 sanity：10/10 注册，60/60 请求/ACK，40 条稳态消息（10 s），全部关闭、fd 回基线。

## 当前瓶颈判断

**没有定位到服务端吞吐瓶颈。** 500 档的 200 msg/s 恰好是设定供给率，Server 平均 CPU 4.96%、Generator 8.53%，没有漏发；这些数据不支持任何“最大 QPS”说法。
Generator 调度延迟 P99 3.024 ms、最大 5.869 ms，相对 5 s 周期很小；本负载下没有明显客户端供给不足迹象，但不能外推到更高频率。

明确暴露的工程问题是**日志可读性与并发语义**：已真实出现前缀交错、事件输出乱序，导致早期外部计数误判。
源码中 `Logger::setLogLevel` 写共享普通 int、`Logger::log` 读它且同步 `std::endl` 输出，存在并发访问风险和同步日志成本；这不是本轮测出的性能占比。

## 是否值得下一步做日志优化

**值得，但仅限最小日志正确性修复和可控级别开关；吞吐收益证据不足。**
理由是前缀交错已有运行证据，共享日志级别并发访问有源码证据。应保证单条日志完整输出、级别作为本次调用参数，并保留注册/错误/关闭的必要事件。
不能把正常的跨线程状态读取/输出乱序仅靠一把打印锁“修成严格状态顺序”，外部观测仍要核对事件。

500 档稳态日志约 64.79 KiB/s，全程增长 3118641 bytes；当前固定负载仍全部完成，未做开关 A/B 或 profiler，因此**不能宣称日志已成为明显吞吐瓶颈，也不宜直接重构大型异步日志系统**。

## 下一步建议（尚未执行）

1. 保持相同负载和必要业务事件，做最小日志正确性修复及 Reactor 调试日志开关，再进行多次 A/B；同时比较 CPU、P99、日志 bytes/s，不预先承诺提升比例。
2. 固定 500 连接逐步提高消息频率，观察调度漏发、Generator CPU、Server CPU 和尾延迟，先定位饱和位置再决定优化对象；必要时分机生成负载。
3. 同一 server 进程反复建连/释放并长时运行，验证 fd、RSS 和 Registry 趋势；另开一轮真实 Agent ACK 超时、服务端重启、半开和重连恢复验证。

## 简历证据边界

- 本轮可写：实现复用真实协议的限速多客户端工具、ACK/事件交叉核验和 Linux 资源采样；在上述 WSL2 同机条件下，验证 500 条模拟长连接、30 s 稳态、200 请求/s，注册及消息核验全部成功。
- 暂不能写：接入 500 台 Raspberry Pi、1000 连接验证、最大吞吐、生产级高可用、无内存泄漏、日志优化提升百分比。
- 后续有证据才可写：给定条件下日志优化的实测对比、长时资源回收、真实 Agent 故障恢复和重连验证。


## 局限与下一步

同机 loopback 不含实际 LAN/Wi-Fi、真实状态采集开销，不能说接入 N 台 Raspberry Pi。
短测中 fd/在线回收不证明无内存泄漏；每档新进程不能替代同进程反复建连和长期 soak。
250 ms 采样可能漏短峰；低 CPU 时 `/proc` tick 精度有限；RSS 不等于净堆分配。
日志仍同步输出，现有 Logger 共享 logLevel_ 有并发访问风险；成功运行不证明无数据竞争。
未验证半开、重启、重连风暴、持续超载；未启用 baseline-dir，因此不是配置 Diff 性能测试。
缺少日志开关 A/B 和 profiler，不能认定日志是首要瓶颈。

学习材料见 [performance-learning.md](performance-learning.md)。
