# Entelea 术语与文档写作规范

## 1. 适用范围与基线

本规范适用于 README、HLD、LLD 和开发文档。代码符号仍以所属语言和
[代码规范](coding-style.md)为准。

文档采用 Linux 内核文档常见的工程写法：

- 先说明对象、责任和边界，再说明实现选择；
- 使用直接、短句、主动语态，避免隐喻替代可验证语义；
- 每个概念使用一个规范名称，不用相近词制造额外含义；
- 需求、禁止项、推荐项和可选项使用明确限定词；
- API 标识、字段名、状态值、结果码和协议类型保留稳定英文写法；
- 英文拼写与大小写是合同的一部分，不作风格性改写；
- 示例只说明规则，除非明确声明为规范性要求。

“Linux 文档风格”只约束表达方式，不引入 Linux 内核 API、术语语义、目录、
ABI 或平台假设。Entelea 的跨平台领域术语仍由相应 LLD 独立定义。

## 2. 规范性用词

中文文档统一使用下列限定词：

| 写法 | 含义 |
| --- | --- |
| **必须** | 合同要求；不满足即为不符合设计 |
| **不得** | 明确禁止；不得以异常、降级或平台差异绕过 |
| **应** | 推荐做法；如不采用，必须在对应设计中记录理由和边界 |
| **可以** | 明确允许的选项，不表示要求或默认行为 |
| **不保证** | 超出合同，没有成功、顺序、时限或安全性的承诺 |

避免使用“尽量”“一般”“应该能”“基本”“正常情况下”等可能改变验证结论的
模糊说法。未知行为必须给出 fail-closed、返回错误、停止准入或其他明确结果。

## 3. 标注与链接规则

1. 每份 HLD/LLD 首次出现的 Entelea 专有术语必须链接到本术语表，并在
   同一句给出足以消除歧义的中文说明。
2. 后续出现保留同一大小写和拼写。只有术语表声明的短名才可替代；例如
   首次写 `Action Broker` 后，同一篇可以简称 `Broker`。
3. Entelea、领域或不常见缩写首次出现时必须展开，例如
   “Architecture Increment 1（AIC-1）”。CPU、I/O、OS 等通用平台缩写
   可以保留，但不得引入同一文档中的歧义。
4. C 类型、字段、协议类型、枚举值和函数名使用反引号，例如
   `ActionReceiptV1`、`state`、`ENTELEA_OK`。
5. 代码标识符不翻译；中文是说明，不是第二套符号。例如 `Receipt`
   的中文说明是“受控动作回执”，但协议字段仍写 `receipt`。
6. 同一事实不得同时使用 `state`、`status`、`result` 作为同义词。
   每个字段只表达本术语表和所属 LLD 定义的一类事实。
7. 本术语表只统一词义和书写，不重新分配模块权限。领域定义、线协议和
   状态机仍以所属 LLD 为权威。
8. 术语尚未冻结时必须标为“未决”，不得用替代名暗示已经确定。

示例：

```text
[Action Broker](../terminology.md#term-action-broker) 是受控动作的唯一准入和
调度边界。它消费 [`principal`](../terminology.md#term-principal)（可信执行
主体），不得将网络 sender 升格为 principal。
```

## 4. 体系与责任边界

### 4.1 架构对象

