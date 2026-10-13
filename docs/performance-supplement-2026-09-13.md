# PC 面试收尾性能补测（2026-09-13）

已完成本机基线复跑与持续运行；频率阶梯在 0.5 秒档按零漏发规则停止，0.2 秒未执行。历史结果保留。

## 代码与观测

Logger 的普通共享 logLevel_ 存在并发读写；即使改为 atomic，分开的 set/log 仍可能串级别。
改为每次 log 显式传入级别，std::mutex 保护时间戳到换行/flush 的完整输出。
Timestamp 已使用 localtime_r，无需改动。锁不提供业务状态变更顺序，Registry 核验继续采用事件平衡、唯一移除 ID 和已注册关闭的零值证据。
不改日志级别、不禁用 INFO、不做异步队列，不宣称修复提高吞吐。

复用 scripts/load_devices.py 的原协议、限速连接、单设备单在途请求；250 ms /proc 采样继续由原 baseline runner 完成。
run_performance_baseline.py 新增 --soak-seconds，单 --steps 值按轮重用同一 server；每轮新 generator。
累计收帧/拒绝帧取轮间差，连接数仅首轮扣除 1 条就绪探针；每轮 fd 对照首次基线，保存 PID/start tick。
结果独占创建；失败停止，进程仅清理本工具启动的实例。

保护阈值：任何核验失败或漏发停止；generator 稳态 CPU >=90%、server >=350% 或任一 RSS >=512 MiB 停止。
CPU 单逻辑核 100%；阈值是实验保护线，不能证明已经达到服务端瓶颈。

首次 B 在第 19 轮因压测端退出时 /proc/fd 采样权限竞态中止，未达到 30 分钟；旧结果完整保留。采样器现仅在 wait(0.05 s) 确认子进程已退出后跳过这类样本，存活进程权限错误仍失败；新增两项回归后工具 15/15 通过。生产二进制未变，最终 B 使用新目录、新进程重新计满 30 分钟。

<!-- RESULTS -->

## 测试环境与版本

- Linux-6.18.33.2-microsoft-standard-WSL2-x86_64-with-glibc2.39；AMD Ryzen 5 4600H with Radeon Graphics，可用 12 个逻辑 CPU；MemTotal:        7805588 kB。
- GCC 13.3.0、CMake 3.28.3、Python 3.12.3；Release `-O3 -DNDEBUG -std=gnu++11`。
- HEAD `94c2a239aa0cd144ee7a6864199ae37db9e3329c` 加工作区修改；未提交、未部署。原修改见 `build-perf-20260913/workspace-before.status` 和 `workspace-before.patch`。
- 原有改动涉及 AGENT/README、两个应用 CMake、DeviceServer、BaselineLoaderTest、Acceptor/Channel/EPollPoller 和未跟踪压测文档/脚本及阶段小结；本轮未覆盖它们。
- 本轮新增/修改：Logger 头/实现、根 CMake、LoggerConcurrencyTest、baseline runner 的同进程模式与压力检查、verify_build.sh 的测试数量 13→14、相关文档。load_devices.py 内容未变。
- 运行时版本/逐源码 SHA256/二进制及动态库 SHA256 见 `tested-version.json` 与 `tested-version-final.json`；可重建源码归档 `tested-sources.tar.gz` 和 `tested-sources-final.tar.gz`，跟踪文件差异 `tested-workspace.patch` 与 `tested-workspace-final.patch`。最终文档及 verify_build.sh 更新另见最终 manifest/patch。
- 同一 PC WSL2 loopback，server/generator/sampler 同机；不绑核、不隔离宿主其他活动。NOFILE soft/hard=1048576；CPU 单逻辑核 100%，250 ms 采样，CLK_TCK=100。
- Server：127.0.0.1:19490，3 I/O 线程、4 总线程，心跳超时 30 s、扫描 1 s，无 baseline-dir；保持原 INFO 和同步文件日志。
- 每轮连接速率 100/s；注册后各发一次合成配置快照，随后心跳/状态，单设备一个在途请求，ACK 超时 5 s，不重连、不补发突发。

