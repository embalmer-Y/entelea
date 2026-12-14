# 低层设计（LLD）：Sensorimotor

> 本文遵循[术语与文档写作规范](../terminology.md)。
> [`SensorSample`](../terminology.md#term-sensor-sample)、
> [`StateEstimate`](../terminology.md#term-state-estimate)、
> [Prediction](../terminology.md#term-prediction)、
> [feedback](../terminology.md#term-feedback)、
> [readback](../terminology.md#term-readback) 与
> [evidence](../terminology.md#term-evidence) 各有不同语义，不得互作同义词；
> [API](../terminology.md#term-api) 类型和状态值保留稳定英文写法。

## 1. 目的

[Sensorimotor](../terminology.md#term-sensorimotor) 把输入传感和输出动作
组织成可验证闭环：

```text
SensorSample
 -> preprocessing
 -> StateEstimate / fusion
 -> World Model Prediction
 -> ActionIntent
 -> Action Broker -> App Operation / platform adapter -> Safety Plane
 -> execution command
 -> feedback
 -> prediction error and state update
```

它是 AI Core 与物理/数字设备之间的 I/O 中枢，不是单独的图像、音频或
driver manager。每次 Action 必须可追溯到输入、Prediction、
[Action Broker](../terminology.md#term-action-broker) 授权、执行和 feedback。

## 2. 模块边界

Sensorimotor：

- 统一采样和设备状态表示；
- 维护传感时基、序号、quality 和
  [freshness](../terminology.md#term-freshness)；
- 生成当前 [StateEstimate](../terminology.md#term-state-estimate) 和短期
  [Prediction](../terminology.md#term-prediction)；
- 把 [prediction error](../terminology.md#term-prediction-error) 送入
  Attention、Fast Loop 和 Slow Loop；
- 向受控输出适配器提供与已授权动作匹配的预期反馈；
- 保存有版本和时效的预期观测，并与实际
  [feedback](../terminology.md#term-feedback) 比较。

它不：

- 改写 safety/policy/capability；
- 声称没有反馈的动作已完成；
- 直接读取 SecretStore；
- 自动重试 `effect=UNKNOWN` 的物理动作；
- 运行任意模型生成的驱动代码。

## 3. 三类输入

### 3.1 Exteroception

[Exteroception](../terminology.md#term-exteroception) 表示外部世界输入：

- camera/image、microphone/PCM、触摸、温度/距离、通信状态；
- 文件/命令/GUI/网络事件；
- 其他设备的有签名 observation/offer。

### 3.2 Proprioception

[Proprioception](../terminology.md#term-proprioception) 表示设备自身姿态、
App 和执行状态：

- GPIO/PWM/power/channel readback；
- 任务/进程/App/线程状态；
- actuator position/limit/current；
- clock, queue depth, buffer ownership。

### 3.3 Interoception

[Interoception](../terminology.md#term-interoception) 表示内部健康与资源：

- CPU/heap/storage/power/temperature；
- model queue/latency/cost；
- network/model/storage dependency；
- error/timeout/reset count；
- affect/drive snapshot；
- security/policy revision。

Interoception 数据必须与 Exteroception observation 分开，防止把设备故障
误当作 World State。

## 4. `SensorSample`

[`SensorSample`](../terminology.md#term-sensor-sample) 是一次采样或平台事件
的版本化记录：

```text
SensorSample
  sample_id
  sensor_id
  modality
  source_device
  source_channel
  timestamp / sequence
  clock_quality
  calibration_revision
  payload_digest / locator
  quality
  confidence
  uncertainty
  staleness_deadline
  effect_scope
```

规则：

- 原始大载荷可在 media/artifact store，只在 sample 中放摘要/locator；
- 采集权、保存权、上传权、记忆权分别判定；
- [quality](../terminology.md#term-quality) 和
  [confidence](../terminology.md#term-confidence) 不得省略后由消费者猜；
- [uncertainty](../terminology.md#term-uncertainty) 必须使用 schema 声明的
  表示，不能只写“未知程度较高”；
- 时钟质量 unknown 时只用事件序号或明确无时间语义；
- 同一物理数据的多路观测必须可关联，而不是被隐式覆盖。

## 5. 预处理与特征

每种模态可有独立 pipeline：

```text
raw -> validation -> timestamp -> calibration
    -> denoise/normalize -> feature
    -> uncertainty -> observation
```

预处理不得修改原始来源证明。派生 [observation](../terminology.md#term-observation) 记录：

- parent sample digest；
- algorithm/model version；
- confidence；
- calibration；
- elapsed time；
- failure/partial flag。

图像、音频、文本、telemetry 和 OS 事件均使用同一
[provenance](../terminology.md#term-provenance) 形状，但不强迫统一 payload
格式。

### 5.1 模块化反馈与注意力

2026-12-03 确认：feedback 从采集到消费分为可独立验证的模块，并为
[Attention policy](../terminology.md#term-attention-policy) 预留替换点。
以下是已确认的 [Architecture Increment](../terminology.md#term-aic) 3
（AIC-3）链路；模块表示职责边界，不要求每一级各占一个进程或线程。

```text
Safety input -> L0 Safety/Servo
Platform I/O -> source adapter -> normalized observation -> validation / routing
  validation / routing -> Action readback -> correlation/confirmation -> Broker Receipt + evidence
  validation / routing -> control event -> bounded deterministic input -> L1 Fast Loop
  validation / routing -> telemetry    -> window/features -> Attention policy -> Workspace
```

| 模块 | 输入与输出 |
| --- | --- |
| 平台采集 Adapter | 将 Linux/Zephyr 的 driver input 映射为共同 `SensorSample` 语义，保留来源、通道、时基、序号和 quality；不接受 App 自报的硬件来源。 |
| 校验与确定性分流 | 校验来源、有效性和时效。按受信配置及通道角色分流，不依据模型分数或来宾声明决定类别。L0 的互锁和停止输入不经过该分流器，可旁路镜像至诊断。 |
| readback 关联与确认 | 以实际 submission evidence 为锚，把独立测量关联到请求、目标通道和观测窗口，校验来源及 freshness；向 Broker 提供确认依据，向 Observability 提供可追溯 evidence。 |
| 控制输入 | 将经校验的状态和故障事件送给 Fast Loop 规则；可附带结果摘要供认知消费，但不能等待 [`AttentionItem`](../terminology.md#term-attention-item) 选中后才交付。 |
| 特征窗口 | 对允许进入注意力的观测做有界采样、规整和特征提取；保留源样本引用以及窗口和特征版本。 |
| Attention policy | 输入有界候选窗口及上下文 revision，输出候选引用和优先分数。由 host 检查引用、时效、revision 和 budget 后形成 [`AttentionItem`](../terminology.md#term-attention-item)；策略不能制造 observation、改写终态或直接提交 Action。 |

首批用确定性规则作为策略实现和对拍基线。Fast Loop 规则直接消费心跳
过期和 readback 异常，发起状态查询或经 Broker 授权的恢复请求，不等待
Attention 排序。未来模型可以通过相同接口先以影子模式比较同一窗口，不参与
实际投递；策略超时、故障、超预算或输出无效时回退到规则。首批不引入模型
依赖，也不要求统一二进制 ABI。

Safety 输入、控制事件、关键 readback 和终态不与普通
[telemetry](../terminology.md#term-telemetry) 竞争可丢容量；取消和撤销
走预留控制通道。执行前不能保障关键跟踪时必须拒绝相关 Action；若已经可能
产生物理效果但无法确认，按 Broker 合同记录 `effect=UNKNOWN`。详见
[物理 I/O](physical-io.md#5-闭环序列) 和
[可观测性](observability.md#71-aic-3-分路观测)。

### 5.2 消费者输入合同

采集 Adapter 不依赖具体模型。每个消费者在可信装配时声明其输入合同，
只使用满足以下要求的有界窗口：

| 内容 | 规则 |
| --- | --- |
| 模态与载荷 | 通道 schema、类型/形状上限、单位及适用 frame；必需/可选分别声明 |
| 时间 | 采样时点与 clock domain、最大年龄、历史窗口和对齐容差；到达/处理时间另记 |
| 质量 | 所需 quality、校准版本和 uncertainty 表示；unknown 不伪装为高质量 |
| 缺失/丢样 | 明确允许的缺口及缺失标记；超界降级或拒绝，不用 stale/零值补成实测 |
| 所有权 | 样本引用、窗口版本、载荷访问许可、释放与取消后的保留期限 |

单位和坐标可以由通道 descriptor 引用，不能要求消费者凭数值猜测。
异步模态保留各自序号和采样时间；对齐须有可信时基映射和误差界。无法
证明同步就标记不能联合使用，不把最近到达的数值冒充同时采样。

真实观测、派生特征、估计和预测使用分开的字段/引用。特征必须绑定源
窗口与[模型数据变换](../terminology.md#term-model-transform)版本。
模型内部可以按训练合同 padding 或归一化，但必须保留缺失语义，不得
把填充值反写成 SensorSample。新模态可扩展已有窗口，不迫使旧消费者
接受不认识的必需语义；协议兼容仍遵守 Common。

原始媒体与模型 tensor 不进入每轮 CognitiveFrame。窗口可引用受控载荷，
引用不授予读取、保存或外发权限；引用失效显式失败。此合同不把关键控制
与回读改道至 Attention，AIC-3 仍仅用已批准的确定性输入和规则。

## 6. `StateEstimate` 与融合

State Estimator 将异步输入转换为有限的
[`StateEstimate`](../terminology.md#term-state-estimate)：

```text
StateEstimate
  state_id
  estimate
  covariance / uncertainty
  contributing_samples[]
  last_update
  valid_until
  conflict_flags
  state_revision
```

首期允许：

- last-observation-wins（只限幂等状态）；
- 固定滤波/卡尔曼类状态估计；
- 规则融合；
- 小型确定性 model。

禁止：

- 不记录来源的多模态平均；
- 用 stale data 填充缺失 feedback；
- 不同 clock/coordinate frame 混算；
- 用 Large Language Model（LLM）自由文本直接覆盖状态估计。

## 7. DeviceFrame 与设备模型

每个可控对象都有稳定
[`DeviceFrame`](../terminology.md#term-device-frame)：

```text
DeviceFrame
  body/device frame
  sensor frame
  actuator frame
  calibration transform
  units
  bounds
  safety envelope
```

Action、SensorSample 和 World Model 只能在显式定义的 frame 中转换。
跨节点数据必须同时携带 source node 和 frame，不允许把 A 设备坐标默认为
B 设备坐标。

## 8. World Model 与 Prediction

[World Model](../terminology.md#term-world-model) 对输入状态和 Action 产生
短期 [`Prediction`](../terminology.md#term-prediction)：

```text
Prediction
  prediction_id
  parent_action_intent
  state_revision
  predicted_observation[]
  horizon
  confidence
  model_version
  expiry
```

模型至少覆盖：

- 预期 actuator/sensor readback；
- 预期 App/Task/Process 状态；
- 预期网络/Factory Receipt；
- 常见 failure mode 和 fallback；
- 传感延迟/噪声 envelope。

World Model 不验证 Action 权限，也不把 Prediction 当 Receipt 或 effect
evidence。

### 8.1 预测角色与用途

World Model 表示系统所能提供的预测能力集合，不要求同一个模型预测设备、
App、网络和 Factory。各实现明确覆盖的状态/动作/观测 schema；不能覆盖
时返回不支持，不用自由文本充当预期数值。

预测分为两个用途，仍使用本模块拥有的 Prediction 语义：

- **候选预测**：对未执行动作做只读比较，绑定输入窗口与候选参数摘要；
  计算本身需符合数据/模型调用授权，但不要求先批准该物理候选。
- **提交关联预测**：绑定实际 command/submission 引用、输入状态、模型/
  处理器版本、时距与可比较的输出单位。用于与真正发生的反馈比较。

二者都不是执行授权或 effect evidence。若后续转换/限幅改变命令，必须
重新建立适用预测，或显式标记原预测不适用；不得把候选预测绑定到另一
条实际命令上。没有可用学习预测不等于可以缺少操作规定的反馈窗口和
独立确认；必需预测能力不可用时，按操作合同拒绝或使用已批准基线。

预测结果至少明确目标观测、时距、预期值/区间、输入依赖及有效期。模型
不确定性、操作成功 tolerance 和 Safety 硬限值分别由各自合同定义；
不能通过放宽预测区间改变成功判据或安全边界。
已超适用域、缺必要输入或无法校准不确定性时，必须明确不可用/未知，
不把高 confidence 当作物理保证。纯 latent 预测只能被匹配的消费者使用，
不能直接与实测力或位置相减。

### 8.2 估计与预测的升级路径

规则/滤波及确定性前向模型作为可验证基线。学习模型经相同输入合同
评估，可采用模态专用编码、概率预测或内部隐状态，不冻结公共编码器
拓扑或 latent 维度。首批不要求学习状态估计或控制。

对拍覆盖缺模态、乱序/丢样、未知单位/frame、校准变更、输出无效和模型
超时；在留出 episode/工况上比较预测误差、各时距区间覆盖率和延迟。
回放只验证记录过的条件，不证明另一候选动作的反事实结果。

## 9. 动作输出

[AI Core](../terminology.md#term-ai-core) 生成
[`ActionIntent`](../terminology.md#term-action-intent)，由
[Action Broker](../terminology.md#term-action-broker) 裁决后交给 App
Operation 或 [platform adapter](../terminology.md#term-platform-adapter)。
受控物理输出仍经过 Safety [gateway](../terminology.md#term-gateway)。

```text
ActionIntent -> ActionRequest -> approved MotorProgram/ToolPlan
             -> Safety/Resource gate
             -> command
             -> predicted_observation / evidence requirements
             -> physical/digital feedback
```

Motor/Tool Program：

```text
MotorProgram
  program_id
  action_lease
  target capability
  steps[]
  preconditions
  safety envelope
  command bounds
  expected_feedback
  timeout
  abort path
```

高层 Plan 可以长；底层程序必须可在有限时间内停止。
代码字段 `expected_feedback` 只描述命令成功时需要收集和核对的 feedback
契约，不表示该 feedback 已经存在。

### 9.1 有界动作段扩展点

未来策略可以通过 MotorProgram 表达短动作段，不引入另一套执行权。
具体动作流协议留具身批次；启用前至少冻结：

- 目标通道、单位、frame、关节顺序及绝对/相对动作含义；
- 输入参考状态/校准、起始时间、步间隔、预测长度与允许执行长度；
- 最大段容量、已消费部分与可替换部分、lease/expiry 和中止条件；
- 新段替换的关联、连续性与重新校验条件，以及缺下一段时的设备 fallback。

新结果不能改写已提交部分、重放旧段或延长授权。预测段平滑不证明可执行；
每次实际提交仍经唯一 Safety gateway，停止/撤销不等待推理完成。控制器
可以在已批准程序和包络内闭环，不要求每个伺服采样都发起一次模型调用。
若动作模式、限幅或设备状态不兼容，必须拒绝或走已批准停止路径。

这里的段时序不是 AIC-3 的必需功能，也不将 L1 学习策略变成 L0 控制器。

## 10. Prediction 与闭环确认

每条输出命令可以保存与当前 command、revision 和
[`ActionLease`](../terminology.md#term-action-lease) 绑定的 Prediction：

- 预期状态/传感；
- 允许反馈窗口；
- 最大误差；
- 是否需要 readback；
- abort 条件；
- Request/Receipt 关联。

AIC-3 的回读记录至少包含 I/O 子动作 ID、通道、来源代次、序号、单调时钟域、采样时间、值与质量。
只有与实际提交关联、发生在提交之后且位于确认窗口内的独立测量，才可用于效果确认；来源和通道须匹配，质量须有效，数值须满足操作判据。不同或未知时基不能直接用于时间比较。同一条迟到回读可作为对账证据，不能重写终态。

效果确认映射到 `ActionReceipt` 的
[`effect`](../terminology.md#term-receipt-effect)，不是 Receipt `state`：

1. `CONFIRMED`：真实 readback/独立证据满足 contract；
2. `NONE`：动作未开始，或独立契约已证明没有副作用；
3. `UNKNOWN`：动作已开始或提交点不明、且没有足够反馈确认效果。

只因没有 feedback，不能一律得到 `UNKNOWN`；必须先确认 Action 是否可能
已经开始以及是否存在副作用。模型 Prediction 与 feedback 相符，不自动把
`UNKNOWN` 变为 `CONFIRMED`；Prediction 只减少查询空间。

## 11. Prediction error

[prediction error](../terminology.md#term-prediction-error) 表示观测与预测的
兼容比较结果：

```text
error = observed - predicted
normalized_error = error / tolerance
```

处理层级：

| 误差 | 处理 |
| --- | --- |
| 小且稳定 | 更新 `StateEstimate` |
| 中等一次 | 增加采样、确认 ActionReceipt |
| 持续中等 | 生成校准候选并降级依赖该观测的操作 |
| 大误差 | 取消请求、进入安全态并转 Slow Loop 诊断 |
| 无法归因 | 按操作结果记录终态。效果未知时记录 `effect=UNKNOWN`，禁止自动重试非幂等动作 |

Affect/novelty 可以提高误差的 attention weight。Safety threshold 由独立
policy 控制。

## 12. 时序与控制层级

```text
L0 Safety/Servo (outside AI Core): local closed-loop control and protection
L1 Fast Loop: state estimation, bounded rules, action proposals
L2 Slow Loop: planning and world-model analysis
L3 Consolidation: observation and outcome records
L4 Development: App versions and parameter candidates
```

层级与 [系统 HLD](../hld.md#51-五层控制时钟) 一致。L0 独立运行并保持对
输出的最终裁决。上层可以提出 [Goal](../terminology.md#term-goal)、参数
和 App 版本候选；候选按各自的
验证与交付流程生效。

## 13. 平台配置

### Zephyr

- ISR/DMA 只采集短副本，不入模型；
- 队列、驱动、安全和时钟通过平台端口接入；
- Fast Loop 按固定线程和工作队列 budget 提交 ActionRequest；
- model、update 和 Slow Loop 不占用 Safety thread。

### Linux/Windows

- camera/audio/GUI/process/network 适配器可并行；
- Tool/Model worker 与实时 control 分进程；
- 高带宽数据使用 shared memory/handle，但权限由 Broker。

## 14. 多设备坐标与反馈

[peer](../terminology.md#term-peer) observation 必须带 node id、frame、
sample id、clock quality 和签名。
设备 A 对 B 的 Prediction 不替代 B 的本地 feedback；A 只能对自己的任务
结果持有 `CONFIRMED`。跨设备协作必须同时保留各自 Receipt。

## 15. 失败、取消与恢复

| 故障 | 处理 |
| --- | --- |
| sensor missing/stale | state unknown，依赖动作降级或拒绝 |
| timestamp rollback | `SensorSample` invalid，不更新 last good |
| calibration mismatch | 暂停依赖该校准结果的动作 |
| queue overflow | 普通观测可丢弃并计数，安全输入和关键反馈走各自路径 |
| command timeout | 按 Action effect 查询/确认，不自动重发 |
| feedback mismatch | abort/fail-safe/diagnose |
| model/Slow Loop down | 只使用 lower-level 已批准 policy |
| cross-device partition | local state continues，coordination remains degraded |

## 16. 安全不变量

- 所有输出 capability 与 Safety gateway 可机械化可达；
- Sensor data 不授予 Action 权限；
- Prediction 不替代真实 readback；
- 底层控制在批准的输出范围内运行；
- stale Safety/capability revision 禁止继续命令；
- Affect/Drive、model 或 peer 不能修改 tolerance 或 abort policy。

## 17. 与其他 LLD

- [AI Core](ai-core.md)：状态、Attention、Fast Loop、Slow Loop 和
  prediction error；
- [Action Broker](action-broker.md)：请求、权限、预算、Receipt；
- [物理 I/O](physical-io.md)：Actuation、Workcell 和制造；
- [可观测性](observability.md)：样本、误差、Receipt、evidence；
- [Zephyr](zephyr.md)/[Linux](linux.md)/[Windows](windows.md)：平台时序。

## 18. 验收

- 注入 clock rollback、stale、丢样、bad calibration；
- Prediction/feedback 延迟和误差统计；
- 已开始且可能有副作用的动作缺少有效 feedback 时才为 `effect=UNKNOWN`；
  未开始或明确无副作用的动作可为 `effect=NONE`；
- e-stop 中断受影响的物理输出及依赖该 Safety/控制路径的动作；只读、证据
  导出或独立审计是否继续由数据/权限 policy 决定；
- state revision 变化取消旧 command；
- cross-node frame mismatch；
- Fast Loop 在 Slow Loop unavailable 时保持获准功能。
- AIC-3 使用同一组带来源与时基的 observation，对比规则策略、关闭
  Attention 和注入策略超时/无效输出。
  允许 Workspace 的候选顺序和数量变化；同一测试动作的关键控制事件、回读确认和终态仍应按各自合同交付。
- 普通遥测满载时测量各路丢失、排队延迟和策略降级；关键证据缺口必须可查，不能被归到普通遥测丢样。

## 19. 研究依据

- 分层运动控制支持高层目标、低层半自治反馈：
  [Hierarchical motor control](https://pmc.ncbi.nlm.nih.gov/articles/PMC6889345/)
- cerebellar forward model 支持预测、effector state 与 feedback error：
  [Cerebellum, Predictions and Errors](https://pmc.ncbi.nlm.nih.gov/articles/PMC6340992/)
- predictive processing/active inference 支持 perception-action 共同
  prediction-error loop：
  [Predictive coding and active inference](https://pmc.ncbi.nlm.nih.gov/articles/PMC13687259/)

预测与动作段的研究依据：

- [DreamerV3](https://pmc.ncbi.nlm.nih.gov/articles/PMC12003158/)使用不同
  输入编码与循环隐状态；[TD-MPC2](https://arxiv.org/abs/2310.16828)展示
  无视频重建的 latent 规划。两者不定义本项目原始状态或安全证据。
- [Reactive Diffusion Policy](https://arxiv.org/abs/2503.02881)分开慢策略
  与触觉响应；[Real-Time Chunking](https://arxiv.org/abs/2506.07339)分开
  预测与执行长度。借鉴边界，不采用论文频率作为平台时限。
- [TouchWAM](https://arxiv.org/abs/2612.09653)与
  [N0-TWAM](https://arxiv.org/abs/2607.23783)作为联合触觉/动作预测的后续
  研究入口；预印本和特定硬件结果不保证对本设备泛化。

## 20. 未决项

1. 首期状态估计算法和 uncertainty representation。
2. 各平台 SensorSample/command deadline 与 tolerance。
3. raw media buffer 与 state summary 的边界。
4. 哪些固定控制功能由独立 L0 运行，以及各自的输出范围。
5. World Model 的最低可验证形态。
6. 跨设备坐标、同步和 frame schema。
7. AIC-3 按 §5.1、§10 实现分流与关联；确认窗口、各路容量和策略预算由实施配置和诊断数据定标。

## 21. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD 术语与语义边界 | T2 已获所有者批准；未实现 |
| 输入窗口、预测用途与动作段扩展 | 已获所有者批准；未实现 |
| 实现 | 未开始 |
| 实现验证与验收 | 未开始 |
