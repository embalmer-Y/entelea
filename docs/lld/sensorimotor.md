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
 -> candidate ActionIntent -> prediction reference or absence reason
 -> AI Core selection
 -> Action Broker -> App Operation / platform adapter -> Safety Plane
 -> actual command -> feedback
Independent readback / evidence -> Broker Receipt
Matching active Prediction + feedback -> prediction error
```

它是 AI Core 与物理/数字设备之间的 I/O 中枢，不是单独的图像、音频或
driver manager。每次 Action 必须能追溯输入、
[Action Broker](../terminology.md#term-action-broker) 授权、执行和 feedback。
同时保留适用的 Prediction 或不可用原因。必需预测缺失时按 §8.1 处理。

## 2. 模块边界

Sensorimotor：

- 统一采样和设备状态表示；
- 维护传感时基、序号、quality 和
  [freshness](../terminology.md#term-freshness)；
- 生成当前 [StateEstimate](../terminology.md#term-state-estimate) 和短期
  [Prediction](../terminology.md#term-prediction)；
- 把正式闭环的 [prediction error](../terminology.md#term-prediction-error) 送入
  Attention、Fast Loop 和 Slow Loop；
- 向受控输出适配器提供操作的反馈要求，另行关联适用预测或缺失原因；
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
Safety input -> Safety/Servo
Platform I/O -> source adapter -> normalized observation -> validation / routing
  validation / routing -> Action readback -> correlation/confirmation -> Broker Receipt + evidence
  validation / routing -> control event -> bounded deterministic input -> Fast Loop
  validation / routing -> telemetry    -> window/features -> Attention policy -> Workspace
```

| 模块 | 输入与输出 |
| --- | --- |
| 平台采集 Adapter | 将 Linux/Zephyr 的 driver input 映射为共同 `SensorSample` 语义，保留来源、通道、时基、序号和 quality；不接受 App 自报的硬件来源。 |
| 校验与确定性分流 | 校验来源、有效性和时效。按受信配置及通道角色分流，不依据模型分数或来宾声明决定类别。独立保护路径的互锁和停止输入不经过该分流器，可旁路镜像至诊断。 |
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

