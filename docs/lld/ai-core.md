# 低层设计（LLD）：AI Core

> 本文遵循[术语与文档写作规范](../terminology.md)。研究类比只作背景，不
> 构成运行合同；[API](../terminology.md#term-api) 类型、字段、状态和枚举
> 保留稳定英文写法。

## 1. 目的、边界与不可承诺

[AI Core](../terminology.md#term-ai-core) 是设备内部持续运行的认知编排
模块，也是持续目标与行为选择的主体。它把传感输入、内部状态、
[Goal](../terminology.md#term-goal)、记忆、
[Affect/Drive](../terminology.md#term-affect) 和设备能力汇总到有界的当前
[`CognitiveFrame`](../terminology.md#term-cognitive-frame)，再生成结构化
[`ActionCandidate`](../terminology.md#term-action-candidate) 和
[`PlanProposal`](../terminology.md#term-plan-proposal)。

[Fast Loop](../terminology.md#term-fast-loop)、
[Slow Loop](../terminology.md#term-slow-loop)、
[Sensorimotor](../terminology.md#term-sensorimotor) 和 Affect/Drive 是可观测、
可测试的软件模块名。本设计不声明设备拥有人的意识、主观感受、人格或
生物学情绪。

AI Core 负责：

- 感知汇聚、预测、状态估计和注意选择；
- 形成、维护、冲突比较和撤销自发目标，评估 Owner/peer/系统请求；
- [Fast Loop](../terminology.md#term-fast-loop) 的低延迟决策、
  [Slow Loop](../terminology.md#term-slow-loop) 的异步规划、Action 仲裁
  和计划执行；
- 工作记忆、长期记忆检索、情景与程序知识；
- Affect/Drive 和
  [Interoception](../terminology.md#term-interoception) 状态的有界调制与回归；
- 模型调用、学习候选、生成 App、固化、回滚和来源记录；
- 把 ActionCandidate 提交给
  [Action Broker](../terminology.md#term-action-broker)，不直接执行 OS
  或物理动作。

AI Core 不负责：

- 设备身份或生产密钥；
- 输出安全、e-stop 和物理保护；
- 修改 [`principal`](../terminology.md#term-principal)、
  [`capability`](../terminology.md#term-capability)、
  [`policy`](../terminology.md#term-policy)、
  [`permit`](../terminology.md#term-permit) 或验收标准；
- 自己宣布动作完成；
- 修改 Factory、部署、烧录、制造或复制 policy/permit；
- 绕过独立验证、profile 或 Broker 自动授权动作。

AI Core 可以在已激活的
[Experiment Profile](../terminology.md#term-experiment-profile) 内按预批准
policy 自发请求这些动作；它不是请求的批准者，批准关系仍来自独立 profile、
验证结果、Broker、Safety 和 Receipt。

## 2. AI Core 时钟与外部 L0

AI Core 不是单个 Large Language Model（LLM）循环，而是多时间尺度系统。
系统控制栈包含 L0–L4，但 AI Core 本体只拥有 L1–L4；L0 由独立
[Safety Plane](../terminology.md#term-safety-plane) 和平台适配实现。

| 层 | 责任 | 周期 | 典型实现 | 权威 |
| --- | --- | --- | --- | --- |
| 外部 L0 Safety/Servo | 局部互锁、固定反射和底层闭环 | μs–ms | RTOS、driver、PID、安全控制器 | AI Core 外部，只接受已批准包络 |
| L1 Fast Loop | 有界规则、确定性反应和局部估计 | ms–s | Finite-State Machine（FSM）、规则、小模型 | 只产生 [`ActionIntent`](../terminology.md#term-action-intent) |
| L2 Slow Loop | Goal 分解、检索、规划和模拟 | s–min/h | LLM、搜索、[World Model](../terminology.md#term-world-model) | 产生候选、proposal 和策略建议 |
| L3 Consolidation | 记忆巩固、语义/程序抽取 | 周期/空闲 | 异步任务、索引、训练候选 | 按既有权限运行 |
| L4 Development | 模型与 App 版本候选 | 天/版本 | trial、回滚、Factory | 必须走更新和验收门 |

Zephyr 可以提供独立 L0 + 有限 L1，并以本地状态机协调远端 L2 Slow
Loop 和受限 L4 Development/App-candidate 流程；
Linux/Windows [Full profile](../terminology.md#term-full-profile) 提供独立
L0 + L1–L4 AI Core。任何配置都不能让 L1/L2 绕过 L0 Safety Path；AI Core
不能把 Safety 视为自己的内部函数。

## 3. 总数据流

```text
Self State / Memory / Goals <---- Interoception / Sensors
Owner / Peer / Schedule requests
                    |
                    v
       Goal Formation / External Request Evaluation
                    |
                    v
       SensorSample -> StateEstimate
                    |
     Prediction / World Model / Prediction Error
                    |
           Attention / salience
                    |
         Global Cognitive Workspace
             /                  \
            v                    v
      Fast Loop             Slow Loop
      Rules / FSM        LLM / Search / Simulation
            \                  /
             v                v
         Action Selection & Arbitration
                    |
                    v
             Action Broker -> Services -> feedback
                    |                    |
                    +------ Receipt -----+
                         /       \
                 Memory Update    Affect/Drive Update
```

[Fast Loop](../terminology.md#term-fast-loop) 和
[Slow Loop](../terminology.md#term-slow-loop) 共享同一
[`CognitiveFrame`](../terminology.md#term-cognitive-frame)，但不相互阻塞：

- Fast Loop 始终可运行；
- Slow Loop 异步返回结果，带
  [goal epoch](../terminology.md#term-goal-epoch)、state revision 和 expiry；
- 过期/失配结果不得覆盖新状态；
- Slow Loop 故障时，Fast Loop 继续执行本地规则，固定 App 按自身依赖运行；
- Fast Loop 持续遇到高 novelty、uncertainty 或 conflict 时才升级到 Slow Loop。

## 4. Global Cognitive Workspace 与 Attention

[Global Cognitive Workspace](../terminology.md#term-global-workspace) 维护
有限的当前工作态，不是所有模块写入的黑板。建议使用以下
[`CognitiveFrame`](../terminology.md#term-cognitive-frame)：

```text
CognitiveFrame
  frame_id
  active_goals[]
  goal_origins[]
  goal_epoch
  experiment_profile_ref
  state_revision
  now / clock_quality
  attention_items[]
  perception_summary[]
  interoception_summary
  world_beliefs[]
  prediction_errors[]
  working_memory_refs[]
  affect_state
  app_operation_refs[]
  active_requests[]
  latest_receipts[]
  confidence / uncertainty
  resource_headroom
  safety_revision
```

### 4.1 `AttentionItem`

[`AttentionItem`](../terminology.md#term-attention-item) 是一个带来源、时效和
排序信息的候选引用：

```text
AttentionItem
  item_id
  source
  modality
  payload_digest
  timestamp
  freshness
  novelty
  uncertainty
  goal_relevance
  threat_level
  affect_weight
  resource_cost
  salience_score
```

[salience](../terminology.md#term-salience) 只决定谁进入下一轮 Workspace，
不决定谁有权执行。建议计算：

```text
salience = bounded(
    safety_priority
  + goal_relevance
  + novelty
  + prediction_error
  + uncertainty_reduction_value
  + urgency
  + bounded_affect_weight)
```

此打分仅用于可竞争的候选。Safety 事件、关键控制输入、物理 readback 确认
和 Broker 终态不依赖该排序。Workspace 可以引用这些事实；未被选入
Workspace 不影响原路径交付和查询。Affect 只允许有限权重，不能覆盖硬
优先级、capability、budget 或 profile policy。

I/O Attention policy 的替换点见
[Sensorimotor LLD](sensorimotor.md#51-模块化反馈与注意力)。
首批采用确定性规则；后续神经网络只替换候选选择与排序，不替代
采集、控制、物理确认或授权。

### 4.2 竞争与广播

- 多来源同时竞争有限 Workspace；
- 每一轮选择有界 `N` 项，未选项计入 dropped/overshadowed；
- 被选中项以 revision 广播给 Fast Loop、Slow Loop、Memory 和 Observability；
- 广播不授予动作；
- stale data 不能仅因先前 salience 高而无限驻留。

### 4.3 Goal 形成、冲突与外部请求

[self-directed goal](../terminology.md#term-self-directed-goal) 可以来自：

- 自身健康、能源、温度、存储和模型/网络依赖；
- 预测误差、学习缺口、失败恢复和能力改进；
- 未完成承诺、周期任务与已批准持续目标；
- 有界探索、交互关系和对新 App/工具的实验；
- Owner、用户、peer 或系统提交的
  [external request](../terminology.md#term-external-request)。

Goal 至少带 ID、origin、优先级来源、有效期、目标状态、约束、parent、
冲突集合和关闭原因。[goal origin](../terminology.md#term-goal-origin)
中的 `origin=SELF` 不自动高于或低于 `OWNER_REQUEST`；
真正排序只使用 Safety、当前承诺、profile/policy、风险、资源和目标一致性。
外部请求在进入 active goal 前必须记录 `ACCEPTED`、`NEGOTIATED`、
`DEFERRED`、`REJECTED` 或 `REPLACED_BY`，不得伪装成 Owner 命令或
`principal`。

Goal 冲突时，AI Core 先保留 Safety/稳态最低要求，再比较已有承诺、资源、
可逆性、预期学习价值与 deadline；不能删除冲突 history 来显示无冲突。
已采纳 Goal 的撤销必须传播 cancellation、lease expiry 和合适的停止状态，
但不撤销已发生效果。自发学习/探索目标不能绕过 data consent、外发、
App trial、物理 [permit envelope](../terminology.md#term-permit-envelope)
或独立 e-stop。

## 5. Fast Loop

Fast Loop 的目标是低延迟、可预测并可在 Slow Loop 离线时运行。

### 5.1 允许实现

- 有界 FSM / behavior tree / state chart；
- 固定规则与白名单；
- 小模型推理；
- 近期状态缓存；
- 局部
  [StateEstimate](../terminology.md#term-state-estimate)；
- 预先批准的感知—动作映射。

### 5.2 输入

Fast Loop 只读取：

- 当前 `CognitiveFrame`；
- 所需 App 操作的接口投影；
- 最近传感/Receipt；
- 当前 capability/safety revision；
- Interoception 快照；
- 有界 Affect/Drive 和
  [attention metadata](../terminology.md#term-attention-metadata) 字段。

它不得动态拉取任意历史或任意网络上下文；需要重型检索时升级 Slow Loop。

### 5.3 输出

Fast Loop 只产生
[`ActionIntent`](../terminology.md#term-action-intent)：

```text
ActionIntent
  intent_id
  goal_epoch
  state_revision
  ActionRequest candidate
  predicted_observation[]
  expiry
  confidence
  fallback
```

`predicted_observation` 是有 revision 和时效的
[Prediction](../terminology.md#term-prediction)，用于与
[feedback](../terminology.md#term-feedback) 比较，不是完成声明。

### 5.4 状态机

```text
IDLE -> MATCH -> VERIFY_ENVELOPE -> EXECUTE_INTENT
     -> WAIT_RECEIPT -> TERMINAL_RECEIPT_APPLIED
                     -> RECOVER / DEGRADED / ESCALATE
```

`TERMINAL_RECEIPT_APPLIED` 表示已消费终态
[Receipt](../terminology.md#term-receipt)，并按 `state`、`result`、`effect`
分别更新状态；`CONFIRMED` 只能是 `effect`，不是 Fast Loop 内部状态。
每一步都有 deadline、取消语义和最大重入次数。No-match、冲突、prediction
error 超限、capability revision 改变时进入 `ESCALATE_SLOW`。

### 5.5 Fast Loop 升级条件

至少在以下情形升级到 Slow Loop：

- 当前目标与状态没有匹配的本地规则；
- 多个候选互斥且 confidence 差距低；
- [prediction error](../terminology.md#term-prediction-error) 或传感
  [uncertainty](../terminology.md#term-uncertainty) 超过 profile 阈值；
- 需要跨多步/跨 App/跨设备规划；
- 需要解释、Factory、代码修改或新能力设计；
- 记忆检索或 owner 偏好不足；
- 安全、时钟或 Receipt 质量降低。

### 5.6 未知与降级

Slow Loop 不可用时：

- Fast Loop 继续按本地规则和现行策略提交动作；
- 固定功能按自身依赖继续；
- 新增风险高、探索型动作拒绝；
- device 进入 `COGNITIVE_DEGRADED`，但这不是 Safety fault；
- 不得伪造 Slow Loop 结果。

## 6. Slow Loop

Slow Loop 用于：

- 复杂/跨域目标分解；
- 读取语义、情景和程序记忆；
- [World Model](../terminology.md#term-world-model) 模拟和反事实比较；
- 代码/Factory/EDA/CAD 规划；
- 长期适应与生成 App 候选；
- 解释冲突、异常和多次失败。

### 6.1 输入预算

Slow Loop 每轮先创建只读 `ReasoningContext`：

- 明确 goal/permission envelope；
- bounded workspace；
- 显式允许的 memory result；
- DeviceState/capability snapshot；
- 可用工具及风险级；
- token/time/cost/network/output budget；
- safety/policy revision。

Secret、未授权记忆和完整私有目录不进入模型上下文。

### 6.2 输出

```text
PlanProposal
  plan_id / goal_epoch / base_state_revision
  steps[]
  alternatives[]
  evidence_requests[]
  memory_queries[]
  predicted_receipts[]
  uncertainty
  risk_level
  cancellation / fallback
  expires_at
```

[`PlanProposal`](../terminology.md#term-plan-proposal) 不执行。每一步转换为
[`ActionRequest`](../terminology.md#term-action-request) 前还要重新检查当前
revision、capability、budget 和 policy。

### 6.3 异步失配

Slow Loop 返回时比较：

- `goal_epoch`；
- `state_revision`；
- `safety_revision`；
- `capability_revision`；
- deadline/expiry；
- source/model identity。

任一变化超过允许容差，则结果只作建议或重新规划，不覆盖 Fast Loop 已选
动作。

### 6.4 Fast Loop 与 Slow Loop 交互

Fast Loop 可以发 `SlowRequest`。Slow Loop 可以更新长期优先级、记忆索引、
下次规划参数以及解释与监控策略。新 App 候选交由交付服务验证和试用；
AI Core 只通过受控调用使用已准入版本。

Slow Loop 不能在没有 Broker 的情况下直接抢占设备动作。

## 7. Action candidate 与仲裁

Action Selection 在多个候选之间执行有界比较和抑制。研究类比只在 §20
说明，不是运行合同。

每个 [`ActionCandidate`](../terminology.md#term-action-candidate) 必须声明：

```text
ActionCandidate
  source: FAST | SLOW | SAFETY
  goal_origin
  target
  action_request
  expected_outcome
  confidence
  predicted_cost
  deadline
  risk
  reversible
  conflict_set
  lease_id
```

仲裁顺序：

1. Safety 硬 veto / hard stop；
2. capability/policy/identity；
3. 当前 state revision、profile/permit epoch 与 target freshness；
4. 活跃目标、已发布承诺、资源冲突和互斥；
5. deadline/priority；
6. expected outcome、confidence、cost、uncertainty reduction；
7. 有界 affect 只做优先级偏置和探索/谨慎参数。

选中后签出本地 [`ActionLease`](../terminology.md#term-action-lease)。lease
超时、资源变化、goal epoch 变化或 safety revision 变化时都可以取消；
取消不会撤销已发生的物理效果。

## 8. 感知、World Model 与 prediction error

AI Core 维护三类估计：

1. **Device State**：App、任务、资源、健康、时钟、存储、网络和 I/O；
2. **World State**：环境、对象、其他设备、外部请求和制造状态；
3. **Self State**：内部目标、承诺、资源、负载、错误、温度、功耗、
   模型延迟和 Affect。

每个状态字段至少带：

- value 或 payload digest；
- source 和 sensor id；
- time/sequence；
- [confidence](../terminology.md#term-confidence) 和
  [uncertainty](../terminology.md#term-uncertainty)；
- [freshness](../terminology.md#term-freshness) deadline；
- calibration version；
- revision。

[World Model](../terminology.md#term-world-model) 对每个已批准 Action 输出
`predicted_observation`。Receipt 到达后，将
[Prediction](../terminology.md#term-prediction) 和真实
[feedback](../terminology.md#term-feedback) 比较：

- 小误差：更新状态估计；
- 中误差：进入校准或重试决策；
- 大误差或重复误差：暂停依赖该观测的动作请求，转 Slow Loop 诊断或进入
  `DEGRADED`；
- 已开始且可能有副作用但无真实反馈：Receipt 进入实际终态并保持
  `effect=UNKNOWN`，不凭世界模型自填 CONFIRMED；动作未开始或经独立契约
  证明无副作用时才可用 `effect=NONE`。

详见 [Sensorimotor LLD](sensorimotor.md)。

### 8.1 预测用途澄清

上文描述已准入动作的反馈比较；规划阶段还可以对未获执行权的候选做预测，
二者按 [Sensorimotor 预测用途](sensorimotor.md#81-预测角色与用途)
分别绑定。比较必须使用实际提交对应的预测；转换或限幅使其失效时，
显式重建或标为不适用，不能拿未执行候选计算实际控制误差。
采样、关键反馈及独立保护不等待终态 Receipt；已终结动作的迟到反馈只
关联追加，不能改写终态或自动重试未知非幂等效果。

## 9. Interoception、Affect 与 Drive

[Affect/Drive](../terminology.md#term-affect) 是内部调制状态，用于调整
排序、采样和恢复策略。它不表示机器获得人类情绪：

- valence：当前状态对内置偏好/目标的偏差；
- arousal/urgency：需要多快响应；
- novelty/uncertainty：需要多少探索或检查；
- energy/fatigue：资源余量与恢复压力；
- social/interaction relevance：用户/对端交互的上下文相关性。

输入包括：

- 安全余量、温度、功耗、存储、网络、模型延迟；
- 反复错误、恢复次数、`effect=UNKNOWN`/timeout；
- Owner/peer 请求的协商结果和既有承诺；
- 目标达成情况与动作结果偏差；
- 经过同意的 memory/episodic signal。

Affect/Drive 只能：

- 调节 salience；
- 调整模型预算/采样/验证强度；
- 建议更谨慎或更积极探索；
- 影响沟通语气和 memory consolidation priority；
- 触发主动观察，而非直接执行。

Affect/Drive 不得：

- 赋予权限；
- 修改 safety/capability/policy/profile；
- 将 `effect=UNKNOWN` 改为 CONFIRMED；
- 改写验收判据；
- 绕过 Action Broker；
- 将外部请求视为默认命令；
- 单独决定部署、物理制造或复制。

详见 [Affect/Drive LLD](affect.md)。

## 10. Memory 系统

AI Core 使用分离记忆，而不是把所有数据塞入一个上下文。

| 记忆 | 寿命 | 典型内容 | 写入者 | 用途 |
| --- | --- | --- | --- | --- |
| Sensory Buffer | ms–s | 原始/预处理帧摘要 | Sensor Adapter | 即时融合与反馈 |
| Working Memory | 当前轮 | `CognitiveFrame`、active goal/plan | Cognitive Loop | 当前推理 |
| Episodic Memory | 可配置 | 事件、因果、Action/Receipt | Memory Service | 复盘与案例检索 |
| Semantic Memory | 长期 | 实体、关系、设备/用户偏好 | Consolidator | 结构化知识 |
| Procedural Memory | 长期 | 操作步骤、规则版本、参数引用 | 巩固与经批准的更新 | 规划与复用 |
| [World Model](../terminology.md#term-world-model) | 版本化 | 转移、状态预测、误差模型 | Learner | 模拟与预测 |
| Affect Tags | 与条目绑定 | valence/arousal/novelty | Affect service | 检索/巩固偏置 |
| Audit/Evidence | 策略保留 | 请求、执行、产物、拒绝 | Broker/observability | 审计，不供模型随意改 |

每次 memory write 都必须声明 source、consent、category、retention、index
policy、tombstone/delete semantics 和 derivation relationship。

### 10.1 Consolidation

后台 Consolidation 只读取稳定 `CognitiveFrame`、Receipt 和已批准 experience：

```text
working -> candidate episodic
episode  -> semantic extraction
episode  -> candidate procedure record
procedure -> validation -> versioned memory record
```

Consolidation 失败、删除竞态、模型失配必须显式，不得从 derived index
重新 resurrect 已删除内容。Affect 只影响巩固优先级，不决定保留许可。

详见 [Storage/Memory LLD](storage-memory.md)。

## 11. 学习与适应

允许四类学习：

1. **运行期短期适应**：缓存、阈值估计、上下文回放，不改变安全或 ABI。
2. **App 与参数候选**：设备可根据自发 Goal 生成候选版本。Experiment
   Profile 可按预批准验证策略自动试用、晋升或回滚；Production Profile
   仍要求对应独立批准。
3. **发展期模型更新**：离线/Factory 训练，分别验证产物、来源、数据、
   权限、资源和目标平台。
4. **协作与交互学习**：从请求被接受、拒绝、协商及任务结果中学习，但
   不把“更服从特定请求者”写入权限或 Safety policy。

禁止：

- 在线修改 safety/policy/capability；
- 从 affect 或 reward 自行扩大权力；
- 以“运行时间长”替代真实验收；
- 删除失败经历来改善统计；
- 把用户交互数据无同意纳入训练。

实验环境自动晋升只适用于模型生成的实验 Lua/App 或明确纳入 profile 的
参数。它不得自动修改 L0、host、driver、Broker、Safety、trust root、profile
本身或生产 stable slot。每次自动晋升都要有独立验证器、rollback anchor、
资源预算和 Receipt/evidence。

## 12. 时序、并发与过载

| 模块 | 调度 | 过载策略 |
| --- | --- | --- |
| Sensor/State | 固定周期/事件 | 降采样、记录丢失、保留 Safety 输入 |
| Fast Loop | 高优先级有界周期 | 只保留当前高优先候选 |
| Slow Loop | 独立队列/worker | 取消、分页、降模型 |
| Workspace | 单轮有界选择 | salience top-N、dropped 计数 |
| Memory/Index | 后台 | 降低批量、延迟，不阻塞 Fast Loop |
| Affect/Drive | 单 writer tick | clamp/skip + stale 标记 |
| Action Broker | 独立锁/预算 | fail-closed、未知不重试 |

每个模块提供：

- `revision`；
- `last_update`；
- `freshness_ttl`；
- `quality/confidence`；
- `overrun/dropped`；
- `cancel`；
- `health`。

## 13. `ModelAdapter`

[`ModelAdapter`](../terminology.md#term-model-adapter) 接口：

```text
start(session)
invoke(context, budget, tools, deadline)
cancel(session)
status(session)
receipt(session)
```

返回至少：

- structured proposal；
- model/engine/version；
- token/cost usage；
- uncertainty/confidence if provided；
- evidence refs；
- 动作候选，包括 App 操作与所需参数；
- finish reason。

AI Core 将模型提出的候选转换为结构化 `ActionRequest`，由 Action Broker
逐项裁决。Zephyr 的调用可以由远端模型完成计算，但本地仍固定 goal
origin、Experiment Profile、输入 data class、deadline、cancel token 和输出
schema；开放实验网络只放宽端点连接，不允许模型读取未获准数据或 Secret。

### 13.1 计算角色与后端

[模型角色](../terminology.md#term-model-role)是可单独验证的计算职责，
不是新平面或必需的新进程：

| 角色 | 输入 | 结果及语义所有者 |
| --- | --- | --- |
| 非安全状态估计 | 校验过的观测与有界历史 | Sensorimotor 的 StateEstimate |
| 前向预测 | 状态、观测窗口、待评估动作 | Sensorimotor 的 Prediction |
| 动作提案 | 目标、状态及可用操作投影 | AI Core 的 ActionIntent |
| 高层规划 | ReasoningContext 与获准检索结果 | AI Core 的 PlanProposal |

同一后端可以联合预测与提案，但 host 必须分别验证各结果的合同。只提供
动作的模型不能作为预测器，生成视频不能当成数值力预测，更不能作为
readback。Sensorimotor 拥有估计与预测的数值、来源、窗口语义；AI Core
负责选取获准实现和编排，不重新定义传感合同。

[`ModelCapability`](../terminology.md#term-model-capability)是实现的功能
描述，不是执行授权。可信装配配置至少绑定：

- 支持的角色、输入/输出 schema 与版本；
- 必需/可选模态、窗口长度及最大输入/输出容量；
- 模型与[模型数据变换](../terminology.md#term-model-transform)的版本/
  摘要、所需设备与动作表示；
- 无状态或有状态、初始化/重置条件、取消能力与未完成工作的清理条件；
- 本地/隔离/远端部署要求、内存与推理预算、外发数据类别及可用性。

描述由配置和验证结果确定，不信任模型自报支持的角色、费用或安全性。
首版只装配所需角色，规则同样可以实现角色；不要求部署神经网络、训练器、
云服务或统一插件 ABI。不能匹配必需输入/版本时拒绝调用，不自动换供应商。

会话 API 只管理推理生命周期。`receipt(session)` 返回的推理调用结果不能
代替下游设备 Action 的 Receipt；两者以各自请求关联，外发、费用或效果
由对应受控调用记录。模型内的工具请求仍须变成候选并经 Broker 准入。
不要求规则估计器伪装成有 token 的聊天会话。

### 13.2 结果接纳、状态与替换

每次调用固定输入快照、角色、适用的目标 epoch、所依赖的状态/校准/接口版本、
后端实例 generation、deadline 和输出上限。结果返回后由 host 检查：

1. 关联与 generation 匹配，调用未取消、过期或被新调用取代；
2. 必需字段、维度、单位/坐标和有限数值符合该角色合同；
3. 规划/动作候选依赖状态仍按 §6.3 合格；估计/预测按 Sensorimotor 的
   输入有效性合同检查；当前安全、授权与预算仍允许后续请求；
4. 不确定性按 schema 表达；没有提供时保留显式未知，不伪造 confidence。

不同模型的 confidence 不得无校准地比较或作为自动切换资格。
不合格结果标记拒绝原因，不覆盖当前状态、不进入 Action 投递。
每个后端必须有最大在途数、队列与输出上限；超限显式拒绝，旧结果不能
作为新结果填充。取消后仍可能运行的服务必须保留清理/用量对账责任。

[模型内部状态](../terminology.md#term-model-state)属于适配实例。模型、
处理器、设备绑定变化，或输入历史断裂且超出声明容差时，按合同重置/
重新建立窗口或拒绝；不得把旧 latent 直接交给新模型。初始化未完成不能
发布为可用结果。源观测 revision 与配置 revision 分别比较，不把正常
采样更新等同于模型更新；具体依赖比较规则不能由模型输出临时放宽。

后端替换复用 [App Manager](app-manager.md) 的受管实例或平台 worker
端口，以及 [Update/Delivery](update-delivery.md#model-upgrade) 的资格。
首版冷切换，不创建第二个模型运行管理器。[影子评估](../terminology.md#term-shadow-evaluation)
只在获准输入上记录派生结果，禁止提交其工具/动作候选；资源超限时停止
影子工作，不挤占固定控制。

未来外部工具可以通过 MCP 等协议投影到现有操作发现与 Broker 边界。
协议能力协商、描述、工具注解和远端成功标记不是本地权限或效果证据。
默认不授予反向调用、采样或全上下文访问；每种扩展须单独批准与限额。

本节的负测包括：角色不支持、缺必需模态、非有限数值、旧代际结果、取消
后迟到结果、缓存不兼容、预算耗尽、远端断链与影子候选试图进入执行面。
模型关闭时，原有规则与 L0 仍按自身依赖运行；无合格 fallback 则拒绝相关
功能，不能退到任意 shell 或伪造推理结果。

## 14. Fast Loop / Slow Loop 模式切换

建议三个运行模式：

| 模式 | Fast | Slow | 使用 |
| --- | --- | --- | --- |
| Control | on | off | 离线、紧急和 Zephyr 最小配置 |
| Assisted | on | local/remote on | 常规 Full profile |
| Development | on | on + exploration | Factory/仿真，不直连生产物理 |
| Experiment | on | local/remote on + App evolution | 仅明确 Experiment Profile；可在独立 permit envelope 内使用物理能力 |

模式切换必须：

- 不改变 safety/policy；
- 不能通过模式切换扩大 Experiment Profile、数据类别或网络/物理包络；
- 对在飞请求明确 cancel/lease 处理；
- 清理旧 plan 的 goal epoch；
- 保留模式变更审计。

## 15. 平台差异

### Zephyr Core-Lite

- 固定 Fast Loop、有限状态和可选小模型；
- Workspace/Memory 常量有界；
- CL-2 可协调受控远端 L2 Slow/L4 Development；本地只做有界上下文、请求、
  cancel、结果校验和 Goal/Receipt 关联；
- sensor/actuator feedback 首选本机低延迟；
- Experiment Profile 可让模型生成 Lua App 候选并请求自动 trial；
- 不运行任意 Agent shell。

### Linux/Windows Full

- 多 worker、隔离 model/tool runtime；
- 完整 Slow Loop、Memory/Index/Factory；
- 文件/命令工具受 Linux/Windows 沙箱；
- 可同时运行多个 App，但能力和配额独立。

## 16. 失败与恢复

| 故障 | 处理 |
| --- | --- |
| Sensor stale | 标 unknown；停止依赖该读数的动作；Fast 降级 |
| Model timeout | 取消 Slow；Fast 按既有策略继续 |
| Memory unavailable | 只用 current frame；禁止依赖丢失历史 |
| Affect stale/off | 使用中性有限状态，不影响安全/权限 |
| Workspace overflow | 保留 priority top-N；dropped 计数 |
| Broker unavailable | 不执行新动作；只做只读观测 |
| Receipt `effect=UNKNOWN` | 保守查询和 reconcile，不自动重试非幂等 |
| Goal revision change | old plan expiry/replan |
| Repeated prediction error | 暂停依赖该观测的动作请求，转 Slow Loop 诊断 |

## 17. 安全不变量

- V1：Fast Loop 与 Slow Loop 共享同一 Action Broker。
- V2：Affect/Drive 与模型不修改 principal、capability、policy 或 Safety。
- V3：Safety Path 可以拒绝任意认知候选。
- V4：每个 `PlanProposal`/`ActionIntent` 都有 goal/state/safety revision。
- V5：`effect=UNKNOWN` 不被模型、World Model 或 Affect/Drive 改为
  `CONFIRMED`。
- V6：感知/记忆数据带来源、时间、置信度和删除关系。
- V7：Owner/peer/source 只提供 goal origin，不改变 Broker 权限或默认优先级。
- V8：AI Core 可以自发生成目标和 App 候选，但 Experiment Profile 不能
  泄漏到 Production Profile，且模型生成代码不能修改 host/L0/Safety。
- V9：学习只生成候选版本；自动试用/晋升只消费有效 Experiment policy，
  生产 App 和参数仍由对应交付与验证流程处理。
- V10：Secret 不进入 workspace、model context、memory 或 log。
- V11：Fast Loop 必须在 Slow Loop 不可用时可解释地降级。
- V12：Affect/Drive 关闭或损坏不破坏基础 control。

## 19. 验收

### 功能

- Fast Loop 在 Slow Loop unavailable 时可以完成获准固定任务。
- `PlanProposal` 只经 Broker 产生副作用。
- stale plan/receipt/prediction 被拒绝。
- 多目标和冲突候选可解释地仲裁。
- memory 或 Affect/Drive off 不破坏控制。
- self goal、Owner/peer request 具有同一评估入口；来源不默认改变优先级。
- Experiment Profile 过期、撤销或越界时新 Goal 不获得自动执行资格。

### 安全

- prompt/peer injection 不改变 capability；
- Affect/Drive 高值不能提升 Action level；
- World Model prediction 不确认物理效果；
- Slow Loop output 不覆盖新 safety/capability revision；
- learning candidate 只能经有效 Profile/Update policy 进入试用，不越过生产资格。

### 性能

按平台冻结并实测：

- sensor-to-Fast-Loop-intent latency；
- Slow Loop queue latency 和 cancel；
- Workspace overflow/drop；
- memory retrieval p50/p95/p99；
- prediction-to-feedback deadline；
- crash recovery。

## 20. 研究依据

以下资料只支持术语和功能边界的工程解释，不增加权限、状态或产品承诺。

- 双过程研究支持“快自动/慢控制”的功能区分，但不应简化为两块解剖模块：
  [Dual-process meta-analysis](https://www.mdpi.com/resolver?pii=brainsci14010101)
- 层级预测处理把感知、动作和预测误差纳入一个闭环：
  [predictive active inference review](https://pmc.ncbi.nlm.nih.gov/articles/PMC13687259/)
- 分层运动控制支持高层目标与低层半自治反馈并存：
  [Hierarchical motor control](https://pmc.ncbi.nlm.nih.gov/articles/PMC6889345/)
- 小脑前向模型支持命令→预测→真实反馈比较：
  [Cerebellum, predictions and errors](https://pmc.ncbi.nlm.nih.gov/articles/PMC6340992/)
- 基底节研究支持竞争动作的选择与抑制，可作为 Action Arbitration 类比：
  [Basal ganglia action selection](https://pmc.ncbi.nlm.nih.gov/articles/PMC5815934/)
- ACT-R 明确区分 declarative/procedural memory；
  [ACT-R introduction](https://act-r.psy.cmu.edu/book/Chapter1/index.html)
- Soar 提供 working/episodic/semantic/procedural memory 的工程先例：
  [Soar architecture](https://soar.eecs.umich.edu/home/About/)
- DPT-Agent 等研究展示 FSM Fast Loop + LLM Slow Loop 的异步协作，但其实现
  仍只是参考，不是项目依赖：
  [DPT-Agent](https://arxiv.org/pdf/2502.11882)

模型接口与行为研究参考：

- [ReAct](https://arxiv.org/abs/2210.03629) 与
  [SayCan](https://arxiv.org/abs/2204.01691)支持规划、技能与反馈分工，
  不提供本地授权或物理确认。
- [openpi 输入/输出变换](https://github.com/Physical-Intelligence/openpi/blob/main/src/openpi/policies/libero_policy.py)
  与 [GR00T 本体配置](https://github.com/NVIDIA/Isaac-GR00T/blob/main/getting_started/finetune_new_embodiment.md)
  表明处理器、动作表示和本体须匹配；不能仅按 tensor shape 互换。
- [MCP 架构](https://modelcontextprotocol.io/specification/2025-11-25/architecture)
  只作为可选外部工具适配依据，不成为本地运行时或授权协议。

## 21. 未决项

1. Fast Loop 的权威实现：FSM、behavior tree、编译 policy 或小模型组合。
2. Workspace 每轮大小、salience 权重和过载数值。
3. 具体模型、端点、混合策略和 Zephyr 远端协调资源；Zephyr 可调用远端
   Slow Loop 已确定，具体供应与弹性仍未实现。
4. World Model 的最低形态：确定性状态转移、概率模型或学习模型。
5. Affect/Drive 向量维度与产品语义。
6. 何种 Memory 可进入何种模型上下文。
7. Experiment App 候选自动 trial/promotion 的指标、时长和参数回滚边界。
8. Zephyr 远端 Slow 的开放实验网络、取消、成本和停止时限。

## 22. 开发进度

| 项目 | 状态 |
| --- | --- |
| 文档写作体感 | 已获所有者批准；只处理 1 处明确翻案腔，运行语义未改变 |
| LLD 术语与语义边界 | T2 已获所有者批准；未实现 |
| 模型角色、后端与状态替换 | 已获所有者批准；未实现 |
| 自发 Goal、外部请求协商与实验自主边界 | 已获所有者批准；未实现 |
| 实现 | 未开始 |
| 实现验证与验收 | 未开始 |
