# 低层设计（LLD）：Zephyr Core-Lite 平台

> 本文遵循[术语与文档写作规范](../terminology.md)。
> [Core-Lite](../terminology.md#term-core-lite) 是面向受限 Zephyr 设备的
> 运行能力子集；本文只定义 Zephyr
> [platform adapter](../terminology.md#term-platform-adapter)（平台适配器）
> 的运行时、资源和安全边界，不重新定义领域状态机。
> [Receipt](../terminology.md#term-receipt)（受控动作回执）的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实；
> [API](../terminology.md#term-api)（应用编程接口）、字段、状态和枚举值
> 保留稳定英文写法。

## 1. 责任、Profile 与权威

Zephyr Core-Lite 在 MCU 上维护持续设备目标、有限工具、受限 Wasm/Lua、
Zenoh-Pico、状态/更新和安全闭环。固定控制并非整个产品目标：Lua/受限
运行时还为模型生成低风险行为候选提供隔离演化面。它不得提供任意 shell、
任意文件、生产私钥或直接的 [Factory](factory.md)（受控数字设计能力）
执行接口。

Core-Lite 运行 [Fast Loop](../terminology.md#term-fast-loop)（快环）、
轻量确定性规划，并可通过有界本地协调器调用实验网段内远端模型形成
[Slow Loop](../terminology.md#term-slow-loop)（慢环）。远端重计算是产品
能力，AIC-3 基线验收仍可在模型关闭时完成。所有
[Action](../terminology.md#term-action)（受控动作）仍必须经过
[Action Broker](../terminology.md#term-action-broker)（受控动作准入器），
真实输出仍由 [Safety Plane](../terminology.md#term-safety-plane)（独立安全
平面）保留否决权。[AI Core](../terminology.md#term-ai-core)（认知与编排
模块）不得把独立保护与底层控制当作内部函数直接调用。模型失效时，
已批准的固定功能应按自身依赖继续运行。

## 2. 能力分级

| 层 | 目标 | 约束 |
| --- | --- | --- |
| `CL-0` | 固定控制、[App](../terminology.md#term-app)（受管软件单元）、状态、安全 | 确定性实现；不要求模型 |
| `CL-1` | 本地快环、有限工具、自发维护/学习 Goal | 有界 [`ActionRequest`](../terminology.md#term-action-request)（版本化动作请求）、Receipt 和 working memory |
| `CL-2` | 远端慢环、有限 Development/App 演化协调、更多预测 | 远端请求有界，结果由本地校验和选用；资源、停止和实验 profile 实测后开放 |

`CL-0/CL-1/CL-2` 只表示 Core-Lite 的产品能力分级，不指代
[动作类别](../terminology.md#term-action-level)或[控制时钟](../terminology.md#term-control-clock)。
列出能力不表示已经实现。正式支持 Lua、Zenoh-Pico 和多 App 仍须通过对应验收。

## 3. 控制环与实时调度

以下图示澄清独立停止路径，不改变原安全权威：

```text
ISR sample -> bounded handoff -> Fast Loop -> rules / Action candidate
Agent workqueue -> Slow Loop -------------> plan / Action candidate
                                                   |
                                            local selection
                                                   |
                                             Action Broker
                                                   |
                                             Safety commit -> driver
Safety ISR/watchdog -> independent stop/interlock ------------> safe output
```

- [Safety Path](../terminology.md#term-safety-path)（停止、互锁和输出保护
  路径）具有最高优先级。
  它不得等待普通 workqueue、网络或存储，也不得依赖模型。
- Fast Loop 线程必须有固定周期、
  [deadline](../terminology.md#term-deadline)（合同时间边界）、overrun 和
  栈预算；Slow Loop 不得耗尽共享资源。
- `CoreLiteWorkingState` 是有界的最新状态投影，不是权限来源；它不得保存
  [`principal`](../terminology.md#term-principal)（可信执行主体）或 Secret。
- [attention metadata](../terminology.md#term-attention-metadata)（注意力
  元数据）只向 Broker 提供排队建议。
  [Affect/Drive](../terminology.md#term-affect)（有界感受与驱力）可以
  促成本地候选目标并影响采样。两者都不得扩大权限、输出范围或预算。

## 4. 组件

| 组件 | 责任 | 实时/资源边界 |
| --- | --- | --- |
| `Scheduler/Bus` | Fast Loop、Slow Loop、working state、overrun | 固定 thread、ring 和 sequence |
| `Goal/Commitment` | 自发 Goal、[外部请求](../terminology.md#term-external-request)登记与协商、对外[承诺](../terminology.md#term-commitment) | 有界表、origin/revision/expiry |
| `Broker/Runtime` | Action、WAMR/Lua、step 和 [budget](../terminology.md#term-budget)（资源额度） | 静态 table、独立 arena |
| `RemoteModelAdapter` | 受控远端模型调用、取消、用量和结构化结果 | 数据类别、实验网络、输出/在途上限 |
| `EvolutionRunner` | Lua/App candidate、隔离测试、trial 和回滚请求 | 独立 slot/arena，不接触 active state |
| `Sensor/Estimator` | sample [quality](../terminology.md#term-quality)（数据质量）和 [Prediction](../terminology.md#term-prediction)（预测记录） | ISR copy、bounded model |
| `SafetyAdapter` | channel、driver 和 [readback](../terminology.md#term-readback)（独立回读） | 唯一产品输出路径 |
| `Zenoh Adapter` | presence、task 和 Receipt | locator、queue 有界 |
| `Store/Update` | KV、[audit](../terminology.md#term-audit)（审计）、meta、trial 和 stable | 双副本、独立 namespace |

## 5. 数据类型与约束

下列类型是 Core-Lite 内部投影；Action 语义、感知/预测语义和 App 语义
仍分别归 [Action Broker](action-broker.md)、
[Sensorimotor](../terminology.md#term-sensorimotor)（感知—运动模块）和
[App Manager](app-manager.md) 所有。

```text
CoreLiteObservation
  source/channel/sequence, clock_id/t_ms, value/unit/uncertainty/quality

CoreLitePrediction
  source_ref, intent/command ref, input_window_ref
  target/horizon, expected range, confidence/expiry

CoreLiteWorkingState
  active_goals[]/goal_origin/commitments, profile_ref/epoch
  goal/phase/capability, estimate/error
  attention/affect[bounded], impulse_refs[], resource/safety revision

CoreLiteAction
  ActionRequestV1 projection, target/capability/arguments digest
  step/memory/output budget, operation feedback requirements
  matching prediction reference or absence reason
```

`CoreLiteObservation` 和 `CoreLitePrediction` 必须保留来源、时基、序号、
[quality](../terminology.md#term-quality)（数据质量）、
[uncertainty](../terminology.md#term-uncertainty)（未知范围）和有效期。
有界引用须能核对[预测依据](sensorimotor.md#81-预测角色与用途)，包括实际
后端版本和实例代际。无适用预测时只记录原因，不分配空预测冒充结果。
`CoreLiteWorkingState` 不得因包含
[`capability`](../terminology.md#term-capability)（有限授权）字段而取得
授权；实际授权仍由 Broker 根据可信上下文计算。`CoreLiteAction` 只是
[`ActionRequestV1`](action-broker.md#4-公共与扩展数据类型) 的有界投影，
不是已授权 Action。
模型或外部请求不得把 `goal_origin` 写成 `principal`；Goal 只参与本地
选择，权限仍由可信 host、profile 和 Broker 交集决定。

`CL-1` 可以用本地规则读取[冲动](../terminology.md#term-impulse)（期望
变化），提出恢复或学习目标。按[价值评估](../terminology.md#term-value-evaluation)
比较继续和暂缓的后果。工作状态只保留本轮所需的引用。正式收到的普通
请求在有界表中保留，本轮未选中不释放记录，表满时明确拒收新请求。

`CL-2` 可异步请求语言解释、预测或编程提案。断网时保留已有承诺和
本地选择权。远端能力不可用时明确降级，过期回复不能复活旧计划。
本地具身行为不依赖大语言模型，也不要求在线训练。

Zephyr 跨线程交接不得把 C `struct` 的内存布局当作合同；跨网络、
宿主/来宾边界和持久记录必须使用显式
[schema](../terminology.md#term-schema)（结构化数据合同）和
[serialization](../terminology.md#term-serialization)（序列化）。索引、数组和 payload
必须有编译期上限。未知 CDDL 字段、字段编号或版本必须
[fail-closed](../terminology.md#term-fail-closed)（安全失败）；profile 只可
通过已声明的明确投影处理。

## 6. Sensorimotor 闭环

```text
ISR SensorSample -> copy/epoch -> StateEstimate -> candidate -> predict if applicable
Local selection -> Action Broker -> Safety preflight -> driver commit
Readback + matching active Prediction -> prediction error -> CoreLiteWorkingState
Independent readback -> Broker -> Receipt
```

[Sensorimotor](../terminology.md#term-sensorimotor) 闭环中的每个
[`SensorSample`](../terminology.md#term-sensor-sample) 必须带时基、序号、
来源和 quality。缺少 sample、时钟回退、stale
[readback](../terminology.md#term-readback) 或 uncertainty 越界时，只能按
Sensorimotor schema 把领域质量标为 `UNKNOWN` 或 `DEGRADED`；这些值不是
`ActionReceiptV1.state`，也不得通过插值变成物理效果
[`CONFIRMED`](../terminology.md#term-receipt-effect)。

Fast Loop 使用本地确定性控制。设备在本地形成或调整
[Goal](../terminology.md#term-goal)，可通过 Slow Loop 向远端模型请求计划
或 App 候选。选中的物理输出仍须经过 Broker 和 Safety Plane。
Prediction 一致不证明动作已经完成；只有符合
合同的独立
[evidence](../terminology.md#term-evidence)（证据）才能用于更新 Receipt 的
`effect`。

## 7. 运行时状态机

包资格、实例状态和调用回执采用 [App Manager 生命周期](app-manager.md#4-生命周期)。
WAMR 与 Lua 在各自的工作上下文推进来宾代码。来宾事件或定时回调可以维持
App 的独立行为；可信 [host](../terminology.md#term-host)（执行与管理环境）
通过 [平台兼容层](app-manager.md#6-平台兼容层) 管理就绪、调用、停止和
回收。

Lua 是模型生成低风险 App 的目标运行面。模型只返回源码/包候选，不直接
取得 Lua state 或 host handle。candidate 在独立 instance 中完成语法、静态
API、行为、资源与停止检查，再由 Update/Delivery 决定自动 trial/promotion。
active instance 不被原地写入；切换只发生在已批准调用边界并可回滚。

`LOADED` 是后端内部事实。初始化和 host binding 完成后才能发布 `READY`。
运行时超时或 trap 必须进入相应的失败或对账流程；独立保护与底层控制仍按安全合同
维持、限幅或切断输出。

[Architecture Increment](../terminology.md#term-aic) 3（AIC-3）中，WAMR
调用前必须复核 trial/stable gate、
[digest](../terminology.md#term-digest)（摘要）和 host 注入的 `principal`。
Lua 是否进入产品支持必须由 AIC-3 实测结果裁决。实例清理状态未知时必须
保留实例记录和预算；外部效果未知时写入
`ActionReceiptV1.effect=UNKNOWN`，不得写入 Receipt `state=UNKNOWN`。

## 8. 时序、资源和预算

每个 profile 必须在配置装配前冻结：

- RAM、heap、PSRAM、stack、flash 与元数据 headroom；
- thread/workqueue 数量、Fast Loop 周期、worst-case path 和 queue depth；
- WAMR/Lua step、allocator，以及单次 Lua C 宿主调用的停止局限；
- Zenoh payload、session/reconnect 和 TLS 资源；
- model window、token、output、egress 和 cost；
- Safety、WDT、e-stop、boot 和 link loss 阈值。

普通队列不得替代 Safety 计时。Lua/Wasm 长循环必须由平台强制 budget；
只设置 [deadline](../terminology.md#term-deadline) 不构成停止保证。一个
App 耗尽配额时，不得破坏其他独立 arena 或恢复栈。

### 8.1 有界扩展与隔离证据

使用编译期受控装配和最小 schema 投影；不为未来模型强制加入 ROS、MCP、GPU、
数据库或训练框架。模型角色可以由规则实现或显式不支持，不能返回
假估计/预测来填补缺失能力。

Zephyr 可以连接开放实验网段，但连接权仍来自
[Experiment Profile](../terminology.md#term-experiment-profile)。Profile
限定数据类别、目的、token/字节/费用、任务数和超时；不暴露生产 Secret、
任意文件或 host credential。远端返回的模型文本、代码、工具调用和配置
均是 candidate，不自行构造 `principal`、profile 或 grant。

自演化循环至少为：

```text
self Goal -> remote model/programming request
          -> Lua/App candidate + provenance
          -> syntax/API/behavior/resource checks
          -> shadow/trial in isolated slot
          -> experiment policy auto-promotion or rollback
          -> active generation -> readback/evidence
```

新模态必须声明静态容量、采样/时钟/校准语义及消费者窗口；原始媒体与
tensor 不进入共享工作状态。处理器或设备绑定变化时失效旧窗口、缓存
与动作段；重新建立合格输入后才能发布可用结果。

参照 [Zephyr userspace 约束](https://docs.zephyrproject.org/latest/kernel/usermode/overview.html)，
用户态/MPU 隔离本身不防 CPU 饥饿，kernel、supervisor 和 host bridge
仍处于可信边界。须分别验证 VM 指令预算、宿主 C 调用、调度与安全中断
延迟；“解释器可取消”不能代替各层停止证据。板级无所需隔离或实时能力
时，不得将该 profile 宣称为已支持。

后台模型、更新或媒体洪峰达到上限时，先拒绝/停止相关非关键工作，
保留关键控制、readback、停止、终态与恢复容量。量化模型能装入内存
不证明其时限满足；升级前须实测峰值/尾延迟和负测，不照搬论文 Hz。

新增负测覆盖窗口/arena 满、无可信时间映射、模型初始化失败、旧校准
缓存、宿主调用无法及时取消及背景负载下独立停止。AIC-3 仍是 ESP32-S31
同板 WAMR/Lua 对拍，不增加模型、通信或动作流依赖；`native_sim` 结果
不替代板级调度、隔离、功耗和物理反馈验证。

## 9. 失败、未知与取消

| 故障 | Core-Lite 行为 |
| --- | --- |
| cloud/model `DOWN` | 按[慢环依赖](ai-core.md#56-未知与降级)停用失去后端的能力。仅有远端慢环且无可用路径时，慢环不可用。固定功能继续 |
| Zenoh partition | 本地 Action 和安全路径继续；[peer](../terminology.md#term-peer)（对端）task 标为 unavailable |
| storage/audit error | 按数据域 fail-closed 或 degraded；不得伪造空状态 |
| Wasm/Lua timeout/trap | 终止实例，Receipt `state=FAILED`；`effect` 按证据判定 |
| 从 `ACCEPTED` 直接取消 | 未交出执行权，`effect=NONE` |
| 从 `RUNNING` 取消，尚未提交 I/O | 阻止提交，保留未提交证据，`effect=UNKNOWN` |
| 从 `RUNNING` 取消，I/O 已提交或提交点不明 | 停止新工作，等待 readback/stop evidence 并对账，`effect=UNKNOWN` |
| clock/WDT blind | 拒绝未证明时序动作；达到阈值时进入 `system_fail` |
| heap/stack/queue exhaustion | bounded failure；不得停止 Safety Path |
| experiment profile expired/revoked | 关闭模型开放网络、自动 promotion 和新实验物理动作；已提交动作按原 Receipt/evidence 对账 |

表中取消指原动作按 [Broker V1](action-broker.md#6-receipt-状态机)结算为
`state=CANCELLED`、`result=ENTELEA_E_CANCELLED`。发出取消请求不证明未提交，
也不撤销已经发生的效果。
[非幂等](../terminology.md#term-idempotency) Action 的
`effect=UNKNOWN` 时不得自动重试。

重启只能从 meta、delivery、trial 和 slot 的已验证记录恢复。Boot 进入安全态
后才能装配非安全业务步骤；记录缺失或不一致不得重置为空角色。

## 10. 内存与数据域

[存储与记忆](storage-memory.md) 中的 Working、Episodic、Semantic、
Procedural、Affect、Audit 和
[Artifact](../terminology.md#term-artifact)（可验证产物）必须分域。MCU 可以
使用最小后端，但
必须保留 consent、deletion、
[provenance](../terminology.md#term-provenance)（来源与处理链）和权限语义。
采集不等于保存，也不等于上传。原始音视频、Secret 和私钥不得默认进入
Flash、Zenoh、日志、
模型上下文或 `CoreLiteWorkingState`。

## 11. 安全与能力边界

- AI Core、App、WAMR、Lua 和 Zenoh 不得直接读取私钥、写 driver，或调用
  Safety Plane 内部接口。
- `principal` 必须由可信 host 注入；App 整数 ID 不得转换为 `principal`。
- 每个非 `OBSERVE` 动作必须经过 Broker 的
  [`capability`](../terminology.md#term-capability)、
  [`budget`](../terminology.md#term-budget)（资源额度）和当前 health 校验。
- [peer](../terminology.md#term-peer) 不得直接执行本地能力；Zenoh 只携带
  候选 task。
- Native App 必须来自 trusted build；Lua/Wasm host bridge 必须逐次复查
  capability 和 [permit](../terminology.md#term-permit)（单次执行资格）。
- Affect/Drive 和 attention metadata 不参与 output limit、trial grant、
  approval 或 e-stop。
- Experiment Profile 可以预批准 Lua/App 自动试用、实验网络和低风险 I/O；
  `PHYSICAL_PROCESS` 和 `REPLICATION` 实验则必须绑定独立
  work/[permit envelope](../terminology.md#term-permit-envelope)、区域、能量/数量和停止面。
  Profile 生效期间每个动作仍由 Broker 产生独立 Receipt，不要求
  Owner 逐次命令或批准。Profile 一旦过期或撤销，开放网络、自动 promotion
  和新物理动作立即失效。
- 生成的 Lua/App 可以调用的 host import、I/O 和网络类别由 candidate
  manifest 固定；远端模型、App self-report 或活跃 instance 不得临时扩大。

## 12. 负向测试与验收指标

负向测试至少验证：

- RAM、flash、stack、thread、queue 和 heap 在获批负载下满足约定余量；
- ISR static payload、queue overflow、时钟回退、WDT 和 e-stop 抢占 commit；
- WAMR/Lua infinite loop、trap、allocator failure、instance confusion 和
  identity spoof；
- model、Zenoh 或 storage 不可用时状态明确，Safety Path 和固定功能正常；
- 在支持相应能力的配置下，断开远端模型并填满普通请求表。核对本地
  恢复选择、已收请求、拒收原因和独立停止均不依赖远端回复。重连后
  返回旧计划，不得覆盖当前目标和承诺；
- peer 不能直接执行；slot、digest 和授权在每次调用时复核；复位可恢复
  trial、meta 和 audit；
- 模型把外部请求写成 `principal`、越过 Experiment Profile、直接 patch
  active Lua state，或把实验 grant 带入 Production Profile 时全部拒绝；
- 自动生成候选的静态检查、behavior test、资源、自动 trial、cold switch
  和 rollback failure 均有确定性结果；
- 开放实验网络不得读取 Secret/host file，profile 撤销后不得再发送模型
  请求或开始新物理动作；
- Core-Lite 的 Action、`effect` 和 cancel 语义与
  [Full profile](../terminology.md#term-full-profile)（完整计算平台 profile）
  对拍。

[AIC-3 首批验证](../hld.md#aic-3-首批平台与运行时验证)以 ESP32-S31
开发板为开发与真机验收基线，分别运行 WAMR/Wasm 与 Lua 测试 App。两者
必须实现等价行为，并共用宿主侧授权、I/O、Receipt 和
[反馈合同](sensorimotor.md#51-模块化反馈与注意力)。

验证先在 `native_sim` 核对软件语义，再在同一板卡、外设、负载和测量方法下
记录 flash、适用的 SRAM/PSRAM、heap 和 stack 峰值、冷启动、I/O 尾延迟、
超限、停止和恢复。两种运行时可以分别构建测试镜像。停止测量必须区分
VM 指令执行、宿主调用和真实输出。产品运行时按同板数据和已确认的资源与
停止约束裁决。

## 13. 未决项

1. 按 [App Manager](app-manager.md#6-平台兼容层) 实现首批 host binding；
   板级开发前核对 ESP32-S31 的具体板型、Zephyr 支持状态和工具链。
   真机阶段须落实低风险 I/O 夹具、负载、测量方法、验收阈值和明确授权。
   不得沿用 ESP32-P4 的板级配置、实测数据或阈值。
2. 产品运行时取舍、实例数、heap/PSRAM 和停止合同仍未决定；Lua 是
   App 自演化目标，但未通过 AIC-3 停止/隔离证据前不能进入产品。
3. CL-2 远端模型的端点、context、开放实验网络、取消、token/费用和
   session 资源门槛；是否支持本地小模型仍由板级证据决定。
4. 记忆持久化范围，以及真板功耗、唤醒、并发和长期验收阈值仍未决定。
5. 模型生成 Lua 自动 trial/promotion 的静态检查、行为测试、段间冷切换、
   rollback anchor 和实验 stable 资格。

## 14. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 有界计算扩展与独立停止投影 | 已获所有者批准；未实现 |
| 自发 Goal、远端模型与 Lua 自演化 | 已获所有者批准；AIC-3 基线不变，未实现 |
| 本地目标选择、普通请求容量与断连处理 | 已获所有者批准；未实现 |
| 模型替换：Core-Lite 预测与回读投影 | 已获所有者批准；未实现 |
| Core-Lite 分级、控制时钟与取消回执 | 已获所有者批准；未实现 |
| 远端模型断链时的慢环降级 | 已获所有者批准；未实现 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
