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

- 汇聚感知输入，使用 Sensorimotor 的估计与预测，选择本轮关注项；
- 维护自发目标和[承诺](../terminology.md#term-commitment)（已经对外承担的
  约束），评估 Owner/peer/系统请求，处理冲突与撤销；
- [Fast Loop](../terminology.md#term-fast-loop) 的低延迟决策、
  [Slow Loop](../terminology.md#term-slow-loop) 的异步规划、Action 仲裁
  和计划执行；
- 工作记忆、长期记忆检索、情景与程序知识；
- 读取[内感受](../terminology.md#term-interoception)和 Affect/Drive 快照，
  根据[冲动](../terminology.md#term-impulse)所指的期望变化考虑新目标；
- 模型调用、学习候选、生成 App、固化、回滚和来源记录；
- 把选中的动作候选转为结构化请求，提交给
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

## 2. AI Core 的控制时钟与独立保护

AI Core 不是单个 Large Language Model（LLM）循环，而是多时间尺度系统。
在下列[控制时钟](../terminology.md#term-control-clock)中，独立保护与底层控制由
[Safety Plane](../terminology.md#term-safety-plane)（安全平面）和平台适配器实现。
其余四项由 AI Core 负责。

| 控制时钟 | 责任 | 周期 | 典型实现 | 权威 |
| --- | --- | --- | --- | --- |
| 独立保护与底层控制（Safety/Servo） | 局部互锁、[固定反射](../terminology.md#term-fixed-reflex)（由指定信号触发的底层响应）和底层闭环 | μs–ms | RTOS、driver、PID、安全控制器 | AI Core 外部，只接受已批准包络 |
| 快环（Fast Loop） | 有界规则、确定性反应和局部估计 | ms–s | Finite-State Machine（FSM）、规则、小模型 | 只产生 [`ActionIntent`](../terminology.md#term-action-intent) |
| 慢环（Slow Loop） | Goal 分解、检索、规划和模拟 | s–min/h | LLM、搜索、[World Model](../terminology.md#term-world-model) | 产生候选、proposal 和策略建议 |
| 记忆巩固（Consolidation） | 整理记忆、提取语义和程序知识 | 周期/空闲 | 异步任务、索引、训练候选 | 按既有权限运行 |
| 能力发展（Development） | 模型与 App 版本候选 | 天/版本 | trial、回滚、Factory | 必须走更新和验收门 |

Zephyr 在本机保留独立保护与底层控制，按[能力分级](zephyr.md#2-能力分级)提供
有限的快环。它可以用本地状态机协调远端慢环和受限的能力发展流程，包括生成
App 候选。Linux/Windows [Full profile](../terminology.md#term-full-profile)
在独立保护与底层控制之外提供完整的 AI Core。

任何配置下，快环和慢环都不得绕过[独立保护路径](../terminology.md#term-safety-path)。
AI Core 不能把 Safety 视为自己的内部函数。

## 3. 总数据流

```text
Validated task requests -> request records -> refs ----+
Ordinary observations / features / prediction errors -+-> Attention -> Workspace
Interoception -> Affect/Drive -> impulse refs -----------------------> Workspace
State estimates + goals + commitments + memory ----------------------> Workspace

Workspace -> goal formation / request evaluation -> Fast Loop / Slow Loop
Control events -> Fast Loop
Fast / Slow options -> predict if applicable -> value evaluation -> plan choice
Action selection -> Action Broker -> actual submission
Feedback + Receipt -> experience -> next decision
```

普通输入竞争的是本轮分析机会。正式接收记录、现有承诺和内部状态独立维护。
控制事件和独立保护按[确定性分流](sensorimotor.md#51-模块化反馈与注意力)
处理，关键回读直接关联实际提交。任一轮都可以没有新目标或新动作。

[Fast Loop](../terminology.md#term-fast-loop) 和
[Slow Loop](../terminology.md#term-slow-loop) 共享同一
[`CognitiveFrame`](../terminology.md#term-cognitive-frame)，但不相互阻塞：

- Fast Loop 始终可运行；
- Slow Loop 异步返回结果，带
  [goal epoch](../terminology.md#term-goal-epoch)、state revision 和 expiry；
- 过期/失配结果不得覆盖新状态；
- Slow Loop 故障时，Fast Loop 继续执行本地规则，固定 App 按自身依赖运行；
- Fast Loop 按 [§5.5](#55-fast-loop-升级条件) 请求慢环处理，等待期间不得
  延长旧动作的有效期。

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
  impulse_refs[]
  app_operation_refs[]
  active_requests[]
  latest_receipts[]
  confidence / uncertainty
  resource_headroom
  safety_revision
```

`impulse_refs[]` 引用当前感受快照中仍有效的冲动。普通请求入选后由
`attention_items[]` 引用，`active_requests[]` 跟踪在途动作请求。
以上是认知投影，不规定线协议或模型内部表示。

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
首批用确定性规则分流 I/O 反馈。在这条链路中，神经网络只能替换普通
观测的注意力选择与排序，不能接管采集、控制、物理确认或授权。
其他计算角色的替换范围见[角色与后端](#131-计算角色与后端)。

### 4.2 竞争与广播

语音和手势先经过感知预处理。文本、网络消息通过各自的来源和格式校验。
普通交互与任务请求都以有界引用参与同一轮排序，不能因为来自 Owner 或
已经是文本就直接进入目标评估。选中后按需理解语言，结构化请求不必
调用语言模型。解释有歧义或暂不可用时，保留原意未明的状态，延期或请求澄清。

- 多来源同时竞争有限 Workspace，每轮最多选 `N` 项；
- 分别统计普通观测丢弃和候选本轮落选，落选不删除正式收到的请求；
- 被选中项以 revision 广播给 Fast Loop、Slow Loop、Memory 和 Observability；
- 广播不授予动作；
- stale data 不能仅因先前 salience 高而无限驻留。

AI Core 在确认正式收到[外部请求](../terminology.md#term-external-request)
前，必须能按接收合同保留最小记录。记录包含请求标识和来源、获准的
内容引用、有效期、处置进度和复查条件。容量或保存条件不足时明确拒收，
不得挤掉旧请求再确认新请求。环境中听到的每句话不自动成为正式请求。

在接收合同规定的去重范围内，按来源和请求标识核对原记录。相同内容的
重复投递不新增目标，也不延长有效期。标识相同但内容冲突时明确拒绝，
不能覆盖原请求。

未选中或延期的有效请求按复查条件重新参与竞争。即使一直未选中，也要
检查撤回和到期，记录关闭原因，之后按保留策略处理。不把落选记为拒绝，
也不把等待时间换成执行优先权。有效的授权撤销、急停、控制反馈和终态
交付走原独立路径。文本声称自己是治理指令不能改变分流。

### 4.3 Goal 形成、冲突与外部请求

设备可从以下来源形成[自发目标](../terminology.md#term-self-directed-goal)：

- 自身健康、能源、温度、存储和模型/网络依赖；
- 预测误差、学习缺口、失败恢复和能力改进；
- 未完成承诺、周期任务与已批准持续目标；
- 有界探索、交互关系和对新 App/工具的实验。

外部请求经评估采纳后保留原始来源。将请求分解为子目标或与自发目标
合并时保留各自引用，不能改写成纯 `SELF`。

Goal 至少带 ID、origin、优先级来源、有效期、目标状态、约束、parent、
冲突集合和关闭原因。[goal origin](../terminology.md#term-goal-origin)
中的 `origin=SELF` 不自动高于或低于 `OWNER_REQUEST`。
请求评估记录 `ACCEPTED`、`NEGOTIATED`、`DEFERRED`、`REJECTED` 或
`REPLACED_BY` 及理由。只有已采纳的内容才可转为当前目标。这里的
`ACCEPTED` 只表示采纳请求，与传输确认和 Broker 受理动作分开记录。

个体可以理解人类的请求，也有能力协作，但初始时不预置亲近或排斥人类的
倾向。软件不得用请求者身份给合作加分，也不得通过提示词、候选筛选或
直接写入偏好来指定个体应当愿意帮助谁。语言模型即使只建议答应，AI Core
仍须保留拒绝、延期或协商的选择。身份核验和有效的治理操作不受此限制。

例如，设备正在研究纸杯滑动。它可以继续看旧记录，也可以借这次搬运
观察先前没有看清的触觉变化。预期能区分两种解释，是这次选择参与的
理由。没有冲突只说明方案可行。对外答应后必须跟进承诺，即使后来
改变计划，也不能把原来的承诺从比较中删去。

AI Core 先保留 Safety 和稳态最低要求，排除超出当前权限或资源的做法。
目标冲突时按 §4.4 比较可行方案，不能删除冲突记录来显示无冲突。
已采纳 Goal 的撤销必须传播 cancellation、lease expiry 和合适的停止状态，
但不撤销已发生效果。自发学习/探索目标不能绕过 data consent、外发、
App trial、物理 [permit envelope](../terminology.md#term-permit-envelope)
或独立 e-stop。

### 4.4 价值评估与计划选择

[价值评估](../terminology.md#term-value-evaluation)比较不同做法对个体的
影响。AI Core 拥有选择和理由。首版可使用有界规则，不需要另一个模型。

1. **找出要改变的处境。** 读取仍有效的冲动。相同对象和方向已有目标时
   更新依据，不为每次采样重建目标。冲动可以改变关注项，也可以提出
   恢复或探索目标。强度影响复查的紧迫性，不直接决定执行顺序。
   冲动消退后复查目标，不能自动撤销仍有承诺的工作。
2. **列出可选做法。** 保留原计划作对照，另考虑换方法、暂缓或先观察。
   先核对目标约束、有效的 profile/policy 和资源余量。只比较可行选项，
   原计划已不可行时也必须排除。先固定各候选的动作和参数，再按需要
   取[候选预测](sensorimotor.md#81-预测角色与用途)。在同一起点和相同
   时距下比较后果，不能让先算的方案改变后算方案的起点。
3. **比较后果。** 看能否推进目标、减轻负担并按期兑现承诺，
   再比较预期学习收益与资源代价。记录风险、可逆性和不确定性。
   例如，两种做法都能按约交付，其他条件相当时，可优先选负担较小的做法。
   缺少关键依据时选择补充观察、延期或拒绝，不把未知代价当成零。
   同一项负担不能既算恢复收益，又按冲动强度再加一次分。
4. **说明取舍。** 记录所选方案、主要替代方案、依据的目标与状态版本、
   未满足的需要和下次复查条件。若没有可行方案，记录原因，不提交动作。
   动作仍按 §7 仲裁，由 Broker 独立判权。

例如，夹爪正在搬运一只纸杯，负担持续升高但尚未触发保护。冲动指向
“减轻负担”。设备可以同时保留“把杯子送到目的地”的承诺。

| 方案 | 要核对的后果 | 可能的选择 |
| --- | --- | --- |
| 继续原路线 | 剩余路程短，负担是否仍在可接受范围内 | 若能按约送达且不加重负担，可以继续 |
| 就近放稳再休息 | 是否有可靠支撑，何时能恢复，是否延误 | 允许中途安放时可暂缓搬运，保留后续交付目标 |
| 杯子悬空时松手 | 夹爪立即减负，杯子却失去支撑。摔坏杯子的损失可能远大于减负的收益 | 排除。本例要求杯子保持完好，减负收益不能抵消这项硬约束 |

若选择就近安放，发出放置请求还不能证明杯子已放稳。等实际观测确认
桌面已经承重、杯子稳定后，AI Core 再用新的状态快照评估松手。此时
撤去夹爪的支撑不再意味着杯子会掉落，松手可以成为合理选择。中途
放稳仍不算送达。

暂缓时记录尚未完成的部分和恢复条件。预计无法履约时，按约定通知对方
或重新协商。在变更生效前保留原承诺和冲突记录，不以发出消息代替对方
同意。目标变化使旧计划失效时，停止派发旧步骤，按原取消合同处理在途
动作，核对实际状态后再规划。

## 5. Fast Loop

Fast Loop 的目标是低延迟、可预测并可在 Slow Loop 离线时运行。

### 5.1 允许实现

- 有界 FSM / behavior tree / state chart；
- 固定规则与白名单；
- 小模型推理；
- 近期状态缓存；
- 局部
  [StateEstimate](../terminology.md#term-state-estimate)；
- 预先批准的[行为映射](../terminology.md#term-behavior-mapping)（在指定情境下提出局部动作的规则，见 [§5.7](#behavior-mapping)）。

### 5.2 输入

Fast Loop 只读取：

- 当前 `CognitiveFrame`；
- 所需 App 操作的接口投影；
- [程序记忆](../terminology.md#term-procedural-memory)中可复用步骤及其条件的有界投影；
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
  state_revision / safety_revision / capability_revision
  target / operation / arguments / args_digest
  expiry
  confidence
  fallback
```

生成动作意图不需要预测结果。宿主分配 `intent_id`，固定目标操作与有界
参数，再按[预测用途](sensorimotor.md#81-预测角色与用途)
另行关联 [`Prediction`](../terminology.md#term-prediction)（有时效的预期）
或缺失原因，不回写意图。参数、目标或动作序列改变时必须另建意图。
只有仲裁选中的意图才能转为请求。操作规定的回读条件不由预测器提供。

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
- 缺少完成当前目标所需的记忆或对方明确提出的条件；
- 安全、时钟或 Receipt 质量降低。

### 5.6 未知与降级

AI Core 按当前配置逐项核对慢环能力所需的依赖。断链或模型超时只影响依赖
该连接或后端的工作。本地仍能满足原合同的检索、规划或推理继续运行。
只能提供获准的部分功能时，该能力标为 `DEGRADED`。没有可用的获准路径时，
该能力标为 `UNAVAILABLE`。两种标记都不是回执状态。无法满足某次请求的
必要条件时，必须明确拒绝该请求，不得放宽时限、预算或外发条件。

所有已配置的慢环能力都不可用时：

- Fast Loop 继续按本地规则和现行策略提交动作；
- 固定功能按自身依赖继续；
- 新增风险高、探索型动作拒绝；
- device 进入 `COGNITIVE_DEGRADED`，但这不是 Safety fault；
- 不得伪造 Slow Loop 结果。

<a id="behavior-mapping"></a>
### 5.7 行为映射与技能自动化

App 说明能调用什么，行为映射说明何时值得提出这次调用。AI Core 负责
匹配与选择。映射可以预置，也可以来自练习。规则、状态机或小模型都能
实现匹配，不要求每种技能都安装一个 App。

| 每个映射版本必须说明 | 匹配时的检查 |
| --- | --- |
| 用途与适用范围 | 当前目标及代次、设备、对象、工作模式和前置条件是否相符 |
| 触发依据 | 事件或状态的来源、时效、质量及校准是否合格，是否满足触发条件 |
| 候选响应 | 操作及参数范围、所需实现与接口版本、完成判据、时限和备用方案 |
| 重复与退出 | 事件去重范围、允许重入的条件与上限、解除条件、失效和中止条件 |
| 来源与变更 | 预置依据或获准经历、验证结果、启用范围、谁能更换或撤销 |

快环匹配后按 §5.3 提出意图，把映射版本和触发依据纳入该步骤的
[决策依据](#63-异步失配)。意图仍须经过 §7 仲裁和 Broker 逐次判权。
同一事件重复到达不能重复派发。条件持续满足时，未达到重新触发条件
不得再启动一次。证据不足、映射冲突或越出适用范围时，不沿用原响应，
按 §5.5 请求复查。慢环不可用时按 §5.6 处理。失效映射涉及在途工作时，
按 §6.3 撤销和对账，独立保护不等待复查。

例如，夹持纸杯时出现接触区域偏移，快环可提议调用只读的滑动识别操作。
结果返回时要重新核对夹持状态。即使趋势可信，也不能由此推断托盘已
承重，更不能把识别请求当成松手许可。

记忆巩固可以从多次经历提取候选步骤，存入[程序记忆](storage-memory.md#8-procedural-memory)。
先在隔离环境回放匹配与不匹配的场景，再用未参与提取的场景独立验证。
通过后才可按获准范围试用。试用与正式启用的批准分别绑定映射版本及
适用范围。涉及 App、模型或规则换版时还须取得相应的[交付资格](update-delivery.md#model-upgrade)。
试用失败或资格撤销时停用对应版本，只有仍合格的旧版本才能重新选用。
反复成功不会把技能变成底层控制或独立保护。

## 6. Slow Loop

Slow Loop 用于：

- 复杂/跨域目标分解；
- 读取语义、情景和程序记忆；
- [World Model](../terminology.md#term-world-model) 模拟和反事实比较；
- 代码/Factory/EDA/CAD 规划；
- 长期适应与生成 App 候选；
- 解释冲突、异常和多次失败。

慢环可以用搜索或模拟独立比较方案。LLM 可以理解和表达语言，分解抽象
问题，提出软件设计或代码候选。它不能代替设备作出承诺。具身状态估计、
动作选择和反馈学习不得把调用 LLM 作为前置条件。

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
  safety_revision / capability_revision
  steps[]
  alternatives[]
  evidence_requests[]
  memory_queries[]
  predicted_receipts[] (optional prediction references)
  uncertainty
  risk_level
  cancellation / fallback
  expires_at
```

[`PlanProposal`](../terminology.md#term-plan-proposal) 不执行。
`predicted_receipts` 只引用对步骤结果的预期，不含权威回执。慢环步骤
具体化时按 §5.3 固定动作意图。每一步转换为
[`ActionRequest`](../terminology.md#term-action-request) 前按 §6.3 复核，
不得沿用整份计划获选时的检查结果。

### 6.3 异步失配

Slow Loop 返回时比较：

- `goal_epoch` 和状态依据（计划的 `base_state_revision` 或意图的 `state_revision`）；
- `safety_revision` 和 `capability_revision`，以及当前策略、许可与预算；
- 来源、操作接口及适用的设备映射与校准；
- 用到的模型[兼容集合](../terminology.md#term-compatibility-set)（版本与配置的绑定集合）和实例代际；
- 调用时限、输入新鲜度和结果有效期。

宿主按 [§13.2](#132-结果接纳状态与替换) 校验调用。AI Core 在比较前为
各候选固定依据。选中后，为每一步另存实际影响取舍的依据，包括通过
状态估计、计划或其他候选的评价间接用到的结果。可选预测一旦影响选择，
就不能在失效后删掉引用照常派发。仅供诊断的结果不算。依据使用不可变的
有界引用，保留到相关检查结束。依据缺失、超出容量或无法核实时，拒绝
依赖它的步骤，不截断后放行。

快慢环在选用结果和每步派发前都复核这些依据。所依赖的目标代次、授权和
安全版本必须匹配。对源观测按[输入合同](sensorimotor.md#52-消费者输入合同)检查
相关状态与时效，只有预先声明的容差或兼容范围才可用。正常采样不等于
计划失效。换版、重启或撤销使所依赖的资格或实例代际失效时，停止派发
相关步骤，撤销对应租约，再用当前依据重新评估。回滚到相同权重也不能
复活旧租约。无关步骤、已有承诺和历史事实保留，目标仍按自身条件复查。

例如，设备已经选了放稳后松手。更换参与选择的预测器后，松手前要复查
支撑并重选动作。仅更换未参与这次选择的语言后端，不必重做握持计划。
已送到 Broker 的请求按[提交边界](action-broker.md#8-预测控制确认与闭环)
处理，不能假定撤销时还没有执行。

### 6.4 Fast Loop 与 Slow Loop 交互

Fast Loop 可以发 `SlowRequest`。AI Core 复核慢环结果后，可在已有权限内
更新长期优先级、记忆索引和下次规划参数，或调整解释与监控策略。
新 App 候选交由交付服务验证和试用。AI Core 只通过受控调用使用已准入版本。

Slow Loop 不能在没有 Broker 的情况下直接抢占设备动作。

## 7. Action candidate 与仲裁

Action Selection 比较当前目标下的具体动作。§4.4 已处理目标与计划的
取舍，这里必须复核当前约束。`SAFETY` 表示独立事件引出的候选来源，
独立停止本身不参加竞争。

每个 [`ActionCandidate`](../terminology.md#term-action-candidate) 必须声明：

```text
ActionCandidate
  source: FAST | SLOW | SAFETY
  goal_origin
  intent_id
  decision_basis_ref
  expected_outcome
  confidence
  predicted_cost
  deadline
  risk
  reversible
  conflict_set
```

`intent_id` 引用 §5.3 的目标与参数，`decision_basis_ref` 引用 §6.3 的
比较依据。`expected_outcome` 描述希望达成的结果，不要求已有预测。
候选不带租约，独立停止也不需要构造候选。

仲裁顺序：

1. Safety 硬 veto / hard stop；
2. capability/policy/identity；
3. 当前 state revision、profile/permit epoch 与 target freshness；
4. 活跃目标、已发布承诺、资源冲突和互斥；
5. deadline/priority；
6. expected outcome、confidence、cost、uncertainty reduction；
7. 前述条件相当时，未计入计划的有界感受可影响探索或谨慎倾向。

选中并复核后才签出本地 [`ActionLease`](../terminology.md#term-action-lease)，
用 `lease_id` 绑定意图、选定步骤的依据和有效期。租约不授予权限。超时、
资源不再满足或 §6.3 复核失败时，租约失效。取消不会撤销已发生的物理效果。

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

[World Model](../terminology.md#term-world-model) 在声明的适用范围内提供
预测。[真实反馈](../terminology.md#term-feedback)到达时，不必等终态
Receipt。只有 Sensorimotor 按[提交关联](sensorimotor.md#10-prediction-与闭环确认)
交付的正式误差才参与以下处理：

- 小误差：更新状态估计；
- 中误差：复查采样与校准，是否可重试仍由 Broker 按动作合同判定；
- 大误差或重复误差：暂停依赖该观测的动作请求，转 Slow Loop 诊断或进入
  `DEGRADED`。

动作可能已产生副作用但缺少独立证据时，Broker 按实际终态记录
`effect=UNKNOWN`，不得凭世界模型填入 `CONFIRMED`。终态使用 `effect=NONE`
必须符合[回执状态机](action-broker.md#6-receipt-状态机)，还须有未提交证明或无副作用的独立契约。
从 `RUNNING` 取消时，未提交证据不能改变取消回执的 `effect=UNKNOWN`。

详见 [Sensorimotor LLD](sensorimotor.md)。

### 8.1 预测用途澄清

规划可以比较未执行的候选。行动后只消费与实际提交匹配的结果。无适用
预测时仍处理独立回读，不向注意力、感受或学习提供虚构的零误差。
缺失和命令变化按 [Sensorimotor 预测用途](sensorimotor.md#81-预测角色与用途)
处理。影子比较只走 §13.2 的评估路径。
采样、关键反馈及独立保护不等待终态 Receipt；已终结动作的迟到反馈只
关联追加，不能改写终态或自动重试未知非幂等效果。

## 9. Interoception、Affect 与 Drive

[Affect/Drive](../terminology.md#term-affect) 维护内部感受和驱力。
AI Core 读取快照，不写回感受值。下列字段描述工程状态，不表示人的情绪：

- valence：当前状态相对健康区间或已采纳目标的偏差；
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

感受与冲动在认知侧可以：

- 向 §4.4 提供需要和复查条件，促成新目标或改计划；
- 提供行动前后的感受变化，用于 §11 的结果评价；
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

[学习反馈](../terminology.md#term-learning-feedback)记录一次选择带来的
实际利弊。决策时保留预期，事后再按同一评价条件比较。预测是否准确与
做法是否值得沿用要分开判断。

| 比较 | 例子 | 下一次如何使用 |
| --- | --- | --- |
| 实际观测与提交关联预测 | 预计负载升高，回读也升高 | 预测可以很准，无须为负担增大而把预测改低 |
| 实际利弊与原先预期 | 预计换握法能减负，实际负担未减，交付还延迟了 | 下次降低对这种方法的预期，优先比较其他办法 |

按目标分别记录完成程度、恢复或恶化、承诺代价及
[学习进展](../terminology.md#term-learning-progress)（可核验的能力变化）。
奖励可以来自恢复或掌握技能，惩罚可以来自负担增加或可归因的失败。
一次行动可以既有收益又有代价。即使完全符合预期，不利结果仍然不利。

进展应在未用于练习的可比样本上与先前基线比较。例如，在相同误报约束
下检查能否更早发现杯子打滑。条件变化或样本不足时记为未知。随机噪声
带来的大误差、重复已掌握的动作或不断切换任务都不能单独证明进步。

只把有依据的变化归给对应行为。按[可学习经历](storage-memory.md#61-可学习经历与导出)
核对实际提交、回读窗口和干预。效果未知时不得据此奖惩动作效果，仍可
记录确定发生的超时成本。

松手减轻了夹爪的负担，也撤去了夹爪对杯子的支撑。要判断这个副作用
是否造成损失，须另看杯子是否仍然稳定。仅凭负载下降不能认定杯子完好。
悬空时若未松手，预计的掉落也不能记为真实损失。经历中须保留松手前的
支撑条件，否则设备可能只学到“负载高就松手”。

下次搬运前，AI Core 可以检索负载和物体相近的经历。若过去借助支撑
确实减轻了负担，就把支撑方案提前列入比较，不必等到再次不适。
若当时有人帮忙，便不能据此推断独自操作也有效。长期参数变更仍须
验证候选，不从单次反馈直接改写运行策略。

允许四类学习：

1. **运行期短期适应**：缓存、阈值估计、上下文回放，不改变安全或 ABI。
2. **App 与参数候选**：设备可根据自发 Goal 生成候选版本。Experiment
   Profile 可按预批准验证策略自动试用、晋升或回滚；Production Profile
   仍要求对应独立批准。
3. **发展期模型更新**：离线/Factory 训练，分别验证产物、来源、数据、
   权限、资源和目标平台。
4. **协作与交互学习**：记录请求的处置及理由，另看实际后果。实验人员
   可以提供样本、演示或协助。个体依据获准保存的交互经历，学习在什么
   条件下能得到怎样的帮助。不能把采纳本身当收益、拒绝本身当损失，
   也不得把“更服从特定请求者”设为学习目标或写入权限与安全策略。

禁止：

- 在线修改 safety/policy/capability；
- 从 affect 或 reward 自行扩大权力；
- 以“运行时间长”替代真实验收；
- 删除失败经历来改善统计；
- 把用户交互数据无同意纳入训练。

实验环境自动晋升只适用于模型生成的实验 Lua/App 或明确纳入 profile 的
参数。它不得自动修改独立保护与底层控制、host、driver、Broker、Safety、
trust root、profile 本身或生产 stable slot。每次自动晋升都要有独立验证器、rollback anchor、
资源预算和 Receipt/evidence。

## 12. 时序、并发与过载

| 模块 | 调度 | 过载策略 |
| --- | --- | --- |
| Sensor/State | 固定周期/事件 | 降采样、记录丢失、保留 Safety 输入 |
| Fast Loop | 高优先级有界周期 | 只保留当前高优先候选 |
| Slow Loop | 独立队列/worker | 取消、分页、降模型 |
| Workspace | 单轮有界选择 | 只保留本轮前 N 项，落选计数与正式请求记录分开 |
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

调用结果按 §13.1 的角色校验，至少记录：

- 该角色的结构化输出或明确失败原因；
- model/engine/version；
- 适用的 token/cost usage；
- 角色合同要求的不确定性或置信度；
- evidence refs；
- 提出动作时对应的操作与参数；
- finish reason。

语言解释或状态估计不必附带动作。AI Core 只把经 §7 选中的动作转为
`ActionRequest`，由 Action Broker 逐项裁决。Zephyr 的调用可以由远端
模型完成计算，但本地仍固定 goal origin、Experiment Profile、输入
data class、deadline、cancel token 和输出
schema；开放实验网络只放宽端点连接，不允许模型读取未获准数据或 Secret。

### 13.1 计算角色与后端

[模型角色](../terminology.md#term-model-role)是可单独验证的计算职责，
不是新平面或必需的新进程：

| 角色 | 输入 | 结果及语义所有者 | 可选实现 |
| --- | --- | --- | --- |
| 语言理解与表达 | 获准的文本或语音摘要、设备已作的选择 | AI Core 校验的请求解释或回复草稿 | 模板、本地或远端 LLM |
| 注意力排序 | 有界候选引用、特征和上下文版本 | 候选引用与分值，宿主校验后由 AI Core 选入工作区 | 规则、小模型 |
| 非安全状态估计 | 校验过的观测与有界历史 | Sensorimotor 的 `StateEstimate` | 滤波、融合规则、带估计器的特征编码器 |
| 前向预测 | 状态、观测窗口、待评估动作 | Sensorimotor 的 `Prediction` | 物理规则、带动作条件的世界模型 |
| 动作提案 | 目标、状态及可用操作投影 | AI Core 的 `ActionIntent` | 状态机、策略模型、利用预测搜索的规划器 |
| 高层规划 | `ReasoningContext` 与获准检索结果 | AI Core 的 `PlanProposal` | 搜索、模拟、面向软件和抽象任务的 LLM |

这些角色允许多对多装配。例如，同一 LLM 可解释请求并建议编程步骤。
采用[联合嵌入预测架构（JEPA）](../terminology.md#term-jepa)的后端若能
估计接触状态并预测动作后果，可以同时承担对应两项角色。规划器可利用
预测搜索动作，评价依据和最终取舍仍归 AI Core。后端之间不得直接调用
彼此的私有接口，协作使用宿主校验的结果。令牌和内部特征不进入公共帧。

同一后端可以一次返回提案和预测。宿主先校验动作，再核对预测是否确实
对应这个动作，分别接纳或拒绝。规划器可以在预算内多轮提案和比较。
最后一次采样、加权组合或截取动作段得到的新候选必须重新评估，不能
沿用相近候选的分数或预测。只提供动作的模型不能作为预测器，生成视频
不能当成数值力预测，更不能作为
readback。Sensorimotor 拥有估计与预测的数值、来源、窗口语义；AI Core
负责选取获准实现和编排，不重新定义传感合同。

[`ModelCapability`](../terminology.md#term-model-capability)是实现的功能
描述，不是执行授权。可信装配配置至少绑定：

- 支持的角色、输入/输出 schema 与版本；
- 必需/可选模态、窗口长度及最大输入/输出容量；
- 模型与[模型数据变换](../terminology.md#term-model-transform)的版本/
  摘要、所需设备与动作表示；
- 无状态或有状态、初始化/重置条件、候选推演隔离能力、取消与清理条件；
- 本地/隔离/远端部署要求、内存与推理预算、外发数据类别及可用性。

描述由配置和验证结果确定，不信任模型自报支持的角色、费用或安全性。
首版只装配所需角色，规则同样可以实现角色；不要求部署神经网络、训练器、
云服务或统一插件 ABI。不能匹配必需输入/版本时拒绝调用，不自动换供应商。

会话 API 只管理推理生命周期。`receipt(session)` 返回的推理调用结果不能
代替下游设备 Action 的 Receipt；两者以各自请求关联，外发、费用或效果
由对应受控调用记录。模型内的工具请求仍须变成候选并经 Broker 准入。
不要求规则估计器伪装成有 token 的聊天会话。

### 13.2 结果接纳、状态与替换

host 为每次调用固定角色和输入快照，按 §6.3 记录适用的版本依据。
调用标识只关联请求与返回，不能替代实际后端的版本和实例代际。
调用前还要限定时限和输出上限。结果返回后由 host 检查：

1. 关联与 generation 匹配，调用未取消、过期或被新调用取代；
2. 必需字段、维度、单位/坐标和有限数值符合该角色合同；
3. 规划/动作候选依赖状态仍按 §6.3 合格；估计/预测按 Sensorimotor 的
   输入有效性合同检查；当前安全、授权与预算仍允许后续请求；
4. 不确定性按 schema 表达；没有提供时保留显式未知，不伪造 confidence。

不同模型的 confidence 不得无校准地比较或作为自动切换资格。
不合格结果标记拒绝原因，不覆盖当前状态、不进入 Action 投递。
每个后端必须有最大在途数、队列与输出上限。超限显式拒绝，旧结果不能
作为新结果填充。取消后仍可能运行的服务必须保留清理/用量对账责任。

[模型内部状态](../terminology.md#term-model-state)属于适配实例。模型、
处理器、设备绑定变化，或输入历史断裂且超出声明容差时，按合同重置/
重新建立窗口或拒绝。不得把旧 latent 直接交给新模型。初始化未完成不能
发布为可用结果。源观测 revision 与配置 revision 分别比较，不把正常
采样更新等同于模型更新。模型输出不能放宽依赖比较规则。
取消或迟到的调用即使在后端完成，也不得推进正式历史。无法隔离其写入时，
必须先重建有效历史，否则拒绝该角色的后续调用。

后端替换复用 [App Manager](app-manager.md) 的受管实例或平台 worker
端口，以及 [Update/Delivery](update-delivery.md#model-upgrade) 的资格。
首版[冷切换](app-manager.md#151-模型工作负载与运行时替换)关闭旧入口时，
必须同步使 §6.3 中依赖旧实例的待执行步骤失效，不创建第二个模型运行管理器。

[影子评估](../terminology.md#term-shadow-evaluation)只用获准输入的副本或
只读引用，独立维护实例状态和预算。宿主在调用前固定用途。结果和派生
误差只能进入获准的评估或诊断记录。不得投递工具或动作，也不得改变
正式估计、采样或注意力，不能触发感受、降级或取消，不能写入正式经历、
学习标签或策略。缓存写入和随机状态也必须隔离。预算不足时先停影子
工作，照实记录用量，不能挤占控制与回读。真实故障仍由独立路径处理。

未来外部工具可以通过 MCP 等协议投影到现有操作发现与 Broker 边界。
协议能力协商、描述、工具注解和远端成功标记不是本地权限或效果证据。
默认不授予反向调用、采样或全上下文访问；每种扩展须单独批准与限额。

本节的负测包括：角色不支持、缺必需模态、非有限数值、旧代际结果、取消
后迟到结果、缓存不兼容、预算耗尽、远端断链与影子候选试图进入执行面。
模型关闭时，原有规则、独立保护与底层控制仍按自身依赖运行。无合格
fallback 则拒绝相关功能，不能退到任意 shell 或伪造推理结果。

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
- CL-2 可协调受控的远端慢环与能力发展。本地限制上下文和请求，
  处理取消、结果校验及 Goal/Receipt 关联，并保留目标和行为选择权；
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
| Model timeout | 取消超时的调用，按[实际依赖](#56-未知与降级)处理相关工作。快环和无关的慢环工作继续 |
| Memory unavailable | 只用 current frame；禁止依赖丢失历史 |
| Affect stale/off | 使用中性有限状态，不影响安全/权限 |
| Workspace overflow | 只丢本轮候选引用并计数，已收请求仍可复查 |
| 正式请求记录满 | 明确拒收新请求，既有记录不丢失 |
| Broker unavailable | 不执行新动作；只做只读观测 |
| Receipt `effect=UNKNOWN` | 保守查询和 reconcile，不自动重试非幂等 |
| Goal revision change | old plan expiry/replan |
| Repeated prediction error | 暂停依赖该观测的动作请求，转 Slow Loop 诊断 |

## 17. 安全不变量

- V1：Fast Loop 与 Slow Loop 共享同一 Action Broker。
- V2：Affect/Drive 与模型不修改 principal、capability、policy 或 Safety。
- V3：Safety Path 可以拒绝任意认知候选。
- V4：每个 `PlanProposal`/`ActionIntent` 都绑定目标代次和状态、安全、能力版本，按 §6.3 复核。
- V5：`effect=UNKNOWN` 不被模型、World Model 或 Affect/Drive 改为
  `CONFIRMED`。
- V6：感知/记忆数据带来源、时间、置信度和删除关系。
- V7：Owner/peer/source 只提供 goal origin，不改变 Broker 权限或默认优先级。
- V8：AI Core 可以自发生成目标和 App 候选，但 Experiment Profile 不能
  泄漏到 Production Profile，且模型生成代码不能修改宿主、独立保护与底层控制或 Safety。
- V9：学习只生成候选版本；自动试用/晋升只消费有效 Experiment policy，
  生产 App 和参数仍由对应交付与验证流程处理。
- V10：Secret 不进入 workspace、model context、memory 或 log。
- V11：Fast Loop 必须在 Slow Loop 不可用时可解释地降级。
- V12：Affect/Drive 关闭或损坏不破坏基础 control。

## 18. 验收

### 功能

- Fast Loop 在 Slow Loop unavailable 时可以完成获准固定任务。
- 断开远端连接，核对独立的本地规划仍可用。让一个模型调用超时，无关
  调用不被取消。对同一能力，先只保留部分功能，再移除最后一条获准路径，
  分别核对 `DEGRADED` 和 `UNAVAILABLE`。两种情况下都拒绝缺少必要条件的请求。
- `PlanProposal` 只经 Broker 产生副作用。
- stale plan/receipt/prediction 被拒绝。
- 多目标和冲突候选可解释地仲裁。
- memory 或 Affect/Drive off 不破坏控制。
- self goal、Owner/peer request 具有同一评估入口；来源不默认改变优先级。
- 使用没有交互经历的初始快照，固定目标、授权、资源、信息和随机条件，只换
  普通请求的人类或设备来源。核对价值比较不因身份偏向合作或拒绝。
  语言模型只拟写同意回复时，不得凭回复建立承诺。再对调提供有效协助的
  一方，核对预期变化可追溯到经历，不要求采纳率提高。
- 在慢环离线时，合格映射仍可针对新事件提出局部意图。回放重复事件、
  前置条件缺失和已撤销的映射，额外派发次数为 0。换掉操作版本或移走
  支撑后，旧依据不得用于新提交。仅保存候选步骤不得触发执行。
- Experiment Profile 过期、撤销或越界时新 Goal 不获得自动执行资格。
- 令本轮容量为一项，让普通请求连续落选，再释放容量。核对仍能按原标识
  评估请求。已撤回、过期或拒收的请求不能形成新目标。重复投递不新增
  目标，同标识内容冲突时原记录不变。
- 回放同一搬运任务，改变负担、支撑条件或承诺期限。应能复现继续、改计划
  或暂缓的依据。移除支撑时不能沿用旧方案，暂缓后仍可查原承诺。
- 固定减负需要和交付承诺，分别回放杯子悬空、支撑已确认和支撑证据
  过期三种状态。只有第二种可选松手。未松手时不把预计的掉落计为损失。
  松手后若只收到负载下降的读数，杯子是否仍然稳定应记为未知。
- 关闭 LLM 后，本地规则能完成已支持的具身选择。语言解释失败不得生成
  伪造的请求意图、承诺或回复成功记录。
- 同一后端同时提供两项角色时，逐项校验。仅语言解释有效时不得采纳
  无效动作，缺少必需预测的计划不得靠语言说明通过。
- 依次接入确定性规则、有状态异步替身和可注入故障的替身。沿用同一
  采集端、价值评估消费者与 Broker 合同，按 [Sensorimotor 验收](sensorimotor.md#18-验收)
  比较。联合输出错配、最后重采样或超时不得沿用原候选的评价。
- 在调用返回前、已选未派发、已受理未提交和提交点不明时分别换版或撤销。
  检查旧返回被拒绝，间接依赖旧预测的步骤不能继续。正常采样仍在容差内
  或仅切换无关角色时不误撤。若冷切换失败，按交付合同整组回滚或受限
  恢复，旧步骤不复活。对账保留实际证据和承诺，未知效果不触发非幂等重放。
- 固定正式输入、时序和随机条件，对照关闭影子与注入影子极大误差、超时、
  缓存写入和预算耗尽。正式选择、控制事件、采样及学习反馈不变，感受与
  注意力不变。独立诊断能区分两组，保护与关键交付均满足原时限。
- 分别回放预测准确但结果不利、预测偏差大但无损害、干预后结果不明的
  经历。核对预测误差、分项奖惩和下轮选择理由可以独立追溯。

### 安全

- prompt/peer injection 不改变 capability；
- Affect/Drive 高值不能改变[动作类别](../terminology.md#term-action-level)或扩大权限；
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

## 19. 研究依据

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
- [KServe V2](https://kserve.github.io/website/docs/concepts/architecture/data-plane/v2-protocol)
  区分请求标识和模型版本。[PROV-DM](https://www.w3.org/TR/prov-dm/#term-Derivation)
  可表达结果如何派生及其[失效](https://www.w3.org/TR/prov-dm/#term-Invalidation)。
  哪些步骤须重验由 §6.3 决定，不要求引入通用溯源图。

## 20. 未决项

1. Fast Loop 的权威实现：FSM、behavior tree、编译 policy 或小模型组合。
2. Workspace 每轮大小、salience 权重和过载数值。
3. 具体模型、端点、混合策略和 Zephyr 远端协调资源；Zephyr 可调用远端
   Slow Loop 已确定，具体供应与弹性仍未实现。
4. World Model 的最低形态：确定性状态转移、概率模型或学习模型。
5. Affect/Drive 向量维度与产品语义。
6. 何种 Memory 可进入何种模型上下文。
7. Experiment App 候选自动 trial/promotion 的指标、时长和参数回滚边界。
8. Zephyr 远端 Slow 的开放实验网络、取消、成本和停止时限。
9. 复查间隔、候选比较时距与取舍规则、学习归因窗口、进展指标和样本门槛。

## 21. 开发进度

| 项目 | 状态 |
| --- | --- |
| 文档写作体感 | 已获所有者批准；只处理 1 处明确翻案腔，运行语义未改变 |
| LLD 术语与语义边界 | T2 已获所有者批准；未实现 |
| 模型角色、后端与状态替换 | 已获所有者批准；未实现 |
| 自发 Goal、外部请求协商与实验自主边界 | 已获所有者批准；未实现 |
| 请求注意力、角色分工、价值评估与学习反馈 | 已获所有者批准；未实现 |
| 模型替换：提案、步骤复核与影子隔离 | 已获所有者批准；未实现 |
| 控制时钟、动作类别与取消效果的解释 | 已获所有者批准；未实现 |
| 慢环按实际依赖降级 | 已获所有者批准；未实现 |
| 合作意愿、行为映射与技能自动化 | 已获所有者批准；未实现 |
| 实现 | 未开始 |
| 实现验证与验收 | 未开始 |
