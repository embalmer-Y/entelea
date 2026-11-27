# LLD：预测性具身 I/O、制造工作单与受控复制

## 1. 责任、范围与权威

Physical I/O 定义传感器、执行器、新硬件模块、校准、试用、制造 workcell 和
远期复制的控制合同。本文把数字设计与已授权物理动作明确分开；当前只允许
设计、仿真、合同与负测，不授权制造、烧录、组装、硬件操作或复制。

AI Core/模型只生成预测、计划和 Action proposal。Action Broker 判权并分配
预算；Actuation/Safety Gateway 才能限幅、互锁并提交真实输出。物理 workcell
只执行独立 permit 指定的动作，数字 candidate/Factory job 没有自动执行权。

## 2. 脑式三环与 Action 主线

```text
Fast sensorimotor loop:
  sample -> estimate -> predict -> bounded command
         -> commit -> readback -> error/confirmation

Slow world-model loop:
  goals/memory -> model/sim -> plan/propose -> monitor

Safety loop:
  limit/interlock/estop -> force safe -> halt
```

三环只在 Action Broker/Safety Plane 相交：

```text
AI Core fast | slow -> ActionRequest + prediction
                    -> local capability/policy/budget
                    -> SafetyGate -> physical adapter
                    -> observation/receipt -> Working State/Memory
```

Global Working State/attention 发布 state estimate 和控制窗口；不能变成
直接驱动接口。Affect 是 valence/arousal/homeostatic relevance 的有界调制，
不能关闭限幅、提高能量、批准 L4/L5 或改变 identity。

## 3. 组件

| 组件 | 责任 |
| --- | --- |
| Sensor/Estimator | sample、unit、state/uncertainty、stale/fault |
| ForwardModel | 在 bounded horizon 预测状态和 actuator effect |
| ActionTranslator | 意图转 channel/value/trajectory，不授权 |
| Actuation/Safety Gateway | 唯一 adapter、limit/interlock/readback/estop |
| CalibrationManager | 模型校准、证书、有效期与回滚 |
| CapabilityRegistry | module descriptor、health、safe envelope |
| WorkcellAdapter | permit-bound queue/arm/execute/stop/receipt |
| PhysicalEvidence | readback、measurement、lineage、operator |
| ReplicationGuard | 唯一 identity、数量/资源/时间上限 |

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
  prediction_id, state_epoch, model/version
  horizon, expected_range/trajectory
  confidence, expires_at

PhysicalAction
  request_id, level, parent_goal_id
  target_device/workcell/channel
  operation, args_digest, safety_zone
  requested_range/trajectory, energy/power/quantity budget
  deadline, idempotency/effect_class
  expected_observation, permit_ref
  cancel/stop_class

PhysicalReceipt
  request_id, state, result, effect
  command_sequence, readback_samples
  actual_range, tolerance, safety_revision
  stop_confirmation, material/tool/instance lineage
```

未知 timestamp/unit/uncertainty/calibration 必须显式表示，不能补 0 或当前墙钟。

## 5. 闭环序列

1. SensorGateway 验证 sample/source/channel/epoch。
2. Estimator 生成带 uncertainty 的 state snapshot；stale/conflict 可见。
3. ForwardModel 按模型版本预测下一个安全窗和预期 observation。
4. AI Core 快/慢环形成候选动作；不读取 raw driver/key。
5. Broker 验证 level、permit、capability、resource、target 和 confirmation ref。
6. Safety preflight 检查 state/interlock/range/slew/energy/time/clock。
7. Actuation Gateway 原子提交并记录 command/revision。
8. 在冻结观测窗收集 fresh readback、设备测量与 operator/workcell record。
9. Safety/adapter 判定 `NONE / CONFIRMED / UNKNOWN`。
10. prediction error、outcome 和 resource usage 写回 Working State/Memory/Audit。

没有 fresh readback 或独立契约确认时不报 CONFIRMED。模型预测与真实测量
必须分字段存储。

## 6. I/O 模块生命周期

```text
REQUIREMENT -> DIGITAL_DESIGN -> VERIFIED_ARTIFACT
-> AUTHORISED_MANUFACTURE -> INSTALL
-> ENUMERATE -> SELF_TEST -> CALIBRATE
-> TRIAL_CAPABILITY -> STABLE_CAPABILITY
-> DEGRADED -> RETIRED/REVOKED
```

模块 descriptor 至少包含：

- mechanical/electrical interface、power、thermal 和 connector；
- protocol/driver/firmware digest、architecture、BOM 与 origin；
- max output/rate/energy、safe state、interlock/e-stop；
- sensor unit/range/uncertainty/readback 与 calibration trace。

数字设计完成只到 VERIFIED_ARTIFACT；制造/安装需新的 permit，注册 capability
前不得暴露可写 channel。

## 7. Work Permit 与安全工作单

```text
WorkPermit
  permit_id, owner/operator, issue/expiry/revocation epoch
  factory/workcell/zone, target_device
  action level, operation, artifact_digest
  max_quantity, energy/material/tool/time
  required_interlocks/estop/operator_presence
  allowed_variants, expected_receipts
  stop_policy, audit/evidence policy
