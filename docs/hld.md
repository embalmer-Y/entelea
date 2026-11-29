# Entelea 系统高层设计（HLD）：AI 运行核心与自治设备

> 状态：**D13 HLD 草案，台账状态为 `needs_owner_review`**。可在隔离目标中
> 建立 LLD 和非生产实验，但本文不批准硬件、制造、外发、付费模型、复制
> 或把实验行为接入产品。
>
> 已删除的 v4 把“职责令牌 / 工厂授权 / 角色森林”误作架构中心。本 HLD 以 owner
> 2026-11-26 的再次说明为准：**每台设备运行 AI Core；AI Core 通过统一
> 控制面管理设备上的 App、通信、存储和 I/O；ARM/x86 Linux/Windows 提供
> 完整 Agent 与 Factory 能力；MCU/Zephyr 提供受限 Agent；设备经 Zenoh
> 协作；最终目标是可自管理、自扩展、自制造和受控自复制的具身智能。**
>
> 本 HLD 是唯一架构候选；模块细节见 [LLD](lld/)。

## 模块 LLD

- [AI Core](lld/ai-core.md)
- [Action Broker](lld/action-broker.md)
- [Sensorimotor](lld/sensorimotor.md)
- [Affect/Drive](lld/affect.md)
- [App Manager](lld/app-manager.md)
- [更新/交付](lld/update-delivery.md)
- [通信](lld/communication.md)
- [存储与记忆](lld/storage-memory.md)
- [可观测性](lld/observability.md)
- [安全与身份](lld/safety-identity.md)
- [Linux 平台](lld/linux.md)
- [Windows 平台](lld/windows.md)
- [Zephyr 平台](lld/zephyr.md)
- [Factory](lld/factory.md)
- [具身 I/O 与复制](lld/physical-io.md)

## 1. 一句话定义

> Entelea 是跨平台设备 AgentOS：设备上的 AI 运行核心统一感知状态、规划
> 目标、运行 App 和工具，并通过受控接口操作设备能力；平台保留独立的身份、
> 权限、安全、资源、审计和物理互锁，不允许 AI Core 绕过。

“全面控制设备”的准确含义是：

- AI Core 是所有软件行为的总编排者；
- 它可控制平台明确暴露的 App、文件、命令、网络、存储和 I/O；
- 它不能直接获得生产密钥、修改安全启动根、伪造 Receipt 或重试未知物理
  效果；
- 安全控制核和物理互锁拥有最终否决权。

目标不是让模型获得不受限 root，而是让所有可治理能力都有统一 Agent
入口，同时把信任和安全放在更小、可验证的控制核。

## 2. v4 纠偏

以下 v4 主线不再决定系统架构：

- `M → R → FM` 授权森林；
- “职责目录”作为全部规划锚点；
- 工厂通过签发角色控制设备；
- 同一职责分叉作为多设备冲突的根模型；
- Factory 同时被当成节点、App、能力和权威来源。

“职责”“角色”若在具体产品中有价值，可以是策略或业务对象；它们不定义
AgentOS、App 管理、命令执行、通信或 Factory 的底层结构。

## 3. 目标分层

1. **设备自治**：观察自身、判断故障、运行/停止 App、恢复服务和更新软件。
2. **Agent 操作系统**：AI Core 使用文件、命令、网络、模型、存储和领域工具。
3. **完整计算平台**：ARM/x86 Linux/Windows 具备完整文件、命令、编译、
   EDA/CAD 和模型能力。
4. **嵌入式受限平台**：MCU/Zephyr 使用 Core-Lite，不开放任意 shell/进程。
5. **多设备协作**：通过 Zenoh 交换能力、状态、任务、结果和产物引用。
6. **Factory**：完整平台设计软件、固件、PCB、结构件与验证/制造流程。
7. **具身扩展**：设备设计、接入和管理新 I/O，扩大物理世界可控面。
8. **长期复制**：在受控工厂完成组装、烧录、校准、身份注入和有限复制。

首期不承诺 MCU 大模型、任意物理控制、自动采购/产线控制、复制密钥或
无边界自复制。工程验证通过也不等于真实设备或产品验收通过。

## 4. 总架构

