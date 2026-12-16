# 低层设计（LLD）：Action Broker

> 本文遵循[术语与文档写作规范](../terminology.md)。术语首次出现时说明中文
> 含义并链接全局定义；API 类型、字段和枚举值保留稳定英文写法。

## 1. 责任、范围与权威

[Action Broker](../terminology.md#term-action-broker) 是本机所有
[Action](../terminology.md#term-action)（受控动作）进入
[App](../terminology.md#term-app)、文件、命令、网络、存储、模型、Factory
和 Physical I/O 的唯一准入边界。它连接
[AI Core](../terminology.md#term-ai-core) 的请求面与平台执行面，但不属于
AI Core，也不受模型文本控制。首次写出后，本文可以简称 Broker。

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
- 让 [Safety Plane](../terminology.md#term-safety-plane) 对
  `DEVICE_IO`、`PHYSICAL_PROCESS`、`REPLICATION` 做最终否决。

Broker 不拥有且不可推导以下权威：生产私钥、安全策略根、
[Artifact](../terminology.md#term-artifact) 验签结果、物理效果完成判定。
它也不能把“已接受”解释为“已执行”。Broker 可以消费独立签发的
approval/policy/permit reference，但不生成 Owner 同意，也不接受模型文本
作为确认。

## 2. 控制路径与不可绕过边界

```text
Fast Loop / reactive control       Slow Loop / deliberative control
  本地规则、局部估计                 模型、世界模型、计划与搜索
        \                              /
         \--- Global Cognitive Workspace + attention metadata
                         v
                   Action Broker
                         v
              capability + budget + policy
                         v
                 Adapter / gateway
                         v
                  Safety Plane / Stop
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

## 3. 组件

| 组件 | 责任 | 禁止事项 |
| --- | --- | --- |
| `RequestDecoder` | 版本、字段、大小和 canonical schema | 从自由文本解析权限 |
| `IdentityResolver` | 验证可信宿主注入的 `principal` | 接受 C 结构体或网络自称身份 |
| `CapabilityGate` | manifest ∩ policy ∩ runtime [scope](../terminology.md#term-scope) | 以 Operation 类型推导权限 |
| `BudgetArbiter` | CPU、内存、输出、网络、模型和物理额度预留 | 超限后“尽力执行” |
| `RiskPolicy` | [action level](../terminology.md#term-action-level)、profile、审批和 [permit](../terminology.md#term-permit) | 生成用户确认或把实验包络扩为生产权限 |
| `ExecutorRegistry` | 只映射已注册 [Adapter](../terminology.md#term-adapter) | 泛化为万能 shell |
| `ReceiptLedger` | 单调状态迁移与结果归属 | 用模型文本补写效果 |
| `Cancellation` | 传播取消并收集停止 [evidence](../terminology.md#term-evidence) | 声称撤销已发效果 |
| `SensorimotorVerifier` | 预测约束、[readback](../terminology.md#term-readback) 和确认匹配 | 把驱动返回视为物理成功 |
| `AuditSink` | 写入拒绝、受理、终态和资源账单 | 保存 Secret 或模型原文 |

## 4. 公共与扩展数据类型

[Architecture Increment](../terminology.md#term-aic) 1（AIC-1）公共合同定义
请求与回执的最小逻辑类型：

```text
ActionRequestV1
  request_id: nonzero-u64
  level: OBSERVE | WORKSPACE | MANAGED_SYSTEM |
         DEVICE_IO | PHYSICAL_PROCESS | REPLICATION
  deadline: zero or valid instant
  idempotent: bool

ActionReceiptV1
  request_id
  state: ACCEPTED | RUNNING | SUCCEEDED | FAILED | CANCELLED
  result: entelea_result_t
  effect: NONE | CONFIRMED | UNKNOWN
  source: source-id + kind
```

`ActionReceiptV1` 中的 [`state`](../terminology.md#term-receipt-state)、
[`result`](../terminology.md#term-receipt-result) 和
[`effect`](../terminology.md#term-receipt-effect) 分别表示 Receipt 的
生命周期、结果码和已知外部效果。`entelea_result_t` 的类型、稳定数值、
[unknown value](../terminology.md#term-unknown-value) 规则，以及同步
[API](../terminology.md#term-api) 结果与异步对象结果的区分，由
[Common 公共结果码](common.md#3-公共结果码)统一定义。Action Broker 不另建
结果码表，只定义每个 Receipt `state` 允许保存的子集。

`ENTELEA_E_STATE` 和 `ENTELEA_E_CONFLICT` 是对状态迁移 API 的调用错误，
只表示请求的迁移未被接受并保持 Receipt 不变，不得写入
`ActionReceiptV1.result`。

[`PENDING`](../terminology.md#term-pending) 只表示“已有非终态 Receipt，
Action 尚未终结”，不是 Receipt `state`。它不表示请求已经交给 Adapter，
也不表示已有物理效果；实际
[submission point](../terminology.md#term-submission-point) 由 Adapter 或
[gateway](../terminology.md#term-gateway) 的 evidence 单独记录。V1 的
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

V1 的合法 `state` / `result` / `effect` 组合如下：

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

完整 Broker 保持 V1 逻辑语义，并使用独立版本化消息：

```text
ActionEnvelope
  schema_version, parent_goal_id, goal_origin
  execution_profile, profile_epoch, requester_identity, requester_key_id
  auth_context_digest, target_device
  service, operation
  capability_request: class, operation, resource, constraints, expected_revision
  scope_digest
  arguments_digest, argument_bytes, budget, risk_class
  deadline, idempotency_key, effect_class, approval_ref, permit_envelope_ref
  expected_observation, cancel_policy
```

`level` 表示[动作类别](../terminology.md#term-action-level)，
`risk_class` 表示[风险分组](../terminology.md#term-risk-class)。两者都只是
准入和授权计算的输入，不等同于 `permit`。`idempotency_key` 必须绑定可重放
语义，不能只作去重字符串。

未来消息不得直接序列化 C `enum`、`sizeof` 或指针。
[Full profile](../terminology.md#term-full-profile) 可以采用 JSON 投影，
跨设备或 Zephyr 采用 CBOR（Concise Binary Object Representation）和 CDDL
（Concise Data Definition Language）。未知必选字段必须拒绝，已知可选字段
只按版本兼容规则处理。`requester_identity` 和 `auth_context_digest`
是可验证身份声明，不是 `entelea_principal_t`；本地主体 handle 只在可信
Broker/Adapter [IPC](../terminology.md#term-ipc) 内创建，不可跨网络序列化
或由 [peer](../terminology.md#term-peer) 复用。跨设备只携带 capability 请求
和约束；目标设备在本机 manifest、policy 和 scope 的交集后生成不可跨网络
复用的能力票据。

V1 的 [`source`](../terminology.md#term-source) 是 Receipt 更新的来源归属，
[`kind`](../terminology.md#term-source-kind) 是该归属的类型标识；两者都不是
`principal` 或 capability。`source-id + kind` 的字段编号、命名域、允许值和
序列化仍是 AIC-1 未决合同。

## 5. 受理顺序

每次请求按固定顺序执行，任一步失败不得创建有效运行任务：

1. 限制输入大小并解码 schema/version；必须拒绝截断、重复控制字段和
   unknown version。
2. 验证 `request_id`、目标设备、[deadline](../terminology.md#term-deadline)
   时基、[idempotency key](../terminology.md#term-idempotency)、parent goal、
   goal origin、execution profile 和 profile epoch。
3. 只从可信 IPC 或可信 [host](../terminology.md#term-host) 上下文取得
   `principal`；网络 sender 不得替代本地主体。
4. 将 capability request 与本机 manifest、policy、运行时
   [scope](../terminology.md#term-scope) 及期望
   [revision](../terminology.md#term-revision) 逐项求交，再生成只在本机
   可信 IPC 内使用的 capability 授权。对 App 管理请求，按可信部署策略
   核对实际目标。[受保护系统 App](../terminology.md#term-protected-system-app)
   是个体无权自行停用或替换的系统应用。必需的策略依据不明，或受保护的
   变更缺少[独立维护授权](app-manager.md#protected-system-app)时，拒绝该变更。
   独立停止、撤权和故障隔离不受此限制。
5. 预留 CPU、内存、进程、网络、模型、输出和 Factory budget；不得超卖。
6. 核对风险级、approval policy 与
   [`permit`](../terminology.md#term-permit)。若 Experiment Profile 已预批准
   可自动执行的范围，允许 Broker 从有效 envelope 派生本次受限准入；
   envelope 必须绑定设备/目标/区域/参数上限、budget、数量/能量和有效期。
   人工或独立确认仍绑定参数 digest、目标、budget 和作用时段，不得被模型替代。
7. 解析 Adapter；不存在时返回 `ENTELEA_E_UNSUPPORTED`，不能退到 shell
   或泛化 I/O。
8. 对有物理效果的动作按操作合同建立观察窗口，预填安全约束，按 §8 核对预测要求。
9. 登记 `ACCEPTED`；AIC-3 对可能有副作用的请求必须按 §6.1 持久化后
   才对外确认受理。
10. 写入 [audit](../terminology.md#term-audit)；审计后端失败必须按模块
    合同降级或拒绝，不能伪造写入。audit 和
    [telemetry](../terminology.md#term-telemetry) 都不替代
    [Receipt ledger](../terminology.md#term-receipt-ledger)。

## 6. Receipt 状态机

只有通过受理检查并建立有效
[Receipt](../terminology.md#term-receipt) 的请求才进入本状态机。受理前
拒绝不创建有效 Receipt；Broker 同步返回对应 `entelea_result_t`，必要时只
写拒绝 audit。状态机建立时固定 `request_id`；同一 ID 后续不得绑定不同参数。

五个 Receipt 状态定义如下：

1. `ACCEPTED`：Broker 已通过 [identity](../terminology.md#term-identity)
   （可信身份）、目标、schema、budget、policy 和
   资源预留检查，并建立请求记录，但尚未签发执行权。AIC-3 对可能有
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
`result` 的取值，不是 Receipt `state`。V1 的 `UNKNOWN` 只随 `FAILED` 或从
`RUNNING` 迁移来的 `CANCELLED` 出现。

V1 用原回执的迁移前态校验取消更新，不用实际提交点选择取消的 `effect`。
提交和停止证据仍须独立留存，供停止、回读和对账使用。派发确实失败时，
Broker 按 `FAILED` 的证据规则结算，不能为了记录 `NONE` 而把取消改成失败。

### 6.1 AIC-3 持久化与调度边界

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
| 审计 | 快路径最小记录、可持久化后台补全 | 有界环，丢失可计数 |

注意力标签不抢占 Safety Path，也不能使长时间排队请求跳过已预留 budget。
队列必须区分 `OBSERVE`、`WORKSPACE`、`MANAGED_SYSTEM` 和物理级，防止
高吞吐 telemetry 饿死回执。
公共状态合同只验证 deadline 的表示，不读取时钟，也不执行过期检查。
Broker 和执行适配器注入时钟：时钟读取失败或时基
回退时，带 deadline 的任务不受理；已运行动作不能仅凭 deadline 猜测
effect，必须显式停止并等待状态。

## 8. 预测控制、确认与闭环

I/O 类 Action 按操作合同固定观测时窗和确认判据。Broker 另按
[Sensorimotor 的预测用途](sensorimotor.md#81-预测角色与用途)核对适用的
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
都不能支持 `CONFIRMED`。[正式闭环的预测误差](sensorimotor.md#11-prediction-error)
可供 Global Cognitive Workspace 和 Planner 使用，不能自动扩大权限。

规则、模型、外部工具或动作段产生的请求都使用同一准入与结果规则，不增加
“模型成功”或“预测成功”的 Receipt 状态，§4–§6 的 Action/Receipt V1 保持不变。

候选预测可以在物理 Action 准入前计算，不能作为执行资格。Broker 准入时
固定请求参数与当前依赖。对已采纳的[认知步骤](ai-core.md#63-异步失配)，
可信宿主把依赖的有效性绑定到请求，失效时走现有撤销路径。Broker 在
派发前复查。对[委托的子动作](app-manager.md#10-权限与数据)还须复核父调用
的有效上下文。Adapter 在实际提交边界核对本地版本、有效期与撤销状态，
不解释模型。失效与提交必须能判定先后，不得只依赖异步取消消息。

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
Broker Receipt。完整关联可以用 Evidence 引用实现，不必扩张 V1 字段。
迟到预测、旧代际结果和回读只能按各自合同拒绝或关联追加。

## 9. 失败、取消、幂等与恢复

- 只对有独立 evidence 证明未发送的传输错误使用
  `ENTELEA_E_NOT_SENT`；`ENTELEA_E_IO` 或 `ENTELEA_E_TIMEOUT` 不等于
  未执行。
- 只有请求显式 `idempotent=true` 且 Adapter 提供
  [idempotent](../terminology.md#term-idempotency) 实现时才可以重试。
  `effect=UNKNOWN` 的非幂等动作不得自动重试。
- idempotency key 必须包含 requester、target、operation、参数 digest、epoch 和
  safety revision；拒绝同键异参数。
- 重启按[持久化与调度边界](#61-aic-3-持久化与调度边界)恢复。可信前态为
  `RUNNING`、提交点不明时先查询真实状态，不能因查询失败而推断未交付。
- 取消获准后先阻止目标动作继续提交。执行器已接手或交付不明时，通知执行器并等待
  停止证据。停止超时必须记录故障，按停止状态不明处理。取消接口返回不证明
  原动作已停止。原回执按[状态机](#6-receipt-状态机)结算，取消请求不得
  代替[停止 App 实例的授权](app-manager.md#13-停止取消与未知)。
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

- 分布式 peer 必须先送到本地 Broker；Zenoh、Factory 或 App 不能调用内部
  Adapter 函数，也不能调用 Safety Plane 的执行或停止入口。
- 曾来自模型、peer 或 [Artifact](../terminology.md#term-artifact) 的数据永不
  转换为 `principal`。
- 同地址空间 C `principal` 现阶段只适用于可信 native；不可信 App 使用
  Wasm、Lua 或进程隔离，并由可信 host 注入主体。
- [Affect/Drive](../terminology.md#term-affect) 值只能影响建议排序、采样
  频率或有界重试等待；不能授予、确认、修改审批级或延长物理 budget。
- Secret、生产密钥和 workcell 全局令牌不得出现在请求、日志、plan 或
  Global Cognitive Workspace。
- Safety Plane、设备 identity 和显式
  [approval reference](../terminology.md#term-approval-reference) 是只读依赖，
  不是可注册 capability。

## 11. 负向测试

- 模型 prompt injection 构造 `principal`、修改 `scope` 或伪造
  approval reference；
- `OWNER_REQUEST`、`SELF` 或 peer goal origin 被当成优先级或 capability；
- 把[行为映射](../terminology.md#term-behavior-mapping)的触发条件当作执行许可，
  或用受保护身份代替本次操作及 I/O 子请求的判权；
- 个体通过委托调用停用必需的巡检实例，或用旧部署策略派发失效的维护请求。
  对照有独立授权的维护和普通状态查询，均按各自范围判定；
- profile_ref/epoch 过期、撤销或目标设备不匹配后仍自动批准；
- 实验 permit envelope 被扩展到 Production Profile、其他设备、区域或
  未声明能量/数量上限；
- 同一 `request_id` 或 idempotency key 使用不同参数、目标、budget 或 epoch；
- Fast Loop 试图直接调用 Safety Plane 的执行/停止入口、Factory workcell
  或文件/命令 Adapter；
- [attention metadata](../terminology.md#term-attention-metadata) 或 Affect
  值将 `DEVICE_IO` 提升到更宽审批窗口或越过阻塞 budget；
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
不向 `ActionReceiptV1` 添加提交标志，也不要求接入执行器。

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

1. Full profile 的 IPC/API 绑定及跨语言生成工具。
2. 单进程与多实例 Broker 的一致性、锁粒度和持久 journal 格式。
3. 审批引用、双确认、Owner/治理 policy 与 Experiment envelope 的数据模型。
4. Fast Loop 排队、Slow Loop 并发、物理截止与资源余量的目标平台参数。
5. Zephyr 是否只使用编译期完整 schema 子集或引入运行期 CBOR 结构。
6. AIC-3 由 Broker 对账并查询适配器/网关证据；跨服务、跨设备对账的复用机制留待后续批次。

## 14. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD 术语与领域合同 | T1 已获所有者批准；Common/Broker 边界已确认，未实现 |
| 模型提案与实际提交关联 | 已获所有者批准；V1 不变，未实现 |
| Goal 来源、Experiment profile 与 permit envelope 准入 | 已获所有者批准；V1 不变，未实现 |
| 模型替换：预测前提与已受理请求复查 | 已获所有者批准；未实现 |
| 控制时钟命名与取消迁移的宿主验收 | 已获所有者批准；V1 不变，未实现 |
| 回执恢复、执行额度与清理 | 已获所有者批准；V1 不变，未实现 |
| 自动响应与系统 App 管理判权 | 已获所有者批准；V1 不变，未实现 |
| 实现 | 未开始 |
| 实现验证与验收 | 未开始 |
