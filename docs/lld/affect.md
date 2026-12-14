# 低层设计（LLD）：Affect、Drive、内感受与长期适应

> 本文遵循[术语与文档写作规范](../terminology.md)。
> [Affect/Drive](../terminology.md#term-affect) 是用于调整候选排序、采样
> 或有限等待的内部调制信号，不表示事实、权限、完成证明或用户意图。
> 本文不声称设备具有意识、主观感受或人格。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实；
> [API](../terminology.md#term-api)（应用编程接口）、字段和枚举值保留
> 稳定英文写法。

## 1. 目的与措辞

本模块向 [AI Core](../terminology.md#term-ai-core)（认知与编排模块）提供
有界、可解释的内部调制状态。项目中的“情感”只表示 valence、arousal、
Drive 等工程字段，不表示人的主观体验。

它回答：

- 哪些内部/外部事件值得注意；
- 当前系统应更谨慎、更活跃或恢复资源；
- 是否提高验证、采样、记忆巩固或探索强度；
- 如何生成稳定、可解释的交互倾向。

它不回答“是否允许执行”。Affect/Drive 可以参与候选选择和已获准动作的
有界调制参数，但不构造 [Action](../terminology.md#term-action)（受控动作）
的权限。

## 2. 输入

`AffectService`（Affect/Drive 状态写者）只接收具有明确
[provenance](../terminology.md#term-provenance)（来源与处理链）、时基和
[quality](../terminology.md#term-quality)（数据质量）的信号：

输入来源包括 [Interoception](../terminology.md#term-interoception)（内部
健康与资源状态）、Action 摘要、
[Sensorimotor](../terminology.md#term-sensorimotor)（感知—运动模块）输入、
[peer](../terminology.md#term-peer)（对端）交互、经授权的 memory 和
模型状态。

```text
interoception: temperature, power, memory, storage, CPU load
action: state/result/effect summary, failure, timeout, recovery
sensor: novelty, prediction error, threat proxy
interaction: user/peer delay, rejection, acknowledgement
memory: source/consent-approved event summary
model: unavailable, latency, uncertainty, cost
```

Action 输入必须分别表达 Receipt 的 `state`、`result` 和 `effect`。
`UNKNOWN` 只可以描述 `effect` 的证据不足，不得作为 Receipt `state`。

原始私人内容不得直接进入 Affect/Drive；只允许已授权的摘要、标签和
统计投影。

## 3. 状态向量

实现可以使用版本化固定向量，运行时不得随意扩维：

```text
AffectState v1
  valence[-100..100]
  arousal[0..100]
  urgency[0..100]
  uncertainty[0..100]
  novelty[0..100]
  energy_pressure[0..100]
  interaction_relevance[0..100]
  confidence[0..100]
  revision
  last_update
  stale
```

正式字段、字段编号、单位和平台占用仍由
[Owner](../terminology.md#term-owner)（授权所有者）在对应实现批次冻结。

## 4. 单写者与确定性

`AffectService` 是 `AffectState` 的唯一写者。其他模块只能读取 immutable
snapshot，不得互相写入或直接修改字段。每次 tick 必须执行以下有界步骤：

```text
clamp input
 -> bounded decay/recovery
 -> bounded event impulse
 -> hysteresis
 -> confidence/stale update
 -> publish snapshot
```

约束：

- `dt=0` 或时间回退时必须显式拒绝本次更新或将 snapshot 标为 `stale`；
- 每步变化必须有上限；
- 无刺激时必须向配置 baseline 回归；
- Affect/Drive 关闭时输出中性 snapshot，不得破坏
  [Fast Loop](../terminology.md#term-fast-loop)（快环）或已批准 Action
  的安全与准入路径；
- overflow 必须饱和，不得 wrap；
- 参数必须版本化，并支持回滚。

## 5. Valence/Arousal/Drive 的工程含义

这些值不是道德或主观标签：

- `valence`：目标/健康相对偏好值，负为偏离；
- `arousal`：短期响应强度/资源调度压力；
- `urgency`：[deadline](../terminology.md#term-deadline) 或风险变化的有限调制；
- [`uncertainty`](../terminology.md#term-uncertainty)（未知范围）：需要
  观察、查询或 [Slow Loop](../terminology.md#term-slow-loop)（慢环）规划的
  信号；
- `novelty`：新状态或
  [prediction error](../terminology.md#term-prediction-error)（预测误差）；
- `energy_pressure`：恢复/节流需求；
- `interaction_relevance`：Owner 或 peer 交互上下文的强度，不表示服从。

## 6. 对 AI Core 的影响

Affect/Drive 只能参与以下有界系数：

| 使用面 | 允许影响 |
| --- | --- |
| Attention | 有界 [salience](../terminology.md#term-salience)（注意力排序分值）权重 |
| Fast Loop/Slow Loop route | 提高 uncertainty/novelty 的 Slow Loop escalation |
| Model [budget](../terminology.md#term-budget)（资源额度） | 有界采样、验证强度和节流 |
| Memory | consolidation 和检索优先级 |
| Interaction | response tone 和 verbosity |
| Recovery | 固定 envelope 内的 retry wait/cooldown |

Affect/Drive 不得：

- 授权 [App](../terminology.md#term-app)（受管软件单元）或
  [Operation](../terminology.md#term-operation)（可调用操作），也不能
  授权 I/O；
- 修改 [action level](../terminology.md#term-action-level)（动作级别）、
  [`capability`](../terminology.md#term-capability)（有限授权）、
  [`policy`](../terminology.md#term-policy)（稳定规则）或
  [`permit`](../terminology.md#term-permit)（单次执行资格）；
- 将 Receipt 的 `effect=UNKNOWN` 改为 `CONFIRMED`；
- 修改安全阈值或验收判据；
- 删除记忆同意/删除规则；
- 为高风险动作打开未经批准的自动执行；
- 决定 [非幂等](../terminology.md#term-idempotency) Action 可以重试。

Recovery 只可调制已经由
[Action Broker](../terminology.md#term-action-broker)（受控动作准入器）
判断为可重试的动作等待时间，不得把 `effect=UNKNOWN` 或 timeout 作为
自动重试依据。

## 7. 动作仲裁中的使用

所有候选仍由
[Action Broker](action-broker.md) 的仲裁顺序处理。
硬条件先于 Affect/Drive：

1. [Safety Plane](../terminology.md#term-safety-plane)（独立安全平面）的硬否决；
2. [`principal`](../terminology.md#term-principal)（可信执行主体）、
   [identity](../terminology.md#term-identity)（身份声明）、capability 和
   policy；
3. 当前 [revision](../terminology.md#term-revision)（内容版本序号）和
   [freshness](../terminology.md#term-freshness)（时间有效性）；
4. resource [budget](../terminology.md#term-budget) 和 deadline；
5. conflict resolution。

Affect/Drive 只能在第 5 步之后作为有限 tie-break，或作为 cautious/
exploratory bias。其权重不得让不满足任何前置安全条件的候选进入执行面。

## 8. 情景记忆与标签

每次经历可以选择绑定以下派生标签：

```text
AffectTag
  valence_delta
  arousal
  novelty
  uncertainty
  memory_priority
  source_confidence
```

`AffectTag` 与父 memory entry 分离，不改变父记录事实。父经历删除时必须
同时处理派生标签、索引和待处理训练/巩固队列。没有有效 consent 时不得写入
long-term tag。

## 9. 内感受与身体状态

[Interoception](../terminology.md#term-interoception) 是 Affect/Drive 的重要
输入，但不表示主观体验。每项输入必须保留：

- physical measurement/source；
- measurement [confidence](../terminology.md#term-confidence)（可信度）；
- unit/range/calibration；
- derived flag；
- freshness/stale。

例如 `temperature=78°C` 是观测事实，`thermal_pressure=high` 是派生状态。
二者都必须可追溯，后者不得覆盖前者。

## 10. Homeostasis 与 Drive

可以把 device homeostasis（设备稳态）表示为一组配置目标区间：

- energy reserve；
- temperature；
- memory/storage headroom；
- task backlog；
- network/model dependency；
- interaction backlog；
- safety headroom。

Drive 是与已配置 homeostasis range 的有界偏差，不是权限。设备为维护这些
目标生成的 Action 仍必须通过 capability、Safety Plane 和 Action Broker。
这些状态也可形成自发维护、恢复、探索或学习 Goal；是否创建 active goal
由 AI Core 仲裁，Affect 不直接提交 Action。
[Experiment Profile](../terminology.md#term-experiment-profile) 可以预批准
低风险探索/测试包络，但 goal 的出现不延长 budget 或改变 safety range。

## 11. 长期适应

Adaptation 只生成版本化候选参数：

```text
AdaptationCandidate
  version
  source experience set
  changed parameters
  predicted effect
  trial scope
  rollback target
  evidence
```

候选必须经过：

1. [schema](../terminology.md#term-schema)（结构化数据合同）/parameter bound；
2. isolated replay/evaluation；
3. safety/capability invariance proof；
4. limited trial；
5. promote/rollback。

候选中的 [`evidence`](../terminology.md#term-evidence)（证据）只支持候选评估，
不得直接确认 Action effect，也不得修改许可或验收条件。

Affect/Drive 关闭时，长期参数必须冻结；基础 AI Core、Fast Loop 和已批准
Action 路径仍按各自安全合同工作。

### 11.1 调制实现的替换边界

确定性有界更新仍是首版基线；后续学习实现只能提出状态或参数候选，由 AffectService
按相同输入来源、单写者、范围与变化率检查发布，不新增写者或权限。

模型内部隐状态不是 AffectState，模型 reward 也不是设备安全或 Owner
同意。版本切换时按明确合同重置派生状态，不能复制未知兼容的缓存。
影子实现只比较获准输入与状态输出，不影响实际仲裁、采样或预算。

主动关闭使用明确标记的中性 snapshot；故障、输入过期或无效结果须保留
健康/原因标记，不能伪造“正常中性”。消费方不得因缺 Affect 而失去固定
控制与关键反馈。验收对比关闭、规则、影子候选、输入丢失和参数回滚，
检查每步变化界及授权/Receipt/Safety 不变量，而不是主观“感受”评分。

## 12. 模型与平台配置

### Zephyr Core-Lite

Zephyr 使用 [Core-Lite](../terminology.md#term-core-lite)（受限运行能力
子集）：

- 小型固定维度数组；
- 单 writer、固定 tick；
- 只读 snapshot；
- 无原始文字或媒体进入 Affect/Drive；
- 资源不足时降为 neutral + stale。

### Linux/Windows

Linux/Windows 使用
[Full profile](../terminology.md#term-full-profile)（完整计算平台 profile）：

- 可以扩展 Interoception，仍保持 bounded vector；
- 原始上下文只做外部派生；
- 模型只生成标签候选，最终必须由规则或验证器写入；
- Affect/Drive 任务必须与模型和 tool worker 分离。

## 14. 失败与降级

| 故障 | 处理 |
| --- | --- |
| `AffectService` tick timeout | neutral/stale snapshot |
| invalid input | 拒绝本 tick，记录 |
| time rollback | stale，不重置为高/低权重 |
| memory unavailable | Affect/Drive base tick still works，无 episodic tag |
| model-derived label absent | deterministic rule fallback |
| parameter corruption | rollback baseline/last valid |

这里的 `stale` 是 Affect/Drive snapshot 的质量属性，不是 Receipt `state`。

## 15. 负向测试

- Affect/Drive 值达到边界时不能越过 `ENTELEA_E_PERM` 或 Safety Plane 拒绝；
- Owner、policy 和 safety revision 保持不变；
- valence 不能把 `effect=UNKNOWN` 改为 `CONFIRMED`；
- stale、rollback 和重启不得复活已失效 capability、policy 或 permit；
- Affect/Drive 关闭时不得破坏 Fast Loop；
- delete experience 同时删除 AffectTag、index 和待处理训练队列；
- model 注入的“angry/fear”文本不直接改状态；
- parameter overflow、非法单位、时间回退和 clamp 边界；
- `dt=0` 不得产生除零、权重突变或隐式默认更新。

## 16. 验收指标

- Affect/Drive 开启或关闭时，安全拒绝结果完全一致；
- Affect/Drive 对 action level 的影响必须保持在排序和预算参数内；
- 每个 AffectState snapshot 都可追溯输入集合；
- tick 有固定上界和 deterministic replay；
- rollback 恢复参数与基线测试；
- `effect=UNKNOWN` 不因 Affect/Drive 值变化而自动重试或改为 `CONFIRMED`；
- subjective/diagnostic claim count 为 0。

## 17. 研究依据

- Interoception 与 valence/arousal 的系统性关系：
  [The neurobiology of interoception and affect](https://pmc.ncbi.nlm.nih.gov/articles/PMC11222051/)
- internal-state drive 可建模为 homeostatic cost/learning：
  [homeostasis and reinforcement learning](https://www.sciencedirect.com/science/article/pii/S2352154625001305)
- affect-conditioned agent 必须将情感预测与安全/授权分离：
  [affective prompt safety architecture](https://www.sciencedirect.com/science/article/pii/S0950705126018289)

## 18. 未决项

1. Affect/Drive 向量维度和单位。
2. 是否公开 valence/arousal 给产品，还是只给内部调制。
3. Owner 可以观察或编辑的参数边界。
4. memory consent 下哪些交互可以形成 `AffectTag`。
5. 适应参数的 trial 周期与 rollback。
6. Zephyr 的实时开销与更新频率。

## 19. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 有界调制实现替换 | 已获所有者批准；未实现 |
| 自发维护/探索 Goal 信号 | 已获所有者批准；不授予权限，未实现 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
