# LLD：Action Broker 与安全控制面

## 1. 责任、范围与权威

Action Broker 是本地所有软件行为进入 App、文件、命令、网络、存储、模型、
Factory 和物理 I/O 的唯一受理门。它连接 AI Core 的请求面与平台执行面，但不
属于 AI Core，也不受模型文本控制。

Broker 拥有以下权威：

- 对 `ActionRequest` 做主体、目标、版本、schema 和参数完整性校验；
- 计算 manifest、运行时授权、owner policy 和设备 capability 的交集；
- 分配有界资源、确定审批级别并创建 `ActionReceipt`；
- 建立平台执行任务、取消令牌和结果归属；
- 让 Safety Plane 对 DEVICE_IO、PHYSICAL_PROCESS、REPLICATION 做最终否决。

Broker 不拥有且不可推导以下权威：生产私钥、用户确认、安全策略根、Artifact
验签结果、物理效果完成判定。它也不能把“已接受”解释为“已执行”。

## 2. 脑式三环与不可绕边界

```text
快环 / Reactive                 慢环 / Deliberative
  已缓存技能、局部估计            模型、世界模型、计划/反事实
        \                           /
         \--- Global Working State-+- attention tags
                 v
             Action Broker
                 v
        capability + budget + policy
                 v
       Sandbox / Service Adapter
                 v
          Safety Plane / Stop
```

- 快环提交的动作与慢环提交的动作共享同一准入序列；“实时”“缓存命中”
  “低延迟”都不构成旁路。
- 全局工作态/注意力总线只能给请求增加来源、时效和重要性提示，不改变
  principal、capability、审批或安全级别。
- Safety 事件拥有最高优先级；Broker 在输出锁存、停机或时间不可知时
  只能拒绝、取消或回读，不延迟安全状态。
- 只有 Safety Plane 能提交、限幅或关闭真实输出；即使 Broker 处于已接受
  或运行态，Safety 仍可撤销执行资格。

## 3. 组件

| 组件 | 责任 | 禁止事项 |
| --- | --- | --- |
| RequestDecoder | 版本、字段、大小和 canonical schema | 从自由文本解析权限 |
| IdentityResolver | 验证可信宿主注入的 principal | 接受 C 结构体/网络自称身份 |
| CapabilityGate | manifest ∩ policy ∩ runtime scope | 以操作类型推导权限 |
| BudgetArbiter | CPU/内存/输出/网络/模型/物理额度预留 | 超限后“尽力执行” |
| RiskPolicy | Action level、审批、双确认和 permit | 生成用户确认 |
| ExecutorRegistry | 只映射已注册 Adapter | 泛化为万能 shell |
| ReceiptLedger | 单调状态迁移与结果归属 | 用模型文本补写效果 |
| Cancellation | 传播取消并收集停止证据 | 声称撤销已发效果 |
| SensorimotorVerifier | 预测约束、readback 和确认匹配 | 把驱动返回视为物理成功 |
| AuditSink | 写入拒绝、受理、终态和资源账单 | 保存 Secret 或模型原文 |

## 4. 公共与扩展数据类型

当前公共投影是 `entelea_action_request_t` 和
`entelea_action_receipt_t`：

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

完整 Broker 在兼容 V1 的同时使用独立版本化消息：

```text
ActionEnvelope
  schema_version, parent_goal_id, requester_identity, requester_key_id
  auth_context_digest, target_device
  service, operation
  capability_request: class, operation, resource, constraints, expected_revision
  scope_digest
  arguments_digest, argument_bytes, budget, risk_class
  deadline, idempotency_key, effect_class, approval_ref
  expected_observation, cancel_policy
```

未来消息不得直接序列化 C `enum`、`sizeof` 或指针。Full profile 可采用 JSON
投影，跨设备/Zephyr 采用 CBOR/CDDL；未知必选字段拒绝，已知可选字段按
版本兼容。`requester_identity/auth_context_digest` 是可验证身份声明，不是
`entelea_principal_t`；本地主体 handle 只在可信 Broker/Adapter IPC 内创建，
不可跨网络序列化或由 peer 复用。跨设备只携带 capability 请求和约束，
目标设备在本机 manifest/policy/scope 交集后生成不可跨网络复用的能力票据。
当前 V1 的 `source` 字段是来源归属，也
不是 principal 或能力。

## 5. 受理顺序

每次请求按固定顺序执行，任一步失败不得创建有效运行任务：

1. 限制输入大小并解码 schema/version；拒绝截断、重复控制字段和未知版本。
2. 验证 `request_id`、目标设备、deadline 时基、幂等键和 parent goal。
3. 只从可信 IPC/宿主上下文取得 principal；网络 sender 不能替代本地主体。
4. 将 capability request 与本机 manifest、policy、运行时 scope 及期待
   revision 逐项求交，再生成仅在本机可信 IPC 使用的 capability 授权。
