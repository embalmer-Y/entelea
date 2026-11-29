# LLD：存储、分层记忆、产物与审计

## 1. 责任

本模块不是“一个 AI 全局数据库”，而是多域数据平面。每个域拥有独立寿命、
写入者、删除语义、权限、恢复和来源规则。

核心目标：

- 为快环/慢环提供工作态、感知缓冲和检索面；
- 保存经过 consent 的情景、语义、程序知识与 world model；
- 保存 App、Action、Factory 产物与证据；
- 将 Secret、Identity/Policy、Audit 与普通记忆彻底隔离；
- 支持删除、巩固、回滚、恢复和版本追踪。

## 2. 数据域

| 域 | 内容 | 默认可见性 | 写入者 |
| --- | --- | --- | --- |
| Identity/Policy | 公钥、policy、permit | 只读 | 受保护维护 |
| Sensor Buffer | 最近原始/预处理样本摘要 | 当前认知轮 | Sensor pipeline |
| Working Memory | Goal、CognitiveFrame、Plan、Receipt | AI Core 当前实例 | Fast/Slow/Executor |
| Episodic | 事件、动作、因果、交互 | consent + scope | Memory Service |
| Semantic | 实体、关系、环境与产品知识 | scope | Consolidator |
| Procedural | Skill、FSM、工具步骤、参数版本 | stable/只读 | approved learning |
| World Model | 状态转移、预测、误差、calibration | 版本化 | learner/validator |
| Affect Tags | valence/arousal/novelty 等派生标签 | 与父记录绑定 | Affect/Consolidator |
| Artifact | 源码、包、CAD/PCB、报告、BOM | digest + capability | Package/Factory |
| Audit/Evidence | 请求、拒绝、Receipt、资源、来源 | owner/auditor | Broker/Observability |
| Secret | 凭据、token、签名请求 | broker-only | trusted port |

Identity/Policy/Secret 不能经通用 Memory API 读写。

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

存储层只接受 domain + key/version + caller capability，不暴露裸分区。
读取结果附 source、confidence、timestamp、version、delete state 和 provenance。

## 4. Sensor Buffer

Sensor Buffer 是短期数据，不是经历库：

- 每项带 sample/sequence/clock quality/source；
- raw 大载荷按模态预算保留，working state 通常只存摘要；
- 不因读取自动保存；
- 满时按策略 drop/evict 并计数；
- 只有明确 policy 才能生成 Episodic candidate。

## 5. Working Memory

Working Memory 保存当前 `CognitiveFrame`：

- active goals/plans/steps；
- attention item；
- state estimate/prediction error；
- Active ActionIntent/Request/Receipt；
- 短期 Tool result；
- 模型上下文引用。

规则：

- 有 item/token/byte 界限；
- 每次写增加 revision；
- Fast/Slow 使用同一 revision 的不同 projection；
- Slow 结果携带 base revision，失配时不能覆盖；
- crash 恢复只读必要持久子集。

## 6. Episodic Memory

```text
Episode
  episode_id
  event_time / sequence
  source
  participants
  goal / plan refs
  observations
  action / receipt refs
  outcome / effect
  affect_tag ref
  consent / retention
  derived children
```

写入需要独立 consent、来源、payload bound 和删除关系。现有 64×128 B
RAM 链只验证机制，不构成完整可持久 Episodic schema。

## 7. Semantic Memory

保存经验证的稳定事实：

- 设备、工具、环境、用户偏好；
- capability/compatibility facts；
- product/Factory knowledge；
- 经过验证的失败模式。

每条 fact 带 confidence、validity、provenance、derivation version 和
revocation。模型自由文本不能直接写成 semantic truth。

## 8. Procedural Memory

Procedural Memory 保存可执行 Fast Skill：

- FSM/behavior tree/policy；
- Tool sequence；
- precondition/capability；
- ActionLevel envelope；
- version/digest；
- trial evidence；
- rollback pointer。

Skill 候选不原地覆盖 active 版本，promotion 走 Update Manager。

## 9. World Model Store

World Model 保存：

- state transition；
- sensor noise/calibration；
- device/App/peer behavior；
- predicted effect/feedback；
- failure/prediction-error model。

Online estimation 与 stable model 分离。短期参数不能修改 safety/policy；
stable promotion 需要 trial 和 rollback。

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

AffectTag 是派生元数据，不改变原记录事实。父记录删除时必须处理 tag、
index、pending training/consolidation。Affect 不决定 consent 或保留权限。

## 11. Artifact Store

Artifact Store 由内容 digest 寻址：

- 源码、固件、TSAP/Wasm/Lua；
- CAD/PCB/Gerber/drill/BOM；
- build/simulation/test/report；
- SLSA/in-toto/CycloneDX；
- Factory job input/output。

metadata 至少包括 subject digest、builder、tool version、source revision、
locator、approval state、target profile 和 retention。

## 12. SecretStore 与 Audit