```text
用户 / Owner / 其他设备 / 外部系统
                 |
        Intent / State / Task / Artifact
                 v
┌───────────────────────────────────────────────────────┐
│                      AI Core                          │
│ 感知 -> 记忆/上下文 -> 规划 -> 工具选择 -> 执行监控    │
│ 模型可替换；计划不等于权限，也不等于完成              │
└────────────────────────┬──────────────────────────────┘
                         | ToolRequest
                         v
┌───────────────────────────────────────────────────────┐
│            Device Control / Action Broker             │
│ 身份 · 能力 · 预算 · 审批级别 · 沙箱 · 回执 · 审计      │
└───────┬──────────┬──────────┬──────────┬──────────────┘
        |          |          |          |
        v          v          v          v
   App Manager   Comm       Storage    Factory Service
   Update        Observ.    Memory     Tools/Workcells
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
| AI | 目标、上下文、规划、工具选择、解释 | 直接 root、签名或改安全策略 |
| Control | capability、预算、审批、沙箱、动作与 Receipt | 把模型文本当真实结果 |
| System Services | App、通信、存储、记忆、更新、Factory | 绕过 Control 直达硬件 |
| Platform | OS/RTOS 进程、文件、网络、驱动 | 实现业务规划或安全策略 |
| Safety | 信任、密钥、输出、停机、审计锚 | 依赖模型或云 |

## 5. AI 运行核心

AI Core 是多时钟、多记忆、双过程控制栈，不是单个 LLM 循环。本结构借鉴
双过程认知、预测处理、层级运动控制和动作选择机制，但不声明意识或
主观体验。设备控制栈可分为 L0–L4，但 AI Core 本体只包含
L1 Fast、L2 Slow、L3 Consolidation 和 L4 Development；L0 Safety/Servo
属于独立 Safety/Platform Plane，不依赖 AI Core、模型或云。

```text
Owner / Sensors / Apps / Peers / Interoception
                    |
                    v
       Sensor Fusion + State Estimation
                    |
       World Model + Prediction Error
                    |
           Attention / Salience Gate
                    |
        Bounded Global Cognitive Workspace
             /                    \
            v                      v
       Fast Loop                Slow Loop
 FSM/Rules/Skills            LLM/Search/Simulation
            \                    /
             v                  v
          Action Selection / Arbitration
                    |
                    v
             Action Broker
                    |
    Services / Apps / Tools / Safety / Actuators
                    |
             Real Feedback + Receipt
                    |
          Memory + Affect + Learning
```

### 5.1 五层控制时钟

| 层 | 作用 | 目标周期 | 降级 |
| --- | --- | --- | --- |
| L0 Safety/Servo（AI Core 外部） | e-stop、互锁、固定反射、底层闭环 | μs–ms | Safety/Platform Plane 独立运行，不依赖 AI |
| L1 Fast Loop | 规则、FSM、已批准 Skill、小模型 | ms–s | Slow 不可用时保留获准技能 |
| L2 Slow Loop | LLM、检索、规划、搜索、模拟 | s–min/h | 异步失败，不阻塞固定功能 |
| L3 Consolidation | 情景/语义/程序记忆与索引 | 空闲/周期 | 延迟、限流、删除安全优先 |
| L4 Development | Skill/model/product 参数候选 | 版本/试用 | 只产生候选，必须晋升/回滚 |

Zephyr 可提供独立 L0 + 有限 L1 AI Core；Linux/Windows Full profile 提供
独立 L0 安全边界 + L1–L4 AI Core。L1–L4 只能经 Action Broker 请求受限
动作，不能取得 L0 的直达控制权。

### 5.2 Global Cognitive Workspace

每轮产生有限 `CognitiveFrame`：

```text
frame_id / goal_epoch / state_revision / safety_revision
attention_items[]
perception_summary[]
interoception_summary
world_beliefs[]
prediction_errors[]
active_skills[]
working_memory_refs[]
affect_snapshot
active_action_lease / latest_receipts
confidence / uncertainty / resource_headroom
```

Workspace 是当前决策的有界公共状态，不是无限黑板。Salience 只决定哪些
内容进入本轮，不决定权限。排序可使用目标相关、novelty、prediction
error、uncertainty、urgent/safety priority 和有限 affect weight。

### 5.3 Fast Loop

Fast Loop 使用：

- 固定 FSM、behavior tree、状态表、规则；
- 已签名并经过 trial 的 Skill；
- 小模型或确定性分类器；
- 最近 state/receipt 和短窗口；
- 预计算的 capability/safety envelope。

Fast Loop 只产生 `ActionIntent`，其中包含 goal/state revision、Skill 版本、
候选 ActionRequest、预测反馈、expiry、confidence 与 fallback。它不能动态
生成权限、Shell、原始驱动代码或未登记工具。

当状态不匹配、多个动作冲突、uncertainty/prediction error 超阈值、需要跨
App/设备规划或需要记忆/Factory 时，Fast Loop 升级到 Slow Loop。

### 5.4 Slow Loop

Slow Loop 是异步认知/规划面：

- 读取受限 context 与 memory projection；
- 进行检索、模型推理、world simulation、反事实比较；
- 生成 Plan、ToolRequest、候选 Skill、FactoryJob 和解释；
- 维持 budget、deadline、cancel、expiry、state revision；
- 返回时重新核对 goal/safety/capability revision。

Slow 输出只进入 Action Broker 或证据/候选面，不能抢占未授权设备动作。
模型/网络不可用时，Fast Loop 与固定功能继续，Slow capability 显式
`UNAVAILABLE/DEGRADED`。

### 5.5 动作仲裁

Fast/Slow/Owner/Peer/Safety 候选共享 Action Arbitration：

1. safety hard veto；
2. principal/capability/policy；
3. state/safety/capability revision；
4. 目标、资源和互斥；
5. priority/confidence/cost/deadline；
6. affect 只作为有限 tie-break、探索或谨慎参数。

选中动作获得短期 `ActionLease`。lease 到期、目标变化或 safety revision
变化时取消；取消不撤销已发生效果。

### 5.6 感知—运动闭环

设备 I/O 采用“预测—动作—反馈”：

```text
SensorSample -> State Estimate -> Prediction
             -> ActionIntent -> Broker/Adapter
             -> Efference Copy + Command
             -> Real Feedback -> Prediction Error
