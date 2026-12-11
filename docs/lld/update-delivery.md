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
[Owner](../terminology.md#term-owner) confirmation。数字
[Artifact](../terminology.md#term-artifact) 候选只有完成：

```text
Artifact -> independent verification -> trial
         -> approval reference -> promotion/rollback decision
```

才可以进入 stable 选择；链上任一步缺失都必须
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
展示顺序；不得绕过 `PENDING_CONFIRM`、延长确认时效或自动 promote。

## 3. 数据模型

```text
PackageDescriptor
  schema_version, app_id, version
  payload_kind, platform, architecture, slot
  package_length, declared_digest, computed_digest
  manifest_digest, signature_refs, builder, provenance

TrialRecord
  state, candidate_version, slot, epoch
  package_digest, permission_list, execution_budget
  submitted_at, confirmed_at, deadline, owner_confirmation_ref

StableRecord
  present, slot, package_digest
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
| `TrialStore` | 单 candidate、epoch、confirmation binding 和 gate | 自动确认 |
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
trial candidate 的 Owner confirmation 已被独立流程确认，不是 Receipt
`effect=CONFIRMED`；二者必须通过类型和关联字段区分。

- `VERIFYING` 成功只证明 container、signature 和 digest；不证明兼容、健康、
  用户接受或 App 可运行。
- `PENDING_CONFIRM` 不授予 execution；slot 变化必须使旧
  [approval reference](../terminology.md#term-approval-reference) 失效。
- `ACTIVE_TRIAL` 必须精确绑定 Owner confirmation、permission、budget、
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
      -> owner confirmation for explicit object
      -> trial or reject
      -> independent promotion/rollback action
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
- Owner confirmation 必须带 expiry epoch；Slow Loop 和 attention metadata
  不得刷新或延长确认。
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
Owner confirmation Secret，也不能依据 Affect Tag 改变 capability、permit、
approval level 或 budget。Episodic/Procedural Memory 只可保存经过 consent 的
更新摘要和已去敏的
[evidence](../terminology.md#term-evidence) reference。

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

## 12. 负向测试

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
- recovery domain `UNKNOWN` 被误写为 Receipt `state=UNKNOWN`；
- `TrialRecord.state=CONFIRMED` 被误投影为 Receipt
  `effect=CONFIRMED`。

## 13. 验收指标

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

## 14. 未决项

1. Full profile candidate/stable 多槽布局与文件系统原子语义。
2. 跨重启 trial state、数据迁移和用户可见 rollback UX。
3. 后续固件的格式版本化、降级边界与不可逆维护迁移。
4. 可信 Owner confirmation transport、expiry 和多用户冲突。
5. stable capability/budget 与 package signature 的长期绑定方案。
6. 真实擦写、掉电、满盘和远程下载的平台阈值。

## 15. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
