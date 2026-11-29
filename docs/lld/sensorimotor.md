# LLD：感知、状态估计与感觉—运动闭环

## 1. 目的

本模块把输入传感和输出动作组织成可验证闭环：

```text
sensor sample
 -> preprocessing
 -> state estimation / fusion
 -> world model prediction
 -> action intent
 -> Action Broker / skill / safety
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
- 把受批准的动作转成已授权 Skill/Actuation Adapter；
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

AI Core 输出 `ActionIntent`，经过 Action Broker 后进入 Skill/Adapter：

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

这些值是 ActionReceipt 的 `effect`，不是 Receipt `state`：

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
| 持续中等 | 校准候选/Skill degradation |
| 大误差 | abort、safe state、Slow Loop 诊断 |
| 无法归因 | Receipt=FAILED/CANCELLED（按操作结果）+ effect=UNKNOWN + observability，不重试非幂等 |

Affect/novelty 可以提高 error 的注意权重，但不能降低安全阈值。

## 12. 时序与感知—运动层级

```text
L0 local control (AI Core external): us-ms, deterministic, hardware/safety
L1 fast sensorimotor skill: ms-s, bounded policy
L2 cognitive fast loop: s, rules/small model
L3 slow loop: s-min, plan/world model
L4 learning/factory: background/versioned
```

较低层可在较高层失效时维持已批准控制；较高层可修改目标、参数候选和
Skill 版本，但不能直接拉过 L0 Safety。

## 13. 平台配置

### Zephyr

- ISR/DMA 只采集短副本，不入模型；
- queue/driver/safety/clock 使用现有端口；
- fast skill 在有限 thread/workqueue；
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
| calibration mismatch | suspend dependent skill |
| queue overflow | drop/evict 计数，保留安全输入 |
| command timeout | 按 Action effect 查询/确认，不自动重发 |
| feedback mismatch | abort/fail-safe/diagnose |
| model/slow down | lower-level approved policy only |
| cross-device partition | local state continues，coordination remains degraded |

## 16. 安全不变量

- 所有输出 capability 与 Safety Gateway 可机械化可达；
- Sensor data 不授予动作权限；
- predicted feedback 不替代 real feedback；
- low-level skill 只能在批准 envelope；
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
4. 哪些 Skill 可低层自主运行。
5. world model 的最低可验证形态。
6. 跨设备坐标、同步和 frame schema。

## 21. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已完成 |
| safety/resource 内部状态采样 | 部分实现（可复用的只有安全通道与资源余量这类设备自身状态） |
| 外感受输入面（图像/PCM/显示） | 未开始：旧 `framework/services/media` 已于 2026-11-29 删除，按本 LLD 从零实现，不复用旧接口 |
| 统一 SensorSample/StateEstimate | 未开始 |
| Efference/Prediction/Feedback | 未开始 |
| Fast Sensorimotor Skill | 未开始 |
| platform state adapter | 未开始 |
| physical/readback acceptance | 未实现/未授权 |