```

每个 sample/command 带 source、clock/sequence、quality、uncertainty、
calibration 和 revision。预测相符不等于动作完成；只有真实 readback/
Receipt 才可得到 `CONFIRMED`。

Zephyr 强调 ms 级本地反馈；Linux/Windows 还可加入视觉、音频、GUI、
process/filesystem/model 与 peer feedback。详细接口见
[Sensorimotor LLD](lld/sensorimotor.md)。

### 5.7 记忆、情感与适应

AI Core 使用分离记忆：

- Sensory Buffer；
- Working Memory / Global Workspace；
- Episodic Memory；
- Semantic Memory；
- Procedural Memory / Skill；
- World Model；
- Affect Tag；
- Audit/Evidence。

情感模块定义 valence、arousal、urgency、uncertainty、energy pressure、
interaction relevance 等有界内部状态。它们可影响 attention、Slow
escalation、验证强度、记忆巩固和交互语气，但不能授权、确认、修改安全
判据或删除证据。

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

每个动作经过：

1. schema、版本、sender、目标校验；
2. principal + capability + scope 交集；
3. CPU/内存/功耗/模型/网络/外发预算；
4. 风险级和审批政策；
5. 平台隔离执行；
6. Accepted/Running/Terminal Receipt；
7. 来源、输入摘要、产物、资源使用和审计。

继续沿用：

- `Accepted != Completed`；
- `Cancelled` 不撤销已发生效果；
- `effect=UNKNOWN` 的非幂等动作不自动重试；
- I/O 成功需要真实 readback 或明确契约，不能只看函数返回。

## 7. 基本系统服务

| 服务 | 责任 | 现树可复用基础 |
| --- | --- | --- |
| App Manager | 安装、运行、停止、权限、试用、回滚 | package、Wasm、delivery |
| Communication | Zenoh、状态、任务、回执、重连 | 从零实现（旧 net/依赖状态已删除） |
| Storage | config、KV、对象、产物、审计 | storage/config |
| Memory | 工作记忆、经历、检索、删除、来源 | memory |
| Cognitive State | Workspace、Attention、World Model、Prediction Error | 从零实现（旧 assistant 已删除） |
| Affect/Drive | bounded valence/arousal/urgency/内感受调制 | affect/adaptation |
| Sensorimotor | sample/state/prediction/feedback/effector closed loop | 从零实现（旧 media 接口已删除；safety/capability 的输出路径可复用） |
| Update | 验签、A/B、stable/rollback | package/delivery |
| Capability | 真实设备接口、实例、健康 | 从零实现（旧 capability/desc 已删除；perm.c 暂留待替换） |
| Resource | CPU/内存/功耗/模型/Factory 配额 | 从零实现（旧 resource 只做电流预算，已删除）；guard 的日额与风暴闩锁可复用 |
| Safety Gateway | 输出状态、限幅、停止、驱动提交 | safety |
| Factory | 数字设计、构建、验证、workcell 提交 | factory/forge |

服务通过窄契约通信，不形成万能 manager。

## 8. 平台 Profile

| 能力 | Zephyr Core-Lite | Linux Full | Windows Full |
| --- | --- | --- | --- |
| 常驻 AI Core | 有限 L1（L0 在 AI Core 外） | L1–L4（L0 在 AI Core 外） | L1–L4（L0 在 AI Core 外） |
| 快环/慢环 | 快环必选；慢环可选/远端 | 本地/远端慢环 | 本地/远端慢环 |
| Sensorimotor | 有界本机传感/输出闭环 | 多模态+OS/网络/工具 | 多模态+OS/网络/工具 |
| 记忆 | bounded buffer/episodic | 分层 memory/index | 分层 memory/index |
| Affect/Drive | compact deterministic vector | 完整有界 state/adaptation | 完整有界 state/adaptation |
| App | Wasm、候选 Lua | Wasm/Lua/process/container | Wasm/process/service/sandbox |
| Shell/命令 | 默认无 | 有，受控 | 有，受控 |
| 文件 | 固定分区/窄路径 | workspace + 批准路径 | workspace + ACL 路径 |
| 编译/EDA/CAD | 无 | 可用 | 可用 |
| Zenoh | pico | native/binding | native/binding |
| Factory | 无 | 可装载 | 可装载 |

### 8.1 Zephyr Core-Lite

MCU AI Core 是轻量调度器，不是在 MCU 上移植完整桌面 Agent：

- 设备模型、App、策略和固定工具表；
- 确定性规则 + 可选小模型/远端规划；
- 一个或多个受限 Wasm/Lua App；
- 无任意 shell、任意文件系统或私钥读取；
- 有界上下文、观测和结果记忆；
- Zenoh-Pico 能力/状态/任务/结果；
- 模型或云失效时保留固定功能。

设备能力可分为独立 `L0 Control`、`L1 Agent-Lite`、`L2 Edge Agent`；其中
只有 L1 及以上属于 AI Core，接口存在不表示已实现相应层。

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

## 9. App 与工具模型

```text
App = FixedNative | Wasm | Lua | LinuxProcess |
      WindowsProcess | WindowsService | Container | VM | RemoteAdapter