## 验证与执行命令

最终离线核对基线、A 与最终 B 共 2,729,403 条 Logger 非空记录，未发现前缀交错；另有 5 条源码已有的非 Logger 启动提示，单独归类。详见 `final-data-validation.json`。

14/14 CTest 通过（8.13 s，含 8 线程 16,000 条 Logger 回归及两项集成）；工具初次 13/13 通过（0.509 s），采样修复后 15/15 通过（详见原日志）。同进程 smoke 两轮均通过，累计帧差分与首次 fd 基线核验成功。首次工具测试因沙箱 loopback socket 权限失败（5 errors），原日志保留，获准本机网络后原测试通过。

以下为完整测试命令记录；路径已存在，复现时必须换新构建/结果目录。独立 server/generator 的展开命令也保存于每轮 result.json。

```bash
# Executed from /home/wang/workspace/muduo/muduo-device-manager.
# Record only: output paths already exist; do not rerun without fresh names.
mkdir -p build-perf-20260913/test-tmp
git diff --binary > build-perf-20260913/workspace-before.patch
git status --short > build-perf-20260913/workspace-before.status
TMPDIR="$PWD/build-perf-20260913/test-tmp" cmake -S . -B build-perf-20260913 -DCMAKE_BUILD_TYPE=Release > build-perf-20260913/configure.log 2>&1
TMPDIR="$PWD/build-perf-20260913/test-tmp" cmake --build build-perf-20260913 -j2 > build-perf-20260913/build.log 2>&1
# First invocation: sandbox socket failure, retained.
python3 -B scripts/test_load_devices.py -v > build-perf-20260913/tool-tests.log 2>&1
# Following network tests ran with approved local network access.
python3 -B scripts/test_load_devices.py -v > build-perf-20260913/tool-tests-local-network.log 2>&1
ctest --test-dir build-perf-20260913 --output-on-failure > build-perf-20260913/ctest.log 2>&1
python3 -B scripts/run_performance_baseline.py --server build-perf-20260913/apps/device_manager/device_server --output-dir build-perf-20260913/baseline-500 --steps 500 --duration 30 > build-perf-20260913/baseline-500.log 2>&1
# Contains smoke, then frequency 5/1/0.5/0.2, then soak; set -e stopped at 0.5.
# Thus 0.2 and soak inside this script did NOT execute.
bash build-perf-20260913/run-supplements.sh
# Independent B run after frequency stop:
python3 -B scripts/run_performance_baseline.py --server build-perf-20260913/apps/device_manager/device_server --output-dir build-perf-20260913/soak-30min --steps 500 --duration 30 --heartbeat-interval 5 --status-interval 5 --soak-seconds 1800 > build-perf-20260913/soak-30min.log 2>&1
bash -n scripts/verify_build.sh
ctest --test-dir build-perf-20260913 -N
# First B stopped in round 19 due to generator-exit /proc sampling permission race.
# After narrow sampler correction and two regression tests:
python3 -B scripts/test_load_devices.py -v > build-perf-20260913/tool-tests-exit-race-fixed.log 2>&1
bash build-perf-20260913/run-soak-final.sh
```

`run-supplements.sh` 的原文（0.5 档返回 1 后自动退出，未执行 0.2 与脚本内 B）：

```bash
#!/usr/bin/env bash
set -euo pipefail
cd /home/wang/workspace/muduo/muduo-device-manager
python3 -B scripts/run_performance_baseline.py --server build-perf-20260913/apps/device_manager/device_server --output-dir build-perf-20260913/soak-smoke --steps 2 --duration 2 --heartbeat-interval 0.2 --status-interval 0.2 --soak-seconds 5 > build-perf-20260913/soak-smoke.log 2>&1
for interval in 5 1 0.5 0.2; do
    python3 -B scripts/run_performance_baseline.py --server build-perf-20260913/apps/device_manager/device_server --output-dir "build-perf-20260913/frequency-$interval" --steps 500 --duration 60 --heartbeat-interval "$interval" --status-interval "$interval" > "build-perf-20260913/frequency-$interval.log" 2>&1
done
python3 -B scripts/run_performance_baseline.py --server build-perf-20260913/apps/device_manager/device_server --output-dir build-perf-20260913/soak-30min --steps 500 --duration 30 --heartbeat-interval 5 --status-interval 5 --soak-seconds 1800 > build-perf-20260913/soak-30min.log 2>&1
```

