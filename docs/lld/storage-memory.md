# 低层设计（LLD）：存储、分层记忆、产物与审计

> 本文遵循[术语与文档写作规范](../terminology.md)。
> Storage/Memory 是多域数据与恢复平面，不是全局数据库，也不拥有
> [Action](../terminology.md#term-action)、Receipt、
> [Audit](../terminology.md#term-audit)、
> [Evidence](../terminology.md#term-evidence)、
> [identity](../terminology.md#term-identity)、
> [policy](../terminology.md#term-policy) 或包资格的语义权威。
> [Receipt](../terminology.md#term-receipt) 权威归
> [Action Broker](../terminology.md#term-action-broker)；
> [audit](../terminology.md#term-audit) 与
> [evidence](../terminology.md#term-evidence) 记录语义归 Observability。
> Storage 只实现已声明数据域的持久化、索引、恢复、删除传播和访问控制。

## 1. 责任

Storage/Memory 由多个独立数据域组成。每个域必须有独立 writer、寿命、
删除语义、[schema](../terminology.md#term-schema)、权限、恢复和
[provenance](../terminology.md#term-provenance) 规则。存储介质可以共享，
但域语义不得因此合并。

核心目标：

- 为 [Fast Loop](../terminology.md#term-fast-loop) 和
  [Slow Loop](../terminology.md#term-slow-loop) 提供有界 Working state、
  Sensor Buffer 和检索面；
- 保存经过 consent 的 Episodic、Semantic、[Procedural Memory](../terminology.md#term-procedural-memory)（保存可复用步骤的程序记忆）和
  [World Model](../terminology.md#term-world-model) 数据；
- 保存 App、Action、Factory 产物引用与关联 evidence；
- 将 Secret、Identity/Policy、Audit 与普通记忆彻底隔离；
- 支持删除、consolidation、rollback、恢复和版本追踪。

Storage/Memory 不得把数据被保存或可查询解释为事实已经验证、Action 已
授权、Receipt 已完成、[Artifact](../terminology.md#term-artifact) 已签名或
App 版本已具资格。

## 2. 数据域

| 域 | 内容 | 默认可见性 | 写入者 |
| --- | --- | --- | --- |
| Identity/Policy | 公钥、policy、permit 引用 | 只读投影 | Safety/Identity 与 Broker 受保护更新 |
| Sensor Buffer | 最近原始/预处理 sample 摘要 | 当前认知轮 | Sensor pipeline |
| Working Memory | Goal、`CognitiveFrame`、Plan、Receipt 引用 | 当前 AI Core 实例 | Fast/Slow Loop |
| Episodic | 事件、Action、因果和交互 | consent + scope | Memory Service |
| Semantic | 实体、关系、环境与产品知识 | scope | Consolidator |
| Procedural | 操作步骤、规则版本和参数引用 | 按版本读取 | Consolidation 与已批准更新 |
| World Model | 状态转移、Prediction、误差和 calibration | 版本化 | Learner/Validator |
| Affect Tags | valence/arousal/novelty 等派生标签 | 与父记录绑定 | Affect/Consolidator |
| Artifact | 源码、包、CAD/PCB、报告和 BOM | digest + capability | Package/Factory |
| Audit/Evidence | 拒绝、授权、Receipt、资源和来源记录 | Owner/auditor | Broker/Observability |
| Secret | 凭据、token、签名请求 | broker-only | trusted port |

Identity/Policy、Secret、Broker Receipt ledger、Audit 和 Evidence 不能经
通用 Memory API 读取或写入。Storage 若持有其实现数据，必须仅作为受保护
实现域，不改变语义所有者、terminal state 或保留规则。

## 3. 公共 API

```text
MemoryWrite
  domain
  namespace
  entry_type
  source
  consent
  parent_id / parent_digest
  retention
  payload / summary
  provenance
  deletion_policy

MemoryQuery
  purpose
  caller
  domains
  time/entity/semantic filters
  freshness
  max_results / max_bytes
  reveal_level
```

公共 Memory API 只能访问明确 domain。调用必须携带可信
[`principal`](../terminology.md#term-principal)、domain key/version、
[`capability`](../terminology.md#term-capability)、purpose 和
[scope](../terminology.md#term-scope)，不得暴露裸 partition。

读取结果必须附 source、[confidence](../terminology.md#term-confidence)、
timestamp、version、delete state 和 provenance。字段存在不表示数据真实、
有效或已获授权；消费方仍须按所属 schema 和 capability 验证。

## 4. Sensor Buffer

Sensor Buffer 是短期数据，不是经历库：

- 每项必须带 sample/sequence、clock
  [quality](../terminology.md#term-quality)、source 和有效期；
- raw 大载荷必须按模态 [budget](../terminology.md#term-budget) 保留；
  Working Memory 通常只保存有界摘要/引用；
- 读取不得自动转为保存；
- 容量满时只能按明确 policy drop/evict 并计数；
- 只有明确 consent/policy 才能生成 Episodic candidate。

## 5. Working Memory

Working Memory 保存当前
[`CognitiveFrame`](../terminology.md#term-cognitive-frame)：

- active goals/plans/steps；
- goal origin、已对外承担的[承诺](../terminology.md#term-commitment)、
  [外部请求](../terminology.md#term-external-request)的协商状态；
- attention item；
- 内部感受快照和[冲动](../terminology.md#term-impulse)（期望变化）的有界引用；
- state estimate/prediction error；
- active ActionIntent、ActionRequest 和 Receipt reference；
- 短期 Tool result；
- 模型上下文引用。

规则：

- 必须有 item/token/byte 上限；
- 每次写必须增加 revision；
- Fast Loop/Slow Loop 使用相同 revision 的不同 projection；
- Slow Loop 结果必须携带 base revision，mismatch 时不得覆盖；
- crash 恢复只读取合同要求的必要持久子集。

Working Memory 只是当前决策 projection。它不拥有 Sensorimotor、Action
Broker、App Manager、Update/Delivery 或 Safety 状态机，也不得用引用改写
这些模块的终态。

注意力条目只引用本轮选中的普通请求。[AI Core 的请求记录](ai-core.md#42-竞争与广播)
独立保存。确认正式收到前按合同预留记录容量，要求跨重启保留时必须先
完成持久化。工作区换轮、引用被挤出或模型调用超时都不关闭请求。保留
处置记录不等于获准长期保存原始对话或将其用于训练。内容引用失效后，
必须告知 AI Core 重新评估或关闭请求，不能继续使用缓存副本。

## 6. Episodic Memory

```text
Episode
  episode_id
  event_time / sequence
  source
  goal_origin / commitment_refs
  experiment_profile_ref / profile_epoch
  participants
  goal / plan refs
  observations
  action / receipt refs
  outcome / effect
  affect_tag ref
  consent / retention
  derived children
```

写入必须具有独立 consent、source、payload bound 和 delete relation。Episode
reference 不复制 Receipt 权威；只有关联字段可指向 Broker 持有的 Receipt。
RAM 实验不能替代持久化验收。

### 6.1 可学习经历与导出

Episode 是关联视图，不复制其他模块的权威。在授权、保留与容量允许时，
以有界引用关联：

- 源观测、采样时基/序号、窗口与处理版本；
- 候选动作及预测、实际提交命令/映射、Safety 干预与独立 readback；
- Broker Receipt 与迟到 evidence，而不是把计划动作当实际执行；
- 设备/校准、模型[兼容集合](../terminology.md#term-compatibility-set)
  （版本与配置的绑定集合）、实例 generation、数据来源和 consent；
- 自发 Goal、Owner/peer 请求与 Safety/维护触发的来源各自保留，不以
  “执行者主动行动”改写其他参与者的请求；
- 决策时的感受与冲动、待履行的承诺和
  [价值评估](../terminology.md#term-value-evaluation)（选择理由与预期利弊）；
- 动作后的真实观测、感受变化和[学习反馈](../terminology.md#term-learning-feedback)
  （分项奖惩），包括归因窗口、干预、评价版本和无法判断的原因；
- 人工标注、模型标注、仿真与真实测量各自来源及版本。

例如，设备曾比较两种握持方法，只试了其中一种。经历保留两种预期，
实际结果只关联已提交的方法。外部协助减轻了负担时，要记录干预。
无法区分协助与自身动作的贡献时，不得把全部改善归给该动作。
迟到证据可按版本补充关联，不能重复计奖或改写原预测和终态。

未采集、未授权保存或无法关联的字段保持缺失并说明原因，不能补成成功
经历。失败、取消和未知效果必须保留其真实标签，不能为训练清洗成成功。
高频关键证据的采集与交付仍走原独立路径，不等待 Episode 拼装。

训练导出是单独受控工作，固定输入快照、用途、数据格式及导出器版本，
声明重采样、时间对齐、单位变换、丢弃/缺失策略及损失。大媒体可存受控
引用，不能因导出 schema 需要就突破保存/外发授权。
LeRobot、Parquet 等是可替换导出投影，不是设备运行时协议或 MCU 依赖。
[Experiment Profile](../terminology.md#term-experiment-profile) 中允许
更宽实验数据范围时，也须绑定 data class、
consent/来源、profile epoch、端点、用途和删除关系；实验数据不能自动
进入 Production Profile。

训练/验证/测试按 episode、设备/物体和工况等适用维度划分，不按相邻帧
随机拆分造成泄漏。保留失败与干预样本及标签来源；评估不能把模型自标
成功作为独立真值。快照记录删除/授权版本，排队导出在真正读出前重查。

## 7. Semantic Memory

保存经验证的稳定事实：

- 设备、工具、环境、用户偏好；
- capability/compatibility facts；
- product/Factory knowledge；
- 经过验证的失败模式。

每条 fact 必须带 confidence、validity、provenance、derivation version 和
revocation。模型自由文本不得直接写成 semantic truth；需要独立 evidence
或已声明验证流程。

## 8. Procedural Memory

程序记忆保存版本化步骤、前置条件、规则版本、参数引用和相关证据。
步骤可以引用 App Operation。执行前必须重新解析当前版本资格和操作接口。
Broker 必须逐次判权。Update/Delivery 管理版本资格，App Manager 管理实例。

从经历提取[行为映射](../terminology.md#term-behavior-mapping)（按情境提出动作的规则）时，
按 [AI Core 的映射条件](ai-core.md#behavior-mapping)关联来源、适用条件和
验证记录。保留影响选择的外部协助，例如当时由实验人员提供了托盘。
记住步骤不等于启用技能，记录中不得保存可复用的执行许可。

快环只能读取当前有效的有界投影。源经历被删除、同意被撤回或依赖版本
失效时，按 §16 阻断不再合格的派生记录及缓存，通知使用方重新评估。
已经交付的产物按 §16.1 核对影响，不能由记忆服务自行更改版本资格。

## 9. World Model Store

[World Model](../terminology.md#term-world-model) Store 保存：

- state transition；
- sensor noise/calibration；
- device/App/peer behavior；
- predicted effect/feedback；
- failure/prediction-error model。

Online estimation 与 stable model 必须分离。短期参数不得修改 Safety Plane、
policy、capability 或 Receipt。stable promotion 必须通过独立 trial、
rollback 和审批流程；World Model 不验证授权，也不能把 Prediction 写成
effect evidence。

## 10. Affect Tags

```text
AffectTag
  parent_entry_id
  valence_delta
  arousal
  novelty
  uncertainty
  consolidation_priority
  derivation_version
```

AffectTag 是派生元数据，不改变父记录事实。父记录删除时必须处理 tag、
index、pending training 和 consolidation。Affect/Drive 不决定 consent、保留、
权限或 Action result。

预期评价和事后反馈也属于派生数据。跨多段经历评估
[学习进展](../terminology.md#term-learning-progress)时，必须关联可比的基线、
评价条件和样本来源。删除或撤销使依据不再合格时，停止复用对应结论，
按派生关系失效或重新评估。不得因某段经历评分很高而绕过删除。

## 11. Artifact Store

[Artifact](../terminology.md#term-artifact) Store 必须使用算法、长度和
canonical bytes 明确固定的
[digest](../terminology.md#term-digest) 寻址：

- 源码、固件、App 包和 Wasm/Lua 载荷；
- CAD/PCB/Gerber/drill/BOM；
- build/simulation/test/report；
- SLSA/in-toto/CycloneDX；
- Factory job input/output。

metadata 至少包括 subject digest、builder、tool version、source revision、
locator、approval state、target profile 和 retention。

Artifact locator、digest 或 approval state 不自动证明签名有效、版本具
Update/Delivery 资格或 Action 已获授权。Artifact 不得直接写 stable slot、
App active instance 或 protected workcell。

## 12. SecretStore 与 Audit

SecretStore 是受保护独立域，不是 Memory backend：

- SecretStore 不得进入 MemoryQuery、Artifact、模型 context 或普通 log；
- Secret 只能通过短期 handle、scope、audience、expiry 的窄 broker 提供；
- App 或 AI Core 不得直接修改 Secret、Audit 或
  [Receipt ledger](../terminology.md#term-receipt-ledger)；
- Agent 获取的 audit/evidence 必须是 policy projection，不是原始全量；
- Audit/Evidence 的语义 owner 是 Observability；Storage 若实现介质，不得
  改写 receipt state、terminal state、actor 或删除规则。

## 13. 采集、保存、上传、训练

四步分别授权：

```text
capture -> use now
        -> save to memory
        -> upload/sync
        -> train/consolidate
```

Egress 不得由 save consent 隐式继承；use now、save、upload 和 train
必须分别授权。Audit 写入由系统 policy 处理，但仍必须遵守最小化、访问
控制和保留合同。

## 14. Consolidation

```text
CANDIDATE -> READABLE -> VALIDATED -> COMMITTED
          -> INDEXED -> ACTIVE -> DELETED/REVOKED
```

典型路径：

```text
Working/Episode -> semantic fact candidate
Episode/Action  -> candidate procedure record
Episode         -> world-model update candidate
```

任何步骤失败都不得把候选宣布 `VALIDATED` 或 `ACTIVE`。Consolidation
必须使用 transaction 和
[idempotency key](../terminology.md#term-idempotency)，防止：

- source commit、index 未写；
- index 指向已删除内容；
- deleted item 被派生索引复活；
- model output 未经 evidence 被标为 semantic truth；
- source commit 成功但 derived index 未建立，却被返回为可用结果。

## 15. Retrieval 与 Global Workspace

Fast Loop 只读有界 Working/Sensory/Procedural projection；Slow Loop 可以按
purpose 查询 Episodic、Semantic 和 Artifact。查询不得一次拉取全部历史。

每个结果必须带 provenance、confidence、time/version、scope 和 delete state。
检索内容可以进入 `CognitiveFrame.memory_refs`，但必须受 context budget
限制。检索结果不授予 capability、permit 或 Action 执行权。

### 15.1 可替换索引与模型状态

Embedding 是绑定编码器、预处理、维度、距离度量和源内容版本的派生数据，
不是公共语义真值。更换编码器时重建或隔离索引；查询不可混用不兼容空间。
重建期间用已批准的可用查询路径或显式不可用，不返回伪造空成功。

存储 adapter 只实现介质、事务和索引，不拥有事实有效性、consent、删除
或检索权限。替换向量库不能绕过当前访问/删除过滤。查询有输入、候选、
输出和时间上限；Memory 不因新模型上下文更大就默认扩大保留范围。

推理 hidden state 与工作缓存只由所属实例使用。若确需持久化，须绑定
模型兼容集合、数据来源、保存授权、失效与恢复条件；不能代替原观测、
StateEstimate 或 Episode，也不能无条件跨版本恢复。

## 16. 删除与 Tombstone

- tombstone 必须声明 domain、predicate、through sequence 和 owner；
- parent deletion 必须标记已知 derivative；
- 删除之后的新写入不得被旧 tombstone 隐式删除，除非其关联 predicate
  明确匹配；
- tombstone 容量耗尽时必须返回 `ENTELEA_E_NOMEM`，不得覆盖旧 tombstone；
- lazy index repair 仍必须在读取前拒绝 deleted item；
- backup restore 必须重对账 tombstone、policy、consent、revocation 和
  retention，不得绕过当前权限恢复旧数据；
- 无法证明所有副本删除时，必须返回明确错误并保留受限 delete state。

### 16.1 训练派生与撤销

删除传播包括导出快照、缓存、索引、待训练任务及已知派生模型引用。
删除原始记录或向量不证明已训练权重遗忘。必须报告处理范围与未解决
派生关系；必要时请求限制、撤销或重训相关模型，由 Update/Delivery、
Broker 和相应审批流程执行，不由 Storage 自行修改 stable 资格。

派生关系/删除传播任务本身有容量、持久化与重试合同；容量不足不能宣布
删除已完全完成。备份恢复和离线导出重新连接后先对账 tombstone 与授权，
不能把旧快照重新变为可读训练数据。

负测覆盖无保存/训练许可、缺实际提交、命令与观测错配、导出中撤销、
不兼容 embedding、重建中删除、备份复活与“删除数据即模型已遗忘”的
错误成功报告。回放仅验证已有轨迹，不证明新策略的反事实效果。

## 17. 一致性、并发与恢复

- meta 必须采用双副本、CRC/等价校验和显式提交边界；
- source write 与 derived index 必须使用关联 transaction ID；
- delete、consolidate 和 restore 必须按版本/sequence 序列化；
- 关联外部 Action 已记录 `effect=UNKNOWN`，或 Storage transaction
  提交/清理结果不明时，非幂等工作不得自动重试；后者是存储 domain
  unknown，不得冒充 Receipt `effect`；
- recovery 必须先查询真实状态和双副本一致性；
- full、readonly、corrupt 或 I/O error 不得返回 success-shaped empty
  result；必须返回可审计错误；
- Storage recovery 不得修改 Broker Receipt terminal state、Update package
  state 或 Audit/Evidence 语义。

## 18. 平台 Profile

### Zephyr

- Working/Sensory RAM 必须有界；
- Episodic 必须明确压缩和 consolidation，不得假设任意项数均可持久；
- flash write 必须处理磨损、掉电和分区；
- vector/DB 不是 [Core-Lite](../terminology.md#term-core-lite) 默认依赖；
- MCU may use compact journal，但不得借实现格式改变 domain ownership。

### Linux/Windows

- [Full profile](../terminology.md#term-full-profile) 可以使用 SQLite、
  object store、index 或 vector backend；
- Audit/Secret 仍必须是独立权限域；
- full DB 可用不证明 recovery、delete propagation、redaction 或安全已通过。

## 19. 安全与权限

- 每个 domain、path、index 和 export 必须经过 capability/scope/policy；
- source、consent 和 delete authority 不得由 App 自填；
- semantic/vector index 不得绕过 raw access control 或 reveal level；
- Secret 不得进入 model、Memory、Artifact locator 或普通 log；
- backup restore 不得恢复超过当前 policy 的内容；
- AI Core/Affect/Drive 不得删除失败经历来改善统计或改变审核证据；
- Storage 不得把数据存在解释为 verified truth、stable Artifact 或
  execution permission。

## 20. 验收与负向测试

负向测试至少验证：

- domain、namespace、path 或 index 越权；
- CRC、tear、full、readonly、corrupt 和 double-copy mismatch；
- delete 与同时间 new write 的 sequence/replay 边界；
- parent deletion propagation 与 stale derived index；
- 本轮未选中、工作区换代或模型超时导致正式请求记录丢失；
- 把未执行候选、外部干预或未知效果当成真实成功，迟到回读重复计奖；
- 删除源经历后仍从缓存或汇总指标恢复已失效的学习进展；
- 仅保存候选就触发操作，或用旧映射复用已撤销的许可。对调有无外部
  协助的经历，核对提取的步骤没有丢失适用条件。删除后再恢复备份，
  失效投影不得重新进入快环；
- consolidation crash before/after commit；
- vector/raw projection、model context 或 export leakage；
- backup/tombstone、policy 和 consent conflict；
- App/peer 自报 source、consent、principal 或 delete authority；
- generic Memory API 读取 Secret、Audit、Evidence 或 Receipt ledger；
- tombstone full 不覆盖旧记录，不返回 success-shaped empty result；
- Zephyr capacity、flash wear、power loss 和 bounded recovery；
- external Action 的 `effect=UNKNOWN` 不自动重试；Storage transaction 的
  submission/cleanup unknown 也不得自动重试，且必须保留为 storage domain
  state，不能写成 Receipt `effect`。

验收指标至少包括：

- 越权 Memory/Storage 读取或写入成功次数为 0；
- 已删除父记录通过 derived index、backup 或 semantic/vector projection
  复活次数为 0；
- Secret 出现在 model context、Memory、Artifact locator 或普通 log 的次数为
  0；
- Storage recovery 改写 Receipt terminal state、Audit/Evidence ownership 或
  Update qualification 的次数为 0；
- corruption/full/readonly 时 success-shaped empty result 数为 0。

## 21. 未决项

1. 最低记忆类型与保留规则。
2. MCU log/summary/index 的真实容量。
3. Full profile backend 选择。
4. 自动 semantic extraction 的可信证据条件。
5. backup/delete UI 与 product scope。
6. AffectTag 持久化。
7. SecretStore/rotation backend。

## 22. 研究依据

- ACT-R 的 declarative/procedural separation：
  [ACT-R](https://act-r.psy.cmu.edu/book/Chapter1/index.html)
- Soar 的 working/episodic/semantic/procedural memory：
  [Soar](https://soar.eecs.umich.edu/home/About/)
- hippocampal–prefrontal episodic/semantic interaction：
  [Memory review](https://www.sciencedirect.com/science/article/pii/S0301008222001204)

记忆与训练格式研究参考：

- [MemGPT](https://arxiv.org/abs/2310.08560)：有界上下文与外部记忆分层，
  不意味着模型可自主扩大保存或访问权限。
- [LeRobotDataset v3](https://huggingface.co/docs/lerobot/lerobot-dataset-v3.md)：
  低维时序、媒体和 episode 元数据的训练组织；采用哪一投影须固定版本，
  不宣称对其他训练框架自动无损兼容。

## 23. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 经历导出、索引替换与训练派生 | 已获所有者批准；未实现 |
| 个体 Goal/承诺、实验经历与生产数据隔离 | 已获所有者批准；未实现 |
| 请求记录寿命、选择依据与学习反馈关联 | 已获所有者批准；未实现 |
| 章节编号 | 已获所有者批准；运行语义未改变 |
| 程序记忆的适用条件与失效传播 | 已获所有者批准；未实现 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