```

AppManifest 声明 id/version/platform/architecture/entry、capability、数据
类别、CPU/内存/网络/I/O/模型/外发预算、依赖、健康判据、digest/signature、
builder/evidence 和 candidate/stable/rollback policy。

AI Core 可以查询、安装候选、启动、停止、回滚和选择 App，但不能修改权限、
绕试用、读取别的 App 数据，或把 App 自述当完成。

编译器、Shell、EDA、CAD、测试器和制造网关都是受控 Tool：

```text
AI Core -> ToolRequest -> Action Broker -> Isolated Runtime
        -> Artifact/Receipt -> Evidence Store
```

仓库内 DeepSeek harness 实现 Session、有限读取、候选生成、预算、取消和
Evidence Export；首期不提供任意宿主 shell。DeepSeek 是 D09 已选的唯一
编程引擎，OpenHands 已退出现行代码、工具 pin 和依赖锁。harness 不决定
生产签名、部署、用户接受或物理工艺。

## 10. 身份、能力与信任

身份至少分为 `OWNER / DEVICE / AI_CORE / APP / TOOL / PEER / FACTORY /
BUILDER / WORKCELL`。`FACTORY` 是能力 profile，不是自动可信身份。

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
3. AI Core/App/Tool 不读取私钥；
4. 控制核只暴露受限验签/签名请求；
5. 更新、构建、复制和配对均可追溯。

## 11. ActionRequest 与自动化级别

```text
ActionRequest
  request_id / parent_goal_id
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

| 级别 | 允许动作 | 示例 |
| --- | --- | --- |
| L0 Observe | 只读 | 状态、列表、诊断 |
| L1 Workspace | 隔离工作区计算 | 编辑、编译、仿真、CAD |
| L2 Managed System | 软件生命周期 | App、配置、更新 |
| L3 Device I/O | 有界设备动作 | GPIO、相机、音频、受限执行器 |
| L4 Physical Process | 工艺/试验 | 烧录、装配工具、供电/复位 |
| L5 Replication | 生产并启用新设备 | 造板、组装、身份注入、复制 |

