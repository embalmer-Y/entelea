# 低层设计（LLD）：可观测性、审计与证据

> 本文遵循[术语与文档写作规范](../terminology.md)。
> Observability 拥有 [audit](../terminology.md#term-audit) 与
> [evidence](../terminology.md#term-evidence) 的记录、关联、查询、保留和
> 导出语义；它不拥有 [Action](../terminology.md#term-action) 授权、执行
> 或 Receipt 状态机。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 仍由
> [Action Broker](../terminology.md#term-action-broker) 拥有。

## 1. 责任与权威

Observability 记录并查询设备、
[AI Core](../terminology.md#term-ai-core)、App、Communication、Storage、
Action、[Factory](factory.md) 和 [Physical I/O](physical-io.md) 的状态、
来源与关联。Audit/Evidence 记录拒绝、许可、Receipt projection、资源、
[Artifact](../terminology.md#term-artifact)、
[readback](../terminology.md#term-readback)、删除和恢复事件，供
[Owner](../terminology.md#term-owner)、AI Core、operator 和离线验证使用。

Observability 不拥有 Action 权限，也不得把缺失记录推断为成功。
[App](../terminology.md#term-app)、模型和
[peer](../terminology.md#term-peer) 不得直接写 Audit；日志
backend 不得生成“已批准”或“已完成”事实，也不得向 Broker 写 Receipt
terminal state。

[Global Cognitive Workspace](../terminology.md#term-global-workspace) 是
短期运行摘要，[Receipt ledger](../terminology.md#term-receipt-ledger) 保存
Broker 权威 Receipt，Audit 是不可改事件锚，Evidence 是内容寻址的来源和
关系图。四者不得相互替代。

## 2. 控制环观测模型

```text
Fast Loop event -> bounded volatile window -> Workspace
Slow Loop trace -> plan/tool/evidence journal -> Memory/Artifact
Safety fault    -> independent fail-safe Audit path
                       |
                       v
              actor/request/effect/device correlation
```

- [Fast Loop](../terminology.md#term-fast-loop) 记录低延迟 event、metric、
  queue drop、prediction error、state estimate 和反馈。
- [Slow Loop](../terminology.md#term-slow-loop) 记录 goal、plan、模型调用
  摘要、候选、Tool、Artifact 和评估结果。
- [Safety Path](../terminology.md#term-safety-path) 的 Audit 优先于普通
  模型日志；持久后端失效时 Safety 仍必须独立停止。
- [attention metadata](../terminology.md#term-attention-metadata) 只影响
  采样/保留；不得删除拒绝、Safety fault、物理 effect 或
  `effect=UNKNOWN`。
- [Affect/Drive](../terminology.md#term-affect) 只能作为有界内部字段，不是
  event actor、approval 或 truth source。
- Memory Store 只接收经 consent、
  [policy](../terminology.md#term-policy) 和
  [schema](../terminology.md#term-schema) 筛选的摘要；App 不得借删除
  Episodic Memory 改写 Audit。

## 3. 组件

| 组件 | 责任 |
| --- | --- |
| `EventBus` | 短期同步/ISR event、borrowed lifetime 和 drop count |
| `MetricWindow` | 有界窗口、unit、source 和 quality |
| `ActionTrace` | request/parent/task/Adapter/Receipt 关联 |
| `AuditWriter` | App 不可修改的 append-only record 与持久错误 |
| `EvidenceStore` | digest、builder/toolchain、input/output 和 signer graph |
| `SensorimotorTrace` | sample/prediction/error/readback/confirmation |
| `AffectiveTagFilter` | valence/arousal/relevance 上下界与 redaction |
| `MemoryLineage` | consent/provenance/delete/tombstone 引用 |
| `QueryPlane` | actor/request/Artifact/device/window 查询过滤 |
| `ExportGuard` | data class、权限、egress budget 和 destination digest |

组件名是逻辑职责，不表示额外服务或授权面。`AuditWriter` 和
`EvidenceStore` 不改变 Broker Receipt，`ActionTrace` 只关联投影和 evidence。

## 4. 数据类别与类型

```text
Event
  event_id, device_id, monotonic_time, source_kind
  sequence, actor_hint, severity, payload_digest

MetricSample
  metric, value, unit, window, source, quality, timestamp
  uncertainty, dropped_count

AuditRecord
  seq, event_epoch, actor_principal, device
  request_id, parent_goal_id, operation, target
  result, effect, resource_usage, fault_class, signature/chain

SensorimotorRecord
  sample_id, sensor, channel, sample_time, value, uncertainty
  prediction reference or absence reason (per applicable target)
  observation_error if comparable
  control_request_id, readback, confirmation
```

```text
EvidenceNode
  node_digest, kind, input_digests, output_digests
  tool_id/version, command_digest, workspace_snapshot
  builder_id, verifier, result, attestations, signer
```

`Event`、`MetricSample`、`AuditRecord`、`SensorimotorRecord` 和 `EvidenceNode`
是 Observability 记录类型。`AuditRecord.result/effect`、`actor_principal` 和
request ID 只能投影可信来源，不得自行生成许可或重写 Receipt。

所有时间必须携带 clock domain ID 和
[quality](../terminology.md#term-quality)。墙钟未知时必须显式记录 unknown，
不得填零伪装 epoch。跨重启 monotonic sequence 必须由 Storage sequence 与
device epoch 组合，不得跨域直接比较。

## 5. 归属与关联

- `principal` 只能来自可信 [host](../terminology.md#term-host) 或 IPC
  上下文；model source ID、peer sender 和 `app_id` 都不自动等于 actor。
- Action 相关记录至少包含 `request_id`、`parent_goal_id`、target、service
  和 Operation。
- 物理记录必须追加 channel、操作的确认范围与 tolerance、safety revision，
  以及实际值、readback 和 confirmation source 或其证据缺口。
  按 [Sensorimotor 预测用途](sensorimotor.md#81-预测角色与用途)记录
  [Prediction](../terminology.md#term-prediction)（有时效的预期）的引用或
  缺失原因。仅有适用预测时关联其 ID、模型版本和预测范围。
- 跨设备记录必须同时保留 sending device 和 verifying local device；不得把
  peer 字段改写为本机 actor。
- [Artifact](../terminology.md#term-artifact) 引用必须使用 digest、version、
  target 和 profile，不能只使用 path。
- Working Memory 可以引用 event ID，但不得复制 Secret、私钥、原始凭据或
  未经 consent/redaction 的音视频。

`actor_hint` 只是可观测性输入，不是
[`principal`](../terminology.md#term-principal)；模型、peer 或 App 文本
不得借该字段升级身份。

## 6. 存储语义

| 数据 | 特征 | 丢失策略 |
| --- | --- | --- |
| volatile event/metric | 短生命周期、source/quality | 可以有界丢旧或采样，但必须记录 dropped |
| audit | append-only、actor/effect | 写失败可见，App 不得改写 |
| Receipt ledger projection | Broker 权威状态的本地投影 | terminal state 单调；Storage failure 不改变权威 |
| evidence | content-addressed graph | digest mismatch 必须拒绝 |
| trace | 调试和窗口化数据 | retention/redaction |
| Memory projection | consent/delete/provenance | 从源过滤并尊重 tombstone |

Observability 不拥有
[Receipt ledger](../terminology.md#term-receipt-ledger)，只持有投影、索引
和查询引用。投影不得覆盖、回退或伪造 Broker terminal state。

Audit ring 必须区分 empty、foreign content、partial write 和 corruption；
损坏不得伪造为“0 条”。Evidence 删除必须处理 derived index 和权限引用。
无法证明已从所有副本删除时，相关删除 Action 必须返回实际失败终态，并在
效果不明时记录 `effect=UNKNOWN`，不得谎报完成。

## 7. 时序、优先级与背压

- Safety fault、e-stop 和 commit denial 必须使用独立小记录路径，优先于
  telemetry。
- Action `ACCEPTED`、terminal Receipt 和关键 readback 不得被模型 token
  [telemetry](../terminology.md#term-telemetry) 洪峰饿死。
- Fast Loop 先写固定大小 volatile ring 和最小 Audit 字段；慢路径进行
  compaction/index。
- telemetry 可以 drop-oldest；Audit、Receipt 和 physical confirmation 不得与
  可丢队列共享容量。
- Audit backend 慢时不得让 Safety 等待无界磁盘；必须返回明确 `DEGRADED`、
  保存最小 in-memory counter，或按合同
  [fail-closed](../terminology.md#term-fail-closed)。
- attention metadata 只能建议提高普通观测采样；host 必须在既定 CPU/I/O/
  storage budget 内裁决，不能降低 Safety 采集或关键 readback。

### 7.1 AIC-3 分路观测

[Sensorimotor 反馈链路](sensorimotor.md#51-模块化反馈与注意力)有不同的消费路径。可观测性记录路径健康和证据，不负责分流、物理效果确认或注意力排序。

| 路径 | 观测与查询语义 |
| --- | --- |
| 独立保护路径（Safety Path） | 记录 fault/stop evidence；日志写入或查询失败不能阻塞本地保护 |
| 关键控制与 readback | 单独记录 backlog、freshness 失效和 evidence gap；以 I/O 子 Action ID 关联 submission、可信 readback 和 Broker terminal state，并保留父 Operation 关联 |
| 普通 telemetry 与 Attention | 普通 telemetry 可以按 source 合并/采样，分别统计采集 drop、窗口 downsample 和未选中项；模型 score 只是 derived data |

取消和撤销必须走预留控制通道；关键记录不得进入可丢 telemetry queue。
AIC-3 必须验证 telemetry 洪峰时关键 readback 和 terminal query 仍可用。
关键路径达到容量上限时必须显式报告 gap，不得显示为空链或成功。
未来比较 rule/model 时，只使用经批准、有保留上限的 window 或可复核
reference，不要求持久化全部原始 telemetry。

## 8. 预测与闭环证据

每个 sensorimotor 动作可追踪：

```text
observation -> estimate -> candidate -> prediction reference or absence reason
selected candidate -> ActionRequest -> actual command -> readback/feedback
independent evidence -> Broker Receipt
matching active prediction + feedback -> prediction error
```

Prediction 的 source 必须标为 `MODEL/DERIVED`；readback 才是物理观测。
模型输出不得覆盖 observation；AffectTag 不得解释控制成功。可能已产生
副作用但缺有效确认时，Broker 记录 `effect=UNKNOWN`；Observability 只
记录关联 evidence，不得自行改写为 `CONFIRMED`，也不得凭 timeout 后状态
估计推导完成。

### 8.1 模型与升级可观测性

沿现有 Evidence 把推理请求关联到输入窗口和计算角色。分别记录模型
[兼容集合](../terminology.md#term-compatibility-set)（版本与配置的绑定集合）
和实例代际。候选关联到[选用依据](ai-core.md#63-异步失配)，失效时记录
原因和受影响的步骤。对实际提交另记命令与干预，关联回读和 Receipt。
不得为“统一 trace”建立第二份执行状态机。来源、版本和数据域必须可区分，
模型推断不能显示成真实观测。

按路径测量采样年龄、窗口组装、排队、推理、命令提交、独立回读和停止
延迟。不同 clock domain 仅在可信映射下相减。记录输入缺失、过期输出、
不确定性未校准、模型 reset、容量/预算耗尽和 fallback 原因，不只汇总
平均模型吞吐。性能阈值与允许的数据采集范围由目标批次冻结。

[影子评估](../terminology.md#term-shadow-evaluation)明确标记候选未执行，
其推理用量和诊断结果单独记录，不计入正式误差或成功率。分别统计正式
预测可比较、缺失和失配的数量，不能把不可比较项记为误差零。回放只报告
已录数据覆盖范围，不能输出“真机通过”。关键 evidence 缺口与普通采样
丢失分开记录。评估器和指标版本必须绑定，不允许候选模型自行修改通过条件。

可选 [OpenTelemetry trace](https://opentelemetry.io/docs/concepts/signals/traces/)
只作为诊断投影。span 可以采样，Receipt、关键 evidence 和审计保留合同
不能因此采样丢失。trace ID 不授予访问权，span OK 不证明动作成功。
默认记录允许的输入/输出引用、时间、用量和拒绝原因，不要求保存模型
隐藏推理，也不默认保存完整 prompt、媒体、凭据或敏感模型上下文。

验收覆盖 trace 被采样/导出阻塞时关键查询仍可用、跨时基延迟被拒绝、
影子/仿真被误报为实测、模型版本缺失和脱敏失败。

## 9. 失败、未知与恢复

- 普通 event queue 满时，可以按 policy drop/merge 并计数。关键 tracking
  容量不足时必须拒绝新增相关 Action；已提交 Action 出现 evidence gap
  时必须保留对账，不得当作 `effect=NONE` 或成功。
- Audit append 失败必须返回明确错误并保留 in-memory fault counter；不得
  假定写入成功，也不得把观测降级伪造成完成。
- 单个 sequence/CRC 损坏不得擦除无关 page；查询必须返回 partial + error。
- 重启必须从可验证 sequence 和双副本恢复。副本不一致时，只能把该
  Observability storage domain 标为 `recovery_status=UNKNOWN`；该值不是
  Receipt `state`，不得选择最宽松副本。
- export/copy 中断时只保留已验证对象。关联 Action 由 Broker 写入实际
  `FAILED` 或 `CANCELLED`；可能已外发且缺确认时使用 `effect=UNKNOWN`。
- cancel 只能阻止尚未发送的 export；已经外发数据不可撤回，cancel 不得
  改成“未导出”。
- clock rollback 只能把窗口
  [quality](../terminology.md#term-quality) 标为 degraded，不得倒推 request
  order 或扩张 deadline。

## 10. 查询、保留与删除

`QueryPlane` 必须对观测、Audit、Evidence 和管理查询分别使用
[`capability`](../terminology.md#term-capability)、
[scope](../terminology.md#term-scope) 和 purpose。默认输出只包含摘要和
reference；模型读取 Audit/Evidence 必须经过 redaction 和
[budget](../terminology.md#term-budget)。

删除和 retention 必须按数据域执行：

- Audit 按 Owner 批准的 retention/compaction；App 不得单点擦除。
- Working、Episodic、Semantic 和 Procedural Memory 使用各自 delete policy
  与 tombstone。
- AffectTag 跟随父记录和 consent；删除后不得从 index 复活。
- Artifact 可以按 reference count 或 GC policy 处理，但 Safety/Fault
  evidence 必须受保护。
- Secret 不进入 Observability；只可记录操作类别、目的和
  [digest](../terminology.md#term-digest)。

## 11. 安全与能力边界

- App 只能写绑定到自身实例的 Event/Metric，不得写 Audit、Evidence signer
  或全局 actor。
- peer event 的 signer、target 和 signature domain 必须验证；跨设备
  Evidence 不授予本地权限。
- `ExportGuard` 必须限制 destination、data class、redaction、总字节和次数。
- Affect/Drive 记录必须 clamp，不得用于 identity、approval、capability 或
  budget 计算。
- log 不得包含 private key、token、完整 prompt/response credential 或未经
  consent 的原始媒体。
- Observability platform 不得读取 Safety/Identity 私钥；签名 Audit 只能经
  受限 signer interface。
- Observation/Audit/Evidence 不得直接调用 App、Tool、I/O、Factory 或
  Safety 输出；它们只关联投影和证据。

## 12. 负向测试

负向测试至少验证：

- 伪造 actor/principal、request ID、device ID、builder 或 confirmation source；
- sequence 回绕、单槽 CRC、整页/双副本 corruption、foreign data、全环擦除；
- Event queue 100% 饱和时 Safety/Audit/critical Receipt 不被 telemetry 饿死；
- `effect=UNKNOWN` 被隐藏、渲染为已确认，或 peer Receipt 被当作本机完成；
- readback 缺失、stale 或 mismatched sample 被标 `CONFIRMED`；
- 把缺预测记成零误差、把影子误差并入正式指标、换版后丢失原决策依据；
- AffectTag 越界、写入权限越界或出现在 approval/signature 字段；
- delete 后 index、semantic retrieval 或 backup 复活 Episodic/Artifact；
- export 泄露 Secret、prompt、private path 或未经 consent 的媒体；
- cancel 已外发数据后仍报告 rollback 或 `effect=NONE`；
- `DeliveryJournal` 或 Storage recovery 改写 Broker Receipt terminal state；
- Audit/Evidence 缺失被返回为 success-shaped empty chain。

## 13. 验收指标

- 每个产品 Action 都能从单一 `request_id` 关联 Broker accept、运行、
  Receipt、资源和 effect；关键缺口必须显示为错误而不是空链。
- Safety/Audit 丢失率必须按类别测量；关键事件进入普通可丢队列的次数为 0。
- 每个 `effect=CONFIRMED` 的 Action projection 都必须关联匹配 readback
  或合同认可的 confirmation evidence。
- Audit 写入和查询权限必须覆盖 App、peer、Owner/operator 和 service。
- 导出内容必须通过 Secret/PII 负测；模型 context 只包含允许的 data class。
- retention、compaction、delete、restore 和跨设备 Evidence 验证必须有
  deterministic/fault-injection 用例。
- Observability 改写 Receipt terminal state、授予 Action 权限或把缺失记录
  变成完成的次数为 0。

## 14. 未决项

1. AIC-3 记录由 host 绑定的主体及父子请求关联；完整跨服务 actor 链与
   受保护签名格式留待后续批次。
2. Zephyr 事件与审计容量、采样和保留参数。
3. Evidence Graph schema、SLSA/in-toto/CycloneDX 投影和对象后端。
4. 跨设备证据信任、撤销、时钟证据和 signer 身份。
5. Memory、Artifact、Audit 各数据域的删除、合并和加密策略。
6. Full profile 日志外发、PII/媒体脱敏与 Owner 导出工具。

## 15. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 模型关联、评估与诊断投影 | 已获所有者批准；未实现 |
| 模型替换：预测缺失、步骤失效与评估分账 | 已获所有者批准；未实现 |
| 独立保护路径命名 | 已获所有者批准；未实现 |
| 章节编号 | 已获所有者批准；运行语义未改变 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