5. 预留 CPU/内存/进程/网络/模型/输出/Factory 预算；不允许超卖。
6. 核对风险级与确认/permit；确认必须绑定参数摘要、目标、预算和作用时段。
7. 解析 Adapter；不存在返回 `UNSUPPORTED`，不能退到 shell 或泛化 I/O。
8. 对有物理效果的动作建立预测/观察窗口并预填安全约束。
9. 原子登记 `ACCEPTED`；只有受理完成后提交执行器。
10. 写入审计；审计后端失败按模块契约降级或拒绝，不能伪造写入。

## 6. Receipt 状态机

```text
        +---- cancel (effect=NONE)
        |
   ACCEPTED ----> RUNNING ----> SUCCEEDED(effect=NONE|CONFIRMED)
        |            |\
        |            | +--> FAILED(effect=NONE|UNKNOWN)
        |            +----> CANCELLED(effect=UNKNOWN)
        |
        +----------------> invalid transitions rejected
```

- `SUCCEEDED + result=OK` 是必要条件；执行器不能把其他错误声明为成功。
- `FAILED` 必须携带非零且非 pending 的错误；可能已有效果时 effect=UNKNOWN。
- `CANCELLED` 不撤销已发写入。ACCEPTED 取消可声明
  `result=OK/effect=NONE`，RUNNING 取消的 result 可为 OK 但
  `effect=UNKNOWN`；只有独立 readback/rollback receipt 才可把 effect 改为 NONE
  或 CONFIRMED。
- 任一终态不可重迁移；同一请求只可查询，不可被新参数复用。
- `UNKNOWN` 是 `effect` 的三态结果之一，不与 `state=FAILED`、
  `state=SUCCEEDED` 或 `retryable=true` 等价。

## 7. 时序、优先级与背压

| 路径 | 执行语义 | 终止条件 |
| --- | --- | --- |
| 快环 | 同步受理、短确定性执行、有界本地队列 | 周期预算、step/call deadline |
| 慢环 | 异步 Plan/Tool 调度、可分段等待 | 总 deadline、取消、预算耗尽 |
| Safety | 独立中断/保护线程/硬件互锁 | 安全输出或系统停机 |
| 审计 | 快路径最小记录、可持久化后台补全 | 有界环，丢失可计数 |

注意力标签不抢占 Safety，也不能使长时间排队请求跳过已预留预算。队列必须
区分 OBSERVE、WORKSPACE、MANAGED_SYSTEM 和物理级，防止高吞吐遥测饿死回执。
当前公共 `action.c` 只验证 deadline 的表示形状，不读取墙钟，也不执行
过期检查。完整 Broker/Task Adapter 必须注入时钟：deadline 读取失败或时基
回退时，带截止任务不受理；已运行动作不能仅凭 deadline 猜测效果，必须
显式停止并等待状态。

## 8. 预测控制、确认与闭环

I/O 类动作携带 `prediction_id`、预期状态范围、观测时窗和 uncertainty。
Broker 只提交控制请求；Adapter 产生 observation；安全控制器产生
`CONFIRMED/NONE/UNKNOWN` effect。

```text
predict -> preflight -> reserve -> submit -> observe/readback
        -> compare(expected, actual, tolerance)
        -> receipt + prediction_error + state update
```

没有 readback、控制面只返回写函数成功、或观测过时/目标不匹配时不得返回
CONFIRMED。预测误差是全局工作态和 Planner 的输入，但不能自动扩大权限。

## 9. 失败、取消、幂等与恢复

- 只对保证未发送的传输错误使用 `E_NOT_SENT`；`E_IO/E_TIMEOUT` 不等于
  未执行。
- 只有请求显式 `idempotent=true` 且 Adapter 提供幂等实现时才重试。
  `effect=UNKNOWN` 的非幂等动作不得自动重试。
- 幂等缓存键包含 requester、target、operation、参数摘要、epoch 和
  safety revision；拒绝同键异参数。
- 进程重启只从已持久化 ACCEPTED/RUNNING/Receipt 重建。若提交点跨越持久
  边界仍不确定，恢复后的 Receipt 进入实际终态并携带 `effect=UNKNOWN`，
  先查询真实状态。
- 取消先阻止新提交，再通知执行器，最后等待停止/资源释放回执；停止超时
  产生故障并进入未知。
- 分区副本、日志或网络对账不一致时 fail-closed，不选择更宽松状态。

## 10. 安全与能力边界

- 分布式 peer 必须先送到本地 Broker；Zenoh/Factory/App 不能调用内部 Adapter
  函数或 Safety commit。