普通语音和手势可以生成观测引用。文本或网络请求由接收方提供经过校验的
请求引用，与普通观测一起参与 [AI Core 的注意力竞争](ai-core.md#42-竞争与广播)。
共用排序规则不要求把请求伪装成传感样本，也不把正式请求记录放入可丢弃
的遥测队列。该扩展不改变 AIC-3 的确定性分流。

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

[World Model](../terminology.md#term-world-model) 读取已固定的动作参数和
有效输入窗口，产生短期 [`Prediction`](../terminology.md#term-prediction)。
以下是逻辑内容，可用有界引用表达，不要求把模型状态传出后端：

```text
Prediction
  prediction_id
  parent_action_intent or bound request reference
  args_digest
  state_revision / input_window_ref / input_cutoff
  predicted_observation[] / horizon
  uncertainty / confidence
  model_version / source_ref
  expiry
```

AI Core 的提案引用动作意图。直接由 App 请求的 I/O 子动作按
[宿主调用上下文](app-manager.md#10-权限与数据)绑定子请求的目标与参数，
不虚构 AI Core 意图或租约，也不沿用父操作的预测。

系统按使用场景区分以下预测对象，各实现只承担其中已验证的部分：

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

动作条件预测分为两个用途，仍使用本模块拥有的 Prediction 语义：

- **候选预测**：对 [AI Core 已固定的意图](ai-core.md#53-输出)做只读推演。
  核对意图标识、目标操作和参数摘要，绑定输入窗口与起始状态。计算须有
  数据和模型调用授权，不要求先批准该物理动作。没有动作条件的环境趋势
  不能充当某个候选的预测。
- **提交关联预测**：按实际提交证据另建关联，不改写原预测。除候选依据
  外，还须匹配实际命令及其设备映射、校准和时序。多步预测只能比较实际
  执行前缀覆盖的目标，不能用整段末态评价第一步。

二者都不是执行授权或 effect evidence。宿主用 `source_ref` 关联调用与用途，
可追溯到模型和处理器所属的[兼容集合](../terminology.md#term-compatibility-set)
（版本与配置的绑定集合）及实例代际。每个用途按候选或实际提交、目标
观测和时距分别记录。到达判定点时，必须有且仅有一种结果：

- **适用**：引用通过该用途校验的预测，保留来源、时基与有效期。
- **无适用预测**：记录原因，如操作无需预测、缺输入、超时或命令失配。
  不填假编号、零值或过期读数。两项同时出现或同时缺失，拒绝该关联。

操作合同预先规定哪些目标和时距的预测是执行前提。预测角色只声明能提供
什么，不能自行增减前提。可选预测缺失时，仍须满足决策依据和操作原有
条件。必需预测缺失时，只能改用预先批准且满足当前依赖的基线重新评估，
否则拒绝相关动作。确定性规则也可提供合格预测，不要求部署学习模型。

转换或限幅改变命令时，原候选预测只保留在原记录中。新命令必须另行
核对，不能移用原候选预测。操作要求预测的，普通命令提交前就须有匹配
结果。原选择依据失效时按 [AI Core 的复核规则](ai-core.md#63-异步失配)
重新评估。独立停止和保护性干预不等待推演。实际提交后的缺口不能靠
事后推算补齐。

预测结果至少明确目标观测、时距、预期值/区间、输入依赖及有效期。模型
不确定性、操作成功 tolerance 和 Safety 硬限值分别由各自合同定义。
不能通过放宽预测区间改变成功判据或安全边界。
已超适用域、缺必要输入或无法校准不确定性时，必须明确不可用/未知，
不把高 confidence 当作物理保证。纯 latent 预测只能被匹配的消费者使用，
不能直接与实测力或位置相减。

采用[联合嵌入预测架构（JEPA）](../terminology.md#term-jepa)时，模型从
已知上下文预测目标的内部表征。按训练目标区分两种能力：

- **表征学习。** 用部分触点估计被遮蔽触点的特征，可为接触状态估计器
  提供输入。训练时的遮蔽与运行时的缺测分别标记，特征不能回填成真实压力。
- **动作条件预测。** 输入当前观测窗口和候选动作，推演指定时距后的
  表征。只有训练与验证覆盖该设备、动作和目标量时，才可声明对应预测能力。
  若要报告力或滑动风险，还须验证从表征到该物理量或事件的映射。

例如，比较继续握持与改用支撑时，分别保留触觉分布、夹爪位置和电机电流
的采样时刻。电流与负载的关系依赖设备和校准。只有视觉输入的实现不能
声称测到了接触力。缺少必需的触觉窗口时，不得沿用上一轮的滑动判断。
Sensorimotor 输出可比较的后果与不确定性，方案取舍归 AI Core。

同轮推演必须从同一有效输入窗口和同一份已接纳的历史开始。仅有相同的
`state_revision` 不够。后端可以共享只读权重，但每个分支必须隔离会
改变结果的缓存、递归状态和随机序列。可以复制起点，重置后用获准的
历史输入重建，或无状态批量计算。重建不重发真实动作。无法保证隔离
时，明确拒绝多候选推演，不能串用上个候选的末态。

例如，先模拟把杯子放稳，再模拟继续握持，第二次不能假定桌面已经承重。
即使选中放置方案，也不能把模拟末态写回正式历史。正式历史只按实际
提交记录和获准的真实输入推进，未确认的效果保留未知。

### 8.2 估计与预测的升级路径

规则/滤波及确定性前向模型作为可验证基线。学习模型按相同的领域合同
评估，可采用模态专用编码、概率预测或内部隐状态，不冻结公共编码器
拓扑或 latent 维度。首批不要求学习状态估计或控制。

例如，先用规则估计当前滑动，再换成触觉编码器和估计器，消费者仍读
`StateEstimate`。要替换预测下一时刻滑动风险的规则，还须验证带动作
条件的预测器及其输出映射。若新实现需要额外通道，装配时先按 §5.2
核对已有窗口，不能靠改写采集端或给缺失通道补零来通过替换验收。

对拍覆盖缺模态、乱序/丢样、未知单位/frame、校准变更、输出无效和模型
超时。在留出 episode/工况上比较预测误差、各时距区间覆盖率和延迟。
回放只验证记录过的条件，不证明另一候选动作的反事实结果。

## 9. 动作输出

[AI Core](../terminology.md#term-ai-core) 将选中的
[`ActionIntent`](../terminology.md#term-action-intent) 转为请求，由
[Action Broker](../terminology.md#term-action-broker) 裁决后交给 App
Operation 或 [platform adapter](../terminology.md#term-platform-adapter)。
受控物理输出仍经过 Safety [gateway](../terminology.md#term-gateway)。

```text
Selected intent -> ActionRequest -> Broker admission
             -> approved MotorProgram/ToolPlan + evidence requirements
             -> Safety/Resource gate -> actual command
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

这里的段时序不是 AIC-3 的必需功能。快环中的学习策略不会因采用该时序而成为底层控制器。

## 10. Prediction 与闭环确认

输出记录关联实际命令及其 revision。源自 AI Core 选择的动作还关联本地
[`ActionLease`](../terminology.md#term-action-lease)。下列信息按来源记录：

- 预测器给出的预期状态或传感值，或 §8.1 规定的缺失原因；
- 操作规定的反馈窗口；
- 操作规定的成功容差；
- 操作是否要求 readback 及可用的独立确认依据；
- 操作及独立保护各自的中止条件；
- 实际提交证据和 Request/Receipt 关联。

用于计算误差的预测必须记录输入截止时刻和时基，在目标观测窗口开始前
固定。命令改变后重建预测也受此约束。已经看过目标窗口的回读再推算，
属于事后分析，不能登记成当时的预测。无法证明先后关系或缺少匹配预测
时不计算误差。无论是否有预测，回读仍按原合同独立交付。

AIC-3 的回读记录至少包含 I/O 子动作 ID、通道、来源代次、序号、单调时钟域、采样时间、值与质量。
只有与实际提交关联、发生在提交之后且位于确认窗口内的独立测量，才可用于效果确认；来源和通道须匹配，质量须有效，数值须满足操作判据。不同或未知时基不能直接用于时间比较。同一条迟到回读可作为对账证据，不能重写终态。

例如，确认杯子由托盘承重时，可以使用操作合同事先验证并认可的独立
测量组合，不限定传感器必须安装在托盘上。多路数据若来自同一推断，
不能因此视为独立证据。缺少必要测量时，报告缺口，不能用预测或 App
自报替代确认。快环可以提议补充观察，不能据此认定可以松手。

效果确认映射到 `ActionReceipt` 的
[`effect`](../terminology.md#term-receipt-effect)，不是 Receipt `state`：

1. `CONFIRMED`：真实 readback/独立证据满足 contract；
2. `NONE`：在回执状态允许时，动作未开始或独立契约已证明没有副作用；
3. `UNKNOWN`：可能已产生效果但没有足够证据确认，或从 `RUNNING` 取消。

只因没有 feedback，不能一律得到 `UNKNOWN`；必须先确认 Action 是否可能
已经开始以及是否存在副作用。合法组合和取消终态以
[Broker 状态机](action-broker.md#6-receipt-状态机)为准。模型 Prediction 与
feedback 相符不能把 `UNKNOWN` 变为 `CONFIRMED`。预测只减少查询空间。

## 11. Prediction error

[prediction error](../terminology.md#term-prediction-error) 表示观测与预测的
兼容比较结果。以下示例只适用于目标、时距和单位匹配的数值量，归一化
还要求容差为正。事件概率或内部表征按各自验证过的比较方法处理。

```text
error = observed - predicted
normalized_error = error / tolerance
```

只有正式路径上仍有效的提交关联预测与匹配反馈才能触发下表。旧代际、
过期和未执行分支的结果不得作为当前控制误差。
[影子评估](../terminology.md#term-shadow-evaluation)只在独立评估记录中
比较可比的结果，按 [AI Core 的隔离规则](ai-core.md#132-结果接纳状态与替换)
处理。影子动作与实际命令不同时，不存在该动作的实测误差。

处理层级：

| 误差 | 处理 |
| --- | --- |
| 小且稳定 | 更新 `StateEstimate` |
| 中等一次 | 增加采样，复查独立证据与回执，不凭误差确认效果 |
| 持续中等 | 生成校准候选并降级依赖该观测的操作 |
| 大误差 | 暂停相关派发，经 Broker 请求取消，按独立保护合同进入安全态并转 Slow Loop 诊断 |
| 无法归因 | 记录原因。效果由 Broker 独立结算，`effect=UNKNOWN` 时禁止自动重试非幂等动作 |

Affect/novelty 可以提高误差的 attention weight。误差本身不表示痛觉，
也不决定[学习反馈](../terminology.md#term-learning-feedback)的奖惩方向。
Safety threshold 由独立 policy 控制。

## 12. 控制时钟与职责

```text
Safety/Servo (outside AI Core): local closed-loop control and protection
Fast Loop: state estimation, bounded rules, action proposals
Slow Loop: planning and world-model analysis
Consolidation: observation and outcome records
Development: App versions and parameter candidates
```

[控制时钟](../terminology.md#term-control-clock)的职责见 [HLD §5.1](../hld.md#51-五种控制时钟)。
独立保护与底层控制在 AI Core 之外运行，Safety Plane 对输出保留最终否决权。
AI Core 可以提出 [Goal](../terminology.md#term-goal)、参数和 App 版本候选。
候选按各自的验证与交付流程生效。

按[设备固定功能合同](safety-identity.md#fixed-control)分流输入。底层的
[固定反射](../terminology.md#term-fixed-reflex)由指定信号直接触发局部响应。
记录其来源、触发时刻、实际输出与后续测量，供事后分析，不得归为快环
选出的动作。快环使用的[行为映射](../terminology.md#term-behavior-mapping)
按情境提出候选，只能消费经 §5.1 分流的合格输入。App 事件不能自行
声明为底层触发信号，更新映射也不能改变通道职责。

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
- 区分未提交、提交点不明和从 `RUNNING` 取消，核对 §10 的证据与 Broker 终态；
- e-stop 中断受影响的物理输出及依赖该 Safety/控制路径的动作；只读、证据
  导出或独立审计是否继续由数据/权限 policy 决定；
- 相关状态超出允许范围时阻止未提交的旧命令，容差内的无关采样不误撤；
- cross-node frame mismatch；
- Fast Loop 在 Slow Loop unavailable 时保持获准功能。
- 在同一夹持场景中分别提供有效承重测量、合同认可的替代组合、仅有
  滑动预测和已过期读数。只有前两种在满足其余条件时可确认支撑。
  注入 App 同名事件，不得触发固定反射或充当真实回读。
- AIC-3 使用同一组带来源与时基的 observation，对比规则策略、关闭
  Attention 和注入策略超时/无效输出。
  允许 Workspace 的候选顺序和数量变化；同一测试动作的关键控制事件、回读确认和终态仍应按各自合同交付。
- 普通遥测满载时测量各路丢失、排队延迟和策略降级；关键证据缺口必须可查，不能被归到普通遥测丢样。
- 对只提供遮蔽特征的后端请求动作后果预测，必须报告不支持。对缺失
  必需触觉、校准失配和无物理量映射的结果，拒绝相应数值比较。
- 记录两个候选但只提交其中一个。仅用匹配实际命令的预测计算误差，
  另一候选保留为未执行的推演。若限幅使原预测失效，禁止用实际回读
  补造预测。无匹配预测时，核对独立回读仍可正常确认效果。
- 固定输入与目标，按 [AI Core 的替换用例](ai-core.md#18-验收)切换预测器。
  可给出不同数值，但须匹配目标量、单位、时距和不确定性语义。注入
  非有限值、缺模态或超时，核对明确原因，分别验证可选缺失、合格基线
  和必需预测无基线时拒绝。拒绝同时给出引用和缺失原因或二者皆无的关联。
- 固定起点，单独计算每个候选，再交换顺序、交错返回、取消其中一支。
  比较各分支及下一次真实估计，不能受其他分支污染。确定性实现按约定
  容差对拍，随机实现为同一候选固定可比随机条件或预先声明统计判据。
  另测只执行第一步、时基不可比及预测晚于观测窗口的情况。

## 19. 研究依据

- 分层运动控制支持高层目标、低层半自治反馈：
  [Hierarchical motor control](https://pmc.ncbi.nlm.nih.gov/articles/PMC6889345/)
- cerebellar forward model 支持预测、effector state 与 feedback error：
  [Cerebellum, Predictions and Errors](https://pmc.ncbi.nlm.nih.gov/articles/PMC6340992/)
- predictive processing/active inference 支持 perception-action 共同
  prediction-error loop：
  [Predictive coding and active inference](https://pmc.ncbi.nlm.nih.gov/articles/PMC13687259/)

预测与动作段的研究依据：

- [I-JEPA](https://arxiv.org/abs/2301.08243)预测被遮蔽图像区域的表征。
  [Tactile-JEPA 预印本](https://arxiv.org/abs/2609.24385v1)研究分布式
  触觉传感器的遮蔽表征学习，不等于已能推演本设备的动作后果。
- [V-JEPA 2 与 V-JEPA 2-AC](https://arxiv.org/html/2506.09985v1#S3)区分无动作
  视频预训练和带动作条件的后训练。规划器比较候选序列，执行首个动作后
  重新观察，未证明本机接触力预测、控制时限或安全性。
- [DreamerV3](https://pmc.ncbi.nlm.nih.gov/articles/PMC12003158/)使用不同
  输入编码与循环隐状态；[TD-MPC2](https://arxiv.org/html/2310.16828v2#S3.SS2)
  迭代评估序列、更新分布并取动作。最后取出的动作未必是已评估样本，
  本项目据此要求核对最终候选，不规定搜索算法。
- [MuJoCo 模拟状态](https://mujoco.readthedocs.io/en/stable/programming/simulation.html)
  说明热启动等输入会影响重复推演。[JAX 随机数设计](https://docs.jax.dev/en/latest/jep/263-prng.html)
  说明共享随机状态会引入顺序依赖。借鉴隔离方法，不要求导出统一隐状态。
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
4. 按 §12 为各设备定标固定功能清单、触发信号、输出范围及失效响应时限。
5. World Model 的最低可验证形态。
6. 跨设备坐标、同步和 frame schema。
7. AIC-3 按 §5.1、§10 实现分流与关联；确认窗口、各路容量和策略预算由实施配置和诊断数据定标。
8. 是否采用 JEPA、所需的设备和动作数据、训练方式及物理量映射的验证条件。

## 21. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD 术语与语义边界 | T2 已获所有者批准；未实现 |
| 输入窗口、预测用途与动作段扩展 | 已获所有者批准；未实现 |
| 普通感知竞争、JEPA 表征与动作条件预测 | 已获所有者批准；未实现 |
| 模型替换：预测关联、分支隔离与误差判据 | 已获所有者批准；未实现 |
| 控制时钟与反馈路径命名 | 已获所有者批准；未实现 |
| AI Core 验收引用 | 已获所有者批准；运行语义未改变 |
| 固定响应分流与支撑证据 | 已获所有者批准；未实现 |
| 实现 | 未开始 |
| 实现验证与验收 | 未开始 |
