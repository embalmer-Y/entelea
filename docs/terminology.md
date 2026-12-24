# Entelea 术语表

**文档类型**　参考资料 · [文档首页](README.md) · [模块索引](lld/README.md) · [文档分类与写法](documentation.md)

<a id="entelea-术语与文档写法"></a>

遇到“能力”先看在问什么。**操作**说明软件提供什么功能，**语义绑定**
说明字段的含义，**能力知识**来自使用经验，**技能**说明怎样做，
**权限**才说明本次允许做什么。五者可以分别变化。

[操作与技能](#操作与技能) · [选择与学习](#选择与学习) · [感知与预测](#感知与预测) ·
[身份与授权](#身份与授权) · [动作与回执](#动作与回执) · [公共表示](#公共表示) ·
[运行与升级](#运行与升级) · [设计与评审用语](#设计与评审用语)

## 操作与技能

| 术语 | 含义与边界 |
| --- | --- |
| <a id="term-app"></a>**App** | 有版本、声明和生命周期的受管软件单元。可提供多项操作或发布事件。[用途标签](hld.md#capability-facets)方便浏览；包版本、运行实例与调用由 [App Manager](lld/app-manager.md) 分别管理 |
| <a id="term-manifest"></a>**manifest** | 声明版本、入口、接口、依赖、资源需求和限制。只是授权依据之一 |
| <a id="term-operation"></a>**Operation** | App 或领域适配器提供的[可调用操作](lld/app-manager.md#operations)，有版本、用途、输入输出和副作用说明。它是动作的目标之一 |
| <a id="term-app-dependency"></a>**App 依赖** | 实例或某项操作在特定条件下[需要的操作、数据或运行环境](lld/app-manager.md#app-dependencies)。可以有多个合格提供者；满足依赖不授予调用权限 |
| <a id="term-semantic-binding"></a>**语义绑定** | 把输入输出关联到具体对象、量、时间、来源及适用条件。按需核对单位、坐标和证据性质。字段同名不证明含义相同 |
| <a id="term-affordance"></a>**可供性（Affordance）** | 个体在具体条件下能借助某项操作获得什么信息或产生什么改变。例如，播放语音可以提醒附近的人。是否有效要看[实际经历](lld/storage-memory.md#7-语义记忆)，不由 App 标签或权限决定 |
| <a id="term-operation-knowledge"></a>**能力知识** | 在可比条件下使用某项操作的结果、信息价值、代价、失败模式和适用范围。见[语义记忆](lld/storage-memory.md#7-语义记忆) |
| <a id="term-skill"></a>**技能** | 为实现目的而选用、组合或调整一项或多项操作的方法。可以从示范或经历学得，按范围验证和启用 |
| <a id="term-procedural-memory"></a>**Procedural Memory** | [程序记忆](lld/storage-memory.md#8-procedural-memory)保存可复用步骤、前提、版本和证据。保存步骤不等于启用技能 |
| <a id="term-behavior-mapping"></a>**行为映射** | 按情境和触发条件提出动作的一种版本化实现。[自动化技能](lld/ai-core.md#behavior-mapping)可用它，不是快环的必经路径 |
| <a id="term-protected-system-app"></a>**受保护系统 App** | 由[独立部署策略](lld/app-manager.md#protected-system-app)限制停用与替换的受管程序。保护不赋予特权 |
| <a id="term-autonomic-maintenance"></a>**自主维持** | 持续调节设备运行必需的状态。由底层控制承担，不能依赖认知或 App 启动 |
| <a id="term-fixed-reflex"></a>**固定反射** | 指定输入直接触发的[底层局部响应](lld/safety-identity.md#fixed-control)。习得技能再快也不会自动成为固定反射 |

## 选择与学习

| 术语 | 含义与边界 |
| --- | --- |
| <a id="term-ai-core"></a>**AI Core** | [认知与编排模块](lld/ai-core.md)。个体在这里形成目标、作出选择、跟进承诺并学习，不由语言模型代行决定 |
| <a id="term-control-clock"></a>**控制时钟** | [独立保护与底层控制、快环、慢环、记忆巩固和能力发展](hld.md#control-clocks)的不同工作节奏。按职责名称引用，不表示时钟域、执行次序或执行入口 |
| <a id="term-fast-loop"></a>**Fast Loop** | [快环](lld/ai-core.md#fast-loop)，在本地时限内比较少量相关候选。可以使用经验、技能或模型，不能直接执行输出 |
| <a id="term-slow-loop"></a>**Slow Loop** | [慢环](lld/ai-core.md#慢环与降级)，有更多时间做异步检索、搜索、模拟和规划。与快环共享目标和执行入口 |
| <a id="term-cognitive-frame"></a>**`CognitiveFrame`** | 一轮选择所用的有限状态快照。引用目标、估计、反馈和记忆，不复制账本权威 |
| <a id="term-global-workspace"></a>**Global Cognitive Workspace** | 当前认知工作区，维护本轮认知帧。与运行工具的隔离文件工作区不同 |
| <a id="term-attention-item"></a>**`AttentionItem`** | 有来源、版本与时效的候选引用。落选不删除原始记录 |
| <a id="term-attention-policy"></a>**注意力策略** | 选择本轮要处理的普通输入。关键反馈、撤权和独立保护不参加竞争 |
| <a id="term-salience"></a>**salience** | 普通输入在本轮的相对关注程度，不是安全优先级 |
| <a id="term-attention-metadata"></a>**注意力元数据** | 来源、时效和关注程度等提示，可以影响排序，不影响主体、权限或安全判定 |
| <a id="term-affect"></a>**Affect/Drive** | [感受与驱力](lld/affect.md)。内部状态及其反映的需要，能促成冲动、提供学习反馈，不声称主观体验 |
| <a id="term-impulse"></a>**冲动** | 有依据、强度、方向和有效期的期望变化。[减轻负担](lld/affect.md#从需要到选择)不指定松手 |
| <a id="term-goal"></a>**Goal** | 个体想达到的状态或结果，带来源、约束和结束条件。目标不授予权限 |
| <a id="term-goal-origin"></a>**目标来源** | 例如 `SELF`、`OWNER_REQUEST`、`PEER_REQUEST`、`SCHEDULED_POLICY` 或独立事件引发的恢复目标。来源不决定优先级 |
| <a id="term-goal-epoch"></a>**目标代次** | 区分同一目标变更前后的计划及依据，不替代状态或安全版本 |
| <a id="term-self-directed-goal"></a>**自发目标** | 个体依据需要、记忆、探索机会或承诺形成的目标，与采纳的目标共用仲裁入口 |
| <a id="term-external-request"></a>**外部请求** | 人、设备或系统提出的[普通请求](lld/ai-core.md#普通请求)。正式收到、进入注意力、采纳目标与动作受理是不同事实 |
| <a id="term-commitment"></a>**承诺** | [已对外承担的约束](lld/ai-core.md#目标与承诺)。拟写同意回复不等于作出承诺，改计划也不自动解除承诺 |
| <a id="term-value-evaluation"></a>**价值评估** | 结合需要、目标和承诺[比较后果](lld/ai-core.md#比较与仲裁)，包括信息价值和代价。与预测准确性分开 |
| <a id="term-learning-feedback"></a>**学习反馈** | 依[实际结果](lld/ai-core.md#学习与适应)分项记录的奖惩与归因依据，不等于回执、预测误差或训练损失 |
| <a id="term-learning-progress"></a>**学习进展** | 可比条件下相对基线的能力变化。新奇、尝试次数和自报成功不证明进步 |
| <a id="term-generalization"></a>**泛化** | 将学到的关系或方法用于未练习过的情况。按[新情境的首次表现](hld.md#growth-tests)与获得新反馈后的适应速度分别评价 |

## 感知与预测

| 术语 | 含义与边界 |
| --- | --- |
| <a id="term-sensorimotor"></a>**Sensorimotor** | [感知与运动模块](lld/sensorimotor.md)，定义采样、估计、预测、反馈与误差的关联，不负责授权 |
| <a id="term-exteroception"></a>**外感受** | 环境、通信或交互界面提供的输入。分类不表明来源可信 |
| <a id="term-proprioception"></a>**本体感受** | 自身姿态、运动、执行器或运行状态，不证明命令达成预期 |
| <a id="term-interoception"></a>**内感受** | 身体健康与资源状态，例如温度、能量和负荷。派生感受不覆盖测量 |
| <a id="term-sensor-sample"></a>**`SensorSample`** | 一次采样或平台事件，保留来源、通道、时基、序号、质量、载荷及有效性 |
| <a id="term-observation"></a>**observation** | 根据样本得到的观测记录。保留来源和转换依据，不能凭格式认定为独立回读 |
| <a id="term-provenance"></a>**provenance** | 数据或产物的来源、处理链与版本。可追溯不等于内容正确 |
| <a id="term-quality"></a>**quality** | 采样、校准和校验对当前用途的符合程度，不是任务成功率 |
| <a id="term-confidence"></a>**confidence** | 对估计或预测可靠性的评价。没有相应校准时不能当作概率 |
| <a id="term-uncertainty"></a>**uncertainty** | 不确定性，按用途表示未知范围。未知不填零 |
| <a id="term-freshness"></a>**freshness** | 在相应时钟域和版本下对指定用途仍有效。过期不代表原记录损坏 |
| <a id="term-state-estimate"></a>**`StateEstimate`** | 由观察推得的当前状态，保留依据、适用时间和不确定性 |
| <a id="term-device-frame"></a>**`DeviceFrame`** | 设备、传感器与执行器的坐标和变换关系，与认知帧不同 |
| <a id="term-body-schema"></a>**身体模型** | 从[动作与感知的关系](lld/sensorimotor.md#body-schema)估计当前身体能做什么、动作会带来哪些变化。它与设备标定和安全限值分开 |
| <a id="term-world-model"></a>**世界模型** | 根据当前状态及适用条件预测未来状态或观察。可以由多个实现提供，不决定目标或确认效果 |
| <a id="term-jepa"></a>**JEPA** | 联合嵌入预测架构（Joint-Embedding Predictive Architecture）。从上下文预测目标特征，[表征与动作条件预测](lld/sensorimotor.md#表征与-jepa)分别验证。不是操作语义格式 |
| <a id="term-prediction"></a>**`Prediction`** | 对指定目标及时距的预期。[候选预测与提交关联预测](lld/sensorimotor.md#prediction)分开，不代替反馈 |
| <a id="term-feedback"></a>**feedback** | 数字或物理目标的真实反馈。只有符合来源、时窗与关联要求时才能支持相应确认 |
| <a id="term-prediction-error"></a>**预测误差** | [正式比较](lld/sensorimotor.md#error)中，匹配实际提交的预测与反馈之差。无匹配不计误差 |
| <a id="term-readback"></a>**readback** | [独立回读](lld/sensorimotor.md#readback)，核实目标的实际状态。旧观测、写入返回和 App 自报不能代替 |

## 身份与授权

| 术语 | 含义与边界 |
| --- | --- |
| <a id="term-owner"></a>**Owner** | 授权所有者，批准治理、实验与实施范围。提出普通请求时不享有默认优先权 |
| <a id="term-identity"></a>**identity** | 可验证的身份声明，尚不代表本次授权 |
| <a id="term-principal"></a>**`principal`** | 由可信本地上下文核实的执行主体。不能由 App、对端或模型自填 |
| <a id="term-trust-root"></a>**信任根** | 验证身份、启动链、包或证据所依赖的可信依据，不等于签名私钥 |
| <a id="term-capability"></a>**`capability`** | Broker 对具体主体、操作、资源、约束及期限核定的权限，不等于功能存在或已学会使用 |
| <a id="term-scope"></a>**`scope`** | 获准访问的目标、资源、操作、实例与时间范围 |
| <a id="term-policy"></a>**`policy`** | 决定在什么条件下可以授权的治理策略。与选择行为的策略分开 |
| <a id="term-experiment-profile"></a>**Experiment Profile** | [实验配置](hld.md#experiment)，在受控环境与时段内给定自主活动范围。生产配置（Production Profile）不继承 |
| <a id="term-permit"></a>**`permit`** | 绑定具体动作、目标、参数和时段的单次许可，不能转给其他请求 |
| <a id="term-permit-envelope"></a>**permit envelope** | 实验中独立批准的[许可范围](lld/physical-io.md#work-permit)。允许在限定条件和总额度内派生单次许可 |
| <a id="term-approval-reference"></a>**批准引用** | 可验证的独立批准记录，绑定目标、范围和参数摘要。文字“同意”不构成该引用 |
| <a id="term-budget"></a>**`budget`** | 时间、计算、输出、网络或物理额度。按[停止和清理证据](lld/action-broker.md#91-执行额度与清理)结算 |
| <a id="term-action-level"></a>**旧动作类别** | 已移除的 `level` 字段。旧类别和[执行入口](#term-target-kind)的含义不同，禁止按数值换算 |
| <a id="term-target-kind"></a>**执行入口** | [`target_kind`](lld/action-broker.md#target-kind) 表示本次操作由受管 App、平台适配器或系统管理服务中的哪一方接手。由宿主核对注册信息 |
| <a id="term-risk-class"></a>**风险分组** | `risk_class` 由策略结合目标、参数与效果评定。风险分组和执行入口都不授予权限 |
| <a id="term-work-permit"></a>**工作许可** | [`WorkPermit`](lld/physical-io.md#work-permit) 限定工作单及步骤可用的目标、产物、资源和停止条件。复制还需明确的复制授权 |
| <a id="term-safety-plane"></a>**Safety Plane** | [独立安全平面](lld/safety-identity.md)，负责信任、互锁、停止及实际输出的最终约束 |
| <a id="term-safety-path"></a>**Safety Path** | 不依赖认知、普通任务队列或网络的本地保护路径 |

## 动作与回执

| 术语 | 含义与边界 |
| --- | --- |
| <a id="term-action-intent"></a>**`ActionIntent`** | [动作意图](lld/ai-core.md#意图与预测)，先固定操作、对象、参数、版本与期限，才可对它预测 |
| <a id="term-action-candidate"></a>**`ActionCandidate`** | 仲裁时比较的动作候选，关联意图和选择依据。独立停止不参加仲裁 |
| <a id="term-plan-proposal"></a>**`PlanProposal`** | 多步计划提案，说明前提、替代、取消和过期条件。每步仍需复核 |
| <a id="term-action-lease"></a>**`ActionLease`** | [选中并复核](lld/ai-core.md#decision-checks)后的短期本地租约，绑定意图、依据和期限，不授予权限 |
| <a id="term-action-broker"></a>**Action Broker** | [受控动作的准入与调度模块](lld/action-broker.md)，简称 Broker，负责判权、预留资源及结算回执 |
| <a id="term-action"></a>**Action** | 由 Broker 受理并跟踪的一次受控动作，不等于 App 声明或普通函数调用 |
| <a id="term-action-request"></a>**动作请求 / `ActionRequest`** | 提交给 Broker 的[最小请求](lld/action-broker.md#41-动作请求的表示与校验)。只声明请求标识、执行入口、截止时间和幂等性，字段合法不证明获准 |
| <a id="term-action-envelope"></a>**动作请求封装 / `ActionEnvelope`** | 跨边界传递请求、目标与准入依据。[`schema_version`](lld/action-broker.md#target-kind) 决定整份消息的格式，`operation_version` 指定所调用的操作接口版本 |
| <a id="term-bounded-operation"></a>**持续操作** | [一次准入并派发](lld/action-broker.md#bounded-operation)后，在明确范围、时限和额度内持续执行，逐项核对并计量，整项共用一份回执 |
| <a id="term-submission-point"></a>**提交点** | 请求越过执行边界、可能产生外部效果的点。受理和进入调度都不证明已经提交 |
| <a id="term-receipt"></a>**Receipt / `ActionReceipt`** | Broker 为已受理动作维护的[受控动作回执](lld/action-broker.md#6-receipt-状态机) |
| <a id="term-receipt-state"></a>**`state`** | 回执的生命周期状态。`PENDING` 和 `UNKNOWN` 均不是状态 |
| <a id="term-receipt-result"></a>**`result`** | 动作当前结果码。查询接口成功不表示被查询动作成功 |
| <a id="term-receipt-effect"></a>**`effect`** | 记录的外部效果：`NONE`、`CONFIRMED` 或 `UNKNOWN`。运行中取消固定记 `UNKNOWN`，不能据此推断已执行或可重试 |
| <a id="term-pending"></a>**`PENDING`** | 已有非终态回执，动作尚未终结。不能据此断言已经交给执行后端 |
| <a id="term-terminal-state"></a>**终态** | `SUCCEEDED`、`FAILED` 或 `CANCELLED`。不可回退或改写，迟到证据可追加 |
| <a id="term-cancelled"></a>**`CANCELLED`** | 原动作已按取消结算。效果按[迁移前态](lld/action-broker.md#121-aic-1-取消迁移的宿主用例)判断，取消不撤销已有影响 |
| <a id="term-source"></a>**回执 `source_id`** | [负责该回执的逻辑 Broker 编号](lld/action-broker.md#receipt-source)。在执行设备内唯一，受理后固定。编号不授予写入权 |
| <a id="term-idempotency"></a>**幂等 / idempotency key** | 重复执行同一逻辑操作不额外增加效果。键须绑定主体、目标、参数和代次等依据。声明不能替代实现，未知效果的非幂等动作不自动重放 |
| <a id="term-receipt-ledger"></a>**回执账本** | Broker 保存权威回执、迁移顺序和终态的记录 |
| <a id="term-journal"></a>**journal** | 顺序追加、支持恢复的日志机制，介质不决定领域事实 |
| <a id="term-evidence"></a>**证据** | 能核对来源、时基、请求和校验状态的观察或执行记录 |
| <a id="term-audit"></a>**审计** | 授权、拒绝、停止和结算等关键事件记录，不代替回执 |
| <a id="term-telemetry"></a>**遥测** | 可采样和合并的监控数据，不承担关键证据或终态交付 |
| <a id="term-transport-ack"></a>**传输确认（ACK）** | 传输端的接收或处理确认，不代表本地采纳、授权、执行或效果 |

## 公共表示

| 术语 | 含义与边界 |
| --- | --- |
| <a id="term-common"></a>**Common** | [公共基础合同](lld/common.md)，定义共享表示，不拥有领域状态机 |
| <a id="term-result-code"></a>**结果码** | [`entelea_result_t`](lld/common.md#3-公共结果码) 的逻辑编码。超时或 I/O 错误不证明未发送 |
| <a id="term-api"></a>**API** | 调用接口，定义参数、结果、失败行为和使用条件 |
| <a id="term-schema"></a>**schema** | 数据结构合同，说明字段、类型、范围、编码和版本。能解析字段不证明已理解其用途 |
| <a id="term-serialization"></a>**序列化** | 在逻辑对象和字节序列之间按版本转换，不改变语义 |
| <a id="term-canonical-bytes"></a>**规范字节** | 按指定版本生成的唯一字节表示，供签名或摘要核验 |
| <a id="term-c-abi"></a>**C ABI** | C 二进制接口，包括布局、调用约定和链接边界，不等于线协议 |
| <a id="term-wire-protocol"></a>**线协议** | 进程或设备之间的显式字节合同，不能直接复制 C 结构体 |
| <a id="term-identifier"></a>**标识** | 在明确范围与寿命内关联对象，不能代替身份凭据 |
| <a id="term-revision"></a>**revision** | 同一对象的内容或配置版本号 |
| <a id="term-generation"></a>**generation** | 实例或资源绑定的代际，区分同槽新旧实例 |
| <a id="term-epoch"></a>**epoch** | 时基、许可、会话或恢复周期的代次，不跨域直接比较 |
| <a id="term-sequence"></a>**sequence** | 有序流内的顺序号，不能代替内容版本 |
| <a id="term-clock-domain"></a>**时钟域** | 有明确单位、起点、来源和重启语义的计时范围。标识相同还须核实时基可信 |
| <a id="term-instant"></a>**时点** | [指定时钟域内的刻度](lld/common.md#51-最小时间表示合同)。刻度可为零，全零的含义由具体字段定义 |
| <a id="term-deadline"></a>**截止时间** | 允许受理、等待或执行的时间边界。未知时间不能冒充没有截止时间 |
| <a id="term-digest"></a>**摘要** | 算法标识、长度和摘要字节。比较时还须核对规范字节定义 |
| <a id="term-opaque-bytes"></a>**不透明字节** | 只按长度和校验规则处理，不按路径、结构或本机字节序重解释 |
| <a id="term-unknown-value"></a>**未知值** | 当前合同无法识别或不支持的编码，与回执效果 `UNKNOWN` 不同 |
| <a id="term-fail-closed"></a>**fail-closed** | 不确定时明确拒绝、停止或收窄范围，不能默许成功 |
| <a id="term-borrowed-input"></a>**只读借用** | 只在当前同步调用期间使用，返回后不保留 |
| <a id="term-caller-provided-output"></a>**调用方提供输出区** | 调用方提供容量，接口说明长度单位、写入范围和失败时是否保持原值 |
| <a id="term-owned-transfer"></a>**所有权转移** | 成功时所有权转给接收方，失败路径与释放责任另定 |
| <a id="term-retained-reference"></a>**保留引用** | 返回后继续持有，须有明确的释放或确认消费边界 |

## 运行与升级

| 术语 | 含义与边界 |
| --- | --- |
| <a id="term-plane"></a>**平面** | 按职责划分认知、控制、系统服务、平台、独立安全，不等于五个进程 |
| <a id="term-semantic-owner"></a>**语义所有者** | 唯一定义某项事实、合法取值及变更规则的模块，见[合同归属](hld.md#41-合同归属) |
| <a id="term-system-service"></a>**系统服务** | 管理运行实例、存储、交付及可观测性等共享职能。[通信协议收发](lld/communication.md)由受管 App 提供 |
| <a id="term-domain-capability"></a>**领域能力** | 例如分析触觉、构建程序或操作夹爪的能力。使用时按具体操作判权 |
| <a id="term-platform-adapter"></a>**平台适配器** | 把进程、设备和操作系统的实际行为映射到领域接口，不重新定义状态机 |
| <a id="term-adapter"></a>**Adapter** | 只实现已声明操作的受限适配器，不提供任意命令执行权 |
| <a id="term-executor"></a>**执行器（软件）** | 接手获准任务并收集结果，不决定授权或确认物理效果 |
| <a id="term-gateway"></a>**网关** | 在外部边界校验、转换、提交并收集证据的受控入口 |
| <a id="term-host"></a>**宿主** | 可信执行环境，绑定实例、进程通道和资源 |
| <a id="term-ipc"></a>**IPC** | 进程间通信。本机身份绑定不能由对端网络消息代替 |
| <a id="term-peer"></a>**对端** | 参与通信的其他设备或系统。对端身份不是本地执行主体 |
| <a id="term-artifact"></a>**Artifact** | 来源与内容可核对的产物。能定位不表示可以部署 |
| <a id="term-model-adapter"></a>**模型适配器** | 按计算用途管理模型调用、资源、状态和结果，不替个体选目标 |
| <a id="term-model-capability"></a>**模型能力** | 已验证的计算范围和所需输入，不能替代 Broker 权限 |
| <a id="term-model-role"></a>**计算角色** | 可单独验证的[计算用途](lld/ai-core.md#计算角色)，与模型实例可以多对多 |
| <a id="term-model-transform"></a>**模型数据变换** | 版本化的输入处理、归一化和输出映射 |
| <a id="term-model-state"></a>**模型内部状态** | 属于模型实例的历史或缓存，不能作为真实观察或无条件跨版本复用 |
| <a id="term-shadow-evaluation"></a>**影子评估** | [隔离状态与预算](lld/ai-core.md#结果与隔离)比较候选，不参与正式决策、学习和执行 |
| <a id="term-compatibility-set"></a>**兼容集合** | [整组验证、启用和回滚](lld/update-delivery.md#model-upgrade)的程序或权重、处理配置、接口与设备适用范围 |

<a id="文档写法"></a>
## 设计与评审用语

- <a id="term-hld"></a>**HLD**（高层设计）说明目标、职责、取舍及总进度。
  <a id="term-lld"></a>**LLD**（低层设计）说明所属模块的行为、失败与验收。
  具体规则写在负责它的文档，其他地方用链接和例子。
- <a id="term-aic"></a>**AIC**（Architecture Increment）指按独立合同和评审
  组织的实施批次，不表示接口版本或产品版本。
- **跨模块集成设计**说明一次工作怎样在多个参与方之间交接，规则以对应模块的合同为准。
- **测试方案**给出复现条件与预期结果。是否通过须查看对应环境的验证记录。

文档的类型标记、内容归属和维护方法见[文档分类与 Wiki 维护](documentation.md)。
