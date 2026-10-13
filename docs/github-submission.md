# GitHub 提交清单

适用于当前 `sprint/jd-alignment-2w` 工作区。HTTP 管理实现已经存在；提交时须包括它的源码、
静态资源、生成模板、测试及构建配置。保存旧分支不会自动保存当前未提交内容。

如果希望保留原分支的提交位置，可先执行 `git switch -c feat/http-management-console`。
新分支会保留当前工作区改动，之后按下面的分组提交。

## 建议分两次提交，学习注释另行保存

### 1. HTTP 管理界面、业务集成及构建测试支持

保留现有日志并发修复及它的测试，并将本次构建依赖完整纳入同一提交：

```bash
git add include/Logger.h src/Logger.cc tests/LoggerConcurrencyTest.cc \
  CMakeLists.txt apps/device_agent/CMakeLists.txt \
  apps/device_manager/ManagementHttp.cc apps/device_manager/ManagementHttp.h \
  apps/device_manager/ManagementState.cc apps/device_manager/ManagementState.h \
  apps/device_manager/WebAssets.h.in apps/device_manager/web \
  apps/device_manager/DeviceServer.cc apps/device_manager/DeviceServer.h \
  apps/device_manager/device_server_main.cc \
  apps/device_manager/BaselineLoader.cc apps/device_manager/BaselineLoader.h \
  apps/device_manager/CMakeLists.txt \
  apps/device_manager/tests/BaselineLoaderTest.cc \
  apps/device_manager/tests/ManagementStateTest.cc \
  apps/device_manager/tests/ManagementWebIntegrationTest.py \
  scripts/verify_build.sh README.md apps/device_manager/README.md \
  apps/device_agent/README.md docs/management-http.md docs/github-submission.md AGENT.md
git diff --cached --stat
git diff --cached --check
git commit -m "feat: add local HTTP device management console"
```

### 2. 压测工具和验证记录

已有提交包含 `scripts/load_devices.py`；本组补齐 runner、工具测试和文档：

```bash
git add scripts/run_capacity_test.py scripts/run_performance_baseline.py \
  scripts/test_load_devices.py docs/performance-baseline.md \
  docs/performance-learning.md docs/performance-supplement-2026-09-13.md \
  docs/capacity-architecture-2026-09-18.md docs/raspi-e2e-2026-09-14.md \
  docs/performance-results docs/resume_evidence.md
git diff --cached --stat
git diff --cached --check
git commit -m "test: preserve capacity tools and device validation evidence"
```

以上是供人工执行的命令，本次整理没有暂存、提交或推送。
其他核心文件和 Agent 文件中的学习注释可另做 `docs: annotate network implementation` 提交，
逐个检查后用 `git add -p` 选择；不需要为了发布 HTTP 功能一起提交所有练习改动。

## 不随本次功能提交

- `build/`、`build-*/`、CMake 缓存、生成的 `WebAssets.h`、日志和可执行文件。
- 本机网络基线 `config/baselines/*.conf`；提交 `.conf.example` 格式示例即可。
- `cpp-foundation-lab/`：独立练习目录，本次不属于 HTTP 功能；其中 `epoll_demo` 是构建产物。
- `docs/项目阶段小结-2026-08-04.docx`：非构建依赖，需要时另行整理；Markdown 版本也可独立提交。
- `.vscode` 等本机配置的无关变化。

仓库历史已经跟踪了部分 `lib/` 和示例二进制，`.gitignore` 不会取消已有跟踪。
本次不调整这些历史文件的跟踪状态。

## 提交后检查与推送

用新的构建目录编译并运行 CTest，以及 `python3 -B scripts/test_load_devices.py`。
若还留有未提交的源码改动，应从提交版本建立临时检出再验证，避免测试只证明工作区可用。
确认暂存/提交清单后，在当前分支执行：

```bash
git status --short
git log -3 --oneline
git push -u origin HEAD
```

无需为了保存新增功能覆盖旧分支或强制推送。