- SecretStore 不进入 MemoryQuery、Artifact、模型 context 或普通 log；
- Secret 仅通过短期 handle/scope/audience/expiration broker；
- Audit 不可由 App/AI Core 修改；
- Agent 获得的证据是 policy projection，不是原始审计全量。

## 13. 采集、保存、上传、训练

四步分别授权：

```text
capture -> use now
        -> save to memory
        -> upload/sync
        -> train/consolidate
```

Egress 不得由 save consent 隐式继承。Audit 写入由系统策略处理，但仍遵守
最小化和 access control。

## 14. Consolidation

```text
CANDIDATE -> READABLE -> VALIDATED -> COMMITTED
          -> INDEXED -> ACTIVE -> DELETED/REVOKED
```

典型路径：

```text
Working/Episode -> semantic fact candidate
Episode/Action  -> procedural skill candidate
Episode         -> world-model update candidate
```

任何步骤失败都不把候选宣布 validated。Consolidation 使用 transaction/
idempotency key，防止：

- source commit、index 未写；
- index 指向已删除内容；
- deleted item 被派生索引复活；
- model output 未经 evidence 被标真。

## 15. Retrieval 与 Global Workspace

Fast Loop 只读有界 Working/Sensory/Procedural projection；Slow Loop 可按
purpose 查询 Episodic/Semantic/Artifact。查询不得一次拉取所有历史。

结果带 provenance、confidence、time/version。检索到的内容可进入
`CognitiveFrame.memory_refs`，但要在 context budget 内。

## 16. 删除与 Tombstone

- tombstone 声明 domain/predicate/through sequence；
- parent deletion 标记 known derivatives；
- 后删除的新写入不受旧 tombstone 波及；
- tombstone full 是 `E_NOMEM`，不丢旧覆盖；
- lazy index repair 仍须使读取先拒 deleted；
- backup restore 对 tombstone、policy 和 consent 重对账。

## 17. 一致性、并发与恢复

- meta 双副本/CRC/commit 语义沿用现有 storage；
- write source 与 derived index 使用关联 transaction id；
- delete/consolidate/restore 按版本序列化；
- unknown non-idempotent transaction 不自动重试；
- recovery 先查询真实状态；
- full/readonly/corrupt 不能返回 success-shaped empty role。

## 18. 平台 Profile

### Zephyr

- Working/Sensory RAM 有界；
- Episodic 需压缩/巩固，不能直接假设 64 项链可持久；
- flash writes 有磨损/掉电/分区约束；
- vector/DB 不是默认依赖。

### Linux/Windows

- 可使用 SQLite/对象存储/索引/vector backend；
- Audit/Secret 仍独立权限域；
- Full DB 不证明恢复、删除或安全已通过。

## 19. 现有源码映射

| 现有机制 | 新角色 |
| --- | --- |
| `framework/services/storage/` | 底层 domain/transaction port |
| `framework/services/memory/memory.c` | Episodic RAM prototype |
| `framework/services/assistant/assistant.c` | 已删除（2026-11-29）：旧 Working Memory/context 原型，AI Core 从零实现 |
| `framework/services/affect/affect.c` | Affect state/tag prototype |
| package/delivery | Artifact/Update facts |
| audit ring | Evidence 子域 |

## 20. 安全与权限

- domain/path/index 都经 capability；
- source/consent/delete 不能由 App 自填权威；
- semantic/vector index 不绕 raw access control；
- Secret 不进入 model/memory/log；
- backup restore 不恢复超过当前 policy 的内容；
- AI/affect 不能删除失败经历来改善统计。

## 21. 验收

- namespace/path/index 越权；
- CRC/tear/full/readonly/corrupt；
- delete + 同时间 new write；
- parent deletion propagation；
- consolidation crash before/after commit；
- vector/raw projection leakage；
- backup/tombstone conflict；
- secret in context/log negative test；
- Zephyr capacity and power-loss test。

## 22. 未决项

1. D06 最低 memory types/retention。
2. MCU log/summary/index 的真实容量。
3. Full profile backend 选择。
4. 自动 semantic extraction 的可信证据条件。
5. backup/delete UI 与 product scope。
6. AffectTag 持久化。
7. SecretStore/rotation backend。

## 23. 研究依据

- ACT-R 的 declarative/procedural separation：
  [ACT-R](https://act-r.psy.cmu.edu/book/Chapter1/index.html)
- Soar 的 working/episodic/semantic/procedural memory：
  [Soar](https://soar.eecs.umich.edu/home/About/)
- hippocampal–prefrontal episodic/semantic interaction：
  [Memory review](https://www.sciencedirect.com/science/article/pii/S0301008222001204)

## 24. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已完成 |
| KV/meta/audit | 部分实现，actor/recovery 未闭合 |
| RAM Episodic | 已实现原型 |
| Working/Semantic/Procedural/World Model | 未开始 |
| Consolidation/Delete propagation | 未开始 |
| Artifact/Evidence domain | 未开始 |
| SecretStore boundary | 部分机制，统一接口未实现 |
