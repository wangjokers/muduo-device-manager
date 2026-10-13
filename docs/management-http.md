# HTTP 管理与面试演示

## 当前实现

设备仍通过原有 TCP 协议注册和上报；HTTP 是服务端上的另一条管理入口。

```text
Linux Agent → TCP → DeviceServer → ManagementState
                                      ↑
浏览器 → HTTP → ManagementHttp ────────┘
```

- `ManagementState` 加锁保存展示所需的状态副本和预期配置，不持有连接或 Session。
- `ManagementHttp` 复用现有 `TcpServer`，使用主 EventLoop，监听 `127.0.0.1`。
- HTML/CSS/JS 由 CMake 嵌入生成的 `WebAssets.h`，部署时无需额外静态文件目录。
- 页面约每两秒轮询：搜索设备、显示在线/离线、CPU/内存/磁盘/温度、网络接口和字段差异。
- 编辑预期 DNS 后按最新快照重新比较；只修改内存基线，不下发、不修改设备 DNS，也不覆盖文件。
- 离线设备保留最后一次状态，最多保留 1000 条离线记录；服务重启清空状态并重新加载文件基线。

## 启动

在仓库根目录执行，使用新的构建目录：

```bash
cmake -S . -B build-http-demo -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-http-demo -j2
ctest --test-dir build-http-demo --output-on-failure
```

终端一启动服务端：

```bash
./build-http-demo/apps/device_manager/device_server \
  --host 127.0.0.1 --port 9000 --threads 3 \
  --web-port 8080 \
  --heartbeat-timeout-seconds 15 --heartbeat-scan-seconds 1
```

终端二启动真实 Linux 采集 Agent（PC 运行不等同树莓派实机验证）：

```bash
./build-http-demo/apps/device_agent/raspi_device_agent \
  --host 127.0.0.1 --port 9000 --device-id demo-001 \
  --heartbeat-interval-ms 1000 --status-interval-ms 1000 \
  --config-interval-ms 2000 --reconnect-interval-ms 1000
```

浏览器访问 `http://127.0.0.1:8080`。未加载基线时页面显示“未配置基线”，可以查看状态，
不能编辑预期 DNS。要演示一致/差异，按设备的真实接口、路由和 DNS 创建基线，服务端启动时添加
`--baseline-dir <基线目录>`。格式参考 `config/baselines/raspi-001.conf.example`；示例中的 IP
不应直接当作本机实际配置。WSL 使用者可在支持 localhost 转发的 Windows 浏览器访问。

## 接口

| 请求 | 用途 |
|---|---|
| `GET /`、`/app.css`、`/app.js` | 管理页面静态资源 |
| `GET /api/devices` | JSON：设备在线状态、运行指标、网络快照、基线 DNS、诊断和差异 |
| `POST /api/expected-dns` | 请求体第一行为设备 ID，后续每行一个 DNS；修改内存中的预期 DNS |

写接口要求同源 Origin、`X-Management-Request: 1` 和 `text/plain; charset=utf-8`。
这是本机演示用的有限 HTTP 实现，不是完整 HTTP 框架，也没有用户登录或权限管理。

## 自动化演示证据

```bash
python3 -B apps/device_manager/tests/ManagementWebIntegrationTest.py \
  --server ./build-http-demo/apps/device_manager/device_server \
  --agent ./build-http-demo/apps/device_agent/raspi_device_agent \
  --output ./build-http-demo/web-test-evidence
```

测试自动采集真实 Linux 快照生成基线，验证无基线、等待快照、一致、DNS 差异、恢复、
Agent 停止后离线保留、服务重启加载文件基线，以及非法 DNS 和 HTTP 请求的拒绝行为。
每次在独立目录保存命令、日志、JSON 快照和 `result.json`，只清理自己启动的进程。

已安装 Playwright 和 Chromium 时，可追加 `--browser` 验证实际页面交互并保存截图。
普通 CTest 不包含浏览器交互测试，不能把 API 测试通过表述为浏览器测试通过。

## 面试演示顺序

1. 启动服务端和 Agent，展示在线设备及真实采集指标。
2. 加载匹配基线，展示“配置一致”。
3. 将预期 DNS 改为 `192.0.2.53`，展示 DNS 的预期值/实际值差异。
4. 恢复原预期 DNS，展示一致；设备真实网络未被修改。
5. 停止 Agent，展示离线及最后一次数据。此步骤是主动断开，不等同心跳超时验证。

项目介绍可表述为：“设计 HTTP 查询接口和轻量 Web 管理页面，展示设备状态与字段级配置差异，
通过真实 Linux Agent 的自动化集成测试验证诊断、恢复和离线等场景。”
HTTP 管理测试目前在 PC Linux 执行，不能描述为树莓派端到端页面验证。
