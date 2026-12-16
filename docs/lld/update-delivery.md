# 低层设计（LLD）：更新、候选、试用与交付

> 本文遵循[术语与文档写作规范](../terminology.md)。
> Update/Delivery 拥有 package candidate、trial、stable、rollback、revocation
> 与 active slot 的版本资格语义；它不拥有
> [Action](../terminology.md#term-action) 授权、App 实例生命周期或
> Receipt 状态机。
> [Action Broker](../terminology.md#term-action-broker) 拥有受控 Action 的
> [Receipt](../terminology.md#term-receipt) 权威；[`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实。
> [App](../terminology.md#term-app) 实例生命周期归
> [App Manager](app-manager.md)；Storage 只提供数据域和恢复机制。

## 1. 责任与权威

Update/Delivery 管理签名包的 stage、整包验证、candidate、trial、stable
晋升、revocation、active slot 和受控 rollback。它负责 package 状态、双副本
一致性和版本资格；它不启动 App，不给 Action 发放能力，也不保存生产私钥。

Broker 对 stage、verify、activate、promote、revoke 和 rollback 每步独立
执行 [`principal`](../terminology.md#term-principal)、
[`capability`](../terminology.md#term-capability)、
[`budget`](../terminology.md#term-budget)、approval 和
[`policy`](../terminology.md#term-policy) 判定。Update/Delivery 返回的 package
状态是独立 domain fact，不能直接改变
[`ActionReceiptV1`](../terminology.md#term-receipt)。

Update/Delivery 不拥有生产签名私钥，不验证用户身份，不将
[AI Core](../terminology.md#term-ai-core) 的
[confidence](../terminology.md#term-confidence)、
[Affect/Drive](../terminology.md#term-affect) 或工程测试当作
[authorization reference](../terminology.md#term-approval-reference)。
数字
[Artifact](../terminology.md#term-artifact) 候选只有完成：

```text
Artifact -> independent verification -> trial
         -> authorization/profile reference
         -> promotion/rollback decision
```

才可以进入 stable 选择。Production Profile 的人工授权与 Experiment
Profile 的预批准自动策略是不同 authorization source；两者都必须绑定具体
candidate digest 与范围。链上任一步缺失都必须
[fail-closed](../terminology.md#term-fail-closed)。

## 2. Fast Loop、Slow Loop 与 Attention

```text
Slow Loop -> plan / compare / request stage, verify, trial
Fast Loop -> request Operation only on currently eligible App version
Global Cognitive Workspace -> compatibility / rollback risk / expiry hint
                |
                v
          Action Broker
                |
       Update / App / Safety
```

[Fast Loop](../terminology.md#term-fast-loop) 只能请求已获版本资格的 App
[Operation](../terminology.md#term-operation)；
[Slow Loop](../terminology.md#term-slow-loop) 可以规划下载、
比较、trial 或 rollback 候选，但每一步仍是独立 Action。

[Global Cognitive Workspace](../terminology.md#term-global-workspace) 只发布
版本、健康、compatibility 和 confirmation expiry 摘要，不承载签名、Secret、
capability 或 [permit](../terminology.md#term-permit)。
[attention metadata](../terminology.md#term-attention-metadata) 只能改变候选
展示顺序；不得延长确认时效。自动 promote 只允许
[Experiment Profile](../terminology.md#term-experiment-profile) 的
预先批准 policy 直接满足 authorization 条件，不得把它当作 attention 权限。
这项自动策略不适用于[受保护系统 App](../terminology.md#term-protected-system-app)，
即个体不能自行替换的系统应用。

## 3. 数据模型

```text
PackageDescriptor
  schema_version, app_id, version
  payload_kind, platform, architecture, slot
  execution_profile, profile_epoch
  package_length, declared_digest, computed_digest
  manifest_digest, signature_refs, builder, provenance

TrialRecord
  state, candidate_version, slot, epoch
  package_digest, permission_list, execution_budget
  execution_profile, profile_epoch
  submitted_at, confirmed_at, deadline
  authorization_ref, authorization_source

StableRecord
  present, slot, package_digest
  execution_profile, profile_epoch
  permission_list, execution_budget
  promoted_by, evidence_refs, revocation_epoch

UpdateJournal
  request_id, from_version, to_version
  step, state, result, effect, reboot_epoch
```

`PackageDescriptor`、`TrialRecord`、`StableRecord` 和 `UpdateJournal` 是
Update/Delivery 领域对象。`TrialRecord.state` 是 trial/confirmation state，
`StableRecord.present` 是 stable 槽事实；二者都不是 Receipt `state`。

`UpdateJournal.result`/`effect` 只可作为已关联 `ActionReceiptV1` 的投影。
Update/Delivery 不得自行创造 Receipt
[terminal state](../terminology.md#term-terminal-state)，也不得把
[journal](../terminology.md#term-journal) append、
[transport ACK](../terminology.md#term-transport-ack) 或本地 stage 完成
当作 Action 完成。

`recovery_status`、domain `UNKNOWN` 或其他更新恢复状态必须由
[schema](../terminology.md#term-schema)
显式标记。它们不是 Receipt `state=UNKNOWN` 或 `effect=UNKNOWN`。

设备必须自行计算整包
[digest](../terminology.md#term-digest)。declared digest、manifest、权限、
budget、version、slot、signature reference 和 canonical payload 必须绑定到
同一 candidate；任一 mismatch 必须拒绝。

[Full profile](../terminology.md#term-full-profile) 使用持久化、版本化记录；
Zephyr 可以采用 CDDL 定义的紧凑投影，但 domain state 和 Receipt
`state/result/effect` 投影必须保持不同 schema。

## 4. 组件

| 组件 | 责任 | 禁止事项 |
| --- | --- | --- |
| `Intake` | 长度、类型、container、budget 和 slot 预检 | 按扩展名猜 payload |
| `Stager` | 有序 chunk 写与 [readback](../terminology.md#term-readback) | 在验证前改变 active slot |
| `Verifier` | 整包 digest、COSE/签名和 payload 绑定 | 读取生产私钥 |
| `TrialStore` | 单 candidate、epoch、authorization binding 和 gate | 接受模型自报，或越过 profile/digest/epoch 自动确认 |
| `StableSet` | stable grant、revocation 和 digest binding | 运行 App |
| `SlotManager` | candidate/stable/rollback 物理布局 | 同槽并发写 |
| `Recovery` | 双副本比较、domain recovery status 和受限恢复 | 选择最宽松副本 |
| `AppNotifier` | 发布兼容版本资格给 App Manager | 声称实例已运行 |
| `ReceiptReporter` | 采集 update step evidence 并关联 Broker Receipt | 以 transport ACK 替代本地持久 |

组件名是逻辑职责，不表示自动获得 Action capability。`Verifier` 只返回
验证结果和 evidence；signature/digest 有效不授予 `trial`、`stable` 或
execution 权限。

## 5. 包与试用状态机

```text
EMPTY -> STAGING -> VERIFYING -> VERIFIED
                                |
                                v
                          PENDING_CONFIRM
                          /     |        \
                     REJECTED TIMEOUT  CONFIRMED
                                         |
                                    ACTIVE_TRIAL
                                  /    |      \
                             ENDED PROMOTED  REVOKED
                                 \      |       /
                                  ROLLED_BACK
```

图中的状态是 Update/Delivery package state。特别地，`CONFIRMED` 表示
trial candidate 的独立 authorization reference 已验证；Production Profile
中来源可以是 Owner/治理确认，Experiment Profile 中可以是预先批准的
`auto_trial` / `auto_promote` policy。它不是 Receipt `effect=CONFIRMED`；
二者必须通过类型和关联字段区分。

- `VERIFYING` 成功只证明 container、signature 和 digest；不证明兼容、健康、
  用户接受或 App 可运行。
- `PENDING_CONFIRM` 不授予 execution；slot 变化必须使旧
  [approval reference](../terminology.md#term-approval-reference) 失效。
- `ACTIVE_TRIAL` 必须精确绑定 authorization source/ref、permission、budget、
  candidate digest、version、slot 和 epoch；另一个 candidate 不得复用。
- `PROMOTED` 或 trial end 的持久提交必须以事务语义生效；失败必须保守
  恢复到 `ACTIVE_TRIAL`，或把独立 domain recovery status 标为
  `UNKNOWN` 并进入 restricted，不得混为 Receipt `effect`。
- stable revocation 必须先关闭后续授权，再持久化。若 revocation Action
  在终态中记录 `state=FAILED` 或 `state=CANCELLED` 且
  `effect=UNKNOWN`，重启仍必须按撤销可能已发生处理，直到独立读取确认。

## 6. stage/verify/activate 顺序

```text
admit -> reserve slot
      -> erase/stage chunks in order
      -> readback and length check
      -> recompute package digest
      -> verify signature and embedded payload
      -> bind manifest/permissions/budget/version/slot
      -> PENDING_CONFIRM
      -> independent confirmation or active Experiment policy
      -> trial or reject
      -> independently selected promotion/rollback action
```

`slot activate` 只记录待运行事实。App Manager 在装载前和每次 Operation
调用前，必须向 trial/stable gate 查询当前 digest 和资格；它不得从 slot
存在推导版本可运行。

若 Package signature 不包含权限，则
[`capability`](../terminology.md#term-capability)、
[scope](../terminology.md#term-scope)、
[budget](../terminology.md#term-budget) 和
[approval reference](../terminology.md#term-approval-reference) 必须由独立
确认记录绑定，不得由 package 声明覆盖。Update/Delivery 只产生资格和存储
事实；App Manager 管实例，Broker 管 Action。

## 7. 时序、优先级与预算

- Fast Loop 必须独立于下载，只向已经具备执行资格的 App version 提交
  Operation。
- stage 必须受总字节、chunk、network、storage 和
  [deadline](../terminology.md#term-deadline) 限制，可由 Slow Loop 后台执行。
- 签名、readback 和双副本提交必须对单个 slot 串行；并行写同一 candidate
  或 slot 必须先拒绝。
- verify、promote、revoke 不因优先级绕过 budget；
  [Safety Plane](../terminology.md#term-safety-plane) 可以立即
  关闭访问能力和输出。
- Owner/治理 authorization 或 Experiment policy reference 必须带 profile
  epoch 与 expiry；Slow Loop 和 attention metadata 不得刷新或延长。
- 进程/Zephyr 重启点必须位于可记录边界。无法证明已写入时不得自动重试
  非幂等 Action。

## 8. 失败、取消与断电

| 故障 | 行为 |
| --- | --- |
| chunk/CRC/readback failure | 不改变 active/stable；candidate 可按 domain state 记 `FAILED` 或 `REJECTED` |
| signature/digest mismatch | 关联 Action 的 `result=ENTELEA_E_INVALID_SIG`；不授予运行资格 |
| 写盘结果不明 | 受控 Action 写入实际 terminal state；缺少有效确认时 `effect=UNKNOWN`；不得自动重试非幂等提交 |
| 双副本不一致 | 关联 Action `result=ENTELEA_E_IO`；domain recovery 进入 restricted，`recovery_status=UNKNOWN`；不得选旧宽松副本 |
| cancel while `STAGING` | 停止新 chunk；已写 candidate 可保留但不得受理或运行 |
| cancel after switch/promotion | 不得声称 rollback；必须查询实际 slot/state 和关联 Receipt |
| epoch/sequence exhaust | 关联 Action `result=ENTELEA_E_RANGE`；要求维护策略，禁止回绕 |
| rollback failure | 保持 Safety Plane 允许且已验证的最小 stable 面并报告实际终态 |

这里的 candidate `FAILED/REJECTED`、domain recovery `UNKNOWN` 与 restricted
是 Update/Delivery state，不是 Receipt `state`。

取消只阻止尚未开始的新步骤；已经发生的格式化、写盘、slot switch、reboot
或 promotion 必须由 Receipt、readback 和恢复读取确认。cancel API 返回不等于
外部 effect 已回滚。

只有独立 evidence 证明写盘请求未提交或无副作用时，Receipt 才可写
`effect=NONE`。若可能已提交且缺少有效确认，必须写 `effect=UNKNOWN`，并
禁止自动重试非幂等 Action。

## 9. 预测、反馈与模型边界

更新的 [World Model](../terminology.md#term-world-model) 只可预测兼容性、
资源需求、故障概率和 rollback path。实际 compatibility 必须来自目标平台
探测；实际 trial effect 必须来自 health、
[feedback](../terminology.md#term-feedback) 和独立 evidence。

```text
plan -> expected compatibility window -> trial observations
     -> prediction error -> continue/reject/rollback request
```

模型不得把 Prediction 改写为 `VERIFIED`、`PROMOTED` 或稳定资格，不能读取
Owner/Experiment authorization Secret，也不能依据 Affect Tag 改变 capability、permit、
approval level 或 budget。Episodic Memory 和[程序记忆](../terminology.md#term-procedural-memory)
（可复用步骤及其条件）只可保存经过 consent 的
更新摘要和已去敏的
[evidence](../terminology.md#term-evidence) reference。

<a id="model-upgrade"></a>
### 9.1 模型兼容集合与生效

模型不是另一套发布系统；代码、权重、规则与处理配置复用现有 Artifact、Package、
trial/stable 和受管实例。领域合同定义兼容含义，Update/Delivery 绑定其
验证 evidence，App Manager/平台检查实际运行事实，Broker 逐次判权。

模型的[兼容集合](../terminology.md#term-compatibility-set)至少引用：

- 权重/规则、输入预处理、归一化和输出映射的版本与摘要；
- 支持角色与输入/输出 schema、运行时/依赖及目标 profile；
- 设备动作表示、通道映射和校准适用范围；
- 验证数据/评估器版本、指标与失败报告、资源和取消能力证据；
- 所需权限、外发类别、来源/许可证及可回滚数据格式。

该集合绑定同一 candidate digest；任一成员变化须重新判断兼容与验证
范围，不能只替换 weights 保留旧资格。动作通道维度相同不证明单位、
关节顺序或绝对/相对含义相同。校准既可绑定精确版本，也可绑定已独立
验证的适用集合；不允许模型自报“仍兼容”。

推荐资格路径：

```text
candidate -> offline compatibility/evaluation
          -> approved bounded shadow evaluation
          -> verified trial authorization -> active trial
          -> independent promotion or rollback
```

这是现有资格流程的验证活动，不增加 Receipt 或 package state。
影子评估不授予设备/工具执行权，也不免除数据访问、远端调用和费用审批；
它只能在已授权的评估环境运行。shadow evidence 不代替独立 trial
authorization reference。
离线良好但缺真机或目标资源证据时，不得宣称已满足相应 trial 条件。

模型或设备自身生成的 Lua/App 候选可使用同一路径。在 Experiment Profile
中，独立 policy 可以预先授权自动 `trial` 和 `promote`，前提是候选来源/
输入、静态验证、行为测试、资源上限、host import、I/O/data scope、
rollback anchor 和候选 digest 全部匹配。自动推进只消费该 policy grant；
不能由模型自签、自报验证或自行延长 policy。

自动 promotion 只产生实验 stable slot。失败、异常资源、profile 过期、
behavior drift、readback 缺口或 rollback failure 时立即撤销候选的实验资格，
恢复已验证 slot，并保留 Action/Receipt/evidence。生产 promotion 必须使用
独立生产授权，不能复用实验 signature、policy、grant、data 或 stable slot。

激活前检查整个集合、当前授权、平台事实与存储迁移。以冷切换为基线；
模型 hidden state、推理缓存、embedding 索引不能默认跨集合兼容。
回滚恢复经批准的完整集合及匹配数据，不是仅换回一份权重；未知或不可逆
迁移须显式拒绝自动回滚并保持受限恢复，不能启动混搭实例。

### 9.2 版本新鲜度与恢复

批准恢复旧功能版本，不等于允许重放旧签名元数据、撤销状态或确认记录。
选择旧产物仍须当前有效资格与独立 rollback 授权，不能降低信任根、
更新元数据版本或已知撤销 epoch 来“成功恢复”。

启用远程更新前，平台须提供其防重放状态、可信时间/新鲜度与掉电恢复
合同；不能验证时拒绝新资格。不得伪造可信时间，也不由更新模块清除本地
Safety 状态。已运行功能是否继续由其既有资格有效期和安全合同决定，
不能把更新故障偷偷当成永久授权。

负测包括权重与处理器混搭、角色/动作表示不匹配、旧缓存恢复、影子越权、
评估器被候选修改、过期元数据、可信时间缺失、降级重放、实验 policy
泄漏到 Production Profile、AI 自报验证通过和回滚迁移失败。

参考 [TUF](https://theupdateframework.github.io/specification/latest/) 的
新鲜度与防混搭原则，以及 [SLSA 1.2](https://slsa.dev/spec/v1.2/provenance)
的来源证据；二者不代替本地资格和 App 生命周期。本批不引入库、不宣称
协议合规。模型、代码与权重许可证分别记录，不以仓库开源许可覆盖全部。

## 10. 安全与能力边界

- 所有入口仍必须由 Broker 绑定 `principal`、target slot、scope、budget、
  deadline 和审批。
- [peer](../terminology.md#term-peer) 发布的包或“已验证”消息不构成资格；
  目标设备必须重新计算 digest 并独立验签。
- App 和 Factory 不得读取生产签名私钥、stable revocation root 或获得
  maintenance window 权限。
- 远端或 Factory Artifact 不得覆盖
  [trust root](../terminology.md#term-trust-root)、provisioning、Safety policy
  或 rollback policy。
- Secret 不得写入 `PackageDescriptor`、Plan、Memory、
  [audit](../terminology.md#term-audit) 或错误文本。
- candidate、stable 和 trial namespace 必须隔离；App KV 只可按明确 data
  migration policy 共享。
- Package manifest 或 verified digest 不授予 capability；stable 资格也不
  替代本次 Action Broker 判权。
- 按[保护策略](app-manager.md#protected-system-app)核对实际目标、槽位和
  绑定的依赖。受保护系统 App 的变更必须有独立维护授权，绑定设备、
  目标身份、操作范围和版本摘要。不得靠改包名、替换依赖或回滚旧槽位
  绕过检查。撤销仍即时生效，恢复时不得仅凭旧版本曾获准就重新启用。
- [行为映射](../terminology.md#term-behavior-mapping)是按情境提出动作的规则。
  交付其中的规则或模型时，按 [§9.1](#model-upgrade) 绑定适用条件与
  依赖版本。程序记忆里的成功经历不能代替试用资格或批准记录。

## 11. 负向测试

负向测试至少验证：

- sign A/install B；declared digest 与设备计算、slot 或 manifest 不一致；
- payload kind 伪造为 Wasm、Lua 或其他类型，尾部数据、
  [unknown value](../terminology.md#term-unknown-value) 或 unknown version；
- `PENDING_CONFIRM`、`REJECTED`、`TIMEOUT` candidate 通过 stable slot 执行；
- 同 candidate digest 绑定不同 permission、budget 或 epoch 时复用旧
  approval reference；
- confirm/promote/revoke/flush 在双副本中断后旧宽松状态复活；
- `ACTIVE_TRIAL` 时提交新 candidate、epoch 耗尽、slot 越界或权限语法损坏；
- cancel 后继续写 chunk、切 slot、启动 App，或自动重试
  `effect=UNKNOWN` 的非幂等 Action；
- peer 声明 verified 的 package 未在本机重验即被受理；
- 普通实验 App 满足自动晋升条件，改为覆盖受保护系统 App、替换其绑定
  依赖或回滚到已撤销版本时必须拒绝。原槽位不得因拒绝而切换；
- recovery domain `UNKNOWN` 被误写为 Receipt `state=UNKNOWN`；
- `TrialRecord.state=CONFIRMED` 被误投影为 Receipt
  `effect=CONFIRMED`。

## 12. 验收指标

- active/stable 变化必须可由本设备计算 digest、signature result、
  approval reference 和相关 Receipt 重建。
- 未确认 candidate 获得 native/OS Tool grant 的次数为 0。
- promote/revoke 必须使用双副本全字段比较；corrupt 记录不得返回 healthy。
- `effect=UNKNOWN` 的非幂等写入自动重试次数为 0；恢复只能基于真实读取
  和核对。
- 断电、损坏、slot 替换、epoch exhaust 和 cancel 路径必须有确定性测试。
- trial domain `CONFIRMED`、recovery `UNKNOWN` 与 Receipt effect/state
  交叉混淆次数为 0。
- 吞吐、confirmation timeout 和存储寿命阈值必须按目标产品、负载和测量
  方法确认；本文不预设数值。

## 13. 未决项

1. Full profile candidate/stable 多槽布局与文件系统原子语义。
2. 跨重启 trial state、数据迁移和用户可见 rollback UX。
3. 后续固件的格式版本化、降级边界与不可逆维护迁移。
4. 可信 Owner/治理 authorization transport、Experiment policy reference、
   expiry 和多主体冲突。
5. stable capability/budget 与 package signature 的长期绑定方案。
6. 真实擦写、掉电、满盘和远程下载的平台阈值。

## 14. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 模型兼容集合、验证与回滚 | 已获所有者批准；未实现 |
| Experiment 自动试用、晋升与生产隔离 | 已获所有者批准；未实现 |
| 章节编号 | 已获所有者批准；运行语义未改变 |
| 受保护系统 App 更新与技能版本资格 | 已获所有者批准；未实现 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
