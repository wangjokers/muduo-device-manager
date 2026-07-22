# TcpConnection 跨线程 send 生命周期问题与修复

> 日期：2026-07-21
>
> 范围：`TcpConnection::send()` 的异步消息和连接对象生命周期
>
> 结论：修复前 AddressSanitizer 稳定报告 heap-use-after-free；修复后 ASan 与完整 CTest 通过。

## 1. 问题背景

`TcpConnection` 的 fd 和 `Channel` 固定属于一个 EventLoop。当业务线程不是连接所属
I/O 线程时，`send()` 不能直接操作 fd 或 `outputBuffer_`，必须把发送任务投递到连接的
EventLoop：

```text
业务线程调用 send(message)
    -> EventLoop::runInLoop
    -> EventLoop::queueInLoop
    -> pendingFunctors_ 保存任务
    -> write(eventfd) 唤醒 I/O 线程
    -> I/O 线程稍后执行 sendInLoop
```

“稍后执行”意味着回调所使用的一切对象都必须活到回调执行完毕。线程安全不仅是加锁，
还包括异步边界两侧的所有权和生命周期。

## 2. 修复前的代码和两个独立缺陷

修复前的跨线程分支等价于：

```cpp
loop_->runInLoop(
    std::bind(
        &TcpConnection::sendInLoop,
        this,
        buf.c_str(),
        buf.size()));
```

### 2.1 字符串生命周期

`buf.c_str()` 只返回 `std::string` 内部字符数组的裸指针。`std::bind` 保存的是这个指针，
不会保存 `buf` 对象。以下调用在分号处销毁临时字符串：

```cpp
connection->send(std::string(payload));
```

如果 I/O loop 尚未执行任务，保存的字符指针已经悬空。后续可能表现为：

- 发送内容损坏；
- ASan 报 heap-use-after-free；
- 普通构建偶尔正常，因为释放的堆内存尚未被覆盖。

### 2.2 TcpConnection 生命周期

修复前任务保存裸 `this`，不增加 `TcpConnection` 的引用计数。调用线程可以在任务执行前
释放最后一个 `shared_ptr`：

```cpp
connection->send(std::string(payload));
connection.reset();
```

I/O 线程稍后通过裸 `this` 进入 `sendInLoop()`，访问的已经是释放后的对象。实际复现中，
ASan 在读取 `state_` 时报告 heap-use-after-free。

## 3. 回归测试如何做到确定性复现

测试文件：`apps/device_manager/tests/CrossThreadSendTest.cc`。

测试不依赖真实端口，而是使用 `socketpair()` 创建一对已连接 fd：

```text
测试线程                                      I/O线程
socketpair peer fd                        TcpConnection fd
     |                                          |
     |                         EventLoopThread::loop()
     |                                          |
     +---------- 接收并校验实际字节 <-----------+
```

关键设计如下：

1. `EventLoopThread` 创建真实的连接所属 I/O loop。
2. 测试线程与 I/O loop 不同，明确验证 `!ioLoop->isInLoopThread()`。
3. 先向 I/O loop 投递一个条件变量屏障，让它确定地停在发送任务之前。
4. 场景一用临时字符串调用 `send()`，保留连接所有者，覆盖释放后的字符串堆空间，再释放屏障。
5. 场景二再次阻塞 I/O loop，调用 `send()` 后立即 `connection.reset()`，用 `weak_ptr` 检查任务是否保持连接存活。
6. peer fd 必须收到完整且逐字节一致的两个 64 KiB payload。
7. 写完成回调在 I/O loop 调用 `connectDestroyed()`，保证先从 epoll 删除 Channel，再允许连接析构。

这个测试比单纯 `sleep()` 更可靠：条件变量建立了确定的 happens-before 顺序，不依赖机器负载
或线程调度运气。

## 4. 修复前的 ASan 证据

修复前运行回归测试，进程退出码为 134，并出现：

```text
ERROR: AddressSanitizer: heap-use-after-free
READ of size 4
TcpConnection::sendInLoop(...)
EventLoop::doPendingFunctors()
```

ASan 同时给出了跨线程因果关系：

```text
freed by thread T0:
    shared_ptr<TcpConnection>::reset()
    CrossThreadSendTest.cc

used by thread T1:
    TcpConnection::sendInLoop()
    EventLoop::doPendingFunctors()
```

这说明 T0 调用线程已经释放对象，而 T1 I/O 线程仍在执行保存裸 `this` 的任务。

## 5. 最小修复