以上 Action 级别与认知栈层号是两套独立编号。Action L0–L3 可在长期策略
内自动化；Action L4–L5 需要授权工作单、安全区域、急停、
数量/能量预算和独立停止面。无人值守只表示审批前置为可验证策略，不表示
删除物理安全。

## 12. 存储、记忆与审计

| 域 | 内容 | AI 可见性 |
| --- | --- | --- |
| Identity | 设备公钥/策略锚 | 不读私钥 |
| Policy | owner 授权、风险级、预算 | 通常只读 |
| App | candidate/stable/manifest | 按权限 |
| Sensor Buffer | 最近传感、序列、quality/uncertainty | 当前认知轮 |
| Working Memory | CognitiveFrame、goal、plan、active receipt | Agent 读写，严格有界 |
| Episodic | 经历、动作、因果和来源 | 同意/删除/分类 |
| Semantic | 实体、关系和可验证知识 | 来源/版本/撤销 |
| Procedural | Skill、FSM、工具步骤和参数 | 版本化/只读稳定集 |
| World Model | 状态转移、预测误差和校准 | 版本化 |
| Affect Tag | valence/arousal/novelty 等派生标签 | 与父记忆绑定 |
| Artifact | 源码、二进制、EDA/CAD、报告 | 内容寻址 + 权限 |
| Audit | 动作、拒绝、回执、归属 | App 不可改 |
| Secret | 云凭据、签名请求、制造令牌 | 只经窄 broker |

采集不等于保存/上传；MCU 只保留有界环和摘要；Secret 不进入模型上下文。

## 13. Zenoh 通信

### 13.1 采用方式

- Full profile 使用 Zenoh native/C binding；
- Zephyr 使用 zenoh-pico；
- 首期 client + 显式 locator + router relay；
- 不依赖组播发现；
- 固件、源码、PCB、CAD 等大产物不内联消息。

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
- 取消时终止完整子进程树。

删除、提权、凭据、签名、部署、硬件和制造属于高风险级，不进入默认 shell
capability。

## 15. Factory 数字设计

Factory 是 Full AI Core 装载的高能力工具域：

```text
Goal
 -> Requirements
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
| Agent 编程 | owner 批准的 harness | Workspace/Tool adapter |
| 证明 | SLSA、in-toto、CycloneDX | attestation + BOM |

调研确认 KiCad CLI 支持 headless BOM、Gerber、drill、ERC/DRC；FreeCAD 支持
console/headless Python API。具体版本和完整自动化覆盖仍需实验。

FactoryJob 至少包含：

```text
FactoryJob
  requirement / target_profile
  architecture_constraints / safety_constraints
  allowed_tools / resource_budget
  output_contract / verification_plan
  artifact_repository / approval_level / lineage
