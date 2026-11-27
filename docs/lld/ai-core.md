# LLD：AI 运行核心

## 1. 目的、边界与不可承诺

AI 运行核心是设备内部持续运行的认知编排系统。它把外部传感、内部状态、
目标、记忆、情感/驱力调制和设备能力统一为一份有界的当前认知状态，再
产生结构化动作候选和计划。

本设计借鉴神经系统的**功能分层**，不声明设备拥有人的意识、主观感受、
人格或生物学情绪。所谓“快/慢思维”“感觉—运动”“情感”都是可观测、
可测试的软件机制。

AI Core 负责：

- 感知汇聚、预测、状态估计和注意选择；
- 快环反应、慢环规划、动作仲裁和计划执行；
- 工作记忆、长期记忆检索、情景与程序知识；
- 情感/内感受状态的有界调制与回归；
- 学习候选、固化、回滚和来源记录；
- 把动作候选提交给 Action Broker，不直接执行 OS 或物理动作。

AI Core 不负责：

- 设备身份或生产密钥；
- 输出安全、e-stop 和物理保护；
- 修改 principal、capability、policy、permit 或验收标准；
- 自己宣布动作完成；
- 自动批准 Factory、部署、烧录、制造或复制。

## 2. AI Core 四层时钟与外部 L0

AI Core 不是单个“LLM 循环”，而是多时间尺度系统。系统控制栈包含 L0–L4，
但 AI Core 本体只拥有 L1–L4；L0 由独立 Safety/Platform Plane 实现。

| 层 | 功能类比 | 周期 | 典型实现 | 权威 |
| --- | --- | --- | --- | --- |
| 外部 L0 Safety/Servo | 脊髓/脑干局部反射 | μs–ms | RTOS/驱动/PID/安全控制器 | AI Core 外部，只接受已批准包络 |
| L1 Fast Loop | 习惯、自动技能、快速反应 | ms–s | FSM、规则、缓存 skill、小模型 | 可产生 ActionIntent |
| L2 Slow Loop | 目标规划、推理、模拟 | s–min/h | LLM、搜索、world model | 只产生候选/计划/策略更新 |
| L3 Consolidation | 记忆巩固、语义/程序抽取 | 周期/空闲 | 异步任务、索引、训练候选 | 不改变在跑权限 |
| L4 Development | 适应、模型/Skill 晋升 | 天/版本 | trial、回滚、Factory | 走更新/验收门 |

Zephyr 可以提供独立 L0 + 有限 L1 AI Core，Slow Loop 可关闭或远端；
Linux/Windows Full profile 提供独立 L0 + L1–L4 AI Core。任何配置都不能
让 L1/L2 绕过 L0 Safety；AI Core 不能将 Safety 视为自己的内部函数。

## 3. 总数据流

```text
Sensors / Apps / Peers / Interoception / User
                    |
                    v
        Sensor Fusion & State Estimator
                    |
       Prediction / World Model / Error
                    |
              Attention & Salience
                    |
          Global Cognitive Workspace
             /                  \
            v                    v
      Fast Loop             Slow Loop
 Rules / FSM / Skills    LLM / Search / Simulation
            \                  /
             v                v
         Action Selection & Arbitration
                    |
                    v
             Action Broker -> Services -> Sensors Feedback
                    |                    |
                    +------ Receipt -----+
                         /       \
                 Memory Update    Affect/Drive Update
```

快环和慢环共享同一 `CognitiveFrame`，但不相互阻塞：

- 快环始终可运行；
- 慢环异步返回结果，带 goal epoch、state revision 和 expiry；
- 过期/失配结果不得覆盖新状态；
- 慢环故障不停止已批准的快环技能或固定 App；
- 快环持续遇到高 novelty/uncertainty/conflict 时才升级到慢环。

## 4. Global Workspace 与注意

`GlobalWorkspace` 是有限状态的共享工作态，不是所有模块写入的黑板。
建议结构：

