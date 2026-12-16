# 低层设计（LLD）：Zenoh 通信、应用信任与分布式协作

> 本文遵循[术语与文档写作规范](../terminology.md)。
> Communication 只拥有 task/receipt 的网络 envelope、传输、重放和
> DeliveryJournal 语义；Zenoh 不拥有本地授权或 Action 执行权。
> [peer](../terminology.md#term-peer)
> [identity](../terminology.md#term-identity) 不自动成为
> [`principal`](../terminology.md#term-principal)，
> [transport ACK](../terminology.md#term-transport-ack) 不表示 Action
> 已提交、成功或产生效果。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 仍由本机
> [Action Broker](../terminology.md#term-action-broker) 拥有。

## 1. 责任与权威

Communication 提供 Zenoh 路由、presence、descriptor、capability offer、
task、远端 Receipt 投影、
[Artifact](../terminology.md#term-artifact) locator、Factory job 和故障
传播。它只负责发现、路由、传输、网络 envelope 和重放检查；应用层信任、
[sequence](../terminology.md#term-sequence)、target、
[schema](../terminology.md#term-schema)、幂等、
[budget](../terminology.md#term-budget) 和执行授权仍归本节点控制面。

远端 peer 消息最多形成“本地候选意图”，不能直接启动
[App](../terminology.md#term-app)、执行命令、读取文件、调用模型、操作
I/O 或 workcell。对端提出的普通协作任务属于
[外部请求](../terminology.md#term-external-request)，按以下路径处理：

```text
Zenoh -> EnvelopeVerifier -> PeerPolicy -> local request record
      -> Attention -> AI Core evaluation -> adopted goal
      -> Action Broker -> capability + safety -> local Adapter/Executor
```

## 2. Fast Loop、Slow Loop 与本地 Workspace

节点内
[Global Cognitive Workspace](../terminology.md#term-global-workspace) 是
本地有界发布面。Communication 可以把经过信任过滤的状态摘要发布给 peer，
也可以把外部 offer/Receipt 投影成低权限候选输入；它不是跨设备共享权威
真值。

- [Fast Loop](../terminology.md#term-fast-loop) 只发送短反馈、presence、
  health、最新 Receipt 投影和低延迟 telemetry。
- [Slow Loop](../terminology.md#term-slow-loop) 可以异步交换模型/计划摘要、
  task、Artifact 引用和 Factory job。
- [Safety Plane](../terminology.md#term-safety-plane) 只接受可信平台停止、
  互锁和 readback 事实；外部 `safe/approved` 文本不能解锁。
- [attention metadata](../terminology.md#term-attention-metadata) 或
  [Affect/Drive](../terminology.md#term-affect) 跨节点传输时，只能作为去
  标识、有界调制标签；不能替代 identity、authorization、approval 或
  capability。
- peer [World Model](../terminology.md#term-world-model) 只在本地作为
  `DERIVED/PEER` evidence 参与上下文，
  不具有本地原始 observation 的可信等级。

## 3. 运行拓扑

| Profile | 传输形态 | 首期约束 |
| --- | --- | --- |
| Zephyr | zenoh-pico client | 显式 locator、小消息和有界队列 |
| Linux | native/binding client | 可选 router 依赖；不默认 peer mesh |
| Windows | native/binding client | 与 Linux 对齐 schema/QoS |
| Router | managed relay + ACL | 不签发 `principal`，不拥有设备私钥 |
| Direct peer | 预留 | 需独立发现、安全与资源评审 |

控制面不得依赖组播发现。router ACL 和 TLS 只保护传输/tenant 边界，应用
signature、target、schema 和 replay 检查不得省略；反之，应用签名也不替代
router ACL、隔离和资源限制。

### 3.1 Experiment 网络出口

[Experiment Profile](../terminology.md#term-experiment-profile) 可以把实验
网段配置为开放出站连接，以便 Zephyr/Core-Lite 使用远端模型、编程或工具
服务。这里的“开放”只降低 endpoint 预先枚举要求，不取消其它受控边界：

- 请求仍由 Broker 绑定本地主体、goal origin、data class、目的和 budget；
- 开放路由只来自实验网段/域；生产路由、Secret、credential、trust root
  和非实验 locator 不可见；
- 每次连接记录目标类别、实际或归一化 endpoint、数据摘要、字节/token/
  费用、session、cancel 和结果；
- 远端返回的代码、plan、tool call 和状态投影仍进入 candidate/schema/
  validation 路径，不创建本地 principal；
- profile 过期、撤销、lab route 变更或数据类别不符时立即停止新连接。

实验设备可以与公共/半开放模型服务通信，但这不表示所有网络数据可读。
文件、记忆、媒体和凭据必须分别授权；任一外发数据被标为生产或未知
data class 时拒绝。

## 4. 组件

| 组件 | 责任 |
| --- | --- |
| `TransportAdapter` | Zenoh put/query/subscriber/session 生命周期 |
| `KeyspaceGuard` | 编译期 allowlist 与 fleet/node 规范化 |
| `EnvelopeCodec` | CDDL/CBOR、Full JSON projection、大小/version 校验 |
| `SignatureVerifier` | sender key、domain separation、payload digest |
| `ReplayWindow` | sequence/epoch、旧包、重复 task 与 Receipt |
| `LocalTrustPolicy` | peer identity、fleet、消息类型和最高允许级别 |
| `QosRouter` | 分离 telemetry/task/Receipt/Artifact/Factory 队列 |
| `Reconciler` | 重连后 task/Receipt 对账；只重放有证据的幂等 Action |
| `DeliveryJournal` | publish/submit/send-confirmed/unknown 等传输领域状态 |
| `PresenceManager` | lease、stale、partition 和恢复防抖 |

组件名是逻辑职责，不表示额外服务或授权面。`DeliveryJournal` 是 network
delivery 的实现记录，不是
[Receipt ledger](../terminology.md#term-receipt-ledger)；它不得修改 Broker
Receipt terminal state。

## 5. 键空间与消息类别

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

禁止注册单一 `/**` 控制 queryable。所有 key 必须由编码后的 fleet/node/ID
生成，必须拒绝 `..`、separator injection、空段、过长段和跨 node 发布。

key 只是定位和路由信息，不是 capability、principal 或执行权限。Factory
job 和 Physical I/O request 的 key 不得绕过本地
[permit](../terminology.md#term-permit)、Safety Plane 或
Action Broker。

## 6. 应用信封与数据类型

```text
Envelope
  version, message_type
  sender_device, target_device
  sender_key_id, issued_epoch, seq
  schema_id, payload_digest, payload_length
  correlation_id, idempotency_key
  issued_at, expires_at
  payload
  signature
```

```text
PeerTask
  task_id, requester, requested_action_level
  target_capability_offer, arguments_digest
  budget, deadline, approval_ref
  expected_outputs, egress_policy
```

控制消息 domain 必须分离：presence、task、receipt、artifact 和 factory
不得共用签名域。signature 必须覆盖 version、type、target、sequence、
digest、time bound 和 correlation；只签 payload 不满足合同。

`Envelope` 是
[wire protocol](../terminology.md#term-wire-protocol) 对象，不是
`ActionRequestV1`。`PeerTask` 只携带远端请求和 capability offer；它不生成
本地 [`Action`](../terminology.md#term-action) 或
[`capability`](../terminology.md#term-capability)。
`approval_ref` 只能作为
[approval reference](../terminology.md#term-approval-reference) 的远端投影；
接收端仍须独立验证或要求本地审批。

## 7. 接收顺序

1. 读取消息长度并执行协议 timeout 与大小上限。
2. 解析 [schema](../terminology.md#term-schema) 和 version；拒绝
   [unknown value](../terminology.md#term-unknown-value)、未知版本、
   截断和重复控制字段。
3. 验证 sender、key status、signature domain、signature 和 `payload_digest`；
   后者必须满足 [digest](../terminology.md#term-digest) 的算法、长度和
   canonical bytes 约束。
4. 比较 target fleet/node；错误目标只记录拒绝，不得转给本地执行面。
5. 校验 issued epoch、sequence 和 replay window；拒绝旧消息、重复消息和
   非法回绕。
6. 校验 expiry、trust
   [policy](../terminology.md#term-policy)、requested action level 和 peer
   上限。
7. 按已验证的消息类型分流并保留 correlation ID。普通任务的 payload 只
   生成无权限候选对象，任何 sender 字段都不得升格为 `principal`。
8. 普通 `PeerTask` 交给 [AI Core](../terminology.md#term-ai-core)（认知与
   编排模块）[登记并参与注意力竞争](ai-core.md#42-竞争与广播)。记录容量
   不足时明确拒收。已登记但落选或延期的任务保留关联，不投递动作。
9. 仅在采纳目标并选定动作后，才向本机 Broker 提交 `ActionRequest`。
   先复查请求的有效期和撤回状态。Broker 依据本机可信上下文复核
   `principal`、scope、budget 和 approval，不沿用收件时的资格。
10. 保存远端 Receipt projection 和 publish/delivery state；router
    [transport ACK](../terminology.md#term-transport-ack) 不表示本地 Action
    已完成。

步骤 8–9 只针对普通任务。回执、关键反馈和已验证的撤权走各自的控制路径，
不等待注意力。远端取消仍按 §11 校验，聊天内容不能冒充可信停止输入。

## 8. QoS、队列和时序

| 类别 | 语义 | 丢失/重放 |
| --- | --- | --- |
| presence | best effort + age/lease | 可以丢失并计数；不得驱动授权 |
| telemetry | bounded newest-window | 可以丢旧数据，但必须记录 drop |
| control task | durable local submit + idempotency | 只允许合同明确的 retry |
| receipt | queryable local projection | stale state 不得覆盖新状态 |
| artifact | locator + digest，内容端外传 | 分块仍须独立验证整包 |
| Workspace hint | bounded latest-value | 不作为控制消息 |
| Factory job | task 语义 + permit reference | 不得直接下达 workcell |

Fast Loop 的关键 Receipt/stop notification 必须优先于 telemetry；Slow Loop
模型或 Factory 大消息不得阻塞本地 Safety。每类必须使用独立队列和输出
budget，防止媒体、intent 或 telemetry 洪峰饿死 Receipt。

断链时 Broker 可以继续推进已经本地受理的 Action；固定功能不得依赖
Communication。需要对端确认的新 Action 必须返回 `DEGRADED` 或
`UNAVAILABLE`，不得伪造已完成。

## 9. Task/Receipt 与幂等

```text
Network Delivery:
  RECEIVED -> VERIFIED -> ADMITTED_LOCAL -> SUBMITTED
            -> REJECTED

Local Action Receipt:
  ACCEPTED -> CANCELLED
  ACCEPTED -> RUNNING -> SUCCEEDED | FAILED | CANCELLED
```

图中的 network state 由 Communication/DeliveryJournal 拥有。下半部分只描述
本地 `ActionReceiptV1`。通信层只转述 [Broker 状态机](action-broker.md#6-receipt-状态机)
记录的 `state`、`result` 和 `effect`，不能根据网络投递或取消通知推算效果。
AI Core 在[请求评估](ai-core.md#43-goal-形成冲突与外部请求)
中记录的 `ACCEPTED` 表示采纳目标，不是 Broker 受理动作。收到任务也不
表示 Receipt `ACCEPTED`，transport ACK 不能代替 Receipt `SUCCEEDED`。

`VERIFIED` 只说明网络校验通过。对普通任务，`ADMITTED_LOCAL` 记录
AI Core 已完成登记的投递事实。登记失败走 `REJECTED`，不确认正式收到。
是否采纳归 AI Core，不能从网络状态推断。只有实际提交本地动作请求
才能记录 `SUBMITTED`。延期后到期或被撤回的请求保留处置原因，不为
未提交的动作生成 Receipt。

重连对账时，按已验证的发送方、代次和任务标识查找原记录，核对内容
摘要。相同任务不能重复登记或重复形成目标，同一标识对应不同内容时
拒绝并记录冲突。对账不放宽 §7 的重放检查。

`idempotency_key` 必须绑定 sender、target、operation、arguments digest、
epoch 和本地安全 revision。网络回复只能重放 Broker 已持久化的 Receipt
projection，不得要求 Adapter 重算或猜测结果。

只有独立证据证明请求未发送时，Broker 才可使用
`ENTELEA_E_NOT_SENT`；`ENTELEA_E_TIMEOUT` 和 `ENTELEA_E_IO` 不证明未执行。
Receipt `effect=UNKNOWN` 时，非幂等 task 不得自动 publish 重试。

## 10. 感知-预测-反馈

Communication 只传输
[Sensorimotor](../terminology.md#term-sensorimotor) observation 的 timestamp、
source、[uncertainty](../terminology.md#term-uncertainty)、sample epoch 和
[quality](../terminology.md#term-quality)。peer
[Prediction](../terminology.md#term-prediction) 不得覆盖本地 estimator；
本地只在相同 target 和
window 下比较：

```text
sample observation -> local estimator -> predicted trend
                    -> peer evidence (bounded trust)
                    -> prediction_error/next local plan
```

时钟未同步或 uncertainty 超限时，消息只能携带 source time 与显式
quality/unknown；不得伪造本地墙钟，也不得把远端 timestamp 当本地
[deadline](../terminology.md#term-deadline)。

Remote feedback 只是 peer evidence，不是本地 readback，也不能直接写
Receipt `effect`。这里的
[readback](../terminology.md#term-readback) 必须来自本地目标或合同认可的
独立证据源。

### 10.1 可替换传输与多模态投影

Zenoh 仍是已选通信基线；TransportAdapter 隐藏传输实现，但 Envelope、验证顺序和领域
schema 不随供应商消息格式改变。协议适配不新增本地主体或运行权威。

远端观测保留源时钟、序号、校准/处理版本、单位/frame、质量与缺失语义，
接收时间另记。时间映射不可信时拒绝依赖同步的融合；不能用消息 arrival
替代采样时间或据此扩大 deadline。远端 latent/feature 须绑定模型数据
变换版本，不能作为通用 SensorSample 或 readback。

大媒体/模型/数据集继续使用受控 locator 与摘要。获取内容需独立校验
权限、目标、完整性、长度、有效期与容量；引用不附带任意 URL 访问权。
控制、Receipt 和关键反馈与批量媒体分预算，流量限额不能仅依赖平均带宽。
无法容纳关键关联时拒绝新增相关请求，而不是静默丢弃证据。

schema 协商只选择已批准的兼容投影；未知必需语义拒绝，转换有损须明确
且符合消费者合同。外部模型/工具协议由领域 adapter 终止，不把所有
供应商的返回数据强塞进 Envelope，也不要求本地控制依赖远端 session。

验收加入乱序、多时基、时间映射丢失、版本不兼容、失效载荷引用、媒体
洪峰、取消后迟到回复和断线重连；合同允许重试也须沿用原幂等边界。
[Zenoh 论文](https://zenodo.org/records/10635550)提供通信设计依据，
不是已测资源阈值或本地授权证明。

## 11. 失败、分区和取消

- 连接断开不得自动停止本地
  [Safety Path](../terminology.md#term-safety-path) 或固定 App；正在运行
  Action 按本机 Broker/Adapter 状态处理。
- stale presence 只降低路由可用性，不能证明 peer 未运行，也不能用于授权。
- partition 恢复后必须先做 key、epoch、schema 和 replay window 对账，才可
  重放合同允许的 task/Receipt projection。
- 大 [Artifact](../terminology.md#term-artifact) 不得内联控制消息；locator
  失效不得回退为无限下载。
- 撤回普通请求须校验来源和关联。未采纳时由 AI Core 关闭该请求，已采纳
  时复查目标及约束，不能连带删除合并进来的其他目标或已承担的义务。
- 对在途动作，Cancel 消息只创建本地取消候选。源端收不到 stop Receipt 时，不得单凭
  cancel 改写本地 Receipt；效果不明时由 Broker 保持实际终态并记录
  `effect=UNKNOWN`。
- ReplayWindow 的持久范围决定重启后防重放边界；无法证明旧请求时必须
  [fail-closed](../terminology.md#term-fail-closed) 或要求重新配对。
- router ACL 拒绝、TLS 失败和应用签名失败必须分别计数，不得合并成笼统
  “网络断开”。

## 12. 安全与能力边界

- `TransportAdapter` 不得持有 App `principal`，也不得调用 Service、Tool
  或 Safety 内部接口。
- router 只能按 tenant/keyclass 限流和转发；不得签发本地 capability、
  permit 或 `principal`。
- Production identity 必须使用受保护设备密钥；App、模型和 Factory 不得
  读取私钥。
- peer 不得覆盖 Secret、[trust root](../terminology.md#term-trust-root)、
  policy、安全输出或本地 Work Permit。
- metadata、Artifact locator、模型 context 和 memory sync 必须按 data class、
  consent 和 egress policy 判定；Secret 永不进入
  [telemetry](../terminology.md#term-telemetry) 或普通 log。
- Zenoh publish/query 权限与本地 Action 权限是两层交集，不得互相替代。
- Communication 不拥有 Receipt ledger、Audit 或 Evidence 权威；它只发布或
  接收关联的投影与引用。

## 13. 负向测试

负向测试至少验证：

- 重放、旧 sequence、回绕、不同 signer 使用相同 sequence/epoch；
- 错误 sender、target、fleet、keyspace、schema downgrade、重复控制字段；
- 签名 payload 后篡改 target、deadline、digest、idempotency key 或 action
  level；
- router ACL 允许但应用 signature 失败，或反之；
- peer task 伪造 `principal`、approval reference、Factory permit 或本地
  I/O capability；
- partition/reconnect 后 stale Receipt 覆盖新 terminal state，或 stale
  presence 使旧 task 复活；
- telemetry/intent 风暴导致 control queue 或 Receipt 饥饿；
- 已校验的普通任务落选、延期或到期后直接派发，重连导致重复采纳；
- 登记表满却确认正式收到，或挤掉旧任务。满载期间还须验证有效撤权、
  关键反馈和终态不等待普通任务；
- 撤回后仍提交，或用普通任务文本冒充撤权或停止输入；
- 内联大 Artifact、分块 digest mismatch、locator 路径或 credential injection；
- 远端 cancel 或 `effect=UNKNOWN` 被当作已停止，或触发非幂等自动重试；
- Transport/send ACK 被映射为 Receipt `SUCCEEDED`，或 `DeliveryJournal`
  改写本地 Receipt；
- network `UNKNOWN` 被误写为 Receipt `state=UNKNOWN`。

## 14. 验收指标

- 任何 Tool、I/O 或 Factory 执行路径都必须先经过本地 Broker 判定；旁路
  数为 0。
- 篡改、重放、wrong-target、unknown schema 和错误 signature 的接受率为 0。
- task delivery、Receipt terminal state 与 Zenoh publish/send ACK 的语义
  分离由合同测试覆盖。
- telemetry 可以丢弃，但 queue/health 必须有界；关键 Receipt 不得被低
  优先级队列饿死。
- 断链期间 Safety Path 与固定功能继续；恢复后只重放有持久证据且合同
  允许的 [idempotent](../terminology.md#term-idempotency) Action。
- `effect=UNKNOWN` 的非幂等 task 自动重试次数为 0。
- Zenoh/zenoh-pico 版本、TLS/router/profile 兼容矩阵必须经实测后才能宣称
  支持。

## 15. 未决项

1. Zenoh/zenoh-pico 精确版本、router 部署、TLS/mTLS、ACL 配置和证书轮换。
2. CDDL schema、Full JSON projection 和 Zephyr CBOR subset 的权威生成链。
3. key、节点 identity、fleet onboarding、revocation 和 replay journal 持久范围。
4. direct peer 是否进入支持矩阵，含发现和资源 DoS 防护。
5. QoS queue depth、最大消息、sequence window、lease/heartbeat 与 bandwidth
   budget。
6. Artifact 端外传输协议与跨节点 storage locator 生命周期。

## 16. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 多模态投影与传输替换 | 已获所有者批准；未实现 |
| Experiment 开放网段与模型出站证据 | 已获所有者批准；生产路由不继承，未实现 |
| 普通任务的投递、登记和采纳边界 | 已获所有者批准；未实现 |
| 本地回执的两条取消路径 | 已获所有者批准；未实现 |
| 章节编号 | 已获所有者批准；运行语义未改变 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