最终 B 的实际命令脚本：

```bash
#!/usr/bin/env bash
set -euo pipefail
cd /home/wang/workspace/muduo/muduo-device-manager
python3 -B scripts/run_performance_baseline.py --server build-perf-20260913/apps/device_manager/device_server --output-dir build-perf-20260913/soak-smoke-exit-race-fixed --steps 2 --duration 2 --heartbeat-interval 0.2 --status-interval 0.2 --soak-seconds 5 > build-perf-20260913/soak-smoke-exit-race-fixed.log 2>&1
python3 -B scripts/run_performance_baseline.py --server build-perf-20260913/apps/device_manager/device_server --output-dir build-perf-20260913/soak-30min-final --steps 500 --duration 30 --heartbeat-interval 5 --status-interval 5 --soak-seconds 1800 > build-perf-20260913/soak-30min-final.log 2>&1
```

首次 B 在第 19 轮因 generator 退出时读取 /proc/fd 的 PermissionError 中断；前 18 轮通过，不满足 30 分钟。第 19 轮 load.json 记录 7074/7074 请求/ACK，但回收核验中断，不列为通过。旧进程由 runner 清场（非服务端自行崩溃）。随后仅当 wait(timeout=0.05) 确认子进程已退出才跳过该 /proc 样本；存活进程的权限失败仍终止测试。两项回归和新 smoke 通过后，从新进程重新跑完整 30 分钟，未拼接旧时长。

## 原基线与补测 A

稳态完成数只含窗口内完成且校验成功的周期 ACK；注册、初始快照、爬升心跳不计入速率。RTT 含客户端调度、loopback 和服务端处理，使用 nearest-rank，单位 ms。

| 阶段 / 周期 s | 稳态 s | 完成数 / 实际请求率 | ACK P50/P95/P99 ms | 漏发 / 稳态少完成数 | 全程请求=ACK | 判定 |
|---|---:|---:|---|---:|---:|---|
| baseline-500 / 5 | 30 | 6000 / 200.000 | 0.517/0.898/1.101 | 0 / 0 | 7072 | 通过 |
| frequency-5 / 5 | 60 | 12000 / 200.000 | 0.493/0.890/1.094 | 0 / 0 | 13076 | 通过 |
| frequency-1 / 1 | 60 | 60000 / 1000.000 | 0.390/0.701/0.924 | 0 / 0 | 62137 | 通过 |
| frequency-0.5 / 0.5 | 60 | 119998 / 1999.967 | 0.387/0.770/1.160 | 1 / 2 | 123441 | 停止升档 |
| frequency-0.2 | — | 未执行 | — | — | — | 因上一档停档 |

所有已跑 A 档及基线均 500 注册、500 正常断开，connect/register/protocol/业务拒绝/意外断开错误均 0，server 拒绝帧/非法长度/心跳超时均 0，逐类型事件与 ACK 对齐，在线清空。0.5 档仅漏发检查和由此导致的 generator 退出码检查失败。

| 阶段 | Server CPU 均/峰 % | Generator CPU 均/峰 % | Server RSS 基线/峰/关闭后 KiB | Generator RSS 峰 KiB | Server fd 基线/峰/后 | Generator fd 峰 | 调度延迟 P99/max ms |
|---|---|---|---|---:|---|---:|---|
| baseline-500 | 5.30/11.83 | 9.02/15.76 | 4392/6556/6564 | 27952 | 16/516/16 | 507 | 3.312/7.402 |
| frequency-5 | 5.25/11.82 | 8.44/15.70 | 4396/6588/6596 | 28268 | 16/516/16 | 507 | 3.462/6.439 |
| frequency-1 | 22.21/31.28 | 31.84/52.72 | 4400/6592/6600 | 32252 | 16/516/16 | 507 | 2.005/15.546 |
| frequency-0.5 | 39.67/54.94 | 51.55/82.19 | 4428/6592/6596 | 37108 | 16/516/16 | 507 | 2.169/17.194 |

