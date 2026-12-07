# LLD：感知、状态估计与感觉—运动闭环

## 1. 目的

本模块把输入传感和输出动作组织成可验证闭环：

```text
sensor sample
 -> preprocessing
 -> state estimation / fusion
 -> world model prediction
 -> action intent
 -> Action Broker -> App 操作或平台适配 -> Safety
 -> effector command
 -> real feedback
 -> prediction error and state update
```

它是 AI Core 与物理/数字设备之间的 I/O 中枢，不是单独的图像、音频或
驱动管理器。每次动作必须可追溯到输入、预测、权限、执行和反馈。

## 2. 模块边界

Sensorimotor Service：

- 统一采样和设备状态表示；
- 维护传感时基、序号、质量和新鲜度；
- 生成当前状态估计和短期预测；
- 把 prediction error 送入 Attention/Fast/Slow Loop；
- 向受控输出适配器提供与已授权动作匹配的预期反馈；
- 保存效应副本并对比实际反馈。

它不：

- 改写 safety/policy/capability；
- 声称没有反馈的动作已完成；
- 直接读取 SecretStore；
- 自动重试 `effect=UNKNOWN` 的物理动作；
- 运行任意模型生成的驱动代码。

## 3. 三类输入

### 3.1 Exteroception

外部世界输入：

- camera/image、microphone/PCM、触摸、温度/距离、通信状态；
- 文件/命令/GUI/网络事件；
- 其他设备的有签名 observation/offer。

### 3.2 Proprioception

设备自身姿态、App 和执行状态：

- GPIO/PWM/power/channel readback；
- 任务/进程/App/线程状态；
- actuator position/limit/current；
- clock, queue depth, buffer ownership。

### 3.3 Interoception

内部健康与资源：

- CPU/heap/storage/power/temperature；
- model queue/latency/cost；
- network/model/storage dependency；
- error/timeout/reset count；
- affect/drive snapshot；
- security/policy revision。

内感受数据必须与来自外部环境的观测分开，防止把设备故障误当作世界状态。

## 4. SensorSample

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
- `quality/confidence` 不得省略后由消费者猜；
- 时钟质量 unknown 时只用事件序号或明确无时间语义；
- 同一物理数据的多路观测必须可关联，而不是被隐式覆盖。

## 5. 预处理与特征

每种模态可有独立 pipeline：

```text
raw -> validation -> timestamp -> calibration
    -> denoise/normalize -> feature
    -> uncertainty -> observation
```

预处理不得修改原始来源证明。派生 observation 记录：

- parent sample digest；
- algorithm/model version；
- confidence；
- calibration；
- elapsed time；
- failure/partial flag。

图像、音频、文本、遥测和 OS 事件均使用同一 provenance 形状，但不强迫
统一 payload 格式。

### 5.1 模块化反馈与注意力

2026-12-03 确认：反馈从采集到消费分为可独立验证的模块，并为神经网络注意力预留替换点。
以下是已确认的 AIC-3 链路；模块是职责边界，不要求每一级各占一个进程或线程。

```text
Safety input -> L0 Safety/Servo
Platform I/O -> source adapter -> normalized observation -> trusted router
  trusted router -> action readback -> correlation/confirmation -> Broker Receipt + Evidence
  trusted router -> control event   -> bounded deterministic input -> L1 Fast Loop
  trusted router -> telemetry      -> window/features -> attention policy -> Workspace
```

| 模块 | 输入与输出 |
| --- | --- |
| 平台采集适配器 | 将 Linux/Zephyr 的驱动输入映射为共同 `SensorSample` 语义，保留来源、通道、时基、序号和质量；不接受 App 自报的硬件来源。 |
| 校验与确定性分流 | 校验来源、有效性和时效。按受信配置及通道角色分流，不依据模型分数或来宾声明决定类别。L0 的互锁和停止输入不经过该分流器，可旁路镜像至诊断。 |
| 回读关联与确认 | 以实际提交记录为锚，把独立测量关联到请求、目标通道和观测窗口，校验来源及新鲜度；向 Broker 提供确认依据，向可观测性提供可追溯证据。 |
| 控制输入 | 将经校验的状态和故障事件送给快环规则；可附带结果摘要供认知消费，但不能等待注意力选中后才交付。 |
| 特征窗口 | 对允许进入注意力的观测做有界采样、规整和特征提取；保留源样本引用以及窗口和特征版本。 |
| 注意力策略 | 输入有界候选窗口及上下文 revision，输出候选引用和优先分数。由宿主检查引用、时效、revision 和预算后形成 `AttentionItem`；策略不能制造观测、改写终态或直接提交动作。 |