- 曾来自模型/peer/Artifact 的数据永不转换为 principal。
- 同地址空间 C principal 现阶段只适用于可信 native；不可信 App 使用
  Wasm/Lua/进程隔离并由宿主注入主体。
- affect 值只能影响建议排序、采样频率或有界重试等待；不能授予、确认、
  修改审批级或延长物理预算。
- Secret、生产密钥和 workcell 全局令牌不得出现在请求、日志、Plan 或
  Working Memory。
- Safety、设备身份和显式 owner approval ref 是只读依赖，不是可注册
  capability。

## 11. 当前仓库机制映射

| Broker 子系统 | 当前机制 | 当前边界 |
| --- | --- | --- |
| Action/Receipt | `framework/include/entelea/action.h`、`framework/common/action.c` | 已有纯状态合同，未含完整请求面 |
| identity/capability | `framework/execution/capability/perm.c`（暂留：`delivery`/`wasm_host` 仍依赖；`desc.c` 与 `capability.h` 已于 2026-11-29 删除） | 10×6 位图与 4 主体槽的结构不符合本 LLD，待 `control/` 落地后删除重写 |
| deadline/task | 已删除（2026-11-29）：原 `framework/execution/task/task.c` | 与 `action.c` 重复；队列、预算、Adapter 由 Broker 从零实现 |
| resource | 已删除（2026-11-29）：原 `framework/execution/resource/power.c` 只做电流预算 | CPU/内存/进程/模型/Factory 配额从零实现；guard 的日额与风暴闩锁可复用 |
| safety | `framework/execution/safety/` | 真实输出最终提交，不能绕过 |
| App | `framework/services/package/`、`delivery/` | 通过 Action Adapter 接入 |
| network | 已删除（2026-11-29）：原 `framework/services/net/` 与 `common/queue.c` | Communication 从零实现；控制消息必须有送达回执 |
| observability | `framework/runtime/supervision/events.c` | 提供事件基础，不是完整 Receipt ledger |

## 12. 负向测试

- 模型 prompt injection 构造 principal、修改 scope、伪造 owner approval；
- 同一 `request_id`/idem key 使用不同参数、目标、预算或 epoch；
- fast path 试图直接调用 Safety commit、Factory workcell 或文件/命令适配器；
- attention/affect 值将 DEVICE_IO 提升到更宽审批窗口或越过阻塞预算；
- ACCEPTED/RUNNING/终态上的全部非法迁移；
- NULL、截断、超长、schema mismatch、跨时基 deadline、不合法 effect；
- 非幂等动作在 `effect=UNKNOWN` 时自动重试、CANCEL 后继续调度、
  进程退出而回执遗失；
- stale readback、错误设备确认、预测窗口过期、重复但冲突的 confirmation；
- 预算预留成功后 Adapter 创建失败、Adapter 挂起、部分进程树未终止。

## 13. 验收指标

- 100% 可达产品 Adapter 只有 Action Broker 一个注册入口，静态检查无旁路。
- 公开状态机覆盖全部合法/非法迁移；同一非法迁移不会修改输入/输出对象。
- 未确认物理动作的 CONFIRMED 比率为 0；`effect=UNKNOWN` 的非幂等
  自动重试数为 0。
- Safety preemption 的逻辑路径不经过模型、网络、磁盘或普通任务队列。
- 超时、内存、PID、输出和模型额度均在动作开始前预留并在终态释放。
- 时钟回退、崩溃、取消、伪造 peer 等负向用例均返回可审计终态。
- 具体停止、排队和吞吐阈值待 D12 按平台冻结后才写入性能断言。

## 14. 未决项

1. Full profile 的 IPC/API 绑定及跨语言生成工具。
2. 单进程与多实例 Broker 的一致性、锁粒度和持久 journal 格式。
3. 审批引用、双确认及 owner policy 的数据模型。
4. D12 的快环排队、慢环并发、物理截止与 resource headroom 数值。
5. Zephyr 是否只使用编译期完整 schema 子集或引入运行期 CBOR 结构。
6. `effect=UNKNOWN` 的恢复查询由服务自行提供还是统一 reconciliation agent。

## 15. 开发进度

| 项目 | 状态 | 证据 |
| --- | --- | --- |
| LLD | 已同步 | 本文 |
| 公共 Action/Receipt 类型 | 已实现 | `framework/include/entelea/action.h` |
| 公共状态迁移 | 已实现 | `framework/common/action.c` |
| host 合同测试 | 通过 | `tests/contracts/main.c` |
| principal/capability/task/resource | 部分基础 | 各现有 execution 合同 |
| 完整 Broker/Adapter/ReceiptLedger | 未开始 | 等 API、持久与平台隔离冻结 |
| 生产接入 | 未开始 | 不得由 LLD 完成状态推导 |