修复后 `sendInLoop()` 接收字符串对象：

```cpp
void TcpConnection::sendInLoop(const std::string &message);
```

跨线程投递改为：

```cpp
loop_->runInLoop(
    std::bind(
        &TcpConnection::sendInLoop,
        shared_from_this(),
        buf));
```

`std::bind` 对参数进行 decay-copy，因此任务对象内部拥有：

- 一份 `std::string` 副本，字符数组活到任务销毁；
- 一份 `shared_ptr<TcpConnection>`，连接活到任务销毁。

如果 `send()` 就在连接线程调用，`sendInLoop(buf)` 会同步执行，不需要额外投递。即使最初的
`connected()` 检查通过后连接又被关闭，`sendInLoop()` 仍会再次检查状态，已经断开时直接返回。

### 为什么不用捕获 `buf.c_str()`

复制裸指针只复制地址，不复制它指向的存储。异步任务必须拥有数据，或者引用一个能证明在任务
完成前始终存活的所有者。这里按值复制字符串最简单、最清晰。

### 为什么用 shared_from_this()

`TcpConnection` 继承 `std::enable_shared_from_this<TcpConnection>`。`shared_from_this()` 获取与
现有控制块共享所有权的 `shared_ptr`，任务执行期间引用计数大于零。不能写成
`std::shared_ptr<TcpConnection>(this)`，后者会创建第二个控制块，最终导致重复释放。

## 6. 手动构建和运行普通测试

建议使用新的 `/tmp` 构建目录，避免仓库中已有的旧 CMake 缓存干扰：

```bash
cmake -S . \
  -B /tmp/mdm-cross-thread-debug \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_LIBRARY_OUTPUT_DIRECTORY=/tmp/mdm-cross-thread-debug/lib \
  -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY=/tmp/mdm-cross-thread-debug/lib
```

参数含义：

- `-S .`：源码目录是当前仓库。
- `-B ...`：生成文件放到独立目录。
- `Debug`：保留符号和源码行，便于 GDB/VSCode 调试。
- 两个 output directory：把新构建的动态库和静态库留在 `/tmp`，避免覆盖仓库 `lib/`。

只编译回归测试：

```bash
cmake --build /tmp/mdm-cross-thread-debug \
  --target cross_thread_send_test \
  -j2
```

- `--target`：只构建该测试及依赖的 `muduo_core`。
- `-j2`：最多两个并行编译任务。

运行：

```bash
LD_LIBRARY_PATH=/tmp/mdm-cross-thread-debug/lib \
  /tmp/mdm-cross-thread-debug/apps/device_manager/cross_thread_send_test
```

预期最后一行：

```text
Cross-thread send test passed: payload and connection lifetimes are safe
```

## 7. AddressSanitizer 验证

fresh ASan 配置：

```bash
cmake -S . \
  -B /tmp/mdm-cross-thread-asan \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-O1 -g -fsanitize=address -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" \
  -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address" \
  -DCMAKE_LIBRARY_OUTPUT_DIRECTORY=/tmp/mdm-cross-thread-asan/lib \
  -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY=/tmp/mdm-cross-thread-asan/lib

cmake --build /tmp/mdm-cross-thread-asan \
  --target cross_thread_send_test \
  -j2
```

Sanitizer 参数含义：

- `-fsanitize=address`：对堆、栈和全局内存访问插桩，并链接 ASan runtime。
- `-fno-omit-frame-pointer`：保留帧指针，使跨线程调用栈更完整。
- `-g`：保留文件名和行号。
- `-O1`：保留一定优化，同时比高优化更容易对应源码。
- 编译和链接阶段都必须包含 sanitizer 参数。

运行：

```bash
ASAN_OPTIONS=abort_on_error=1:detect_leaks=1:halt_on_error=1 \
LD_LIBRARY_PATH=/tmp/mdm-cross-thread-asan/lib \
  /tmp/mdm-cross-thread-asan/apps/device_manager/cross_thread_send_test
```

- `halt_on_error=1`：发现第一处错误立即停止，保留最原始现场。
- `abort_on_error=1`：使用 abort 退出，方便 CI 判为失败。
- `detect_leaks=1`：进程退出时检查泄漏。

连续运行20次：

```bash
ASAN_OPTIONS=abort_on_error=1:detect_leaks=1:halt_on_error=1 \
ctest --test-dir /tmp/mdm-cross-thread-asan \
  -R '^cross_thread_send_test$' \
  --repeat until-fail:20 \
  --output-on-failure
```