### 失败与瓶颈判断

0.5 秒档计划 120,000 条周期请求，实际启动 119,999 条、窗口内完成 119,998 条；少发 1 条，另 1 条 ACK 在窗口外完成。全程 123,441 请求全部获得 ACK（含注册/快照/爬升）。500 个设备中 499 个发出 120 条 status，编号 499 仅 119 条；原始 failure-analysis.json 保存了核对结果。
最后一台设备的最后一组心跳/状态同在 59.999 s 到期，距 60 s 终点仅 1 ms，两条请求又需串行等 ACK。因此证据与窗口边界调度余量不足一致；调度延迟 P99 2.169 ms、RTT P99 1.160 ms。没有逐请求时间轨迹，不能确定 OS 调度、客户端等待和服务端耗时各占多少。
这是极小缺口（漏发 1/120000），本轮沿用比“明显漏发”更保守的零漏发停档规则；不伪装成通过，不把 0.2 秒目标的 5,000 请求/s 当作结果。
Server 平均 CPU 39.67%、Generator 51.55%，均未到保护阈值，无服务端拒绝或 ACK 超时；没有证据表明服务端处理饱和，也不足以称压测端 CPU 已饱和。观测到的是客户端在有限窗口内未完整供给；1,000 请求/s 是本轮最高完全通过负载，1,999.967 是失败档实测完成率，都不是最大吞吐。
未做修改前后多次 A/B 或 profiler；旧基线与本轮差异不能归因于 Logger，禁止宣称吞吐提升。

## 补测 B：同进程持续运行与回收

同一个 server PID **52651**、启动 tick **1514711**，实测连续存活 **1827.898 s（30.46 min）**，完成 **50 轮 × 500** 设备生命周期。每轮 30 s 稳态，5 s 心跳/状态；轮间只等待清理及采样，不重启 server；首轮有 1 条无业务就绪探针。结束前进程仍活着，随后 SIGTERM 清场（-15），不作为优雅退出证明。
全程累计 **353713 请求 = ACK**；每轮全部注册、正常关闭，零错误/漏发，逐类型 ACK 和累计收帧差分匹配。每轮移除 500 个唯一设备 ID，注册减移除为 0，并观察已注册关闭的 online=0；fd 每轮 **16→516→16**。
RSS 首次空载 4396 KiB；各轮关闭后首值 6600、末值 6752、范围 6600–6752 KiB。尾部 10 轮范围 6748–6752 KiB。初期上升较快，随后缓慢阶梯增长，不能将末期仍有的小幅增长写成完全不增长。逐轮数据如下。

