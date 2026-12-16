# 低层设计（LLD）：预测性具身 I/O、制造工作单与受控复制

> 本文遵循[术语与文档写作规范](../terminology.md)。
> Physical I/O 是面向传感器、执行器、校准、workcell 和有限复制的
> [domain capability](../terminology.md#term-domain-capability)（领域能力）。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实；
> [API](../terminology.md#term-api)（应用编程接口）、字段和枚举值保留
> 稳定英文写法。

## 1. 责任、范围与权威

Physical I/O 定义传感器、执行器、新硬件模块、校准、试用、制造 workcell
和远期复制的控制合同。本文必须区分数字设计、独立验证和已授权物理动作。
当前批次只定义设计、仿真、合同和负测试，不授权制造、烧录、组装、硬件
操作或复制。

[AI Core](../terminology.md#term-ai-core) 和模型只生成
[Prediction](../terminology.md#term-prediction)、计划和
[`ActionCandidate`](../terminology.md#term-action-candidate)；
[Action Broker](../terminology.md#term-action-broker)（受控动作准入器）才
验证身份、能力、预算和审批；独立
[Safety Plane](../terminology.md#term-safety-plane)（独立安全平面）才可
通过受控
[gateway](../terminology.md#term-gateway)（受控外部边界入口）限幅、互锁
并提交真实输出。

物理 workcell 只执行独立
[permit](../terminology.md#term-permit)（单次执行资格）指定的动作。
Factory 数字 candidate 和 `FactoryJob` 不具有自动物理执行权。
候选只有转换成
[`ActionRequestV1`](../terminology.md#term-action-request)（版本化动作请求）
并由 Broker 准入，才能进入物理执行路径。

## 2. 控制环与 Action 主线

```text
Fast sensorimotor loop:
  sample -> estimate -> candidate -> predict if applicable -> selection
         -> Broker / Safety -> commit -> independent readback

Slow world-model loop:
  goals/memory -> proposals -> evaluate / simulate -> plan choice -> monitor

Safety loop:
  limit/interlock/estop -> force safe -> halt
```

三条控制路径只在 Action Broker 与 Safety Plane 的已定义边界相交：

```text
AI Core Fast Loop / Slow Loop
        -> selected intent -> ActionRequestV1
        -> Broker: principal / capability / policy / budget
        -> operation feedback and applicable prediction requirements
        -> Safety preflight
        -> Physical Adapter / gateway commit
        -> feedback / readback / evidence
        -> ActionReceiptV1 + bounded state projection
```

[Fast Loop](../terminology.md#term-fast-loop)（快环）只提交候选或预先批准
的固定控制意图；[Slow Loop](../terminology.md#term-slow-loop)（慢环）只
异步生成计划与预测。两者都不得旁过 Broker。

[Global Cognitive Workspace](../terminology.md#term-global-workspace) 和
[attention metadata](../terminology.md#term-attention-metadata) 只发布状态
摘要和控制窗口，不能变成直接驱动接口。
[Affect/Drive](../terminology.md#term-affect) 只提供有界调制，不得关闭
限幅、提高能量、批准 `PHYSICAL_PROCESS` 或 `REPLICATION` 动作，也不得改变
[identity](../terminology.md#term-identity)。

## 3. 组件

| 组件 | 责任 |
| --- | --- |
| `Sensor/Estimator` | sample、unit、state、uncertainty、stale/fault |
| `ForwardModel` | 在 bounded horizon 预测状态和 actuator effect |
| `ActionTranslator` | 将已准入意图转换为 channel、value 或 trajectory；不授权 |
| `Actuation/Safety Gateway` | 唯一平台提交路径、limit、interlock、readback、e-stop |
| `CalibrationManager` | 模型校准、证书、有效期与回滚 |
| `CapabilityRegistry` | module descriptor、health 和 safe envelope 的已验证摘要 |
| `WorkcellAdapter` | permit 绑定的 queue、arm、execute、stop 和证据回传 |
| `PhysicalEvidence` | readback、measurement、lineage 和 operator 记录 |
| `ReplicationGuard` | 唯一 identity、数量、资源和时间上限 |

组件名是逻辑职责，不表示独立进程或服务。`CapabilityRegistry` 只提供
平台真实能力和健康状态；它不能自行授予
[`capability`](../terminology.md#term-capability)。

## 4. 传感器与动作数据类型

```text
Observation
  sample_id, device_id, sensor_id, channel
  clock_id, t_ms, sequence
  value, unit, uncertainty, quality
  calibration_epoch, source_kind

StateEstimate
  state_id, estimate_epoch, value, covariance/bounds
  stale, confidence, contributing_samples

Prediction
  prediction_id, input_state_ref, intent/command ref, source_ref
  horizon, expected_range/trajectory
  confidence, expires_at

PhysicalAction
  request_id, level, parent_goal_id
  target_device/workcell/channel
  operation, args_digest, safety_zone
  requested_range/trajectory, energy/power/quantity budget
  deadline, idempotency/effect_class
  operation feedback requirements, permit_ref
  matching prediction reference or absence reason
  cancel/stop_class

PhysicalReceipt
  request_id, state, result, effect
  command_sequence, readback_samples
  actual_range, tolerance, safety_revision
  stop_confirmation, material/tool/instance lineage
```

[`Observation`](../terminology.md#term-observation)、
[`StateEstimate`](../terminology.md#term-state-estimate) 和
[`Prediction`](../terminology.md#term-prediction) 是
[Sensorimotor](../terminology.md#term-sensorimotor) 数据的物理平台投影；
其 source、channel、时基、unit、
[quality](../terminology.md#term-quality)、uncertainty 和有效期语义仍由
[Sensorimotor LLD](sensorimotor.md) 拥有。
引用必须能还原[预测依据](sensorimotor.md#81-预测角色与用途)，不能把设备
代次当成状态版本。动作的确认条件来自操作，预测失配不改变这些条件。

`PhysicalAction` 是 Broker 已准入请求到 Physical I/O Adapter 的受限投影，
不是另一个 `ActionRequestV1`，也不是 permit。`PhysicalReceipt` 是 gateway、
driver、workcell 和 readback 证据返回给 Broker 的投影，不拥有独立 Receipt
权威；其中的 `state`、`result` 和 `effect` 必须与关联的
[`ActionReceiptV1`](../terminology.md#term-receipt) 使用相同语义。

未知 timestamp、unit、uncertainty 或 calibration 必须显式表示，不得补 `0`、
当前墙钟或其他伪造值。

## 5. 闭环序列

1. `Sensor/Estimator` 验证
   [`SensorSample`](../terminology.md#term-sensor-sample) 的 source、
   channel 和 epoch。
2. Estimator 生成带
   [uncertainty](../terminology.md#term-uncertainty) 的
   [`StateEstimate`](../terminology.md#term-state-estimate)；stale 和
   conflict 必须可见。
3. AI Core 根据快慢环提案形成
   [`ActionIntent`](../terminology.md#term-action-intent)（动作意图），先固定
   目标操作和参数，不得读取 raw driver 或 key。
4. 需要时 `ForwardModel` 对候选分别预测
   [feedback](../terminology.md#term-feedback)。AI Core 按可用依据比较、
   选定并复核动作，只有选中项转为请求。预测不划定安全范围。
5. Broker 验证
   [`principal`](../terminology.md#term-principal)（可信执行主体）、
   [action level](../terminology.md#term-action-level)、permit、
   capability、[policy](../terminology.md#term-policy)、
   [budget](../terminology.md#term-budget)、target 和确认引用。
6. Safety preflight 检查 state、interlock、range、slew、energy、time 和 clock。
7. Actuation/Safety Gateway 按 [Safety 提交顺序](safety-identity.md#7-输出提交顺序)
   核对转换和限幅后的命令，通过最终检查后才提交，记录干预、实际 command 与 revision。
8. Gateway 在冻结观测窗收集 fresh
   [readback](../terminology.md#term-readback)、设备测量和
   operator/workcell 记录。
9. Safety 和 Adapter 提供可关联的
   [evidence](../terminology.md#term-evidence)。Broker 独立写入
   `ActionReceiptV1.effect=NONE|CONFIRMED|UNKNOWN`。
10. readback 与 Receipt 关联到 `request_id`。仅当实际提交有匹配的正式预测
    时才另行计算误差。状态摘要和误差可以投影到 Workspace 和 Memory，
    不得改写 Receipt 语义。

没有 fresh readback 或合同认可的独立确认时，Broker 不得写
`effect=CONFIRMED`。Prediction 与真实测量必须分字段保存。
[Sensorimotor 模块化反馈链路](sensorimotor.md#51-模块化反馈与注意力)
中的真实提交与可信 readback 构成可独立验证的路径；控制器输出锁存值、
[App](../terminology.md#term-app) 自报结果、网络 ACK 和注意力排序都不能
单独作为独立物理 readback。
Attention 不得延迟独立保护或改写效果 evidence。

## 6. I/O 模块生命周期

```text
REQUIREMENT -> DIGITAL_DESIGN -> VERIFIED_ARTIFACT
-> AUTHORISED_MANUFACTURE -> INSTALL
-> ENUMERATE -> SELF_TEST -> CALIBRATE
-> TRIAL_CAPABILITY -> STABLE_CAPABILITY
-> DEGRADED -> RETIRED/REVOKED
```

模块 descriptor 只声明接口、需求、资源和安全 envelope。它至少包含：

- mechanical/electrical interface、power、thermal 和 connector；
- protocol、driver、firmware
  [digest](../terminology.md#term-digest)、architecture、BOM 与 origin；
- max output/rate/energy、safe state、interlock/e-stop；
- sensor unit/range/uncertainty/readback 与 calibration trace。

descriptor 和 [manifest](../terminology.md#term-manifest) 只表明模块声明的
能力、约束和版本，不授予
capability。数字设计完成只到 `VERIFIED_ARTIFACT`；制造或安装仍须新的
permit。模块注册 capability 前不得暴露可写 channel。

### 6.1 设备与模型映射

设备 descriptor 描述真实传感/执行能力；模型的输入、归一化和动作表示
由模型适配器承担。
两者以版本化映射关联，不把模型 tensor shape 写成设备唯一接口。

可信装配至少检查：通道顺序、单位/frame、绝对/相对目标、控制模式、更新/
停止时限、校准、独立 readback 及资源。不得通过未声明的截断、重排、
猜测单位或补零来“兼容”设备。电流是实测电流；其推导负载须另带算法、
校准和不确定性，不能自动变成测得的接触力或确认依据。

ActionTranslator 只转换准入范围内的请求；映射版本与最终参数须可关联，
转换/限幅后由 gateway 再检查实际命令。无法证明转换未扩大范围时拒绝。
新模态进入普通观测不自动获得安全输入或独立确认源资格。

设备、驱动或校准变化时关闭受影响的新提交，按既有停止和对账规则处理
在途动作，验证映射后才恢复；模型缓存与动作段必须按新绑定重建。
安全停止是保持、减速还是断能，由设备/负载合同和独立验证决定，不全局
假定“断电总是安全”。复制与制造仍保持原 permit/lineage 边界。

仿真、假后端和真机可实现同一逻辑端口，但来源必须不同。假后端将命令
镜像成状态只能验证软件连线，不能提供真实物理确认。验收包括错误单位/
frame、校准切换、模型切换时旧段到达、映射失败和读回来源不合格。

研究参考：[ros2_control 硬件接口](https://control.ros.org/jazzy/doc/ros2_control/hardware_interface/doc/hardware_interface_types_userdoc.html)
与 [Mock Components](https://control.ros.org/jazzy/doc/ros2_control/hardware_interface/doc/mock_components_userdoc.html)
支持硬件适配与假后端分离；本项目不以 ROS 为必需依赖。

## 7. Work Permit 与安全工作单

`WorkPermit` 是以下动作中
[permit](../terminology.md#term-permit) 或实验
[permit envelope](../terminology.md#term-permit-envelope) 数据的结构化载体。
普通 permit 绑定一次具体目标、[Artifact](../terminology.md#term-artifact)、
参数、时段、stop policy 和数量/能量上限；permit 及 envelope 都不表示动作
已经提交或成功。

在 [Experiment Profile](../terminology.md#term-experiment-profile) 中，
同一独立批准可建立一个有界 permit envelope，允许 AI Core 在区域、设备、
工艺、数量、时间、能量和 Artifact 集合内连续选择 `PHYSICAL_PROCESS` 或
`REPLICATION` 子动作。每个子动作仍由 Broker 派生具体 scope、产生独立 Receipt、检查 readback 和
消耗 envelope 额度。Owner/治理批准的是 envelope，不是逐次命令。
Production Profile 不使用该自动派生路径。

```text
WorkPermit
  permit_id, owner/operator, issue/expiry/revocation epoch
  factory/workcell/zone, target_device
  action level, operation, artifact_digest
  max_quantity, energy/material/tool/time
  required_interlocks/estop/operator_presence
  allowed_variants, expected_receipts
  execution_profile, profile_epoch, envelope_scope
  stop_policy, audit/evidence policy
```

每次 workcell Action 必须绑定 permit digest、workcell
[identity](../terminology.md#term-identity)、Artifact digest 和当前
revocation epoch。arm、execute 和 stop 必须分步提交。permit 过期、撤销、
数量耗尽或交互状态变化时必须
[fail-closed](../terminology.md#term-fail-closed)。

operator 或 [Owner](../terminology.md#term-owner) approval 不得由模型、
[peer](../terminology.md#term-peer)、Artifact 文本或自报 identity 生成。
[approval reference](../terminology.md#term-approval-reference) 必须指向
独立、已验证的确认过程。实验中，reference 可以绑定一个未过期的 permit
envelope；模型可以在 envelope 内自发派生 Action，但不得新增区域、设备、
工艺、数量、能量、停止条件或外发范围。

## 8. 时序、优先级与实时约束

| 路径 | 语义 |
| --- | --- |
| Estimation/control Fast Loop | 周期、抖动和 overrun 有界，最小动态分配 |
| Model/planning Slow Loop | 异步、可取消，不阻塞 e-stop |
| Safety/e-stop | 独立最高优先级，直达 safe output/halt |
| Workcell | 阶段 deadline、arming window 和独立 stop |

目标产品必须确认各传感器
[freshness](../terminology.md#term-freshness)、执行器 slew/jerk、最大能量、
停止距离、workcell arm/stop 时限和控制并发。本文只定义机制，不假定数值。

Attention 不得延迟 Safety；Slow Loop 延迟时，Fast Loop 只能进入已批准
fallback 或安全停止。

## 9. 失败、取消与未知效果

Physical I/O 领域状态和 `ActionReceiptV1` 是不同状态机：

- sample missing、conflict 或 stale：必须拒绝未获批准 fallback 的新动作，
  并将 estimator 标为 degraded；不得伪造有效估计。
- driver 或 actuator failure：按 Safety 合同进入 channel fault/halt。
  Broker 按实际终态结算。已提交但效果不明时只能写 `effect=UNKNOWN`。
- arm/commit 前收到取消请求：阻止新提交，保留未提交或无副作用的独立证据。
  Broker 按[原回执的前态](action-broker.md#6-receipt-状态机)结算取消。
  从 `ACCEPTED` 直接取消才记 `effect=NONE`。已进入 `RUNNING` 的动作即使
  尚未触发输出，按取消结算也必须记 `effect=UNKNOWN`。
- burn、motion、power 或 assembly 已提交或提交点不明：收到取消请求后，
  先停止新工作并等待 stop/readback，按实际情况对账。从 `RUNNING` 取消仍记
  `effect=UNKNOWN`。停止证据不能撤销已发生的效果，也不能把 `CANCELLED`
  或 `FAILED` 的效果改成 `CONFIRMED`。
- workcell 断链或结果丢失：冻结 permit slot，并不得自动重放
  [非幂等](../terminology.md#term-idempotency) Action。
- partial assembly/burn：不得仅凭 Receipt 重试；必须先由人工或独立测量
  识别真实状态。
- identity provisioning 中断：新实例的 Physical I/O 领域状态可以标为
  quarantined/unknown，但该值不是 Receipt `state`，且不得注册为可用设备。

`UNKNOWN` 只用于 Receipt `effect`，不证明未执行或成功，也不授权重试。
只有操作成功且真实控制器回读或独立合同确认效果，Broker 才可写 `effect=CONFIRMED`。

## 10. 记忆、学习与调整

Procedural Memory 可以保存操作步骤和已批准参数的版本引用。Episodic/
Semantic Memory 必须按 consent 保存样本、故障和环境变化。AffectTag 只调节
检索或已获准动作的有限等待，不得改变 permit、capability、安全 envelope
或重试资格。

prediction error 可以触发 calibration proposal，但模型不得直接修改安全
envelope。校准更新必须采用：

```text
candidate -> independent measure -> bounded trial
          -> promotion/rollback decision
```

删除 experience 或 Affect 数据时，派生索引不得复活原始数据。物理确认、
permit 和 instance lineage 所属的 Audit/evidence 具有独立保留和删除策略，
不得与 episodic memory 共用删除权限。

## 11. 数字候选与物理工作的边界

| 阶段 | 可产生内容 | 仍禁止 |
| --- | --- | --- |
| E0 Self-monitor | 诊断/观察 | 任何制造 |
| E1/E2 digital | 固件、PCB、结构、仿真 | 实体产出 |
| E3/E4 physical | 已验证 WorkOrder/permit-bound test | production 物理产线/改安全 |
| E5 bounded replication | 唯一身份、有限数量候选 | production key clone/无限复制 |

上述阶段描述边界，不表示阶段已经获批或实现。Factory 生成的 Artifact
digest 只是 WorkOrder 输入，不是 physical authority。workcell endpoint
不得接受 peer 或 Factory 的通用网络 request；它只接收本地 Action Broker
已准入且经 Safety preflight 的受限 Adapter 调用。

E3–E5 的真实烧录、装配、测试、复制和身份注入仍须独立许可、workcell
互锁、真实停止面和专用实验边界。Production Profile 中每个独立物理作业
须重新验证 permit；Experiment Profile 只允许在已批准 envelope 内无人
逐次确认，并随每个子动作扣减数量/能量/时间预算。

## 12. 安全与能力边界

- AI Core、App、Factory 和 Zenoh 不得直接读写 GPIO、driver、toolcell 或
  e-stop。
- production driver write 只能来自 Safety commit；诊断镜像必须使用独立
  target 标记，不得与真实 target 共用接口。
- identity 私钥必须只在设备安全域生成；子设备不得复制 parent/root key、
  [trust root](../terminology.md#term-trust-root) 或安全启动根。
- `WorkPermit` 由 Owner、operator 和安全
  [`policy`](../terminology.md#term-policy)（稳定规则）发行；模型、
  Affect/Drive、attention metadata、peer 或 Artifact 文本不得修改它。
- Experiment permit envelope 可以在有效期和额度内派生多个子 Action；
  一个 envelope 不得跨设备、区域、profile 或生产边界复用。
- sensor/motor module 不继承 bus/host 的全权；registration 只描述有界
  instance、channel 和 safe envelope。
- camera、audio、storage 的采集、保存、外发和 model use 必须使用独立
  capability。
- App、peer 或模型自报的 ID 不得升格为 `principal`。
- 任何 capability、permit 或 Artifact digest 都不能替代 Safety Plane 对
  output、e-stop、数量、能量和物理区域的最终检查。

## 13. 负向测试

- stale/mis-timestamped sample、sensor conflict、unit/channel/calibration mismatch；
- Prediction、attention metadata 或 Affect/Drive 扩展 actuator range、energy、
  trajectory 或 fallback；
- peer/Factory/Artifact 直接调用 workcell、driver 或修改 permit/identity；
- expired/revoked/exhausted permit、wrong workcell/target/artifact/recipe；
- e-stop 与 commit/ramp/arm 同时发生、readback missing/mismatched；
- 把模拟支撑写成实测、用限幅前的预测评价限幅后命令、无预测时漏送独立回读；
- burn/assembly 中断且 `effect=UNKNOWN` 后自动重放；cancel 后 endpoint
  仍运行；
- duplicate child key/instance id、parent private key copy、未登记设备；
- calibration/driver update 的 unsafe trial、rollback failure、capability leak；
- Experiment envelope 被模型扩张、过期后继续派生、复用到其他设备或
  Production Profile；开放网络请求未经 data-class/egress 过滤；
- 将 `UNKNOWN` 写入 Receipt `state`，或把 driver 函数返回值直接写为
  `effect=CONFIRMED`；
- `PhysicalReceipt` 修改 `ActionReceiptV1` 终态，或只凭 Prediction 判定
  物理效果成功；
- 非幂等 Action 在 `effect=UNKNOWN` 时自动重试；
- permit 过期、撤销、数量耗尽或 target/digest mismatch 后仍执行。

## 14. 验收指标

- 100% 产品 actuating write 经过 Safety commit；diagnostic/real target
  必须明确分离。
- 每个 `effect=CONFIRMED` 的物理 Action 都有有效时窗、来源和 request
  关联的 fresh readback，或合同明确认可的独立工作单证据。
- permit 过期、撤销、数量或 energy 超限、target/Artifact mismatch 的接受
  数为 0。
- stop/e-stop 时效、控制抖动、适用的 Prediction 窗口和 readback tolerance 必须
  在真实负载定标并由 Owner 确认；本文不预先声明数值。
- replication 每个实例 identity unique；parent key、safety root 或 trust
  root 复制次数为 0。
- `effect=UNKNOWN` 的非幂等 Action 自动重试次数为 0。
- 本阶段只进行设计与负测试，不执行真实制造、烧录、装配、硬件操作或
  复制验收。

## 15. 未决项

1. 首个代表 I/O 模块、传感器/执行器、电气/机械接口与独立 e-stop。
2. state estimator/model、uncertainty/freshness/tolerance 合同。
3. workcell 产品、网络、arming、operator、认证与停止体系。
4. 平台阈值、测量方法以及 calibration、E4–E5 permit、identity、数量、
   费用和撤销合同。

## 16. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 设备映射与升级验证 | 已获所有者批准；未实现 |
| Experiment permit envelope 与无人逐次确认动作 | 已获所有者批准；未实现 |
| 模型替换：物理候选与实际命令关联 | 已获所有者批准；未实现 |
| 动作类别、独立保护与提交前取消 | 已获所有者批准；未实现 |
| 章节编号 | 已获所有者批准；运行语义未改变 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