```

Factory 可以生成候选，但不能修改可信验收标准、读取产品签名私钥、直接把
候选标 stable、自动部署或直接控制未经批准的 workcell。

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
| E3 Assisted Fabrication | 提交已验产物到授权产线 | 人/政策工作单 |
| E4 Assisted Assembly | 编排烧录、装配、测试和校准 | 授权 workcell + 互锁 |
| E5 Bounded Replication | 复制有限数量的验证设备 | 独立 permit |
| E6 Long-term Embodiment | 自维护、自扩展制造闭环 | 新独立安全/治理评审 |

E5/E6 是长期目标，不是本轮实现。复制必须：

1. 为每个子设备生成唯一身份和私钥，禁止复制父密钥；
2. 不复制或修改安全启动根、控制核和审计策略；
3. 有实例、材料、能耗、时间和费用硬上限；
4. 保留 recipe/toolchain/parent/provenance；
5. permit 可撤销、过期和停止；
6. 装配/烧录 unknown 不重放；
7. 所有新实例可发现、可审计、可停用；
8. 复制机制不能直接访问其他制造端点。

## 18. 现有源码映射

| 现有模块 | v5 角色 | 迁移原则 |
| --- | --- | --- |
| `framework/common` | 公共类型与协议原语（time、action、cbor、sha256） | 保留 |
| `framework/runtime/supervision` | DeviceState/故障底座 | 暴露给 AI Core |
| `framework/execution/safety` | Safety Plane | 保持独立 |
| `framework/execution/capability` | `perm.c` 暂留：`delivery`/`wasm_host` 的权限检查仍依赖它 | 待 `control/` 身份与能力模型落地、产品路径换接后删除重写 |
| `framework/execution/task` | 已删除（2026-11-29）：旧 task 状态机与 `common/action.c` 重复 | Action Broker 从零实现 |
| `framework/execution/resource` | 已删除（2026-11-29）：只做电流预算 | 多资源配额从零实现 |
| `framework/services/package` | App runtime/package | 接入 App Manager |
| `framework/services/delivery` | candidate/stable | 接入 Update Manager |
| `framework/services/net` | 已删除（2026-11-29）：依赖状态并入 Communication | Communication 从零实现 |
| `framework/common/queue.c` | 已删除（2026-11-29）：有界队列 | 随 Communication 重新实现 |
| `framework/services/storage` | KV/meta/audit | 增加对象/产物后端 |
| `framework/services/assistant` | 已删除（2026-11-29）：旧辅助智能闭环与模型策略层 | AI Core 从零实现 |
| `platform/{,zephyr/}https_*` | 已删除（2026-11-29）：手写 HTTP/JSON 解析与板端 TLS 传输 | Model transport 随 AI Core 重新实现 |
| `framework/services/memory` | 有界经历 | Memory 后端之一 |
| `framework/services/affect` | 四维驱力/适应原型 | 接入 Affect/Drive service |
| `framework/services/media` | 已删除（2026-11-29）：只有假后端的可选采集接口 | Sensorimotor 另行实现，不复用它 |
| `platform/linux` | Linux baseline | 扩展 Full profile |
| `platform/zephyr` | MCU baseline | 实现 Core-Lite |
| `platform/windows` | 尚不存在 | 独立平台批次 |
| `factory/forge` | 当前软件候选 Factory | 扩展 EDA/CAD/证据面 |

先建 facade/合同，再逐步迁移实现；不为统一目录名批量复制旧模块。

## 19. 目标目录

以下只作规划，不在本批创建空目录：

```text
framework/
  common/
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

CDDL 定义跨语言语义；Full profile 可提供 JSON 投影，Zephyr 使用 CBOR。
首批：

1. DeviceDescriptor
2. CapabilityManifest
3. ModelCapability
4. AppManifest
5. ToolManifest
6. Goal / Plan
7. ActionRequest / ActionReceipt
8. SensorSample / StateEstimate / Prediction / Feedback
9. CognitiveFrame / AttentionItem / AffectState
10. MemoryEntry / MemoryQuery / SkillDescriptor
11. ArtifactDescriptor / Attestation
12. PeerOffer / Task
13. FactoryJob
14. ProvisioningRecord
15. ReplicationPermit（仅 E5）

协议版本化；未知字段、类型和版本必须 fail-closed 或使用明确投影。

## 21. 实施批次

### AIC-0 设计冻结

确认 v5、平台矩阵、Windows 隔离、Factory 工具面与 L4/L5 边界。

### AIC-1 共同控制合同

DeviceDescriptor、CapabilityManifest、ActionRequest/Receipt、identity、
effect/idempotency/unknown；兼容现有 TSAP/delivery ABI。当前公共 Action
状态合同已完成首批，完整 Broker 尚未接入。

### AIC-2 Cognitive/Sensorimotor 数据合同

SensorSample、StateEstimate、Prediction/Error/Feedback、CognitiveFrame、
AttentionItem、Goal/Plan revision 和 Affect snapshot。先只做 host schema、
序列化、状态 mismatch 和闭环负测，不接 OS/硬件。

### AIC-3 Fast Loop + Linux Full

FSM/rules/approved Skill、Workspace top-N、Fast action intent、Linux 文件/
命令隔离与 App/Tool 生命周期；验证 Slow 不可用时的固定闭环。

### AIC-4 Slow Loop + ModelAdapter

LLM/search/world model 的异步 Plan、stale revision、budget/cancel、工具调用；
先在开发 workspace 中验证，不写安全策略或生产部署。

### AIC-5 分层记忆与 Affect

Working/Episodic/Semantic/Procedural/World Model、consolidation、delete
propagation、Affect/Drive/Interoception；情感关闭/损坏时 Fast Loop 与独立 L0 Safety
仍工作。

