# LLD：Affect、Drive、内感受与长期适应

## 1. 目的与措辞

本模块提供 AI Core 的内部调制状态，不声称机器具有主观感受或意识。
“情感”在项目中只表示有界、可解释的 valuation/arousal/drive state。

它回答：

- 哪些内部/外部事件值得注意；
- 当前系统应更谨慎、更活跃还是恢复资源；
- 是否提高验证、采样、记忆巩固或探索强度；
- 如何生成稳定、可解释的交互倾向。

它不回答“是否允许执行”。

## 2. 输入

AffectService 接收已归属、带时间/质量的信号：

```text
interoception: temperature, power, memory, storage, CPU load
action: failure, timeout, unknown, success, recovery
sensor: novelty, prediction error, threat proxy
interaction: user/peer delay, rejection, acknowledgement
memory: source/consent-approved event summary
model: unavailable, latency, uncertainty, cost
```

原始私人内容不得直接进入 Affect；只允许摘要、标签和权限内统计。

## 3. 状态向量

建议使用版本化固定向量，不在运行期随意扩维：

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

现有实现的四维 `entelea_affect_state_t` 是机制原型，不直接等于以上语义。
正式字段和平台占用待 owner 冻决。

## 4. 单写者与确定性

AffectService 是唯一写者。其它模块只读 immutable snapshot，不能互相写。
每次 tick：

```text
clamp input
 -> bounded decay/recovery
 -> bounded event impulse
 -> hysteresis
 -> confidence/stale update
 -> publish snapshot
```

约束：

- dt=0 或时间回退显式拒绝/标 stale；
- 每步变化有上限；
- 无刺激时向配置 baseline 回归；
- 关闭时输出中性 snapshot，不破坏 assistant/action；
- overflow 饱和，不 wrap；
- 参数版本化、可回滚。

## 5. Valence/Arousal/Drive 的工程含义

这些值不是道德或主观标签：

- `valence`：目标/健康相对偏好值，负为偏离；
- `arousal`：短期响应强度/资源调度压力；
- `urgency`：deadline/风险变化的有限调制；
- `uncertainty`：需要观察、查询或 slow planning 的信号；
- `novelty`：新状态或 prediction error；
- `energy_pressure`：恢复/节流需求；
- `interaction_relevance`：响应 owner/peer 的上下文强度。

## 6. 对 AI Core 的影响

Affect 只能参与以下系数：

| 使用面 | 允许影响 |
| --- | --- |
| Attention | 有界 salience weight |
| Fast/Slow route | 提高 uncertainty/novelty 的 slow escalation |
| Model budget | 有界采样/验证强度和节流 |
| Memory | consolidation/readback priority |
| Interaction | response tone/verbosity |
| Recovery | retry wait/cooldown within fixed envelope |

Affect 不能：

- 授权 App/Tool/I/O；
- 修改 ActionLevel、capability、policy、permit；
- 把 `effect=UNKNOWN` 改 CONFIRMED；
- 修改安全阈值或验收判据；
- 删除记忆同意/删除规则；
- 为高风险动作打开无人批准。

## 7. 动作仲裁中的使用

仲裁先执行硬条件：

1. Safety；
2. identity/capability/policy；
3. current revision/freshness；
4. resource and deadline；
5. conflict resolution。

affect 只能在第 5 步后作为有限 tie-break 或 cautious/exploratory bias，
且权重不得让低安全候选胜过更高安全候选。

## 8. 情景记忆与标签

每次经历可选绑定：

```text
AffectTag
  valence_delta
  arousal
  novelty
  uncertainty
  memory_priority
  source_confidence
```

标签与 memory entry 分离；删除经历时同时处理派生标签、索引和训练队列。
无 consent 不写 long-term tag。

## 9. 内感受与身体状态

Interoception 是 Affect 的重要输入，但不能与主观体验混同。必须保留：

- physical measurement/source；
- measurement confidence；
- unit/range/calibration；
- derived flag；
- freshness/stale。

