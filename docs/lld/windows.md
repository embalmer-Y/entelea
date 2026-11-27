# LLD：Windows Full 平台

## 1. 责任、Profile 与权威

Windows Full 为 ARM64/x86 设备提供与 Linux 同一 Action/Receipt、App、文件、
命令、Zenoh、模型、存储/记忆与 Factory 合同。平台可组合 Windows 服务、
Restricted Token、Job/AppContainer、Sandbox/Hyper-V；公开语义不泄漏 `C:\`。

平台负责 OS 隔离与资源，Action Broker 决定能力与 Receipt，Safety Plane
保留真实输出和停止权威。普通 `CreateProcess + timeout` 是 development-only，
不构成生产 Full profile。

## 2. 三环执行模型

```text
AI Core fast worker -> cached local skills
AI Core slow worker -> model/world-model/tool jobs
                              |
                              v
                    local Action Broker
                              |
       File / Command / App / Comm / Store / Factory adapter
                              |
              isolated process/job/container
```

Safety/service context 独立于 AI Core 和 Tool；硬件控制不通过用户桌面 session。
Global Working State 是有界 IPC，不是全局 handle store。Attention 只改变
采样/队列优先级，affect 只在 bounded state 中；都不能扩展 capability 或
继承 Service Token。

## 3. 组件与服务边界

| 组件 | 责任 |
| --- | --- |
| Core/Broker Service | AI Core、IPC、policy、budget、Action/Receipt |
| ToolLauncher | token/job/container/sandbox 创建 |
| File/Command Adapter | canonical path、argv/env、ACL、output |
| AppHost | Process/Service/Container 生命周期和 principal |
| Comm/Secret Adapter | Zenoh、Credential/TPM 的窄代理 |
| Safety/Audit Gateway | device capability、停止面和 append-only receipt |

## 4. ToolLaunch 接口

```text
ToolLaunch
  request_id, principal, executable_id, args/env digest
  workspace_id, path_scopes, data_classes
  registry/network/device/process capabilities
  cpu/memory/process/output/io/wall budgets
  network_proxy, cancellation_handle

ToolResult
  request_id, state, exit_code, effect, artifact_refs
  output_digests, resource_usage, child/stop confirmation
```

模型不得构造 Win32 absolute path、command line escape、token handle 或 COM
capability。可执行文件由 digest/manifest allowlist 而非名称唯一决定。

## 5. 生产隔离基线

每个非可信 Tool 至少结合：

1. 最小 Service User/Restricted Token；除明确 capability 外移除特权 SID。
2. Job Object 绑定完整进程树，设置 memory/process/CPU/working-set/time。
3. Job `KILL_ON_JOB_CLOSE` 与 fail-close handle 生命周期；禁止 breakaway。
4. AppContainer/LPAC 或更强 Sandbox 的文件、registry、network、device 限制。
5. 独立 workspace ACL，拒绝 handle 继承和不必要的 `SeChangeNotifyPrivilege`。
6. stdout/stderr、磁盘、argv、环境变量、网络和 wall deadline 上限。
7. 高风险编译器、browser/driver/EDA/CAD 工具优先隔离 Sandbox/VM/container。

仅 Job Object + 普通过程不能标生产安全；缺少属性时返回 `UNAVAILABLE`。

## 6. FileTool 与 canonical 路径

FileTool 只接受 workspace 相对逻辑路径。Adapter 负责：

- `\\?\`、drive/path case、trailing dot/space、alternate data stream 拒绝；
- reparse point/junction/symlink/mount、parent traversal 与 TOCTOU 重核；
- handle-relative open、禁止 write-through 到用户 profile/system directories；
- 文件类型、最大 size/depth/count、recursive delete 和安全快照；
- SecretStore、Credential Manager、签名 key、driver path 默认不可见。

Artifact 引用以 digest 为主，不让模型扩大到 `C:\Users` 或其他 service 路径。

## 7. Command、App 与 Service

AI Core 只向 Broker 提交 `command/app.*`，不能调用 SCM 管理 API 或继承
Administrator/SYSTEM token。Windows Service 是平台服务，不是模型可用 Tool。

安装、证书、driver、service 注册、system setting 与 workcell 分属 capability。
AppHost 对 Process/Service/Container 使用同一 Package/App state + Receipt
语义；Service failure 不能因进程存在而被写成 healthy。

## 8. 网络、模型与 Zenoh

- Zenoh native client 连接通过固定 endpoint/router policy。
- peer 传来的 task 只形成候选；local Broker 重建 principal 和 scope。
- cloud model/egress 只允许 SecretBroker 打开的受限 outbound channel。
- AppContainer network capability 或 broker proxy 必须对生产 endpoint 做 allowlist。
- 断链不停止本地 Safety/固定功能，慢环显式 DEGRADED/UNAVAILABLE。

## 9. Sensorimotor 闭环

Windows Full 可承担视觉、音频和多步 world model。Sensor/actuator sample
必须带 timestamp、uncertainty、source/device/channel：

```text
observation -> Windows/edge estimator -> prediction
            -> Broker -> approved IO adapter -> readback
            -> confirmation/error -> next state