| 轮次 | 全程请求=ACK | 实际稳态请求/s | RTT P99 ms | Server CPU % | Generator CPU % | RSS 稳态峰/关闭后 KiB | fd 关闭后 | 核验 |
|---:|---:|---:|---:|---:|---:|---|---:|---|
| 1 | 7078 | 200.00 | 1.045 | 5.33 | 8.46 | 6588/6600 | 16 | 通过 |
| 2 | 7075 | 200.00 | 1.052 | 5.57 | 8.59 | 6652/6668 | 16 | 通过 |
| 3 | 7073 | 200.00 | 1.088 | 5.35 | 8.56 | 6680/6684 | 16 | 通过 |
| 4 | 7072 | 200.00 | 1.124 | 5.47 | 9.00 | 6692/6696 | 16 | 通过 |
| 5 | 7072 | 200.00 | 1.094 | 5.49 | 8.67 | 6704/6708 | 16 | 通过 |
| 6 | 7073 | 200.00 | 1.078 | 5.39 | 8.96 | 6712/6712 | 16 | 通过 |
| 7 | 7071 | 200.00 | 1.064 | 5.26 | 8.63 | 6712/6712 | 16 | 通过 |
| 8 | 7074 | 200.00 | 1.079 | 5.36 | 8.96 | 6712/6712 | 16 | 通过 |
| 9 | 7075 | 200.00 | 1.069 | 5.42 | 9.11 | 6712/6712 | 16 | 通过 |
| 10 | 7073 | 200.00 | 1.046 | 5.19 | 8.70 | 6712/6712 | 16 | 通过 |
| 11 | 7073 | 200.00 | 1.013 | 5.06 | 8.03 | 6716/6716 | 16 | 通过 |
| 12 | 7072 | 200.00 | 1.034 | 5.28 | 8.04 | 6716/6716 | 16 | 通过 |
| 13 | 7073 | 200.00 | 1.101 | 5.23 | 7.98 | 6716/6716 | 16 | 通过 |
| 14 | 7070 | 200.00 | 1.041 | 5.03 | 8.31 | 6716/6716 | 16 | 通过 |
| 15 | 7071 | 200.00 | 1.098 | 5.32 | 8.25 | 6716/6716 | 16 | 通过 |
| 16 | 7075 | 200.00 | 0.997 | 4.81 | 7.90 | 6716/6716 | 16 | 通过 |
| 17 | 7078 | 200.00 | 1.093 | 5.43 | 9.31 | 6716/6720 | 16 | 通过 |
| 18 | 7070 | 200.00 | 1.090 | 5.35 | 8.82 | 6720/6720 | 16 | 通过 |
| 19 | 7076 | 200.00 | 1.031 | 4.74 | 7.81 | 6720/6724 | 16 | 通过 |
| 20 | 7075 | 200.00 | 1.009 | 4.75 | 7.88 | 6724/6728 | 16 | 通过 |
| 21 | 7076 | 200.00 | 1.027 | 4.74 | 7.73 | 6728/6728 | 16 | 通过 |
| 22 | 7076 | 200.00 | 1.036 | 5.00 | 8.09 | 6728/6728 | 16 | 通过 |
| 23 | 7075 | 200.00 | 1.079 | 5.37 | 8.97 | 6728/6732 | 16 | 通过 |
| 24 | 7070 | 200.00 | 1.008 | 4.78 | 7.84 | 6736/6736 | 16 | 通过 |
| 25 | 7075 | 200.00 | 1.013 | 4.70 | 7.54 | 6740/6740 | 16 | 通过 |
| 26 | 7076 | 200.00 | 0.998 | 4.67 | 7.89 | 6740/6740 | 16 | 通过 |
| 27 | 7074 | 200.00 | 0.995 | 4.84 | 8.17 | 6740/6740 | 16 | 通过 |
| 28 | 7075 | 200.00 | 1.024 | 4.88 | 7.85 | 6740/6740 | 16 | 通过 |
| 29 | 7079 | 200.00 | 1.024 | 4.86 | 8.08 | 6740/6740 | 16 | 通过 |
| 30 | 7077 | 200.00 | 1.006 | 4.79 | 7.89 | 6740/6740 | 16 | 通过 |
| 31 | 7075 | 200.00 | 1.031 | 4.78 | 7.79 | 6740/6740 | 16 | 通过 |
| 32 | 7076 | 200.00 | 1.002 | 4.77 | 7.79 | 6740/6740 | 16 | 通过 |
| 33 | 7078 | 200.00 | 0.984 | 4.67 | 7.66 | 6740/6740 | 16 | 通过 |
| 34 | 7075 | 200.00 | 1.151 | 5.27 | 8.61 | 6740/6740 | 16 | 通过 |
| 35 | 7076 | 200.00 | 1.045 | 4.86 | 7.90 | 6740/6744 | 16 | 通过 |
| 36 | 7075 | 200.00 | 1.101 | 5.25 | 8.32 | 6744/6744 | 16 | 通过 |
| 37 | 7077 | 200.00 | 1.080 | 5.11 | 8.14 | 6744/6748 | 16 | 通过 |
| 38 | 7074 | 200.00 | 1.108 | 5.06 | 8.64 | 6748/6748 | 16 | 通过 |
| 39 | 7077 | 200.00 | 1.084 | 4.96 | 8.08 | 6748/6748 | 16 | 通过 |
| 40 | 7077 | 200.00 | 1.067 | 4.79 | 7.78 | 6748/6748 | 16 | 通过 |
| 41 | 7077 | 200.00 | 1.024 | 4.77 | 8.06 | 6748/6748 | 16 | 通过 |
| 42 | 7077 | 200.00 | 1.015 | 4.80 | 7.96 | 6748/6748 | 16 | 通过 |
| 43 | 7072 | 200.00 | 1.045 | 4.76 | 7.73 | 6748/6748 | 16 | 通过 |
| 44 | 7075 | 200.00 | 1.059 | 4.97 | 8.19 | 6748/6748 | 16 | 通过 |
| 45 | 7077 | 200.00 | 1.022 | 4.73 | 7.75 | 6748/6748 | 16 | 通过 |
| 46 | 7075 | 200.00 | 1.268 | 5.17 | 8.06 | 6748/6748 | 16 | 通过 |
| 47 | 7074 | 200.00 | 1.020 | 5.18 | 8.24 | 6748/6748 | 16 | 通过 |
| 48 | 7070 | 200.00 | 1.137 | 5.56 | 9.21 | 6748/6748 | 16 | 通过 |
| 49 | 7071 | 200.00 | 1.220 | 5.64 | 9.80 | 6752/6752 | 16 | 通过 |
| 50 | 7063 | 200.00 | 1.261 | 5.75 | 9.99 | 6752/6752 | 16 | 通过 |

