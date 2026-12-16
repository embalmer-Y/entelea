# 低层设计（LLD）：Factory 数字候选与受控制造编排

> 本文遵循[术语与文档写作规范](../terminology.md)。
> Factory 是面向软件、EDA/CAD、构建、验证和受控工作单的
> [domain capability](../terminology.md#term-domain-capability)（领域能力），
> 不是独立运行时、系统服务或统包权限。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实；
> [API](../terminology.md#term-api)（应用编程接口）、字段和枚举值保留
> 稳定英文写法。

## 1. 责任、范围与权威

Factory 是 [Full profile](../terminology.md#term-full-profile)（完整计算
平台能力集合）的 [AI Core](../terminology.md#term-ai-core)（认知与编排模块）
通过受控 App
[Operation](../terminology.md#term-operation)（可调用操作）与平台内建
[Adapter](../terminology.md#term-adapter)（受限执行映射）组合实现的设计
能力。它不是独立系统服务、运行时或可整体授予的权限。本文的组件和
`FactoryJob` 只描述工作流、操作提供者与证据，不创建第二套执行或授权面。
软件/固件、EDA、CAD、BOM、仿真、构建、测试与制造说明必须严格区分：

- **数字候选**：源码、固件、Gerber、机械模型、BOM、测试和
  [provenance](../terminology.md#term-provenance)（来源与处理链）；
- **已验证产物**：[Artifact](../terminology.md#term-artifact)（可验证产物）
  由独立验证器运行验证，并绑定输出
  [digest](../terminology.md#term-digest)（摘要）；
- **已授权物理工作**：[动作类别](../terminology.md#term-action-level)为
  `PHYSICAL_PROCESS`（物理工艺）或 `REPLICATION`（复制），还须具备
  [permit](../terminology.md#term-permit)（单次执行资格）、安全区域和真实停止面。

Factory 可以提出和生成候选，但不得持有生产
[trust root](../terminology.md#term-trust-root)（可信根）或签名私钥，不得
修改 stable 规则，不得绕过
[Action Broker](../terminology.md#term-action-broker)（受控动作准入器）或
设备 [Safety Plane](../terminology.md#term-safety-plane)（独立安全平面）
直连 workcell。
在 [Experiment Profile](../terminology.md#term-experiment-profile) 中，
Update/Delivery 可以按预批准验证策略自动试用/晋升模型生成的实验 Lua/App；
决定仍由独立交付策略和验证结果做出，Factory 只生成候选。
数字验证成功不表示制造、物理安全、产品验收或复制已经获批。

## 2. 控制环与工作流

Factory 主要由 [Slow Loop](../terminology.md#term-slow-loop)（慢环）异步
编排：

```text
active goal (self or adopted request) -> design/planning -> isolated tools
                -> simulation/build/test -> evidence graph
                -> digital candidate -> authorization/evidence gate
                -> optional workcell action
```

[Fast Loop](../terminology.md#term-fast-loop)（快环）只发布短、确定性的
健康、预算和安全状态，不在真机周期内运行无界 Agent 任务。
[Global Cognitive Workspace](../terminology.md#term-global-workspace)（全局
认知工作区）和
[attention metadata](../terminology.md#term-attention-metadata)（注意力元数据）
可以帮助选择工具和恢复阶段，但不能把 candidate 变成 approved。
[Affect/Drive](../terminology.md#term-affect)（有界感受与驱力）可以促使
AI Core 考虑开发目标，在 Factory 内不得改变签名、permit、授权或数量上限。

任务由 AI Core 已选择的目标驱动。这个目标可以是设备自发形成的，
也可以来自[外部请求](../terminology.md#term-external-request)，但须先由
[AI Core 采纳](ai-core.md#43-goal-形成冲突与外部请求)。
仅凭尚未采纳的请求或语言模型生成的方案不能启动编程任务。设备可以为
学习目标请求生成 Lua App 候选，是否有用仍须按独立验证结果判断。
`SELF`、`OWNER_REQUEST` 和 `PEER_REQUEST` 只作为 goal origin，不决定
审批优先级。Owner 不是候选内容或测试通过结果的生成者，Owner/治理只
批准实验或生产边界。

## 3. 组件

| 组件 | 责任 |
| --- | --- |
| `JobPlanner` | requirement/constraint 到结构化阶段计划 |
| `Workspace` | 不共享审批器或私钥的隔离工作区 |
| `ProgrammingAdapter` | DeepSeek harness 的有限上下文、读取和候选生成；可被 Zephyr 通过受控远端调用 |
| `BuildAdapter` | 编译器、CMake、Ninja、Zephyr 和测试 |
| `EDAAdapter` | KiCad ERC/DRC、Gerber、drill 和 BOM |
| `CADAdapter` | FreeCAD/OpenSCAD export、simulation 和 diff |
| `VerificationRunner` | [Owner](../terminology.md#term-owner)（授权所有者）冻结的独立验收器与产物比较 |
| `ArtifactGraph` | input、product、builder、test 和 attestation 关系 |
| `BudgetGuard` | token、CPU、memory、time、output、egress 和 tool [budget](../terminology.md#term-budget) |
| `PromotionProposal` | 只形成签名、trial 或部署的候选 [`ActionRequest`](../terminology.md#term-action-request) |
| `WorkcellBrokerAdapter` | `PHYSICAL_PROCESS` 与 `REPLICATION` 的 work permit；不得直接控制 endpoint |

以上名称是逻辑职责，不表示实现为独立进程或独立服务。每个组件只能通过
已注册端口提供 Operation；部署和物理动作仍必须进入 Action Broker。

## 4. FactoryJob 类型

```text
FactoryJob
  job_id, parent_goal_id, goal_origin, requester
  target_profile, requirement_digest
  architecture_constraints, safety_constraints
  allowed_tools, tool_versions
  workspace_id, data_class, egress_policy
  execution_profile, budgets: cpu/time/memory/token/output/energy/qty
  output_contract, verification_plan
  approval_level, permit_ref, lineage_parent
  state, cancellation_epoch
```

每个 step：

```text
FactoryStep
  step_id, kind, tool_id/version
  command_spec_digest, input_digests
  output_digests, exit/result
  verifier_id/result, evidence_refs
  resource_usage, start/end, effect, retry_class
```

`FactoryJob.state` 是 Factory 工作流状态，不是 `ActionReceipt.state`。
`requester` 只记录请求来源，不能由模型、Artifact 或 peer 自报字段直接
升格为 [`principal`](../terminology.md#term-principal)（可信执行主体）。
这里的 [peer](../terminology.md#term-peer) 是连接到本设备的其他受控设备或
系统，其自报身份不等于本机 `principal`。
`FactoryStep.effect` 只投影与该步骤绑定的 Receipt `effect`；没有关联
Receipt 时不得伪造效果结论。`evidence_refs` 只能引用可追溯、带时基和校验
状态的 [evidence](../terminology.md#term-evidence)；evidence 不直接修改
Receipt 终态或授予 `principal`。
`FactoryStep.exit`、tool `result` 和 verifier `result` 是各自工具域结果，
不是 Receipt 的 `result`；受控动作仍须由 Action Broker 记录公共
`entelea_result_t`。

Job/Step 不得携带 Owner 私钥、model credential 或 workcell global token。
模型输出只提供参数候选；Adapter 和独立验证器生成真实结构化结果。

## 5. 数字生产状态机

```text
SUBMITTED -> PLANNED -> TOOL_RUNNING -> GENERATED
          -> VERIFYING -> VERIFIED_CANDIDATE
                        -> DELIVERY_PROPOSED
                        -> REJECTED / CANCELLED / FAILED
```

`FactoryJob` 的 `SUBMITTED` 至 `VERIFIED_CANDIDATE` 是数字工作流状态。
`GENERATED` 不等于 verified；`VERIFIED_CANDIDATE` 不等于 promoted 或
installed。trial/stable 的资格由
[更新/交付](update-delivery.md)拥有；Receipt 只记录提交、执行和已知效果
证据，不能代替交付资格。

物理工序使用独立的领域状态机：

```text
PHYSICAL_PROPOSED -> PERMIT_CHECK -> APPROVED_WORK
                  -> RUNNING -> SUCCEEDED/FAILED/CANCELLED/STOPPED
                  -> STOPPED
```

Factory 不得自行跨越数字工作流、交付工作流和物理工作流。物理工作流
中的 `SUCCEEDED`、`FAILED` 等值不自动等同于
[`ActionReceiptV1.state`](action-broker.md#4-公共与扩展数据类型)，即使
二者使用相同英文名称，也必须通过稳定关联字段解释。

所有受控动作的外部效果只能写在 `ActionReceiptV1.effect`：
`NONE`、`CONFIRMED` 或 `UNKNOWN`。`UNKNOWN` 是
[Receipt `effect`](../terminology.md#term-receipt-effect)，不是独立的
Job、Step 或 Receipt `state`。

## 6. 编程引擎与 Workspace

Factory 的编程后端保留 Owner 已选择的 DeepSeek harness，具体版本、模型、
API、隔离方式和外发边界仍须在实现批次固定。首个候选生成流程只允许读取
已授权 Workspace 输入，并通过受控接口提交候选产物；它不得获得任意宿主
shell 或直接编辑宿主文件的权限。运行时目标、包格式和验证要求由相应模块
设计规定。

Zephyr 不运行完整编程工具链；它可以通过 ModelAdapter/Communication 向
隔离 ProgrammingAdapter 提交有限源码、运行时/host API、行为合同和当前
App 版本，换取 Lua/App candidate。候选返回 Zephyr 后先进入独立
candidate/Artifact，不得直接修改 active Lua state。实验 App 的测试、
Resource/host call 限制和自动 rollback 由本设备的 Update/App/Safety 合同
执行，不由远端模型宣称。

Workspace 不得共享验证器目录、stable Artifact、trust root、生产 signer、
workcell config、仓库外 credential 或其他 Secret。harness 升级、model/API
pin、session、cancel 和 recovery 必须版本化。执行成功不证明隔离成功，也
不自动批准 egress。

## 7. 数字工具域

| 域 | 工具接口与产物 |
| --- | --- |
| 软件/固件 | compiler/CMake/Ninja/Zephyr/test、SBOM、binary |
| App 产物 | 运行时载荷、manifest、包摘要 |
| EDA | schematic/PCB、ERC/DRC、Gerber、drill、BOM |
| CAD | mechanical model、DFM、mesh/drawing、assembly checks |
| Simulation | scenario、version、inputs、pass/fail、uncertainty |
| Evidence | SLSA/in-toto 候选、CycloneDX SBOM/HBOM/ML-BOM |
| Manufacturing | 只输出 WorkOrder proposal，不调用端点 |

ERC、DRC、build 和 test 必须由与生成器隔离的验证器运行，并将结果绑定到
输出 digest。Agent 自述“tests pass”不能替代验证器结果或测试 Receipt。

## 8. Artifact Graph

```text
input requirements
  -> tool/version/command digest
  -> workspace snapshot
  -> output digest
  -> test/verifier result
  -> builder/signer separation
  -> delivery or work permit
```

Node 至少包含 kind、digest、target profile、
[schema](../terminology.md#term-schema)、size、parent、toolchain、license、
attestation 和 approval state。digest 必须包含算法、长度和 canonical bytes
语义；只使用路径或“摘要”名称不足以关联产物。

Graph mismatch、未知 builder、重名产物或输入不完整时必须阻止 candidate
晋升。provenance 只证明来源，不证明产物安全或已经获得部署授权。

### 8.1 生成器与验证链升级

DeepSeek harness 仍为已选编程后端；可替换点是其受限会话/工具/候选接口，
不是授权改选
供应商或扩大 Workspace。引擎版本、数据外发、费用与取消局限分别冻结。

后续模型、控制器和训练导出器候选同样进入 Artifact Graph。数据快照、
处理器、训练/转换配置、代码/权重摘要、目标设备映射、评估器与评估集
版本必须关联；生成器不能改验收器、留出集或通过阈值。
可复现性要声明算法随机性和平台容差，不能把不同机器的数值差异隐藏。

生成、构建、验证、签名、发布与物理工单继续分权。模型评分、仿真成功、
生成器自报和 provenance 不能相互替代；验证报告保留失败/未运行项，
不得只输出成功摘要。训练、模型下载、外发和实物试用须分别授权，
不因 Job 已获批准就默认包含所有阶段。

Experiment Profile 中，AI Core 可以因自发目标启动低风险 App evolution job，
并在独立验证通过、profile 仍有效时请求自动 trial/promotion。开放实验
网络只扩大可连接的经过受控路由的端点；输入数据类别、输出摘要、
token/费用和候选传输仍记录。`PHYSICAL_PROCESS` 和 `REPLICATION` 只能使用
已激活的实验 work/permit envelope，不得自行创建区域、能量或复制上限。

验收包括替换后端返回无效候选、评估器/数据污染、产物摘要错配、旧验证
报告复用、远端取消不明及失败 evidence 丢失。预算/超时/恢复沿用 Step
合同；不能通过重开 session 自动重放未知非幂等工作。

参考 [in-toto](https://www.usenix.org/conference/usenixsecurity19/presentation/torres-arias)
与 [SLSA 1.2 provenance](https://slsa.dev/spec/v1.2/provenance)：借鉴产物、
步骤和来源绑定，不声称已有相应等级合规或部署批准。

## 9. 时序、预算与预测

Slow Loop Job 必须异步执行并可暂停。每一步必须有 CPU、memory、time、
output、tool、network、token 和 Artifact 上限。预测的预期复杂度、时间和
风险只用于调度，不得缩短独立验证。

- Fast Loop 或 attention metadata 不得抢占 Safety Plane，也不得让未经验证的
  变更直接发布。
- [budget](../terminology.md#term-budget)（资源额度）耗尽时必须停止新
  Step；现存 child/tool 按取消策略终止。
- token/cost 失败不得把可能已发出的请求标为
  `ENTELEA_E_NOT_SENT`；只有独立未发送 evidence 才允许该结果码。
- 预测/仿真误差与真实 DRC/编译/测试结果分开记录。
- 背景 Job 不得耗尽设备 Safety、[Receipt ledger](../terminology.md#term-receipt-ledger)
  或本地 fixed App 所需资源。

## 10. 失败、取消与恢复

`FactoryJob` 和 `FactoryStep` 记录工作流状态。每个受控动作由 Broker 按
[回执状态机](action-broker.md#6-receipt-状态机)在关联的 `ActionReceiptV1`
中分别记录 `state`、`result` 和 `effect`。

- Tool 创建失败：Step 记 `FAILED`。已进入 `RUNNING` 且因创建失败终结的
  动作记 `state=FAILED`。保留 input/output snapshot；只有独立证据证明没有副作用
  时才写 `effect=NONE`。
- Tool timeout 后进程或外发可能已经发生：Receipt 的
  `state=FAILED`、`result=ENTELEA_E_TIMEOUT`、`effect=UNKNOWN`；先停止
  进程并对账，不得仅凭 timeout 推导未提交。
- Build、DRC、ERC 或 test 失败：数字候选记 `REJECTED`，不得自动修正验收器
  或改变验收标准。
- 部分 Artifact 或 Graph mismatch：不得导入 Artifact Store。可以删除
  Workspace 临时数据，但必须记录 Job failure。
- command/permit 尚未提交：按取消结算时，只有原回执仍处于 `ACCEPTED`
  才记 `effect=NONE`。已进入 `RUNNING` 则记 `effect=UNKNOWN`，即使工具
  尚未收到命令。不得用 Job 或 Step 的状态推断回执前态。
- write、upload 或 workcell submit 后收到取消请求：停止新提交并对账，
  不得承诺回滚。原动作从 `RUNNING` 取消时仍记 `effect=UNKNOWN`。
- Factory crash 只从已持久化 Job、Step、Artifact 和 Receipt 恢复；无法确认
  的运行不得自动重复。
- workcell 的 `effect=UNKNOWN` 时，禁止自动重放非幂等 burn 或 assembly。

## 11. 安全与能力边界

- Factory Workspace 必须与 Action Broker、Safety Plane 和
  [identity](../terminology.md#term-identity)（身份声明）实现分离。
- Agent/SDK 不得读取生产私钥、签名根、采购 credential 或 workcell token。
- 文件、命令、网络、model、EDA、CAD 和 physical 都是独立
  [`capability`](../terminology.md#term-capability)，不得因 Factory 功能存在
  而整体继承。
- candidate 输出必须先进入 Artifact/Evidence Store，不得直接写 stable 或
  active slot。
- [peer](../terminology.md#term-peer) 可以请求或交换产物，但目标设备必须
  自行验签、审计，并通过本地 Action Broker 判权。
- Affect/Drive 和 attention metadata 不得写 `verification_plan`、
  `approval_level`、permit 或 quantity。
- 复制或产线能力不得进入默认 `allowed_tools`。

## 12. 负向测试

- 仅凭普通消息已送达、进入注意力或模型已拟好方案就启动编程任务；
- harness/Tool 试图读取私钥、外部 credential、验证器、stable Artifact 或
  workcell token；
- 命令摘要与实际 argv、tool version、input 或 output 不一致；
- harness 自报 test pass、DRC pass、signed、deployed 或 approved；
- Artifact digest mismatch、path substitution、SBOM/HBOM 与产物不一致；
- builder 产物替换 signer/verifier，或 reproducible build 在受控输入下漂移；
- token、time 或 output budget 耗尽后进程继续执行；cancel 后子进程或上传
 仍存活；
- 数字 candidate 被直接标为 stable；Factory Job 绕过 Broker 访问物理端点；
- Affect/Drive、attention metadata 或 peer 修改 permit、数量、energy 或
  approval level；
- [非幂等](../terminology.md#term-idempotency) build 外发或 physical action
  在 `effect=UNKNOWN` 后自动重放。

## 13. 验收指标

- candidate 的每个关键输出都可以由 Graph 中的 input、tool、version 和
  result 重建；
- SDK/Agent 访问生产 key、credential、workcell endpoint 的负测通过率 100%。
- build/DRC/ERC/test 接收只来自独立 verifier，Agent 自述结果采用率为 0。
- cancel、timeout 或 `effect=UNKNOWN` 后自动重试非幂等数字/物理动作次数为 0。
- token、CPU、memory、output、egress 和 Workspace quota 可实测且达到 hard
  stop。
- Factory 的所有部署和物理入口均经过 Action Broker，旁路数量为 0。

## 14. 未决项

1. DeepSeek model/API 生产 pin、Workspace 隔离、域工具桥、预算/恢复产品矩阵。
2. EDA/CAD 首批工具、版本、headless API 和许可/数据管理。
3. Artifact Graph/Evidence schema、后端、SBOM/HBOM/ML-BOM 签名。
4. reproducibility 定义：允许的时间/host/编译器/并发漂移。
5. signing/deployment separation、独立 verifier 与 Owner acceptance UX。
6. `PHYSICAL_PROCESS` 和 `REPLICATION` 的 permit、数字/物理工单关系、数量/能量/材料/费用上限。

## 15. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 生成器与模型候选验证链 | 已获所有者批准；未实现 |
| 自发 Goal 驱动的 Lua/App 候选生成与实验边界 | 已获所有者批准；未实现 |
| 编程任务的目标采纳条件 | 已获所有者批准；未实现 |
| 物理动作类别与工序取消时的回执 | 已获所有者批准；未实现 |
| 章节编号 | 已获所有者批准；运行语义未改变 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
