# LLD：可观测性、审计与证据

## 1. 责任与权威

Observability 报告设备、AI Core、App、通信、存储、Action、Factory 和物理
I/O 的真实状态与来源。Audit/Evidence 存储拒绝、许可、Receipt、资源、产物、
readback 和删除事件，供人、AI Core 和离线验证使用。

可观测性不拥有动作权限，也不能把缺失记录推断成成功。App/模型/peer 不能
直接写 Audit，日志后端不能向 Action Broker 生成“已批准/已完成”事实。
全局工作态是短期运行摘要；Audit 是不可改历史锚；Evidence 是内容寻址和
来源图，两者不得相互替代。

## 2. 跨环观测模型

```text
Fast loop event -> bounded volatile window -> Working State
Slow loop trace -> plan/tool/evidence journal -> Memory/Artifact
Safety fault    -> independent fail-safe audit path
                       |
                       v
              actor/request/effect/device correlation
```

- 快环记录低延迟 event/metric、队列丢失、预测误差、状态估计和动作反馈。
- 慢环记录 goal/plan、模型调用摘要、候选、工具、Artifact 和评估结果。
- Safety 审计优先于普通模型/模型日志；安全状态机仍可在持久后端失效时
  独立停止。
- attention 是采样/保留提示，不得删除拒绝、Safety fault、物理效应或
  `effect=UNKNOWN`；affect 只能作为有界内部字段，不是 event actor/approval。
- 多种 memory store 只接收经 consent、policy 和 schema 筛选的摘要；Audit
  不因用户删除 episodic memory 而被 App 擅自改写。

## 3. 组件

| 组件 | 责任 |
| --- | --- |
| EventBus | 短期同步/ISR 事件、借用寿命和丢失计数 |
| MetricWindow | 有界时间窗、单位、来源和质量 |
| ActionTrace | request/parent/task/adapter/receipt 关联 |
| AuditWriter | App 不可修改的 append-only 记录与持久错误 |
| EvidenceStore | digest、builder/toolchain、输入输出和签名者图 |
| SensorimotorTrace | sample/prediction/error/readback/confirmation |
| AffectiveTagFilter | valence/arousal/relevance 上下界与去敏 |
| MemoryLineage | consent/provenance/delete tombstone 引用 |
| QueryPlane | 按 actor、request、artifact、device、窗口过滤 |
| ExportGuard | 红线、权限、外发预算和 destination digest |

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
  predicted_value, model_epoch, observation_error
  control_request_id, readback, confirmation
```

```text
EvidenceNode
  node_digest, kind, input_digests, output_digests
  tool_id/version, command_digest, workspace_snapshot
  builder_id, verifier, result, attestations, signer
```

所有时间携带时基 ID/quality。墙钟未知时记录 `unknown`，不能填零伪装 epoch；
跨重启 monotonic seq 依靠存储序号和设备 epoch 组合。

## 5. 归属与关联

- `principal` 仅来自可信 host；模型来源 ID、peer sender 或 app_id 不等价
  于执行者。
- Action 相关记录至少包含 `request_id/parent_goal_id/target/service/operation`。
- 物理记录追加 channel、prediction id、expected range、actual/readback、
  tolerance、safety revision 和 confirmation source。
- 跨设备记录保留 sending device 与 verifying local device；禁止把 peer 字段
  改写成本机 actor。
- Artifact 引用使用 digest + version/target/profile，不能仅使用路径。
- Working Memory 可引用事件 id；不复制 Secret、私钥、原始凭据或未脱敏音视频。

## 6. 存储语义

| 数据 | 特征 | 丢失策略 |
| --- | --- | --- |
| volatile event/metric | 短生命周期、来源/质量 | 有界丢旧或采样，记录 dropped |
| audit | append-only、有 actor/effect | 写失败可见，App 不可改 |
| receipt journal | 任务状态对账 | 保持终态单调 |
| evidence | 内容寻址、关系图 | digest mismatch 拒绝 |
| trace | 调试/窗口化 | retention/redaction |
| memory projection | consent/deletion/provenance | 从源过滤并尊重 tombstone |

audit 环必须区分空环、外来内容、部分写入和损坏；损坏不能伪造为“0 条”。
Evidence 删除需要处理派生索引和权限引用；无法证明已从所有副本删除时，
删除 Action 的 Receipt 进入 `FAILED`，且 `effect=UNKNOWN`，不谎报完成。

## 7. 时序、优先级与背压

- Safety fault/estop/commit denial 使用独立小记录路径，优先于 telemetry。
- Action accept/terminal 不可被高吞吐模型 token 流饿死。
- 快环先写固定大小 volatile ring 和最小审计字段，慢路径做压实/索引。
- telemetry 可 drop-oldest；Audit、Receipt 和 physical confirmation 不与可丢
  队列共享容量。
- 审计后端慢时不得让 Safety 等待无界磁盘；按策略返回 DEGRADED、保存
  最小无缓存计数或 fail-closed。
- Attention 可增加采样频率，但必须位于既定 CPU/I/O/storage 预算内。

## 8. 预测与闭环证据

每个 sensorimotor 动作可追踪：

```text
observation -> estimator/prediction -> ActionRequest
            -> actual command -> readback/feedback
            -> error + confirmation + receipt