例如“temperature=78°C”是观测事实；“thermal_pressure=high”是派生状态；
二者都应可追溯，后者不能覆盖前者。

## 10. Homeostasis 与 Drive

可把 device homeostasis 表示成一组目标区间：

- energy reserve；
- temperature；
- memory/storage headroom；
- task backlog；
- network/model dependency；
- interaction backlog；
- safety headroom。

drive = bounded deviation from configured homeostasis range。设备维护这些
目标的行为仍需 capability/safety/Action Broker。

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

1. schema/parameter bound；
2. isolated replay/evaluation；
3. safety/capability invariance proof；
4. limited trial；
5. promote/rollback。

若 Affect off，长期参数冻结但基础 AI/Action 仍工作。

## 12. 模型与平台配置

### Zephyr

- 小型固定维度数组；
- 单 writer/tick；
- 只读 snapshot；
- 无原始文字/媒体进入 Affect；
- 资源不足时降为 neutral + stale。

### Linux/Windows

- 可扩展 interoception，仍保持 bounded vector；
- 原始上下文只做外部派生；
- 模型可生成标签候选，但必须由规则/验证器写入；
- Affect 任务与模型/Tool worker 分离。

## 13. 现有机制映射

- [affect contract](../../framework/services/affect/contract.md)
- `framework/services/affect/affect.c`
- 现有四维 `level[4]` tick 与 adaptation history 是机制样例；
- `config_matrix.c` 的 affect=needs-memory 仍代表产品依赖，不代表全部 AI Core。

## 14. 失败与降级

| 故障 | 处理 |
| --- | --- |
| Affect task timeout | neutral/stale snapshot |
| invalid input | 拒绝本 tick，记录 |
| time rollback | stale，不重置为高/低权重 |
| memory unavailable | Affect base tick still works，无 episodic tag |
| model-derived label absent | deterministic rule fallback |
| parameter corruption | rollback baseline/last valid |

## 15. 负向测试

- affect=100 不能越过 `E_PERM/SAFETY`；
- owner policy/safety revision 不变；
- `effect=UNKNOWN` 不受 valence 改变；
- stale/rollback 不复活授权；
- affect off 不破坏 Fast Loop；
- delete experience 同时删除 affect tag/index；
- model 注入的“angry/fear”文本不直接改状态；
- parameter overflow/clamp。

## 16. 验收指标

- 与 Affect 关闭相比，安全拒绝结果完全一致；
- 其对 ActionLevel 的影响范围可证明为排序/预算内；
- 每个 affect snapshot 都可追溯输入集合；
- tick 有固定上界和 deterministic replay；
- rollback 恢复参数与基线测试；
- subjective/diagnostic claim count 为 0。

## 17. 研究依据

- interoception 与 valence/arousal 的系统性关系：
  [The neurobiology of interoception and affect](https://pmc.ncbi.nlm.nih.gov/articles/PMC11222051/)
- internal-state drive 可建模为 homeostatic cost/learning：
  [homeostasis and reinforcement learning](https://www.sciencedirect.com/science/article/pii/S2352154625001305)
- affect-conditioned agent 必须将情感预测与安全/授权分离：
  [affective prompt safety architecture](https://www.sciencedirect.com/science/article/pii/S0950705126018289)

## 18. 未决项

1. Affect 向量维度和单位。
2. 是否公开 valence/arousal 给产品，还是只给内部调制。
3. owner 可观察/编辑的参数边界。
4. memory consent 下哪些交互可形成 affect tag。
5. 适应参数的试用周期与 rollback。
6. Zephyr 实时开销与更新频率。

## 19. 开发进度

| 项目 | 状态 |
| --- | --- |
| 详细 LLD | 已完成 |
| 4 维 deterministic tick | 已实现原型 |
| adaptation history/rollback | 已实现原型 |
| AI Core attention/modulation 接入 | 未开始 |
| Interoception typed input | 未开始 |
| Experience/AffectTag integration | 未开始 |
| product parameter semantics | 未裁决 |
