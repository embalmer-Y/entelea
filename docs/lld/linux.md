# 低层设计（LLD）：Linux Full 平台

> 本文遵循[术语与文档写作规范](../terminology.md)。
> 本文定义 Linux
> [platform adapter](../terminology.md#term-platform-adapter)（平台适配器）
> 如何实现领域端口，不拥有业务状态机、授权策略或物理输出权威。
> [Full profile](../terminology.md#term-full-profile) 是 Linux/Windows
> 完整计算平台的能力集合，不表示单个进程或开发配置自动达到生产隔离。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实。
> [API](../terminology.md#term-api)、字段和枚举值保留稳定英文写法。

## 1. 责任、Profile 与权威

Linux Full 为 ARM64/x86 设备提供 [AI Core](../terminology.md#term-ai-core)、
[App Manager](app-manager.md)、受控文件/命令、模型、Zenoh、存储/记忆、
受控 Factory Tool 与 I/O 的运行环境。Linux 平台适配器负责把进程、
文件系统、网络、时钟、资源和 OS sandbox 的本地证据映射到已声明端口；
它不拥有这些领域模块的状态机或授权规则。

[Action Broker](../terminology.md#term-action-broker)（受控动作准入器）
仍是所有高层能力的控制门；[Safety Plane](../terminology.md#term-safety-plane)
（独立安全平面）仍是输出、互锁和停止的最终权威。

开发 diagnostic binary、普通 shell 或只设置 timeout 的子进程不得宣称为
生产 Full profile。生产 Linux 运行面必须让不可信 Tool 与管理服务、Secret、
设备私钥和硬件 driver 处于不同信任域。

## 2. 控制环执行模型

| 控制环 | Linux 形态 | 隔离/调度约束 |
| --- | --- | --- |
| [Fast Loop](../terminology.md#term-fast-loop)（快环） | 本地规则或固定进程/线程，经 Broker 提交动作 | 有界 RT/normal 队列、短 IPC、固定 [budget](../terminology.md#term-budget) |
| [Slow Loop](../terminology.md#term-slow-loop)（慢环） | 异步 model、Tool 或 planner worker | workspace、cgroup、取消与结果回收 |
| [Safety Path](../terminology.md#term-safety-path) | 最小 service 与 driver/设备控制核 | 独立身份、优先级与停止面 |

[Global Cognitive Workspace](../terminology.md#term-global-workspace) 通过
有界本地 [IPC](../terminology.md#term-ipc) 传递 snapshot 和 event，不承载
capability token。[attention metadata](../terminology.md#term-attention-metadata)
只调节队列和采样，[Affect/Drive](../terminology.md#term-affect) 只提供
有界调制。两者都不得提高
[`ActionRequest`](../terminology.md#term-action-request) 的权限或抢占
Safety Path。

## 3. 进程与组件

```text
ai-core-service
  fast worker / slow worker / Working-State bus
action-broker-service
  policy, capability, budget, receipts, audit
system-service adapters
  file / command / app / zenoh / storage / memory / model
tool workers (isolated users + namespaces + cgroup)
safety-control service / driver gateway (separate trust)
```

Broker service 不得作为桌面用户 `root` 运行。Factory Tool、App 和
CommandTool 必须由 Broker 准入并经管理服务或受控 launcher 创建；AI Core
不得直接 fork/exec、打开任意系统路径或跳过平台 Adapter。

## 4. Tool Runtime 与数据类型

```text
ToolLaunch
  request_id, executable_allowlist_id
  workspace_id, argv_digest, env_allowlist
  principal, capabilities, data_classes
  cpu_us, memory, pid, io, output, wall_deadline
  network_policy, model_policy, factory_policy
  cancellation_token

ToolResult
  request_id, state, exit_code
  stdout/stderr digests, artifact_refs, effect
  resource_usage, timing, stop_confirmation
```

`ToolLaunch` 是 Action Broker 已准入请求在 Linux Tool Runtime 内的有界
执行投影，不是独立授权对象。[`principal`](../terminology.md#term-principal)、
[`capability`](../terminology.md#term-capability) 引用和 `data_classes`
必须来自可信本地 Broker 或
[host](../terminology.md#term-host) 上下文，不得由模型、CLI argv 或网络
[peer](../terminology.md#term-peer)（对端）自填。

`ToolResult.state`、`exit_code`、进程时序、stop confirmation 和资源使用是
平台执行证据；它们不自动决定关联
[`ActionReceiptV1`](../terminology.md#term-receipt) 的 `state`、`result` 或
`effect`。`ToolResult.effect` 只是平台证据字段的投影，不具有 Receipt
权威。Broker 必须结合
[submission point](../terminology.md#term-submission-point)、独立
[evidence](../terminology.md#term-evidence) 和恢复状态做最终映射。

可执行文件和 argv 必须受
[`policy`](../terminology.md#term-policy) allowlist；模型不得拼接任意解释器
参数、环境变量、提权命令或 Factory endpoint。所有绝对路径和 capability
URI 必须在运行时 canonicalize，并再次受
[scope](../terminology.md#term-scope) 与
[budget](../terminology.md#term-budget) 约束。

## 5. Linux 隔离契约

每个非可信 Tool 必须至少组合以下独立约束；只实现其中一项、只依赖普通
子进程或只设置 timeout，不构成生产 Full profile：

- 独立 UID/GID、PID/user/mount namespace；
- workspace bind mount，Landlock 文件/网络权限（按内核能力选择）；
- seccomp policy 与 `no_new_privs`；
- cgroup v2 CPU、memory、IO、PID 和 freeze/kill 限额；
- 独立 network namespace 或经批准代理的明确 endpoint policy；
- output/stdout/stderr 上限、磁盘额度、wall deadline；
- 独占 Tool 的进程组在取消或关闭时必须终止，清理完整的子孙进程树。

`Landlock`/路径检查不得因缺少 `no_new_privs` 让 setuid/file capability
形成 confused deputy。rootless container 也不自动等价于上述最小隔离；如果
使用 container，仍必须映射并验证同一 Action budget、停止、进程树和数据
域边界。

缺少必需内核能力、隔离功能或精确版本时必须
[fail-closed](../terminology.md#term-fail-closed)，返回明确错误并记录未
执行和未覆盖检查；不得静默降级为 development-only 再继续宣称生产
Full profile。

## 6. FileTool

FileTool 可以支持 list/read/write/search/move/delete/diff/snapshot，但只能
在 Action Broker 授权的范围内实现：

- Action 分配的 workspace 或明确批准路径；
- 按 [Operation](../terminology.md#term-operation) 授权的只读、append、
  write 或 delete scope；
- 有大小、深度、结果数和 symlink/mount traversal 限额。

路径解析必须覆盖 symlink、`..`、hardlink、mount namespace、file
swap/TOCTOU、特殊文件、device node 和 recursive deletion。Secret、root、
设备节点、系统 service account 和全局 cloud credential 必须默认不可见。
broker-supplied scope 只约束本次 Action，不改变进程获得的 OS identity。

## 7. Command/App/Factory 运行

CommandTool、Process [App](../terminology.md#term-app) 和 Factory Tool
启动后不得继承 Broker、AI Core
或 launcher 的 ambient
[`capability`](../terminology.md#term-capability)。

删除、提权、安装 system package、driver、credential、签名、部署、I/O、
burn/assemble 必须使用独立高风险 capability，默认不得授予。声明对应工具
或 [App manifest](../terminology.md#term-manifest) 不等于取得 capability。

容器、VM、进程和 interpreter 只提供 Linux 平台执行证据。Factory candidate
仍须经过 [Artifact](../terminology.md#term-artifact) 验证；物理 workcell
仍须新的
[action level](../terminology.md#term-action-level)、
[`permit`](../terminology.md#term-permit)、Safety preflight 和独立
[readback](../terminology.md#term-readback)。进程自述 `deployed` 或 `safe`
不得修改 Broker、[更新/交付](update-delivery.md) 或 Safety 的权威状态。

## 8. 网络、模型与存储

Zenoh native client 只实现 Communication
[Adapter](../terminology.md#term-adapter)；远端
[peer](../terminology.md#term-peer) 消息不得直接取得本地
[`principal`](../terminology.md#term-principal)，仍必须先进入本地 Broker。

- Model transport 必须使用受控 outbound policy、Secret broker 和累计用量。
- Working、Episodic、Semantic、Procedural、Affect、Audit 和 Artifact 必须
  使用各自 API。
- Tool 不得直接访问 SecretStore、device identity key、
  [trust root](../terminology.md#term-trust-root) 或全局 KV。
- 模型 transport、存储和网络必须使用与 Linux Tool 相同的 budget、取消和
  egress 规则；transport 成功不表示 Action 或物理效果成功。
- 离线模型不得伪装为本地智能；固定 App 和维护面按自身依赖继续。

### 8.1 可替换计算后端的能力证据

Linux 可以承载多模态推理、离线评估和训练导出，但须消费领域合同，不把某框架 tensor、
CUDA handle 或进程状态作为公共类型。纯规则基线不依赖 GPU/向量库。

启动/激活时记录内核、隔离特性、运行时与加速器驱动、可用内存及所需
权限的实测能力；版本字符串或有一个设备节点不证明隔离/停止成立。
模型权重、处理器、目标 schema 与运行依赖按
[兼容集合](../terminology.md#term-compatibility-set)（版本与配置的绑定集合）核验。
加速器的内存、排队及终止能力须单独验证，不能认为 cgroup 自动覆盖全部
设备资源或杀掉客户端即可回收远端任务。

模型进程与 I/O gateway 分离；给予计算设备的访问不得扩大到执行器或
全部 `/dev`。远端取消只证明已发送请求时，保留服务状态/用量对账；
本地 worker 退出同样不证明外发或物理效果未发生。

参考 [Linux Landlock 文档](https://docs.kernel.org/userspace-api/landlock.html)
时，不采用其 best-effort 示例作为生产降级策略。本项目必需隔离不满足
仍须拒绝；能力差异形成显式 profile，不静默放宽权限。

增加加速器/驱动缺失、内存耗尽、模型结果过期、取消后资源残留及推理满载
下停止/关键回读测试。RK3576 AIC-3 仍按原隔离原生 App 与真实反馈合同
验证，不因本节引入模型或训练依赖。

## 9. Sensorimotor 与闭环

Linux 可以运行复杂 estimator 和
[World Model](../terminology.md#term-world-model)，但 I/O Adapter 必须输出
有界、可关联的 `ControlObservation`，不得把平台状态当作 Receipt：

```text
sample(timestamp, uncertainty) -> estimate -> candidate -> predict if applicable
selection -> Broker -> platform adapter / Safety -> actual command
independent readback -> Broker Receipt
matching active prediction + feedback -> prediction error
```

`ControlObservation` 是平台对
[Sensorimotor](../terminology.md#term-sensorimotor) 的映射；sample、estimate、
[`Prediction`](../terminology.md#term-prediction)、
[feedback](../terminology.md#term-feedback) 和
[prediction error](../terminology.md#term-prediction-error) 的权威语义由
[Sensorimotor 的预测与反馈合同](sensorimotor.md#81-预测角色与用途)定义。
没有适用预测时保留原因，独立回读照常交付。平台只能提供 source、clock、
[quality](../terminology.md#term-quality)、readback 和 driver
[evidence](../terminology.md#term-evidence)。quality 是采样、校验和校准
符合 [schema](../terminology.md#term-schema) 要求的程度，不是 Action
success 或 Receipt effect。

相机、麦克风或传感器读取授权不自动允许保存、上传或模型使用。driver
接口和物理 readback 必须位于独立 Safety domain；模型进程不得获得 `/dev`
或 GPIO escape。写函数返回成功不构成 `effect=CONFIRMED`。

## 10. 生命周期、取消与恢复

[App Manager](app-manager.md#4-生命周期) 管理实例生命周期。Linux 后端按
[公共函数表与本地协议](app-manager.md#6-平台兼容层)实现 `AppRuntimeOps`。
`prepare/start/submit/stop/query/query_request/ack_request/release` 均为必选
入口。声明支持单次协作取消时还必须提供 `cancel`。

- 启动必须依次进行资源预留、隔离环境创建、执行和就绪握手。可信 host
  将 IPC 通道绑定到实例代际并完成就绪检查后，App Manager 才能发布 `READY`。
- 取消常驻 App 的一次调用按[单次取消与实例停止](app-manager.md#13-停止取消与未知)
  处理。不得因只有一个在途调用就终止实例的进程组或 cgroup。
- 取消独占命令或工具，或另获准停止实例时，先阻止新工作，再请求终止该
  执行域的整个进程组及 cgroup 内的进程。停止超时后才可按策略强制终止。
  Adapter 必须提供进程树退出和 cgroup 清理证据。
- 强杀只证明相关进程消失，不证明磁盘、网络、外发或物理副作用未发生。
- Tool 或 App 崩溃、timeout 后效果不明时，Broker 应记录关联 Receipt 的
  实际终态并写 `effect=UNKNOWN`，先查询 Artifact、workcell 和 readback，
  不得自动重试非幂等 Action。
- Broker 重启按[持久化合同](action-broker.md#61-aic-3-持久化与调度边界)
  核对回执、进程存活和预算预留。残留 cgroup 不延长执行权限，清理未确认时
  仍占用[相应额度](action-broker.md#91-执行额度与清理)。
- kernel、namespace、cgroup 或必需隔离机制初始化失败时，平台 API 必须返回
  `ENTELEA_E_UNAVAILABLE` 或其他明确错误。Broker 按[回执前态与证据](action-broker.md#6-receipt-状态机)
  处理。只有从 `RUNNING` 按失败结算且证明未提交或无副作用时，失败回执
  才能写 `effect=NONE`。平台不得降级为 development mode 后继续宣称生产 Full。

## 11. 安全与能力边界

- AI Core、Fast Loop、Slow Loop 和 Affect/Drive 都是普通 service，不得拥有
  root key 或 raw driver。
- 本地 Action 必须通过可信 Unix socket
  [IPC](../terminology.md#term-ipc)；kernel identity、peer credential 和
  Action envelope 只能作为验证输入，不得单独伪造 `principal`。
- C/C++ native plugin 若无独立地址空间，只能作为 trusted platform code；
  不得宣称与隔离 Tool 相同安全边界。
- Zenoh peer、Artifact、SDK Tool 不得把路径、argv 或 text 转换为本地主体。
- Factory/workcell Adapter 必须使用独立 capability；数字 build 不得直连
  `/dev`。
- Audit 写入、密钥和服务控制必须使用独立 ACL，不得由 workspace 数据覆盖。

## 12. 负向测试与验收指标

负向测试至少验证：

- 路径、symlink、mount、hardlink、TOCTOU 和 recursive delete escape 拒绝率
  为 100%；
- 协作取消一次调用后，常驻 App 仍能发布 `status`。缺少实例停止权限时，
  不得以整组终止替代单次取消；
- 独占任务或获准停止的实例，停止成功时无存活子孙进程、脱离的进程、句柄
  或 cgroup 泄漏。注入停止超时和清理失败，不得误报成功或提前复用额度；
- seccomp、setuid、file capability、`/proc`、credential 和 device node escape
  全部拒绝；
- network、device、Secret、model 和 Factory capability 默认不授予；
- 缺少必需隔离时不得静默降为 development-only 后继续宣称生产 Full；
- CPU、memory、PID、I/O、output 和 time 限额在负载下真实触发并产出资源
  账单；
- timeout、process kill 和 cgroup cleanup 不被误写为外部动作未提交；
- `effect=UNKNOWN` 的非幂等 Action 自动重试次数为 0；
- Linux 与 Zephyr/Windows 对 Action、Receipt `state/result/effect` 语义对拍。

[Architecture Increment](../terminology.md#term-aic) 3（AIC-3）
[首批验证](../hld.md#aic-3-首批平台与运行时验证)选用基于 RK3576 的
ARM64 开发板，用隔离原生进程运行测试 App。App 必须能独立运行并暴露
Operation。可信 host 将 App 的 I/O 请求绑定到可信实例主体；请求仍须经
Broker 准入和平台 Safety gateway，再提交真实输出。

平台必须使用独立硬件输入采集
[readback](../terminology.md#term-readback)，并通过
[共同反馈链路](sensorimotor.md#51-模块化反馈与注意力)关联 request、
Receipt 和 readback；反馈不得依赖 Attention。首批负测必须证明越权时输出
无变化，提交后缺有效回读时记录 `effect=UNKNOWN`，并证明遥测过载时关键
反馈和终态仍可查询。

RK3576 真机阶段仍须单独记录具体板型、版本、镜像、内核、驱动、夹具、负载、
测量方法与 [Owner](../terminology.md#term-owner) 授权。软件、仿真或宿主
成功不能代替真机验收。

## 13. 未决项

1. RK3576 具体板型和版本、低风险 I/O 夹具、发行版、内核、
   cgroup/Landlock 可用性与 service manager。
2. 后续 App/container/sandbox toolchain、rootless/VM 边界和 CPU 优先级。
3. 首批 App Operation 本地协议按
   [App Manager](app-manager.md#6-平台兼容层) 实现；具体编码字段、host
   身份绑定和账本位置随实现固定。完整服务 IPC 和生产 audit 签名留待
   后续批次。
4. Full profile 的文件、存储、模型和 Zenoh 生产 backend 与 quota。
5. Safety 独立控制器或服务形态、首批负载和测量方法，以及启动、停止、
   并发、内存、输出和 soak 阈值。

## 14. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 计算后端与平台能力证据 | 已获所有者批准；未实现 |
| 模型替换：Linux 闭环投影 | 已获所有者批准；未实现 |
| 运行时入口、取消范围与清理对账 | 已获所有者批准；未实现 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
