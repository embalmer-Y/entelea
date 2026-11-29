# LLD：Zenoh 通信、应用信任与分布式协作

## 1. 责任与权威

Communication 提供 Zenoh 路由、presence、descriptor、capability offer、
task、receipt、artifact locator、Factory job 和故障传播。Zenoh 只负责发现、
路由与传输；应用层信任、序列、目标、schema、幂等、预算和执行授权仍归
本节点控制面。

远端 peer 发来的消息最多形成“本地候选意图”，不能直接启动 App、执行命令、
读取文件、调用 model、操作 I/O 或 workcell。接收端必须经过：

```text
Zenoh -> EnvelopeVerifier -> PeerPolicy -> Action Broker
      -> capability + safety -> local Adapter/Executor
```

## 2. 脑式回路与全局工作态

节点内 Global Working State/Attention bus 是本地有界发布面。通信模块可把
经过信任过滤的状态摘要发布给 peer，也可将外部 offer/receipt 投影成低权限
输入；它不是跨设备共享的单一大脑或权威真值。

- 快环发送短反馈、presence/health、最新控制回执和低延迟遥测。
- 慢环异步交换模型/计划摘要、task、artifact 引用和 Factory job。
- Safety 只接受可信平台停止/互锁事实；外部“safe/approved”文本不能解锁。
- attention/affect 值若跨节点传输，必须是去标识、有界 0..100 的调制标签；
  不能替代身份、授权、approval 或 peer capability。
- peer 的世界模型只在本地作为来源 `DERIVED/PEER` 参与上下文，不具有
  本地原始观测的可信等级。

## 3. 运行拓扑

| Profile | 传输形态 | 首期约束 |
| --- | --- | --- |
| Zephyr | zenoh-pico client | 显式 locator、小消息、有界队列 |
| Linux | native/binding client | 可选 router 依赖，不默认 peer mesh |
| Windows | native/binding client | 与 Linux 对齐 schema/QoS |
| Router | managed relay + ACL | 不签发 principal，不拥有设备私钥 |
| Direct peer | 预留 | 需独立发现、安全与资源评审 |

控制面不依赖组播发现。router ACL 和 TLS 只保护传输/租户边界，应用签名和
目标检查不能省略；反之，应用签名不替代 router 隔离和资源限制。

## 4. 组件

| 组件 | 责任 |
| --- | --- |
| TransportAdapter | Zenoh put/query/subscriber/session 生命周期 |
| KeyspaceGuard | 编译期 allowlist 与 node/fleet 规范化 |
| EnvelopeCodec | CDDL/CBOR、Full JSON 投影、大小/版本校验 |
| SignatureVerifier | sender key、domain separation、payload digest |
| ReplayWindow | seq/epoch、旧包、重复 task 与 receipt |
| LocalTrustPolicy | peer 身份、fleet、消息类型和最大级别 |
| QosRouter | 拆分 telemetry/task/receipt/artifact/Factory 队列 |
| Reconciler | 连接后对账 task/receipt、重发有证据的 idem 请求 |
| DeliveryJournal | 本地 publish/submit/send-confirmed/unknown 状态 |
| PresenceManager | 租约、stale、分区和恢复防抖 |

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

禁止注册单一 `/**` 控制 queryable。所有 key 由编码后的 fleet/node/id 生成，
拒绝 `..`、分隔符注入、空段、过长段和跨 node 发布。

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

控制消息域分离：presence、task、receipt、artifact 和 factory 不可共用签名域。
signature 覆盖 version/type/目标/序号/摘要/时限，不能只签 payload。

## 7. 接收顺序

1. 读消息长度并执行协议超时/大小上限。
2. parse schema/version；未知版本或重复控制字段拒绝。
3. 验证 sender、key status、签名域、签名和 `payload_digest`。
4. 比较 target fleet/node；错误目标只记录拒绝，不转发给本地执行面。
5. 校验 issued epoch/seq；旧消息、重放、回绕非法状态按策略拒绝。
6. 比较 expiry、trust policy、requested action class 与 peer 上限。
7. 将 payload 转成无权限的候选对象与 correlation id。
8. 通过本机 Action Broker；本地请求重建 principal、scope、预算和审批。
9. 保存 Receipt 与 publish state；不把 router delivery ack 解释为动作完成。

## 8. QoS、队列和时序

| 类别 | 语义 | 丢失/重放 |
| --- | --- | --- |
| presence | best effort + age/lease | 可丢并计数，不驱动授权 |
| telemetry | bounded newest-window | 可丢旧数据，记录 drop |
| control task | durable local submit + idem | only explicit retry |
| receipt | queryable replay | 旧状态不覆盖新状态 |
| artifact | locator + digest，内容端外传 | 分块独立验证整包 |
| working-state hint | bounded latest-value | 不作为控制消息 |
| factory job | task 语义 + permit ref | 绝不直接下达 workcell |

快环控制回执优先于 telemetry；慢环模型/Factory 大消息不得阻塞本地安全。
每类独立队列和输出额度，避免媒体/意图风暴饿死 Receipt。断链时 Broker 可
继续执行已受理的本地动作，固定功能不依赖通信；需要对端确认的新动作
返回 DEGRADED/UNAVAILABLE。

## 9. Task/Receipt 与幂等

```text
RECEIVED -> ADMITTED_LOCAL -> SUBMITTED
          -> ACCEPTED | REJECTED
SUBMITTED -> RUNNING -> SUCCEEDED | FAILED | CANCELLED
Receipt.effect -> NONE | CONFIRMED | UNKNOWN
```