```

Camera/mic/audio/file collection 不自动等于保存或上传；按 consent/data class
处理。模型进程不得获得 raw device handle，输出 adapter 才能向 Safety 提交。

## 10. 调度、时序与取消

- Broker 对 fast/slow/maintenance 使用分离 quota；attention 不抢 Safety。
- async Command/Model/App job 持有 deadline 与 Job handle。
- cancel 先阻止新 child、request breakaway failure，再 terminate job tree。
- stdout/stderr 达到上限先截断并记录，不能无限阻塞。
- kill 完成只确认 Windows process gone；文件/网络/physical effect 仍可能
  为 `effect=UNKNOWN`。
- Service 重启只从 Receipt + Job/process/artifact 实际状态恢复；handle 不持久。

## 11. 失败/未知

| 情况 | 语义 |
| --- | --- |
| token/job/sandbox 创建失败 | `state=FAILED/effect=NONE`，零执行 |
| process 已创建后返回不明 | `state=FAILED/effect=UNKNOWN`，按 Job/副作用 reconcile |
| child breakaway | 安全故障，撤销 quota，不报告 stop success |
| workspace reparse/ACL 变更 | 拒绝并按原权限重新验证 |
| cloud/Zenoh/model 失败 | 只降级相应依赖，不升级安全故障 |
| cancel 未停或 journal 不一致 | `state=CANCELLED` 或 `FAILED`，`effect=UNKNOWN`；runtime_status 保持 restricted，资源不释放 |

## 12. 安全与能力边界

- AI Core、App、Tool 不能读取 service identity token、TPM/device key、owner
  credential 或 workcell secret。
- Restricted Token、AppContainer、ACL 是多层防护，不用 path string 代替。
- C/C++ native library 若在服务同地址空间运行只接受 trusted platform code。
- peer、Artifact、command text 不能构造 principal 或打开 arbitrary handle。
- affect/attention 不进入 token/Job/ACL/owner approval computation。
- I/O/driver、签名、安装、更新、Factory physical 需要独立 capability。

## 13. 当前仓库映射

仓库当前 `platform/windows/` 不存在，不能把 Linux host shim 当 Windows port。
可复用的是平台无关 Action/Receipt、capability/task、package/delivery、
storage/net contract；OS adapter、Service、Token、Job、AppContainer、Windows
Zenoh 与真机测试均需新实现批次。

## 14. 负向测试与验收指标

- ACL/ADS/reparse、TOCTOU、handle inheritance 与 registry/device 默认拒绝；
- Job breakaway、child/grandchild/suspended process、kill-on-close 失效；
- Service/Model/Tool 无法取得 SYSTEM/administrator/token duplicate 权限；
- process tree cancel 后 0 个存活 child，kill/network 失败不释放 quota；
- 与 Linux/Zephyr 对同一 Action、`state/result/effect/UNKNOWN` 和 cancel 语义对拍；
- production profile 未建立 token/job/sandbox 必须 fail closed。

CPU/memory/PID/output/latency 阈值由 D12 在目标 ARM64/x86 环境冻结。

## 15. 未决项

1. 版本/ARM64-x86 matrix、AppContainer/LPAC 与高风险 Sandbox 形态。
3. Service/RPC/named-pipe identity、Zenoh/TLS/router 与 Broker IPC。
5. File/Artifact/Object backend、audit/secret/TPM 与 I/O adapter。

## 16. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| Windows platform port | 未开始 |
| File/Command Tool | 未开始 |
| Service/App Runtime 与 Token/Job/Sandbox/Zenoh/Safety | 未开始 |