首批用确定性规则作为策略实现和对拍基线。快环规则直接消费心跳过期和读回异常，发起状态查询或经 Broker 授权的恢复请求，不等待注意力排序。未来神经网络可通过相同接口先以影子模式比较同一窗口，不参与实际投递；策略超时、故障、超预算或输出无效时回退到规则。首批不引入模型依赖，也不要求统一二进制 ABI。

安全输入、控制事件、关键回读及终态不与普通遥测竞争可丢容量；取消和撤销走预留控制通道。执行前不能保障关键跟踪时拒绝相关动作；若已经可能产生物理效果但无法确认，按 Broker 合同记录 `effect=UNKNOWN`。详见[物理 I/O](physical-io.md#5-闭环序列)、[可观测性](observability.md#71-aic-3-分路观测)。

## 6. 状态估计与融合

State Estimator 将异步输入转换成有限 current estimate。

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
- 通过老数据“填充”缺失反馈；
- 不同 clock/coordinate frame 混算；
- 用 LLM 自由文本直接覆盖状态估计。

## 7. 坐标系与设备模型

每个可控对象有稳定 frame：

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

动作、传感和世界模型只能在显式定义的 frame 中转换。跨节点数据需同时
携带 source node 和 frame，不允许把 A 设备坐标默认为 B 设备坐标。

## 8. World Model 与预测

World Model 对输入状态和动作产生短期预测：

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
- 预期网络/Factory receipt；
- 常见 failure mode 和 fallback；
- 传感延迟/噪声 envelope。

World Model 不验证动作权限，也不把预测当 Receipt。

## 9. 动作输出

AI Core 生成 `ActionIntent`，由 Action Broker 裁决后交给 App 操作或平台适配器。受控物理输出仍经 Safety 网关。

```text
ActionIntent -> ActionRequest -> approved MotorProgram/ToolPlan
             -> Safety/Resource gate
             -> command
             -> Efference Copy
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

## 10. Efference Copy 与闭环确认

每条输出命令可以保存效应副本：

- 预期状态/传感；
- 允许反馈窗口；
- 最大误差；
- 是否需要 readback；
- abort 条件；
- Request/Receipt 关联。

AIC-3 的回读记录至少包含 I/O 子动作 ID、通道、来源代次、序号、单调时钟域、采样时间、值与质量。
只有与实际提交关联、发生在提交之后且位于确认窗口内的独立测量，才可用于效果确认；来源和通道须匹配，质量须有效，数值须满足操作判据。不同或未知时基不能直接用于时间比较。同一条迟到回读可作为对账证据，不能重写终态。

效果确认映射到 ActionReceipt 的 `effect`，不是 Receipt `state`：

1. `CONFIRMED`：真实 readback/独立证据满足 contract；
2. `NONE`：动作未开始，或独立契约已证明没有副作用；
3. `UNKNOWN`：动作已开始或提交点不明、且没有足够反馈确认效果。

只因没有 feedback，并不能一律得到 UNKNOWN；先确认动作是否可能开始及
是否存在副作用。模型预测与 feedback 相符不自动把 UNKNOWN 变 CONFIRMED；
预测只减少查询空间。

## 11. Prediction Error

```text
error = observed - predicted
normalized_error = error / tolerance
```

处理层级：

| 误差 | 处理 |
| --- | --- |
| 小且稳定 | 更新 state estimate |
| 中等一次 | 增加采样、确认 ActionReceipt |
| 持续中等 | 生成校准候选并降级依赖该观测的操作 |
| 大误差 | 取消请求、进入安全态并转慢环诊断 |
| 无法归因 | 按操作结果记录终态。效果未知时记录 `effect=UNKNOWN`，禁止自动重试非幂等动作 |

Affect/novelty 可以提高误差的注意权重。安全阈值由独立策略控制。

## 12. 时序与感知—运动层级

```text
L0 Safety/Servo (outside AI Core): local closed-loop control and protection
L1 Fast Loop: state estimation, bounded rules, action proposals
L2 Slow Loop: planning and world-model analysis
L3 Consolidation: observation and outcome records
L4 Development: App versions and parameter candidates
```

层级与 [系统 HLD](../hld.md#51-五层控制时钟) 一致。L0 独立运行并保持对输出的最终裁决。
上层可以提出目标、参数和 App 版本候选。候选按各自的验证与交付流程生效。

## 13. 平台配置

### Zephyr

- ISR/DMA 只采集短副本，不入模型；
- 队列、驱动、安全和时钟通过平台端口接入；
- 快环按固定线程和工作队列预算提交动作请求；
- model/update/slow path 不占安全线程。

### Linux/Windows

- camera/audio/GUI/process/network 适配器可并行；
- Tool/Model worker 与实时 control 分进程；
- 高带宽数据用 shared memory/handle，但权限由 Broker。

## 14. 多设备坐标与反馈

对端 observation 必须带 node id、frame、sample id、clock quality 和签名。
设备 A 对 B 的预测不替代 B 的本地反馈；A 只能对自己的任务结果持有
CONFIRMED。跨设备协作必须同时保留各自 Receipt。

## 15. 失败、取消与恢复

| 故障 | 处理 |
| --- | --- |
| sensor missing/stale | state unknown，依赖动作降级/拒绝 |
| timestamp rollback | 样本 invalid，不更新 last good |
| calibration mismatch | 暂停依赖该校准结果的动作 |
| queue overflow | 普通观测可丢弃并计数，安全输入和关键反馈走各自路径 |
| command timeout | 按 Action effect 查询/确认，不自动重发 |
| feedback mismatch | abort/fail-safe/diagnose |
| model/slow down | lower-level approved policy only |
| cross-device partition | local state continues，coordination remains degraded |

## 16. 安全不变量

- 所有输出 capability 与 Safety Gateway 可机械化可达；
- Sensor data 不授予动作权限；
- predicted feedback 不替代 real feedback；
- 底层控制在批准的输出范围内运行；
- stale safety/capability revision 禁止继续命令；
- affect/model/peer 不能修改 tolerance 或 abort policy。

## 17. 与其他 LLD

- [AI Core](ai-core.md)：状态、注意、Fast/Slow、预测误差；
- [Action Broker](action-broker.md)：请求、权限、预算、Receipt；
- [物理 I/O](physical-io.md)：Actuation/Workcell/制造；
- [可观测性](observability.md)：样本、误差、Receipt、evidence；
- [Zephyr](zephyr.md)/[Linux](linux.md)/[Windows](windows.md)：平台时序。

## 18. 验收

- 注入 clock rollback、stale、丢样、bad calibration；
- prediction/feedback 延迟和误差统计；
- 已开始且可能有副作用的动作缺少有效 feedback 时才为 `effect=UNKNOWN`；
  未开始或明确无副作用的动作可为 `effect=NONE`；
- e-stop 中断受影响的物理输出及依赖该 Safety/控制路径的动作；只读、证据
  导出或独立审计是否继续由数据/权限 policy 决定；
- state revision 变化取消旧 command；
- cross-node frame mismatch；
- Fast Loop 在 Slow unavailable 时保持获准功能。
- AIC-3 使用同一组带来源与时基的观测，对比规则策略、关闭注意力和注入策略超时/无效输出。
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

## 20. 未决项

1. 首期状态估计算法和 uncertainty representation。
2. 各平台 sensor/command deadline 与 tolerance。
3. raw media buffer 与 state summary 的边界。
4. 哪些固定控制功能由独立 L0 运行，以及各自的输出范围。
5. world model 的最低可验证形态。
6. 跨设备坐标、同步和 frame schema。
7. AIC-3 按 §5.1、§10 实现分流与关联；确认窗口、各路容量和策略预算由实施配置和诊断数据定标。

## 21. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 设计基线已保留 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