Task 收到不是 ACCEPTED；收到 ACK 不是 SUCCEEDED。`idempotency_key` 必须
绑定 sender、target、operation、arguments_digest 与 epoch。网络回复只能
重播已持久化的 Receipt，不能要求执行器重算或猜测结果。

当 ActionReceipt 的 `effect=UNKNOWN` 时，非幂等 task 不自动 publish 重试。
若只确定未发送，可使用
`E_NOT_SENT` 后的有界 retry；`E_TIMEOUT/E_IO` 必须假设效果未知。

## 10. 感知-预测-反馈

网络只发布 sensorimotor observation 的时间戳、来源、uncertainty 和 sample
epoch。peer prediction 不得覆盖本地 estimator；本地只在同目标/时窗下比较：

```text
sample observation -> local estimator -> predicted trend
                    -> peer evidence (bounded trust)
                    -> prediction_error/next local plan
```

时钟未同步或 uncertainty 超限时，只携带来源时间与 unknown quality；不得
伪造墙钟或把远端 timestamp 当本地 deadline。

## 11. 失败、分区和取消

- 连接断开不自动停止本地 Safety/固定 App；正在运行 task 按本地状态处理。
- stale presence 不证明 peer 未运行，只降低路由可用性，不能用于授权。
- 分区后新连接先做 key/epoch/schema 对账，再重放允许的 task/receipt。
- 大产物不能内联控制消息；locator 失效不回退到无限下载。
- Cancel 消息只是一项本地请求；源端收不到停止 Receipt 时，本地最后终态
  的 `effect=UNKNOWN`，不得单凭请求消息改写 state。
- ReplayWindow 持久程度决定重启后的防重放边界；无法证明旧请求时 fail
  closed 或要求重新配对。
- router ACL 拒绝、TLS 失败、应用签名失败分别计数，不合并成“网络断开”。

## 12. 安全与能力边界

- TransportAdapter 不持 App principal，不调用 Service/Tool/Safety 内部接口。
- router 只能按 tenant/keyclass 限流和转发；不能签发本地 capability。
- Production identity 使用受保护设备密钥；App、模型和 Factory 不读私钥。
- peer 不得覆盖 Secret、trust root、policy、安全输出或本地 work permit。
- metadata、Artifact locator、模型上下文和 memory 同步按 data class、consent
  和 egress policy；Secret 永不进入 telemetry 或日志。
- Zenoh publish/query 权限与本地 Action 权限是两层交集，不可互相代替。

## 13. 当前仓库机制映射

| 责任 | 当前机制 | 缺口 |
| --- | --- | --- |
| 心跳/依赖状态 | `framework/services/net/netmon.c` | 假/真实观测源需装配 |
| 有界发送队列 | `framework/common/queue.c`（2026-11-29 由 `services/net/queue.c` 下沉到 common；待重构） | sink 无送达回执，不保证至少送达一次；重构前不得承载需要回执的控制消息 |
| 幂等 LRU | net contract 机制 | 只覆盖有限 receipt/cache 语义 |
| TLS/云诊断 | 已删除（2026-11-29）：原 `platform/{linux,zephyr}/https_chat.c` 与驱动它的两个板级 app | Model transport 随 AI Core 重新实现；非 Zenoh，不能扩成控制面 |
| 事件/丢失计数 | supervision event bus | 需映射到通信 health |
| Action 语义 | `framework/include/entelea/action.h` | Zenoh 适配尚未实现 |
| 安全/身份 | safety/provision/trust 机制 | 需跨设备 key/revocation |

## 14. 负向测试

- 重放、旧 seq、回绕、不同 signer 使用同 seq/epoch；
- 错误 sender/target/fleet/keyspace、schema downgrade、重复字段；
- 签名 payload 后篡改目标、时限、digest、idempotency 或 action class；
- router ACL 允许而 app signature 失败，或反之；
- peer task 伪造 principal、Approval、Factory permit 或本地 IO capability；
- 分区/重连后 Receipt 重排、过时 presence 让旧 task 复活；
- telemetry/intent 风暴导致 control queue/receipt 饥饿；
- 内联大产物、分块 digest mismatch、locator 路径/credential 注入；
- 远端 cancel/`effect=UNKNOWN` 被本地当作已停止或自动非幂等重试。

## 15. 验收指标

- 任何产品 Tool/I/O/Factory 执行路径的前置本地 Broker 判定覆盖率 100%。
- 控制消息篡改、重放、wrong-target 和未知 schema 的接受率为 0。
- task accepted/receipt complete 与 Zenoh publish/send ack 的语义分离可测试。
- telemetry 最终丢弃但 queue/health 有界；关键 Receipt 不被低优先级饿死。
- 断链期间 Safety 与固定功能持续；恢复后只重放持久可证明的 idem 动作。
- Zenoh/zenoh-pico 版本、TLS/router/profile 兼容矩阵经实测后再宣称支持。

## 16. 未决项

1. Zenoh 版本、router 部署、TLS/mTLS、ACL 配置和证书轮换。
2. CDDL schema、Full JSON projection 和 Zephyr CBOR subset 的权威生成链。
3. key/节点身份、fleet onboarding、revocation 和 replay journal 持久范围。
4. direct peer 是否进入支持矩阵，含发现和资源 DoS 防护。
5. QoS 队列深度、最大包、seq 窗、lease/heartbeat 与带宽预算。
6. artifact 端外传输协议与跨节点存储 locator 生命周期。

## 17. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| net queue/dependency/telemetry 基础 | 部分实现 |
| CDDL/application envelope | 未开始 |
| Zenoh/zenoh-pico adapter | 未开始 |
| TLS/router/ACL pin 与实测 | 未开始 |
| 跨节点 task/receipt 对账 | 未开始 |
