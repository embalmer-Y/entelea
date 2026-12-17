# Entelea 系统高层设计（HLD）

> **总体架构已获所有者批准，设备运行系统尚未实现。**
> 公共结果码与最小时间表示已获批准，
> [动作请求的表示与校验](lld/action-broker.md#41-动作请求的表示与校验)待所有者评审。
> [开发进度](#总开发进度)区分设计、实现与验证。

## 1. 我们要做出怎样的设备

Entelea 是一个能持续生活在同一身体和环境中的自主设备个体。换一次模型、
重启一个程序或结束一轮对话，不应让它忘记正在做的事和已经答应的事。
我们希望它能在没有人下令时发现自身需要，用实际经历学会新的做法。

用[纸杯的两次旅程](../README.md#cup-demo)检验这个目标。第一次，夹爪不适后，
它才找地方暂放杯子。第二次，它还没起步就知道先检查支撑条件。即使托盘被移走、
分析工具换了名字，它也能利用过去的经验，而不照搬上次的动作。

- **自主选择。** 人、其他设备和系统的[普通请求](terminology.md#term-external-request)
  都是输入。设备可以接受、协商、延期或拒绝。软件不预设它亲近或排斥人类，
  不用服从换奖励。已经作出的[承诺](terminology.md#term-commitment)要跟进，
  改变计划不等于解除承诺。独立治理指令与普通请求走不同路径。
- **感受与动机。** [感受与驱力](terminology.md#term-affect)在决定前产生
  [冲动](terminology.md#term-impulse)，说明希望改变的处境；在行动后提供奖惩线索。
  不适能促成恢复目标，长期无聊促使它找事做，能力提升本身也能吸引它继续练习。
  感受描述可检验的软件状态，不假定主观体验。
- **扩展能力。** 接入一种工具或感官后，个体可以观察、练习、比较结果，
  逐渐掌握其用法。不要求为每个外设写一套行为规则或训练一个完整模型。

## 2. 一次选择怎样成为经验

```text
身体和环境的观测 ─→ 当前状态与不确定性 ─┐
自身需要、请求和承诺 ─→ 目标与取舍依据 ──┼─→ 提出可行的下一步
可用操作、已有技能和相似经历 ─────────────┘           │
                                  按需预测各候选的后果
                                                  ↓
          更新状态 ← 真实反馈 ← 受控执行 ← 选择与复核
              │                    │
              └─→ 关联前提、动作、后果和干预 → 下次决策
```

[AI Core](terminology.md#term-ai-core) 负责形成目标和选择行为。每轮只把有用的
观测、目标和记忆引用放进[当前工作区](terminology.md#term-global-workspace)。
正式收到的请求即使本轮落选也保留处置记录。关键控制反馈、停止和动作终态
不排队等注意力选中。

**先看有哪些选择。** 能用的操作随设备、程序和权限改变。每个候选说明对象、
操作和参数，形成[动作意图](terminology.md#term-action-intent)。先观察、等待、
改变计划或暂不行动都可以是合理选择。若需[世界模型](terminology.md#term-world-model)
预测，先固定意图，再从同一起点分别推演。操作要求的预测缺失时不执行该操作。

**再比较利弊。** 预测回答“可能发生什么”，不是“应当追求什么”。即使准确
预测了电流会上升，持续高负担仍是代价。设备可以把杯子暂放，先恢复再继续，
但不能因夹爪轻松了就认定杯子完好或承诺已兑现。

**用实际结果改进。** 在允许保留的[经历](lld/storage-memory.md#61-可学习经历与导出)
里，关联行动前的关键条件、实际命令、结果、干预和无法判断的部分。预测误差
用来改进预测；对目标、身体和承诺的实际影响用来改进选择。未执行的猜想不计
实际奖惩。检索旧经历就能改变计划，不必每轮训练模型。

<a id="control-clocks"></a>
### 快慢环怎样协作

同一个决策过程按可用时间和所需信息分工。下列[控制时钟](terminology.md#term-control-clock)
可以并行，不规定线程数、模型数或统一频率。

| 情况 | 谁处理 | 纸杯案例 |
| --- | --- | --- |
| 认知系统失效时仍须工作 | [独立保护与底层控制](lld/safety-identity.md#fixed-control) | 维持必要状态，按已验证的条件局部纠偏或停止 |
| 眼前变化需要及时回应 | [快环](terminology.md#term-fast-loop) | 利用近期触觉和可用操作，提议补充观察 |
| 需要更多证据或多步比较 | [慢环](terminology.md#term-slow-loop) | 托盘不在，查阅相似经历、比较路线 |
| 已有可复用经历 | 记忆巩固 | 提取“松手前谁在承重”这一适用条件 |
| 现有方法不足 | 能力发展 | 试验新的估计方法，验证是否确实更早发现滑动 |

快环和慢环共享目标、选择依据和执行入口。快环可以用学到的策略、已验证的
技能或简单算法，不要求先命中人工规则。慢环也可以只靠本地检索与规划。
大语言模型（LLM）可解释语言、提出软件或抽象任务方案，具身行为无需等它返回。

## 3. 怎样学会使用新的 App

**系统按 [App](terminology.md#term-app) 管理软件，个体按[操作](terminology.md#term-operation)
选择行动，按数据和事件的含义理解输入。** 同一个夹爪 App 能发布压力数据、查询温度、
调整开度。接到压力样本和决定调整开度是两件事。

反过来，想提醒实验人员检查夹爪，播报语音、显示提示和发消息都可以考虑。
“通信”“音频”等标签方便人浏览，一个 App 可以有多个标签。个体找办法时，
先看想了解或改变什么，不先选定一类 App。

<a id="capability-facets"></a>
### 从哪些维度找能力

| 维度 | 要弄清什么 | 例子 |
| --- | --- | --- |
| 基本作用 | 观察、转换、预测、改变、传递、保存等，可兼有 | 拍照并存档，既观察也保存 |
| 信息模态 | 输入和输出分别如何表示、怎样处理 | 从触觉阵列的时间序列估计滑动迹象，输出一个分数 |
| 对象与属性 | 观察谁的什么量，或想改变什么状态 | 左夹爪的接触压力和电机电流是不同的量 |
| 时间与交互 | 已到达的数据流或事件，还是要发起查询、单次或持续操作？何时能得到结果？ | 压力持续上报，滑动分析按需调用，搬运途中可以报告进度 |
| 条件与效果 | 需要哪些前提，有何代价和副作用，怎样核实结果 | 播放语音需要可用的扬声器；播放结束不能证明对方听见了 |

这些维度用于检索和比较，不是全局枚举或五组必填字段。提供方说明
[接口和已知限制](lld/app-manager.md#operations)，宿主核对[语义绑定](lld/app-manager.md#bindings)。
个体从可比经历中学习，在什么条件下能借助一项操作获得什么信息或产生什么改变，
也就是它在当时的[可供性](terminology.md#term-affordance)。同样的 `score` 字段
可以表示信号质量，也可以表示滑动迹象。含义不明时，先查证再用。

**模型各取所需。** [感知与运动](lld/sensorimotor.md#inputs)按数据含义和模态选择处理方法。
[快环](lld/ai-core.md#fast-loop)只比较已筛出的操作、参数和相关经历，不等语言模型读说明。
[慢环](lld/ai-core.md#慢环与降级)还可以从目标倒推缺哪些输入，跨 App 组合步骤。
例如，要报告杯子有没有滑动，找到发送消息的操作还不够，得先取得判断滑动的依据。

**读与写有不同的学习信号。** 调节夹爪后看物体和身体怎样变化。调用只读
观察员不一定改变杯子，要比较有无该结果时的判断质量、延迟和成本。调用前
不能偷看这次返回值；返回时还要核对当前是否仍在握同一个物体。

### 模型的取舍

先用短时统计和相似经历作对照，再试小型时序模型。把操作和参数作为输入，
用[同一个评价器](lld/ai-core.md#fast-loop)比较当前的备选方案。增加一个
已知用途的新实现，只需验证它是否适用，不必为它增设一个输出类别。

在触觉等高维输入上，优先试验
[联合嵌入预测架构（JEPA）](terminology.md#term-jepa)学习状态特征。加上动作
条件后可另验后果预测。估计当前接触、预测未来状态、生成参数和评价备选操作
是不同任务；模型可以共享，能力要分别验证。内部特征不作为公共接口或实测值。

对象与属性的区分参考 [SOSA/SSN](https://www.w3.org/TR/vocab-ssn/)，
交互方式参考 [ROS 2](https://docs.ros.org/en/rolling/ROS-Framework/Interfaces-Topics-Services-Actions.html)。
[多字段工具检索](https://aclanthology.org/2026.emnlp-main.2212/)可用于设计检索对照，
不要求快环在线改写查询。

模型选型依据：[触觉表征研究](https://arxiv.org/abs/2609.24385)、
[动作条件预测](https://arxiv.org/abs/2506.09985)、
[可变动作集合](https://proceedings.mlr.press/v119/jain20b.html)和
[主动测量](https://arxiv.org/abs/2303.08271)。这些研究分别支持局部试验，
没有证明任意新操作能直接使用。取舍看[对照实验](#验证路线)，不按模型名验收。

## 4. 总架构

[五个平面](terminology.md#term-plane)划分责任：认知提出并选择行为，控制负责
准入和回执，系统服务管理共享资源，平台提供执行环境和设备事实，独立安全
平面约束真实输出。它们不要求五个进程。[Common](terminology.md#term-common)
只提供结果码、时间和数据表示等基础合同。模块入口见[低层设计索引](lld/README.md)。

[通信 App](lld/communication.md) 和夹爪 App 一样，提供操作、发布事件。
协议可以换，宿主仍负责核验消息、保留投递关联并约束网络出口。
下图以 Linux 为例。实线表示动作申请与执行，虚线表示信息流。Broker 准入的
设备输出仍须交给安全网关复核。粗线是独立保护路径，互锁与停止无需等待 AI Core 或 App。

```mermaid
---
config:
  layout: dagre
  flowchart: { nodeSpacing: 24, rankSpacing: 45, padding: 8 }
---
flowchart TB
    subgraph cognition["认知平面 · 快环与慢环"]
        sense["感知与运动<br/>估计与预测"]
        affect["感受与驱力"]
        core["AI Core<br/>目标与承诺<br/>选择与学习"]
        sense -. 身体状态 .-> affect
        affect -. 冲动 .-> core
        sense -. 状态与反馈 .-> core
    end
    subgraph services["系统服务平面"]
        info["存储与记忆<br/>更新与交付<br/>可观测性"]
        manager["App Manager<br/>操作与实例"]
    end
    subgraph control["控制平面"]
        broker["Action Broker<br/>准入与调度"]
    end
    subgraph safety["独立安全平面"]
        guard["互锁与独立停止"] ==> gate["安全网关<br/>提交前复核"]
    end
    subgraph platform["平台平面"]
        app["受管 App<br/>通信、夹爪等<br/>Linux 隔离进程"]
        net["受控网络接口"]
        io["设备驱动与采集"]
    end

    info <-.->|按许可存取经历| core
    core -->|动作请求| broker
    broker -. 可用操作与回执 .-> core
    broker -->|派发调用| manager
    manager --> app
    app -->|"宿主另行申请<br/>外发或设备输出"| broker
    broker -->|外发获准| net
    net <-.->|消息| peer(["人和其他设备"])
    net -. 受控接收 .-> app
    app -. 宿主核验的请求 .-> core
    app -. 观测与事件 .-> sense
    broker -->|设备输出请求| safety
    gate -->|复核通过| io
    io -->|实际输出| world(["身体与环境"])
    world -. 观测与独立回读 .-> io
    io -. 样本与提交记录 .-> sense
    sense -. 回读证据 .-> broker
    world == 指定输入 ==> guard

    style cognition stroke:#4784bf,stroke-width:2px
    style services stroke:#32988c,stroke-width:2px
    style control stroke:#956cc9,stroke-width:2px
    style safety stroke:#c86a46,stroke-width:2px
    style platform stroke:#78869f,stroke-width:2px
```

### 4.1 合同归属

设备要[把纸杯放到托盘上](../README.md#action-trace)。驱动报告命令已写入，
**这就能确认杯子放稳了吗？** 还不能。

[平台适配器](terminology.md#term-platform-adapter)记录实际提交给驱动的命令。
[Sensorimotor](terminology.md#term-sensorimotor)（感知与运动模块）核对
本次放置后的[独立回读](terminology.md#term-readback)，看托盘是否已经承重、
杯子姿态是否稳定。上一次放杯的读数即使符合要求，也不能证明这一次放稳了。

[Action Broker](terminology.md#term-action-broker) 负责受理和调度动作，按
[回执状态机](lld/action-broker.md#6-receipt-状态机)记录结果。只有本次操作成功，
且独立证据符合要求，Broker 才能在[受控动作回执](terminology.md#term-receipt)
（Receipt）中把这次放置的[效果](terminology.md#term-receipt-effect)（`effect`）
记为 `CONFIRMED`（已确认）。

命令是否提交、回读是否有效、回执记录了什么效果，是三项不同的**运行事实**。
模块之间的**合同**规定每项事实表示什么、允许哪些取值、在什么条件下可以变更。
对每项事实，只有一个模块能制定这些规则。它就是这项事实的
[语义所有者](terminology.md#term-semantic-owner)。

其他模块可以保存、校验和使用这项事实，也可以转换格式，但不得改变原意或另定规则。
例如，宿主按[通信合同](lld/communication.md#接收顺序)判断消息是否重复。
通信 App 转发动作回执时只能转述 Broker 的记录。

| 要判断什么 | 谁定规则 | 其他模块如何配合 |
| --- | --- | --- |
| 动作请求要写什么？回执何时能更新？ | **Action Broker** 定义[动作请求](terminology.md#term-action-request)（`ActionRequest`），规定回执的状态（`state`）如何变化、各状态允许记录哪些效果。 | Common 只提供结果码，平台只返回执行证据。通信只能转发回执，可观测性只能记录和查询回执。 |
| 这次操作以谁的身份执行？ | **安全与身份** 规定如何核实[身份](terminology.md#term-identity)、确认[可信执行主体](terminology.md#term-principal)（`principal`），并管理[信任根](terminology.md#term-trust-root)和[安全版本](terminology.md#term-revision)。 | Broker 依据已核实的主体和安全版本判权。AI Core、App 或[对端](terminology.md#term-peer)自报的 ID 不得直接用作 `principal`。 |
| 这次允许做什么？最多能用多少资源？ | **Action Broker** 在[声明](terminology.md#term-manifest)、本次申请、策略和设备[权限](terminology.md#term-capability)共同允许的范围内授权，并核定[资源预算](terminology.md#term-budget)。 | 平台报告实际资源限制。App 和交付服务只能声明需求，声明本身不授予权限。 |
| App 提供哪些操作？实例和调用处于什么状态？ | **App Manager** 管理 App 声明和[可调用操作](terminology.md#term-operation)（Operation），规定实例和调用从开始到结束的状态变化。 | 交付服务确认版本资格，Broker 判断是否允许调用。运行时适配器报告状态并提供证据。 |
| 哪些读数能用来确认这次动作的效果？ | **Sensorimotor** 定义[传感样本](terminology.md#term-sensor-sample)、[状态估计](terminology.md#term-state-estimate)和[预测](terminology.md#term-prediction)，规定如何将独立回读与实际提交的动作对应起来。 | [Safety Plane](terminology.md#term-safety-plane)（独立安全平面）提供实际输出状态。可观测性记录证据，Broker 按回执状态机和适用证据记录效果。 |
| 设备感受到什么，想改变什么？ | **[Affect/Drive](terminology.md#term-affect)** 维护内部感受、驱力和[冲动](terminology.md#term-impulse)（期望发生的变化）。它只发布范围受限的状态快照，不提交动作。 | 模型不得直接写入感受。AI Core 权衡冲动，决定是否行动。 |
| 要不要接下这个普通请求？接下来做什么？ | **[AI Core](terminology.md#term-ai-core)**（认知与编排模块）决定如何处理请求，确定目标和行为，跟进已对外作出的[承诺](terminology.md#term-commitment)。 | 宿主记录投递，模型提供候选方案，记忆服务保存获准的经历。三者都不得替设备采纳目标。 |
| 这个软件包可以试用或转为稳定版吗？ | **更新/交付服务** 管理候选包（`candidate`），判定版本是否具备试用（`trial`）或稳定版（`stable`）资格。 | Factory 只生成候选，存储服务保存数据。App Manager 不得自行认定软件包已通过验证。 |
| 怎样查到一条回执背后的事件和证据？ | **可观测性** 规定如何记录[审计事件](terminology.md#term-audit)（Audit）和[证据](terminology.md#term-evidence)（Evidence），以及如何关联原回执。 | 回执以 Broker 的[账本](terminology.md#term-receipt-ledger)为准。存储服务保存和恢复[日志](terminology.md#term-journal)等记录，不得改写回执终态。通信只能向远端转述已有记录。 |
| 收到的任务或回执是重复消息吗？ | **可信宿主** 按[通信合同](lld/communication.md#消息与信任)核对签名、来源和序号，识别重放。 | 通信 App 适配协议。Zenoh 或路由器的[传输确认](terminology.md#term-transport-ack)（ACK）不授予本地权限，也不能改变本机 Broker 记录的动作状态。 |
| 资源占用多少？隔离是否生效？ | **各平台适配器** 报告操作系统（含实时系统）、虚拟机和进程的实际资源与隔离情况，不得实现业务状态机。 | 上层服务通过公共接口读取平台证据，按各自的合同解释这些证据。 |

[Factory](lld/factory.md) 只能通过受控工具和领域操作生成候选产物。
[Physical I/O](lld/physical-io.md)（具身 I/O）只规定受控输入输出、制造工作单元
（workcell）和复制过程的规则。两者都不得接管 Action Broker、Safety Plane、
更新/交付服务或 App Manager 的职责。

<a id="modular-upgrade"></a>
### 4.2 模块化实现与升级边界

一个滑动观察员可以换成另一段程序，估计器也可以从统计方法换成模型。
调用方关心的是结果表示什么、在什么条件下可用、失败时怎样处理，不需要
知道实现语言、模型维度或进程布局。

- 输入方给出真实来源和数据含义，使用方说明所需输入及其有效条件。
  形状相同不证明单位、坐标、相对或绝对目标相同。无法验证的转换不使用。
- [交付服务](lld/update-delivery.md#model-upgrade)按完整的
  [兼容集合](terminology.md#term-compatibility-set)验证程序或权重、输入处理、
  归一化、输出映射以及设备和校准范围。候选隔离评估，试用和正式启用分别判定。
  只有旧版本仍合格且数据可恢复时才能回滚，否则进入受限恢复。
- 换版或撤权后，[复核每一步](lld/ai-core.md#decision-checks)实际依赖的依据。
  旧结果影响过选择，相关未提交步骤就需重评；无关功能照常运行。已经提交
  或可能提交的请求保留记录并对账，不能用新版本重做一遍。

## 5. 从选择到执行

以需要设备输出的调用为例：

```text
意图 → AI Core 选择 → Broker 准入和调度 → 受管 App 或平台服务
                                              ↓ 设备输出单独申请
回执 ← 关联实际提交与独立回读 ← 驱动 ← 安全网关最终复核
独立停止与互锁 ──────────────────────→ 安全输出
```

普通 App 没有直接硬件写入权。宿主用真实实例身份为子请求重新申请，父操作
有资格不代表子操作有资格。同样，调用通信 App 不授予[数据外发许可](lld/communication.md#多模态数据与外发)。
受理不等于完成，取消不撤销已有影响。缺乏有效
证据时保留未知，不自动重放效果未知的非幂等动作。回执终结与执行资源释放
分别处理。字段、迁移和恢复只由 [Broker 合同](lld/action-broker.md)定义。

<a id="action-classes"></a>
### 动作类别

[请求类别](lld/action-broker.md#41-动作请求的表示与校验)按要管理的对象划分：
`OBSERVE` 观察、`WORKSPACE` 隔离工作区计算、`MANAGED_SYSTEM` 受管软件变更、
`DEVICE_IO` 设备输入输出、`PHYSICAL_PROCESS` 物理工艺、`REPLICATION` 复制。
这些类别管理执行，不从[能力描述](#capability-facets)的作用标签推导。
同一操作不会因为提案来自快环或慢环而换类别。策略另按目标、参数和预期效果
判断[风险分组](terminology.md#term-risk-class)。类别和风险分组都不授予权限。

<a id="experiment"></a>
### 实验与生产

[实验配置](terminology.md#term-experiment-profile)由独立治理方批准。个体可以在
指定设备、区域、时段与预算内自主使用工作区、试用候选和操作获准的外设，
无需人逐次下令。采集、保存、训练、外发分别看许可。个体不能扩大自身权限、
改写准入或保护机制、直接覆盖运行中的宿主、驱动或固件。

撤销、过期、环境不再匹配或独立停止失效时，停止依赖该授权的新提交，
在途动作按原合同停止、清理或对账。

生产环境不继承实验授权、数据或版本资格。制造和复制在生产中需另行批准
具体工作单，在实验中也需有[物理许可](lld/physical-io.md#work-permit)和独立停止面。
数字验证不能代替硬件验收。新设备有独立身份，不复制私钥。

## 6. 部署与扩展

- **先在 [Linux](lld/linux.md) 上运行一个完整个体。** App 采用受管隔离进程，
  通过私有本地通道交互。语言随任务选，不在宿主内另建专用脚本或字节码运行时。
  [Windows](lld/windows.md) 后续用自己的隔离机制实现相同的行为合同。
- **外设只需实现设备接口。** 控制器可以独立采集、调节和保护设备，不要求
  它运行第二个个体。接入新硬件时核对真实通道、标定、输出和独立回读。
- **工具按需组合。** 编辑、构建、测试和查看诊断就能组成一次软件开发任务。
  产物与其他来源的候选走同一条验证和交付路径。设计工具、跨设备协作和
  受控物理扩展只在需要时接入，不是启动本地认知的前提。

## 验证路线

先证明观察、选择和实际反馈能连起来，再比较学习带来的增益。下表是验证问题，
不要求按编号创建模块。具体阈值在目标设备和工况明确后、正式比较前确定。

| 要证明什么 | 对照和失败判据 |
| --- | --- |
| 能否独立运行 | 断开网络和 LLM，已掌握的本地技能仍可提案。停掉认知和 App，独立保护仍可用 |
| 能否正确执行 | 先在宿主检查请求与回执，再用隔离进程和假后端验证准入、取消、满载及重启对账。获准后用真实夹具验证拒绝无输出、独立回读和停止 |
| 是否学会使用工具 | [留出整个 App](lld/ai-core.md#验收)，检验同义替换、同字段异义和跨 App 组合。比较始终调用、从不调用和按需调用的收益与成本 |
| 换通信 App 会怎样 | [重投和断线对账](lld/communication.md#验收)不重复登记，不丢已收请求或承诺。未经许可不得外发，传输确认不能证明目标达成 |
| 预测是否有用 | 留出整段经历、物体和工况。在相同误报约束下比较提前量、漏报、延迟和内存。变换动作仍分不清已知不同的后果，不能用于该选择 |
| 行为是否改善 | 移走托盘、加入外部协助、断开观测。分别检查目标、承诺和身体结果。[痛觉对照](lld/affect.md#pain-evaluation)看实际受损与正常活动，不看信号是否消失 |

<a id="27-首批实施接续"></a>
## 评审与实施

1. 编码前，由所有者确认一个小批次的范围、接口、失败行为、验收用例和不做的事。
2. 按[开发布局](development-layout.md)、[代码规范](coding-style.md)和[术语表](terminology.md)
   实现并验证。记录成功、失败、受阻和未执行项。离线结果不计作真机或产品验收。
3. 提交完整差异和验证证据，按反馈修订。未经所有者明确批准，不标记完成、
   不合入、不进入下一批。真实硬件、外发和付费服务另需明确授权。

<a id="28-总开发进度"></a>
## 总开发进度

| 范围 | 当前事实 |
| --- | --- |
| 架构主线与关联低层设计 | 本版设计（含[能力分类](#capability-facets)、[通信分工](lld/communication.md)、总图及相应合同修订）已获所有者批准；未实现、未实测 |
| 当前公共控制合同（[Architecture Increment](terminology.md#term-aic) 1，AIC-1） | 进行中。[Common](lld/common.md#11-开发进度) 结果码与时点表示已获所有者批准。[动作请求](lld/action-broker.md#14-开发进度)通过 UCRT64 宿主测试，覆盖六个类别的两种幂等声明。请求表示与校验待所有者评审。回执状态合同尚未实现 |
| 认知、感知、App 与实际 I/O | 未实现。优先验证本地闭环、能力迁移与学习对照，不将模型选型或真机性能视为已确认 |
| 其他平台、协作与物理扩展 | 未实现。按具体需求单独评审 |

每批同步更新受影响的低层设计（LLD）进度和本表。历史测试结果不计入新验收。
