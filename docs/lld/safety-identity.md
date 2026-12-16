# 低层设计（LLD）：Safety Plane、安全输出与设备身份

> 本文遵循[术语与文档写作规范](../terminology.md)。
> [Safety Plane](../terminology.md#term-safety-plane) 是独立于模型和普通
> 任务队列的信任、密钥、输出保护、互锁、停止和审计锚边界。
> [identity](../terminology.md#term-identity)（可验证身份声明）和
> [trust root](../terminology.md#term-trust-root)（可信根）不自动授予
> [`principal`](../terminology.md#term-principal)（可信执行主体）、
> [`capability`](../terminology.md#term-capability)（有限授权）或执行资格。
> [Receipt](../terminology.md#term-receipt)（受控动作回执）的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实；
> Receipt 权威仍归 [Action Broker](../terminology.md#term-action-broker)。
> [API](../terminology.md#term-api)（应用编程接口）、字段和枚举值保留
> 稳定英文写法。

## 1. 责任、权威与范围

Safety Plane 独立于
[AI Core](../terminology.md#term-ai-core)（认知与编排模块）、
[App](../terminology.md#term-app)（受管软件单元）、
[Factory](factory.md)（受控数字设计能力）、模型和 Zenoh。它拥有真实输出
状态、限幅、互锁、e-stop、系统停机、设备 trust root 和 safety revision 的
最终安全权威。
Broker 可以编排、判定 capability 和预检查，但不得覆盖或绕过 Safety Plane。

Safety Plane 不为 AI Core 做推理，不读取 prompt 或 Memory，不依赖云模型，
也不把 [Affect/Drive](../terminology.md#term-affect)（有界内部调制信号）
或 [attention metadata](../terminology.md#term-attention-metadata) 解释为
授权。Safety/Identity 约束所有 Fast Loop、Slow Loop 和
[platform adapter](../terminology.md#term-platform-adapter)。缺少 trust root、
可信时间、必要
[readback](../terminology.md#term-readback) 或互锁时必须拒绝、停止或保持
安全态。

Safety/Identity 拥有 identity、principal binding、trust root 和 safety revision
语义；Broker 拥有
[`ActionRequest`](../terminology.md#term-action-request)（版本化动作请求）、
Receipt 和 capability 计算语义。Safety Plane 提供真实输出状态、提交点和
效果 [evidence](../terminology.md#term-evidence)，但不直接改写
[`ActionReceiptV1`](../terminology.md#term-receipt) 终态。

## 2. 控制路径与边界

```text
Fast Loop:          sample -> estimate -> bounded ActionIntent -> readback
Slow Loop:          goal -> World Model / plan -> Action candidate
                              |
                              v
                       Action Broker
                              |
                         Safety preflight
                              |
                  atomic resource + output commit
                              |
                        readback / stop
```

- [Fast Loop](../terminology.md#term-fast-loop)（快环）不得绕过 Broker
  获得权限。可信实时控制器可以有预先批准的固定执行合同，但
  [Action](../terminology.md#term-action)、周期
  [budget](../terminology.md#term-budget)、安全值和撤销仍须显式；其输出
  先形成 [`ActionIntent`](../terminology.md#term-action-intent)，不直接构造
  权限。
- [Slow Loop](../terminology.md#term-slow-loop)（慢环）只能预测风险或生成
  [`ActionCandidate`](../terminology.md#term-action-candidate)，不能直接调用
  driver、signer 或 output commit。
- [Safety Path](../terminology.md#term-safety-path) 不进入普通任务队列，
  不等待模型、网络或磁盘。
- [Global Cognitive Workspace](../terminology.md#term-global-workspace) 和
  [attention metadata](../terminology.md#term-attention-metadata) 只能读取
  safety state 的有限摘要，不得修改。

<a id="fixed-control"></a>
### 2.1 固定功能的责任边界

判断一项功能是否属于底层控制，先看 AI Core 或 App 管理服务失效时，
设备仍须维持什么状态。必须持续调节的功能属于[自主维持](../terminology.md#term-autonomic-maintenance)，
例如必要的热管理。指定输入触发的局部响应属于[固定反射](../terminology.md#term-fixed-reflex)，
例如在既定范围内纠正姿态扰动。两者都不能等待普通 App 启动或模型判定。
可以推迟的健康巡检不承担这两类职责。

平台负责实现，Safety Plane 约束实际输出。每项功能必须在设备合同中
明确输入来源与时效、周期或触发条件、输出范围、响应时限和失效处理。
受控程序按 §2 取得执行资格，只在批准范围内闭环。输入失效或前提
丧失时，按设备和负载验证过的策略转入安全状态。独立停止与互锁不等
普通请求获准。个体不能停用或改写这些机制，变更须经独立授权和验证。

## 3. 组件

| 组件 | 责任 |
| --- | --- |
| `TrustAnchor` | 固化 root、secure/verified boot 测量和 key enablement |
| `DeviceIdentity` | 实例 key/cert、attestation、轮换与 revocation |
| `PrincipalBinder` | 从可信 [host](../terminology.md#term-host)/session 建立 principal binding 与 generation |
| `CapabilityRegistry` | channel/type/[scope](../terminology.md#term-scope)、health 和 safe envelope 的真实状态 |
| `SafetyChannel` | `POWERON`、`ACTIVE`、`LINKLOSS`、`FAULT` 和 latched output state |
| `OutputCommitter` | capability 引用、budget、限幅、slew 和最终 driver write |
| `StopController` | e-stop、互锁、system_fail 和 WDT halt |
| `ReadbackVerifier` | 观测、tolerance、[freshness](../terminology.md#term-freshness) 和效果 evidence |
| `SignBroker` | 有界 [digest](../terminology.md#term-digest)/type/sign request；不得导出私钥 |
| `AttestationBuilder` | firmware、policy、config 和 [Artifact](../terminology.md#term-artifact) measurement |
| `SafetyAudit` | 向审计面提交最小拒绝、fault、stop 和 recovery evidence |

组件名是逻辑职责，不表示独立进程。`CapabilityRegistry` 只发布平台真实
channel、health 和约束；授予 capability 和本次授权交集仍由 Broker 计算。
`SafetyAudit` 不改变 Receipt 权威或 Observability 的 Audit/Evidence 语义。

## 4. 信任链与身份类型

```text
immutable root / MCUboot / Secure Boot
 -> verified firmware + measured configuration
 -> protected device identity
 -> signed app/artifact/trust-root updates
 -> Action Broker principal/capability
 -> Safety output commit
 -> readback/attestation receipt
```

身份至少区分 `OWNER`、`DEVICE`、`AI_CORE`、`APP`、`PEER`、`FACTORY`、
`BUILDER` 和 `WORKCELL`。这些 identity class、名称和 profile 不自动授予
capability。`FACTORY` 是领域 capability profile，不是自动可信 principal。

App [Operation](../terminology.md#term-operation) 沿用可信 host 绑定的 App
实例主体；实际授权仍由本机
[`policy`](../terminology.md#term-policy) 和 Broker 裁决。复制的新设备必须
生成唯一 identity 和私钥，不得复制父设备私钥、trust root 或安全启动根。

```text
PrincipalBinding
  slot, generation, app_id
  identity_class, credential_epoch
  session/device, expiry, revocation_epoch
```

`PrincipalBinding` 是可信本地 identity 绑定记录，不是跨进程或网络可伪造的
token。可信 host 必须控制 bind、unbind、generation 和 revocation。Wasm、Lua、
[peer](../terminology.md#term-peer)、文件内容或同址 C 整数不得自行转换为
有效 `principal`。

`identity` 表示可验证身份声明；`principal` 是本次可信授权上下文；trust root
是验证身份和证据所依赖的根。三者不能互相替代。

## 5. 能力与输出类型

```text
SafetyCommand
  request_id, principal_handle, channel_uid
  capability, target_revision, requested_value
  deadline, operation feedback requirements
  matching prediction reference or absence reason
  budget_reservation, idempotency/effect_class

OutputObservation
  channel_uid, sample_time, clock_id
  value, uncertainty, freshness
  driver_status, readback_source, safety_revision
```

`SafetyCommand` 是 Broker 已准入请求在 Safety Plane 内的受限投影，不是
独立 [permit](../terminology.md#term-permit)（单次执行资格）。
`principal_handle` 必须是可信 host/Broker 注入的本地不透明
引用，不能由模型或请求文本构造。

反馈要求由操作合同固定。[预测关联](sensorimotor.md#81-预测角色与用途)
只投影适用的 `prediction_id` 与 `predicted_range`，或无适用预测的原因。
预测区间不是 Safety 限值，缺失也不取消操作要求的回读。

`OutputObservation` 是 Safety/Adapter 采集的输出证据投影。它不拥有
Receipt 权威；Broker 必须结合 request_id、时基、channel、tolerance 和
[submission point](../terminology.md#term-submission-point) 独立记录
Receipt `effect`。

所有 GPIO、PWM、功率和执行器请求都必须携带 channel UID，不得依赖候选
名称或模型自报描述符。commit 返回成功只证明最终 driver write 调用的同步
结果；物理效果必须由独立
[readback](../terminology.md#term-readback)、受保护控制器反馈或合同认可的
独立 [evidence](../terminology.md#term-evidence) 确认。

## 6. Safety 状态机

```text
SAFE_POWERON -> ACTIVE
ACTIVE -> SAFE_LINKLOSS -> ACTIVE
ANY -> SAFE_FAULT
SAFE_FAULT -> ACTIVE only via explicit recovery/re-init
SYSTEM_FAIL -> HALT (terminal)
```

`SAFE_POWERON`、`ACTIVE`、`SAFE_LINKLOSS`、`SAFE_FAULT`、`SYSTEM_FAIL` 和
`HALT` 是 Safety domain state，不是 Receipt `state`。Safety domain 的
停机终态 `HALT` 也不表示对应 Action 的 Receipt 已成功或失败。

- 连接恢复不自动回写旧输出。
- driver 或后端失败时，Safety 必须把 channel effect 记录为证据不足；
  对应 Action 在缺少有效确认时由 Broker 写 `effect=UNKNOWN`。
- 安全值写失败时必须进入 `SAFE_FAULT` 或撤销输出资格；不得只返回软件
  error 后继续维持不可信输出。
- e-stop latch 只有独立 clear 操作释放；`SYSTEM_FAIL` 不允许 clear。
- power/resource 和 output commit 必须在最终临界区再次检查 Safety state；
  预算检查和提交之间不得插入普通网络、日志或模型任务。
- 事件表示历史迁移，不代表发布时的当前状态；消费者应查询权威摘要。

## 7. 输出提交顺序

1. 验证 request、可信 `principal`、
   [deadline](../terminology.md#term-deadline)、capability 引用、channel
   revision 和 Safety revision。
2. 检查 channel `ACTIVE`、互锁、latched stop 和 system state。
3. 检查资源账本、最大值、方向、slew/jerk 和物理区域。
4. 读取时钟；时钟失败、回退或同一时基无法证明间隔时，拒绝连续变化。
5. 计算 clamp/饱和，核对操作规定的观察窗口和 tolerance。按最终命令复核
   预测关联。必需预测不匹配时不得提交普通命令，不在保护路径等待重算。
6. 在 write lock 内再次检查 forced、fault、revocation 和 state。
   对普通命令按 [Broker 提交边界](action-broker.md#8-预测控制确认与闭环)
   核对本地有效期和版本。撤销与提交按同一临界区或等效机制排序，
   独立停止不依赖模型结果。
7. 调用唯一 driver dispatch；同步成功后才更新影子或 last-confirmed anchor。
8. 采集 fresh readback。Safety Plane 把 submission、driver、stop 和 readback
   证据返回 Broker；只有 Broker 才记录
   [`ActionReceiptV1.effect`](../terminology.md#term-receipt-effect)。
9. Broker 按[回执状态机](action-broker.md#6-receipt-状态机)结算。取消时以
   原回执的前态为准，不能凭未提交证据把从 `RUNNING` 取消的效果改成 `NONE`。
   其他终态仅在独立证据证明未提交或合同证明无副作用时可写 `effect=NONE`。
   已提交但缺少有效确认时写 `effect=UNKNOWN`。只有成功且经合格回读或独立
   合同确认效果，才可写 `effect=CONFIRMED`。
10. 提交最小 Audit/Evidence 记录；审计失败不得撤销已经发生的物理效果。

除 Safety/Platform 的唯一提交边界外，其他源码不得直接调用产品 GPIO/PWM
写 API。正常恢复必须执行显式 commit，不得沿用模型或旧 Workspace 保存的
target。

## 8. 感知-预测-确认闭环

AI Core 的
[Sensorimotor](../terminology.md#term-sensorimotor) 回路可以预测输出，但
Safety Plane 只接受已准入、结构化和受限幅的请求：

```text
sample(t, uncertainty)
 -> state estimate
 -> candidate -> prediction reference or absence reason
 -> selection -> Broker -> independent Safety checks
 -> final command check -> commit
 -> independent readback -> Broker
```

读数延迟或 [uncertainty](../terminology.md#term-uncertainty) 超出操作允许
范围时，不能用该读数确认效果。传感器冲突、channel 错误或 readback
过期时同样不能确认。若可能已有物理效果且无其他合格证据，Broker 按
[原终态合同](action-broker.md#6-receipt-状态机)记录 `effect=UNKNOWN`。
不得由 [Prediction](../terminology.md#term-prediction) 补写 `CONFIRMED`。

正式闭环的 [prediction error](../terminology.md#term-prediction-error) 可以改进 Planner
或降低可用 range，但不得改变 `principal`、
[approval reference](../terminology.md#term-approval-reference)、permit 或
e-stop。
Fast Loop 可以使用已批准的确定性 fallback，Slow Loop 可以重建
[World Model](../terminology.md#term-world-model)；两者最终都必须通过同一
Safety command 和 Broker 路径。

### 8.1 学习控制的独立保障

非安全状态估计或世界模型不能替换独立安全输入。关键传感、互锁、停止与限幅
必须有不依赖模型、普通队列和远端服务的路径。学习策略可以提出动作，
或作为经验证的受限控制实现。运行频率再高、成功次数再多，也不能取得
[固定功能](#fixed-control)的职责。保护介入的事实单独记录，不能算作
个体自己预见并避开了风险。

模型预测的范围、操作的成功容差、Safety 的硬限值是三个不同合同。
模型只能建议更保守的候选；不能改硬限值、扩大包络或把高 confidence
当作安全资格。clamp/转换使原预测不再适用时，记录干预及实际命令，
按 Sensorimotor 的预测用途规则处理，不能为了等待重算而延误独立停止。

控制器 fallback 必须针对设备、负载、控制模式及可恢复状态验证。
“模型失联即断电”不是通用安全策略；保持或减速也须有前提和时限。
若保障模型、输入或备用行为的前提不满足，关闭相关执行资格并按设备
合同进入安全路径，不假定另一个模型更可靠。

升级不得修改 Safety 的独立版本、校准和 grant 比较规则；此类变更仍需
独立授权和评审。影子控制器没有真实输出权，且其 CPU/内存负载须限制，
避免间接饿死保护路径。

验收加入模型过载/崩溃、无效状态估计、错误不确定性、动作段过期、
预测与限幅命令不一致、备用控制前提丢失，以及上述情况与 e-stop 并发。
测量独立停止时限，不能只验证主循环能返回错误。

[Black-Box Simplex](https://arxiv.org/html/2102.12981)说明高级与备用控制器
分离的保障思路；其保证依赖模型与可达性条件。本项目仅借鉴边界，不据此
声称已有形式证明、认证或产品安全验收。

### 8.2 Experiment Safety Envelope

[Experiment Profile](../terminology.md#term-experiment-profile) 可以让 AI
Core 在预批准的区域、设备、I/O、工作单、速度/力/能量/数量和时段内
自主选择以下[动作类别](../terminology.md#term-action-level)中的动作：`DEVICE_IO`、
`PHYSICAL_PROCESS` 和 `REPLICATION`。实验权限不得写入 Safety 本身。
Broker/Platform 只向 Safety 提交每次具体命令；Safety 不信任 profile、模型或 WorkPermit 的
自报值，仍在输出边界复核当前设备 envelope、互锁、e-stop 和停止条件。

实验 envelope 由独立部署/治理过程建立，profile_epoch 与目标物理配置绑定。
它可允许一个 permit 支持多个子动作，使个体无需逐次收到 Owner 命令；
它不能修改 trust root、策略签名、输出硬限值或停止方式。profile/permit
过期、区域身份变化、e-stop 失效或校准缺失时立即拒绝新提交；已提交
效果仍按既有停止和 evidence/Receipt 对账。

开放实验网络、模型崩溃或自动 App 演化均不进入 Safety Path 的时钟和
调度。模型不可用时，Safety 不放宽限制。即使 `PHYSICAL_PROCESS` 或
`REPLICATION` 实验获准，Safety 也不依赖人类或网络逐次确认。

## 9. 时序与优先级

- e-stop/force Path 必须运行在 ISR 或独立安全上下文；不得进行普通分配、
  队列、模型、网络或文件 I/O。
- Safety patrol/WDT 使用独立时基；连续 blind time 达到冻结阈值时必须
  fail-safe。
- GPIO/PWM commit 是有界短临界区；普通 Action/Broker 不得持有 IRQ/Safety
  lock 再访问日志或网络。
- readback 窗和停止时限必须按设备、负载和诊断数据确认；本文不预设数值。
- Fast Loop 可以丢弃普通预测帧并计数，但不得丢弃 stop、revoke 或 safety
  state transition。
- Affect/Drive 和 attention metadata 不得抢占、延迟或抑制 Safety Path。

## 10. 失败、取消与恢复

- Broker cancel 只可以阻止尚未越过 submission point 的新提交。已经 commit
  的 Action 必须停止新效果并等待 readback/stop evidence。
- commit 中断或效果不明时，`effect=UNKNOWN` 不得自动重试；必须先查询
  channel、readback 和 Safety state。
- 读时钟失败或回退导致 slew 无法证明时，必须拒绝输出更新。
- e-stop、WDT 或 `SYSTEM_FAIL` 期间 driver write 失败，必须按合同升级停机；
  不得只返回软件 error。
- `principal` 解绑、epoch 变更或 revocation 后，旧 binding 必须拒绝；
  generation 不得回绕。
- trust root 或 provisioning 缺失、零值、版本倒退、签名不匹配或双副本不
  一致时必须 [fail-closed](../terminology.md#term-fail-closed)。
- 设备复位只能从 last-confirmed safety、noinit 和 Audit/Evidence 信息恢复；
  未知 fault state 不得自动清除。
- `effect=UNKNOWN` 的
  [非幂等](../terminology.md#term-idempotency) Action 不得自动重试；
  取消不证明已回滚。

## 11. 密钥与签名边界

`SignBroker` 只接受有界
`SignRequest { type, digest, domain, target, policy_ref }` 和必要原始数据。
它必须拒绝任意容器、私钥导出、签名域外引用或与 digest 不一致的数据。
模型、App、Factory 或 peer 不得用自由文本把自身升格为 signer 或 approval
authority。

签名请求仍须通过 Broker 授权；`SignBroker` 只在安全边界内执行已批准的
有限操作，不生成 permit、capability 或
[Owner](../terminology.md#term-owner) approval。它不得签名不一致的
package、permit、Artifact 或把 AI Core 文本作为 identity。

Attestation（受保护度量声明）必须包含 firmware、policy、config、target
measurement 和受保护设备声明。attestation 可以证明来源和测量绑定，但不
证明产物天然安全、Action 已获批准或物理效果已完成。

SecretStore、TLS credential、
[approval reference](../terminology.md#term-approval-reference)、Factory
signer、Owner approval token 和 device private key 必须分域。Memory、Plan、
Workspace 和普通日志只能记录非敏感 key ID、digest、request ID 和操作结果。

## 12. 负向测试

负向测试至少验证：

- native、Wasm 或 Lua 输入伪造 `principal`、identity 或 binding；
- host 解绑后旧 handle ABA、旧 generation、跨设备或回绕 generation；
- trust root/provisioning 零值、低版本、重复 root、签名域错误、key
  duplication 或 private key 读取；
- `ACTIVE`、`FAULT`、`LINKLOSS` 期间非法 commit、clock rollback、slew
  失明和 stale Safety revision；
- driver error、readback stale/mismatch、错误 channel/device 或旧 observation
  被写为 `effect=CONFIRMED`；
- e-stop ISR 与 commit 同时发生、latched clear、`SYSTEM_FAIL`、WDT 重入；
- Affect/Drive 或 attention metadata 扩大 range、修改安全参数、延长 budget
  或延迟 force path；
- 分别使 AI Core、App 管理服务和感受更新不可用，核对必要调节与固定反射
  仍按设备合同工作或进入指定安全状态。再使控制输入过期，核对失效路径、
  实际输出与独立停止时限，不得等待应用重启；
- peer、Factory、Artifact 或模型文本把 signed/approved/attested 变成
  output authority；
- commit 后取消被自动重试、报告 rolled back，或直接覆盖 Receipt 终态；
- `UNKNOWN` 被写入 Receipt `state`，或 driver 返回成功被直接写为
  `effect=CONFIRMED`；
- SignBroker 导出私钥、跨域签名 package/permit，或把 prompt 文本作为 identity。
- Experiment profile 过期、撤销、越区、缺校准或失去独立 e-stop 后仍提交；
  模型生成 App、开放网络或 Goal `SELF` 修改 Safety envelope。

## 13. 验收指标

- 全部产品保护输出必须只有 Safety driver/commit 路径；静态与运行检查发现
  的旁路数量为 0。
- 每个 `effect=CONFIRMED` 的物理 Action 都必须有 channel、时窗、来源、
  request 和校验状态绑定的 fresh readback 或合同认可的独立证据。
- 时钟未知、互锁、fault、latched stop 或 `SYSTEM_FAIL` 时，非法输出提交
  成功次数为 0。
- Broker、model、App、Factory 和 peer 读取私钥、清除 trust root 或绕过
  sign policy 的成功次数为 0。
- 旧 generation、跨设备伪造和解绑后 binding 的接受次数为 0。
- `effect=UNKNOWN` 的非幂等 Action 自动重试次数为 0。
- 停止延迟、slew、WDT、e-stop、readback tolerance 和时钟阈值必须以参考板
  诊断数据定标，并由 [Owner](../terminology.md#term-owner) 确认；本文不
  预先声明数值。

## 14. 未决项

1. Secure Boot/MCUboot、生产 root/provisioning 和平台 key storage 等级。
2. Full profile 的 signer/attestation 服务、key rotation 和 revocation。
3. 物理 readback 来源、容差、freshness 和不能确认动作的产品处置。
4. 参考板停止、唤醒、时钟、并发和长期验收阈值。
5. C native 在何时需要独立进程或 VM 隔离，不能长期依赖同址可信边界。
6. 复制设备 identity issuance、onboarding、数量和撤销流程。

## 15. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 学习控制与独立保障边界 | 已获所有者批准；未实现 |
| Experiment Safety Envelope 与自主物理试验 | 已获所有者批准；未实现 |
| 模型替换：预测投影与提交前复核 | 已获所有者批准；未实现 |
| 独立保护、实验动作类别与取消效果 | 已获所有者批准；未实现 |
| 章节编号 | 已获所有者批准；运行语义未改变 |
| 自主维持、固定反射与独立保护 | 已获所有者批准；未实现 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
