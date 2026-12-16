# 低层设计（LLD）：Affect、Drive、内感受与长期适应

> 本文遵循[术语与文档写作规范](../terminology.md)。
> [Affect/Drive](../terminology.md#term-affect) 维护个体的感受和驱力，
> 向认知过程提供期望变化和奖惩线索，不授予权限，不证明动作完成。
> 本文不声称设备具有意识、主观感受或人格。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实；
> [API](../terminology.md#term-api)（应用编程接口）、字段和枚举值保留
> 稳定英文写法。

## 1. 目的与措辞

夹爪上的压力读数描述接触。连续搬运使电机余量下降，设备可能产生
减轻负担的需要。即使模型准确预测了读数，这项需要也不会因此消失。

本模块把有来源的信号转为有界、可解释的内部状态。项目中的“情感”指
这些状态对行为和学习的影响。驱力描述个体的需要。
[冲动](../terminology.md#term-impulse)表达眼下想改变什么，交给
[AI Core](../terminology.md#term-ai-core)（认知与编排模块）权衡。

它回答：

- 哪些内部/外部事件值得注意；
- 目前想趋近或避开什么，怎样才算需要得到满足；
- 一次行为前后，哪些需要得到满足，哪些负担仍在增加；
- 当前系统应更谨慎、更活跃或恢复资源；
- 是否提高验证、采样、记忆巩固或探索强度；
- 哪些交互经历与眼前的需要有关。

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
activity: eligible duration, rest, repetition, progress evidence
```

Action 输入必须分别表达 Receipt 的 `state`、`result` 和 `effect`。
`UNKNOWN` 是 `effect` 的取值，不得作为 Receipt `state`。按[回执状态机](action-broker.md#6-receipt-状态机)，
从 `RUNNING` 取消时固定记录 `effect=UNKNOWN`。Affect/Drive 不能据此推断
证据缺失或动作已经执行。

原始私人内容不得直接进入 Affect/Drive；只允许已授权的摘要、标签和
统计投影。

活动摘要必须区分可自主安排的时间、必要等待、恢复性休息和观测缺口。
过去的感受可以作为更新起点，不能把自身快照经内感受返回后再当作新刺激。
同一事件的重复投递不得重复累积奖惩。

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
下文的痛觉、压力和无聊是需要区分的派生含义，不向上述示例向量追加
未声明的维度。按配置用有界摘要和冲动引用表达，具体表示未决。

## 4. 单写者与确定性

`AffectService` 是 `AffectState` 的唯一写者。其他模块只能读取 immutable
snapshot，不得互相写入或直接修改字段。每次 tick 必须执行以下有界步骤：

```text
clamp input
 -> bounded decay/recovery
 -> bounded event update
 -> hysteresis
 -> confidence/stale update
 -> publish snapshot
```

约束：

- `dt=0` 或时间回退时必须显式拒绝本次更新或将 snapshot 标为 `stale`；
- 每步变化必须有上限；
- 没有持续输入且观测有效时，短期反应向配置基线回归。已知的持续负担
  和可确认的长期单调属于输入。断流不是无聊、休息或恢复的证据；
- Affect/Drive 关闭时输出中性 snapshot，不得破坏
  [Fast Loop](../terminology.md#term-fast-loop)（快环）或已批准 Action
  的安全与准入路径；
- overflow 必须饱和，不得 wrap；
- 参数必须版本化，并支持回滚。

## 5. Valence/Arousal/Drive 的工程含义

这些值不是道德或主观标签：

- `valence`：当前状态相对健康区间或已采纳目标的评价，负值表示不利；
- `arousal`：短期响应强度/资源调度压力；
- `urgency`：[deadline](../terminology.md#term-deadline) 或风险变化的有限调制；
- [`uncertainty`](../terminology.md#term-uncertainty)（未知范围）：需要
  观察、查询或 [Slow Loop](../terminology.md#term-slow-loop)（慢环）规划的
  信号；
- `novelty`：新状态或
  [prediction error](../terminology.md#term-prediction-error)（预测误差）；
- `energy_pressure`：恢复/节流需求；
- `interaction_relevance`：Owner 或 peer 交互上下文的强度，不表示服从。

下表描述不同信号如何影响选择。它们可以同时存在，不用一个正负总分
抵消彼此。涉及身体的判断必须保留对象和证据来源。

| 感受 | 形成依据 | 可能产生的冲动 |
| --- | --- | --- |
| 痛觉 | 某处出现可信的损伤或迫近损伤迹象。正常接触力、意外读数或一次任务失败不足以说明损害 | 避开该处受力、检查受影响部位 |
| 压力 | 短期负担消耗余量。反复超负荷且恢复不足时，累积压力在更长窗口内升高 | 减少并发、腾出恢复时间 |
| 挫败 | 同类尝试反复未达目标，现有办法收效很小 | 改换方法、求助或暂缓 |
| 无聊 | 在有余力的可支配时间里，长期缺少有意义的活动，或活动重复且缺少进展 | 寻找值得投入的其他事情 |
| 好奇 | 存在具体疑问，观察或实验有望区分不同解释 | 接近一个可验证的问题 |
| 成就感 | 有依据的目标达成，或在可比条件下掌握了新能力 | 巩固方法、尝试下一项挑战 |
| 满足感 | 某项需要持续得到满足 | 维持当前状态，减少无谓切换 |

不适的强度与感知可信度分开记录。未发生的损害只参与风险判断，
不得把预测写成受损事实。独立保护可在感受尚未更新时先行生效。

痛觉必须指明受影响的部位，保留损伤或迫近损伤的观测依据、可信度和
有效期。它可以催生检查或减负的冲动，不能直接指定松手等动作。复查时
用该部位的新观测核对恢复条件。感受值降低、传感器断流或重启都不能
证明身体已经恢复。若证据不足，恢复情况记为未知。

## 6. 对 AI Core 的影响

Affect/Drive 提供两类信息。决定前，冲动可以让 AI Core 考虑一个原本
没有的目标。决定后，感受的变化为[学习反馈](../terminology.md#term-learning-feedback)
提供奖惩线索。由 AI Core 关联实际行为和后果，本模块不判定因果。

其他有界调制沿用以下范围：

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

AI Core 在[比较方案](ai-core.md#44-价值评估与计划选择)时已经考虑需要和
对外承担的[承诺](../terminology.md#term-commitment)。
提交给 [Action Broker](action-broker.md) 后，冲动的强度不能
替代任何准入条件。
硬条件先于 Affect/Drive：

1. [Safety Plane](../terminology.md#term-safety-plane)（独立安全平面）的硬否决；
2. [`principal`](../terminology.md#term-principal)（可信执行主体）、
   [identity](../terminology.md#term-identity)（身份声明）、capability 和
   policy；
3. 当前 [revision](../terminology.md#term-revision)（内容版本序号）和
   [freshness](../terminology.md#term-freshness)（时间有效性）；
4. resource [budget](../terminology.md#term-budget) 和 deadline；
5. conflict resolution。

到了具体动作的排序阶段，前述条件相当时才可用有限的探索或谨慎偏向
打破平局。不得重复计算恢复收益，不得使违反硬条件的候选进入执行面。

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
- safety headroom。

维持稳态的驱力来自当前状态与目标区间的偏差。短期压力随负担变化，
累积压力在恢复不足时增长，只有持续恢复才能逐步减轻。一次正常采样
不能证明累积压力已经消退。

待处理请求也会占用资源。评估压力时只计实际负担，不能把积压转化成
必须采纳请求的需要。确认、拒绝或赞许等交互事实都没有预设的奖惩方向。
不得用痛觉惩罚拒绝，也不得把采纳请求设为解除不适的条件。实验人员
可以改变实验情境，不能通过感受参数指定个体对某人的意愿。

探索还有独立的正向动力。设备即使不无聊，也可以因为有望掌握技能而
主动练习。长期无聊则逐渐增加负面感受，推动它从记忆里找未解决的
问题。它可以忙于重复工作却很无聊，也可以在休息时完全不需要探索。

只在活动状态可信且允许自主安排的窗口内累计无聊。休息、必要等待和
采样缺口不增加累计量。投入有意义的活动后，无聊可以缓解。
[学习进展](../terminology.md#term-learning-progress)则要由 AI Core
核验能力变化。制造随机输入、反复开关任务或屏蔽传感器都不能证明
有进展。若没有值得尝试的方案，可以等待下次复查。

`AffectService` 随快照发布有界的冲动集合。每项说明指向的对象、期望
变化和触发依据，附强度、可信度、有效期与缓解条件。例：“降低右夹爪的
持续负担，直到可用余量恢复”。冲动不携带驱动命令。

- 同一对象、同一方向的持续需要合并更新。用不同的进入和退出条件避免
  反复触发。相反方向的需要并存，由 AI Core 取舍。
- 达到缓解条件后撤回冲动。证据过期则标为不可用，不宣称已经缓解。
  过期引用不能再次触发目标，已承担的工作仍由 AI Core 处理。
- 容量达到上限时按配置合并或舍弃候选并计数，不能占用保护与回读容量。

AI Core 可以采纳恢复目标，也可以先履行承诺，再安排探索。Affect 不
直接提交 Action。执行仍受 capability、Safety Plane 和 Action Broker 约束。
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

## 13. 失败与降级

| 故障 | 处理 |
| --- | --- |
| `AffectService` tick timeout | neutral/stale snapshot |
| invalid input | 拒绝本 tick，记录 |
| time rollback | stale，不重置为高/低权重 |
| memory unavailable | Affect/Drive base tick still works，无 episodic tag |
| model-derived label absent | deterministic rule fallback |
| parameter corruption | rollback baseline/last valid |

这里的 `stale` 是 Affect/Drive snapshot 的质量属性，不是 Receipt `state`。

## 14. 负向测试

- 正常接触、连续失败和有损伤依据的接触分别回放。前两者不能仅因读数
  大或预测失准而记为受损，后者必须保留来源和受影响对象；
- 固定身体状态，改变请求来源、积压量和处置结果。只因接受或拒绝而
  新增的痛觉、缓解奖励或合作偏向均为 0；
- 分别注入遮蔽读数、感受值归零和反复制造再解除同一负担的轨迹。
  前两者不能计为恢复。后者必须保留负担代价，不能靠反复缓解累计进步；
- 对比一次负荷峰值、反复负荷和持续恢复。检查短期反应与累积压力的变化，
  单帧恢复、断流和重启不得当作负担已缓解的奖励；
- 对比同样长的单调活动、必要等待、休息和输入缺失。只有有依据的单调
  时段增加无聊。无聊很低时，明确的学习机会仍能引出探索冲动；
- 同时产生恢复和探索冲动，检查合并、迟滞、超限、过期与撤回。重复投递
  同一事件和回送旧快照不得放大奖惩；
- Affect/Drive 值达到边界时不能越过 `ENTELEA_E_PERM` 或 Safety Plane 拒绝；
- Owner、policy 和 safety revision 保持不变；
- valence 不能把 `effect=UNKNOWN` 改为 `CONFIRMED`；
- stale、rollback 和重启不得复活已失效 capability、policy 或 permit；
- Affect/Drive 关闭时不得破坏 Fast Loop；
- delete experience 同时删除 AffectTag、index 和待处理训练队列；
- model 注入的“angry/fear”文本不直接改状态；
- parameter overflow、非法单位、时间回退和 clamp 边界；
- `dt=0` 不得产生除零、权重突变或隐式默认更新。

## 15. 验收指标

- 固定请求、授权和安全状态，切换 Affect/Drive 后，安全拒绝结果完全一致；
- 允许排序和预算内的采样变化，动作级别与预算上限不得改变；
- 每个 AffectState snapshot 都可追溯输入集合；
- 相同输入、时钟、参数和初始状态可复现冲动的出现与撤回。仅改变感受
  时，额外生成的执行许可和直接提交的 Action 均为 0；
- tick 有固定上界和 deterministic replay；
- rollback 恢复参数与基线测试；
- `effect=UNKNOWN` 不因 Affect/Drive 值变化而自动重试或改为 `CONFIRMED`；
- subjective/diagnostic claim count 为 0。

<a id="pain-evaluation"></a>
### 15.1 痛觉对自我保护的作用

用离线回放核对信号、冲动和[学习归因](ai-core.md#11-学习与适应)。
同一段录制数据不能证明换个动作会更好。比较行为后果时使用能随动作
改变结果的闭环仿真，不以造成真实损伤为测试手段。

| 对照组 | 痛觉参与的范围 | 比较目的 |
| --- | --- | --- |
| 基线 | 记录信号，不参与选择或学习 | 观察已有控制及保护能做到什么 |
| 即时响应 | 当前冲动参与选择，不沿用痛觉经历 | 与基线比较当次避险 |
| 经历学习 | 即时响应，并使用获准的痛觉经历 | 与即时响应组比较下次能否提前避险 |

各组保持相同的初始条件、任务机会、其他感受机制和独立保护。用未参与
练习的场景改变负担、可用支撑和外部协助，另设无需避险的正常场景。
依据独立于痛觉输出的仿真身体状态，按任务机会统计进入风险状态的频率、
持续时间和损伤程度。另记提前避险、独立保护介入、误避和正常任务完成
情况。区分个体主动改变行为、实验人员协助和独立保护介入的效果。

比较前固定样本要求、风险改善判据和正常活动的可接受下限。只有达到
相应判据才可报告该组的改善。压低感受值、拒绝全部活动或依靠保护
接管不能证明学会避险。样本不足或无法区分干预时结论为未知。
仿真结论不替代设备保护验收。

## 16. 研究依据

- [奖赏中的感受、欲求和学习](https://pmc.ncbi.nlm.nih.gov/articles/PMC2756052/)
  支持区分当下的趋向与事后的学习，不把三者压成一个变量。
- [稳态强化学习](https://pmc.ncbi.nlm.nih.gov/articles/PMC4270100/)用内部
  偏差的减小解释恢复的奖励价值。本设计另保留能力增长的正向价值。
- [无聊与目标切换](https://pmc.ncbi.nlm.nih.gov/articles/PMC4217586/)提出
  无聊可能推动寻找替代目标。[机器人内在动机研究](https://doi.org/10.1109/TEVC.2006.890271)
  则用学习进展引导探索。两者是设计依据，不是设备已具备主观感受的证据。
- Interoception 与 valence/arousal 的系统性关系：
  [The neurobiology of interoception and affect](https://pmc.ncbi.nlm.nih.gov/articles/PMC11222051/)
- internal-state drive 可建模为 homeostatic cost/learning：
  [homeostasis and reinforcement learning](https://www.sciencedirect.com/science/article/pii/S2352154625001305)
- affect-conditioned agent 必须将情感预测与安全/授权分离：
  [affective prompt safety architecture](https://www.sciencedirect.com/science/article/pii/S0950705126018289)

## 17. 未决项

1. Affect/Drive 向量维度和单位。
2. 是否公开 valence/arousal 给产品，还是只给内部调制。
3. Owner 可观察的范围及经独立验证可调整的身体参数，不含指定合作意愿的设置。
4. memory consent 下哪些交互可以形成 `AffectTag`。
5. 适应参数的 trial 周期与 rollback。
6. Zephyr 的实时开销与更新频率。
7. 身体负担的证据条件、累积与恢复时间尺度、无聊判定窗口、冲动容量和迟滞参数。

## 18. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 有界调制实现替换 | 已获所有者批准；未实现 |
| 自发维护/探索 Goal 信号 | 已获所有者批准；不授予权限，未实现 |
| 感受、冲动、探索动机与奖惩线索 | 已获所有者批准；未实现 |
| 取消回执作为感受输入的含义 | 已获所有者批准；未实现 |
| 章节编号 | 已获所有者批准；运行语义未改变 |
| 交互反馈边界与痛觉有效性对照 | 已获所有者批准；未实现 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
