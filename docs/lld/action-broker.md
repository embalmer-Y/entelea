# 低层设计（LLD）：Action Broker

**文档类型**　模块低层设计（LLD） · [文档首页](../README.md) · [模块索引](README.md) · [验收](#12-验收指标) · [开发进度](#14-开发进度)

[请求与入口](#target-kind) · [片段解码](#action-envelope-decode-request) · [受理顺序](#5-受理顺序) · [回执状态机](#6-receipt-状态机) · [故障恢复](#9-失败取消幂等与恢复)

## 1. 责任、范围与权威

[Action Broker](../terminology.md#term-action-broker) 统一负责本机[受控动作](../terminology.md#term-action)
的准入，覆盖受管 App 调用、系统变更，以及对文件、命令、网络、存储、模型、
工具和[具身 I/O](physical-io.md) 发起的独立操作。Broker 独立于 AI Core，
模型文本不能改变准入规则。以下判断顺序也适用于系统服务发起的工作。

1. 必要维持、互锁与独立停止走[独立保护路径](safety-identity.md#fixed-control)。
2. 可信模块在已有职责、授权和额度内维护自身状态，按领域合同检查。
   例如[保存获准的经历](storage-memory.md#internal-access)、写审计、追加回执账本。
   不递归创建动作，也不能借此代 App 读写任意文件或调用工具。
3. 在已有[持续操作](#bounded-operation)内，可信执行端逐项核验后推进。
4. 新调用、独立业务效果、改变目标或扩大范围均须重新准入。没有可核实的
   操作合同或不能证明在已有范围内时，拒绝执行。

Broker 拥有以下权威：

- 对 [`ActionRequest`](../terminology.md#term-action-request) 做
  [`principal`](../terminology.md#term-principal)（可信执行主体）、目标、
  版本、[schema](../terminology.md#term-schema) 和参数完整性校验；
- 计算 [`manifest`](../terminology.md#term-manifest)（声明）、
  [`policy`](../terminology.md#term-policy)（稳定规则）和设备
  [`capability`](../terminology.md#term-capability)（有限授权）的交集；
- 分配有界 [budget](../terminology.md#term-budget)（资源额度）、确定审批级别
  并创建 [`ActionReceipt`](../terminology.md#term-receipt)（受控动作回执）；
- 判断当前 [Experiment Profile](../terminology.md#term-experiment-profile)/
  Production Profile、profile epoch、[permit envelope](../terminology.md#term-permit-envelope)
  与请求是否匹配；profile 过期、撤销或目标环境不符时立即拒绝；
- 建立平台执行任务、取消令牌和结果归属；
- 依据真实通道和预期效果识别物理操作，核对适用的[工作许可](physical-io.md#work-permit)。
  所有普通设备输出都由 [Safety Plane](../terminology.md#term-safety-plane) 最终复核。

Broker 不拥有且不可推导以下权威：生产私钥、安全策略根、
[Artifact](../terminology.md#term-artifact) 验签结果、物理效果完成判定。
它也不能把“已接受”解释为“已执行”。Broker 可以消费独立签发的
approval/policy/permit reference，但不生成 Owner 同意，也不接受模型文本
作为确认。

## 2. 控制路径与不可绕过边界

```text
快环或慢环的提案 → AI Core 选择与复核 ─┐
受管服务与 App 的宿主请求 ────────────┴→ Broker 判权、预留、调度 → 执行适配器
                                                              ↓ 如需实际输出
独立保护与停止 ──────────────────────────────────────────→ 安全网关
```

- [Fast Loop](../terminology.md#term-fast-loop)（快环）和
  [Slow Loop](../terminology.md#term-slow-loop)（慢环）提交的 Action 共享
  同一准入路径；“实时”“缓存命中”或“低延迟”都不构成旁路。
- [Global Cognitive Workspace](../terminology.md#term-global-workspace)
  和注意力元数据只能给请求增加来源、时效和重要性提示，不改变
  `principal`、capability、审批或安全级别。
- [goal origin](../terminology.md#term-goal-origin) 只说明目标为何出现。
  `OWNER_REQUEST`、`SELF` 或 `PEER_REQUEST` 不默认改变优先级；都按同一
  profile、policy、budget 和 Safety 路径裁决。
- [Safety Path](../terminology.md#term-safety-path) 事件拥有最高优先级；
  Broker 在输出锁存、停机或时间不可知时只能拒绝、取消或回读，不延迟
  安全状态。
- 只有 Safety Plane 能提交、限幅或关闭真实输出；即使 Broker 处于已接受
  或运行态，Safety 仍可撤销执行资格。

## 3. 准入与执行的分工

以[放杯](../../README.md#action-trace)为例，先准入夹爪 App 调用。它要操作设备，
宿主再按[委托范围](app-manager.md#delegation)申请子动作。每次只派给已注册的
[适配器](../terminology.md#term-adapter)。两个请求分别保留授权依据、资源账单、
执行与停止[证据](../terminology.md#term-evidence)，各有自己的回执。
子动作已经改变了输出，父调用仍可能失败。不能把父调用失败理解为设备没动过。

<a id="delegated-calls"></a>
### 多层调用如何判权

以[本机播报](app-manager.md#app-calls)为例。宿主从私有通道核实发起调用的
实例，关联直接父请求和根请求。播报 App 调用合成或播放 App 时，申请主体是
播报实例；播放 App 再请求扬声器输出时，用播放实例的身份。后台任务需有
自己的有效授权上下文，不能拿一个已结束的请求开新分支。

- 每个子请求有自己的标识，按实际操作走相同的受理顺序，受理后各有回执。
  本次权限受发起实例授权、沿途允许继续委托的范围和当前策略共同限制。
  被调方拥有的额外权限不能借给上游。读取、传递结果和实际外发分别看许可。
- 子请求期限不能晚于沿途任何上限。并行分支从同一剩余额度预留，
  不把父预算完整复制给每个子请求。终态与[额度归还](#91-执行额度与清理)分别处理。
- 上游结束、撤权或过期时关闭相应分支的新提交，已派发工作逐项停止或对账。
  重启后无法证明委托仍有效就不提交新效果，不能丢弃下游回执与清理责任。
  关联由宿主上下文和证据保存，App 不能自行更换父调用或根请求。

## 4. 公共与扩展数据类型

Broker 内部各使用一种请求和回执表示。按[命名规则](../coding-style.md#versioning)
使用 `ActionRequest` 和 `ActionReceipt`。两者都不存放自身的格式版本。
现有代码与下列目标合同的差异见[开发进度](#14-开发进度)。

<a id="broker-linkage"></a>
**C 接口与链接。** 例如，调用方通过 `<entelea/action_receipt.h>` 引用回执接口。
同一程序的多个源文件可以共用一份对应的实现。

| 公开头文件 | 使用方式 |
| --- | --- |
| [`action_request.h`](../../framework/action-broker/include/entelea/action_request.h) | 请求表示及其校验只需头文件。[期限判断](#request-deadline)需链接 [`action_request.c`](../../framework/action-broker/src/action_request.c) 和 [Common 时间实现](common.md#time-linkage) |
| [`action_receipt.h`](../../framework/action-broker/include/entelea/action_receipt.h) | 单独检查状态或效果编号只需头文件。组合校验、回执校验与初始化、迁移判断、更新检查及内存更新由 [`action_receipt.c`](../../framework/action-broker/src/action_receipt.c) 提供 |
| [`action_envelope.h`](../../framework/action-broker/include/entelea/action_envelope.h) | 逻辑字段查找与读取、整数及各字段的字节读取、请求片段解码由 [`action_envelope.c`](../../framework/action-broker/src/action_envelope.c) 提供。完整只读调用另链接 [`action_call.c`](../../framework/action-broker/src/action_call.c) |
| [`broker.h`](../../framework/action-broker/include/entelea/broker.h) | [准入、查询和恢复](../../framework/action-broker/src/broker.c)使用[规范编码](../../framework/action-broker/src/call_encode.c)和[受理记录](../../framework/action-broker/src/admission_record.c)，模块依赖与链接命令见[测试脚本](../../build-support/test-broker-admission-ucrt64.sh) |
| [运行时与提案](../../framework/action-broker/include/entelea/broker_runtime.h) | [完整字节解码](../../framework/action-broker/src/proposal.c)、[排队与受理](../../framework/action-broker/src/submission.c)、[判权与额度](../../framework/action-broker/src/authorization.c)、[执行](../../framework/action-broker/src/execution.c)、[证据](../../framework/action-broker/src/evidence.c)和[账本](../../framework/action-broker/src/action_ledger.c)共用[集成合同](../integration/broker-lifecycle.md) |

只解码请求片段时无需链接回执实现或期限判断实现。
编译示例见 [UCRT64 测试入口](../development-layout.md#21-windows-宿主测试)。

```text
ActionRequest
  request_id: nonzero-u64
  target_kind: APP_OPERATION | PLATFORM_OPERATION | SYSTEM_OPERATION
  deadline: zero or valid instant
  idempotent: bool

ActionReceipt
  request_id: nonzero-u64
  state: ACCEPTED | RUNNING | SUCCEEDED | FAILED | CANCELLED
  result: entelea_result_t
  effect: NONE | CONFIRMED | UNKNOWN
  source_id: nonzero-u64
```

`ActionReceipt` 中的 [`state`](../terminology.md#term-receipt-state)、
[`result`](../terminology.md#term-receipt-result) 和
[`effect`](../terminology.md#term-receipt-effect) 分别表示 Receipt 的
生命周期、结果码和已知外部效果。`entelea_result_t` 的类型、稳定数值、
[unknown value](../terminology.md#term-unknown-value) 规则，以及同步
[API](../terminology.md#term-api) 结果与异步对象结果的区分，由
[Common 公共结果码](common.md#3-公共结果码)统一定义。Action Broker 不另建
结果码表，只定义每个 Receipt `state` 允许保存的子集。

`ENTELEA_E_STATE` 和 `ENTELEA_E_CONFLICT` 是对状态迁移 API 的调用错误，
只表示请求的迁移未被接受并保持 Receipt 不变，不得写入
`ActionReceipt.result`。

[`PENDING`](../terminology.md#term-pending) 只表示“已有非终态 Receipt，
Action 尚未终结”，不是 Receipt `state`。它不表示请求已经交给 Adapter，
也不表示已有物理效果；实际
[submission point](../terminology.md#term-submission-point) 由 Adapter 或
[gateway](../terminology.md#term-gateway) 的 evidence 单独记录。回执的
`state` 枚举只有五项：
`ACCEPTED`、`RUNNING`、`SUCCEEDED`、`FAILED`、`CANCELLED`。

Receipt 状态和效果使用以下显式映射；值 0 不代表未设置的公开 Receipt
状态，解码为 0 的 `state` 必须拒绝：

| 字段 | 值 | 符号 |
| --- | --- | --- |
| `state` | 1 | `ACCEPTED` |
| `state` | 2 | `RUNNING` |
| `state` | 3 | `SUCCEEDED` |
| `state` | 4 | `FAILED` |
| `state` | 5 | `CANCELLED` |
| `effect` | 0 | `NONE` |
| `effect` | 1 | `CONFIRMED` |
| `effect` | 2 | `UNKNOWN` |

以下是回执允许的 `state` / `result` / `effect` 组合。

| state | result | effect | 语义 |
| --- | --- | --- | --- |
| `ACCEPTED` | `ENTELEA_PENDING` | `NONE` | 已通过受理检查，尚未获得执行权 |
| `RUNNING` | `ENTELEA_PENDING` | `NONE` | 已进入调度边界，实际提交点另由证据判定 |
| `SUCCEEDED` | `ENTELEA_OK` | `NONE` 或 `CONFIRMED` | 动作成功；外部效果按独立证据判定 |
| `FAILED` | 负值 Action 错误码，但不含 `ENTELEA_E_CANCELLED`、`ENTELEA_E_STATE`、`ENTELEA_E_CONFLICT` | `NONE` 或 `UNKNOWN` | Action 失败；效果由已知 submission point 和反馈判定 |
| `CANCELLED` | `ENTELEA_E_CANCELLED` | `NONE` 或 `UNKNOWN` | 按[取消前的回执状态](#6-receipt-状态机)确定，不能任选，不表示已回滚 |

除上表外的组合均为非法 Receipt。特别地，`SUCCEEDED` 不允许 `PENDING`、
错误码或 `UNKNOWN`；`FAILED` 不使用 `ENTELEA_OK`、`ENTELEA_PENDING` 或
`ENTELEA_E_CANCELLED`；
`PENDING` 不得出现于 `state`，`UNKNOWN` 不得出现于 `ACCEPTED` 或
`RUNNING`。

完整请求还须绑定执行目标与依据。以下为逻辑字段，跨边界编码单独版本化。

```text
ActionEnvelope
  schema_version, request: ActionRequest
  parent_goal_id, goal_origin
  execution_profile, profile_epoch, requester_identity, requester_key_id
  auth_context_digest, target_device
  service, operation, operation_version
  resource_requests[]: resource, access, constraints, expected_revision
  scope_digest
  arguments_digest, argument_bytes, budget, risk_class
  idempotency_key, effect_class, approval_ref, permit_envelope_ref, work_permit_ref
  expected_observation, cancel_policy
```

一次请求只绑定一个已注册操作。`target_kind` 标识接手方，`resource_requests`
列出所需资源、访问方式和限制。持续时间、用途、数据来源与去向等按操作
合同纳入约束。`risk_class` 由可信策略复核。审批及许可引用按适用条件核验，
缺必需项拒绝。`idempotency_key` 须绑定[可重放的操作语义](#9-失败取消幂等与恢复)，
不能只作去重字符串。

`schema_version` 定义整份 [`ActionEnvelope`](../terminology.md#term-action-envelope)
的编码，包括嵌入的请求。请求不另设版本字段。`operation_version` 指定调用的
操作接口版本，宿主仍须按注册信息核对。回执写入账本或跨进程传递时，
由对应的记录格式或消息格式声明版本。

消息按[公共编码规则](common.md#7-schema序列化与版本投影)处理，
不得直接序列化 C `enum`、`sizeof` 或指针。未知必选字段必须拒绝，已知可选字段
只按版本兼容规则处理。`requester_identity` 和 `auth_context_digest`
是可验证身份声明，不是 `entelea_principal_t`；本地主体 handle 只在可信
Broker/Adapter [IPC](../terminology.md#term-ipc) 内创建，不可跨网络序列化
或由 [peer](../terminology.md#term-peer) 复用。跨设备只携带 capability 请求
和约束；目标设备在本机 manifest、policy 和 scope 的交集后生成不可跨网络
复用的能力票据。

[`source_id`](#receipt-source) 标识负责这份回执的逻辑 Broker。

### 4.1 动作请求的表示与校验

C11 接口在 [`<entelea/action_request.h>`](../../framework/action-broker/include/entelea/action_request.h)
中使用 `struct entelea_action_request` 表示已经解码的请求。此次修订直接替换
尚未发布的六类请求，不保留旧类型别名、第二套校验函数或隐式转换路径。

| 字段 | C 类型 | 规则 |
| --- | --- | --- |
| `request_id` | `uint64_t` | 必须非零，在执行设备内唯一。请求与回执通过该标识关联 |
| `target_kind` | `uint32_t` | 仅允许 [§4.2](#target-kind) 列出的三个执行入口。零保留 |
| `deadline` | [`entelea_instant_t`](common.md#51-最小时间表示合同) | 两字段全零表示本请求未指定截止时间。指定截止时间时，`clock_id` 必须非零，`ticks` 可以为零 |
| `idempotent` | `bool` | `true` 和 `false` 都是合法的[幂等声明](../terminology.md#term-idempotency)。重试条件见 [§9](#9-失败取消幂等与恢复) |

`entelea_action_request_validate(const struct entelea_action_request *request)`
返回 `entelea_result_t`。函数只在调用期间只读借用请求，返回后不保留
引用。空指针、零请求 ID、未知入口或非零刻度缺少时钟域标识时，返回
`ENTELEA_E_INVALID`。其余情况返回 `ENTELEA_OK`。所有路径均保留输入。

解码方须在整数收窄或转换为 `bool` 前检查原值，失败保持输出不变。
字段校验不读取时钟、不判权、不创建回执、不执行动作。校验通过后仍须按
[§5](#5-受理顺序)核实目标、时基与执行资格。

<a id="target-kind"></a>
### 4.2 执行入口与消息版本

`target_kind` 只标识接手方。三个入口使用以下显式映射。
任何未列出的值均拒绝。入口值不表示权限、风险或审批顺序。

| 值 | 执行入口 | C 符号 | 判定依据 |
| --- | --- | --- | --- |
| 1 | `APP_OPERATION` | `ENTELEA_ACTION_APP_OPERATION` | 调用特定代际的受管 App 所发布的操作，包括只读分析 |
| 2 | `PLATFORM_OPERATION` | `ENTELEA_ACTION_PLATFORM_OPERATION` | 由平台适配器直接执行受限资源操作，如编译、开通网络通道、设备输出 |
| 3 | `SYSTEM_OPERATION` | `ENTELEA_ACTION_SYSTEM_OPERATION` | 由管理服务执行受控变更，如启动、停止实例或切换版本 |

旧字段 `level` 与新字段即使数值相同也不能互换。例如旧值 1 代表观察，
可能通过 App 分析或平台采集完成。调用方须按实际操作重新构造请求。
禁止把旧结构体强转、复制或按数字重解释为新请求。

宿主用可信注册信息解析目标、服务、操作及版本，确定唯一入口并核对声明。
例如请求播放是调用 App，停用播放实例是管理操作，播放实例申请扬声器输出
是新的平台操作。即使子请求未指定期限，仍受[沿途的委托范围和期限](#delegated-calls)约束。
绑定中途失效就拒绝继续派发，不更换入口重试。

跨边界先核对 `schema_version`，再按对应格式解码。未知格式版本返回
`ENTELEA_E_UNSUPPORTED`。缺失或重复版本、缺少 `target_kind`、带有旧控制字段
`level`、入口值未知或与真实入口不符均返回 `ENTELEA_E_INVALID`。
不支持的操作或操作版本返回 `ENTELEA_E_UNSUPPORTED`，缺少权限返回
`ENTELEA_E_PERM`。受理前拒绝均不建回执、不派发。
同一主体用原请求标识换绑操作版本、目标、参数或范围时
返回 `ENTELEA_E_CONFLICT`。仅有权查看原记录的主体可查询结果。
相同请求的合法重投不重复预留或派发。

<a id="action-envelope-fields"></a>
#### 4.2.1 动作封装中的版本与请求字段

`ActionEnvelope` 的首个格式版本号为 1。字段编号只在所属对象内有效，
同一格式版本内不得换绑含义。下表用 `/` 表示逐层查找，例如 `2/4/1`
表示 `request.deadline.clock_id`。时点的两个编号仅适用于此处的
`deadline`。这两个外层字段组成的片段见[字节格式与样例](#action-envelope-bytes)。

| 编号路径 | 字段 | 逻辑取值 |
| --- | --- | --- |
| `1` | `schema_version` | 正整数，决定整份封装的格式 |
| `2` | `request` | 一个 [ActionRequest](#41-动作请求的表示与校验)，随外层格式演进 |
| `2/1` | `request_id` | 非零的 64 位无符号整数 |
| `2/2` | 保留禁用 | 为隔离旧 `level` 新设的保留号，不代表旧协议曾分配该编号 |
| `2/3` | `target_kind` | 32 位无符号整数，仅允许[三个执行入口](#target-kind)的值 1、2、3 |
| `2/4` | `deadline` | 一个[时点](common.md#51-最小时间表示合同)，未指定期限时显式给出两个零 |
| `2/4/1` | `clock_id` | 32 位无符号整数，仅在 `ticks` 为零时允许为零 |
| `2/4/2` | `ticks` | 64 位无符号整数，允许零刻度 |
| `2/5` | `idempotent` | 布尔值 `true` 或 `false`，不得把任意非零整数转换为真 |

1. 先核对外层字段 1。缺失、重复或值非法返回 `ENTELEA_E_INVALID`。
   唯一且合法但不支持的版本号返回 `ENTELEA_E_UNSUPPORTED`，停止解释请求。
   `operation_version` 不能代替格式版本。请求内部禁止另带版本。
2. 对格式 1，表内除禁用项外各字段都须恰好出现一次，包括零值和 `false`。
   在收窄前检查类型、范围和组合。即使同时提供合法入口，出现 `2/2` 或旧
   `level` 也拒绝。按[公共兼容规则](common.md#7-schema序列化与版本投影)，
   未知必选字段一律拒绝。此版未允许跳过请求或截止时间中的任何未知字段。
   上述请求错误均返回 `ENTELEA_E_INVALID`，解码失败保持输出不变。
3. 本表只覆盖版本和请求。外层其余字段仍按[完整封装](#4-公共与扩展数据类型)
   约束。只读调用的编号见[完整只读调用](#read-only-envelope)。仅凭本表的字段不得受理、创建回执或派发动作。

**评审样例**

以请求 41 声明调用 App 为例。方括号内是当前层的字段编号，等号右侧是值。
下表只核对这段逻辑字段。每个反例都从原例单独改动一处。

```text
ActionEnvelope
  [1] schema_version = 1
  [2] request
      [1] request_id = 41
      [3] target_kind = 1
      [4] deadline
          [1] clock_id = 0
          [2] ticks = 0
      [5] idempotent = false
```

| 对原例的变更 | 预期 |
| --- | --- |
| 无 | 片段通过，未指定截止时间，幂等声明为 `false` |
| 将 `2/3` 改为 2，`2/4/1` 改为 7，`2/5` 改为 `true` | 片段通过，声明平台入口，时钟域 7 的零刻度合法。实际入口另行核对 |
| 缺失外层字段 1、重复外层字段 1（即使同值）或将其值改为 0 | 各自返回 `ENTELEA_E_INVALID` |
| 将外层字段 1 的值改为 2 | `ENTELEA_E_UNSUPPORTED`，不套用格式 1 的请求规则 |
| 缺失 `2`、`2/3`、`2/4`、`2/4/2` 或 `2/5` 中的任一项 | 各自返回 `ENTELEA_E_INVALID` |
| 重复 `2`、`2/3` 或 `2/4/2`，即使两份值相同 | 各自返回 `ENTELEA_E_INVALID` |
| 增加 `2/2 = 1`、旧字段 `level`、请求内的版本字段或未知字段 `2/6` | 各自返回 `ENTELEA_E_INVALID` |
| 将 `2/1` 改为 0、`2/3` 改为 4294967297、`2/4/2` 改为 1 或 `2/5` 改为整数 2 | 各自返回 `ENTELEA_E_INVALID` |

<a id="action-envelope-read-request"></a>
#### 4.2.2 从逻辑字段读取请求

[`entelea_action_envelope_read_request(fields, count, out)`](../../framework/action-broker/include/entelea/action_envelope.h)
只接收[上一节](#action-envelope-fields)的版本和请求片段。输入为
`struct entelea_action_field` 数组，`count` 按元素计。各层顺序不限，
必须保留重复项。调用期间各层数组须稳定可读，输出使用独立存储。

- `number` 是本层编号。无法映射的名称（例如旧 `level` 或请求内的版本）
  由上游拒绝或以编号 0 保留给本接口拒绝，不得丢弃或改填合法编号。
- `type` 选择联合体成员。整数和布尔都用 `value`，布尔必须带布尔标记
  且只允许 0、1。对象用 `object.fields` 和 `object.count` 指向子列表。
  上游须在转换为 `uint64_t` 前拒绝负数或超宽整数。类型标记仅在内存中使用。
- 空输入或输出指针返回 `ENTELEA_E_INVALID`。先判断外层版本的唯一性和
  合法性，再判断是否支持。未知正整数版本返回 `ENTELEA_E_UNSUPPORTED`，
  不读取请求子列表。格式 1 下缺失、重复、未知或不合法的字段均返回
  `ENTELEA_E_INVALID`。通过[请求校验](#41-动作请求的表示与校验)后才写入
  `*out` 并返回 `ENTELEA_OK`。所有失败路径保持输出原值。

此接口不解析原始字节，不检查完整封装的准入依据，不创建回执或派发动作。

<a id="action-envelope-bytes"></a>
#### 4.2.3 版本与请求片段的字节格式

本节给出[§4.2.1 两个正例](#action-envelope-fields)的字节表示。每段只包含
版本和请求。完整封装还要携带目标、参数与授权依据，外层字段数会随之变化。
不得把这段字节当作完整消息受理或派发。

**怎样读这段字节**

采用 [RFC 8949 的 CBOR 基本类型](https://www.rfc-editor.org/rfc/rfc8949.html#section-3)
和[确定性编码规则](https://www.rfc-editor.org/rfc/rfc8949.html#section-4.2.1)，
使同一组字段只有一种合法字节表示。下面的字节用十六进制书写，空格只用于
分隔。格式 1 的片段只用三种表示。

- 对象用映射，每个字段写成一对编号和值。映射头 `A2` 表示两对，`A4` 表示四对。
  嵌套对象整体算一个值。每层的编号都是无符号整数，在本层内严格递增。
  必须按原始字节顺序检查，先排序或去重会掩盖错误。
  [内存列表](#action-envelope-read-request)仍允许乱序。
- 编号、整数值和字段数量都用各自类型的最短编码。多字节整数高位在前。
  下表列出无符号整数的全部宽度。负数、浮点数和带标签的大整数均拒绝。
- 布尔值只接受 `F4`（假）和 `F5`（真）。整数 `00` 和 `01` 不可代替布尔值。

| 十进制取值 | 编码 | 下界字节 | 上界字节 |
| --- | --- | --- | --- |
| 0～23 | 值直接写入一个字节 | `00` | `17` |
| 24～255 | `18` 后接 1 字节 | `18 18` | `18 FF` |
| 256～65535 | `19` 后接 2 字节 | `19 01 00` | `19 FF FF` |
| 65536～4294967295 | `1A` 后接 4 字节 | `1A 00 01 00 00` | `1A FF FF FF FF` |
| 4294967296～18446744073709551615 | `1B` 后接 8 字节 | `1B 00 00 00 01 00 00 00 00` | `1B FF FF FF FF FF FF FF FF` |

**跟着请求 41 逐字段核对**

第一行声明调用 App，第二行声明由平台执行。两行分别用于独立测试，
不得将它们作为同一设备上的两次不同请求提交。

```text
A2 01 01 02 A4 01 18 29 03 01 04 A2 01 00 02 00 05 F4
A2 01 01 02 A4 01 18 29 03 02 04 A2 01 07 02 00 05 F5
```

下表按第一行从 0 开始标出字节位置。区间含两端。对象行只列编号和
映射头，子字段紧随其后。第二行仅改动位置 9、13、17。

| 位置 | 字节 | 编号路径与字段 | 来源、用途和核对要点 |
| --- | --- | --- | --- |
| 0 | `A2` | 片段外层 | 本例取封装中的两个字段。`A2` 的 2 表示字段数量，版本值在位置 2 |
| 1～2 | `01 01` | `1` 版本 `schema_version` | 发送方按封装格式填写。前一个 `01` 是编号，后一个表示用格式 1 解释整段请求。操作接口的版本另由宿主核对 |
| 3～4 | `02 A4` | `2` 请求 `request` | 封装方把调用方的四个请求字段放在同一对象中。请求沿用外层版本，尚无目标绑定和授权证明 |
| 5～7 | `01 18 29` | `2/1` 请求号 `request_id` | 来自原请求。十六进制 `29` 是十进制 41，前面的 `18` 表示值占一个后续字节。非零请求号在执行设备内唯一，用于关联回执。解码无法证明唯一性 |
| 8～9 | `03 01` | `2/3` 执行入口 `target_kind` | 调用方声明谁接手。第一行的 1 指 App，第二行的 2 指平台，3 指系统管理服务。跳过禁用编号 `2/2`。宿主还须按注册信息核对实际入口 |
| 10～11 | `04 A2` | `2/4` 截止时间 `deadline` | 调用方给出一个时点。未指定期限时也要写出下面两个零，否则无法区分“明确未指定”和“传输缺失” |
| 12～13 | `01 00` | `2/4/1` 时钟域 `clock_id` | 请求引用由[可信装配](common.md#5-时间与时基)定义的时钟域。第一行的 0 只可搭配零刻度。第二行引用域 7，仍需核实该域的起点、单位和有效性 |
| 14～15 | `02 00` | `2/4/2` 刻度 `ticks` | 来自截止时点，按所引时钟域计数。两行都写 0。第一行没有指定期限，第二行指定域 7 的零刻度。不能把刻度当作剩余毫秒数 |
| 16～17 | `05 F4` | `2/5` 幂等声明 `idempotent` | 调用方声明重复执行是否保证不增加效果。第一行 `F4` 明确表示不保证，第二行 `F5` 声明幂等。重试还须核实[适配器的实现和绑定条件](#9-失败取消幂等与恢复) |

**检查顺序和返回值**

1. 先核对片段外层的 `A2 01 <版本值> 02`。版本值须为最短编码的非零
   64 位无符号整数。核对第二个编号后才能确认版本唯一。外层字段数量、
   编号或版本值错误，或此前发生截断，均返回 `ENTELEA_E_INVALID`。
2. 用完整版本值判断是否支持。除 1 外均返回 `ENTELEA_E_UNSUPPORTED`，
   停止读取，不套用格式 1 的请求规则。该结果不保证余下字节完整或合法。
3. 对格式 1，按上表逐层核对类型、字段数量、编号和每个值，收窄前执行
   [字段约束](#action-envelope-fields)。恰好读完一段才返回 `ENTELEA_OK`。
   缺失、重复、乱序、禁用或未知字段、非法值、截断及尾随字节均返回
   `ENTELEA_E_INVALID`。所有失败路径保持输出原值。

格式 1 的最短片段为 17 字节，例如把第一行的 `18 29` 换成 `01`。
请求号、时钟域、刻度分别取各自最大值时，较最短片段多 8、4、8 字节，
共 37 字节。此范围只适用于格式 1 的这两个外层字段。

**固定反例**

每项都从第一行单独改动。替换位置按原行计算。表中未单独注明返回值的
反例均应返回 `ENTELEA_E_INVALID`。正例和反例都不得改动输入。

| 替换位置 | 替换后的字节或操作 | 核对点 |
| --- | --- | --- |
| 2 | `02` | `ENTELEA_E_UNSUPPORTED`，唯一版本为 2 |
| 2 | `1B 00 00 00 01 00 00 00 01` | `ENTELEA_E_UNSUPPORTED`，4294967297 的低 32 位恰好为 1 |
| 整段 | `A2 01 02` | 第二个编号还没读到，无法确认版本唯一 |
| 整段 | `A2 01 02 01 02` | 版本 2 出现两次，优先拒绝重复 |
| 整段 | `A2 01 02 02 A0` | `ENTELEA_E_UNSUPPORTED`，版本 2 唯一，不按格式 1 检查后面的空对象 |
| 2 | 分别换成 `00`、`20`、`F5`、`18 01` | 依次为零、负一、布尔真、非最短的 1 |
| 0 | `B8 02` | 外层字段数量 2 使用了过长的编码 |
| 0 和末尾 | 将 `A2` 换成 `BF`，末尾追加 `FF` | 不允许不定长映射 |
| 1 | `18 01` | 编号 1 使用了过长的编码 |
| 4～7 | `A5 01 18 29 02 01` | 保留合法入口，同时插入禁用字段 `2/2` |
| 5～9 | `03 01 01 18 29` | 两个字段值合法，但请求号排在入口之后 |
| 6～7 | `19 00 29` | 用两字节载荷表示 41，违反最短编码 |
| 9 | `1B 00 00 00 01 00 00 00 01` | 入口超宽，截断后会误认成 App |
| 12～15 | `01 00 01 00` | 时钟域重复，刻度缺失 |
| 15 | `01` | 非零刻度缺少时钟域 |
| 17 | 分别换成 `00`、`01` | 不能用整数冒充布尔值 |
| 整段 | 分别只保留前 0～17 字节 | 每一种截断都拒绝，包括只读到请求号的 `18` |
| 末尾 | 追加 `00` | 已读完整个对象，仍有一个多余字节 |

<a id="action-envelope-prefix"></a>
#### 4.2.4 从字节前缀识别格式版本

[`entelea_action_envelope_read_prefix(data, size, request_offset)`](../../framework/action-broker/include/entelea/action_envelope.h)
只执行[上一节](#action-envelope-bytes)检查顺序中的前两步。`data` 从片段的
映射头开始，调用期间须保持 `size` 个字节稳定可读。函数只读借用输入，
`request_offset` 指向独立的可写 `size_t`。失败时保留原偏移。

| 输入字节 | 前缀检查结果 | 依据 |
| --- | --- | --- |
| `A2 01 01 02` | `ENTELEA_OK`，写入 4 | 偏移从 0 开始计字节。此时等于输入长度，还不能读取请求值 |
| `A2 01 01 02 FF` | `ENTELEA_OK`，写入 4 | 请求值损坏，须由后续请求解码拒绝 |
| `A2 01 02 01 02` | `ENTELEA_E_INVALID` | 第二个编号仍是 1，版本重复 |
| `A2 01 02 02 A0` | `ENTELEA_E_UNSUPPORTED` | 版本 2 唯一，停止读取，不解释随后的空对象 |

空指针、前缀截断、映射头或编号错误、版本为零、类型错误及非最短编码
均返回 `ENTELEA_E_INVALID`。对两个请求 41 的正例，偏移 4 指向 `A4`。
完整片段仍须执行第三步，包括拒绝请求截断和尾随字节。前缀通过不授予执行资格。

<a id="action-envelope-request-id"></a>
#### 4.2.5 从字节片段读取请求号

[`entelea_action_envelope_read_request_id(data, size, request_id, next_offset)`](../../framework/action-broker/include/entelea/action_envelope.h)
从片段开头读取。调用期间只读借用 `size` 个字节。两个输出各用独立存储，
均不得与输入重叠。先[核对版本前缀](#action-envelope-prefix)，再检查
`A4`（请求声明四个字段）和 `01`（请求内第一个字段为请求号）。

以 [请求 41](#action-envelope-bytes) 为例，读到 `A2 01 01 02 A4 01 18 29`
即可返回 `ENTELEA_OK`。`18 29` 占两个字节，写入的 `uint64_t` 请求号为 41，
`size_t` 偏移为 8，从片段开头计算。偏移可以等于 `size`。后续字段即使
缺失或重复，也须由后续解码检查。此处不确认设备内的唯一性，不受理请求。

空指针返回 `ENTELEA_E_INVALID`。前缀检查失败时原样返回其错误码，
遇到不支持的版本就停止。格式 1 下，从请求映射头到请求号的任何截断、
错误的映射头或编号、零请求号、错误类型、非最短编码均返回
`ENTELEA_E_INVALID`。失败时两个输出都保持原值。

<a id="action-envelope-target-kind"></a>
#### 4.2.6 接续请求号读取执行入口

[`entelea_action_envelope_read_target_kind(data, size, target_kind, offset)`](../../framework/action-broker/include/entelea/action_envelope.h)
使用[读取请求号](#action-envelope-request-id)成功后得到的偏移。解码方传入
同一只读片段和总长度，两次调用之间保持字节不变。偏移从片段开头计算，
由解码方传递，不能从消息中另取一个位置。本步不回头验证偏移的来源。

以[请求 41](#action-envelope-bytes) 为例，初始偏移 8 指向 `03 01`。
`03` 是请求内的字段编号，`01` 声明调用 App。按[入口映射](#target-kind)
用完整整数核对 1、2、3 后才写入 `uint32_t`。本例写入 1，将 `size_t`
偏移更新为 10 并返回 `ENTELEA_OK`。偏移可以等于片段长度。

两个输出各用独立存储，均不得与输入重叠。空指针、偏移到达或超过末尾、
截断、编号错误、类型错误、非最短编码或非法入口均返回 `ENTELEA_E_INVALID`，
保留入口和偏移。若当前位置为 `02 01 03 01`，遇到禁用编号 `02` 立即拒绝。
本步只读取声明，不检查其余字段、实际注册入口或权限。

<a id="action-envelope-deadline"></a>
#### 4.2.7 接续执行入口读取截止时间

[`entelea_action_envelope_read_deadline(data, size, deadline, offset)`](../../framework/action-broker/include/entelea/action_envelope.h)
接收[读取执行入口](#action-envelope-target-kind)成功后的偏移。调用方传入
同一只读片段和总长度，两次读取之间保持字节不变。偏移从片段开头计算。
时点和偏移各用独立的可写存储，均不得与输入重叠。

字段 `04` 必须给出一个含两项的映射 `A2`。先读 `01` 指定的 32 位时钟域，
再读 `02` 指定的 64 位刻度。两个整数都使用最短编码，时钟域在收窄前检查范围。
对[请求 41 的两个样例](#action-envelope-bytes)，偏移均从 10 推进到 16。

| 截止时间字节 | 输出 `{ clock_id, ticks }` | 含义 |
| --- | --- | --- |
| `04 A2 01 00 02 00` | `{ 0, 0 }` | 请求未指定期限，两个零都必须显式给出 |
| `04 A2 01 07 02 00` | `{ 7, 0 }` | 请求指定时钟域 7 的零刻度，刻度单位和起点由可信装配确定 |

两个字段都符合[时点表示](common.md#51-最小时间表示合同)后，写入完整时点和
刻度值之后的偏移，返回 `ENTELEA_OK`。偏移可以等于片段长度。空指针、越界、
截断、映射头或编号错误、类型错误、非最短编码、时钟域超宽及非零刻度缺少
时钟域均返回 `ENTELEA_E_INVALID`，时点和偏移都保持原值。本步不读取时钟、
核实可信时基、判断是否过期或解码后续幂等声明。

<a id="action-envelope-idempotent"></a>
#### 4.2.8 接续截止时间读取幂等声明

[`entelea_action_envelope_read_idempotent(data, size, idempotent, offset)`](../../framework/action-broker/include/entelea/action_envelope.h)
接收[读取截止时间](#action-envelope-deadline)成功后的偏移。调用方传入同一
只读片段和总长度，两次读取之间保持字节不变。偏移从片段开头计算。
布尔值和偏移各用独立的可写存储，均不得与输入重叠。

截止时间的内层映射到此结束，接下来必须是请求的 `05` 号字段。它记录调用方
对重复执行同一操作的声明。[请求 41 的两个样例](#action-envelope-bytes)
都从偏移 16 读到 18。

| 字节 | 输出 | 含义 |
| --- | --- | --- |
| `05 F4` | `false` | 调用方不保证重复执行不会增加效果 |
| `05 F5` | `true` | 调用方声明重复执行不会增加效果。重试前仍须核实[适配器的实现和幂等键的绑定条件](#9-失败取消幂等与恢复) |

成功时写入布尔值，把偏移推进两个字节并返回 `ENTELEA_OK`。空指针、偏移
越界、缺少编号或值、编号错误、布尔编码错误均返回 `ENTELEA_E_INVALID`，
两个输出保持原值。整数 `00` 和 `01` 也属于错误编码。

本步只读当前位置的两个字节。即使后面还有数据，成功时也停在布尔值之后。
整段解码时还须确认偏移等于片段长度。本步不决定是否重试，也不受理请求。

<a id="action-envelope-decode-request"></a>
#### 4.2.9 解码版本与请求片段

[`entelea_action_envelope_decode_request(data, size, out)`](../../framework/action-broker/include/entelea/action_envelope.h)
一次读取[§4.2.3 的整个片段](#action-envelope-bytes)。`data` 从外层映射头
开始，`size` 是连续可读的总字节数。输入在调用期间只读且保持不变，返回后
不保留引用。`out` 指向调用方独立提供的请求对象，不能与输入重叠。

1. 先检查输出指针，再从[请求号读取](#action-envelope-request-id)进入。
   该步骤先核对版本前缀。确认唯一且合法的版本不受支持时，立即返回
   `ENTELEA_E_UNSUPPORTED`，不按格式 1 的 17～37 字节范围筛选输入。
2. 用同一片段和上一步的偏移依次读取执行入口、截止时间和幂等声明。
   各字段暂存到局部请求中。调用方无需维护偏移。
3. 最终偏移必须等于 `size`。与[逻辑字段读取](#action-envelope-read-request)
   共用[请求校验](#41-动作请求的表示与校验)，通过后才把整个请求写入
   `*out` 并返回 `ENTELEA_OK`。空指针、格式错误、截断和尾随数据均返回
   `ENTELEA_E_INVALID`。所有失败路径保持原请求不变。

例如，请求 41 的第一条样例以 `05 F4` 结束。若再追加 `00`，单独读取
[幂等声明](#action-envelope-idempotent)仍成功并停在偏移 18，但整段有
19 字节，解码必须失败。版本仅用于解释字节，输出请求仍只有四个字段。
此片段缺少操作绑定、参数和授权依据，不能据此受理或派发。

<a id="read-only-envelope"></a>
#### 4.2.10 完整只读调用

[第 4.2.9 节](#action-envelope-decode-request) 的 `A2` 片段只用于单独核对请求。
本机滑动观察员使用独立入口
[`entelea_action_envelope_decode(data, size, out)`](../../framework/action-broker/include/entelea/action_envelope.h)。
它只接受 `B0` 开头的十六项确定性 CBOR 映射。版本和请求沿用原编号。
所有键必须出现一次，按 1 至 16 递增。数组长度和位置固定，禁止尾随数据。
数字采用[最短无符号表示](#action-envelope-bytes)，除注明外为正的 64 位整数。
下表的偏移仅适用于所列样例，从零计数，指向键。方括号表示定长数组。

| 键 | 偏移 | 值及样例 | 约束和用途 |
| --- | --- | --- | --- |
| 1 | 1 | `1` | 消息格式版本。操作升级不能改变它的解释 |
| 2 | 3 | [请求](#action-envelope-fields) 41，入口 1，时钟 7、截止刻度 20，`true` | 只接受 App 操作。保留缺省截止时间规则和两个布尔值。幂等声明不授予重试权 |
| 3 | 18 | `[11, 1]` | 父目标号、来源。1 代表所有者，2 代表本机自主提出。来源不改变权限 |
| 4 | 22 | `[12, 13]` | 当前执行配置和代次，切换后旧申请不得沿用 |
| 5 | 26 | `[31, 14, 认证摘要]` | 主体号、凭据号和认证上下文声明。宿主独立解析实际通道 |
| 6 | 65 | `[4294967303, 41, 51, 52, 53, 54, 2, 61, 63]` | 设备、App、管理服务代次、实例槽、实例代际、操作、非零 32 位接口版本、输入和输出语义。实例更新须重新绑定 |
| 7 | 91 | 范围摘要 | 绑定本轮授权范围，权限仍需逐项核实 |
| 8 | 126 | 16 字节参数 | 两个大端 64 位非零引用，依次为对象 71 和已有触觉窗口 72。宿主确认归属 |
| 9 | 144 | 参数摘要 | 仅覆盖键 8 的 16 字节内容，不含字节串头 |
| 10 | 179 | `[[1,1,72,73],[2,2,100,74]]` | 每项依次为资源、访问方式、限制和版本。必须只读窗口 72 并申请使用 100 微秒计算，分别核对版本 73、74 |
| 11 | 195 | `[100,4096]` | CPU 微秒数与工作内存字节数。计算申请与此处必须相等，不能只核对其中一维 |
| 12 | 202 | `[1,1]` | 只读风险和预期影响类别。回执效果另记，不能据此宣称成功 |
| 13 | 206 | `88` | 本设备内去重键，与请求号双向绑定 |
| 14 | 209 | `[91,92,0]` | 审批号和许可号必须一起核实。零号表示没有依据，合同检查拒绝。工作单不适用，必须显式填零 |
| 15 | 216 | `0` | 没有物理回读窗口，保留必填项，不能省略 |
| 16 | 218 | `1` | 取消只针对这次调用，不能据此停止常驻 App |

三个摘要均为 32 字节 SHA-256，字节串头为 `58 20`。参数的字节串头为 `50`。
样例的认证摘要和范围摘要分别取 ASCII 串 `offline-private-channel-31` 和
`offline-read-scope-37` 的摘要，不含换行和结束符。它们仅供离线对照。
以下[固定样例](../../tests/support/admission_vector.h)共 220 字节，完整调用的摘要为
`41cd942da8f40bd9ffaf12896c74c6098caec36e7beafaa97a8c1fdf167319f9`。

```text
B0 01 01 02 A4 01 18 29 03 01 04 A2 01 07 02 14
05 F5 03 82 0B 01 04 82 0C 0D 05 83 18 1F 0E 58
20 A9 C8 6C 34 28 A8 93 26 48 DA 6B FC 15 D6 CD
58 84 67 1F 9D 60 2B CE A0 D9 1D F1 B3 B8 53 2A
75 06 89 1B 00 00 00 01 00 00 00 07 18 29 18 33
18 34 18 35 18 36 02 18 3D 18 3F 07 58 20 8D 02
CD 0E F7 CA 96 B3 74 43 24 BF F2 BD B0 3D 32 88
F3 9E B9 B2 9C 48 4E D2 19 FF AF 1E 05 09 08 50
00 00 00 00 00 00 00 47 00 00 00 00 00 00 00 48
09 58 20 0A DC 4B 8E BC DB 5F 4B 21 5A 81 DB F7
AA 5F 3C 1A DC 55 B6 21 2E 18 37 08 5B D0 CB A7
4E F8 04 0A 82 84 01 01 18 48 18 49 84 02 02 18
64 18 4A 0B 82 18 64 19 10 00 0C 82 01 01 0D 18
58 0E 83 18 5B 18 5C 00 0F 00 10 01
```

1. [解码](../../framework/action-broker/src/action_call.c)先检查空指针和 640 字节总上限，
   超限返回 `E_RANGE`。读到 `B0 01 <正整数版本> 02` 后，未知版本立即返回
   `E_UNSUPPORTED`。其余结构、类型、范围、字段组合或长度错误返回 `E_INVALID`。
   仅成功后写出独立值副本。请求体与 M1 共用同一读取实现。
2. `entelea_action_envelope_validate(envelope, requirements)` 也适用于内存对象。
   复核应用和操作版本、实例、资源、语义、摘要与对象归属。未知操作或版本返回
   `E_UNSUPPORTED`，实例或资源版本变化返回 `E_STALE`，语义错配返回 `E_INVALID`，
   无摘要服务返回 `E_UNAVAILABLE`，参数摘要不符返回 `E_INVALID_SIG`。
   设备、对象或窗口越权及缺少审批或许可返回 `E_PERM`。
3. [规范编码](../../framework/action-broker/src/call_encode.c)用于比对重投、核对整份
   审批及写入账本。按字段写出，不保存结构体填充或指针。
   上述读取和检查不创建回执。[受理流程](../integration/broker-admission.md#flow)
   另行核实实际身份、授权、可用额度及提交点。

<a id="receipt-source"></a>
### 4.3 回执来源

[`source_id`](../terminology.md#term-source) 回答“哪个 Broker 负责这份回执”。
逻辑 Broker 是持续维护这份回执的服务。经核实接续同一账本的进程可以更换，
已受理请求的归属保持不变。

以[夹爪放杯](../../README.md#action-trace)为例，父调用 `P41` 和输出子动作
`I42` 由同一个 Broker 受理时，两份回执的来源相同，请求标识不同。
驱动报告提交，传感器报告承重，各自的来源分别保留在
[证据链](observability.md#一条可复核的证据链)中。
回执由 Broker 结算，通信 App 转发或迟到回读都不能改变归属。

**编号与登记**

- `source_id` 是执行设备内唯一的非零 `uint64_t`。可信宿主为每个逻辑
  Broker 分配编号，持久保存编号与账本的绑定。退役编号不再分配。
  编号耗尽时按[标识规则](common.md#4-标识版本与-revision)返回
  `ENTELEA_E_RANGE`，不回绕。
- 解码方在转换前检查原值能否无损表示为 `uint64_t`。已解码字段只需
  检查非零，`UINT64_MAX` 也合法。数值合法不能证明来源已登记。
  受理时，Broker 从宿主的可信登记中取得自己的编号，写入首条回执。
- 重启后核实原登记与账本，恢复同一个逻辑 Broker 时沿用原号。新的逻辑
  Broker 使用新号。无法核实原绑定时不得接管旧回执，按
  [账本恢复规则](#61-持久化与调度边界)处理。
- 跨设备比较时，同时核对经验证的执行设备身份与 `source_id`。例如设备
  A 和 B 都能登记 7 号 Broker，两者维护的回执须分开处理。设备身份来自
  [可信上下文](communication.md#消息与信任)，不得用转发方的身份代替。

**归属与重放**

1. 更新前先核对可信主体、当前实例代际、写入资格和来源登记。
   即使编号与账本一致，也不能据此取得
   [`principal`](../terminology.md#term-principal)、capability 或回执写入权。
2. 在已核实的执行设备内按 `request_id` 查找原回执，再将更新来源与
   受理时固定的 `source_id` 比较。若更新来自另一个已登记的 Broker，
   即使状态、结果码和效果都一样，也返回 `ENTELEA_E_CONFLICT`。
   保留原回执和调用方输出，不另建记录。
3. 来源一致后，按[状态机](#6-receipt-状态机)检查重放或迁移。
   重复同一更新不再次派发动作。跨设备的同号请求各自独立。

字段编号、字节序和序列化由消息或账本格式另行规定。

### 4.4 已解码回执的表示与校验

[`struct entelea_action_receipt`](../../framework/action-broker/include/entelea/action_receipt.h)
按 §4 的顺序保存五个字段。`request_id`、`source_id` 使用 `uint64_t`，
`state`、`effect` 使用 `uint32_t`，`result` 使用 Common 的 `entelea_result_t`。

`entelea_action_receipt_validate(const struct entelea_action_receipt *receipt)`
只在调用期间借用回执，所有路径都保持输入不变。空指针、任一标识为零或
三个字段的组合非法时返回 `ENTELEA_E_INVALID`，其余情况返回 `ENTELEA_OK`。
例如 `FAILED / ENTELEA_E_IO / UNKNOWN` 搭配两个非零标识时，校验通过，
回执仍记录动作失败。来源登记、更新资格和迁移前态须另行核对。

### 4.5 初始回执构造

Broker 完成[准入检查](#5-受理顺序)、去重与[来源核验](#receipt-source)后，
为新请求调用 [`entelea_action_receipt_init()`](../../framework/action-broker/include/entelea/action_receipt.h)。
前两个参数依次为原请求的 `uint64_t request_id` 和负责结算的 Broker 的
`uint64_t source_id`。调用方通过 `struct entelea_action_receipt *out`
提供一个可写对象，函数返回后不保留引用。

输出指针为空或任一标识为零时返回 `ENTELEA_E_INVALID`，已有输出保持不变。
成功时原样写入两个标识，初值固定为 `ACCEPTED / ENTELEA_PENDING / NONE`。
返回的 `ENTELEA_OK` 只说明内存构造成功。不得用此函数重置已有回执。
对外确认受理仍须满足[持久化条件](#61-持久化与调度边界)。

## 5. 受理顺序

每次请求按固定顺序执行，任一步失败不得创建有效运行任务：

1. 限制输入大小并解码 schema/version；必须拒绝截断、重复控制字段和
   unknown version。
2. 核对[执行入口和操作绑定](#target-kind)、`request_id`、目标设备、[deadline](../terminology.md#term-deadline)
   时基、[idempotency key](../terminology.md#term-idempotency)、parent goal、
   goal origin、execution profile 和 profile epoch。
3. 只从可信 IPC 或可信 [host](../terminology.md#term-host) 上下文取得
   `principal`；网络 sender 不得替代本地主体。
4. 从可信操作合同、实际目标和参数核对所需资源，漏报必需资源时拒绝。
   将每项资源申请与本机 manifest、policy、运行时
   [scope](../terminology.md#term-scope) 及期望
   [revision](../terminology.md#term-revision) 逐项求交，再生成只在本机
   可信 IPC 内使用的 capability 授权。对 App 管理请求，按可信部署策略
   核对实际目标。[受保护系统 App](../terminology.md#term-protected-system-app)
   是个体无权自行停用或替换的系统应用。必需的策略依据不明，或受保护的
   变更缺少[独立维护授权](app-manager.md#protected-system-app)时，拒绝该变更。
   独立停止、撤权和故障隔离不受此限制。
5. 按实际操作预留 CPU、内存、进程、网络、模型、输出、工作区和制造工作单元等资源额度，不得超卖。
6. 核对风险级、approval policy 与
   [`permit`](../terminology.md#term-permit)。若 Experiment Profile 已预批准
   可自动执行的范围，允许 Broker 从有效 envelope 派生本次受限准入；
   envelope 必须绑定设备/目标/区域/参数上限、budget、数量/能量和有效期。
   人工或独立确认仍绑定参数 digest、目标、budget 和作用时段，不得被模型替代。
7. 解析 Adapter；不存在时返回 `ENTELEA_E_UNSUPPORTED`，不能退到 shell
   或泛化 I/O。
8. 对有物理效果的动作按操作合同建立观察窗口，预填安全约束，按 §8 核对预测要求。
9. 登记 `ACCEPTED`；对可能有副作用的请求必须按 §6.1 持久化后
   才对外确认受理。
10. 写入 [audit](../terminology.md#term-audit)；审计后端失败必须按模块
    合同降级或拒绝，不能伪造写入。audit 和
    [telemetry](../terminology.md#term-telemetry) 都不替代
    [Receipt ledger](../terminology.md#term-receipt-ledger)。

<a id="bounded-operation"></a>
### 5.1 单次派发与持续执行

一次调度许可只能消费一次。默认按单次操作准入。只有操作合同明确允许持续执行，
且能验证每项输入、期限、累计用量、正常结束条件和停止方法时，才允许在同一
请求下持续工作。例如向指定组发布一段温度数据，或执行一段已批准的设备程序。
每个独立指令、付费任务或新子调用仍须单独准入。

1. **定范围。** Broker 按 §5 核准主体与实例代际、操作版本、目标、用途、
   数据来源、资源和访问方式，绑定委托链、策略与撤销版本、可信期限、总额度
   及适用许可。每项访问必须完整匹配各级允许的组合，拒绝项优先。
   允许向甲发温度、向乙发电量，不能拼成向甲发电量。
2. **交接。** 按 [§6.1](#61-持久化与调度边界) 持久化并派发。由可信执行端
   持有绑定本次请求的本地授权，App 不能导出、转移或续期。通道就绪、进度、
   已提交数量按执行证据记录。整个持续操作共用一份回执，运行期间保持
   `RUNNING / ENTELEA_PENDING / NONE`，不能据此推断从未提交。
3. **逐项检查。** 在实际交付或提交边界核对当前绑定、来源、内容、期限与额度。
   撤权、额度扣减与实际提交必须能判定先后。可以本地检查，
   不必逐项往返 Broker。无法证明版本仍有效、时钟失效或额度不足时停止新提交。
   多个执行端共用总额度时须统一扣减或事先分配互不重叠的份额。
4. **结束。** 正常结束按约定结果和独立证据结算。取消、撤权或故障先关闭
   新提交，再按 [§6](#6-receipt-状态机) 和 [§9](#9-失败取消幂等与恢复)
   停止、结算与清理。部分已提交而整项失败时，回执记 `FAILED / UNKNOWN`，
   逐项保留已确认和未明的证据。从 `RUNNING` 取消仍记 `CANCELLED / UNKNOWN`。
   重启后旧授权失效，先对账在途工作和用量，续开需新请求。
   普通操作的限额不得阻塞独立停止。

设计参考 [NIST 的属性访问控制](https://csrc.nist.gov/pubs/sp/800/162/upd2/final)
与[策略执行点](https://csrc.nist.gov/glossary/term/policy_enforcement_point)。
[RFC 9396 §2.2](https://www.rfc-editor.org/rfc/rfc9396.html#section-2.2)
说明多值字段组合会产生哪些权限。这里按完整条件分别核对，不引入 OAuth 依赖。

## 6. Receipt 状态机

只有通过受理检查并建立有效
[Receipt](../terminology.md#term-receipt) 的请求才进入本状态机。受理前
拒绝不创建有效 Receipt；Broker 同步返回对应 `entelea_result_t`，必要时只
写拒绝 audit。状态机建立时固定 `request_id` 与
[`source_id`](#receipt-source)。同一请求后续不得换绑参数或来源。

五个 Receipt 状态定义如下：

1. `ACCEPTED`：Broker 已通过 [identity](../terminology.md#term-identity)
   （可信身份）、目标、schema、budget、policy 和
   资源预留检查，并建立请求记录，但尚未签发执行权。对可能有
   副作用的请求还要求先持久化该状态，才可以对外确认受理。此状态的
   `result=ENTELEA_PENDING`、`effect=NONE`。
2. `RUNNING`：Broker 已复查资格、时限和撤销状态，并将请求交入调度边界。
   该状态不证明 Adapter 已开始执行，也不证明已有副作用。此状态的
   `result=ENTELEA_PENDING`、`effect=NONE`。
3. `SUCCEEDED`：executor 已给出 Action 成功结果。`result=ENTELEA_OK`；
   `effect=NONE` 表示合同证明没有外部效果，`effect=CONFIRMED` 表示独立
   契约或真实反馈已经确认效果。
4. `FAILED`：进入 `RUNNING` 后 Action 未能成功终结。`result` 必须是终态
   Action 错误码，不得使用 `ENTELEA_E_CANCELLED`、`ENTELEA_E_STATE` 或
   `ENTELEA_E_CONFLICT`。`effect=NONE` 只在能证明未提交或合同证明无副作用
   时使用；submission point 或效果不明时使用 `effect=UNKNOWN`。
5. `CANCELLED`：原动作按取消结算，固定使用 `result=ENTELEA_E_CANCELLED`。
   发出取消请求不等于原动作已取消。只有从 `ACCEPTED` 直接取消才记
   `effect=NONE`。从 `RUNNING` 取消一律记 `effect=UNKNOWN`，即使独立证据
   已证明命令尚未提交。取消不会撤销已发生的效果，迟到 readback 只能作为
   关联 evidence 追加。

只有下列迁移合法：

```text
受理前拒绝 ----> 无 Receipt，同步返回终态错误码

ACCEPTED ------> RUNNING ------> SUCCEEDED
    |               |              (ENTELEA_OK, NONE|CONFIRMED)
    |               +------------> FAILED
    |               |              (Action error, NONE|UNKNOWN)
    |               +------------> CANCELLED
    |                              (ENTELEA_E_CANCELLED, UNKNOWN)
    +----------------------------> CANCELLED
                                   (ENTELEA_E_CANCELLED, NONE)
```

`ACCEPTED` 不可直接变为 `SUCCEEDED` 或 `FAILED`。进入 `RUNNING` 后才可能
执行成功或失败。[terminal state](../terminology.md#term-terminal-state)
（终态）不可迁移到其他终态或回退到非终态。非法迁移返回
`ENTELEA_E_STATE`，并必须保持原 Receipt 与调用方输出对象不变。
对同一请求，先按[归属规则](#receipt-source)核对来源。重复提交当前状态时，
结果码和效果都与原记录相同才按幂等重放处理，否则返回 `ENTELEA_E_CONFLICT`。

<a id="receipt-transition"></a>
[`entelea_receipt_transition_is_valid()`](../../framework/action-broker/include/entelea/action_receipt.h)
按值接收四个 `int64_t` 参数，依次为前态、目标状态、目标结果码和目标效果。
仅当目标[字段组合](#4-公共与扩展数据类型)合法且上图允许直接迁移时返回
`true`。未知值、跳步、终态回退和同状态都返回 `false`。函数不写回执。
同状态更新还须单独判断[重放或冲突](#receipt-update-check)，不能直接把
`false` 映射为 `ENTELEA_E_STATE`。

非零截止时间必须携带有效时基；无截止时间采用全零表示。`UNKNOWN` 是
`effect` 的取值，不是 Receipt `state`，也不表示可重试。`PENDING` 是
`result` 的取值，不是 Receipt `state`。`UNKNOWN` 只随 `FAILED` 或从
`RUNNING` 迁移来的 `CANCELLED` 出现。

用原回执的迁移前态校验取消更新，不用实际提交点选择取消的 `effect`。
提交和停止证据仍须独立留存，供停止、回读和对账使用。派发确实失败时，
Broker 按 `FAILED` 的证据规则结算，不能为了记录 `NONE` 而把取消改成失败。

<a id="receipt-update-check"></a>
**回执更新的只读检查**

调用方先按[归属规则](#receipt-source)核实执行设备、身份、来源登记和写入资格。
[`entelea_action_receipt_check_update(current, candidate, is_replay)`](../../framework/action-broker/include/entelea/action_receipt.h)
只读比较原回执和候选回执，按下表从上到下取第一项匹配的结果。两份输入
在调用期间须保持稳定，可以指向同一对象。布尔输出使用独立存储。

| 条件 | 调用结果 | `*is_replay` |
| --- | --- | --- |
| 任一指针为空、任一回执[字段非法](#44-已解码回执的表示与校验)或请求号不同 | `ENTELEA_E_INVALID` | 不写 |
| 同一请求更换来源 | `ENTELEA_E_CONFLICT` | 不写 |
| 五个字段全部相同，包括重复报告终态 | `ENTELEA_OK` | `true` |
| 状态相同但结果码或效果不同 | `ENTELEA_E_CONFLICT` | 不写 |
| 状态不同且允许[一步迁移](#receipt-transition) | `ENTELEA_OK` | `false` |
| 其余状态变化 | `ENTELEA_E_STATE` | 不写 |

例如，同一来源重复报告相同的 `FAILED` 回执时，检查返回 `ENTELEA_OK`，
动作仍然失败。重放只确认已记录的内容。此检查不核对执行证据、不写回执、
不派发动作。

<a id="receipt-apply-update"></a>
**在内存中更新回执**

[`entelea_action_receipt_apply_update(current, candidate, is_replay)`](../../framework/action-broker/include/entelea/action_receipt.h)
先执行[只读检查](#receipt-update-check)，沿用上表的返回值、错误优先级和
重放标志。只有合法迁移会把候选的 `state`、`result` 和 `effect` 写入
`current`，保留原请求号和来源号。原样重报不改回执。失败时两份回执和
输出标志都保持原值。两个回执指针可以指向同一对象，合法时按重放处理。

调用方负责核实执行证据，并在检查到写入结束期间独占原回执、保持候选
回执稳定。布尔输出须独立存放。函数不加锁，内存更新成功不代表账本已
持久化。派发和通知仍须遵守[持久化与调度边界](#61-持久化与调度边界)。

### 6.1 持久化与调度边界

1. 对可能产生副作用的请求，先预留调度、Receipt 和必要 evidence 容量；
   持久化 `ACCEPTED` 后才确认受理。
2. 调度前必须复查资格、撤销和时限。持久化 `RUNNING` 后才交出执行权；
   该状态只表示已进入调度边界，不证明 executor 已开始。实际 submission
   evidence 由 Adapter 或 gateway 另行记录。
3. 持久化终态后才通知调用者并确认消费结果槽。终态通知可以合并或补拉；
   [Receipt ledger](../terminology.md#term-receipt-ledger) 记录不得被普通
   [telemetry](../terminology.md#term-telemetry) 淘汰。
4. 重启时先校验账本，再按请求核对执行证据和[资源预留](#91-执行额度与清理)。
   已持久化的可信终态保持不变。确认仍为 `ACCEPTED` 且上述顺序能证明
   未交付时，可以直接取消，记 `effect=NONE`。从 `RUNNING` 取消仍记
   `effect=UNKNOWN`。按失败结算时，只有可信证据证明未提交或无副作用才可记
   `FAILED / effect=NONE`；可能已提交且效果不明时记 `effect=UNKNOWN`。
5. 账本损坏、记录冲突、写入失败或提交证据不明时，必须报告故障，关闭新增
   有副作用请求的准入，保留停止、清理和对账责任。无法确定可信前态时不得
   推断迁移，也不得用较早的 `ACCEPTED` 记录证明未交付。不得发布未持久化的
   终态或自动重放效果未知的非幂等请求。独立保护与底层控制不等待
   [journal](../terminology.md#term-journal)。迟到回读按请求 ID 追加为证据。

账本格式、容量和物理介质由实施合同固定；必须用假后端验证持久化失败、
边界崩溃、重复及迟到 evidence。

## 7. 时序、优先级与背压

| 路径 | 执行语义 | 终止条件 |
| --- | --- | --- |
| Fast Loop | 有界异步提交；周期内仅做本地校验和排队，不等待账本、App 或 I/O；持久化后的受理与终态可查询 | 周期 budget、step/call deadline |
| Slow Loop | 异步 Plan/Tool 调度，可以分段等待 | 总 deadline、取消、budget 耗尽 |
| Safety Path | 独立中断、保护线程或硬件互锁 | 安全输出或系统停机 |
| 审计 | 快路径保留最小记录，后台补全。与普通遥测分开预留 | 容量不足或写入失败显式报告，按[证据要求](observability.md#满载与恢复)处理 |

注意力标签不抢占 Safety Path，也不能使长时间排队请求跳过已预留 budget。
[宿主装配](../integration/host-runtime.md)按可信操作和子调用关系预留排队容量。
已有控制票据、执行额度、父级预算与不淘汰的历史索引各自核对。
宿主仅接收已落账的证据进度，未获后端确认时暂停普通派发，保留关权和停止路径。
队列按执行入口和实际资源需求隔离或预留容量，防止
高吞吐 telemetry 饿死回执。
公共状态合同只验证 deadline 的表示，不读取时钟，也不执行过期检查。
Broker 和执行适配器注入时钟：时钟读取失败或时基
回退时，带 deadline 的任务不受理；已运行动作不能仅凭 deadline 猜测
effect，必须显式停止并等待状态。

<a id="request-deadline"></a>
### 7.1 判断单个截止时间

**到达截止刻度即超时。** 例如[最小宿主的任务 A](../testing/minimal-host.md#walkthrough)
截止于刻度 20。在相同的有效时基下，刻度 19 仍可继续检查，20 和 21
均禁止新交接。直接比较时点，避免把不足一纳秒的正差取整为零后误判到期。

[`entelea_action_deadline_check(deadline, deadline_saved, now, now_saved, current)`](../../framework/action-broker/include/entelea/action_request.h)
只检查一项期限。截止时点 `deadline` 和本次读数 `now` 按值传入。
`deadline_saved` 和 `now_saved` 分别是可信宿主为这两个时点保存的原快照，
`current` 是复核两者的当前映射。三份映射只在调用期间只读借用，内容须稳定。
函数不读取时钟、不修改输入，没有输出参数，按以下顺序返回 `entelea_result_t`。

| 条件 | 返回值 |
| --- | --- |
| 截止时钟域为零，截止刻度非零 | `ENTELEA_E_INVALID` |
| 截止时点为 `{0, 0}` | `ENTELEA_OK`，本项无期限，忽略读数和映射 |
| 指定期限，但[时点比较](common.md#instant-compare)失败 | 原样返回 `ENTELEA_E_UNAVAILABLE`、`ENTELEA_E_INVALID` 或 `ENTELEA_E_STALE` |
| 当前时点严格早于期限 | `ENTELEA_OK` |
| 当前时点等于或晚于期限 | `ENTELEA_E_TIMEOUT` |

有明确期限时，宿主先[读取时钟](common.md#clock-read)，连续采样时还须
[检查回退](common.md#timebase-check)。读取失败或发生回退时中止本次判断，
禁止沿用旧读数或改为无期限。即使请求未指定期限，也要另查[上级期限](#delegated-calls)。
单项检查通过不授予执行权。超时也不能证明动作未执行。

## 8. 预测控制、确认与闭环

设备操作按实际效果和操作合同固定观测时窗和确认判据。Broker 另按
[Sensorimotor 的预测用途](sensorimotor.md#prediction)核对适用的
预测引用或缺失原因。只有前者才关联 `prediction_id`、预期范围和不确定性。
必需预测在受理前必须通过校验。即使有获准基线，也须取得符合本次要求
的结果才能受理，否则拒绝。可选预测缺失不妨碍独立确认。Broker 只提交
控制请求。Adapter 与安全控制器提供
实际 submission 和独立 [readback](../terminology.md#term-readback)。
Broker 按 §6 记录 `CONFIRMED`、`NONE` 或 `UNKNOWN` effect。

```text
Admission -> dispatch recheck -> submission gate -> actual command
Independent evidence -> operation criteria -> Broker Receipt
Matching active prediction + feedback -> Sensorimotor prediction error
```

写函数成功不能证明物理效果。要求回读时，缺失、过期或目标不符的读数
都不能支持 `CONFIRMED`。[正式闭环的预测误差](sensorimotor.md#error)
可供 Global Cognitive Workspace 和 Planner 使用，不能自动扩大权限。

规则、模型、外部工具或动作段产生的请求都使用同一准入与结果规则，不增加
“模型成功”或“预测成功”的 Receipt 状态，沿用 §4–§6 的回执语义。

候选预测可以在物理 Action 准入前计算，不能作为执行资格。Broker 准入时
固定请求参数与当前依赖。对已采纳的[认知步骤](ai-core.md#decision-checks)，
可信宿主把依赖的有效性绑定到请求，失效时走现有撤销路径。Broker 在
派发前复查。对[委托的子动作](app-manager.md#delegation)还须核对从根请求到
直接父调用的委托仍有效。Adapter 在实际提交边界核对涵盖这些依据的本地版本、
有效期与撤销状态，不解释模型。失效与提交必须能判定先后，不得只依赖异步取消消息。

- 已失效或无法证明仍有效时，不提交新效果。仅 `ACCEPTED` 的请求按 §6
  取消，已 `RUNNING` 的请求走原停止与终结路径，不回退状态。
- 若已提交或无法判定是否提交，保留证据，按原合同停止、回读和对账。
  不把换版视为回滚效果，不自动重放未知效果的非幂等动作。

Adapter/Safety 记录实际提交的映射、限幅、command digest、generation
及 submission evidence。命令改变时不得沿用原候选预测。必需预测不再
匹配时不得提交该普通命令，不能在原请求下偷换参数。独立保护仍可介入。

确认依据、成功 tolerance 和观察窗口由操作合同固定，不由模型 confidence、
预测区间或 reward 动态重写。gateway 的限幅/干预可能合法保护设备，
但是否达成原 Action 仍按原合同结算。不能因为“安全地做了别的事”就成功。

延续既有快环异步语义：推理与候选比较不占用停止、回读、终态容量，
Broker 不在持锁期间或独立保护路径上等待模型。所有权仍分为领域结果、执行证据和
Broker Receipt。完整关联可以用 Evidence 引用实现，不必扩张回执字段。
迟到预测、旧代际结果和回读只能按各自合同拒绝或关联追加。

## 9. 失败、取消、幂等与恢复

- 只对有独立 evidence 证明未发送的传输错误使用
  `ENTELEA_E_NOT_SENT`；`ENTELEA_E_IO` 或 `ENTELEA_E_TIMEOUT` 不等于
  未执行。
- 只有请求显式 `idempotent=true` 且 Adapter 提供
  [idempotent](../terminology.md#term-idempotency) 实现时才可以重试。
  `effect=UNKNOWN` 的非幂等动作不得自动重试。
- idempotency key 绑定请求主体、目标、操作与版本、参数摘要、授权范围摘要、
  epoch 和安全版本。同键变更任一绑定均拒绝。
- 重启按[持久化与调度边界](#61-持久化与调度边界)恢复。可信前态为
  `RUNNING`、提交点不明时先查询真实状态，不能因查询失败而推断未交付。
- 取消获准后先阻止目标动作继续提交。执行器已接手或交付不明时，通知执行器并等待
  停止证据。停止超时必须记录故障，按停止状态不明处理。取消接口返回不证明
  原动作已停止。原回执按[状态机](#6-receipt-状态机)结算，取消请求不得
  代替[停止 App 实例的授权](app-manager.md#cancel)。
- 分区副本、日志或网络对账不一致时
  [fail-closed](../terminology.md#term-fail-closed)，不选择更宽松状态。

### 9.1 执行额度与清理

Broker 分别记录回执终态和资源占用。撤权、超时或动作终结时必须关闭相应的
执行权限。保留清理责任不延长授权，回执结算也不证明资源已回收。

- 只有证据证明预留未被占用且不会再启用时，才可直接归还。受理失败、
  派发失败或取消本身都不能证明这一点。
- 对已占用的执行资源，只有可信证据证明对应工作已停止、资源已清理，才能
  归还该项额度。已经消耗的输出、模型用量等按实结算，不能因取消而退回。
- 停止、清理或用量不明的部分继续计入占用，重启后也不得重新分配。按请求、
  资源及适用的[实例代际](../terminology.md#term-generation)核对迟到证据。
  同一笔预留只能归还一次，不能改写回执终态或释放新实例的额度。

## 10. 安全与能力边界

- 对端的[普通请求](ai-core.md#普通请求)由本机决定是否采纳。由此产生的动作
  必须经本地 Broker。Zenoh、工具或 App 不能调用内部 Adapter 函数，
  也不能调用 Safety Plane 的执行或停止入口。
- 曾来自模型、peer 或 [Artifact](../terminology.md#term-artifact) 的数据永不
  转换为 `principal`。
- 同地址空间的主体引用只供可信宿主代码使用。App 使用受管隔离进程，
  由宿主从已绑定的通道确定主体。
- [Affect/Drive](../terminology.md#term-affect) 可以影响目标和选择，
  不能授予权限、代替确认、修改审批级或延长物理预算。
- Secret、生产密钥和 workcell 全局令牌不得出现在请求、日志、plan 或
  Global Cognitive Workspace。
- Safety Plane、设备 identity 和显式
  [approval reference](../terminology.md#term-approval-reference) 是只读依赖，
  不是可注册 capability。

## 11. 负向测试

- 按名称核对三种入口及数值，每种覆盖两种幂等声明，拒绝 0、4～9、257、65537 和
  `UINT32_MAX`。分别检查零请求 ID、非法时点、空指针及成功与失败时输入不变。
- 解码拒绝负入口、截断后才落入 1～3 的宽整数、非法布尔、缺失或重复的版本、
  未知版本以及携带旧控制字段的消息。用相同数值分别构造旧字段、混合字段和
  合法请求。另测真实入口错配和不支持的操作版本。受理前拒绝均不建回执、
  不派发，保留原记录。
- 同一入口换操作、实例或用途，交叉组合两份授权，篡改父请求或复用已消费的
  调度许可。用并发写入争抢最后一份额度，核对最多一次提交，计量不重复；
- 模型 prompt injection 构造 `principal`、修改 `scope` 或伪造
  approval reference；
- `OWNER_REQUEST`、`SELF` 或 peer goal origin 被当成优先级或 capability；
- 把[行为映射](../terminology.md#term-behavior-mapping)的触发条件当作执行许可，
  或用受保护身份代替本次操作及 I/O 子请求的判权；
- 个体通过委托调用停用必需的巡检实例，或用旧部署策略派发失效的维护请求。
  对照有独立授权的维护和普通状态查询，均按各自范围判定；
- 只允许本地合成，借下游网络权限外发；伪造父请求、跳过中间层限制或
  在祖先撤权后用未过期的子许可提交。核对违规提交次数为零；
- 两个子请求同时申请最后一份额度，只能有一个预留成功。重启后补交迟到的
  清理证据，不重复归还，也不把父请求失败当作子动作未执行；
- profile_ref/epoch 过期、撤销或目标设备不匹配后仍自动批准；
- 实验 permit envelope 被扩展到 Production Profile、其他设备、区域或
  未声明能量/数量上限；
- 同一 `request_id` 或 idempotency key 使用不同参数、目标、budget 或 epoch；
- Fast Loop 试图直接调用 Safety Plane 的执行/停止入口、[制造工作单元](physical-io.md#work-permit)
  或文件/命令 Adapter；
- [attention metadata](../terminology.md#term-attention-metadata) 或 Affect
  值将设备输出提升到更宽审批窗口或越过阻塞 budget；
- `ACCEPTED`、`RUNNING` 和终态上的全部非法迁移；
- 以 `PENDING` 作为 `state`、以 `UNKNOWN` 作为 Receipt 状态；
- `SUCCEEDED + error`、`SUCCEEDED + UNKNOWN`、
  `FAILED + ENTELEA_OK/ENTELEA_PENDING/ENTELEA_E_CANCELLED` 以及
  `FAILED + ENTELEA_E_STATE/ENTELEA_E_CONFLICT`、
  `CANCELLED + ENTELEA_OK/ENTELEA_PENDING`、
  `FAILED/CANCELLED + CONFIRMED` 等非法字段组合；
- 未知 `entelea_result_t` 编码、截断或 C 枚举底层大小导致的静默转换；
- NULL、截断、超长、schema mismatch、跨时基 deadline、不合法 effect；
- 非幂等动作在 `effect=UNKNOWN` 时自动重试、发出取消后继续调度、
  进程退出而回执遗失；
- stale readback、错误设备确认、预测窗口过期、重复但冲突的 confirmation；
- 候选参数被替换、限幅后继续使用失效预测、模型成功但提交失败、
  submission/readback 关联错误、影子结果请求执行、升级后旧动作段到达；
- 在受理后、派发后分别撤销所依赖的模型代际。延迟取消消息，验证失效
  先于提交时没有新效果，反序或提交点不明时不误报 `NONE`，终态不回退；
- 预算预留成功后 Adapter 创建失败、Adapter 挂起、部分进程树未终止。
- 模型调用的开放实验网络绕过 data-class/redaction/byte/token/费用 policy，
  或用远端回复直接构造 Broker capability。

## 12. 验收指标

- 100% 可达产品 Adapter 只有 Action Broker 一个注册入口，静态检查无旁路。
- 公开状态机覆盖全部合法/非法迁移；同一非法迁移不会修改输入/输出对象。
- `PENDING` 不作为 Receipt `state`；`CANCELLED` 固定携带
  `ENTELEA_E_CANCELLED`。
- `state/result/effect` 的全部允许组合由共享合同测试按表验证，未知结果码
  fail-closed。
- 未确认物理动作的 CONFIRMED 比率为 0；`effect=UNKNOWN` 的非幂等
  自动重试数为 0。
- Safety Path preemption 的逻辑路径不经过模型、网络、磁盘或普通任务队列。
- 动作开始前预留时间、内存、PID、输出和模型额度，按[清理证据](#91-执行额度与清理)
  逐项结算。用最后一个执行槽验证：超时终结但清理未确认时，重启前后都不能
  复用。补交匹配的清理证据后可归还一次，重复或错代证据不得增加可用额度。
- 对时钟回退、崩溃、取消和伪造 peer 分别核对拒绝、终态或受限恢复记录。
  受理前拒绝不建回执。让同一请求的 `ACCEPTED` 记录与执行证据冲突，不得
  直接取消并记 `NONE`。终态写入失败时，终态通知和结果确认消费次数均为 0。
- 停止、排队和吞吐阈值按目标平台定标并由所有者确认后，再写入性能断言。
- Experiment Profile 的自动准入必须只在有效 profile/permit envelope 内，
  profile 过期、撤销或环境不匹配时自动准入次数为 0。

### 12.1 AIC-1 取消迁移的宿主用例

按 [§6](#6-receipt-状态机)验证原动作的回执。以下场景只说明测试前提，
不向 `ActionReceipt` 添加提交标志，也不要求接入执行器。

| 迁移前 `state` | 场景 | 目标 `state` | `result` | `effect` |
| --- | --- | --- | --- | --- |
| `ACCEPTED` | 未交出执行权，直接取消 | `CANCELLED` | `ENTELEA_E_CANCELLED` | `NONE` |
| `RUNNING` | 已证明尚未提交，按取消结算 | `CANCELLED` | `ENTELEA_E_CANCELLED` | `UNKNOWN` |
| `RUNNING` | 已提交或提交点不明，按取消结算 | `CANCELLED` | `ENTELEA_E_CANCELLED` | `UNKNOWN` |
| `RUNNING` | 派发失败，独立证据证明未发送，未按取消结算 | `FAILED` | `ENTELEA_E_NOT_SENT` | `NONE` |

宿主还必须分别验证：

- **前态与效果不符**：首次尝试取消时，从 `ACCEPTED` 填 `UNKNOWN` 或从
  `RUNNING` 填 `NONE`，包括已证明尚未提交的情况。两组目标字段单独看都
  合法，但迁移非法。与从 `ACCEPTED` 直接转为 `SUCCEEDED` 或 `FAILED`
  一样，必须返回 `ENTELEA_E_STATE`，原回执和调用方输出对象均保持不变。
- **字段组合非法**：拒绝 `CANCELLED` 搭配 `CONFIRMED` 或非取消结果码，
  也拒绝 `FAILED` 搭配 `ENTELEA_E_CANCELLED`。拒绝时不得改写原回执和输出对象。
- **终态重放**：取消已结算后，重复相同更新必须幂等。对同一取消终态改填
  另一种 `effect` 必须返回 `ENTELEA_E_CONFLICT`，不得覆盖原回执。
  迟到回读只能按原 `request_id` 追加证据，不得改变终态。

### 12.2 回执来源的验收用例

以下各行独立验证。假设设备 A 的请求 41 已由 7 号 Broker 受理。
更新被拒绝时，原回执和调用方输出保持不变。

| 场景 | 预期 |
| --- | --- |
| 来源编号缺失、为零、为负或超出 64 位无符号范围 | 拒绝，不得截断后使用 |
| 编号为 `UINT64_MAX`，但未登记 | 数值合法，不能用于受理或更新 |
| 编号已耗尽，尝试登记新的逻辑 Broker | 返回 `ENTELEA_E_RANGE`，不分配零值或退役编号 |
| App 自报 7 号，或重启前的旧进程持有 7 号 | 编号相同也不授予写入权 |
| 可信恢复原账本，7 号 Broker 重复提交当前记录 | 原来源不变，幂等处理 |
| 已通过资格核验的 8 号 Broker 为请求 41 提交相同内容 | 返回 `ENTELEA_E_CONFLICT`，不得创建第二份回执 |
| 7 号 Broker 的登记与账本无法核对 | 不接管旧回执，不推断状态，保留对账责任 |
| 设备 B 的 7 号 Broker 也受理请求 41 | 分别关联到两台设备，不合并、不互相覆盖 |

## 13. 未决项

第 41 批的[离线接口与表示](../integration/broker-lifecycle.md)覆盖执行端口、证据、
账本格式及审批引用。生产部署的跨设备认证、许可签发、介质写入栅栏、矛盾证据
核查流程及目标平台的并发和时限参数仍需确认。

## 14. 开发进度

| 项目 | 状态 |
| --- | --- |
| [宿主与 Broker 对接](../integration/host-runtime.md#verification) | 第 43 批实现及内部修订已获所有者批准。宿主经公开头使用 Broker。已拆分受理、复核、[单轮推进](../integration/broker-lifecycle.md#broker-round)与分段恢复，公开合同和持久格式不变。UCRT64 已验证排队预留、满载控制、按引用核对进度、退出及恢复。旧装配保持原有排队规则 |
| [受管调用容量预留](../integration/managed-app.md#reservation) | 第 44 批已获所有者批准。新受管装配在受理前预留，明确未提交才撤回，存疑保留至恢复。UCRT64 已覆盖旧装配、回滚和换代 |
| LLD 术语与领域合同 | T1 已获所有者批准，Common/Broker 边界已确认 |
| 模型提案与实际提交关联 | 设计已获所有者批准。离线核对命令摘要、预测引用和提交证据，模型端未接入 |
| Goal 来源、Experiment profile 与 permit envelope 准入 | 设计已获所有者批准。离线核对来源、配置代次、范围、工作单和逐维预算，未实现通用许可签发 |
| 模型替换、预测前提与已受理请求复查 | 设计已获所有者批准。测试端可注入换代与预测失配 |
| 控制时钟命名与[取消迁移的宿主用例](#121-aic-1-取消迁移的宿主用例) | 设计已获所有者批准。已测试两条取消路径的内存更新、取消终态的重放和冲突。新增离线账本检查取消与停止证明 |
| 回执恢复、执行额度与清理 | 设计已获所有者批准。离线重建在途与终态，分别核对停止、结果消费和清理 |
| 自动响应与系统 App 管理判权 | 设计已获所有者批准。离线区分单次取消与实例维护，未接入真实管理操作 |
| 受管进程、动态操作及关联复核 | 既有设计已获所有者批准。[第 44 批](../integration/managed-app.md)使用离线端口复核操作和实例，真实进程隔离未验收 |
| 跨 App 的逐层委托、并发预算、撤权与工具准入 | 设计修订已获所有者批准。离线检查直接父链、祖先撤权及预算争用，未接入产品工具 |
| [动作请求的表示与校验](#41-动作请求的表示与校验) | `struct entelea_action_request` 使用 `uint32_t target_kind`。三个入口的映射与只读字段校验已获所有者批准 |
| [请求宿主测试](../../tests/contract/action-broker/request.c) | UCRT64 下映射和字段类型检查通过。每个模板分别测试两种幂等声明，共 12 个合法请求、26 个非法请求，另测空指针。逐字段检查非空输入不变 |
| [执行入口与消息版本](#target-kind)、[持续执行与撤权](#bounded-operation) | [总架构图](../hld.md#architecture)已标明调用结果、提交证据和独立保护路径。[只读查找](../integration/app-discovery.md#contracts)使用已确定的 App 入口。第 41 批增加[完整格式 2](../integration/broker-lifecycle.md#wire)及离线持续授权。相关设计修订仍待所有者评审。回执状态机语义不变 |
| [回执状态与效果的数值校验](../../framework/action-broker/include/entelea/action_receipt.h) | 5 个状态和 3 个效果的单字段校验已获所有者批准。[UCRT64 宿主测试](../../tests/contract/action-broker/receipt_values.c)覆盖编号映射、零值差异、越界与整数截断 |
| [回执字段组合校验](#4-公共与扩展数据类型) | `entelea_receipt_combination_is_valid()` 只检查同一条回执的三个字段。[UCRT64 宿主测试](../../tests/contract/action-broker/receipt_combinations.c)逐项核对 270 种组合，允许 32 种，拒绝 238 种，另拒绝 10 个含未知值的输入。已获所有者批准 |
| [回执来源](#receipt-source) | [合同及验收用例](#122-回执来源的验收用例)已获所有者批准。已验证编号非零和同一请求换来源时的冲突，离线受理使用宿主绑定的来源并核对恢复归属，未接入实际来源登记服务 |
| [已解码回执的表示与校验](#44-已解码回执的表示与校验) | [UCRT64 宿主测试](../../tests/contract/action-broker/receipt_combinations.c)通过，覆盖 270 种组合、18 个边界用例和空指针，逐字段核对非空输入不变。已获所有者批准 |
| [初始回执构造](#45-初始回执构造) | [UCRT64 宿主测试](../../tests/contract/action-broker/receipt_init.c)通过。覆盖 64 种编号组合和空输出指针，核对五个初始字段及失败时输出不变。已获所有者批准 |
| [回执状态迁移判断](#receipt-transition) | [UCRT64 宿主测试](../../tests/contract/action-broker/receipt_combinations.c)通过。逐项核对 25 个状态对的 1,350 种组合，允许 31 种，拒绝 1,319 种，另拒绝 12 个越界输入。已获所有者批准 |
| [回执更新的只读检查](#receipt-update-check) | [UCRT64 宿主测试](../../tests/contract/action-broker/receipt_combinations.c)通过。同一请求、同一来源的 1,024 对回执中有 32 对重放、31 对合法迁移、654 对冲突、307 对非法迁移。换来源后全部冲突。另测非法输入、标识高位和失败时输出不变。已获所有者批准 |
| [内存回执更新](#receipt-apply-update) | [UCRT64 宿主测试](../../tests/contract/action-broker/receipt_combinations.c)通过。复用上述配对，逐字段核对写入和拒绝时的原值，31 种迁移后重复提交均识别为重放。另测空指针和同一对象。已获所有者批准 |
| [动作封装中的版本与请求字段](#action-envelope-fields) | 字段编号、兼容规则和评审样例已获所有者批准。完整消息的其余字段见[格式 1](#read-only-envelope)与[格式 2](../integration/broker-lifecycle.md#wire) |
| [从逻辑字段读取请求](#action-envelope-read-request) | [UCRT64 宿主测试](../../tests/contract/action-broker/envelope_request.c)通过。核对版本优先级、各层字段的出现次数和类型、乱序、整数边界、输入不变与失败时输出保持。已获所有者批准 |
| [版本与请求片段的字节格式](#action-envelope-bytes) | 确定性 CBOR 子集、逐字段说明和固定样例已获所有者批准 |
| [从字节前缀识别格式版本](#action-envelope-prefix) | [UCRT64 宿主测试](../../tests/contract/action-broker/envelope_prefix.c)通过。覆盖请求 41 的两个正例、各宽度边界与截断、重复版本、错误编码及输入与失败输出保持。已获所有者批准 |
| [从字节片段读取请求号](#action-envelope-request-id) | [UCRT64 宿主测试](../../tests/contract/action-broker/envelope_prefix.c)通过。覆盖非零请求号的各档边界、截断、非法编码、版本错误优先级、输入不变和失败时两个输出不变。已获所有者批准 |
| [接续请求号读取执行入口](#action-envelope-target-kind) | [UCRT64 宿主测试](../../tests/contract/action-broker/envelope_target_kind.c)通过。覆盖三种入口与五种请求号宽度的衔接、偏移边界、截断、非法编号和编码、输入不变及失败时两个输出不变。已获所有者批准 |
| [接续执行入口读取截止时间](#action-envelope-deadline) | [UCRT64 宿主测试](../../tests/contract/action-broker/envelope_deadline.c)通过。覆盖 144 种时钟域和刻度组合、逐字节截断、错误编码、偏移边界、输入不变和失败时两个输出不变。已获所有者批准 |
| [接续截止时间读取幂等声明](#action-envelope-idempotent) | [UCRT64 宿主测试](../../tests/contract/action-broker/envelope_idempotent.c)通过。分别遍历编号和值各 256 种取值，覆盖两条请求 41、最短与最长片段、截断、偏移越界、空指针、尾随数据留给后续检查、输入不变和失败时两个输出不变。已获所有者批准 |
| [解码版本与请求片段](#action-envelope-decode-request) | [UCRT64 宿主测试](../../tests/contract/action-broker/envelope_decode_request.c)通过。5 条合法样例逐字段核对逻辑读取、字节解码与预期值，覆盖 110 次截断、文档反例、版本判断顺序、尾随字节、空指针、输入不变及失败时输出保持。已获所有者批准 |
| [回执与封装的接口和实现分离](#broker-linkage) | 已获所有者批准。回执 6 个函数、封装 9 个函数已独立编译，UCRT64 合同测试与多文件链接检查通过 |
| [单项截止时间判断](#request-deadline) | 第 27 批已获所有者批准。[UCRT64 合同测试](../../tests/contract/action-broker/request_deadline.c)通过，覆盖缺省、到期边界、极值、不可比时点及测试驱动的读取失败和回退处理 |
| [宿主在提交和交接前复核期限](../integration/task-lifecycle.md#host-task) | 第 35 批已获所有者批准。[单槽任务集成测试](../testing/minimal-host.md#task-cases)已验证到期拒绝、时钟错误和排队失败的结果查询。只复用期限判断，未受理动作 |
| [宿主交接后复核期限](../integration/task-lifecycle.md#host-task-stop) | 第 36 批已获所有者批准。[UCRT64 集成测试](../testing/minimal-host.md#stop-cases)已验证截止刻度与查询跨期、迟到结果不改调用方结论。只复用期限判断，未创建或结算动作回执 |
| [宿主查询跨期](../integration/task-lifecycle.md#host-task-diagnostics) | 第 37 批已获所有者批准。[UCRT64 离线回放](../testing/minimal-host.md#diagnostic-cases)已验证查询未带回可信终态时当步判定到期，并按需停止。未扩展 Broker 接口，执行次数不证明动作效果 |
| [只读操作的入口核对](../integration/app-discovery.md#acceptance) | 第 38 批已获所有者批准。UCRT64 已验证平台和管理入口不能用于受管 App 查找。未改变 Broker 代码或授权规则 |
| [完整只读调用](#read-only-envelope) | 第 39 批与第 40 批已获所有者批准。[UCRT64 合同测试](../../tests/contract/action-broker/action_call.c)已核对字段、固定样例、截断、目标、参数和资源，保留 M1 片段入口 |
| [受理与恢复](../integration/broker-admission.md) | 第 40 批已获所有者批准。[UCRT64 集成测试](../../tests/integration/broker-admission/admission.c)已核对准入、授权查询、双线程争用、去重、故障隔离与恢复。仅到 `ACCEPTED` |
| [从提案到清理](../integration/broker-lifecycle.md) | 第 41 批已获所有者批准。[UCRT64 场景](../integration/broker-lifecycle.md#acceptance)覆盖格式 2、三类入口、授权、一次交接、持续操作、回执结算、故障和恢复 |
| [账本结果编码与排队号](../integration/broker-lifecycle.md#journal) | 第 42 批已获所有者批准。UCRT64 已验证格式 1、2 读取，格式 3 追加，跨版证明去重、混版拒绝和排队号耗尽。调用消息格式与回执迁移不变 |
| [受控输出联调](../integration/safety-identity.md) | 第 45 批待集中评审。原有受理和回执合同不变。UCRT64 已对照 I42 提交后等待回读和提交前撤权，测试端分别核对尝试与实际写入 |
| 产品接入与验收 | 未验证真实介质断电、执行端隔离、物理效果、跨设备认证或独立保护抢占 |
