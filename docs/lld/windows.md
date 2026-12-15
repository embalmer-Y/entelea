# 低层设计（LLD）：Windows Full 平台

> 本文遵循[术语与文档写作规范](../terminology.md)。
> 本文定义 Windows
> [platform adapter](../terminology.md#term-platform-adapter)（平台适配器）
> 如何把服务、进程、Job、文件、注册表、网络和设备证据映射到领域端口。
> 它不拥有业务状态机、授权策略或物理输出权威。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实；
> [API](../terminology.md#term-api)、字段和枚举值保留稳定英文写法。

## 1. 责任、Profile 与权威

Windows [Full profile](../terminology.md#term-full-profile) 为 ARM64/x86
设备提供与 Linux 相同的
[AI Core](../terminology.md#term-ai-core)、
[Action](../terminology.md#term-action)、Receipt、
[App](../terminology.md#term-app)、文件、命令、Zenoh、模型、存储/记忆和
[Factory](factory.md) 合同。Windows 平台可以组合
Service、Restricted Token、Job Object、AppContainer、Sandbox、Hyper-V 或
container；公开领域语义不得依赖 `C:\`、`C:\Users` 等本机路径。

[Action Broker](../terminology.md#term-action-broker)（受控动作准入器）
决定 [`capability`](../terminology.md#term-capability)（有限授权）、
[`policy`](../terminology.md#term-policy)、
[`budget`](../terminology.md#term-budget)（资源额度）、审批和 Receipt；
[Safety Plane](../terminology.md#term-safety-plane)（独立安全平面）保留
真实输出、互锁和停止权威。Windows Adapter 只提供隔离、进程、Job、文件、
网络、时钟和 device evidence。

普通 `CreateProcess + timeout` 只属于 development-only，不构成生产
Full profile；它不得用于宣称与 Linux Full 等价隔离。

## 2. 控制环与执行模型

```text
AI Core Fast Loop -> local rules / bounded ActionRequest
AI Core Slow Loop -> model / World Model / App Operation
                              |
                              v
                       Action Broker
                              |
       File / Command / App / Comm / Store / Factory Adapter
                              |
              isolated process / Job / container / Sandbox
```

[Fast Loop](../terminology.md#term-fast-loop) 和
[Slow Loop](../terminology.md#term-slow-loop) 都必须通过 Broker。
Safety/service context 独立于 AI Core、Tool 和用户桌面 session；硬件控制
不得通过交互桌面或模型进程。

[Global Cognitive Workspace](../terminology.md#term-global-workspace) 只通过
有界 [IPC](../terminology.md#term-ipc) 发布 snapshot 和 event，不是全局
handle store。[attention metadata](../terminology.md#term-attention-metadata)
只改变采样或队列优先级，[Affect/Drive](../terminology.md#term-affect) 只提供
有界内部调制。两者都不得扩展 capability、继承 Service Token 或修改 Safety。

## 3. 组件与服务边界

| 组件 | 责任 |
| --- | --- |
| `Core/Broker Service` | AI Core、IPC、policy、budget、Action/Receipt |
| `ToolLauncher` | token、Job、container 和 Sandbox 创建 |
| `File/Command Adapter` | canonical path、argv/env、ACL 和 output |
| `AppHost` | Process/Service/Container 生命周期和 `principal` 绑定 |
| `Comm/Secret Adapter` | Zenoh、Credential/TPM 的窄代理 |
| `Safety/Audit Gateway` | device capability、停止面和 append-only evidence |

组件名是逻辑职责，不表示一项服务可以获得全部 OS privilege。`ToolLauncher`
不能授予业务 capability；它只执行 Broker 已准入请求的 Windows 隔离映射。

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

`ToolLaunch` 是 Broker 已准入请求在 Windows Tool Runtime 内的执行投影，
不是独立授权对象。[`principal`](../terminology.md#term-principal)（可信执行
主体）、capability 引用和 path
[scope](../terminology.md#term-scope) 必须来自可信
[host](../terminology.md#term-host) 或 Broker 上下文，不得由模型、command
line、[peer](../terminology.md#term-peer) 或
[App](../terminology.md#term-app) 自报字段生成。

`ToolResult.state`、`exit_code`、Job/process liveness、stop confirmation 和
resource usage 是 Windows 平台证据，不自动决定关联
[`ActionReceiptV1`](../terminology.md#term-receipt) 的 `state`、`result` 或
`effect`。`ToolResult.effect` 只投影 Adapter 已知的提交/停止证据，不拥有
Receipt 权威。Broker 必须结合
[submission point](../terminology.md#term-submission-point)、独立
[evidence](../terminology.md#term-evidence) 和恢复状态决定 Receipt。

模型不得构造 Win32 absolute path、command line escape、token handle、COM
capability 或 SCM 操作。可执行文件必须由
[digest](../terminology.md#term-digest)、
[manifest](../terminology.md#term-manifest) 和 allowlist 共同固定，不得只按
名称选择。

## 5. 生产隔离基线

每个非可信 Tool 的生产运行必须至少结合以下边界；缺少任何必要项都必须
[fail-closed](../terminology.md#term-fail-closed)（安全失败）：

1. 最小 Service User/Restricted Token；除明确 capability 外移除特权 SID。
2. Job Object 绑定完整进程树，设置 memory/process/CPU/working-set/time。
3. Job `KILL_ON_JOB_CLOSE` 与 fail-close handle 生命周期；禁止 breakaway。
4. AppContainer/LPAC 或更强 Sandbox 的文件、registry、network、device 限制。
5. 独立 workspace ACL，拒绝 handle 继承和不必要的 `SeChangeNotifyPrivilege`。
6. stdout/stderr、磁盘、argv、环境变量、网络和 wall deadline 上限。
7. 高风险编译器、browser/driver/EDA/CAD 工具优先隔离 Sandbox/VM/container。

只使用 Job Object 加普通进程、只使用 timeout，或只做路径字符串检查，均
不得标为生产安全。缺少必要隔离属性、无法验证进程树或无法建立 handle
生命周期时，平台必须返回 `ENTELEA_E_UNAVAILABLE` 或其他明确错误，并
不得静默降级后继续宣称生产 Full。

## 6. FileTool 与 canonical 路径

FileTool 只接受 Broker 分配的 workspace 逻辑路径或显式
[Operation](../terminology.md#term-operation) scope。Adapter 必须：

- `\\?\`、drive/path case、trailing dot/space、alternate data stream 拒绝；
- reparse point/junction/symlink/mount、parent traversal 与 TOCTOU 重核；
- handle-relative open、禁止 write-through 到用户 profile/system directories；
- 文件类型、最大 size/depth/count、recursive delete 和安全快照；
- SecretStore、Credential Manager、签名 key、driver path 默认不可见。

[Artifact](../terminology.md#term-artifact) 引用必须以 digest、target 和
schema 为主；模型不得把 Artifact
reference、descriptor 或路径字符串扩大到 `C:\Users`、service 目录或其他
未批准路径。

## 7. Command、App 与 Service

AI Core 只向 Broker 提交 `command/app.*`。它不得调用 SCM 管理 API、复制
token、继承 Administrator/SYSTEM token，或直接创建具有服务权限的进程。
Windows Service 是平台服务，不是模型可用 Tool。

安装、证书、driver、service 注册、system setting 和 workcell 必须使用独立
[`capability`](../terminology.md#term-capability)。manifest 声明不授予这些
能力。

[App Manager](app-manager.md) 继续拥有 Process、Service 和 Container 的
App lifecycle；Windows `AppHost` 只提供 `prepare/start/query/cancel/stop`
和 cleanup evidence。Service failure 不得仅因进程仍存在而被标为 healthy。

## 8. 网络、模型与 Zenoh

- Zenoh native client 连接必须通过固定 endpoint/router policy。
- [peer](../terminology.md#term-peer) 传来的 task 只形成候选；本地 Broker
  必须重建 `principal`、scope 和 capability。
- cloud model/egress 只能使用 SecretBroker 打开的受限 outbound channel。
- AppContainer network capability 或 broker proxy 必须对生产 endpoint 做
  allowlist。
- 断链不得停止本地 [Safety Path](../terminology.md#term-safety-path) 或
  固定功能；Slow Loop 必须显式标为
  `DEGRADED` 或 `UNAVAILABLE`。

Zenoh、model transport 或 proxy ACK 只证明传输事实，不代表本地 Action 已
授权、提交或完成。

### 8.1 可替换计算后端的能力证据

模型角色与观测/输出 schema 沿用 AI Core/Sensorimotor；Windows 仅适配进程、驱动、
时钟、存储及受控外发。模型框架、设备 handle 与张量布局不进入领域 ABI。

启动/激活时核验目标架构、OS、隔离机制、运行时/加速器驱动和资源事实。
权重、处理器、动作映射按[兼容集合](../terminology.md#term-compatibility-set)
（版本与配置的绑定集合）核验；缺必需能力时拒绝，不能由 CPU/
GPU 自动 fallback 改变已批准的时限、数据外发或资源范围。

[Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects)
提供进程组与资源管理，不代替 AppContainer/ACL 或网络隔离。可信启动器
须在运行非可信代码前完成 Job/Token/Sandbox 绑定；不能假定所有间接创建
路径或子进程都自动进入 Job。加速器资源与远端模型工作另行证明可回收。

影子推理有独立预算；本地 Job 终止或远端取消响应不能被解释成物理输出
撤销。验收包括 Job 绑定失败、间接创建逃逸、加速器不支持、推理满载、
旧 generation 结果、暂停/唤醒后输入过期及资源清理未知。
这些是后续 Windows 批次的验收要求，不把当前宿主文档检查算成平台通过。

## 9. Sensorimotor 闭环

Windows Full 可以承担视觉、音频和多步
[World Model](../terminology.md#term-world-model)。Sensor/actuator sample
必须带 timestamp、uncertainty、source、device 和 channel：

```text
observation -> Windows/edge estimator -> candidate -> predict if applicable
selection -> Broker -> approved IO adapter / Safety -> actual command
independent readback -> Broker Receipt
matching active prediction + feedback -> prediction error
```

[`observation`](../terminology.md#term-observation)、
[Prediction](../terminology.md#term-prediction)、
[feedback](../terminology.md#term-feedback)、
[readback](../terminology.md#term-readback) 和 effect 的语义仍由
[Sensorimotor](../terminology.md#term-sensorimotor) 和 Action Broker 拥有。
没有适用预测时按[预测用途](sensorimotor.md#81-预测角色与用途)保留原因，
独立回读照常交付。
Windows Adapter 只提供 Windows 采集、时钟、handle、Job/process 和 driver
evidence。

camera、mic、audio 或 file collection 不自动等于保存、上传或模型使用；
必须分别按 consent 和 data class 判定。模型进程不得获得 raw device handle；
只有已准入输出 Adapter 才能向 Safety Plane 提交。

## 10. 调度、时序与取消

- Broker 必须为 Fast Loop、Slow Loop 和 maintenance 使用分离
  [budget](../terminology.md#term-budget)；attention metadata 不得抢占
  Safety Path。
- async Command、Model 和 App job 必须持有
  [deadline](../terminology.md#term-deadline) 和 Job handle。
- cancel 必须先阻止新 child，验证 breakaway 未发生，再终止 Job tree。
- stdout/stderr 达到上限时必须截断并记录，不得无限阻塞。
- kill 完成只证明 Windows process 已消失，不证明文件、网络、外发或
  physical effect 未发生。
- Service 重启只能从持久 Receipt、Job/process、Artifact 和 budget 实际状态
  对账；Windows handle 不持久，不得从 handle number 恢复权限。

## 11. 失败/未知

| 情况 | 语义 |
| --- | --- |
| token/Job/Sandbox 创建失败 | 只有独立证据证明进程尚未创建、请求未提交且无副作用时，Adapter 才可返回 `ENTELEA_E_NOT_SENT`；Broker 可写 `state=FAILED/result=ENTELEA_E_NOT_SENT/effect=NONE` |
| process 已创建后返回不明 | Receipt `state=FAILED`、`result` 按实际错误、`effect=UNKNOWN`；按 Job 和副作用对账 |
| child breakaway | Safety fault；撤销 quota；不得报告 stop success |
| workspace reparse/ACL 变更 | 拒绝并按原授权重新验证 |
| cloud/Zenoh/model 失败 | 只降级对应依赖，不升级为 Safety 故障 |
| cancel 未停或 journal 不一致 | Receipt 可为 `state=CANCELLED` 或 `state=FAILED`，`effect=UNKNOWN`；runtime 保持 restricted，资源与清理责任不得提前释放 |

`UNKNOWN` 只可表示 Receipt `effect` 的证据不足。process gone、timeout、
cancel 或断链本身不能证明 Action 未提交。

## 12. 安全与能力边界

- AI Core、App 和 Tool 不得读取 service identity token、TPM/device key、
  Owner credential 或 workcell secret。
- Restricted Token、AppContainer、ACL、Job Object 和网络 policy 必须叠加；
  path string 不得替代这些隔离边界。
- C/C++ native library 若在服务同地址空间运行，只能作为 trusted platform
  code，不得宣称与隔离 Tool 相同安全边界。
- peer、Artifact 或 command text 不得构造 `principal`、复制 handle 或打开
  arbitrary handle。
- Affect/Drive 和 attention metadata 不得进入 token、Job、ACL、Owner approval
  或 capability 计算。
- I/O/driver、签名、安装、更新和 Factory physical 动作必须使用独立
  capability 和对应 [permit](../terminology.md#term-permit)/Safety 判定。
- Windows platform adapter 不得因平台支持某 API 就授予 capability；只有
  Broker 本次授权交集有效。

## 14. 负向测试与验收指标

负向测试至少验证：

- ACL、ADS、reparse、TOCTOU、handle inheritance、registry 和 device 默认
  拒绝，`C:\`/`\\?\` 不得由 path string 越过 scope；
- Job breakaway、child/grandchild、suspended process 和 kill-on-close 失效；
- Service、Model 和 Tool 无法取得 SYSTEM、Administrator、token duplicate
  或 service handle 权限；
- cancel 后 process tree 存活 child 数为 0；kill 或 network 失败时不得
  提前释放 quota；
- process gone、timeout 或 cancel 不被误判为 `effect=NONE` 或未提交；
- 非幂等 Action 在 `effect=UNKNOWN` 时自动重试次数为 0；
- 与 Linux/Zephyr 对同一 Action 的 Receipt
  `state/result/effect` 和 cancel 语义对拍；
- production profile 未建立 Restricted Token、Job Object、AppContainer/LPAC
  或更强 Sandbox 时必须
  [fail-closed](../terminology.md#term-fail-closed)；
- `ToolResult` 或 Windows Service health 不能直接改写 `ActionReceiptV1`
  [terminal state](../terminology.md#term-terminal-state)。

CPU、memory、process/PID、output 和 latency 阈值必须在目标 ARM64/x86
环境定标，并由 [Owner](../terminology.md#term-owner) 确认后才能写入验收
断言。宿主开发验证不代替目标 Windows 环境或生产隔离验收。

## 15. 未决项

1. Windows 版本、ARM64/x86 matrix、AppContainer/LPAC 与高风险 Sandbox 形态。
2. Service、RPC、named-pipe identity、Zenoh/TLS/router 与 Broker IPC。
3. File、Artifact、Object backend、audit、Secret、TPM 与 I/O Adapter。
4. Restricted Token/Service identity 的具体安装与 provisioning 流程。
5. AIC-8 目标板、资源定标、停止时限、恢复验证和所有者验收条件。

## 16. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 计算后端与平台能力证据 | 已获所有者批准；未实现 |
| 模型替换：Windows 闭环投影 | 已获所有者批准；未实现 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
