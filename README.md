# muduo-core

> **本项目目前只在[知识星球](https://programmercarl.com/other/kstar.html)答疑并维护**。

[知识星球](https://programmercarl.com/other/kstar.html)再添 CPP项目专栏， 关于网络库，知名的就是陈硕的muduo

之前也有不少录友，自己做一个muduo写到简历上。

这次 我们从 面试的角度带大家速成muduo，**【项目细节】【项目面试常见问题汇总】【拓展出的基础知识汇总】【测试相关问题】【简历写法】** 都给大家安排的明明白白。

## 为什么要做 muduo？

*  通过学习muduo网络库源码，一定程度上提升了linux网络编程能力;
*  熟悉了网络编程及其下的线程池，缓冲区等设计，学习了多线程编程;
*  通过深入了解muduo网络库源码，对经典的五种IO模型及Reactor模型有了更深的认识
*  掌握基于事件驱动和事件回调的epoll+线程池面向对象编程。

## 参考书籍

* 陈硕（官方）：https://github.com/chenshuo/muduo/
* 《Linux多线程服务器编程-使用 muduo C++网络库》-陈硕
* 《Linux高性能服务器编程》-游双

## 项目专栏目录

* muduo网络库项目前言
    * 为什么要做 muduo？
    * 所需要的基础知识
    * 参考书籍
* 框架梳理
* 并发框架
    * Channel
        * Channel类重要的成员变量：
        * Channel类重要的成员方法
    * Poller
        * Poller/EpollPoller概述
        * Poller/EpollPoller的重要成员变量：
        * EpollPoller给外部提供的最重要的方法：
    * EventLoop
        * EventLoop概述：
        * One Loop Per Thread 含义介绍
        * 全局概览Poller、Channel和EventLoop在整个Multi-Reactor通信架构中的角色
        * EventLoop重要方法 EventLoop:loop()：
    * Acceptor
        * Acceptor封装的重要成员变量
        * Acceptor封装的重要成员方法
    * tcpconnection
        * TcpConnection的重要变量
        * TcpConnection的重要成员方法：
    * socket
    * buffer
        * 重要的成员方法：
* 项目介绍
    * 简单介绍一下你的项目
* 项目面试常见问题汇总
    * 项目中的难点？
        * 如果TcpConnection中有正在发送的数据，怎么保证在触发TcpConnection关闭机制后，能先让TcpConnection先把数据发送完再释放TcpConnection对象的资源？
    * 项目中遇到的困难？是如何解决的？
        * 怎么保证一个线程只有一个EventLoop对象
        * 怎么保证不该跨线程调用的函数不会跨线程调用
    * 项目当中有什么亮点
        * Channel的tie _ 涉及到的精妙之处
* 项目细节
    * 日志系统
        * 异步日志流程
        * 开启异步日志
        * 把日志写入缓冲区
    * 缓存机制
        * Buffer数据结构
        * 把socket上的数据写入Input Buffer
        * 把用户数据通过output buffer发送给对方
    * muduo定时器实现思路
* 项目拓展出的基础知识汇总
    * IO多路复用
        * 说一下什么是ET，什么是LT，有什么区别？
        * 为什么ET模式不可以文件描述符阻塞，而LT模式可以呢？
        * 你用了epoll，说一下为什么用epoll，还有其他多路复用方式吗？区别是什么？
    * 并发模型
        * reactor、proactor模型的区别？
        * reactor模式中，各个模式的区别？
    * 测试相关问题
* 简历写法 & 面试技巧
    * 本项目简历写法
    * 通用简历写法
    * 面试技巧
        * 八股
        * 算法
        * 实习
        * 项目



## 简历写法

为了避免[知识星球](https://programmercarl.com/other/kstar.html)里大家学习这个项目写简历重复，本项目专栏提供了三种简历写法：

![](https://file1.kamacoder.com/i/algo/20240904205019.png)

## 本项目常见问题

面试中，面试官最喜欢问的就是项目难点，以及这个难点你是如何解决的。

专栏里都给出明确的例子：

![](https://file1.kamacoder.com/i/algo/20240904204734.png)

## 项目亮点以及项目细节

为了更好的掌握这个项目，亮点和细节都给大家讲清楚：

![](https://file1.kamacoder.com/i/algo/20240904204822.png)

## 项目拓展出的基础知识

在做做项目的时候，最好的方式就是 理论基础知识和项目实战相结合。

面试官也喜欢在 项目中问基础知识（八股文），本专栏也给出muduo可以拓展哪些基础知识

![](https://file1.kamacoder.com/i/algo/20240904204936.png)

## 项目专栏部分截图

![](https://file1.kamacoder.com/i/algo/20240904204906.png)

![](https://file1.kamacoder.com/i/algo/20240904205923.png)

## 突击来用

如果大家面试在即，实在没时间做项目了，可以直接按照专栏给出的【简历写法】，写到简历上，然后把项目专栏里的面试问题，都认真背一背就好了，基本覆盖 绝大多数 RPC项目问题。

## 答疑

本项目在[知识星球](https://programmercarl.com/other/kstar.html)里为 文字专栏形式，大家不用担心，看不懂，星球里每个项目有专属答疑群，任何问题都可以在群里问，都会得到解答：

![](https://file1.kamacoder.com/i/web/2025-09-26_11-30-13.jpg)


## 获取本项目专栏

**本文档仅为星球内部专享，大家可以加入[知识星球](https://programmercarl.com/other/kstar.html)里获取，在星球置顶**

## 应用层基础示例

当前项目在原 TCP EchoServer 之外，增加了两个彼此独立的示例：

- `http_health_server`：监听 `127.0.0.1:8081`，提供最小 `GET /health`。
- `framed_echo_server`：监听 `127.0.0.1:8082`，使用 `4 字节网络序长度 + Body` 分帧并回显。

### 编译

```bash
./scripts/verify_build.sh
```

该脚本要求 `build-dev/` 不存在或为空，使用系统 `PATH` 中的 CMake、C++
编译器和 Ninja 完成 fresh build，并运行全部 16 项 CTest。环境、配置、编译和
测试日志写入 `build-dev/logs/`。生成的示例程序位于：

```text
build-dev/example/testserver
build-dev/example/http_health_server
build-dev/example/framed_echo_server
```

原 EchoServer 仍监听 `127.0.0.1:8080`：

```bash
LD_LIBRARY_PATH=./build-dev/lib ./build-dev/example/testserver
printf 'hello' | nc 127.0.0.1 8080
```

### 运行和验证 HTTP Health Server

```bash
LD_LIBRARY_PATH=./build-dev/lib ./build-dev/example/http_health_server
```

另开终端验证：

```bash
curl -i http://127.0.0.1:8081/health
curl -i http://127.0.0.1:8081/unknown
```

`/health` 返回 JSON，并包含当前连接数、累计连接数、累计请求数和解析失败数。

### 运行和验证 framed echo

```bash
LD_LIBRARY_PATH=./build-dev/lib ./build-dev/example/framed_echo_server
```

下面的客户端会把两个完整帧一次发送，验证粘包拆分和逐帧回显：

```bash
python3 - <<'PY'
import socket
import struct

messages = [b"first", b"second"]
payload = b"".join(struct.pack("!I", len(msg)) + msg for msg in messages)

def recv_exact(sock, size):
    data = b""
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise RuntimeError("unexpected EOF")
        data += chunk
    return data

with socket.create_connection(("127.0.0.1", 8082)) as sock:
    sock.sendall(payload)
    for expected in messages:
        header = recv_exact(sock, 4)
        length = struct.unpack("!I", header)[0]
        body = recv_exact(sock, length)
        print(body.decode(), body == expected)
PY
```

### 当前能力边界

这些示例只提供最小 HTTP 健康检查、进程内原子指标和 TCP 消息边界处理。当前没有实现完整 HTTP/1.1、通用路由、JSON 业务模型、SS7、ISUP、SIP、呼叫会话或协议映射。

## 设备管理应用

`apps/device_manager/` 基于现有网络库实现了“边缘设备状态采集与配置一致性平台”
当前包括长度字段协议、设备注册、心跳及超时清理、Linux 状态和配置快照上报、
配置基线诊断，以及可选的本机 HTTP 管理页面。构建、运行、测试结果和当前边界见
[`apps/device_manager/README.md`](apps/device_manager/README.md)。

HTTP 页面、API、演示步骤和能力边界见 [HTTP 管理与演示](docs/management-http.md)。
当前工作区的提交分组和排除项见 [GitHub 提交清单](docs/github-submission.md)。

多设备模拟负载工具及复现步骤见 [压力测试基线](docs/performance-baseline.md)，
源码调用链、指标口径和练习见 [本轮学习材料](docs/performance-learning.md)。
工具复用现有长度字段协议，不改变生产 Agent 或服务端业务路径。

2026-09-13 本机频率阶梯、同进程持续运行和 Logger 正确性补测见 [性能补测](docs/performance-supplement-2026-09-13.md)。

2026-09-18 当前源码的网络调用链、共享状态、容量约束及 100→500→1000→2000→5000
连接阶梯见 [架构与容量验证](docs/capacity-architecture-2026-09-18.md)。每设备 heartbeat/status
各 1 秒，每档 60 秒；完整负载验证到 2000 个模拟设备。5000 档全部连接成功，但发包端单核
饱和、少发和延迟恶化，不能称为服务端容量极限。复现使用 `scripts/run_capacity_test.py`，
详细口径及原始结果索引见报告。