### AIC-6 App 与存储统一

多 App、统一包/试用、对象/产物/Memory 后端和 SecretStore。

### AIC-7 Zenoh

descriptor/capability/state、task/receipt、Artifact URI、签名和重放防护。
增加 peer observation/frame，不允许对端直接执行本地动作。

### AIC-8 Windows Full

服务、文件/命令、Restricted Token、Job Object、AppContainer/Sandbox，
并对拍 Linux 合同。

### AIC-9 Zephyr Core-Lite

受限 App、WAMR/Lua、Zenoh-Pico、模型适配、update 与资源实测。
Fast Loop、Working State、sensor feedback 必须独立于慢模型运行。

### AIC-10 Factory 数字设计

软件、KiCad、FreeCAD/OpenSCAD、DRC/ERC、构建、测试和证据图。
Factory 是 Slow/Development Loop 的工具域，不替代设备控制。

### AIC-11 具身扩展

I/O/driver/calibration、readback、烧录/试验/装配适配器和安全 workcell。

### AIC-12 复制研究

身份、permit、lineage、上限、停止、撤销、逃逸和 unknown 负测；未通过
独立政策和硬件评审前不进产品。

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

### Full 平台

- 文件路径/symlink、进程树、网络、凭据和私钥拒绝；
- CPU/内存/PID/output/time 预算；
- Linux/Windows 同一 Action 语义；
- development/production profile 不混称。

### Zephyr

- RAM/flash/栈/线程/队列实测；
- Fast/Slow/Workspace/Affect 的过载与失效降级；
- 无 shell/任意文件；
- WAMR/Lua 停止、配额和恢复；
- 网络、模型、存储失效时明确降级。

### Memory/Affect

- Working/Episodic/Semantic/Procedural/World Model 域隔离；
- source/consent/delete/consolidation/restore 负测；
- Skill candidate 经过 trial/promote/rollback；
- Affect off/stale/high 的安全拒绝结果不变；
- model text 不能直接写 Affect、semantic truth 或 approval。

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

## 23. 当前阻塞

以下是已验证的现树基础问题：

1. production provisioning/trust root 未可靠进入启动路径；
2. 试用权限、预算与签名域仍未完全绑定；
3. 同址 native principal 不能提供强隔离；
4. 文件、存储、进程和 I/O 缺统一 capability enforcement；
5. 审计 actor/归属不完整；
6. 发布队列无送达回执，不能承担控制语义；
7. 单实例 WAMR 不满足多 App Full 形态；
8. 尚无统一 AI Core/Plan/Action Broker/Receipt schema；
9. Linux 非完整 Agent、Windows 平台尚不存在；
10. Factory 尚未覆盖 EDA/CAD/制造证据链；
11. 设备私钥、安全启动和 attestation 尚未形成产品信任链；
12. 板级模型、时钟、持久记忆、物理停止和真网/长期验收仍 blocked；
13. 没有 SensorSample/StateEstimate/Prediction/Efference/Feedback schema；
14. 没有 Global Workspace、Attention、Fast/Slow revision 与动作仲裁；
15. Working/Episodic/Semantic/Procedural/World Model memory 尚未分域；
16. Affect/Interoception 未接入 AI Core，现有四维 tick 仍是独立原型。

## 24. 提案不变量

- AI Core 是软件行为的唯一高层编排面；
- App/Tool/I/O 动作都进入 Action Broker；
- Safety Plane 不依赖模型、Factory 或云；
- capability 取 manifest、policy 和宿主授权交集；
- Receipt 是状态事实，模型文本不是；
- unknown 非幂等动作不重试；
- digest、版本、builder、signer 和 target 绑定；
- Zenoh 不等于授权；
- AI Core/App/Tool 不持生产私钥；
- MCU/Linux/Windows 能力不得互相冒充；
- 物理效果由独立回读/安全控制器确认；
- 复制必须身份唯一、数量有限、可撤销和可停止。

签名不保证良善，模型可能受注入，Factory 可产生恶意候选，物理试用可能
先发生影响，分区无法保证强一致，制造偏差不能全由仿真消除。最终复制还
涉及认证、资源和治理，不能只靠更强模型解决。

## 25. 待 owner 裁决

