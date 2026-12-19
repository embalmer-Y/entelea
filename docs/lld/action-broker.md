# 低层设计（LLD）：Action Broker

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

```text
ActionRequest
  request_id: nonzero-u64
  target_kind: APP_OPERATION | PLATFORM_OPERATION | SYSTEM_OPERATION
  deadline: zero or valid instant
  idempotent: bool

ActionReceipt
  request_id
  state: ACCEPTED | RUNNING | SUCCEEDED | FAILED | CANCELLED
  result: entelea_result_t
  effect: NONE | CONFIRMED | UNKNOWN
  source: source-id + kind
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

[`source`](../terminology.md#term-source) 是 Receipt 更新的来源归属，
[`kind`](../terminology.md#term-source-kind) 是该归属的类型标识；两者都不是
`principal` 或 capability。`source-id + kind` 的字段编号、命名域、允许值和
序列化仍是 AIC-1 未决合同。

### 4.1 动作请求的表示与校验

C11 接口在 [`<entelea/action_request.h>`](../../framework/action-broker/include/entelea/action_request.h)
中使用 `struct entelea_action_request` 表示已经解码的请求。此次修订直接替换
尚未发布的六类请求，不保留旧类型别名、第二套校验函数或隐式转换路径。

| 字段 | C 类型 | 规则 |
| --- | --- | --- |
| `request_id` | `uint64_t` | 必须非零。请求与回执通过该标识关联 |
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
写拒绝 audit。状态机建立时固定 `request_id`；同一 ID 后续不得绑定不同参数。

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
`ENTELEA_E_STATE`，并必须保持原 Receipt 与调用方输出对象不变。重复收到
与已记录状态、结果和效果完全一致的更新时，按幂等重放处理；字段不一致时
返回 `ENTELEA_E_CONFLICT`。

非零截止时间必须携带有效时基；无截止时间采用全零表示。`UNKNOWN` 是
`effect` 的取值，不是 Receipt `state`，也不表示可重试。`PENDING` 是
`result` 的取值，不是 Receipt `state`。`UNKNOWN` 只随 `FAILED` 或从
`RUNNING` 迁移来的 `CANCELLED` 出现。

用原回执的迁移前态校验取消更新，不用实际提交点选择取消的 `effect`。
提交和停止证据仍须独立留存，供停止、回读和对账使用。派发确实失败时，
Broker 按 `FAILED` 的证据规则结算，不能为了记录 `NONE` 而把取消改成失败。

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
队列按执行入口和实际资源需求隔离或预留容量，防止
高吞吐 telemetry 饿死回执。
公共状态合同只验证 deadline 的表示，不读取时钟，也不执行过期检查。
Broker 和执行适配器注入时钟：时钟读取失败或时基
回退时，带 deadline 的任务不受理；已运行动作不能仅凭 deadline 猜测
effect，必须显式停止并等待状态。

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

## 13. 未决项

执行接口与账本格式、跨设备对账、审批与实验授权的具体表示，以及目标平台的
并发和时限参数，在对应实现前确定。

## 14. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD 术语与领域合同 | T1 已获所有者批准，Common/Broker 边界已确认 |
| 模型提案与实际提交关联 | 已获所有者批准，未实现 |
| Goal 来源、Experiment profile 与 permit envelope 准入 | 已获所有者批准，未实现 |
| 模型替换：预测前提与已受理请求复查 | 已获所有者批准；未实现 |
| 控制时钟命名与取消迁移的宿主验收 | 已获所有者批准，未实现 |
| 回执恢复、执行额度与清理 | 已获所有者批准，未实现 |
| 自动响应与系统 App 管理判权 | 已获所有者批准，未实现 |
| 受管进程、动态操作及关联复核 | 既有设计已获所有者批准，未实现 |
| 跨 App 的逐层委托、并发预算、撤权与工具准入 | 设计修订已获所有者批准，未实现 |
| [动作请求的表示与校验](#41-动作请求的表示与校验) | `struct entelea_action_request` 使用 `uint32_t target_kind`。三个入口的映射与只读字段校验已获所有者批准 |
| [请求宿主测试](../../tests/contract/action-broker/request.c) | UCRT64 下映射和字段类型检查通过。每个模板分别测试两种幂等声明，共 12 个合法请求、26 个非法请求，另测空指针。逐字段检查非空输入不变 |
| [执行入口与消息版本](#target-kind)、[持续执行与撤权](#bounded-operation) | [总架构图](../hld.md#architecture)已标明调用结果、提交证据和独立保护路径。设计修订待所有者评审。消息解码、操作绑定与持续授权尚未实现，回执状态机语义不变 |
| [回执状态与效果的数值校验](../../framework/action-broker/include/entelea/action_receipt.h) | 5 个状态和 3 个效果的单字段校验已获所有者批准。[UCRT64 宿主测试](../../tests/contract/action-broker/receipt_values.c)覆盖编号映射、零值差异、越界与整数截断 |
| [回执字段组合校验](#4-公共与扩展数据类型) | `entelea_receipt_combination_is_valid()` 只检查同一条回执的三个字段。[UCRT64 宿主测试](../../tests/contract/action-broker/receipt_combinations.c)逐项核对 270 种组合，允许 32 种，拒绝 238 种，另拒绝 10 个含未知值的输入。待所有者评审 |
| 其余实现与验收 | 未开始，含各入口准入规则、完整回执与状态迁移 |
