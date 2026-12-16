# Entelea 系统高层设计（HLD）：AI 运行核心与自治设备

> 状态：**总架构方向与第 3 个 [Architecture Increment](terminology.md#term-aic)（AIC-3）的首批设计已确认；新实现尚未开始。**
> 本 HLD 与[模块低层设计（LLD）](lld/README.md)共同定义新开发。原实现、测试、包格式和 ABI 均不继承；
> 已确定的设计约束保留，但历史测试结果不计入新实现验收。
> 确认设计不等同于批准实施批次、真机操作、制造、外发、付费模型、复制或产品上线。

所有 HLD、LLD 和开发文档遵循[术语与文档写作规范](terminology.md)。
该规范采用 Linux 文档常见的直接、可验证写法，并统一 API、状态、授权、
执行和证据术语；它不引入 Linux 内核 API 或平台语义。

## 模块 LLD

**共享基础合同**

- [Common](lld/common.md)

**AI、控制与安全**

- [AI Core](lld/ai-core.md)
- [Action Broker](lld/action-broker.md)
- [Sensorimotor](lld/sensorimotor.md)
- [Affect/Drive](lld/affect.md)
- [安全与身份](lld/safety-identity.md)

**系统服务**

- [App Manager](lld/app-manager.md)
- [更新/交付](lld/update-delivery.md)
- [通信](lld/communication.md)
- [存储与记忆](lld/storage-memory.md)
- [可观测性](lld/observability.md)

**领域能力**

- [Factory](lld/factory.md)
- [具身 I/O 与复制](lld/physical-io.md)

**平台适配**

- [Linux 平台](lld/linux.md)
- [Windows 平台](lld/windows.md)
- [Zephyr 平台](lld/zephyr.md)

## 1. 一句话定义

> Entelea 是跨平台自主设备个体的运行架构：设备持续维护自身身份、目标、
> 记忆和可演化 App，结合自身状态与人或其他系统提出的[外部请求](terminology.md#term-external-request)，
> 自行决定观察、学习、协作与行动；
> 身份、权限、安全、资源、审计和物理互锁仍由独立控制面约束，不能由模型绕过。

## 2. 设备自主权与控制边界

“全面控制设备”的准确含义是：

- AI Core 是设备目标形成与软件行为的总编排面；
- 人类、Owner、peer 和其他系统的请求只是外部目标输入，可被接受、拒绝、
  延期、协商或转化，不获得默认执行优先级；
- AI Core 可在
  [Experiment Profile](terminology.md#term-experiment-profile) 授权范围内生成
  App、验证行为并通过
  Broker 请求调用平台明确暴露的文件、命令、网络、存储和 I/O；
- 它不能直接获得生产密钥、修改安全启动根、伪造 Receipt 或重试未知物理
  效果；
- 安全控制核和物理互锁拥有最终否决权。

“个体”描述持续目标、记忆和决策的工程关系，不声明人的意识、自由意志或
道德主体身份。模型不得获得不受限 root；自主目标不产生 capability。
目标是让设备能够自主探索和发展，同时把权限、信任与物理边界放在独立、
可验证的控制核。

## 3. 目标分层

1. **个体连续性**：维护自身健康、资源、身份、目标、记忆、行为策略与可追溯历史。
2. **设备自治**：从自身状态发起观察、维护、故障恢复、学习和 App 演化。
3. **个体运行架构**：AI Core 使用文件、命令、网络、模型、存储和领域工具。
4. **完整计算平台**：ARM/x86 Linux/Windows 具备完整文件、命令、编译、
   EDA/CAD 和模型能力。
5. **嵌入式受限个体**：MCU/Zephyr 使用 Core-Lite，不开放任意 shell/进程，
   但可异步使用受控模型并演化隔离 Lua App。
6. **多设备协作**：通过 Zenoh 交换能力、状态、请求、结果和产物引用；
   外部请求不自动改变目标或权限。
7. **Factory**：完整平台设计软件、固件、PCB、结构件与验证/制造流程。
8. **具身扩展**：设备设计、接入和管理新 I/O，扩大物理世界可探索面。
9. **受控复制实验**：仅在明确 Experiment Profile、独立停止面和数量/能量/
   身份边界内完成组装、烧录、校准、身份注入与有限复制研究。

首期不承诺 MCU 本地大模型、任意物理边界、自动采购、生产产线控制、复制
生产密钥或离开受控环境的自复制。远端模型可为 Zephyr 提供异步能力，但
断连不影响本地生存与安全闭环。工程验证通过也不等于生产或产品验收通过。

## 4. 总架构

```text
内部目标 / 记忆 / 内感受 / 传感器
用户 / Owner / 其他设备 / 外部请求
                 |
        Intent / State / Request / Artifact
                 v
┌───────────────────────────────────────────────────────┐
│                      AI Core                          │
│ 感知 -> 记忆/上下文 -> 规划 -> 工具选择 -> 执行监控    │
│ 模型可替换；计划不等于权限，也不等于完成              │
└────────────────────────┬──────────────────────────────┘
                         | ActionRequest
                         v
┌───────────────────────────────────────────────────────┐
│            Device Control / Action Broker             │
│ 身份 · 能力 · 预算 · 审批级别 · 沙箱 · 回执 · 审计      │
└───────┬──────────┬──────────┬──────────┬──────────────┘
        |          |          |          |
        v          v          v          v
   App Manager   Comm       Storage    Built-in Adapters
   Update        Observ.    Memory     Files/Commands/I/O
        \          |          |          /
         \         v          v         /
          Linux / Windows / Zephyr 平台适配
                         |
                         v
      不可绕过的设备控制核 / Safety Plane
      Secure Boot · 密钥 · 输出保护 · 互锁 · 审计
```

五个平面：

| 平面 | 责任 | 禁止事项 |
| --- | --- | --- |
| AI | 自发目标、外部请求评估、上下文、规划、工具选择、解释 | 把目标写成权限、直接 root、签名或改安全策略 |
| Control | capability、预算、审批、沙箱、动作与 Receipt | 把模型文本当真实结果 |
| System Services | App、通信、存储、记忆、更新 | 绕过 Control 直达硬件 |
| Platform | OS/RTOS 进程、文件、网络、驱动 | 实现业务规划或安全策略 |
| Safety | 信任、密钥、输出、停机、审计锚 | 依赖模型或云 |

[Common LLD](lld/common.md) 是上述五个平面共同依赖的基础语义合同，不是
第六个运行平面。它只拥有结果码、时间、摘要、schema/版本和缓冲所有权等
底层约定；具体状态机、授权语义、存储恢复和平台行为仍由各领域 LLD 拥有。
领域/服务可以依赖 Common，平台适配可以实现领域端口，但不得通过复制类型
或相互引用私有状态来反向改变公共合同。

### 4.1 合同归属

同一运行事实只能有一个语义所有者。其他模块可以持久化、投影、校验或
消费该事实，但不能重定义它：

| 运行事实 | 语义所有者 | 其他模块的责任边界 |
| --- | --- | --- |
| `ActionRequest`、Receipt state/effect、状态迁移 | Action Broker | Common 只提供结果码；通信只投影传输；可观测性只记录与查询；平台只返回执行证据 |
| identity、principal、trust root、safety revision | 安全与身份 | Broker 消费可信主体和 revision；AI Core、App、peer 不得把自报 ID 升格为 principal |
| capability manifest/request、预算与本次授权交集 | Action Broker | 平台发布真实资源约束，App/交付服务只声明需求，声明本身不授予权限 |
| App manifest、Operation、实例和调用生命周期 | App Manager | 交付服务提供已验证版本资格；Broker 判权；运行时适配器提供状态与证据 |
| sensor/state/prediction/readback 与确认关联 | Sensorimotor | Safety 提供真实输出状态。Broker 按[回执状态机](lld/action-broker.md#6-receipt-状态机)和适用证据记录 `effect`，只有独立证据才能支持 `CONFIRMED`。可观测性记录证据 |
| 内部感受、驱力与[冲动](terminology.md#term-impulse)（期望发生的变化） | [Affect/Drive](terminology.md#term-affect) | 只发布有界快照。模型不能直接写感受，感受不提交动作 |
| 普通请求的处置、目标、[承诺](terminology.md#term-commitment)（已对外承担的约束）和行为选择 | AI Core | 通信记录投递，模型提供候选，记忆保存获准的经历。任何一方都不能代替个体采纳目标 |
| package candidate/trial/stable 与资格 | 更新/交付 | Storage 持有数据域，App Manager 不自行宣称包已验证，Factory 只产生候选 |
| Receipt journal、Audit 与 Evidence 的关系 | Broker 拥有 Receipt 语义；可观测性拥有 Audit/Evidence 记录语义 | Storage 提供实现数据域和恢复机制，不得改变终态；通信只提供远端投影 |
| task/receipt 的网络信封与重放 | 通信 | Zenoh、router ACK 不授予本地权限，也不改写本机 Broker 状态 |
| OS/RTOS/VM/process 资源与隔离事实 | 各平台适配 | 平台不实现业务状态机；上层服务按公共端口解释平台证据 |

Factory 只通过受控工具与领域操作组合候选；Physical I/O 只定义受控 I/O、
workcell 和复制过程。两者都不能替代 Action Broker、Safety、Update 或
App Manager 的权威。

<a id="modular-upgrade"></a>
### 4.2 模块化实现与升级边界

本节约束不改变 AIC-1、AIC-3 已确认范围，也不授权具体模型、运行时、
云服务或硬件操作。

模块按可能变化的实现决策隔离，而不是按模型品牌划分。稳定的是领域语义、
权限、结果和失败合同；可替换的是算法、运行后端、设备映射和存储投影。
“可替换”要求兼容验证，不承诺任意模型或传感器直接互换。

```text
Common: schema / time / digest / ownership
  ^             ^                 ^
Sensorimotor   AI Core (AI)    System Services
sample/state   plan/propose    App / Store / Update / Comm / Observability
estimate       model adapter  domain ports
predict             |                 |
      observation / proposal / qualified artifact
                    |
              Action Broker (Control)
                    |
            admitted adapter request
                    |
       Platform adapter -> Safety gateway -> driver
                    |
       actual submission / independent readback
```

该图表示依赖与事实流，不表示一条共享队列。Safety 的独立停止路径不经过
AI Core、普通 Broker 队列、模型或网络。Common 不拥有以上领域事实。

```text
Local trusted host                   Isolated compute (optional)
  deterministic control  <---------- validated model result
  bounded model input    ----------> local worker / approved remote service
  App/runtime host       <---------> isolated App
  Broker + Receipt
  Safety gateway ------> hardware
  independent readback < hardware
  Safety/Servo: stop/interlock -> safe output (no model dependency)
```

端口可由同进程函数表、受控 IPC 或获准远端适配实现；部署形式不是权限。
远端调用仍受数据外发、Secret、预算和取消规则约束；模型服务不可直接持有
硬件写入或晋升权限。高带宽载荷通过受控引用交付，不内联进所有控制消息。

| 变化点 | 语义所有者及端口 | 首版基线 | 后续可选替换 |
| --- | --- | --- | --- |
| 语言处理与注意力排序 | AI Core 解释请求并选择本轮关注项，Sensorimotor 提供观测窗口 | 结构化输入、有界规则，不支持的语言能力显式报告 | 语言模型与学习排序器分别验证，不接管关键分流 |
| 观测与非安全状态估计 | Sensorimotor 的 sample/window/state | 有界通道、规则、滤波 | 多模态编码与学习估计；不替换独立保护与底层控制的输入 |
| 前向预测 | Sensorimotor 的 [`Prediction`](terminology.md#term-prediction)（指定时距的预期） | 操作需要时用确定性规则预测，独立确认不依赖模型 | 概率或学习世界模型；按任务声明覆盖范围 |
| 动作与计划提案 | AI Core 的 [`ActionIntent`](terminology.md#term-action-intent)（动作意图）和 [`PlanProposal`](terminology.md#term-plan-proposal)（计划提案） | 固定规则，慢环可关闭 | VLM/VLA、联合预测动作模型；仍只提案 |
| 执行环境 | App Manager 端口、平台适配 | AIC-3 已选运行时与静态装配 | 经单独验证的新运行时；不承诺统一二进制 ABI |
| 记忆与训练投影 | Storage/Memory 的查询与 Episode | 有界记录、来源/删除过滤 | 向量索引、训练格式导出；不作为 MCU 必需依赖 |
| 交付与模型版本 | Update/Delivery 的版本资格 | 验证、明确确认、冷切换 | 模型与处理器联合试用；不自动热切换 |
| 通信与诊断 | Communication/Observability 的领域投影 | Zenoh 与本地可查询证据 | 外部工具/trace 适配；不产生本地权威 |
| 自主行为权限 | Broker 的 profile/policy/permit 交集 | Production Profile 与实验边界分离 | Experiment envelope 内自动模型调用、App 演化和低风险 I/O；[物理工艺与复制](#11-actionrequest-与动作类别)仍受区域、能量和停止面约束 |

可信装配层必须在启动或激活前检查所需功能、schema、资源和平台事实。
缺失必需能力时明确拒绝；仅可使用预先批准且满足当前依赖的备用实现。
模块不得静默改用其他模型、实例、云端或泛化命令接口。

#### 4.2.1 跨模块升级约束

- 接口版本、实现/模型版本、实例代际、设备/校准版本分别绑定；名称相同
  或张量维度相同不证明语义兼容。Common 的版本规则不变。
- 输入生产者声明真实来源与类型，消费者声明必需/可选输入、窗口和有效期。
  模型归一化、padding、latent 与供应商协议留在其适配实现，不成为公共真值。
- [计算角色](lld/ai-core.md#131-计算角色与后端)按输入和结果区分。
  同一实现可以覆盖多个角色，每项结果分别校验。功能描述不授予 capability。
- 每个端口必须明确容量、时序、取消、状态失效和所有权；模型无法满足
  时限时降级或拒绝，不能阻塞独立保护与底层控制，也不能延误关键反馈和终态交付。
- 升级复用现有产物、资格、实例和回执机制。模型权重、输入处理、归一化
  和输出映射按[兼容集合](terminology.md#term-compatibility-set)（一次激活
  所需版本与配置的绑定集合）验证；不新建第二个模型发布或授权中心。
- 换版时，按 [AI Core 的步骤复核规则](lld/ai-core.md#63-异步失配)阻止
  依赖旧结果的未提交动作。目标与承诺不随模型清空，已发生的效果不撤销。
- [影子评估](terminology.md#term-shadow-evaluation)只用获准输入比较实现。
  结果和派生误差只用于评估与诊断，不得影响正式决策和学习。它受资源
  与外发限制，不自动取得试用资格。
- 新模型可影响允许的估计与提案，不能把预测当实测、改变操作确认判据、
  自行学习安全限值或清除独立 e-stop。

#### 4.2.2 渐进实施与验收

实施顺序仍以 §21 为准；本表只把扩展合同映射到原批次，不增加首批负担。

| 批次 | 相关合同的落点 | 不要求 |
| --- | --- | --- |
| AIC-1 | 原 Common 与 Action/Receipt V1 | 模型、插件或新状态机 |
| AIC-2 | 观测类型、窗口、预测用途、版本/失效与宿主负测 | GPU、训练、具体世界模型 |
| AIC-3 | 原运行时与确定性 I/O 对拍，检查模型/通信关闭时的闭环 | 学习控制器、动作流、额外硬件 |
| AIC-4 | 模型角色、后端适配、异步结果与只读影子比较 | 必选云 API、在线学习 |
| AIC-5/6 | 经历/索引版本、派生数据、模型兼容集合与交付 | 无限历史、自动遗忘、未经验证的生产晋升 |
| AIC-7/8/9 | 远端合同投影、平台隔离与资源事实对拍 | 跨平台能力等价假设 |
| AIC-10/11/12 | 候选生成/验证、设备映射与受控物理扩展 | 跳过工作单、安全和复制审批 |

各替换点必须用相同领域合同检查正常、缺失输入、未知必选 schema、超时、
旧 generation、撤销、队列满、重启与回滚。允许算法给出不同提案；不得
改变准入、关键证据交付和 Receipt 语义。假后端、回放和仿真只证明对应
软件行为，不证明未执行动作的后果，也不替代真机验收。

领域 LLD 定义验收用例，平台批次冻结数值及测量方法：输入年龄、排队与推理
的 p99/最大延迟、停止时限、资源峰值、预测误差及不确定性覆盖率。未实测
时不借用论文频率作为产品承诺；后续仍按原 AIC 小批确认合同、实施与评审。

#### 4.2.3 Experiment Profile

自主目标和模型驱动 App 演化默认只在明确启用的 Experiment Profile 内获得
较宽运行权限。该 Profile 由独立部署/治理过程一次性建立，绑定设备或
设备组、有效期、实验网络、数据类别、模型端点、工作区、可用 App 运行时、
低风险 I/O、物理区域、能量/数量/时间预算和独立停止面。

Profile 生效后，AI Core 可以在包络内自主选择数字开发、模型调用、Lua App
试用和物理实验；不要求 Owner 逐次发送命令或批准同一包络内的每个动作。
Package/App 的独立验证、Action Broker 准入、Receipt、Safety 和 readback
仍逐次生效。过期、撤销、网络/区域边界不符或独立停止失效时，宽权限立即
失效，未完成动作按既有取消与 unknown 规则对账。

实验网段可以采用开放出站连接，以降低 Zephyr 访问模型与工具服务的限制；
开放只作用于已批准实验路由，不暴露生产 Secret、信任根或任意宿主文件。
每次外发仍受身份、数据类别、脱敏、字节/token/费用和目的预算约束，完整
记录请求目的、端点类别、数据摘要和结果。

Experiment Profile 不得：

- 修改独立保护与底层控制、Safety、Broker、host bridge、trust root、签名根或自身权限；
- 直接 patch 正在运行的宿主代码、驱动或固件；
- 绕过独立验证、digest、Receipt、readback 或停止面；
- 把实验 App、grant、permit、数据或模型调用自动转为生产资格。

模型生成的 Lua App 只能进入独立 candidate/影子/trial 实例。测试、资源和
行为合同满足预先批准策略后可以自动切换到实验 stable slot；失败自动回滚。
“实时修改”表示异步生成和在安全边界切换版本，不表示原地覆盖执行内存。

## 5. AI 运行核心

AI Core 持续维护设备自己的目标。即使没人提出请求，它也可以根据身体
状态和以往经历决定接下来做什么。快环应对眼前变化，慢环比较需要推演的
方案。两者按各自的时钟读取所需记忆。

例如，设备举着纸杯，夹爪负载一直偏高。杯子悬空时松手，夹爪能立刻
减负，杯子却会掉落。设备可以先找个支撑点，确认杯子放稳后再松手，
这样既能减负，也能保住杯子。接下来再决定是否休息。
预测给出不同做法的可能后果。[价值评估](terminology.md#term-value-evaluation)
由 AI Core 结合自身需要和已有承诺，判断哪些后果值得追求或避免。

```text
Ordinary observations + registered request refs -> Attention -> Workspace
Interoception + experience -> Affect/Drive -> impulses
Workspace + impulses + goals + commitments + memory -> goal review

Goal review -> options from Fast Loop / Slow Loop
Control events -> Fast Loop
Options + state estimate -> predict if applicable -> value evaluation
Selected plan -> action selection -> Action Broker -> services / controlled I/O
Actual feedback + Receipt -> experience -> next decision

Independent safety inputs -> Safety/Servo: stop or interlock -> safe output
```

图中各路独立推进。控制事件直达快环，关键回读和终态各自交付。感受能随
内感受更新，不必等到一次动作结束。图中的预测可以来自规则，也可以来自
采用[联合嵌入预测架构（JEPA）](terminology.md#term-jepa)的世界模型。
具身行为不依赖大语言模型（LLM）。LLM 可以解释语言，也可以为编程或抽象
任务提供方案。个体的目标与选择保留在 AI Core。

本结构借鉴双过程认知、预测处理、层级运动控制和动作选择机制，不声明
意识或主观体验。AI Core 的认知活动按不同的[控制时钟](terminology.md#term-control-clock)
推进。独立保护与底层控制由 Safety 和 Platform 两个平面负责，不依赖 AI Core、模型或云。

### 5.1 五种控制时钟

| 控制时钟 | 作用 | 目标周期 | 降级 |
| --- | --- | --- | --- |
| 独立保护与底层控制（Safety/Servo） | e-stop、互锁、[固定反射](terminology.md#term-fixed-reflex)（对指定刺激的局部响应）、底层闭环 | μs–ms | 在 AI Core 外独立运行，不依赖 AI |
| [快环](terminology.md#term-fast-loop)（Fast Loop） | 规则、FSM、小模型 | ms–s | 慢环不可用时继续运行符合策略的本地规则 |
| [慢环](terminology.md#term-slow-loop)（Slow Loop） | LLM、检索、规划、搜索、模拟 | s–min/h | 异步失败，不阻塞固定功能 |
| 记忆巩固（Consolidation） | 情景、语义、[程序记忆](terminology.md#term-procedural-memory)（可复用的操作步骤）与索引 | 空闲/周期 | 延迟、限流、删除安全优先 |
| 能力发展（Development） | App、模型和产品参数候选 | 版本/试用 | 只产生候选；由独立验证与交付策略试用、晋升或回滚 |

Zephyr 在本机保留独立保护与底层控制，按[能力分级](lld/zephyr.md#2-能力分级)
提供有限的快环。对远端慢环和能力发展，本地协调器只在限定资源内管理请求、
状态和结果。这不表示大模型、验证器或完整 Factory 运行在 MCU 上。

Linux/Windows Full profile 在独立保护之外提供完整的 AI Core。无论在哪个平台，
AI Core 都只能经 Action Broker 请求受限动作，不能直接接管独立保护与底层控制。

#### 行为由什么触发

同一台设备可以同时维持自身运行、响应眼前变化和规划下一步。按触发条件
与责任区分这些行为，不增加运行平面或控制时钟。

| 行为 | 纸杯实验中的例子 | 运行边界 |
| --- | --- | --- |
| [自主维持](terminology.md#term-autonomic-maintenance) | 持续调节必要的散热 | 平台按设备合同维持必要状态，不等认知系统启动 |
| 固定反射 | 夹爪受到扰动时在批准范围内局部纠偏 | 由指定输入触发，[底层控制](lld/safety-identity.md#fixed-control)独立响应 |
| 自动化技能 | 发现接触区域偏移，提议检查滑动趋势 | 快环匹配[行为映射](terminology.md#term-behavior-mapping)，按情境提出动作，仍须逐次判权 |
| 主动规划 | 托盘移走后重新比较搬运路线 | AI Core 权衡目标与后果，必要时请求慢环推演 |

个体不能自行改写前两类固定功能。允许后天习得的技能改变做法，但不能
靠学习取得底层控制权。巡检等维护工作可由[受保护系统 App](terminology.md#term-protected-system-app)
承担，个体不能自行停用必需实例。即使巡检失效，独立保护仍须有效。

#### 自主目标与外部请求

设备可以为恢复稳态或维护资源形成目标。根据经验预测到困难时，它可以
提前改计划。好奇和学习缺口可以引出探索目标，已有承诺仍需跟进。
独立 Safety 事件可以引出后续恢复目标，保护动作本身不等目标评估。
[goal origin](terminology.md#term-goal-origin) 只记录来源，不授予权限或
默认优先级。

Owner 和 peer 的普通外部请求与其他感知竞争注意力。正式收到的请求
先留记录，未选中只推迟本轮处理。
AI Core 可以采纳或拒绝请求，也可以延期、协商。采纳后可以分解或合并
目标。通过独立通道验证的撤权和策略变更不参与竞争，急停也不等模型
解释。普通消息写着“我已授权”不能成为治理操作。

个体可以理解请求，但不得预设它愿意与人类合作。实验人员通过提供样本
或实际协助引导学习。个体从经历中形成对合作结果的预期，软件不得替它
指定愿意帮助谁，或把服从本身作为收益。个体一旦对外作出承诺，就必须
跟进，无法履行时按约定通知或重新协商。详见[目标形成与外部请求](lld/ai-core.md#43-goal-形成冲突与外部请求)。

目标维护至少区分：

- `active goal`：当前投入资源的目标；
- `commitment`：已经公开或已向 peer 承诺的受约束目标；
- `maintenance goal`：健康、存储、能源、连接、模型可用性的持续目标；
- `learning goal`：降低不确定性、比较模型、生成 App 或验证新能力；
- `external request`：尚未被采纳或正在协商的外部输入。

一个来源无法覆盖其他目标的安全、权限和资源合同。拒绝外部请求时必须
记录原因，可以说明可协商条件。请求内容不得直接写入 policy、capability、permit、
Safety 参数或 App 权限。自发目标同样必须经过 Action Broker，不能凭来源
`SELF` 扩大执行范围。

### 5.2 Global Cognitive Workspace

每轮产生有限 `CognitiveFrame`：

```text
frame_id / active_goals[] / goal_origins[] / goal_epoch
state_revision / safety_revision / experiment_profile_ref
attention_items[]
perception_summary[]
interoception_summary
world_beliefs[]
prediction_errors[]
app_operation_refs[]
working_memory_refs[]
affect_snapshot / impulse_refs[]
active_action_lease / latest_receipts
confidence / uncertainty / resource_headroom
```

Workspace 是当前决策的有界公共状态，不是无限黑板。Salience 只决定哪些
内容进入本轮，不决定权限。排序可使用目标相关、novelty、prediction
error、uncertainty、urgent/safety priority 和有限 affect weight。

### 5.3 Fast Loop

Fast Loop 使用：

- 固定 FSM、behavior tree、状态表、规则；
- 小模型或确定性分类器；
- 最近 state/receipt 和短窗口；
- 预计算的 capability/safety envelope。

Fast Loop 只产生[动作意图](lld/ai-core.md#53-输出)，先固定操作和参数，
不要求先有预测。动作意图注明版本依据与有效期，保留置信度和备用方案。
对 App 的请求引用已声明的操作，调用授权由 Broker 裁决。首批采用有界
异步提交。

从经历提取的[行为映射](lld/ai-core.md#behavior-mapping)经过独立验证和
获准的受限试用后，可以交给快环匹配，不必每次重新推演。触发时复核
当前依据，条件失效不能照搬旧动作。App 提供操作，不决定何时采纳提案。

状态不匹配或多个动作冲突时，Fast Loop 升级到 Slow Loop。不确定性或
预测误差超阈值时也要升级。跨 App 或设备规划、需要记忆或 Factory 的
工作交给 Slow Loop。

### 5.4 Slow Loop

Slow Loop 是异步认知/规划面：

- 读取受限 context 与 memory projection；
- 进行检索、模型推理、world simulation、反事实比较；
- 生成 Plan、动作候选、App 候选、FactoryJob 和解释；
- 维持 budget、deadline、cancel、expiry、state revision；
- 返回时重新核对 goal/safety/capability revision。

慢环返回的方案供 AI Core 比较，推理记录不能证明动作已经执行。
选中的动作仍须通过 Action Broker，慢环不能直接抢占设备动作。
Zephyr 可将此计算异步委托给实验网段内的远端模型，同时保留本地状态、
goal origin、deadline、取消和结果校验。模型或网络故障时，AI Core
按[各项能力的依赖](lld/ai-core.md#56-未知与降级)判定降级范围。
快环、固定功能和不依赖故障后端或连接的本地慢环工作继续运行。

### 5.5 动作仲裁

AI Core 先比较继续原计划和改计划的后果。恢复目标可以使普通任务暂缓。
若影响承诺，必须保留原约束，记录恢复条件，必要时重新协商。
选定计划不等于获准执行。

快慢环提案和 Safety 事件引出的恢复候选参加动作仲裁。普通请求不能直接
进入动作队列。独立停止始终有效。所有候选共享 Action Arbitration：

1. safety hard veto；
2. principal/capability/profile/policy；
3. state/safety/capability revision；
4. 活跃目标、既有承诺、目标冲突和资源互斥；
5. priority/confidence/cost/deadline；
6. 此时感受只在条件相当时提供有限的探索或谨慎偏向，已计入计划的
   收益不再重复加分。

选中并复核后才签出短期本地租约 [`ActionLease`](terminology.md#term-action-lease)。
租约到期、目标变化或安全版本变化时取消。已受理请求按
[Broker 提交边界](lld/action-broker.md#8-预测控制确认与闭环)处理，取消不撤销已发生效果。

### 5.6 感知—运动闭环

设备 I/O 采用“预测—动作—反馈”：

```text
SensorSample -> StateEstimate -> ActionIntent -> predict if applicable
             -> selection -> recheck -> Broker / Adapter / Safety -> actual command
Matching active Prediction + real feedback -> prediction error
Independent readback / evidence -> Broker -> Receipt
```

每个 sample/command 带 source、clock/sequence、quality、uncertainty、
calibration 和 revision。预测相符不等于动作完成。Broker 只能依据独立回读
或该动作合同认可的独立证据记录 `CONFIRMED`。

操作合同决定是否必须先有预测。[Sensorimotor](lld/sensorimotor.md#81-预测角色与用途)
记录适用预测或缺失原因。缺少可选预测时仍须按原判据确认，不能把没有
误差数据当作预测准确。比较继续握持和就近放置时，两种方案都从同一组
真实观测出发。即使选中放置方案，模拟的桌面支撑也不能代替真实读数。

平台采集的 I/O 反馈经校验后分流，分别用于回读确认、快环输入和认知
注意力。独立保护、关键控制输入、物理确认和终态交付不依赖注意力。
AIC-3 用确定性规则处理普通观测。这条分流链路中，神经网络只能替换
普通观测的注意力选择与排序。其他角色仍按 [§4.2](#modular-upgrade) 升级。
详细边界见 [Sensorimotor LLD](lld/sensorimotor.md#51-模块化反馈与注意力) 与
[可观测性 LLD](lld/observability.md#71-aic-3-分路观测)。

Zephyr 强调低延迟本地反馈；Linux/Windows 还可加入视觉、音频、GUI、
process/filesystem/model 与 peer feedback。

### 5.7 记忆、情感与适应

AI Core 使用分离记忆：

- Sensory Buffer；
- Working Memory / Global Workspace；
- Episodic Memory；
- Semantic Memory；
- Procedural Memory，保存操作步骤、规则版本及参数引用；
- World Model；
- Affect Tag；
- Audit/Evidence。

情感模块定义 valence、arousal、urgency、uncertainty、energy pressure、
interaction relevance 等有界内部状态。感受影响当前注意力和是否求助慢环，
也能调节验证强度和交互语气。事后，它可以影响哪些经历优先巩固。语气不表示
服从。感受不能授权、确认动作效果、修改安全判据或删除证据。

没人布置任务时，设备也可能长期重复熟悉的工作。无聊逐渐积累，促使它
另找事情做。它想起几次杯子打滑，开始关注滑动前的触觉变化和电机负载。
好奇把探索指向这个具体问题。如果在未参与练习的同类案例中，它确实能
更早识别打滑且误报没有增加，这才是可核验的[学习进展](terminology.md#term-learning-progress)。
取得进展本身有正价值，即使设备并不无聊，也可以想继续练习。

两次选择之间靠[学习反馈](terminology.md#term-learning-feedback)联系：
AI Core 把实际结果对自身需要和目标的影响分别记为奖惩线索。负载如预期
升高，预测很准，结果仍可能不利。新图案带来的意外不等于伤害。下次
遇到类似处境时，设备可以据此提前考虑别的方案。

完整接口见 [存储/记忆 LLD](lld/storage-memory.md) 与
[Affect/Drive LLD](lld/affect.md)。AI Core 的状态机、接口、负测与实现
顺序见 [AI Core LLD](lld/ai-core.md)。

## 6. Device Control 与 Action Broker

AI Core 只调用统一 Device Control API：

```text
device.describe()
app.discover/install/start/stop/uninstall()
file.list/read/write/search/move/delete()
process.exec()
comm.publish/query/request()
store.get/put/delete()
artifact.stage/verify/promote()
io.acquire/read/write/release()
power.request/release()
factory.submit/inspect()
device.update/rollback()
```

未实现能力返回 `UNSUPPORTED`，不得静默成功。

正常执行路径如下：

1. schema、版本、sender、目标校验；
2. goal origin、Experiment/production profile 与目标有效性检查；
3. principal + capability + scope 交集；
4. CPU/内存/功耗/模型/网络/外发预算；
5. 风险级、当前 profile 和预批准 envelope；
6. 登记 `ACCEPTED`，调度复核通过后进入 `RUNNING`，再交给平台隔离执行；
7. 按[回执状态机](lld/action-broker.md#6-receipt-状态机)结算；
8. 来源、输入摘要、产物、资源使用和审计。

可能产生副作用的动作，在确认受理、交出执行权和通知终态前，必须分别
[持久化对应状态](lld/action-broker.md#61-aic-3-持久化与调度边界)。

Experiment Profile 中预批准的动作无需逐次 Owner 命令或确认；Broker 只检查
请求是否仍在 profile 包络、额度、设备区域和有效期内。Production Profile
不得继承实验能力或开放网络策略。

继续沿用：

- `ACCEPTED` 只表示已受理，不表示完成；
- [取消请求](lld/action-broker.md#6-receipt-状态机)不等于动作已进入 `CANCELLED`，也不撤销已发生的效果；
- 回执终结不证明工作已停止。尚未确认清理的资源继续占用[执行额度](lld/action-broker.md#91-执行额度与清理)；
- `effect=UNKNOWN` 的非幂等动作不自动重试；
- I/O 成功需要真实 readback 或明确契约，不能只看函数返回。

## 7. 基本系统服务

| 服务 | 责任 |
| --- | --- |
| App Manager | 已验证操作目录、实例启停、健康与恢复 |
| Communication | Zenoh、状态、任务、回执、重连 |
| Storage | config、KV、对象、产物、审计 |
| Memory | 工作记忆、经历、检索、删除、来源 |
| Cognitive State | Workspace、Attention、World Model、Prediction Error |
| Affect/Drive | 有界感受、驱力和冲动，向 AI Core 提供奖惩线索 |
| Sensorimotor | sample/state/prediction/feedback/effector closed loop |
| Update | 验签、A/B、stable/rollback |
| Capability | 真实设备接口、实例、健康 |
| Resource | CPU/内存/功耗/模型/Factory 配额 |
| Safety Gateway | 输出状态、限幅、停止、驱动提交 |

服务通过窄契约通信，不形成万能 manager。Factory 是 Full AI Core 组合操作形成的能力，不属于基本系统服务。

## 8. 平台 Profile

| 能力 | Zephyr Core-Lite | Linux Full | Windows Full |
| --- | --- | --- | --- |
| 常驻 AI Core | CL-1 提供本地快环，CL-2 另协调远端慢环与能力发展 | 快环、慢环、记忆巩固和能力发展 | 快环、慢环、记忆巩固和能力发展 |
| 快环/慢环 | 快环必选；慢环可通过受控远端模型异步运行 | 本地/远端慢环 | 本地/远端慢环 |
| Sensorimotor | 有界本机传感/输出闭环 | 多模态+OS/网络/工具 | 多模态+OS/网络/工具 |
| 记忆 | bounded buffer/episodic | 分层 memory/index | 分层 memory/index |
| Affect/Drive | compact deterministic vector | 完整有界 state/adaptation | 完整有界 state/adaptation |
| App | 首批分别验证 WAMR/Wasm 与 Lua；Lua 是后续模型生成/替换行为的目标运行面，仍按实测裁决 | 首批验证隔离的 Linux 原生进程，其他运行时待评审 | Wasm/process/service/sandbox，后续批次 |
| Shell/命令 | 默认无 | 有，受控 | 有，受控 |
| 文件 | 固定分区/窄路径 | workspace + 批准路径 | workspace + ACL 路径 |
| 编译/EDA/CAD | 无 | 可用 | 可用 |
| Zenoh | pico | native/binding | native/binding |
| Factory 组合能力 | 不运行完整设计链；可向受控远端模型请求 Lua/App 候选并在本地验证 | 按已部署的操作提供 | 按已部署的操作提供 |

### 8.1 Zephyr Core-Lite

MCU AI Core 是轻量调度器，不是在 MCU 上移植完整桌面 Agent：

- 设备模型、App、策略和固定工具表；
- 确定性规则 + 可选小模型/受控远端规划；远端慢环是预期产品能力，
  但 AIC-3 验收不依赖模型；
- 受限 App。Lua 用作模型生成低风险行为候选的实验运行面；首批仍分别
  验证 WAMR/Wasm 与 Lua，产品支持的运行时与实例数按实测裁决；
- 无任意 shell、任意文件系统或私钥读取；
- 有界上下文、观测和结果记忆；
- Zenoh-Pico 能力/状态/任务/结果；
- Experiment Profile 中可开放实验网段出站，但仍记录模型输入类别、字节、
  token/费用与结果，不得暴露生产凭据；
- 模型或云失效时保留固定功能。

设备能力可分为独立 `CL-0 Control`、`CL-1 Agent-Lite`、
`CL-2 Edge Agent`；其中只有 CL-1 及以上包含本地 AI Core 协调，接口存在
不表示已实现相应层。

Zephyr 的 CL-2 表示本地对远端模型的异步协调，不表示模型常驻 MCU。
模型生成代码不得直接覆盖 active instance；必须进入 candidate、隔离
验证、实验 trial 和安全边界切换，失败时回滚。Lua 不得生成或替换独立保护与
底层控制、host、driver 或 Safety。

### 8.2 Linux Full

完整 Agent 节点提供受控文件、命令、编译、测试、模型和开发工具。生产
Tool Runtime 至少叠加：

- PID/user/mount/network namespace；
- Landlock 文件限制；
- seccomp 或等价 syscall policy；
- cgroup CPU/内存/I/O/PID 限额；
- `no_new_privs`、最小用户、独立 workspace。

Landlock 官方文档指出，没有 `no_new_privs` 时 setuid/setgid/file capability
可能形成 confused deputy。不能只做路径字符串检查。

### 8.3 Windows Full

Windows 基线：

- 低权限 service identity；
- Restricted Token 与 capability；
- Job Object 的进程树、内存、CPU、时间限制；
- AppContainer/LPAC 文件、注册表、网络、设备、进程隔离；
- 高风险工具使用 Windows Sandbox、Hyper-V 或 container。

若只启动普通子进程，必须标为 `development-only`，不能宣称与 Linux
Full 同等隔离。

### 8.4 Experiment Profile

Experiment Profile 是跨平台的显式运行态，不是 development-only 的代名词。
它可用于给自发目标、模型生成 App、开放实验网络和有界物理工作更宽的
policy，但必须同时固定：

- 专用实验设备/身份、激活时段、撤销方式和独立 e-stop；
- 可读写的数据类别、模型/网络端点、工作区与保留周期；
- Lua/LuaJIT/Wasm 等动态 App 的静态检查、运行时限制、资源与回滚策略；
- 允许的 I/O channel、workcell、区域、能量、速度、数量和停止条件；
- `PHYSICAL_PROCESS` 和 `REPLICATION` 实验动作的 envelope permit；每次动作仍产生独立 Action/Receipt，
  不要求逐次人类批准，但 permit 到期、撤销或 Safety 失效立即停止新动作；
- 生产 Profile 永远不能继承实验 grant、实验 stable slot、实验数据或模型
  endpoint；转入生产必须重新验证、部署与审批。

## 9. App 与运行时

App 是受管软件单元，可以独立运行、提供零个或多个 `Operation`，并发布已声明的
状态与事件。运行时适配器支持各平台的进程或虚拟机。本机基础服务和 App 提供的操作
均受 Action Broker 管理。操作声明、宿主能力需求和实际授权分别记录。操作声明包含
简短的 UTF-8 `description`，供 AI Core 在发现操作时理解用途、适用条件和重要副作用。

```text
AI Core -> ActionRequest -> Action Broker -> App Manager -> Runtime Adapter -> App
AI Core <- ActionReceipt <- Action Broker <- 实例状态与执行证据
```

Linux 和 Zephyr 共用 App 数据模型、管理 API 和生命周期规则。平台差异由宿主内部
函数表和运行时适配器承接。交付服务管理版本资格，App Manager 管理运行实例，Broker
管理动作准入和回执。AI Core 可以根据自发目标请求生成、调用、启动、停止、
替换或回滚普通 App。是否允许自动 trial/晋升由当前 profile 和独立验证策略
裁决。[受保护系统 App 的维护](lld/app-manager.md#protected-system-app)需要独立授权，
实验自动晋升不能替换它。模型不直接修改 active bytes。共享类型、接口原型及首批方案见
[App Manager LLD](lld/app-manager.md)。

取消一次 Operation 不授予停止常驻 App 的权限。即使后端不支持协作取消，
也只有符合[实例停止策略](lld/app-manager.md#13-停止取消与未知)且另获 Broker
授权，才能停止实例。Windows 在 AIC-8 按同一[运行时接口](lld/app-manager.md#6-平台兼容层)对拍。

## 10. 身份、能力与信任

身份至少分为 `OWNER / DEVICE / AI_CORE / APP / PEER / FACTORY /
BUILDER / WORKCELL`。`FACTORY` 是能力 profile，不是自动可信身份。
App 提供的 `Operation` 以宿主绑定的 App 实例身份执行。
`OWNER` 是治理与接口身份，不是运行时 `AI_CORE` 的上级命令源；Owner
请求、peer 请求和 AI Core 自发目标只在 goal origin 上不同。

Capability 描述：

```text
class: filesystem | process | network | gpio | pwm |
       camera | display | audio | eda | cad | build |
       test | fabricate
operation: read | write | execute | start | stop | allocate
resource: path/channel/endpoint/toolchain/workspace
constraints: size/timeout/budget/safety-zone/dry-run
health: usable | degraded | unavailable
evidence: version/digest/measurement/attestation
```

业务目标可以变化，能力必须由平台真实测量和暴露。Factory 能力须提供
工具版本、健康探针、构建结果和可重复验证，不能只靠自我声明。

目标信任链：

1. 不可变首启或 MCUboot/Secure Boot；
2. 设备身份私钥位于受保护硬件/TEE/安全存储；
3. 私钥只在受保护的签名与身份边界内使用；
4. 控制核只暴露受限验签/签名请求；
5. 更新、构建、复制和配对均可追溯。

## 11. ActionRequest 与动作类别

```text
ActionRequest
  request_id / parent_goal_id
  goal_origin / experiment_profile_ref
  requester / target_device
  service / operation / capability
  arguments_digest / scope
  resource_budget / deadline
  idempotency_key / effect_class
  approval_policy / expected_outputs
```

```text
ActionReceipt
  request_id
  state = ACCEPTED | RUNNING | SUCCEEDED | FAILED | CANCELLED
  result
  effect = NONE | CONFIRMED | UNKNOWN
  source
  artifacts / errors / resource_usage / retryable
```

`UNKNOWN` 只允许出现在 `effect`；ActionReceipt 不存在 `state=UNKNOWN`。
`retryable` 由 `idempotent`、Adapter 合同、已知提交点和恢复策略共同决定，
不能从 `effect=UNKNOWN` 自动推导。

[动作类别](terminology.md#term-action-level)使用 [`ActionRequestV1`](lld/action-broker.md#4-公共与扩展数据类型)
的 `level` 名称，不随提案来自快环还是慢环而改变。策略另按具体目标、参数和效果类别计算
[风险分组](terminology.md#term-risk-class)（`risk_class`）。两者都不授予执行权。

| 动作类别（`level`） | 管理边界 | 示例 |
| --- | --- | --- |
| `OBSERVE` | 只读观察 | 状态、列表、诊断 |
| `WORKSPACE` | 隔离工作区计算 | 编辑、编译、仿真、CAD |
| `MANAGED_SYSTEM` | 受管软件生命周期 | App、配置、更新 |
| `DEVICE_IO` | 有界设备 I/O | GPIO、相机、音频、受限执行器 |
| `PHYSICAL_PROCESS` | 物理工艺与试验 | 烧录、装配工具、供电/复位 |
| `REPLICATION` | 复制并启用新设备 | 造板、组装、身份注入、复制 |

在 Production Profile 中，`OBSERVE`、`WORKSPACE`、`MANAGED_SYSTEM` 和
`DEVICE_IO` 可在长期策略内自动化。`PHYSICAL_PROCESS` 和 `REPLICATION`
需要独立工作单和具体授权。

在 [Experiment Profile](terminology.md#term-experiment-profile) 中，`PHYSICAL_PROCESS`
和 `REPLICATION` 仍必须有已批准的实验 [permit envelope](terminology.md#term-permit-envelope)、
专用区域、急停、数量/能量预算和独立停止面。在该许可范围和有效期内，AI Core
可自发选择并逐次执行动作，无须 Owner 逐次下命令或确认。profile 或 permit
过期时，立即拒绝所有新动作。

## 12. 存储、记忆与审计

| 域 | 内容 | AI 可见性 |
| --- | --- | --- |
| Identity | 设备公钥/策略锚 | 不读私钥 |
| Policy | 治理/Experiment 授权、风险级、预算 | AI 通常只读；不得改写 |
| App | candidate/stable/manifest | 按权限 |
| Sensor Buffer | 最近传感、序列、quality/uncertainty | 当前认知轮 |
| Working Memory | CognitiveFrame、goal origin/commitment、plan、active receipt | Agent 读写，严格有界 |
| Episodic | 经历、动作、因果和来源 | 同意/删除/分类 |
| Semantic | 实体、关系和可验证知识 | 来源/版本/撤销 |
| Procedural | 操作步骤、规则版本和参数引用 | 按版本读取，实际执行仍经 Broker |
| World Model | 状态转移、预测误差和校准 | 版本化 |
| Affect Tag | valence/arousal/novelty 等派生标签 | 与父记忆绑定 |
| Artifact | 源码、二进制、EDA/CAD、报告 | 内容寻址 + 权限 |
| Audit | 动作、拒绝、回执、归属 | App 不可改 |
| Secret | 云凭据、签名请求、制造令牌 | 只经窄 broker |
| Experiment Data | profile/epoch、模型调用、App candidate/trial、实验动作与结果 | 独立数据域；不得回流生产 |

采集不等于保存/上传；MCU 只保留有界环和摘要；Secret 不进入模型上下文。

## 13. Zenoh 通信

### 13.1 采用方式

- Full profile 使用 Zenoh native/C binding；
- Zephyr 使用 zenoh-pico；
- 首期 client + 显式 locator + router relay；
- 不依赖组播发现；
- 固件、源码、PCB、CAD 等大产物不内联消息。
- Experiment Profile 可开放实验网段用于远端模型/编程，但模型调用仍
  绑定 data class、预算和 Broker 入口；开放网络不改变 Zenoh 的 peer 权限。

2026-11-26 调研核实 Zenoh / zenoh-pico 1.10.2；TLS、资源和兼容矩阵仍须
在实现批次重测并 pin。

### 13.2 窄键空间

```text
entelea/<fleet>/<node>/presence
entelea/<fleet>/<node>/descriptor
entelea/<fleet>/<node>/capabilities
entelea/<fleet>/<node>/state
entelea/<fleet>/<node>/apps
entelea/<fleet>/<node>/telemetry
entelea/<fleet>/<node>/intent
entelea/<fleet>/<node>/task/<task_id>
entelea/<fleet>/<node>/receipt/<request_id>
entelea/<fleet>/<node>/artifact/<digest>
entelea/<fleet>/<node>/factory/capabilities
entelea/<fleet>/<node>/factory/job/<job_id>
entelea/<fleet>/<node>/factory/receipt/<job_id>
```

不使用单个 `/**` 兜底 queryable。控制消息携带应用层信封：

```text
Envelope = version + type + sender + target + seq +
           issued_counter + schema + payload_digest +
           payload + signature
```

Zenoh 是发现、路由和传输，不是授权来源。router ACL 与应用签名、目标、
seq、schema 和幂等检查同时存在。

### 13.3 协作

设备可发现能力、发布 offer、传任务和产物引用。接收节点仍必须走自己的
`AI Core -> Action Broker -> capability/safety` 判定。对端消息不能直接
执行 App、命令、I/O 或 Factory。

Telemetry 可以 best effort；控制动作和 Receipt 必须有幂等键、可见状态
和对账。断网时本地安全与固定功能继续运行。

## 14. Full Agent 文件与命令能力

### 文件工具

只在工作区/批准路径内 list/read/write/search/move/delete，并提供 diff、
快照、摘要和恢复。模型不得凭文本把路径扩大到 home/root/凭据目录。

### 命令工具

- 独立工作目录和环境；
- executable/argument policy；
- stdout/stderr/exit/timeout；
- CPU/内存/进程树/网络/文件限制；
- 全量参数、结果摘要和审计；
- 取消独占命令时，阻止新提交并终止该命令的完整子进程树。

删除、提权、凭据、签名、部署、硬件和制造属于高风险级，不进入默认 shell
capability。

## 15. Factory 数字设计

Factory 是 Full AI Core 组合受控 App Operation 与平台内建适配器实现的设计能力，不另设
系统服务、运行时或统包权限。每步由 Action Broker 独立判权，独立验证、试用、晋升仍归交付链：

```text
Self Goal / External Request
 -> Accepted Requirements
 -> Software/Firmware
 -> Schematic/PCB
 -> Mechanical/Enclosure
 -> DRC/ERC/Simulation/Test
 -> BOM/HBOM/SBOM/ML-BOM
 -> Signed Build Artifacts
 -> Approved Workcell Job
 -> Test/Provision/Accept or Reject
```

目标覆盖：

- 源码、固件、设备树、构建和测试；
- 原理图、PCB、DRC/ERC、Gerber/drill/BOM；
- 结构件、外壳、连接器、散热和制造模型；
- DFM、仿真、装配检查和自测脚本；
- 软件、硬件、ML/crypto BOM 与替代件；
- 产物来源、builder/toolchain 和验证报告。

候选工具：

| 域 | 工具候选 | 自动化接口 |
| --- | --- | --- |
| 软件/固件 | GCC/Clang、CMake、Ninja、Zephyr | CLI + 结构化结果 |
| 电路/PCB | KiCad | ERC/DRC/Gerber/drill/BOM |
| 结构件 | FreeCAD、OpenSCAD | headless Python/console/CLI |
| Agent 编程 | 已固定来源/许可证的 harness | Workspace/Tool adapter；可服务 Full 节点及受控 Zephyr 远端请求 |
| 证明 | SLSA、in-toto、CycloneDX | attestation + BOM |

调研确认 KiCad CLI 支持 headless BOM、Gerber、drill、ERC/DRC；FreeCAD 支持
console/headless Python API。具体版本和完整自动化覆盖仍需实验。

FactoryJob 至少包含：

```text
FactoryJob
  requirement / target_profile
  goal_origin / execution_profile
  architecture_constraints / safety_constraints
  allowed_tools / resource_budget
  output_contract / verification_plan
  artifact_repository / approval_level / lineage
```

Factory 可以根据自发 Goal 或已采纳外部请求生成候选，但不能修改可信验收
标准或读取产品签名私钥。Production App/物理工作仍要求相应独立授权；
Experiment Profile 中模型生成的低风险 Lua/App 可由 Update/Delivery
按预批准验证策略自动试用、晋升和回滚，Factory 不自行改变 stable。
Zephyr 不运行完整 Factory，只可请求远端 ProgrammingAdapter 生成候选并
在本地隔离验证。

产物图记录 builder id、工具版本、命令、输入/输出 digest、materials/products
关系、测试、签名者和批准政策。in-toto/SLSA/CycloneDX 是格式候选；它们
证明来源，不证明产物天然安全。

## 16. 具身 I/O 扩展

新 I/O 生命周期：

```text
需求 -> 接口/电气/机械模型 -> PCB/结构/驱动设计 -> 制造
     -> 安装 -> 枚举/自描述 -> 供电与安全检查 -> 校准
     -> 能力注册 -> 试用 -> stable capability
```

每个模块自描述 power、热、机械、通信、驱动、最大输出、互锁、自检、
校准、退役、BOM 和来源。AI Core 规划动作，Actuation Gateway 才提交：

- 安全控制器先检查状态、限幅和预算；
- e-stop、互锁和能量切断独立于模型；
- 无真实 readback 不报 `CONFIRMED`；
- 试用期物理暴露不可通过软件回滚消除。

## 17. 长期目标：自组装与受控复制

| 阶段 | 目标 | 物理边界 |
| --- | --- | --- |
| E0 Self-Monitor | 诊断、恢复软件服务 | 无制造 |
| E1 Self-Upgrade | 设计/构建/试用软件 | 数字产物 |
| E2 Self-Design | 设计 I/O、PCB、结构和固件 | 数字设计 |
| E3 Bounded Fabrication | 在实验 permit envelope 内提交已验产物 | 专用 workcell + 数量/能量/时间边界 |
| E4 Bounded Assembly | 自主编排烧录、装配、测试和校准 | 实验 region + permit envelope + 互锁 |
| E5 Bounded Replication | 复制有限数量的验证设备 | 独立 permit |
| E6 Long-term Embodiment | 自维护、自扩展制造闭环 | 新独立安全/治理评审 |

## 18. 制造与复制的约束

E3–E5 在 Experiment Profile 中可以由 AI Core 自发选择，无须逐次 Owner
命令；Production Profile 仍要求相应工作单、operator 或独立治理批准。
E5/E6 是长期目标，不是本轮实现。复制必须：

1. 为每个子设备生成唯一身份和私钥，禁止复制父密钥；
2. 不复制或修改安全启动根、控制核和审计策略；
3. 有实例、材料、能耗、时间和费用硬上限；
4. 保留 recipe/toolchain/parent/provenance；
5. permit 可撤销、过期和停止；
6. 装配/烧录 unknown 不重放；
7. 所有新实例可发现、可审计、可停用；
8. 复制机制不能直接访问其他制造端点。

## 19. 目标目录

以下只作规划，不提前创建空目录。[开发环境与目录规范](development-layout.md)规定 SDK、环境、
测试、第三方源码和构建产物的位置、版本管理与隔离边界。

```text
framework/
  common/           # result, time, digest, schema and ownership contracts
  control/          # identity, capability, Action Broker, receipt
  ai_core/          # workspace, attention, fast/slow, memory, affect
  system/
    app/
    comm/
    storage/
    memory/
    update/
    observability/
  execution/
    task/
    resource/
    safety/

platform/
  linux/
  windows/
  zephyr/

factory/
  forge/
  tools/            # build, EDA, CAD, simulation, workcell
  contracts/
  workcells/

protocol/
  cddl/
  schemas/
  keyspace/

products/
```

## 20. 数据模型

公共基础类型、结果码、显式编码和未知值规则以 [Common LLD](lld/common.md)
为准。CDDL 定义跨语言领域语义；Full profile 可提供 JSON 投影，Zephyr 使用
CBOR。每个领域仍由所属 LLD 定义 canonical payload 和信任边界。
首批：

1. DeviceDescriptor
2. CapabilityManifest
3. [`ModelCapability`](terminology.md#term-model-capability)（模型实现的功能描述，不是执行授权）
4. AppManifest / AppVersionRef / AppInstanceRef
5. AppOperationDecl / AppEventDecl
6. Goal / GoalOrigin / Commitment / Plan
7. ExperimentProfile / PermitEnvelope
8. ActionRequest / ActionReceipt
9. SensorSample / StateEstimate / Prediction / Feedback
10. CognitiveFrame / AttentionItem / AffectState
11. MemoryEntry / MemoryQuery
12. ArtifactDescriptor / Attestation
13. PeerOffer / Task
14. FactoryJob
15. ProvisioningRecord
16. ReplicationPermit（仅 E5）

协议版本化；未知字段、类型和版本必须 fail-closed 或使用明确投影。

## 21. 实施批次

### AIC-0 设计冻结

确认总架构方向与首批闭环方案。Windows 生产隔离、EDA/CAD 接入和物理工作单等细节由对应批次确认，不阻塞 AIC-3 软件合同。

### AIC-1 共同控制合同

从 [Common 公共结果合同](lld/common.md#3-公共结果码)和
[Action/Receipt V1 设计](lld/action-broker.md#4-公共与扩展数据类型)开始：
Common 只冻结结果码及基础表示，Action Broker 冻结 Receipt 的领域状态、
合法组合和迁移。先交付公共状态合同及宿主正负测试，再按批引入
DeviceDescriptor、CapabilityManifest、身份与执行约束。本阶段不接入生产
Broker、OS 执行器或硬件；不兼容旧包或旧 ABI。

宿主按 [Broker 的取消验收用例](lld/action-broker.md#121-aic-1-取消迁移的宿主用例)核对两条取消迁移。
尤其要覆盖已进入 `RUNNING`、尚未实际提交的请求，区分取消与派发失败。

### AIC-2 Cognitive/Sensorimotor 数据合同

SensorSample、StateEstimate、Prediction/Error/Feedback、CognitiveFrame、
AttentionItem、Goal/Plan revision 和 Affect snapshot。先只做 host schema、
序列化、状态 mismatch 和闭环负测，不接 OS/硬件。
按 [Sensorimotor 验收](lld/sensorimotor.md#18-验收)检查候选与预测的
关联、必需与可选缺失、命令改变和独立回读，覆盖已采纳步骤的失效。

### AIC-3 首批平台与运行时验证

2026-12-02 确认首批验证覆盖 Linux 和 Zephyr。以 AIC-1/AIC-2 的共同控制和
感知合同为基础，接入最小的 App 生命周期、授权、I/O 网关和回执。Linux 快环
验证用确定性规则从设备状态发起动作。验证可在慢环、模型和 Zenoh 离线时完成。
Linux/Zephyr 平台细节分别见
[Linux LLD](lld/linux.md) 与 [Zephyr LLD](lld/zephyr.md)。

2026-12-03 确认首批参考平台：Linux 仍使用 RK3576 ARM64 开发板；Zephyr 改用
[ESP32-S31 开发板](lld/zephyr.md#12-负向测试与验收指标)作为开发和真机验收基线，
ESP32-P4 不再纳入本轮开发与验证。

| 平台 | 首批运行时 | 验收范围 |
| --- | --- | --- |
| Linux / RK3576 | 隔离的原生进程 | App 可独立运行并暴露 Operation。调用 App 后，由宿主以 App 实例的可信身份代理 I/O 请求，经授权与平台安全网关驱动低风险夹具。用独立硬件输入确认物理输出，并关联请求、回读和回执。 |
| Zephyr / ESP32-S31 | WAMR/Wasm 与 Lua 分别验证 | 用行为等价的 App 对拍授权读写、拒绝、回读、资源超限、停止和恢复。先在 `native_sim` 核对软件语义，再用同一参考板、外设、负载和测量方法收集真机数据。两种运行时可分别构建测试镜像。 |

三条路径共用常驻发布 `status`、暴露 `set_output(enabled: bool)` 的测试 App 合同；先用假后端和 `native_sim` 核对语义，再执行获准的真机用例。统一覆盖正常、越权、回读缺失、遥测满载、取消超时和重启对账。越权请求不得改变输出。提交后效果可能已发生且缺乏有效回读时，回执
记录 `effect=UNKNOWN`。各平台共用模块化反馈语义：观测保留可信来源、序号、时基、
时间和有效性，可关联请求。用普通遥测洪峰验证关键反馈和终态仍可查询；为将来
规则与神经网络的注意力策略对拍保留有界输入和版本记录。首批不要求部署神经网络。

首批记录各运行时版本、配置、冷启动、Flash 与适用的 SRAM/PSRAM、堆栈和内存峰值，
以及请求到独立回读的 p99 和最大延迟。分别测量程序、宿主调用和物理输出的停止耗时；
Lua 另记宿主 C 调用的停止表现。复位阈值见 §25，不与物理输出停止时限混用。
真机前置条件见 [§25](#25-决策与实施边界)。按同板证据另行裁决 Zephyr 产品保留 Wasm、Lua 或两者。

此批只建立动态 App 与受限动作的底线；不让模型、Zenoh 或外部服务成为
通过条件。AIC-3 模型关闭时的验证结果不代表 Zephyr 已实现远端慢环，也
不改变后续 AIC-4 的产品需求。

### AIC-4 Slow Loop + ModelAdapter

按角色验证语言、搜索和世界模型的异步结果、过期拒绝、预算、取消与工具调用。
Zephyr 使用受控远端调用的有限协调器，Linux/Windows 可本地或远端运行。
Slow Loop 可以按自发目标请求模型生成候选。模型调用本身和选用方案后
产生的受控动作分别由 Broker 裁决，调用成功不代表采纳方案。
按 [AI Core 验收](lld/ai-core.md#18-验收)替换规则、有状态异步和故障
三种实现，验证候选推演隔离、换版与影子评估。算法输出可以不同，采集端、
价值评估消费者和 Broker 合同不得因替换而改写。
先在隔离实验 workspace 验证，不写 Safety 策略或授权规则；断连时固定功能
独立运行。

### AIC-5 分层记忆与 Affect

验证分层记忆、世界模型、巩固和删除传播。用规则与获准经历回放检查
内感受如何产生冲动、目标如何取舍、学习反馈如何归因。情感关闭或损坏
时，快环与独立保护仍工作。不要求在线训练或特定模型。

### AIC-6 App 与存储统一

多 App、统一包/试用、对象/产物/Memory 后端和 SecretStore。加入模型生成
Lua/App 的 provenance、候选验证、Experiment Profile 自动 trial/promotion、
安全边界 cold switch 与回滚合同。

### AIC-7 Zenoh

descriptor/capability/state、task/receipt、Artifact URI、签名和重放防护。
增加 peer observation/frame，不允许对端直接执行本地动作。

### AIC-8 Windows Full

服务、文件/命令、Restricted Token、Job Object、AppContainer/Sandbox，
并对拍 Linux 合同。

### AIC-9 Zephyr Core-Lite

以 AIC-3 在同一参考板上的 WAMR/Wasm 与 Lua 对拍证据裁决 Core-Lite 的产品运行时，
再推进受限 App、Zenoh-Pico、异步远端模型适配、模型生成 Lua 候选和更新。
Fast Loop、Working State、sensor feedback 必须独立于慢模型运行。

### AIC-10 Factory 数字设计

软件、KiCad、FreeCAD/OpenSCAD、DRC/ERC、构建、测试和证据图。
Slow/Development Loop 可以根据内部目标或已采纳的外部请求产出候选；Zephyr 只通过
受控远端编程服务生成 App 候选，完整工具链仍由 Full 节点承载。
不新增 Factory 运行时，不替代设备控制。

### AIC-11 具身扩展

I/O/driver/calibration、readback、烧录/试验/装配适配器和安全 workcell。
Experiment Profile 可使用预先批准的区域/能量/数量/时间 envelope 允许
AI Core 自发实验；Production Profile 保持具体工单和独立审批。

### AIC-12 复制研究

身份、permit envelope、lineage、上限、停止、撤销、逃逸和 unknown 负测；
仅在专用实验边界研究无人值守动作，未通过独立政策和硬件评审前不进产品。

## 22. 验收重点

### AI Core/Control

- 模型不能自造 principal/capability；
- Fast Loop 在 Slow/model unavailable 时维持已批准固定功能；
- Slow 输出携带 goal/state/safety/capability revision，stale 结果拒绝；
- Workspace overflow、attention bias 和 Affect 不改变 capability；
- Sensor prediction 误差不会伪造 Receipt/CONFIRMED；
- 每个动作均经过 Broker；
- prompt/tool 注入不能扩大权限；
- crash 后从 Receipt 恢复；
- `effect=UNKNOWN` 的非幂等动作不自动重试；
- 模型离线时确定性服务正常。
- self goal 与 Owner/peer external request 使用同一仲裁；来源不改变 capability。
- 请求可被接受、拒绝、延期或协商，拒绝原因可追溯。
- 正式收到的普通请求在多轮落选后仍可查询。满载时验证有效撤权、急停、
  关键回读和终态交付均不等待注意力。

### Full 平台

- 文件路径/symlink、进程树、网络、凭据和私钥拒绝；
- CPU/内存/PID/output/time 预算；
- Linux/Windows 同一 Action 语义；
- development/production profile 不混称；
- Experiment/Profile grant、网络策略和实验 stable slot 不进入生产。

### Zephyr

- RAM/flash/栈/线程/队列实测；
- Fast/Slow/Workspace/Affect 的过载与失效降级；
- 无 shell/任意文件；
- WAMR/Lua 停止、配额和恢复；
- 远端模型调用可取消、限流、验证 data class，断网不阻塞固定功能；
- 模型生成 Lua candidate 只能 shadow/trial/cold-switch，无法修改运行中的
  实例、宿主或独立保护与底层控制；
- 网络、模型、存储失效或 Experiment Profile 撤销时明确降级。

### Memory/Affect

- Working/Episodic/Semantic/Procedural/World Model 域隔离；
- source/consent/delete/consolidation/restore 负测；
- 记忆中的操作步骤和参数引用不授予执行权限。新 App 版本经过验证、试用和晋升，支持回滚；
- Affect off/stale/high 的安全拒绝结果不变；
- model text 不能直接写 Affect、semantic truth 或 approval。
- 对照持续负担与已恢复两组经历，检查恢复目标、计划变更和承诺处置。
  对照有效练习、纯噪声和休息，检查探索动机与实际进展是否分开记录。
- [痛觉有效性对照](lld/affect.md#pain-evaluation)分别考察即时避险和从经历
  提前规避的能力。独立保护始终生效，按身体实际状态和正常活动评价，
  不以痛觉读数降低或接受更多请求为成功。

### Zenoh

- 重放、旧 seq、错误 sender/target、未知 schema；
- router ACL + app signature；
- 分区、重连、stale presence；
- task/receipt 幂等和产物 digest 不符拒绝。

### Factory/具身

- DRC/ERC/构建/测试绑定产物 digest；
- Agent 不持私钥、不直连 workcell；
- 装配/烧录有真实 Receipt；
- 新设备身份唯一，无未登记实例；
- permit 过期、数量耗尽和撤销均 fail-closed。
- Experiment permit envelope 可允许无人逐次确认，但不能越设备、区域、
  能量/数量/时间或 Production Profile。

## 23. 跨平台取消与恢复验收

AIC-3 在 Linux 和 Zephyr 上核对下列场景，AIC-8 用 Windows 后端复用同一组
用例。各平台分别提供停止和清理证据，不以进程或虚拟机退出推断外部效果。

| 场景 | 预期 |
| --- | --- |
| 取消常驻 App 已接手的一次调用 | 协作取消成功后，实例仍能发布 `status`。不支持协作取消且只有取消权限时，拒绝请求，不停止实例 |
| 最后一个执行槽的工作超时，清理尚未确认 | 回执可以按合同结算。重启后该槽仍不可用，核实清理后只归还一次 |
| 回执账本冲突或终态写入失败 | 关闭新增有副作用请求的准入，保留对账责任。不得推断终态、通知未持久化的终态或自动重放效果未知的非幂等动作 |

具体断言见 [Broker 验收](lld/action-broker.md#12-验收指标)和
[App Manager 验收](lld/app-manager.md#16-验收与负测)。

## 24. 提案不变量

- AI Core 是软件行为的唯一高层编排面；
- AI Core 可以形成自发目标，Owner/peer 请求是输入而非默认命令；
- Goal source 不授予权限，实验自决仍逐次经过 Broker、profile、Safety 和 Receipt；
- App 管理、操作调用和受控 I/O 请求由 Action Broker 裁决；
- Safety Plane 不依赖模型、Factory 或云；
- capability 取 manifest、policy 和宿主授权交集；
- Receipt 是状态事实，模型文本不是；
- unknown 非幂等动作不重试；
- digest、版本、builder、signer 和 target 绑定；
- Zenoh 不等于授权；
- 生产私钥由受保护的身份与签名组件持有；
- MCU/Linux/Windows 能力不得互相冒充；
- 物理效果由独立回读/安全控制器确认；
- 复制必须身份唯一、数量有限、可撤销和可停止。
- Experiment Profile 的宽权限不能泄漏到 Production Profile；
- 模型生成 App 不得直接修改运行中的实例、宿主、独立保护与底层控制或 Safety；
- 实验网段开放不等于可读取任意数据或越过 egress/data-class policy。

签名不保证良善，模型可能受注入，Factory 可产生恶意候选，物理试用可能
先发生影响，分区无法保证强一致，制造偏差不能全由仿真消除。最终复制还
涉及认证、资源和治理，不能只靠更强模型解决。

## 25. 决策与实施边界

### AIC-3 首批已确认

2026-12-03 确认下列五项方案。本轮首批架构选项已收敛；首批依赖 AIC-1 的动作与回执合同，
以及 AIC-2 的最小观测、状态和反馈语义，不必等待完整认知系统。

| 议题 | 已确认方案 |
| --- | --- |
| App 清单、发现与调用 | 稳定操作 ID；版本与 schema 精确匹配；调用绑定包摘要和实例代际；操作说明必填、上限 256 个 UTF-8 字节；分页限制条数和总字节。共用 C 源级模型与 `AppRuntimeOps`，Linux 用私有 `SOCK_SEQPACKET` 与有界 CBOR，Zephyr 使用各运行时的宿主绑定。[App Manager](lld/app-manager.md#18-首批设计结论与依据) |
| 生命周期与调度 | 预启动一个实例、每实例单个在途调用、异步执行；停止、取消、撤销和 I/O 子请求独立推进；切换版本先确认旧实例停止并清理，再启动新代际。 |
| 身份、授权与回执 | App Manager 管目录与实例，平台发布资源及约束，Broker 分层判权；有副作用的动作 `ACCEPTED`、`RUNNING` 和终态先持久化再对外确认、交付或通知；未知效果对账、不盲重放，迟到证据不改旧终态。[Action Broker](lld/action-broker.md#61-aic-3-持久化与调度边界) |
| I/O 反馈与快环输入 | 模块化采集、分流与读回；关键输入和回执不依赖注意力。首批采用规则，在这条反馈链路中仅允许替换普通观测的注意力选择与排序。[Sensorimotor](lld/sensorimotor.md#51-模块化反馈与注意力) |
| 参考环境与验收 | Linux 为 RK3576 ARM64；Zephyr 为 ESP32-S31，同板分别测试 WAMR/Wasm 与 Lua。共享测试 App 的行为和用例，先测软件语义，再做经授权的低风险真机验收。[AIC-3](#aic-3-首批平台与运行时验证) |
| 自主目标与运行权限 | AI Core 可形成自发目标；外部请求不默认优先。Experiment Profile 用预批准包络放宽实验权限，Production Profile 不继承。 |
| Zephyr 自演化 App | AIC-3 只验证 WAMR/Lua 基线；AIC-4/6/9 逐步加入受控远端模型、模型生成 Lua、独立验证、自动试用、冷切换和回滚。 |

### 实施与真机前置条件

- 实现时固定字段编号、缓冲与队列容量、测试向量及平台配置，不重新打开上述架构选择。
- 真机阶段须记录 RK3576 的具体板型/版本、镜像与内核驱动，以及 ESP32-S31 的具体板型/版本、
  Zephyr 支持状态与工具链版本；同时记录两平台的夹具和负载，并取得真机操作授权。
- ESP32-S31 不沿用 ESP32-P4 的板级配置、实测数据或验收阈值。用新实现的诊断数据定标，
  由所有者确认阈值后再执行正式验收。软件复位、看门狗硬复位与物理输出停止分别测量。

### 实测后裁决

- 根据 Zephyr 同板对拍决定产品保留 Wasm、Lua 或两者，确定 Core-Lite 的最低能力、
  实例数和资源预算。Lua 是模型生成 App 的目标运行面，但只有停止、隔离、
  内存和 host-call 合同实测通过后才可承担自演化；若不通过，Zephyr 必须
  先退回固定 App 或保留 WAMR，不能因产品目标降低证据门槛。
- Linux 和 Windows 的正式运行时集合随各自产品批次冻结。

### 后续批次待决定

- **AI Core 扩展**。冲动的更新参数、价值比较方法、承诺复查和注意力容量
  仍待定标。远端模型选型与预算、计划失效容差、状态估计与预测误差、
  学习进展的指标与样本门槛、分层记忆及数据治理随对应批次冻结。
- **平台与交付**。Linux/Windows 生产隔离、设备身份和安全启动/attestation、按需启动、多实例路由、App 数据迁移、试用与回滚。
- **跨设备协作**。Zenoh 拓扑、TLS 和端点策略、应用签名、消息格式与对端请求裁决，以及产物、记忆和凭据共享边界。
- **App 自演化与 Factory**。Lua/App 自生成属于受控 Development 能力，
  Factory 只提供可用工具组合。编程后端保留 DeepSeek 选型，不继承旧
  harness；模型/API 版本、隔离、实验出站、独立验证、自动试用和生产发布
  随对应批次分别验证。
- **具身扩展与复制**。实验 permit envelope、独立停止、实验区域和
  数量/能量/时间上限与 Production Profile 分离。

## 26. 调研依据

- Zenoh 1.10.2 已发布；zenoh-pico 面向 constrained C/Zephyr；router 支持 ACL。
- Windows AppContainer 按 capability 限制文件、注册表、网络、设备和进程；
  Job Object 约束进程树、内存、CPU、优先级和时间。
- Linux Landlock 可限制文件与 namespace；官方建议评估 `no_new_privs`。
- WAMR 面向受限设备 Wasm 沙箱；TFLM 使用受限 tensor arena。
- KiCad CLI 支持 headless ERC/DRC、BOM、Gerber、drill。
- FreeCAD 支持 `FreeCADCmd`/console Python API。
- DeepSeek 官方 Chat Completions 与 OpenAI 兼容协议可承载模型调用；接入时须验证文件访问、产物交付、隔离与外发边界。
- SLSA v1.2/in-toto 记录 builder、inputs/products 和 provenance。
- CycloneDX 支持 SBOM/HBOM/ML-BOM。
- RATS RFC 9334 要求受保护 trust anchor。
- NIST AI RMF 强调持续测试、监控、干预、事件响应和 fail-safe。
- 双过程神经研究支持快速自动化与慢控制的功能区分，但不支持把二者
  简化为两个固定解剖模块。
- hierarchical predictive processing/active inference 支持共享的预测、
  感知误差、动作选择闭环。
- cerebellar forward model 支持 motor command → predicted feedback →
  real feedback 的比较；basal ganglia 研究支持竞争动作选择与抑制。
- ACT-R/Soar 分别提供 declarative/procedural 与
  working/episodic/semantic/procedural memory 的工程先例。
- interoception/affect 研究支持 valence/arousal 等内部调制，但这些信号
  不等于权限、事实或完成证明。

参考入口：

- [Zenoh access control](https://zenoh.io/docs/manual/access-control/)
- [zenoh-pico](https://github.com/eclipse-zenoh/zenoh-pico)
- [Windows AppContainer](https://learn.microsoft.com/en-us/windows/win32/secauthz/implementing-an-appcontainer)
- [Windows Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects)
- [Linux Landlock](https://docs.kernel.org/next/userspace-api/landlock.html)
- [DeepSeek API](https://api-docs.deepseek.com/)
- [KiCad CLI](https://docs.kicad.org/master/en/cli/cli.html)
- [FreeCAD headless](https://wiki.freecad.org/Headless_FreeCAD/en)
- [SLSA v1.2](https://slsa.dev/spec/v1.2/)
- [in-toto](https://in-toto.io/docs/)
- [CycloneDX](https://cyclonedx.org/)
- [RFC 9334](https://www.rfc-editor.org/rfc/rfc9334.txt)
- [NIST AI RMF](https://airc.nist.gov/airmf-resources/airmf/)
- [Dual-process meta-analysis](https://www.mdpi.com/resolver?pii=brainsci14010101)
- [Predictive coding and active inference](https://pmc.ncbi.nlm.nih.gov/articles/PMC13687259/)
- [Hierarchical motor control](https://pmc.ncbi.nlm.nih.gov/articles/PMC6889345/)
- [Cerebellum, predictions and errors](https://pmc.ncbi.nlm.nih.gov/articles/PMC6340992/)
- [Basal ganglia action selection](https://pmc.ncbi.nlm.nih.gov/articles/PMC5815934/)
- [ACT-R](https://act-r.psy.cmu.edu/book/Chapter1/index.html)
- [Soar](https://soar.eecs.umich.edu/home/About/)
- [Interoception and affect](https://pmc.ncbi.nlm.nih.gov/articles/PMC11222051/)
- [DPT-Agent](https://arxiv.org/pdf/2502.11882)

### 26.1 模块化与升级技术取舍

以下区分论文方法、官方接口事实和本项目设计选择。论文成绩不证明本平台
适用或安全；`main`/`latest` 链接是研究入口，不是构建锁。引入依赖时须
分别固定代码、权重、数据、工具链的来源、版本、摘要及许可证。

| 研究/实现 | 借鉴与设计落点 | 不采用或尚未验证 |
| --- | --- | --- |
| [Parnas 模块分解原则](https://cw.fel.cvut.cz/b181/_media/courses/a4m33sep/materialy/architecture_and_design/01-article_original_de_parnas.pdf) | 隐藏可变决策；领域端口不泄露后端布局 | 本次核对检索片段，未通读全文；不按流程图机械拆进程，不建立通用插件平台 |
| [ReAct](https://arxiv.org/abs/2210.03629)、[SayCan](https://arxiv.org/abs/2204.01691) | 高层计划、受限技能与观测反馈分离 | 语言推理和技能成功概率不授予权限 |
| [DreamerV3](https://pmc.ncbi.nlm.nih.gov/articles/PMC12003158/)、[TD-MPC2](https://arxiv.org/abs/2310.16828) | 编码/隐状态/动力学/策略可分职责，世界模型不必生成视频 | 不直接部署在线 RL，不公开统一 latent ABI |
| [V-JEPA 2-AC](https://arxiv.org/html/2506.09985v1#S3.SS2)、[有状态推理序列](https://docs.nvidia.com/deeplearning/triton-inference-server/user-guide/docs/user_guide/model_execution.html) | 前者用候选动作推演未来，后者说明推理历史可跨调用保留。本项目要求[隔离各候选的起点](lld/sensorimotor.md#81-预测角色与用途) | 序列标识不保证隔离，表征预测不证明本机能测力 |
| [ROS 2 轨迹接口](https://docs.ros.org/en/ros2_packages/rolling/api/control_msgs/action/FollowJointTrajectory.html)、[MoveIt 2 执行管理](https://moveit.picknik.ai/main/api/html/classtrajectory__execution__manager_1_1TrajectoryExecutionManager.html) | 区分目标容差、实际反馈和偏差，执行前核对起点。本项目另规定依据失效后的步骤复核 | 不套用默认容差，不把排队或预测当成执行 |
| [SageMaker 影子测试](https://docs.aws.amazon.com/sagemaker/latest/dg/shadow-tests-create.html)、[Google SRE 流量复制](https://sre.google/workbook/canarying-releases/) | 复制输入、隔离正式响应。共享缓存仍可相互影响，故本项目还要[隔离派生结果与可变状态](lld/ai-core.md#132-结果接纳状态与替换) | 不要求云服务，影子对照不代替真实试用与独立批准 |
| [Reactive Diffusion Policy](https://arxiv.org/abs/2503.02881)、[Real-Time Chunking](https://arxiv.org/abs/2506.07339) | 触觉响应与慢策略分开；预测长度和执行长度不同 | 论文策略频率不等于独立保护与底层控制的实时保证，平滑动作不等于安全 |
| [TouchWAM](https://arxiv.org/abs/2612.09653)、[N0-TWAM](https://arxiv.org/abs/2607.23783) | 联合预测接触与动作可实现多个角色 | 预印本和特定本体结果；非首版依赖，估计触觉不是实测 |
| [openpi](https://github.com/Physical-Intelligence/openpi)、[GR00T 本体适配](https://github.com/NVIDIA/Isaac-GR00T/blob/main/getting_started/finetune_new_embodiment.md)、[Cosmos API](https://docs.nvidia.com/nim/cosmos/latest/api-reference.html) | 输入变换、动作表示、设备适配与模型后端分别绑定 | 张量维度/返回类型随模型变化；不直接作为 Entelea 线协议 |
| [ros2_control](https://control.ros.org/jazzy/doc/ros2_control/doc/index.html) | 硬件/控制器端口、不同更新率与假后端验证 | 不引入整个 ROS；mock 镜像状态不能当独立物理回读 |
| [Black-Box Simplex](https://arxiv.org/html/2102.12981) | 高级控制器与独立保障分离，备用行为有可恢复性前提 | 形式保证依赖模型与可达性假设，不能据此宣称 Entelea 已证明安全 |
| [MemGPT](https://arxiv.org/abs/2310.08560)、[LeRobotDataset v3](https://huggingface.co/docs/lerobot/lerobot-dataset-v3.md) | 有界上下文、分层检索、episode 与训练格式投影 | 非无限记忆；GR00T 指南采用其 LeRobot v2 投影，不能默认兼容 v3 |
| [MCP 架构](https://modelcontextprotocol.io/specification/2025-11-25/architecture)、[WIT](https://component-model.bytecodealliance.org/design/wit.html) | 外部工具会话与类型化 imports/exports 可留适配点 | 不替代 Broker/CDDL，不假定 WAMR 支持某版 Component Model |
| [Zenoh 论文](https://zenodo.org/records/10635550)、[OpenTelemetry traces](https://opentelemetry.io/docs/concepts/signals/traces/) | 保留通信与可选诊断投影 | ACK、span OK 和采样 trace 均不是物理效果证据 |
| [in-toto 论文](https://www.usenix.org/conference/usenixsecurity19/presentation/torres-arias)、[SLSA 1.2](https://slsa.dev/spec/v1.2/provenance)、[TUF](https://theupdateframework.github.io/specification/latest/) | 来源链、角色分离、版本新鲜度与防混搭 | 不代替独立验证、执行资格或批准回滚；本批不引入依赖 |

平台能力依据仍由各平台 LLD 引用官方文档并实测。调研未运行论文代码或
模型、未验证硬件性能。Simplex 的 Springer 页面访问受限，方法依据采用
上表作者 arXiv 版本，不声称已核验期刊正文。

## 27. 首批实施接续

1. **编码前**：由所有者确认本批范围、接口与失败行为、验收用例及明确不做的事项。首批只评审 AIC-1 的 Common 结果基础合同、Action/Receipt 领域状态合同和宿主测试。涉及的设计文档必须遵循[术语与文档写作规范](terminology.md)。
2. **实现与验证**：从 HLD/LLD 独立编写实现和测试，遵循[开发环境与目录规范](development-layout.md)及[代码规范](coding-style.md)。保持变更小而完整；覆盖关键正常路径、非法状态转换和错误不变性。记录已执行、失败、受阻和未执行的检查。
3. **所有者评审**：提交本批完整 diff，包括实现、测试、依赖与相关文档，供所有者逐项审查。按反馈修订并重跑受影响的检查；未明确批准，不标记完成、不合入、不进入下一批。

AIC-3 先验证共享逻辑合同与假后端，再实现各平台绑定。真机执行和正式产品验收分别遵守 §25 的前置条件。

## 28. 总开发进度

| 范围 | 进度 | 说明 |
| --- | --- | --- |
| 术语与文档写作口径 | T1 已获所有者批准 | 已建立全局规则并应用于 Common 与 Action Broker；其余 LLD 按后续批次扩展 |
| Common 与模块 LLD 归属 | 设计重组已获所有者批准 | Common 基础合同与领域合同已分层；不代表实现、测试或验收通过 |
| HLD 与现有领域 LLD | 设计基线已保留 | 分组和依赖方向已同步 |
| 模块化、兼容与升级设计 | 已获所有者批准；未实现 | §4.2 与全部 16 份 LLD、术语和开发布局已联动；不授权开始实现，不改变下列既有批准记录或 AIC 状态 |
| 自主个体、实验权限与 Zephyr 自演化 | 已获所有者批准；未实现 | 已重写目标来源、Experiment Profile、远端模型、Lua/App 自动试用与实验物理包络；未改变 Action/Receipt V1、AIC-3 基线或 Safety 权威 |
| 自主动机与价值评估 | 已获所有者批准；未实现 | 普通请求的注意力、模型分工、冲动与承诺、后果比较及学习反馈；首批实施范围与控制权威不变 |
| 认知角色与模型替换 | 已获所有者批准；未实现 | 术语和九份 LLD 同步候选预测、决策复核、推演隔离及替换验收；不改变 Action/Receipt V1、独立保护或 AIC-3 实施基线 |
| AI Core / Sensorimotor 术语 | T2 已获所有者批准 | 已统一认知帧、感知数据、预测、feedback/readback/evidence；未改变运行语义，未实现 |
| 文档写作体感（批 1） | 已获所有者批准 | 只处理 HLD、术语表与 AI Core 的 4 处明确句式命中；设计与权限边界未变，状态语义与测试/验收合同未变 |
| Observability LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 Telemetry/Audit/Evidence/Receipt/查询保留边界；未改变 AIC-3 分路观测决策 |
| Storage/Memory LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及数据域、Secret/Audit/Evidence/Receipt 权威、删除与恢复边界；未改变记忆模型或平台后端决策 |
| Communication LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 Zenoh transport、Task、local Broker/Receipt 边界；未改变 AIC-7 通信决策 |
| Update/Delivery LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 package state、App、Broker、Receipt 边界；未改变 AIC-6 交付或回滚决策 |
| App Manager LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 App lifecycle、dispatch、Broker、Update、Receipt 边界；未改变 AIC-3 运行时或平台决策 |
| Safety/Identity LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 Safety、identity、Broker、Receipt 边界；未改变 Safety 否决、密钥或输出授权 |
| Windows LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 Windows 隔离证据、Service/Tool 与 Receipt 边界；未改变 AIC-8 或生产隔离要求 |
| Linux LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 Linux 证据、隔离与 Receipt 边界；未改变 AIC-3 或生产隔离要求 |
| Physical I/O LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 Physical I/O、Broker、Safety、Receipt 边界；未改变 AIC-11/AIC-12 的授权或硬件限制 |
| Factory LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及两类状态机与 Receipt 表达；未改变 Factory 候选、验证、签名、部署或 workcell 边界 |
| Affect/Drive LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 Receipt 的 `state`、`result`、`effect` 表达；未改变 Affect 的调制、安全或授权边界 |
| Zephyr LLD 术语与文档口径 | 已获所有者批准 | 只调整术语、链接、规范性用词及 Receipt 的 `state`、`result`、`effect` 表达；未改变 AIC-3 平台或运行时决策 |
| 开发目录与代码风格 | 规范已记录 | SDK、构建配置与自动检查随首次使用的批次交付 |
| 控制时钟、动作类别与取消回执 | 已获所有者批准；未实现 | 按名称区分控制时钟和动作类别，保留 Core-Lite 分级。统一引用 Broker V1 取消迁移，补充 AIC-1 宿主验收要求 |
| 执行异常与章节引用 | 已获所有者批准；未实现 | 统一运行时入口、取消与停止、执行额度、账本恢复及慢环降级，校正章节编号和引用。Action/Receipt V1 与实施顺序不变 |
| 合作意愿、自我保护与自动行为 | 已获所有者批准；未实现 | 明确交互学习与痛觉对照，区分固定功能、系统 App 和可撤销的行为映射。沿用五个平面、五种时钟和现有实施顺序 |
| AIC-1 公共控制合同 | 未开始 | Common 结果与 Broker 状态合同已文档化，待所有者确认首批实现范围 |
| AIC-2 认知与感知合同 | 未开始 | 先做宿主数据合同和负测 |
| AIC-3 App 与 I/O 闭环 | 未开始 | 设计已确认；Linux 和 Zephyr 三条路径均须重新实现和验证 |
| AIC-4 及以后 | 未开始 | 按 §21 分批评审，不提前创建框架或占位实现 |

每批结束更新所涉 LLD 末尾进度及本表，分别记录实现、验证和所有者评审状态。历史测试结果不计入新验收。