`-R` 只选择该测试；`--repeat until-fail:20` 最多重复20次，出现一次失败立即停止。

## 8. Valgrind 可选验证

当前开发环境没有安装 Valgrind，因此本次实际结果以 ASan 为准。安装后可在非 ASan 构建上运行：

```bash
LD_LIBRARY_PATH=/tmp/mdm-cross-thread-debug/lib \
valgrind \
  --tool=memcheck \
  --leak-check=full \
  --show-leak-kinds=all \
  --track-origins=yes \
  --error-exitcode=99 \
  /tmp/mdm-cross-thread-debug/apps/device_manager/cross_thread_send_test
```

不要把 ASan 和 Valgrind 叠加在同一次运行中；二者都要控制进程内存执行，组合后结果和开销没有意义。

## 9. VSCode 手动断点练习

选择调试配置：

```text
Day5: cross-thread TcpConnection::send
```

按顺序设置断点：

1. `CrossThreadSendTest.cc` 两次 `connection->send(...)`。
2. `TcpConnection::send()` 的 `isInLoopThread()` 判断。
3. `EventLoop::queueInLoop()` 向 `pendingFunctors_` 插入任务的位置。
4. `EventLoop::wakeup()` 的 `write(wakeupFd_, ...)`。
5. `EventLoop::handleRead()` 的 `read(wakeupFd_, ...)`。
6. `EventLoop::doPendingFunctors()` 的 `functor()`。
7. `TcpConnection::sendInLoop()`。

应该观察到：

```text
测试线程：send()
    isInLoopThread() == false
    -> bind持有string和shared_ptr
    -> queueInLoop
    -> write(eventfd)

I/O线程：
    epoll_wait因eventfd可读而返回
    -> handleRead清空eventfd计数
    -> doPendingFunctors
    -> sendInLoop
```

在 `send()` 中观察 `shared_from_this().use_count()`，投递后即使测试代码执行
`connection.reset()`，`weakConnection.expired()` 仍应为 false。`connectDestroyed()` 执行并且任务
对象释放后，它才变为 true。

## 10. 本次验证结果

| 检查 | 结果 |
|---|---|
| 修复前 ASan | 失败，稳定报告 `heap-use-after-free` |
| 修复后 ASan 单次 | 通过，无 sanitizer 报告 |
| 修复后 ASan 重复 | 20/20 通过 |
| 普通 Debug fresh build | 成功 |
| 普通 Debug CTest | 8/8 通过，0失败，约7.1秒 |
| Valgrind | 当前环境未安装，未执行 |

## 11. 面试级回答

### 为什么跨线程 send 需要复制消息？

因为发送任务不是在调用栈内同步完成，而是进入另一个 EventLoop 的任务队列。`c_str()` 的有效期
受原字符串控制，调用返回后可能立即失效。任务必须按值拥有字符串，不能只保存字符指针。

### 为什么还要捕获 shared_ptr？

字符串存活不代表执行发送的对象存活。裸 `this` 不参与引用计数，连接可能在任务执行前析构。
捕获 `shared_from_this()` 把任务生命周期与连接生命周期绑定起来。

### 为什么不是给 send() 加 mutex？

mutex 只能避免同时访问，不能让已经离开作用域的字符串或已经析构的对象重新存活；并且 fd、
Channel、outputBuffer 仍应该遵循 thread affinity，在连接所属 I/O loop 中操作。

### 这种复制会不会影响性能？

跨线程发送至少需要让数据拥有明确生命周期。当前方案用一次字符串副本换取清晰安全性。高吞吐场景
可以进一步设计不可变共享消息、移动语义或引用计数 Buffer，但必须保持“异步任务拥有数据”的原则，
不能退回裸指针。

### 测试为什么使用 socketpair？

它提供真实内核字节流和真实 fd，可进入 epoll、触发非阻塞 write 和写完成路径，同时不依赖端口、
DNS或外部进程。它不是 mock 掉网络核心，而是缩小了测试环境。

## 12. 当前边界

- 本次只修复 `TcpConnection::send()`，没有扩展协议或业务功能。
- 测试覆盖跨线程小于常见 socket 发送缓冲区的消息及 outputBuffer 路径所需的基本机制，但不是吞吐压测。
- `shutdown()` 等其他异步 API 仍应按同一原则单独审计：回调是否持有对象，是否只在所属 loop 操作 Channel。
- `shared_from_this()` 要求对象已经由 `shared_ptr` 管理；这符合当前 `TcpServer` 创建连接的方式。