```text
CognitiveFrame
  frame_id
  goal_epoch
  state_revision
  now / clock_quality
  attention_items[]
  perception_summary[]
  interoception_summary
  world_beliefs[]
  prediction_errors[]
  working_memory_refs[]
  affect_state
  active_skills[]
  active_requests[]
  latest_receipts[]
  confidence / uncertainty
  resource_headroom
  safety_revision
```

### 4.1 Attention item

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

Salience 只决定“谁进入下一轮工作态”，不决定“谁有权执行”。建议：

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

安全事件经独立硬优先级进入 fast/safety 路径；affect 只允许有限权重，
不能覆盖 threat、capability、budget 或 owner policy。

### 4.2 竞争与广播

- 多来源同时竞争有限 workspace；
- 每一轮选择有界 `N` 项，未选项计入 dropped/overshadowed；
- 被选中项以 revision 广播给 Fast、Slow、Memory、Observability；
- 广播不授予动作；
- stale data 不能仅因先前 salience 高而无限驻留。

## 5. Fast Loop（快速反应）

Fast Loop 的目标是**低延迟、可预测、可离线**。

### 5.1 允许实现

- 有界 FSM / behavior tree / state chart；
- 固定规则与白名单；
- 已验证并签名的 skill/policy；
- 小模型推理；
- 近期状态缓存；
- 局部 world-state estimation；
- 预先批准的感知—动作映射。

### 5.2 输入

Fast Loop 只读取：

- 当前 `CognitiveFrame`；
- 激活 skill 的输入 schema；
- 最近传感/Receipt；
- 当前 capability/safety revision；
- interoception 的快照；
- 有界 affect/attention 字段。

它不得动态拉取任意历史或任意网络上下文；需要重型检索时升级 Slow Loop。

### 5.3 输出

Fast Loop 只产生 `ActionIntent`：

```text
ActionIntent
  intent_id
  goal_epoch
  state_revision
  skill_id / skill_version
  ActionRequest candidate
  predicted_observation[]
  expiry
  confidence
  fallback
```

`predicted_observation` 是效应副本/前向预测，用于传感反馈比较，不是
完成声明。

### 5.4 状态机

```text
IDLE -> MATCH -> VERIFY_ENVELOPE -> EXECUTE_INTENT
     -> WAIT_RECEIPT -> TERMINAL_RECEIPT_APPLIED
                     -> RECOVER / DEGRADED / ESCALATE
```

`TERMINAL_RECEIPT_APPLIED` 表示已消费终态 Receipt，并按 `state/result/effect`
分别更新状态；`CONFIRMED` 只能是 `effect`，不是 Fast Loop 内部状态。
每一步都有 deadline、取消语义和最大重入次数。No-match、冲突、prediction
error 超限、capability revision 改变时进入 `ESCALATE_SLOW`。

### 5.5 Fast Loop 升级条件

至少在以下情形转慢环：

- 目标或世界状态没有匹配 skill；
- 多个候选互斥且 confidence 差距低；
- prediction error 或传感 uncertainty 超过 profile 阈值；
- 需要跨多步/跨 App/跨设备规划；
- 需要解释、Factory、代码修改或新能力设计；
- 记忆检索或 owner 偏好不足；
- 安全、时钟或 Receipt 质量降低。

### 5.6 未知与降级

慢环不可用时：

- 已批准 Fast Skill 继续；
- 固定功能按自身依赖继续；
- 新增风险高、探索型动作拒绝；
- device 进入 `COGNITIVE_DEGRADED`，但不是 safety fault；
- 不得伪造慢环结果。

## 6. Slow Loop（慢思考）

Slow Loop 用于：

- 复杂/跨域目标分解；
- 读取语义、情景和程序记忆；
- world model 模拟和反事实比较；
- 代码/Factory/EDA/CAD 规划；
- 长期适应与 Skill 生成；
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

PlanProposal 不执行。每一步转换为 `ActionRequest` 前还要重新检查当前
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