1. v5 已替代 v4；首个实现批次是否以 Action Broker/AI Core 合同为入口；
2. Linux Full 与 Windows Full 优先顺序；
3. Zephyr Core-Lite 首期最低能力；
4. 本地模型、云模型或混合形态；
5. D09 已选 DeepSeek harness；继续冻结具体 model/API 生产 pin、隔离、
   工作区、外发、工具和取消/恢复合同；
6. Linux/Windows 生产隔离基线；
7. Zenoh router/peer、TLS 与 endpoint policy；
8. CDDL + CBOR，以及 Full profile JSON 投影；
9. Factory 首期是否同步进入 KiCad/FreeCAD；
10. L4/L5 permit、停止和数量上限；
11. Secure Boot/MCUboot/attestation 目标档位；
12. 跨设备共享的产物、记忆和凭据边界；
13. Fast Loop 的实现形态、频率与最低获准 Skill 集合；
14. Slow Loop 的本地/远端模型、检索、world-model 与预算；
15. CognitiveFrame/Attention/Salience 的容量和阈值；
16. Affect 向量、内感受输入、适应与关闭/中性策略；
17. Sensorimotor state estimator、prediction error 与反馈确认契约；
18. working/episodic/semantic/procedural/world-model memory 的后端与巩固。

## 26. 调研依据

- Zenoh 1.10.2 已发布；zenoh-pico 面向 constrained C/Zephyr；router 支持 ACL。
- Windows AppContainer 按 capability 限制文件、注册表、网络、设备和进程；
  Job Object 约束进程树、内存、CPU、优先级和时间。
- Linux Landlock 可限制文件与 namespace；官方建议评估 `no_new_privs`。
- WAMR 面向受限设备 Wasm 沙箱；TFLM 使用受限 tensor arena。
- KiCad CLI 支持 headless ERC/DRC、BOM、Gerber、drill。
- FreeCAD 支持 `FreeCADCmd`/console Python API。
- DeepSeek 官方 Chat Completions 与 OpenAI 兼容协议可承载模型调用；仓库内
  harness 对读取和一次性交付做显式白名单，但这不等于已完成产品隔离。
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

## 27. 第一轮评审重点

1. HLD 的多时钟 Fast/Slow/Cognitive Workspace 是否替代 v4 成为 D13
   唯一方向草案；
2. Fast Loop 的实现形态（FSM/behavior tree/skill/小模型）与 Zephyr
   最低能力；
3. Slow Loop 的本地/远端模型、World Model、检索与预算；
4. Sensorimotor/Prediction/Feedback 的最低 schema 和物理确认边界；
5. Working/Episodic/Semantic/Procedural/World Model 的后端和巩固策略；
6. Affect 向量、Interoception 输入、关闭/中性策略及不得写入的边界；
7. Linux Full 与 Windows Full 的优先级和隔离基线；
8. Factory 首期只做软件，还是同步接入 EDA/CAD；
9. L4/L5 是否只保留长期研究，暂不进入近期产品。

确认这些细节后继续冻结平台合同和实现批次。

## 28. 总开发进度

| 范围 | 进度 | 说明 |
| --- | --- | --- |
| HLD | 已完成 | v5 已成为唯一总架构文档 |
| LLD | 详细首版完成 | 认知、感知—运动、情感、记忆、Broker、平台、Factory 与具身模块均有独立 LLD |
| AIC-1 Action/Receipt 合同 | 首批完成 | 公共类型、状态迁移与 host 合同测试通过；完整 Broker 未接入 |
| AIC-2 Cognitive/Sensorimotor schema | 未开始 | SensorSample/StateEstimate/CognitiveFrame/Prediction/Feedback 仅设计 |
| Fast/Slow/Affect integration | 未开始 | Fast/Slow 仲裁、Attention、Affect、Consolidation 仅设计 |
| Linux Full | 未开始 | 等 AIC-1 合同与隔离 LLD |
| Windows Full | 未开始 | 等接口合同和 Windows 沙箱裁决 |
| Zephyr Core-Lite | 部分基础 | 已有 safety/package/task/net/storage，可逐步接入；Action 合同未接入产品 |
| Factory 数字设计 | 部分基础 | DeepSeek harness v1、预算闸和离线边界测试已接入；真实 API、独立隔离与 EDA/CAD 未验收 |
| 物理 I/O/复制 | 仅设计 | 无硬件、产线或复制实现授权 |

进度规则：LLD 末尾必须更新其模块状态；任何模块完成都必须同步本表。实现
成功不等于物理、产品或安全验收。