RSS 含分配器缓存、线程栈和其他驻留页；首次连接后的上升或关闭后不下降不足以判泄漏。这里仅报告同进程、有限轮次内的趋势，以及 fd/在线清理证据；未做堆分配跟踪或长期内存诊断，不能写“无内存泄漏”。

## 原始数据和结论边界

- 可随代码保存的完整汇总：[performance-results/2026-09-13.json](performance-results/2026-09-13.json)，包含环境、版本、每轮全部指标/核验、失败分析、测试日志和命令。
- 原始目录 `build-perf-20260913/{baseline-500,frequency-5,frequency-1,frequency-0.5,soak-smoke,soak-30min,soak-smoke-exit-race-fixed,soak-30min-final}`：逐轮 `load.json/result.json/samples.json/server.log/generator.log`；B 根目录保留完整连续 server.log。
- 构建目录受原 .gitignore 忽略；原始归档 `build-perf-20260913/raw-evidence.tar.gz` 和 SHA256 manifest 用于另行留存，不能只推送代码后假定原始文件仍在远端。
- 样本可能漏短峰；CPU tick 量化；同机竞争；RTT 分位数只针对窗口内成功 ACK，失败/越界完成不被隐藏，另行记录。
- 测试是模拟设备与合成配置快照，不是 500 台树莓派，不覆盖 Wi-Fi/LAN、真实采集成本、配置 Diff 压测、断网/半开/重连风暴、持续超载或生产可用性。

## 简历候选描述

1. 基于已有 muduo 风格 Reactor/TCP 网络库完成设备管理应用，并复用协议压测工具建立 ACK、服务端事件及 Linux 资源交叉核验；在 PC WSL2 同机回环环境实测 500 条模拟长连接，60 s 稳态以 1,000 请求/s 完成心跳与状态上报，ACK P99 0.924 ms，无错误或漏发。
2. 扩展已有压测 runner 支持同进程循环连接回收，完成 30.46 分钟、50 轮各 500 设备的注册/上报/断开验证，每轮在线清空且 fd 从 516 回到 16，并记录 RSS 轮次趋势。
3. 修复共享 Logger 调用级别的数据竞争和多线程日志交错，以调用参数及整条输出互斥完成最小修复；8 线程 16,000 条日志核验通过，不将修复描述为未经实测的性能提升。

已有 EventLoop/epoll/TcpServer/TcpConnection/Buffer/I/O 线程池是复用基础；本轮新增的是 Logger 正确性修复、runner 持续运行核验及性能证据，非重新实现网络库或新增业务功能。