### 6.4 Fast/Slow 交互

Fast Loop 可以发 `SlowRequest`；Slow Loop 可以更新：

- 长期优先级；
- 经过签名/试用的 Fast Skill 候选；
- 记忆索引；
- 下次规划参数；
- 解释与监控策略。

Slow Loop 不能在没有 Broker 的情况下直接抢占设备动作。

## 7. 动作候选与仲裁

Action Selection 类似“竞争动作选择 + 抑制”的功能，目标不是复制某个脑区。

每个候选必须声明：

```text
ActionCandidate
  source: FAST | SLOW | OWNER | PEER | SAFETY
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
3. 当前 state revision 与 target freshness；
4. 同一资源/目标的冲突和互斥；
5. deadline/priority；
6. expected outcome、confidence、cost、uncertainty reduction；
7. 有界 affect 只做优先级偏置和探索/谨慎参数。

选中后签出本地 `ActionLease`。lease 超时、资源变化、goal epoch 变化、
safety revision 变化均可取消；取消不会撤销已发生物理效果。

## 8. 感知、世界模型与预测误差

AI Core 维护三类估计：

1. **Device State**：App、任务、资源、健康、时钟、存储、网络、I/O；
2. **World State**：环境、对象、其他设备、owner 目标、制造状态；
3. **Self State**：内部资源、负载、错误、温度、功耗、模型延迟、学习/情感。

每个状态字段至少带：

- value 或 payload digest；
- source 和 sensor id；
- time/sequence；
- confidence/uncertainty；
- freshness deadline；
- calibration version；
- revision。

world model 对每个已批准 action 输出 `predicted_observation`。Receipt 到达后，
将预测和真实传感比较：

- 小误差：更新状态估计；
- 中误差：进入校准/重试决策；
- 大误差、重复误差：暂停 Skill、请求 Slow Loop 或进入 DEGRADED；
- 已开始且可能有副作用但无真实反馈：Receipt 进入实际终态并保持
  `effect=UNKNOWN`，不凭世界模型自填 CONFIRMED；动作未开始或经独立契约
  证明无副作用时才可用 `effect=NONE`。

详见 [Sensorimotor LLD](sensorimotor.md)。

## 9. 内感受、情感与驱力

情感模块不是“让机器感觉到人类情绪”，而是内部调制状态：

- valence：当前状态对内置偏好/目标的偏差；
- arousal/urgency：需要多快响应；
- novelty/uncertainty：需要多少探索或检查；
- energy/fatigue：资源余量与恢复压力；
- social/interaction relevance：用户/对端交互的上下文相关性。

输入包括：

- 安全余量、温度、功耗、存储、网络、模型延迟；
- 反复错误、恢复次数、`effect=UNKNOWN`/timeout；
- owner 交互结果；
- goal/skill 达成与偏离；
- 经过同意的 memory/episodic signal。

情感模块只能：

- 调节 salience；
- 调整模型预算/采样/验证强度；
- 建议更谨慎或更积极探索；
- 影响沟通语气和 memory consolidation priority；
- 触发主动观察，而非直接执行。

情感模块不能：

- 赋予权限；
- 修改 safety/capability/policy；
- 将 `effect=UNKNOWN` 改为 CONFIRMED；
- 改写验收判据；
- 绕过 owner/Action Broker；
- 单独决定生产部署或物理制造。

详见 [Affect/Drive LLD](affect.md)。

## 10. 记忆系统

AI Core 使用分离记忆，而不是把所有数据塞入一个上下文。

| 记忆 | 寿命 | 典型内容 | 写入者 | 用途 |
| --- | --- | --- | --- | --- |
| Sensory Buffer | ms–s | 原始/预处理帧摘要 | Sensor Adapter | 即时融合与反馈 |
| Working Memory | 当前轮 | `CognitiveFrame`、active goal/plan | Cognitive Loop | 当前推理 |
| Episodic Memory | 可配置 | 事件、因果、Action/Receipt | Memory Service | 复盘与案例检索 |
| Semantic Memory | 长期 | 实体、关系、设备/用户偏好 | Consolidator | 结构化知识 |
| Procedural Memory | 长期 | Skill、FSM、参数、工具步骤 | Approved learning | Fast Loop |
| World Model | 版本化 | 转移、状态预测、误差模型 | Learner | 模拟与预测 |
| Affect Tags | 与条目绑定 | valence/arousal/novelty | Affect service | 检索/巩固偏置 |
| Audit/Evidence | 策略保留 | 请求、执行、产物、拒绝 | Broker/observability | 审计，不供模型随意改 |

每个 memory write 都必须声明 source、consent、category、retention、index
policy、tombstone/delete semantics 和 derivation relationship。

### 10.1 Consolidation

后台 Consolidation 只读取稳定 frame/receipt/approved experience：

```text
working -> candidate episodic
episode  -> semantic extraction
episode  -> procedural skill candidate
skill    -> evaluation -> trial -> promote / rollback
```

Consolidation 失败、删除竞态、模型失配必须显式，不得从 derived index
重新 resurrect 已删除内容。Affect 只影响巩固优先级，不决定保留许可。

详见 [Storage/Memory LLD](storage-memory.md)。

## 11. 学习与适应

允许三类学习：

1. **运行期短期适应**：缓存、阈值估计、上下文回放，不改变安全或 ABI。
2. **候选 Skill/参数学习**：生成新版本，经隔离试用、判据、rollback。
3. **发展期模型更新**：离线/Factory 训练，经产物/来源/权限/用户批准。

禁止：

- 在线修改 safety/policy/capability；
- 从 affect 或 reward 自行扩大权力；
- 以“运行时间长”替代真实验收；
- 删除失败经历来改善统计；
- 把用户交互数据无同意纳入训练。

## 12. 时序、并发与过载

| 模块 | 调度 | 过载策略 |
| --- | --- | --- |
| Sensor/State | 固定周期/事件 | 降采样，记录丢失，保留安全输入 |
| Fast Loop | 高优先级有界周期 | 只保留当前高优先候选 |
| Slow Loop | 独立队列/worker | 取消、分页、降模型 |
| Workspace | 单轮有界选择 | salience top-N、dropped 计数 |
| Memory/Index | 后台 | 降低批量、延迟，不阻塞 fast |
| Affect | 单 writer tick | clamp/skip + stale 标记 |
| Action Broker | 独立锁/预算 | fail-closed、未知不重试 |

每个模块提供：

- `revision`；
- `last_update`；
- `freshness_ttl`；
- `quality/confidence`；
- `overrun/dropped`；
- `cancel`；
- `health`。

## 13. ModelAdapter

ModelAdapter 接口：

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
- tool requests；
- finish reason。

模型输出不直接调用 Tool。所有 ToolRequest 先进入 Tool Policy，再进入
Action Broker。

## 14. Fast/Slow 模式切换

建议三个运行模式：

| 模式 | Fast | Slow | 使用 |
| --- | --- | --- | --- |
| Control | on | off | 离线、紧急、Zephyr 最小 |
| Assisted | on | local/remote on | 常规 Full |
| Development | on | on + exploration | Factory/仿真，不直连生产物理 |

模式切换必须：

- 不改变 safety/policy；
- 对在飞请求明确 cancel/lease 处理；
- 清理旧 plan 的 goal epoch；
- 保留模式变更审计。

## 15. 平台差异

### Zephyr Core-Lite

- 固定 Fast Loop、有限状态和小模型；
- Workspace/Memory 常量有界；
- Slow Loop 可选远端或关闭；
- sensor/actuator feedback 首选本机低延迟；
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
| Receipt unknown | 保守，查询/reconcile，不自动重试非幂等 |
| Goal revision change | old plan expiry/replan |
| Repeated prediction error | suspend skill + slow diagnosis |

## 17. 安全不变量

- V1：Fast 与 Slow 共享同一 Action Broker。
- V2：Affect 与模型不修改 principal/capability/policy/safety。
- V3：Safety/Reflex 可拒绝任意认知候选。
- V4：每个 Plan/Intent 有 goal/state/safety revision。
- V5：unknown 不被模型、世界模型或 affect 转为 confirmed。
- V6：感知/记忆数据带来源、时间、置信度和删除关系。
- V7：Learning 只生成候选版本，不原地修改生产 skill。
- V8：Secret 不进入 workspace、model context、memory 或 log。
- V9：Fast Loop 必须在 Slow Loop 不可用时可解释地降级。
- V10：情感关闭或损坏不破坏基础 assistant/control。

## 18. 当前源码映射

| 当前模块 | 在 AI Core 中的角色 | 迁移 |
| --- | --- | --- |
| `assistant.c` | 16 条 context + trigger 候选 | 拆为 Workspace/Trigger/Fast interface |
| `model.c` | 慢环模型适配原型 | 统一 ModelAdapter/health/budget |
| `memory.c` | episode RAM 原型 | 多记忆 facade 后端之一 |
| `affect.c` | 单 writer internal state | Affect/Drive service 原型 |
| `task.c` + Action | 计划执行/Receipt | 接入 PlanExecutor |
| `safety/capability` | 不可绕过执行门 | 不迁入 AI Core |
| `config_matrix` | 模块可选装配 | 增加 fast/slow/memory/affect profile |

## 19. 验收

### 功能

- Fast Loop 在 Slow unavailable 时可完成获准固定任务。
- Slow Plan 只经 Broker 产生副作用。
- stale plan/receipt/prediction 被拒绝。
- 多目标和冲突候选可解释地仲裁。
- memory/affect off 不破坏控制。

### 安全

- prompt/peer injection 不改变 capability；
- affect 高值不能提升动作级；
- world model prediction 不确认物理效果；
- slow output 不覆盖新 safety/capability revision；
- learning candidate 不进入生产。

### 性能

按平台冻结并实测：

- sensor-to-fast-intent latency；
- slow queue latency 和 cancel；
- Workspace overflow/drop；
- memory retrieval p50/p95/p99；
- prediction-to-feedback deadline；
- crash recovery。

## 20. 研究依据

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
- DPT-Agent 等研究展示 FSM 快环 + LLM 慢环的异步协作，但其实现
  仍只是参考，不是项目依赖：
  [DPT-Agent](https://arxiv.org/pdf/2502.11882)

## 21. 未决项

1. Fast Loop 的权威实现：FSM、behavior tree、编译 policy 或小模型组合。
2. Workspace 每轮大小、salience 权重和过载数值。
3. Slow Loop 是本地、云端还是混合。
4. World Model 的最低形态：确定性状态转移、概率模型或学习模型。
5. Affect 向量维度与产品语义。
6. 何种 Memory 可进入何种模型上下文。
7. Skill promotion 的试用判据和可回滚参数。
8. Zephyr 只做 Control/Fast，还是允许受限 Slow。

## 22. 开发进度

| 项目 | 状态 | 证据 |
| --- | --- | --- |
| 详细 LLD | 已完成 | 本文 |
| 现有 context/model/candidate 原型 | 部分基础 | `framework/services/assistant/` |
| Action 状态合同 | 首批已实现 | `framework/common/action.c` |
| Workspace/Attention | 未开始 | 等 schema 与平台预算 |
| Fast Loop | 未开始 | 可优先在 host 实验实现 |
| Slow Loop | 未开始 | ModelAdapter/harness 待定 |
| Sensorimotor world model | 未开始 | 见 sensorimotor LLD |
| Memory taxonomy/consolidation | 未开始 | 现有 RAM episode 仅为基础 |
| Affect/Drive | 简化原型 | 现有 4 维 tick，未进入 AI Core |
| Learning/Skill promotion | 未开始 | 需 trial/rollback/Factory 合同 |
