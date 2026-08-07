# Day 01：恢复可重复构建

## 结论

基线提交 `4b2c191ac4ef437f5ce838241d1cb508778d0301` 可以在全新构建目录中
完成配置、编译并通过全部 8 项 CTest。验证没有使用仓库内旧 `build/`、`lib/`
或 `example/` 二进制。

当前工作分支为 `sprint/jd-alignment-2w`。根据“不自动提交”的要求，本次只记录
完整基线 SHA，不创建标签或 commit。

## 环境

验证日期：2026-07-26；环境为 Ubuntu 24.04.1 LTS on WSL2。

| 工具 | 路径/版本 |
|---|---|
| CMake | `/usr/bin/cmake`, 3.28.3 |
| GNU C++ | `/usr/bin/g++`, 13.3.0 |
| Clang C++ | `/usr/bin/clang++`, 18.1.3 |
| Ninja | `/usr/bin/ninja`, 1.11.1 |
| GDB | `/usr/bin/gdb`, 15.1 |
| Valgrind | `/usr/bin/valgrind`, 3.22.0 |
| CTest | `/usr/bin/ctest`, 3.28.3 |
| Python | `/usr/bin/python3`, 3.12.3 |

未设置 `CXX`；CMake 从系统 `PATH` 选择 `/usr/bin/c++`，不依赖个人 GCC13
目录。

## 为什么旧构建不能作为证据

- 旧 `build/CMakeCache.txt` 的源码目录指向另一个工作树，不是当前仓库。
- 旧 `build/apps/device_manager/CTestTestfile.cmake` 仅登记 2 项测试，并包含
  那个旧工作树的绝对路径。
- Git 当前跟踪 143 个 `build/` 文件、2 个 `lib/` 文件以及 3 个
  `example/` ELF 程序，共 148 个明确生成物。
- 原 CMake 即使使用 `-B build-dev`，仍将库和示例程序输出到源码树。

本次仅增加忽略规则和生成物清单，没有删除或取消跟踪这 148 个文件。清理操作应
留给后续独立 commit，以便单独审查。

## 两阶段验证

### 1. 原样 HEAD

通过 `git archive 4b2c191...` 导出临时干净源码快照，在快照内创建全新的
`build-dev/`，使用 Ninja 完整构建。这样既验证了未修改 HEAD，也不会覆盖主工作树
中的旧产物。

结果：configure 成功，58 个构建步骤成功，8/8 CTest 通过，总耗时 7.16 秒。
原样 HEAD 日志当时保存在 `/tmp` 下的临时验证目录，未纳入仓库。

### 2. 隔离输出后的工作树

从不存在的仓库内 `build-dev/` 执行：

```bash
./scripts/verify_build.sh
```

脚本执行以下步骤：

1. 检查 CMake、两套 C++ 编译器、Ninja、GDB、Valgrind、CTest 和 Python。
2. 拒绝复用非空构建目录，不自动删除任何目录。
3. 使用 `cmake -S ... -B ... -G Ninja` fresh configure。
4. 完整构建并确认 CTest 恰好发现 8 项测试。
5. 执行 `ctest --test-dir build-dev --output-on-failure`。

结果：configure 成功，58 个构建步骤成功，8/8 CTest 通过，总耗时 7.13 秒。
最终版脚本又在 `/tmp` 下的独立空目录完整复验一次，结果仍为
8/8 通过，总耗时 7.12 秒。

| # | CTest | 结果 | 时间 |
|---:|---|---|---:|
| 1 | `device_message_codec_test` | PASS | 0.00 s |
| 2 | `timer_queue_test` | PASS | 0.09 s |
| 3 | `cross_thread_send_test` | PASS | 0.01 s |
| 4 | `device_server_timeout_test` | PASS | 3.01 s |
| 5 | `device_status_report_test` | PASS | 0.49 s |
| 6 | `device_manager_integration_test` | PASS | 3.51 s |
| 7 | `system_status_test` | PASS | 0.00 s |
| 8 | `network_status_test` | PASS | 0.00 s |

Python 集成脚本还使用 `build-dev/` 目标独立执行了一次，结果为 PASS：最大并发设备
数 5、成功注册 10、拒绝重复注册 1、解析有效帧 12、关闭非法长度连接 2、最终在线
设备数 0。

## 日志

正式验收日志保存在忽略的 fresh 构建目录内：

- `build-dev/logs/environment.log`
- `build-dev/logs/configure.log`
- `build-dev/logs/build.log`
- `build-dev/logs/test-inventory.log`
- `build-dev/logs/ctest.log`
- `build-dev/logs/python-integration.log`

唯一非阻塞告警是 `cmake_minimum_required(VERSION 3.0)` 的兼容性弃用提示，不影响
配置、构建或测试。本日没有构建或测试阻塞项。

## 边界

本次未修改网络协议 framing、业务模块或已有测试。Day 01 目标是构建基线，不涉及
协议抓包，因此 pcap 结果为不适用，未生成 pcap 文件。