| 术语 | 规范定义 | 书写与所有权 |
| --- | --- | --- |
| <a id="term-common"></a>**Common** | 跨模块复用的最小基础类型和表示规则，包括结果码、标识、时间、digest、schema 和缓冲所有权。Common 不承载模块权限或领域状态机。 | 由 [Common LLD](lld/common.md) 拥有；中文说明可写“公共基础合同”，不得写成运行时服务或第六平面。 |
| <a id="term-semantic-owner"></a>**semantic owner** | 对一个运行事实拥有唯一权威定义、合法值和变更规则的模块。其他模块只能持有副本、投影、校验或引用该事实。 | 中文写“语义所有者”；不得理解为数据文件的文件系统 owner。 |
| <a id="term-plane"></a>**plane** | 一组稳定职责和禁止依赖组成的架构平面。plane 描述责任边界，不表示进程、线程、地址空间或部署节点。 | 规范平面名为 AI、Control、System Services、Platform、Safety；中文首次出现须注明所属责任。 |
| <a id="term-control-clock"></a>**控制时钟** | 按工作节奏区分独立保护与底层控制、快环、慢环、记忆巩固和能力发展。职责见 [HLD §5.1](hld.md#51-五种控制时钟)。 | 按名称引用，不用层号。不表示先后顺序、动作权限或时间戳的时钟域。 |
| <a id="term-hld"></a>**HLD / High-Level Design** | 系统级架构、平台边界、实施顺序和总进度的权威设计文档。 | HLD 不重复模块字段、线协议或函数布局；这些由所属 LLD 定义。 |
| <a id="term-lld"></a>**LLD / Low-Level Design** | 单个模块或平台端口的责任、类型、状态、接口、失败语义和开发进度的详细设计。 | LLD 不得重定义 HLD 已分配的语义所有权或实施顺序。 |
| <a id="term-aic"></a>**AIC / Architecture Increment** | Entelea 按独立合同、测试和所有者评审组织的架构实施批次。 | AIC 表示计划批次，不表示 API 版本或产品发布版本。 |
| <a id="term-owner"></a>**Owner** | 批准产品/实验边界、信任部署、高风险治理和实施批次的人或组织。Owner 不是设备默认命令者，运行时请求与 peer 请求在目标仲裁中遵守同一入口。 | 首字母大写表示 Entelea 的授权所有者；不等同于文件 owner、进程 UID、资源创建者或模型 `principal`。 |
| <a id="term-ai-core"></a>**AI Core** | 维护自发目标、上下文、记忆、计划和工具选择的认知与编排模块。它可以提出或采纳目标，但不能把目标转成权限或把模型文本转成执行事实。 | 由 [AI Core LLD](lld/ai-core.md) 拥有；不得简称为“模型”或“LLM”。 |
| <a id="term-action-broker"></a>**Action Broker** | 所有受控软件动作的唯一准入、授权、资源预留、调度和 Receipt 归属边界。它消费可信主体与平台证据，不执行自由文本。 | 由 [Action Broker LLD](lld/action-broker.md) 拥有。首次出现后同一文档可简称 **Broker**；不得写成通用消息 broker。 |
| <a id="term-safety-plane"></a>**Safety Plane** | 独立于模型和普通任务队列的信任、密钥、输出保护、互锁、停止和审计锚边界。 | 由[安全与身份 LLD](lld/safety-identity.md)和设备控制约束共同定义；不得简称为“安全模块”以暗示可绕过。 |
| <a id="term-platform-adapter"></a>**platform adapter** | 把 Linux、Windows 或 Zephyr 的进程、线程、文件、网络、驱动和时钟证据映射到模块公共端口的实现。 | 只实现已声明端口，不拥有业务状态机或授权策略。平台专有简称不得替代完整平台名。 |
| <a id="term-system-service"></a>**system service** | App Manager、Communication、Storage/Memory、Update 和 Observability 等提供共享能力的运行模块。 | 只能通过 Control Plane 请求受控能力；不能因提供基础设施而取得额外权限。 |
| <a id="term-domain-capability"></a>**domain capability** | Factory、Physical I/O 等面向具体工作域的受控能力。 | 能力声明不等同于授权；具体动作仍经过 Action Broker。 |
| <a id="term-full-profile"></a>**Full profile** | 面向 Linux/Windows 完整计算平台的运行能力集合。 | `Full` 是 profile 名；不是 Linux 主机、权限或隔离等级的同义词。 |
| <a id="term-core-lite"></a>**Core-Lite** | 面向受限 Zephyr 设备的自主控制能力子集，可包含本地快环、有限工作记忆、隔离 App 和异步远端模型协调。 | 不表示所有模型都在 MCU 本地运行，也不暗示开放 shell 或进程。 |

### 4.2 身份、授权与策略

| 术语 | 规范定义 | 不可混用项 |
| --- | --- | --- |
| <a id="term-identity"></a>**identity** | 可验证的身份声明或设备/实例身份表示。单独的 identity 不表示已经通过授权。 | 不等同于 `principal`、sender、owner 或网络地址。 |
| <a id="term-principal"></a>**principal** | 由可信宿主或 IPC 上下文确认、用于本次授权和审计的执行主体。 | 不得由 App、peer、网络 sender 或请求自填字段直接升格。 |
| <a id="term-trust-root"></a>**trust root** | 用于验证身份、固件、包、证据或设备声明的可信根。 | 不等同于生产私钥；应用层不得导出或重建根。 |
| <a id="term-manifest"></a>**manifest** | 对版本、接口、需求、声明资源和约束的结构化描述。manifest 是授权输入，不是授权结果。 | `manifest` 不得被解释为 capability 或 permit。 |
| <a id="term-capability"></a>**capability** | Action Broker 对特定主体、操作、资源、约束和时段生成或验证的不可越权授权事实。 | 不表示功能“支持/存在”；不得用网络字段或 operation 名直接构造。 |
| <a id="term-scope"></a>**scope** | capability 或 policy 允许访问的主体、资源、目标、实例、时间和约束集合。 | 不是任意字符串标签；必须来自可信交集或本机绑定。 |
| <a id="term-policy"></a>**policy** | 描述哪些主体在何种条件下可以获得何种能力的稳定规则。 | 不等同于本次请求、permit 或 AI 建议。 |
| <a id="term-experiment-profile"></a>**Experiment Profile** | 为受控实验明确启用的、有限时段和范围内的权限/数据/资源/物理包络，绑定专用环境、设备、停止面和治理引用。 | Profile 不能由 AI Core 自行扩大，也不能自动变成生产权限；每次 Action 仍经 Broker、Safety 和 Receipt。 |
| <a id="term-permit"></a>**permit** | 对一次具体受控动作、目标、参数和时段生成的有限执行资格。 | 不表示动作已经提交或成功；复制到其他请求不得改变其约束。 |
| <a id="term-permit-envelope"></a>**permit envelope** | 在 Experiment Profile 内对一组设备、区域、工艺、数量/能量/时间上限和停止条件预先批准的动态 Action 容器。 | envelope 不是无限 permit；每个子 Action 仍由 Broker 计算具体 scope/expiry 并记录 Receipt，过期或越界立即拒绝。 |
| <a id="term-approval-reference"></a>**approval reference** | 对已完成、已签名或受信任确认过程的不可伪造引用，绑定批准范围和参数摘要。 | 文本“用户同意”不是 approval reference；不得把日志记录当作批准。 |
| <a id="term-budget"></a>**budget** | 动作可预留并结算的 CPU、内存、进程、网络、模型、输出或物理额度上限。 | 预算不得在超限后按“尽力执行”；来源和释放边界由所属模块定义。 |
| <a id="term-action-level"></a>**action level** | 按风险和管理边界划分的动作类别。`level` 使用 [`ActionRequestV1` 的类别名](lld/action-broker.md#4-公共与扩展数据类型)，例如 `DEVICE_IO`。 | 不用层号或控制时钟代称。类别不授予权限，也不等于 `risk_class`。AIC-1 仍须冻结 `level` 的数值与每类准入映射。 |
| <a id="term-risk-class"></a>**risk class** | policy 针对具体 Action 目标、参数和 effect class 计算的风险分组。 | 不替代 action level，也不自行生成 permit；具体值和映射仍由 Action Broker 冻结。 |

### 4.3 Common 数据与编码

| 术语 | 规范定义 | 书写与边界 |
| --- | --- | --- |
| <a id="term-result-code"></a>**result code** | `entelea_result_t` 的公共逻辑结果编码，用于表达 API 调用完成、异步对象进度或领域动作终局。 | 读取结果和被读取对象的结果是两层事实；不得仅凭 `TIMEOUT`/`IO` 推导 `NOT_SENT`。 |
| <a id="term-api"></a>**API / Application Programming Interface** | 调用方与被调用模块之间公开的函数、消息或请求合同。 | API 调用成功只描述该次调用；不得自动证明异步 Action 或物理 effect 成功。 |
| <a id="term-schema"></a>**schema** | 公开数据对象的字段、类型、范围、字段编号、版本和兼容规则。 | schema 先于 C `struct` 布局；传输、持久化和 guest API 不直接复制内存布局。 |
| <a id="term-serialization"></a>**serialization** | 按 schema 将逻辑对象编码到字节序列，或从字节序列恢复对象的过程。 | serialization 是表示，不改变权限、状态或状态迁移语义。 |
| <a id="term-canonical-bytes"></a>**canonical bytes** | 一个 schema 版本规定的、用于摘要或签名的唯一字节表示。 | canonicalization 规则由生成或验证对象的领域合同固定；同名字段不自动共享规则。 |
| <a id="term-c-abi"></a>**C ABI** | 函数、定宽类型、结构布局、调用约定和链接边界组成的 C 二进制兼容层。 | 不得把 source-level C 类型自动当成 wire ABI 或线协议。 |
| <a id="term-wire-protocol"></a>**wire protocol** | 跨进程、跨设备或持久化边界使用的、由版本化 schema 定义的字节级合同。 | 不能由 C `struct`、内存 padding 或主机字节序隐式推导。 |
| <a id="term-identifier"></a>**identifier** | 在明确 scope 内关联对象或消息的定宽值。scope、唯一期、分配器和回绕规则必须由所属 schema 定义。 | ID、digest 和 sender 都不自动构成 `principal`。 |
| <a id="term-revision"></a>**revision** | 同一对象或配置的版本化内容序号。 | 只能与相同对象、相同 comparison domain 的 revision 比较。 |
| <a id="term-generation"></a>**generation** | 实例、恢复或资源绑定代际的编号。 | 不与 revision、epoch 或 sequence 共用语义。 |
| <a id="term-epoch"></a>**epoch** | 一个时基、许可、会话或恢复周期的代次。 | 不假定从零开始或可跨域比较；回绕必须有明确策略。 |
| <a id="term-sequence"></a>**sequence** | 同一有序流内的消息或记录顺序号。 | 不表示对象内容版本；丢号和回绕策略由所属协议定义。 |
| <a id="term-clock-domain"></a>**clock domain** | 具有固定单位、起点、跨重启语义和可信来源的时钟空间，由 `clock_id` 标识。 | 只有相同 `clock_id` 的 instant 才能直接比较。 |
| <a id="term-instant"></a>**instant** | 在指定 clock domain 中以 `ticks` 表示的逻辑时点。 | 未知时点不得填零伪造；零值含义由所属 schema 显式声明。 |
| <a id="term-digest"></a>**digest** | 算法 ID、字节长度和不透明摘要字节组成的内容指纹。 | 仅比较算法、长度和 canonical bytes 语义均已匹配的 digest。 |
| <a id="term-opaque-bytes"></a>**opaque bytes** | 合同不解释其内部结构、只按长度和校验算法处理的原始字节。 | 禁止大小端转换、路径解释或 C `struct` 重映射。 |
| <a id="term-unknown-value"></a>**unknown value** | 解码器无法识别、协议未批准或表示语义超出当前实现的值。 | 与 `effect=UNKNOWN` 是不同概念；unknown value 通常必须拒绝。 |
| <a id="term-fail-closed"></a>**fail-closed** | 不确定、缺证据或校验失败时选择拒绝、停止或更窄权限，不把不确定转换为成功或扩大权限。 | 不是静默忽略错误，也不等同于保留最后成功值。 |

### 4.4 缓冲区所有权

| 术语 | 规范定义 |
| --- | --- |
| <a id="term-borrowed-input"></a>**borrowed input** | 被调用方只在当前同步调用期间只读使用的输入，返回后不再保留任何引用。 |
| <a id="term-caller-provided-output"></a>**caller-provided output** | 调用方提供存储区和容量；API 必须声明成功写入内容、失败是否修改以及长度单位。 |
| <a id="term-owned-transfer"></a>**owned transfer** | 成功时所有权转移给结果接收方；失败路径和释放责任必须另行声明。 |
| <a id="term-retained-reference"></a>**retained reference** | 被调用方在同步返回后仍保留借用；必须给出 `release`、`ack` 或等价寿命边界。 |

### 4.5 Action、Receipt 与证据

| 术语 | 规范定义 | 不可混用项 |
| --- | --- | --- |
| <a id="term-action"></a>**Action** | Action Broker 接受、授权、调度并归属结果的一次受控操作请求。 | 不等同于模型计划、App Operation、网络消息或任意函数调用。 |
| <a id="term-action-request"></a>**ActionRequest / `ActionRequestV1`** | 向 Action Broker 提交 Action 的版本化请求；首批字段由 Action Broker LLD 定义。 | 接收或解码请求不表示已授权、提交、执行或完成。 |
| <a id="term-receipt"></a>**Receipt / `ActionReceiptV1`** | Action Broker 为已受理 Action 保存的状态、结果和已知效果证据摘要。 | Receipt 不是网络 ACK、日志记录或最终物理真相。 |
| <a id="term-receipt-state"></a>**Receipt `state`** | Receipt 在 V1 状态机中的生命周期位置：`ACCEPTED`、`RUNNING`、`SUCCEEDED`、`FAILED`、`CANCELLED`。 | 不包含 `PENDING`、`UNKNOWN` 或普通业务进度。 |
| <a id="term-receipt-result"></a>**Receipt `result`** | Receipt 对 Action 终局或当前处理状态使用的 `entelea_result_t`。 | `result` 不是 `state`；查询 API 成功也不表示 Action 成功。 |
| <a id="term-receipt-effect"></a>**Receipt `effect`** | 回执按[状态机](lld/action-broker.md#6-receipt-状态机)记录的外部效果：`NONE`、`CONFIRMED`、`UNKNOWN`。 | `UNKNOWN` 表示回执不对效果作结论，不只用于证据不足的情况。从 `RUNNING` 取消时固定使用该值，不能据此推断成功或允许重试。 |
| <a id="term-pending"></a>**`PENDING`** | 非终态 Receipt 使用的 `result`，表示 Action 尚未获得终态。 | 不是 Receipt `state`，也不证明请求已送达 Adapter。 |
| <a id="term-terminal-state"></a>**terminal state** | V1 中不可再迁移的 `SUCCEEDED`、`FAILED` 或 `CANCELLED`。 | 终态不可变；后到达的证据作为关联记录追加。 |
| <a id="term-cancelled"></a>**`CANCELLED` / `ENTELEA_E_CANCELLED`** | 原动作已按取消结算。V1 按[迁移前的回执状态](lld/action-broker.md#6-receipt-状态机)确定取消的 `effect`。 | 发出取消请求不等于取消已生效。取消本身不证明未执行或已回滚。 |
| <a id="term-source"></a>**Receipt `source`** | 对 Receipt 更新来源的归属元组，V1 文本形态为 `source-id + kind`。它不授予权限。 | 精确 ID 命名域、`kind` 枚举和序列化仍是 Action Broker 未决合同；不得据此自行扩展。 |
| <a id="term-source-kind"></a>**Receipt `kind`** | Receipt `source` 元组中区分来源类型的标识。 | V1 的允许值、稳定数值和注册规则尚未冻结，不得复用请求类型或平台枚举。 |
| <a id="term-submission-point"></a>**submission point** | 请求已经越过 Adapter/网关边界并可能产生外部效果的可证实点。 | `ACCEPTED` 和 `RUNNING` 本身不证明已跨越提交点。 |
| <a id="term-evidence"></a>**evidence** | 可追溯来源、时基、请求关联和校验状态的观测或适配器记录，用于推导 action effect。 | evidence 不自动改写终态，也不自动授予 principal。 |
| <a id="term-readback"></a>**readback** | 对目标真实状态进行的独立读取，用于核对预期和提交结果。 | 驱动写函数返回成功、网络 ACK 或旧观测都不自动等于有效 readback。 |
| <a id="term-idempotency"></a>**idempotent / idempotency key** | 对同一逻辑操作重复执行不会增加额外外部效果；重放键必须绑定主体、目标、操作、参数、代次和安全版本等合同字段。 | `idempotent=true` 声明还需 Adapter 提供实现；非幂等、效果未知的动作不得自动重试。 |
| <a id="term-deadline"></a>**deadline** | Action 或调用允许继续受理、等待或执行的合同时间边界。 | deadline 必须携带有效 clock domain；超时不证明动作未执行。 |
| <a id="term-receipt-ledger"></a>**Receipt ledger** | 保存 Receipt 权威状态、迁移顺序和不可变终态的账本语义。具体持久化格式由实施合同冻结。 | 不等同于 audit、journal 介质或普通 telemetry。 |
| <a id="term-journal"></a>**journal** | 按顺序追加记录并支持恢复或重放的存储实现机制。 | journal 是实现机制；只有所属语义所有者能决定记录是否构成 Receipt、audit 或 evidence 权威。 |
| <a id="term-audit"></a>**audit** | 对授权、拒绝、受理、资源结算、停止和终态等安全相关事件的可追溯记录。 | audit 不替代 Receipt ledger，也不得存放 Secret 或模型原文。 |
| <a id="term-telemetry"></a>**telemetry** | 用于监控和诊断的状态、计量和采样数据，可因容量、采样或保留策略而丢失或聚合。 | telemetry 不承载 Receipt ledger 权威，也不能替代关键终态查询。 |
| <a id="term-transport-ack"></a>**transport ACK** | 传输层对消息接收或处理顺序的确认。 | ACK 不代表授权、Action 提交、执行成功或外部效果确认。 |

### 4.6 执行与运行时

| 术语 | 规范定义 | 书写与边界 |
| --- | --- | --- |
| <a id="term-operation"></a>**Operation** | App 或领域适配器声明的有版本、有 schema 的可调用操作。 | Operation 是 Action 的目标之一，不是 ActionRequest。 |
| <a id="term-adapter"></a>**Adapter** | 在注册端口中实现一个具体模块或平台操作的受限执行映射。 | Adapter 只能执行已注册 Operation；不得退化为通用 shell。 |
| <a id="term-executor"></a>**executor** | 负责将已授权任务交给 Adapter、宿主或平台边界并收集结果的组件。 | executor 不生成 principal、修改 policy 或决定物理效果成功。 |
| <a id="term-gateway"></a>**gateway** | 对网络、I/O 或 Safety 等外部边界执行协议转换、校验和证据收集的受控入口。 | gateway 不能因协议层 ACK 而宣称 Action 成功。 |
| <a id="term-host"></a>**host** | 运行并管理 App runtime、IPC、资源和生命周期的可信执行环境。 | host 不等同于 Linux 主机名；可信宿主可注入实例 principal。 |
| <a id="term-app"></a>**App** | 由 App Manager 发现、验证、启动和停止的版本化可执行逻辑。App 的隔离粒度和运行时由平台合同定义。 | App 不等同于进程；同一 App 可能含进程、Wasm、Lua 或其他 runtime 实例。 |
| <a id="term-ipc"></a>**IPC** | 同一设备内可信边界之间的进程间通信。 | 网络 peer 消息不是 IPC；IPC 身份只在可信本地通道内有效。 |
| <a id="term-guest-abi"></a>**guest ABI** | host 提供给 Wasm、Lua 或其他受限 runtime 的函数、数据和版本边界。 | 不得直接复用平台 C ABI 或将 guest 字段当作 Receipt。 |
| <a id="term-peer"></a>**peer** | 通过 Communication 连接的其他受控设备或系统。 | peer identity 不自动成为本机 principal；远端任务必须进入本机 Broker。 |
| <a id="term-artifact"></a>**Artifact** | 由构建、模型、Factory 或领域过程生成并可验证、定位和版本化的产物。 | 产物路径或 descriptor 不证明签名有效或已获执行授权。 |
| <a id="term-attention-metadata"></a>**attention metadata** | AI Core 提交给 Action Broker 的来源、时效、优先级和上下文提示。 | 只能影响排队建议，不改变 principal、capability、policy 或 safety decision。 |
| <a id="term-affect"></a>**Affect / Drive** | [Affect/Drive](lld/affect.md) 维护有界的感受状态（Affect）和促使个体改变处境的需要（Drive，驱力）。既能产生冲动，也为学习提供评价线索。 | 不表示主观体验、传感事实、权限、完成证明或用户意图，不得延长物理 budget。 |
| <a id="term-fast-loop"></a>**Fast Loop** | 低延迟、本地可验证的规则或小模型控制环。 | “快环”只能作为中文简称；不得旁过 Action Broker。 |
| <a id="term-slow-loop"></a>**Slow Loop** | 可异步运行的模型、检索、规划和搜索控制环。 | “慢环”只能作为中文简称；不能阻塞独立 Safety Path。 |
| <a id="term-safety-path"></a>**Safety Path** | 不依赖模型、网络或普通任务队列的停止、互锁和输出保护路径。 | 不得通过 Action Broker 的普通队列实现。 |

### 4.7 认知、感知与反馈

| 术语 | 规范定义 | 不可混用项 |
| --- | --- | --- |
| <a id="term-cognitive-frame"></a>**`CognitiveFrame`** | AI Core 一轮决策使用的有界、版本化状态快照，引用目标、估计、预测、Receipt、记忆和注意力数据。 | CognitiveFrame 是当前决策上下文，不是无限黑板、持久真值或 Receipt ledger。 |
| <a id="term-global-workspace"></a>**Global Cognitive Workspace** | 维护并广播当前 `CognitiveFrame` 的有界决策工作区。 | 首次写出后同一文档可简称 **Workspace**；Workspace 不授予权限，不决定传感事实，也不复制其他模块状态机。 |
| <a id="term-attention-item"></a>**`AttentionItem`** | 有来源、revision、freshness 和有限排序分值的候选引用，表示某个输入可以参与下一轮 `CognitiveFrame`。 | AttentionItem 不创建 observation，不覆盖终态，也不决定 Action 权限。 |
| <a id="term-attention-policy"></a>**Attention policy** | 对普通观测和请求等有界候选引用计算 salience，选择本轮关注项的可替换策略。 | 落选只影响本轮投影。策略不得删除已收请求、制造 observation、改写 Receipt 或直接提交 Action。 |
| <a id="term-salience"></a>**salience** | 对 AttentionItem 参与下一轮决策的有限排序分值。 | salience 不是 Safety priority、capability、policy 或 Action result。 |
| <a id="term-sensorimotor"></a>**Sensorimotor** | 拥有传感样本、状态估计、预测、反馈关联和 prediction error 的领域模块。 | Sensorimotor 定义数据语义，不拥有 driver 生命周期、Action 授权或 Safety 输出否决。 |
| <a id="term-sensor-sample"></a>**`SensorSample`** | 一次采样或平台事件的版本化记录，至少带 source、channel、clock/sequence、quality、payload reference 和有效性信息。 | sample 是采集事实，不是 StateEstimate、Action result 或物理效果确认。 |
| <a id="term-observation"></a>**observation** | 标准化观测记录。它由一个或多个 `SensorSample` 按明确规则转换得到。 | observation 必须保留 provenance；没有独立校验时不等同于真值或 readback。 |
| <a id="term-provenance"></a>**provenance** | 数据从 source、父 sample、转换算法到当前对象的可追溯关系和版本。 | provenance 说明来源与处理，不等同于签名有效、授权或内容正确。 |
| <a id="term-quality"></a>**quality** | 采样、校验、校准或来源满足当前 schema 要求的程度或分类。 | quality 不等同于 confidence，也不代表动作成功。 |
| <a id="term-confidence"></a>**confidence** | 对估计、分类或预测可靠性的有界量化。具体单位和范围由所属 schema 固定。 | confidence 不授予权限，不是成功概率声明，也不能把 `effect=UNKNOWN` 改为 `CONFIRMED`。 |
| <a id="term-uncertainty"></a>**uncertainty** | 对值、状态或预测未知范围的显式表示。表示方法由所属 schema 固定。 | uncertainty 不得省略后由消费者猜测；高 uncertainty 不自动表示数据损坏。 |
| <a id="term-freshness"></a>**freshness** | 样本、估计或预测在指定 clock domain 和 revision 下仍可用于特定判定的时间有效性。 | 过期称 stale，不自动等同于 corrupt；比较和拒绝规则由消费方合同定义。 |
| <a id="term-state-estimate"></a>**`StateEstimate`** | 当前状态假设。它由一个或多个 sample/observation 融合得到，并记录 source、revision、uncertainty 和 valid-until。 | estimate 不是原始 sample，也不是未经确认的世界真值。 |
| <a id="term-device-frame"></a>**`DeviceFrame`** | Sensorimotor 使用的坐标系、单位、变换和安全边界定义。 | `DeviceFrame` 表示空间/坐标域，与 CognitiveFrame 无关。 |
| <a id="term-world-model"></a>**World Model** | 对环境、设备或对象状态转移和 Action 后预期观测进行预测的版本化模型。 | World Model 不验证权限，不生成 Receipt，也不能把预测当作 effect evidence。 |
| <a id="term-jepa"></a>**Joint-Embedding Predictive Architecture（JEPA）** | 联合嵌入预测架构，从上下文预测目标的表征。[Sensorimotor](lld/sensorimotor.md#81-预测角色与用途) 可用它学习感知特征或预测动作后果。 | JEPA 是方法名，不是接口类型。能补全遮蔽特征不代表能预测动作后果，也不保证能输出物理量。分别按[预测验收](lld/sensorimotor.md#18-验收)验证。 |
| <a id="term-prediction"></a>**`Prediction`** | 对已固定动作在指定时距后的观测所作的有界预期，关联输入状态与模型来源。 | [Sensorimotor](lld/sensorimotor.md#81-预测角色与用途)区分候选预测和提交关联预测。缺失记原因，过期只留诊断。预测不能代替 Action、Receipt 或真实 feedback。 |
| <a id="term-prediction-error"></a>**prediction error** | 按适用判据比较预测与匹配观测所得的偏差。 | [正式闭环](lld/sensorimotor.md#11-prediction-error)只使用匹配实际提交的预测。无匹配不计误差。误差不是 `entelea_result_t`，不能直接改写 Action result。 |
| <a id="term-feedback"></a>**feedback** | Action 后来自数字或物理目标的样本、状态事件或测量数据。只有关联、来源、时基和窗口均符合时，才可能成为 readback/evidence。 | feedback 本身不保证已提交、来自目标或足以确认 effect。 |
| <a id="term-action-intent"></a>**`ActionIntent`** | [AI Core](lld/ai-core.md#53-输出) 在准入前固定的动作意图，指明操作、参数、版本依据和有效期。 | 意图先于针对它的预测，不表示授权、提交、运行或完成。 |
| <a id="term-action-candidate"></a>**`ActionCandidate`** | [仲裁](lld/ai-core.md#7-action-candidate-与仲裁)时比较的动作候选，引用动作意图和取舍依据。可来自快慢环或独立事件引出的恢复提案。 | `goal_origin` 不提供优先级或权限。独立停止不参加仲裁。入选后仍须转换为 ActionRequest 并由 Action Broker 裁决。 |
| <a id="term-action-lease"></a>**`ActionLease`** | 动作选中并[复核](lld/ai-core.md#63-异步失配)后才签出的短期本地租约，绑定意图、决策依据和有效期。 | lease 不授予 capability，不跨进程转移权限，也不证明已经执行。 |
| <a id="term-plan-proposal"></a>**`PlanProposal`** | Slow Loop 生成的多步骤计划提案，含替代方案、版本依据、取消和过期条件，可关联预测。 | proposal 本身不执行；每一步仍须复核、转换并通过 Action Broker。 |
| <a id="term-model-adapter"></a>**`ModelAdapter`** | AI Core 与模型运行时之间的受控调用接口，负责 session、预算、取消、状态和结构化输出。 | ModelAdapter 不是 planner 权威、Action executor 或 policy engine。 |
| <a id="term-exteroception"></a>**Exteroception** | 来自设备外部环境、通信或用户界面的输入类别。 | 仅是输入分类，不表示数据来源已受信。 |
| <a id="term-proprioception"></a>**Proprioception** | 设备自身运动、执行器、App、进程和任务状态的输入类别。 | 不包含外部环境感知；不代表命令已经生效。 |
| <a id="term-interoception"></a>**Interoception** | 设备内部健康、温度、功耗、存储、网络、模型和错误状态的输入类别。 | 不得被直接解释为外部世界状态，也不得改变授权。 |
| <a id="term-goal"></a>**Goal** | 带来源、目标标识、优先级、有效期和约束的期望状态或工作结果；可由设备内部状态或已采纳的外部请求形成。 | Goal 是决策输入，不是权限、Action 或完成声明；外部来源不默认高于自发目标。 |
| <a id="term-goal-origin"></a>**goal origin** | 目标来自 `SELF`、`OWNER_REQUEST`、`PEER_REQUEST`、`SCHEDULED_POLICY` 或独立 `SAFETY` 事件的可追溯分类。 | 只说明来源，不表示 `principal`、权限或优先级；Owner/peer 请求可被采纳、拒绝、延期或协商。 |
| <a id="term-self-directed-goal"></a>**self-directed goal** | AI Core 根据设备稳态、资源、记忆、学习、探索或既有承诺形成的目标。 | 自主形成不扩大 capability；目标必须经过相同仲裁、预算、Broker、Safety 和证据合同。 |
| <a id="term-external-request"></a>**external request** | Owner、用户、peer 或其他系统提出的普通交互或任务请求。[AI Core](lld/ai-core.md#42-竞争与广播) 维护正式接收后的记录和处置结果。 | 收到、选入本轮、采纳为目标和 Action 受理分别判定。有效治理操作不属于普通请求。 |
| <a id="term-commitment"></a>**commitment** | 承诺，[AI Core](lld/ai-core.md#43-goal-形成冲突与外部请求) 已对外承担的目标约束。 | 暂缓计划不解除承诺。收到请求、产生意愿或模型拟写回复都不构成承诺。 |
| <a id="term-impulse"></a>**impulse** | 冲动，[Affect/Drive](lld/affect.md#10-homeostasis-与-drive) 对某项需要给出的有方向、有时限的改变倾向。 | 表达期望变化及迫切程度，不指定动作，不等同于 Goal 或一次采样。 |
| <a id="term-value-evaluation"></a>**value evaluation** | 价值评估，[AI Core](lld/ai-core.md#44-价值评估与计划选择) 根据自身需要、目标和承诺比较候选的预期后果。 | 预测描述可能发生的事，评价说明选择理由。评价不能代替授权。 |
| <a id="term-learning-feedback"></a>**learning feedback** | 学习反馈，[AI Core](lld/ai-core.md#11-学习与适应) 根据实际结果分项记录的奖惩及其归因依据。 | 不等同于物理回读、预测误差、模型训练损失或 Receipt。 |
| <a id="term-learning-progress"></a>**learning progress** | 学习进展，[AI Core](lld/ai-core.md#11-学习与适应) 在可比条件下核验的能力变化。 | 新奇、尝试次数和自报成功不证明进步。缺可比基线时进展未知。 |
| <a id="term-goal-epoch"></a>**goal epoch** | 同一 Goal 的版本化代次，用于识别旧 plan、intent 或 receipt 是否仍属于当前目标。 | 不能跨不同 goal 直接比较，也不替代 state/safety revision。 |

上述认知概念可用表中中文名。冲动、承诺、价值评估、学习反馈与学习进展
均为领域语义，不新增 API 标识或协议枚举。交换或保存时按所属模块的版本
合同校验。未知必需语义必须拒绝，缺失值不得补成零。正常与异常用例见
[AI Core 验收](lld/ai-core.md#18-验收)和[感受负测](lld/affect.md#14-负向测试)。

### 4.8 模块升级术语

以下定义用于 [HLD 的模块化与升级边界](hld.md#modular-upgrade)，不改变
已有术语的权威归属；具体数据合同仍待实施批次冻结。

| 术语 | 规范定义 | 所有权与限制 |
| --- | --- | --- |
| <a id="term-model-capability"></a>**`ModelCapability`** | 模型实现支持的计算角色、输入输出合同、状态和资源要求的描述。 | AI Core 拥有描述；Sensorimotor 拥有其中引用的观测/预测合同。不是 Broker 的 capability 授权。 |
| <a id="term-model-role"></a>**model role** | 可单独验证的计算职责，包括语言处理、注意力排序、非安全状态估计、前向预测、动作提案与高层规划。 | 中文写“模型角色”。[角色与后端](lld/ai-core.md#131-计算角色与后端)可以多对多，不要求独立进程，不转移个体的选择权。 |
| <a id="term-model-transform"></a>**model transform** | 版本化的模型输入处理或输出映射，包括归一化、张量布局和动作表示转换。 | 中文写“模型数据变换”；由模型适配实现承担，不改写原始观测或授予权限。 |
| <a id="term-model-state"></a>**model state** | 某模型实例持有的隐状态、历史缓存或推理缓存。 | 中文写“模型内部状态”；归适配实例，不是权威 StateEstimate，跨版本复用须有明确兼容合同。 |
| <a id="term-shadow-evaluation"></a>**shadow evaluation** | 只消费获准输入、[隔离状态与派生结果](lld/ai-core.md#132-结果接纳状态与替换)的比较模式，不参与正式决策、学习或执行。 | 中文写“影子评估”；仍需数据、资源和外发授权，不自动授予 trial/stable 资格。 |
| <a id="term-compatibility-set"></a>**compatibility set** | 一次激活所需的产物版本、接口、模型数据变换和目标配置的绑定集合。 | 中文写“兼容集合”；Update/Delivery 管资格，领域与平台验证各自兼容条件，不另建授权体系。 |

`ModelCapability` 是待实施批次冻结的版本化数据合同名称，不是新授权类型。
其他五项是设计术语，不新增公共 API、枚举或持久状态；允许上表所列中文
短名，不使用“模型能力令牌”“统一世界状态”等混淆权限与派生数据的别名。
版本/未知值遵守 [Common](lld/common.md#7-schema序列化与版本投影)。
角色、变换、状态与影子隔离的定义及负测见
[AI Core](lld/ai-core.md#131-计算角色与后端)、
[Sensorimotor](lld/sensorimotor.md#52-消费者输入合同)；
兼容集合及混搭/回滚负测归 [Update/Delivery](lld/update-delivery.md#model-upgrade)。

### 4.9 固定功能与自动化技能

| 术语 | 规范定义 | 所有权与限制 |
| --- | --- | --- |
| <a id="term-autonomic-maintenance"></a>**autonomic maintenance** | 自主维持，按设备合同持续调节运行所必需的状态。 | [安全与身份](lld/safety-identity.md#fixed-control)约束，平台执行。不同于可暂缓的维护目标或巡检。 |
| <a id="term-fixed-reflex"></a>**fixed reflex** | 固定反射，由指定输入触发、在既定范围内完成的底层局部响应。 | [安全与身份](lld/safety-identity.md#fixed-control)约束，平台执行。快环技能不能因响应很快就成为固定反射。 |
| <a id="term-protected-system-app"></a>**protected system App** | 受保护系统 App，独立部署策略限制个体停用或更换的受管软件单元。 | [App Manager](lld/app-manager.md#protected-system-app)管理实例。不是特权主体，不能替代底层保护。 |
| <a id="term-behavior-mapping"></a>**behavior mapping** | 行为映射，在指定情境与触发条件下提出动作的版本化规则。获准启用的习得映射可供快环复用为自动化技能。 | [AI Core](lld/ai-core.md#behavior-mapping)负责匹配和选择。映射不等于 App，也不是执行许可。 |
| <a id="term-procedural-memory"></a>**Procedural Memory** | 程序记忆，保存可复用步骤、条件和版本依据的记忆域。 | [存储与记忆](lld/storage-memory.md#8-procedural-memory)管理记录。保存步骤不能使映射生效。 |

以上使用表列英文或中文名，不以“本能”或“固定 App”混称。它们是设计
概念，不新增 API、协议字段或状态值。使用时按所属合同核对版本，未知
必需语义不得启用。正常与失败用例见[固定功能](lld/safety-identity.md#12-负向测试)、
[受保护系统 App](lld/app-manager.md#16-验收与负测)、[行为映射](lld/ai-core.md#18-验收)
和[程序记忆](lld/storage-memory.md#20-验收与负向测试)。

## 5. 禁用或受控写法

| 避免写法 | 使用写法 | 原因 |
| --- | --- | --- |
| “动作一定未执行” | 指定 `ENTELEA_E_NOT_SENT` 的独立证据条件 | `TIMEOUT`、`IO` 和取消都不证明未提交 |
| “回执已确认成功” | `state=SUCCEEDED` 且分别说明 `result` 和 `effect` | Receipt 的生命周期、逻辑结果和物理效果是三类事实 |
| “能力是权限” | `manifest` 声明能力；`capability`/`permit` 表示授权 | 声明和授权必须分开 |
| “sender 就是 principal” | 只从可信本地 IPC/host 上下文获得 `principal` | 网络或 App 自报身份不可升格 |
| “ACK 代表执行完成” | transport ACK 仅代表传输层确认；Receipt 记录执行状态 | 两者的语义和故障边界不同 |
| “ledger/journal/audit 是同一存储” | 分别写 `Receipt ledger`、journal 介质和 `audit` 事件 | 权威语义与实现介质不可互换 |
| “脑式三环”“像大脑一样...” | `Fast Loop`、`Slow Loop`、`Safety Path` | 架构隐喻不构成可验证合同 |
| “状态码” | `Receipt state`、`result code` 或 `effect` | “状态码”无法区分三字段 |
| “摘要就是内容地址” | `digest`，并注明算法、长度和 canonical bytes | 裸摘要缺少校验前提 |
| “效应副本”或 `efference copy` | predicted observation、command expectation 或 `Prediction` | 原词来自研究类比，不能代替有版本和时效的预测数据合同 |

## 6. 新术语准入

新增术语必须同时说明：

1. 规范英文写法和大小写；
2. 中文定义、适用对象和明确不包含的含义；
3. 语义所有者与关联 LLD；
4. 允许短名、禁用同义词和与相邻术语的区别；
5. 是否属于 API/协议标识，以及版本和未知值规则；
6. 对应正常和负面测试对象。

术语未满足上述条件时，应在当前 LLD 标记为未决，不得为方便写作发明
第二种定义。

## 7. 文档审查清单

- 每个专有术语是否有唯一规范写法和语义所有者？
- 首次出现是否链接术语表并给出必要中文说明？
- 缩写、字段名、枚举值和 API 标识是否使用反引号？
- 是否把 `state`、`result`、`effect`、ACK、evidence 或 audit 混为同义词？
- 是否把声明、身份、授权和执行结果混为同一事实？
- 是否存在隐喻、未定义 Linux/OS 词汇或平台专属假设？
- 未决合同是否明确标记，且没有通过措辞暗示已经冻结？
- 规则是否能转换成可执行测试、负测或明确拒绝路径？