```

每次 workcell action 绑定 permit digest、workcell identity、artifact digest 和
当前 revocation epoch。arm/execute/stop 分步，permit 过期/撤销/数量耗尽或
交互状态变化立即 fail-closed。operator/owner approval 不能从模型或 peer 消息
自造。

## 8. 时序、优先级与实时约束

| 路径 | 语义 |
| --- | --- |
| Estimation/control fast | 周期/抖动/overrun 有界，最小动态分配 |
| Model/planning slow | 异步，可取消，不阻塞 e-stop |
| Safety/estop | 独立最高优先级，直达 safe output/halt |
| Workcell | 阶段 deadline、arming window、独立 stop |

D12/产品必须冻结各传感器新鲜度、执行器 slew/jerk、最大能量、停止距离、
workcell arm/stop 时限和控制并发。本文只定义机制，不假定数值。
Attention 不能延迟 Safety；模型慢时 fast loop 进入已审批 fallback 或安全停。

## 9. 失败、取消与未知效果

- sample missing/conflict/stale：拒绝未被批准 fallback 的动作，标 estimator
  degraded。
- driver/actuator failure：根据 Safety contract 进入 channel fault/halt；
  Receipt 进入 `FAILED` 等实际终态；已经提交但效果不明时 `effect=UNKNOWN`，
  只有真实控制器/readback 可给出 `effect=CONFIRMED`。
- action cancel before arm/commit：CANCELLED/effect=NONE。
- cancel after burn/motion/power/assembly：停止新工作并等待 stop/readback，
  Receipt 可为 `CANCELLED`/`FAILED`，effect 默认为 `UNKNOWN`。
- workcell 断链/结果丢失：冻结 permit slot，不能自动重放非幂等动作。
- partial assembly/burn：禁止按单纯 receipt 重试；先人工/独立测量识别状态。
- identity provisioning 中断：新实例为 quarantined/unknown，不注册为可用设备。

## 10. 记忆、学习与调整

Procedural Memory 可保存已批准 skill 的参数版本；Episodic/Semantic Memory
按 consent 保存样本、故障与环境变化；AffectTag 只作为检索/重试策略调制。
预测误差可触发 calibration proposal，但不能由模型直接修改安全 envelope。

校准更新采用 candidate -> independent measure -> bounded trial -> promote，
包含 rollback 及撤销；删除 experience/affect 后派生索引不可复活原始数据。
Audit/evidence 的物理确认、permit 和 instance lineage 不与 episodic memory
共享删除权限。

## 11. 数字候选与物理工作的边界

| 阶段 | 可产生内容 | 仍禁止 |
| --- | --- | --- |
| E0 Self-monitor | 诊断/观察 | 任何制造 |
| E1/E2 digital | 固件、PCB、结构、仿真 | 实体产出 |
| E3/E4 physical | 已验证 WorkOrder/permit-bound test | 自主产线/改安全 |
| E5 bounded replication | 唯一身份、有限数量候选 | key clone/无限复制 |

Factory 生成的 artifact digest 是 WorkOrder 输入，不是 physical authority。
Workcell endpoint 不接受 peer/Factory 的通用网络 request，只接受本地已授权
broker adapter。

## 12. 安全与能力边界

- AI Core/App/Factory/Zenoh 不能直接读写 GPIO、driver、toolcell 或 e-stop。
- production driver write 只来自 Safety commit；诊断镜像须独立 target 标记。
- identity 私钥只在设备安全域生成，子设备不得复制 parent/root key。
- WorkPermit 由 owner/operator/安全策略发行，不能被 affect、attention、模型
  或 Artifact 文本修改。
- sensor/motor module 不继承 bus/host 的全权；registration 描述有限 instance。
- camera/audio/storage 采集、保存、外发和 model use 分四个 capability。

## 13. 当前仓库机制映射

| 责任 | 当前机制 | 当前边界 |
| --- | --- | --- |
| output/capability/resource | safety、capability、power 模块 | 未覆盖完整物理 lifecycle |
| supervision/clock | `framework/runtime/supervision/` | WDT/boot/event 基础 |
| Action effect | `framework/include/entelea/action.h` | 未扩展 physical receipt fields |
| Factory candidate | `factory/forge/` | 只生成软件候选 |
| Workcell/replication | 尚无生产机制 | 仅设计，未实现/未授权 |

## 14. 负向测试

- stale/mis-timestamped sample、sensor conflict、unit/channel/calibration mismatch；
- prediction/attention/affect 扩展 actuator range、energy、trajectory 或 fallback；
- peer/Factory/Artifact 直接调用 workcell、driver 或修改 permit/identity；
- expired/revoked/exhausted permit、wrong workcell/target/artifact/recipe；
- e-stop 与 commit/ramp/arm 同时发生、readback missing/mismatched；
- burn/assembly 中断与 `effect=UNKNOWN` 后重放；cancel 后 endpoint 仍运行；
- duplicate child key/instance id、parent private key copy、未登记设备；
- calibration/driver update 的 unsafe trial、rollback failure、capability leak。

## 15. 验收指标

- 100% 产品 actuating write 走 Safety commit，diagnostic/real target 明确分离。
- `CONFIRMED` physical effects 均有新鲜 readback/独立工作单 Receipt。
- permit expire/revoke/quantity/energy/target mismatch 接受率为 0。
- stop/estop 时效、控制抖动、预测窗口和 readback 容忍在真实负载冻结。
- replication 每实例 identity unique；parent key/safety root copy 次数为 0。
- unknown non-idempotent 自动重试为 0；本阶段不执行真实 acceptance call。

## 16. 未决项

1. 首个代表 I/O 模块、传感器/执行器、电气/机械接口与独立 e-stop。
2. state estimator/model、uncertainty/freshness/tolerance 契约。
3. workcell 产品、网络、arming、operator、认证与停止体系。
4. D12 阈值/测量及 calibration/E4-E5 permit/identity/数量/费用/撤销。

## 17. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| capability/safety/resource base | 部分实现 |
| predictive sensorimotor interface | 未开始 |
| calibration lifecycle | 未开始 |
| workcell adapter/permit | 未实现/未授权 |
| assembly/replication/physical acceptance | 仅研究、未授权 |
