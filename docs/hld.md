# Entelea 系统高层设计（HLD）

**文档类型**　高层设计（HLD） · [文档首页](README.md) · [模块索引](lld/README.md) · [总开发进度](#总开发进度)

这里说明设备要具备哪些能力、为什么这样划分职责，以及如何验证一次选择
产生的实际效果。查具体行为时，从[合同归属](#41-合同归属)进入负责模块。
跨模块协作可沿[宿主任务的交接与回收](integration/task-lifecycle.md)、
[只读实例的查找](integration/app-discovery.md)或[调用的准入与受理](integration/broker-admission.md)阅读。

[运行主线](#2-一次选择怎样成为经验) · [总架构图](#architecture) ·
[何时向 Broker 申请](#action-classes) · [部署与扩展](#6-部署与扩展) ·
[验证路线](#验证路线) · [评审与实施](#27-首批实施接续)

> 既有总体架构已获所有者批准，设备运行系统尚未实现。
> 各项修订的评审结论及实际验证范围见[总开发进度](#总开发进度)。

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
- **持续成长。** 即使没人布置任务，个体也能从偶然发现和他人的示范中
  找到值得练习的事。遇到陌生情况，尝试[迁移所学](terminology.md#term-generalization)，
  也能发现旧办法何时不适用。学会新本领后，还要检查以前会的事是否退步。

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

<a id="development-loop"></a>
### 从第一次尝试到自己找到下一件事

第一次启动时，设备已有感官、基础操作和保护机制。它可以还不知道怎样搬杯子。
下面用积木和纸杯说明一种可能的成长经历，不把这个顺序编成课程。

1. **认识身体。** 夹爪动了，积木也动了。对比自己没动、别人移动托盘以及
   自己碰到积木时的变化，逐渐弄清[哪些变化受自己控制](lld/sensorimotor.md#body-schema)。
2. **主动练习。** 它想再让积木移动一次。起初只看能否重现，后来想把积木
   移到不同位置。它根据进展、代价和疑问[选择下一次尝试](lld/ai-core.md#practice)。
3. **向别人学。** 人用手托住杯底。设备没有手掌，可以试着借托盘得到类似
   的支撑。要[分清示范与代劳](lld/ai-core.md#demonstration)，撤去帮助后再看自己会了什么。
4. **找出可复用的关系。** 比较不同颜色、位置和承重结果，找出何时能借助
   别的物体支撑手里的东西。再用[反例](lld/storage-memory.md#从个例中找出关系)
   检查自己是否只记住了托盘的样子。
5. **把本领用在新地方。** 会移动积木，又认识了支撑关系，它可能想到用
   积木支起一块小板。新本领让过去做不到的事值得重试，失败也会暴露新的疑问。

改变下一次选择可以只靠检索经历。多次有效的做法可以提炼成[技能](lld/ai-core.md#behavior-mapping)。
现有办法仍不足时，个体还能[组合已有工具](lld/ai-core.md#例比较两种滑动判断)改进模型、算法或 App。
长期改动需独立验证、按范围启用并[复查旧能力](lld/update-delivery.md#retention)。
成长不要求每次都训练模型或改写程序，也不增加执行权限。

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

<a id="app-composition"></a>
### App 也可以使用其他 App

设备选择在本机朗读维护提醒。播报 App 可以先调用离线语音合成 App，
再把音频交给播放 App。AI Core 负责选择怎样提醒人，播报 App 负责完成
已选的朗读操作。扬声器不可用时，改发私人消息涉及新的接收方和数据去向，
要把选择交还个体。

通常声明[需要什么操作或数据](lld/app-manager.md#app-dependencies)，不写死软件名。
离线合成不可用，只影响需要合成的功能，已有录音仍可播放。App Manager
核对依赖和实际提供者，宿主为[每次子调用](lld/app-manager.md#app-calls)向
Broker 另行申请。依赖关系本身不授予调用、外发或访问设备的权限。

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

<a id="architecture"></a>
## 4. 总架构

[五个平面](terminology.md#term-plane)划分责任：认知提出并选择行为，控制负责
准入和回执，系统服务管理共享资源，平台提供执行环境和设备事实，独立安全
平面约束真实输出。它们不要求五个进程。[Common](terminology.md#term-common)
只提供结果码、时间和数据表示等基础合同。模块入口见[低层设计索引](lld/README.md)。

[通信 App](lld/communication.md) 和夹爪 App 一样，提供操作、发布事件。
协议可以换，宿主仍负责核验消息、保留投递关联并约束网络出口。
图中的受管 App 代表多个实例。跨 App 调用经宿主回到 Broker，获准后再派发。
下图以 Linux 为例，展示主要路径。实线表示申请、授权与执行，虚线表示信息流，
粗线表示独立保护。箭头表示职责之间的关系，不授予 App 直连权限。

[![Entelea 五个平面的调用、信息与独立保护路径](architecture.svg)](architecture.svg)

[放大查看矢量图](architecture.svg) · [何时向 Broker 申请](#action-classes) · [谁负责确认结果](#41-合同归属)

以夹爪调用为例，宿主为设备输出另行申请。安全网关在提交前复核实际命令，
互锁和独立停止无需等待 AI Core 或 App。宿主核验 App 返回的结果，
App Manager 记录调用状态。Broker 结合提交记录与独立回读结算设备输出的回执。
通信 App 同样要为外发取得许可，[可信出口](lld/communication.md#network-channel)
逐条核验并报告实际用量。

<details>
<summary>展开同一组关系的 Mermaid 图源</summary>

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
        core["AI Core<br/>目标与承诺、选择与学习"]
        sense -. 身体状态 .-> affect
        affect -. 冲动 .-> core
        sense -. 状态与反馈 .-> core
    end
    subgraph services["系统服务平面"]
        memory["存储与记忆<br/>经历与索引"]
        delivery["更新与交付<br/>版本资格与切换"]
        audit["可观测性<br/>审计与证据关联"]
        manager["App Manager<br/>操作、实例与依赖"]
    end
    subgraph control["控制平面"]
        broker["Action Broker<br/>准入、预算、调度与回执<br/>调用受管 App<br/>使用平台资源<br/>管理实例与版本"]
    end
    subgraph safety["独立安全平面"]
        guard["独立保护<br/>必要调节、互锁与停止"] == 干预或停止 ==> gate["安全网关<br/>提交前复核命令与许可"]
    end
    subgraph platform["平台平面"]
        app["受管 App<br/>通信、夹爪等隔离进程"]
        net["可信网络出口<br/>逐条核验与计量"]
        io["设备驱动与采集<br/>提交记录与测量"]
    end

    memory <-.->|按许可存取经历| core
    core -->|动作请求| broker
    broker -. 可见操作与回执 .-> core
    broker -->|派发调用或管理实例| manager
    manager -. 目录与调用结果 .-> broker
    broker -->|核准的版本变更| delivery
    broker -. 审计与回执引用 .-> audit
    manager -->|派发| app
    app -. 操作结果 .-> manager
    app -->|宿主另行申请子调用、外发或输出| broker
    broker -->|单次外发或通道授权| net
    net -. 提交与用量 .-> broker
    app -->|经本地端点发送| net
    net <-.->|获准的消息| peer(["人和其他设备"])
    net -. 按许可交付 .-> app
    app -. 宿主核验的请求 .-> core
    app -. 宿主核验的观测与事件 .-> sense
    broker -->|经适配器转换的命令| gate
    gate -->|复核通过| io
    io -. 提交与停止证据 .-> broker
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

</details>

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
| App 提供哪些操作？依赖谁？实例和调用处于什么状态？ | **App Manager** 管理声明、[可调用操作](terminology.md#term-operation)（Operation）和[依赖关系](terminology.md#term-app-dependency)，规定实例和调用从开始到结束的状态变化。 | 交付服务确认版本资格，Broker 判断是否允许调用。运行时适配器报告状态并提供证据。 |
| 哪些读数能用来确认这次动作的效果？ | **Sensorimotor** 定义[传感样本](terminology.md#term-sensor-sample)、[状态估计](terminology.md#term-state-estimate)和[预测](terminology.md#term-prediction)，规定如何将独立回读与实际提交的动作对应起来。 | [Safety Plane](terminology.md#term-safety-plane)（独立安全平面）提供实际输出状态。可观测性记录证据，Broker 按回执状态机和适用证据记录效果。 |
| 设备感受到什么，想改变什么？ | **[Affect/Drive](terminology.md#term-affect)** 维护内部感受、驱力和[冲动](terminology.md#term-impulse)（期望发生的变化）。它只发布范围受限的状态快照，不提交动作。 | 模型不得直接写入感受。AI Core 权衡冲动，决定是否行动。 |
| 要不要接下这个普通请求？接下来做什么？ | **[AI Core](terminology.md#term-ai-core)**（认知与编排模块）决定如何处理请求，确定目标和行为，跟进已对外作出的[承诺](terminology.md#term-commitment)。 | 宿主记录投递，模型提供候选方案，记忆服务保存获准的经历。三者都不得替设备采纳目标。 |
| 这个软件包可以试用或转为稳定版吗？ | **[更新/交付服务](lld/update-delivery.md#资格绑定)** 管理候选包（`candidate`），判定版本是否具备试用（`trial`）或稳定版（`stable`）资格。 | [构建工具](lld/app-manager.md#在隔离工作区使用工具)生成候选包，存储服务保存[产物和来源](lld/storage-memory.md#5-产物与模型)。构建工具和 App Manager 都不能自行认定软件包已通过验证。 |
| 怎样查到一条回执背后的事件和证据？ | **可观测性** 规定如何记录[审计事件](terminology.md#term-audit)（Audit）和[证据](terminology.md#term-evidence)（Evidence），以及如何关联原回执。 | 回执以 Broker 的[账本](terminology.md#term-receipt-ledger)为准。存储服务保存和恢复[日志](terminology.md#term-journal)等记录，不得改写回执终态。通信只能向远端转述已有记录。 |
| 收到的任务或回执是重复消息吗？ | **可信宿主** 按[通信合同](lld/communication.md#消息与信任)核对签名、来源和序号，识别重放。 | 通信 App 适配协议。Zenoh 或路由器的[传输确认](terminology.md#term-transport-ack)（ACK）不授予本地权限，也不能改变本机 Broker 记录的动作状态。 |
| 资源占用多少？隔离是否生效？ | **各平台适配器** 报告操作系统（含实时系统）、虚拟机和进程的实际资源与隔离情况，不得实现业务状态机。 | 上层服务通过公共接口读取平台证据，按各自的合同解释这些证据。 |

例如，设备用设计工具画出了新夹爪的图纸。即使图纸通过验证，也没有因此获得
制造许可。制造工作单元（workcell）加工夹爪时，仍须按[具身 I/O 的规则](lld/physical-io.md#work-permit)
核对物理许可，经过 Action Broker 准入和 Safety Plane 的输出复核。

<a id="modular-upgrade"></a>
### 4.2 模块化实现与升级边界

项目自有代码按[职责命名](coding-style.md#versioning)，不以版本后缀区分实现。
例如 Broker 内部使用一种 `ActionRequest` 和一种 `ActionReceipt`。
跨进程消息、持久记录和可独立升级的操作接口分别声明兼容规则。
解码时先核对格式版本，调用时再核对[操作版本与真实入口](lld/action-broker.md#target-kind)。
无法保证语义一致时拒绝转换。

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
<a id="动作类别"></a>
### 什么时候要向 Broker 申请

先看本次工作会不会启动一项独立操作。再按[实际执行入口](lld/action-broker.md#target-kind)
确定谁接手。快慢环、系统定时任务和 App 发起同一操作时遵守相同规则。

| 路径 | 例子 | 谁负责 |
| --- | --- | --- |
| 内部处理 | 估计状态、更新感受、[按许可保存经历](lld/storage-memory.md#internal-access)、追加账本 | 所属模块在已有职责和额度内检查读写条件，报告失败，无需逐次建立动作回执 |
| 调用受管 App | 请求观察员分析滑动、调用 CAD 工具 | `APP_OPERATION`，Broker 准入，App Manager 派发给指定实例 |
| 使用平台资源 | 在隔离工作区执行编译、开通遥测流、提交设备命令 | `PLATFORM_OPERATION`，受限适配器执行，真实输出仍过安全网关 |
| 系统管理 | 停用 App、试用新模型、切换正式版本 | `SYSTEM_OPERATION`，相应管理服务复核资格并执行 |
| 独立保护 | 必要维持、互锁、急停 | [独立安全路径](lld/safety-identity.md#fixed-control)直接响应，不等 Broker |

一个请求只对应一个入口。一次操作可以使用多种资源，涉及多个独立操作时，
宿主为每次子调用另行申请。调用观察员与停用观察员走不同入口。观察是用途，
隔离工作区是执行环境。风险、资源权限和特殊许可分别核对，不能从入口、
[能力标签](#capability-facets)或模型描述推导。

Broker 准入不要求人逐次确认。已有授权覆盖的操作可以按策略自动受理。
需要独立批准时，Broker 核对批准依据，不能代替批准方作决定。

**为什么不设 `NETWORK_IO` 入口。** 同一条连接可以传递温度，也可以下达任务。
网络是被访问的资源。调用通信 App 和获准向外发布数据要分别判断。
对一次有界的温度发布，Broker 核定来源、接收范围、时限和总额度。
[可信出口](lld/communication.md#network-channel)逐条检查，传输分片和保活
不创建新动作。改发原始图像或下达任务要重新申请。撤权阻止新提交，
已提交的部分继续对账。

**为什么不沿用 `PHYSICAL_PROCESS` 入口。** 给自己加装传感器会用到设计工具、
制造设备和版本管理服务。每一步都有明确的执行入口。
[工作单](lld/physical-io.md#work-permit)串联产物和实际作业。制造、复制的
许可随受约束的步骤核对，不能通过拆成普通设备写入来规避。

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

<a id="growth-baseline"></a>
<a id="当前设计的完整性评估"></a>
## 设计覆盖评估（2026-12-18 快照）

前两列保留 2026-12-18 修订前的 24 项评估，第三列链接到相应的设计或验收。
这份快照保留当时的评价。“较完整”只说设计覆盖程度，
实际实现和验证见[总开发进度](#总开发进度)。

| 能力 | 修订前的设计覆盖情况 | 核对入口 |
| --- | --- | --- |
| 多模态感知 | 🟢 较完整 | [异构数据](lld/sensorimotor.md#inputs) |
| 本体感受与内部状态 | 🟢 较完整 | [本体感受](terminology.md#term-proprioception)与[内感受](terminology.md#term-interoception) |
| 感受、冲动、奖惩 | 🟢 较完整 | [从需要到选择](lld/affect.md#从需要到选择) |
| 自主目标与行为选择 | 🟢 较完整 | [目标与承诺](lld/ai-core.md#目标与承诺) |
| 独立保护与固定反射 | 🟢 较完整 | [固定功能](lld/safety-identity.md#fixed-control) |
| 行为执行与实际反馈 | 🟢 较完整 | [从操作到输出](lld/physical-io.md#从操作到输出) |
| 情景记忆与经验记录 | 🟢 较完整 | [可学习经历](lld/storage-memory.md#61-可学习经历与导出) |
| App 能力描述与发现 | 🟢 较完整 | [操作声明](lld/app-manager.md#operations) |
| 候选验证与版本回滚 | 🟢 较完整 | [更新与交付](lld/update-delivery.md) |
| App 相互调用与依赖 | 🟡 待完善 | [依赖解析](lld/app-manager.md#app-dependencies)与[逐层判权](lld/action-broker.md#delegated-calls) |
| 世界模型学习 | 🟡 待完善 | [表征与动作条件预测](lld/sensorimotor.md#表征与-jepa) |
| 动作参数学习 | 🟡 待完善 | [提出与比较参数](lld/ai-core.md#behavior-mapping) |
| 技能提取与组合 | 🟡 待完善 | [技能形成](lld/ai-core.md#behavior-mapping)与[程序记忆](lld/storage-memory.md#8-procedural-memory) |
| 多步行为的因果归因 | 🟡 待完善 | [哪一步值得保留](lld/ai-core.md#credit) |
| 软件与模型自主改进 | 🟡 待完善 | [比较两种滑动判断](lld/ai-core.md#例比较两种滑动判断) |
| 初始状态与学习冷启动 | 🔴 缺少明确机制 | [首次练习](lld/ai-core.md#practice) |
| 身体模型自主建立 | 🔴 缺少明确机制 | [认识自己的身体](lld/sensorimotor.md#body-schema) |
| 自主探索与学习内容选择 | 🔴 缺少明确机制 | [探索动机](lld/affect.md#探索)与[选练习](lld/ai-core.md#practice) |
| 概念形成与抽象 | 🔴 缺少明确机制 | [从个例中找出关系](lld/storage-memory.md#从个例中找出关系) |
| 模仿与社会学习 | 🔴 缺少明确机制 | [从示范中学习](lld/ai-core.md#demonstration) |
| 个体能力评估 | 🔴 缺少明确机制 | [怎样知道自己会什么](lld/storage-memory.md#competence) |
| 持续学习与抗遗忘 | 🔴 缺少明确机制 | [复测旧技能](lld/update-delivery.md#retention) |
| 跨领域泛化能力验证 | 🔴 缺少系统性验收 | [成长与泛化对照](#growth-tests) |
| 新能力产生新的探索机会 | 🔴 缺少明确机制 | [从新本领找下一件事](#development-loop) |

## 验证路线

先证明观察、选择和实际反馈能连起来，再比较学习带来的增益。下表是验证问题，
不要求按编号创建模块。具体阈值在目标设备和工况明确后、正式比较前确定。

| 要证明什么 | 对照和失败判据 |
| --- | --- |
| 能否独立运行 | 断开网络和 LLM，已掌握的本地技能仍可提案。停掉认知和 App，独立保护仍可用 |
| 能否正确执行 | 先在宿主检查请求与回执，再用隔离进程和假后端验证准入、取消、满载及重启对账。获准后用真实夹具验证拒绝无输出、独立回读和停止 |
| 操作边界是否清楚 | 对照内部记忆写入、调用 App、开通数据流与一次独立发送。检查回执数量、撤权后新提交次数及[无工作许可时的拒绝](lld/physical-io.md#验收) |
| 是否学会使用工具 | [留出整个 App](lld/ai-core.md#验收)，检验同义替换、同字段异义和跨 App 组合。比较始终调用、从不调用和按需调用的收益与成本 |
| App 能否相互调用 | [替换或移除依赖](lld/app-manager.md#验收)，检查局部降级、循环等待、并发预算、越权和撤销。调用失败不能掩盖已发生的子动作 |
| 换通信 App 会怎样 | [重投和断线对账](lld/communication.md#验收)不重复登记，不丢已收请求或承诺。未经许可不得外发，传输确认不能证明目标达成 |
| 预测是否有用 | 留出整段经历、物体和工况。在相同误报约束下比较提前量、漏报、延迟和内存。变换动作仍分不清已知不同的后果，不能用于该选择 |
| 行为是否改善 | 移走托盘、加入外部协助、断开观测。分别检查目标、承诺和身体结果。[痛觉对照](lld/affect.md#pain-evaluation)看实际受损与正常活动，不看信号是否消失 |

<a id="growth-tests"></a>
### 怎样分辨是学会了，还是程序原本就会

若程序一开始就会在搬杯前找托盘，移走托盘后它也可能找到替代位置。
要证明个体从经验中学到了什么，先在后果随动作变化的闭环仿真里比较四组。
各组从相同的基础操作和空的个人经历起步，不预装解题步骤，断开网络和 LLM。
保持初始场景、保护、可用工具、任务机会和练习预算可比。

| 组别 | 本轮允许怎样改变后续行为 | 相邻组比较什么 |
| --- | --- | --- |
| A | 保留当前状态估计，不跨次学习 | 基础控制和预置能力本身能做到什么 |
| B | 增加对以往经历的检索 | 记住具体经历有多少帮助 |
| C | 再允许提炼知识、验证并启用技能 | 换一个情况还能否利用原来的经验 |
| D | 在 C 的基础上自主选择练习内容和顺序 | 相同预算下，自己选练习能否学得更好 |

前三组接受同一组练习机会。另设无人布置任务的自由探索场景，观察能否从
偶然结果提出目标、重现效果、放弃无用噪声，并在掌握新方法后主动尝试新问题。

- **首次迁移与重新学习分开测。** 按完整经历留出物体、布局、参数范围、传感器、
  夹爪、工具和目标，先分别改变，再测试未见的组合。测试前不让训练、记忆检索
  或换名的 App 泄漏试题。先记没有新反馈时的表现。再用单独的样本练习，
  在同类但未见的场景中复测，记录达到同一水平需要多少次尝试。
- **既看复用，也看误用。** 从搬杯换到用积木支起小板，另给外观相似却不能
  支撑的物体。看能否迁移关系、调整参数、补充观察或求助。缺少必要校准时
  拒绝相应操作；把所有任务都拒绝也不能算学会了。
- **学新再测旧。** 先学搬纸杯，再学搬金属件，重测纸杯并交换学习顺序。
  隔一段时间和重启后复测，比较保持、退步和恢复所需的练习。与从未学过
  相关技能的同起点对照，区分旧经验是帮了忙还是添了乱。

比较前固定样本要求、达标条件、风险上限和可接受的旧能力退步范围。按任务
机会报告成功、失败、未尝试、误用、代价、人工协助和保护介入。只有在留出
场景达到约定改善且没有突破限制时，才报告对应能力的进步。样本不足或无法
分清代劳时结论为未知。仿真结论不代替真机验证。

练习选择参考 [自主目标探索](https://jmlr.org/papers/volume23/21-0808/21-0808.pdf)，
技能提取参考[从玩耍经历中学习](https://proceedings.mlr.press/v100/lynch20a.html)，
跨任务对照参考 [LIBERO](https://proceedings.neurips.cc/paper_files/paper/2023/file/8c3c666820ea055a77726d66fc7d447f-Paper-Datasets_and_Benchmarks.pdf)。
这些研究提供实验思路，不指定必须使用的模型。

<a id="27-首批实施接续"></a>
## 评审与实施

1. 每批交付一个能独立验收的功能单元。编码前，由所有者一次确认整个单元的
   范围、接口、失败行为、验收用例和不做的事。单元内各步骤连续开发和验证，
   无需逐个函数或文件送审。若需改变约定，先与所有者确认受影响的部分。
2. 按[开发布局](development-layout.md)、[代码规范](coding-style.md)和[术语表](terminology.md)
   实现并验证。记录成功、失败、受阻和未执行项。离线结果不计作真机或产品验收。
3. 将整个单元的代码、测试和文档的完整差异连同验证证据交给所有者集中评审。
   按反馈修订并复测。未经所有者明确批准，不提交到 Git、不合入、不标记完成、
   不进入下一个单元。真实硬件、外发和付费服务另需明确授权。

<a id="28-总开发进度"></a>
## 总开发进度

| 范围 | 当前事实 |
| --- | --- |
| 架构主线与关联低层设计 | 既有设计（含[能力分类](#capability-facets)、[通信分工](lld/communication.md)和原总图）已获所有者批准；未实现、未实测 |
| [自主学习与泛化](#development-loop)、[App 互调与依赖](#app-composition) | 含总图、[工具组合](lld/ai-core.md#例比较两种滑动判断)与产物归属、相关低层设计和[成长对照](#growth-tests)的修订已获所有者批准；未实现、未实测 |
| [试用期能力退步的判据](lld/update-delivery.md#retention)、[版本晋升中断后的恢复步骤](lld/update-delivery.md#中断撤销与回滚) | 以实验为准，待定 |
| 公共控制合同（[Architecture Increment](terminology.md#term-aic) 1，AIC-1） | 进行中。[Common 结果码与时点表示](lld/common.md#11-开发进度)已获所有者批准 |
| [动作请求与内存回执](lld/action-broker.md#14-开发进度) | 请求校验、回执来源合同、回执表示与校验、初始构造、状态迁移判断、更新检查及内存更新已获所有者批准 |
| [版本与请求片段](lld/action-broker.md#action-envelope-decode-request) | [字段规则](lld/action-broker.md#action-envelope-fields)、[逻辑读取](lld/action-broker.md#action-envelope-read-request)、[字节格式与样例](lld/action-broker.md#action-envelope-bytes)、版本识别、四个字段的分步读取及整段解码已获所有者批准。片段不能单独受理。完整只读调用见下方 M3 记录 |
| [Action Broker 回执与封装的接口和实现分离](lld/action-broker.md#broker-linkage) | 已获所有者批准。两份实现分别编译，17 组 UCRT64 合同测试和多文件链接检查通过 |
| [M2 最小宿主](integration/task-lifecycle.md) | 第 21 批集成设计与[单槽离线测试方案](testing/minimal-host.md#setup)已获所有者批准。UCRT64 已验证[启动中断](testing/minimal-host.md#startup-cases)、[正常完成与队列满](testing/minimal-host.md#task-cases)、[超时未退出](testing/minimal-host.md#stop-cases)。[诊断与 M2 离线验收](testing/minimal-host.md#diagnostic-cases)已获所有者批准 |
| [M2 同步时钟读取](lld/common.md#clock-read) | 第 22 批已获所有者批准。Common 读取接口已通过 UCRT64 合同测试 |
| [M2 测试侧可控时钟](testing/minimal-host.md#test-clock) | 第 23 批已获所有者批准。UCRT64 下已验证可重复的读数、故障、回退和重启 |
| [M2 时基快照与连续读数检查](lld/common.md#timebase-check) | 第 24 批已获所有者批准。已在 UCRT64 验证 Common 对宿主提供的时基和读数的检查。真实平台时钟尚未接入 |
| [M2 同一有效时基下的时点比较](lld/common.md#instant-compare) | 第 25 批已获所有者批准。UCRT64 合同测试通过 |
| [M2 任务等待的时间差](lld/common.md#instant-delta) | 第 26 批已获所有者批准。精确刻度差和整纳秒换算已通过 UCRT64 合同测试。实际等待尚未实现 |
| [M2 Common 时间接口与实现分离](lld/common.md#time-linkage) | 已获所有者批准。UCRT64 下已验证单独编译时间实现及多文件链接，17 组合同测试通过 |
| [M2 Broker 单项截止时间判断](lld/action-broker.md#request-deadline) | 第 27 批已获所有者批准。到达截止刻度即超时。UCRT64 合同测试通过。任务交接验证见下方单槽任务记录 |
| [M2 宿主任务的输入视图与输出容量](integration/task-lifecycle.md#task-buffer) | 第 28 批已获所有者批准。UCRT64 已验证字段类型与空范围规则 |
| [M2 宿主任务的长度与写入边界](integration/task-lifecycle.md#task-buffer-write) | 第 29 批已获所有者批准。UCRT64 已验证精确长度、完整写入和失败时保留原内容与偏移 |
| [M2 宿主异步任务的数据所有权](integration/task-lifecycle.md#task-ownership) | 第 30 批已获所有者批准。允许提前放弃读取，仍须核实执行端已释放才能回收。已完成[单槽用例](testing/minimal-host.md#ownership-cases)的文档走查 |
| [M2 宿主时钟绑定与解绑](integration/task-lifecycle.md#host-clock) | 第 31 批已获所有者批准。UCRT64 已验证首次采样、失败保持、解绑与重新绑定 |
| [M2 宿主诊断记录绑定与解绑](integration/task-lifecycle.md#host-diagnostics) | 第 32 批已获所有者批准。UCRT64 已验证独占借用、解绑保留、成功复用时清零，以及测试驱动下的两步逆序清理 |
| [M2 最小宿主的任务槽初始化与清理](integration/task-lifecycle.md#task-slot) | 第 33 批已获所有者批准。UCRT64 已验证固定容量、占用保护和测试驱动下的三步逆序清理 |
| [M2 宿主启动、退出与重启](integration/task-lifecycle.md#host-lifecycle) | 第 34 批已获所有者批准。UCRT64 已验证四步装配、失败回退、延迟解除、重启与代次边界。本组生命周期测试不提交任务 |
| [M2 单槽排队、执行与回收](integration/task-lifecycle.md#host-task) | 第 35 批已获所有者批准。UCRT64 已运行 A、B 两项测试任务，验证满载、交接前期限、应答丢失、结果重取、提前放弃和旧通知 |
| [M2 运行中超时、取消与带任务关闭](integration/task-lifecycle.md#host-task-stop) | 第 36 批已获所有者批准。[UCRT64 单槽测试](testing/minimal-host.md#stop-cases)已验证运行中核时、停止应答丢失、迟到结果与释放、关闭重启及旧通知。未验证真实执行端或独立停止 |
| [M2 宿主诊断与离线验收](integration/task-lifecycle.md#host-task-diagnostics) | 第 37 批已获所有者批准。[UCRT64 离线回放](testing/minimal-host.md#diagnostic-cases)已验证四条主路径、七组所有权对照、执行证据去重、查询跨期和满载清理。限单槽测试执行端 |
| [M3 可信主体与只读实例](integration/app-discovery.md) | 第 38 批已获所有者批准。[UCRT64 离线测试](integration/app-discovery.md#acceptance)已核对私有通道、测试包资格、实例代际、语义与健康期限。仅返回宿主内部匹配结果，未准入或派发 |
| [M3 完整只读调用与受理](integration/broker-admission.md) | 第 39、40 批已获所有者批准。[UCRT64 离线测试](integration/broker-admission.md#acceptance)已核对整份调用、授权、争用、重投、关键审计和故障恢复。仅到 `ACCEPTED`，未派发，未验证实际掉电持久性 |
| [Action Broker 从提案到清理](integration/broker-lifecycle.md) | 第 41 批已获所有者批准。[UCRT64 离线验证](integration/broker-lifecycle.md#acceptance)覆盖三类入口、持续授权、取消、独立证据、回执结算、额度和恢复。使用测试执行端，未完成 M3 跨模块联调与产品验收 |
| [Common 公共表示和跨模块验证](lld/common.md#common-checks) | 第 42 批已获所有者批准。UCRT64 已验证计数边界、有界字节、摘要、定宽结果码及跨模块时基，C 与 Python 双向样例通过。[生命周期账本](integration/broker-lifecycle.md#journal)保留旧记录读取，新事件写格式 3。未验证真实介质升级、硬件或产品行为 |
| [宿主多槽调度与动作执行](integration/host-runtime.md) | 第 43 批实现、[接口修订](coding-style.md#interfaces)和 [Broker 内部拆分](integration/broker-lifecycle.md#broker-round)已获所有者批准。宿主已分离调用接口与装配存储。[UCRT64 离线验证](integration/host-runtime.md#verification)覆盖通用槽、执行并发、独立推进、受控交接、关停与重建。未验收真实调度时限、掉电或 M3 受管实例 |
| [App Manager 与 M3 受管调用](integration/managed-app.md) | 第 44 批已获所有者批准。UCRT64 使用测试包、受管测试实例和内存账本，验证请求 41、单次取消、依赖与互调、后台输入、工具限制、受保护实例和三个写入边界。未验收真实隔离、设备、外发或断电持久性 |
| [安全与身份、独立保护及输出前复核](integration/safety-identity.md) | 第 45 批整模块合同已确认，实现待所有者集中评审。UCRT64 已验证认证跨期、签署与撤权、停机中断恢复、双线程急停、实验和工作许可、交接时基变更及 P41/I42 回读对照。未验收生产信任链、实际设备、硬实时、持久介质或完整 M4 |
| [命名与版本边界](#modular-upgrade) | 请求类型、Common 注释与测试诊断的修订已通过评审。已核对版本与请求片段的格式版本，只读操作的接口版本另行核对。[本机只读调用](lld/action-broker.md#read-only-envelope)也分别核对两种版本。回执状态和迁移规则不变 |
| [总架构图](#architecture)与[执行入口](#action-classes)、[持续授权](lld/action-broker.md#bounded-operation)、[网络通道](lld/communication.md#network-channel)与[物理作业](lld/physical-io.md#work-permit) | 设计修订待所有者评审。[入口映射](lld/action-broker.md#target-kind)已在宿主验证。实际目标绑定、持续执行、网络与设备行为未验收 |
| 认知、感知、生产 App 与实际 I/O | 未实现。优先验证本地闭环、能力迁移与学习对照，不将模型选型或真机性能视为已确认 |
| 其他平台、协作与物理扩展 | 未实现。按具体需求单独评审 |

每批同步更新受影响的低层设计（LLD）进度和本表。历史测试结果不计入新验收。