```

`prediction` 是来源 `MODEL/DERIVED`，`readback` 才是物理观测。模型输出
不覆盖 observation；AffectTag 不解释控制成功。确认缺失时必须显示
`effect=UNKNOWN`，不能凭 timeout 后的状态估计写为 CONFIRMED。

## 9. 失败、未知与恢复

- 事件队列满：丢弃并递增计数；若关键事件不允许丢失则拒绝相关动作。
- Audit append 失败：返回明确错误，保留 in-memory fault counter；不得假定
  写入成功，也不得把观察降级升级为伪造完成。
- 单个序号/CRC 损坏不得擦除无关页面，查询返回 partial + error。
- 重启时从可验证 seq/双副本恢复；两副本不一致时该存储域的
  `recovery_status=UNKNOWN`（不是 ActionReceipt state），不选最宽松。
- Export/copy 到一半：只保留已验证对象；ActionReceipt 为 `FAILED` 或
  `CANCELLED`，可能有已发副作用时 `effect=UNKNOWN`。
- Cancel 只能停止未发送导出；已发数据不可撤回。
- Clock rollback 将相关窗口质量标为 degraded；不倒推请求 order。

## 10. 查询、保留与删除

QueryPlane 要求观测/审计/证据/管理的独立 capability。默认输出为摘要和
引用；模型读取 audit/evidence 必须经过 redaction 和预算。删除按数据域：

- Audit 按 owner-approved retention/compaction，不允许 App 单点擦除；
- Working/Episodic/semantic/procedural memory 使用各自删除与 tombstone；
- AffectTag 跟随源记录和 consent，删除后不得从 index 复活；
- Artifact 由引用计数或 GC 政策处理，但 Safety/Fault evidence 受保护；
- Secret 不进入 observability；只记录操作类别、目的和 digest。

## 11. 安全与能力边界

- App 只可写作用于自身的 Event/Metric，不可写 Audit、Evidence signer 或
  全局 actor。
- peer event 的 signer/target 必须验证；跨设备 Evidence 不授予本地权限。
- ExportGuard 限制 destination、data class、redaction、总字节和次数。
- Affect 记录必须 clamp，不能用于身份、approval、capability 或预算计算。
- 日志不得包含 private key、token、完整 prompt/响应凭据、未同意原始媒体。
- 观测平台不读 Safety/Identity 私钥；签名审计采用受限签名接口。

## 12. 当前仓库机制映射

| LLD 责任 | 当前机制 | 边界 |
| --- | --- | --- |
| volatile event | `framework/runtime/supervision/events.c` | 借用寿命、ISR 队列和 dropped count |
| persistent audit | `framework/services/storage/audit.c` | 两页乒乓、异常写入、无 Actor Graph |
| dependency network | 已删除（2026-11-29）：原 `framework/services/net/netmon.c` | 随 Communication 重新实现 |
| Action receipt/source/effect | `framework/include/entelea/action.h` | 尚无统一 trace ledger |
| trust/storage errors | storage/safety/config contracts | 只记录现有错误，不是证据图 |
| Factory evidence | `factory/forge/` candidate/build outputs | 尚无统一 Evidence Store |
| memory | memory/observability 接口 | 当前 RAM chain，不是审计 |

## 13. 负向测试

- 伪造 actor/principal、request id、设备 id、builder 或 confirmation source；
- seq 回绕、单槽 CRC、整页/双副本损坏、外来数据、全环擦除；
- 事件队列 100% 饱和时 Safety/Audit 是否被 telemetry 饿死；
- effect=UNKNOWN 被日志渲染为 success/failed，peer receipt 变成本机完成；
- readback 缺失/stale/mismatched sample 被标 CONFIRMED；
- AffectTag 越界、写入权限或出现在 approval/signature 字段；
- deletion 后索引/semantic retrieval 复活 episodic memory/artifact；
- export 泄露 Secret/prompt/private path/未同意媒体；取消已发数据仍称回滚。

## 14. 验收指标

- 每项产品 Action 都能从单一 `request_id` 关联 accept、运行、receipt、
  资源和 effect；关键缺口为可见错误而非空链。
- Safety/Audit 丢失率按类别测量；关键事件不得进入普通可丢队列。
- 100% effect=CONFIRMED 记录有匹配 readback 或契约确认来源。
- Audit 写入与查询权限测试覆盖 App、peer、owner/operator 三类主体。
- 导出内容通过 Secret/PII 负测；模型上下文只含允许的数据 class。
- 保留、压实、删除、恢复和跨设备证据验证均有确定性和故障注入用例。

## 15. 未决项

1. Audit 完整 actor 归属与受保护签名/链是否进入首批格式。
2. Zephyr 事件、审计容量、采样和保留的 D12 数值。
3. Evidence Graph schema、SLSA/in-toto/CycloneDX 投影和对象后端。
4. 跨设备证据信任、撤销、时钟证据和 signer 身份。
5. Memory、Artifact、Audit 各数据域的删除/合并/加密策略。
6. Full profile 日志外发、PII/媒体脱敏与 owner 导出工具。

## 16. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| event bus/audit ring/net health | 部分实现 |
| Action/Factory correlation | 未开始 |
| actor/source/effect 完整链 | 未闭合 |
| Evidence Store/Artifact Graph | 未开始 |
| 多记忆 lineage/delete 观测 | 未开始 |
