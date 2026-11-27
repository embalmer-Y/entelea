# LLD：更新、候选、试用与交付

## 1. 责任与权威

Update/Delivery 管理签名包的 stage、整包验证、candidate、trial、stable
晋升、撤销、active slot 与受控回滚。Action Broker 负责执行准入和审批；
Update Manager 只维护包事实、双副本状态和交付 Receipt。

Update 不拥有生产签名私钥，不验证用户身份，不将 AI Core 的高置信度、
affect 倾向或工程测试视为 owner 确认，也不直接启动 App。数字候选只有在
明确 `Artifact -> verification -> trial -> confirmation -> promotion`
链完整时才可进入 stable 选择。

## 2. 快环、慢环与注意力

```text
慢环规划 -> stage/verify/compare candidate
快环 -> 使用已确认 stable/active slot 的确定性 skill
Global Working State -> 兼容性、回滚风险、确认过期提示
                |
                v
          Action Broker
                |
       Update / App / Safety
```

AI Core 可为更新提出计划，但每步是独立 Action。Global Working State 只
发布版本、健康和待确认摘要，不承载签名、Secret、权限或 permit。注意力
只能改变候选展示顺序，不能绕过 PENDING_CONFIRM、延长确认时效或自动
promote。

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

设备必须自行计算整包 digest；declared digest、manifest、权限、预算、版本、
slot 和 signature 域不得脱节。Full profile 使用持久化版本化记录，Zephyr
可采用经 CDDL 定义的紧凑投影，但 receipt/effect 语义保持一致。

## 4. 组件

| 组件 | 责任 | 禁止事项 |
| --- | --- | --- |
| Intake | 长度、类型、容器、预算和 slot 预检 | 按扩展名猜 payload |
| Stager | 有序 chunk 写与回读 | 在验证前改变 active slot |
| Verifier | 整包 hash、COSE/签名、payload 绑定 | 读取生产私钥 |
| TrialStore | 单 candidate、epoch、确认绑定、门禁 | 自动确认 |
| StableSet | stable grant、撤销和摘要绑定 | 运行 App |
| SlotManager | candidate/stable/rollback 物理布局 | 同槽并发写 |
| Recovery | 双副本比较、recovery_status=UNKNOWN/受限恢复 | 选最宽松副本 |
| AppNotifier | 发布兼容版本变化给 App Manager | 声称实例已运行 |
| ReceiptReporter | 每步状态/错误/effect/资源 | 以 transport 发送代替本地持久 |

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

- `VERIFYING` 成功只证明容器、签名和 digest；不证明兼容、健康或用户接受。
- `PENDING_CONFIRM` 不授予执行权；slot 改动会使旧确认失效。
- `ACTIVE_TRIAL` 与 owner-confirmed permission/budget 精确绑定，不能被
  另一个 candidate 借用。
- `PROMOTED` 与 trial end 的持久提交应以事务语义生效；失败保守恢复到
  ACTIVE，或令 recovery_status=UNKNOWN 且 restricted（该字段不是
  ActionReceipt state），不混写。
- `stable` 撤销先关闭授权，再持久化；持久化 Action 的
  `state=FAILED/CANCELLED/effect=UNKNOWN` 时，重启仍按撤销可能有效处理。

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

`slot activate` 只记录待运行事实。App Manager 装载前和每次调用前必须向
trial/stable gate 查询当前摘要。包签名不包含权限时，权限和步骤预算必须
由独立确认记录绑定，不能由包声明覆盖。

## 7. 时序、优先级与预算

- 快环不等待更新下载；它仅消费已验证 active/stable skill。
- stage 受总字节、chunk、网络、存储和 deadline 限制，慢环后台执行。
- 签名、回读和双副本提交在单个 slot 串行；并行 candidate 写必须先拒绝。
- VERIFY/PROMOTE/REVOKE 不因安全优先级而获得预留；Safety 可立即关闭其
  访问能力和输出。
- owner confirmation 具有过期 epoch；慢环/attention 不刷新确认。
- 进程/Zephyr 重启点必须位于可记录边界；无法判定已写入时不自动重试。

## 8. 失败、取消与断电

| 故障 | 行为 |
| --- | --- |
| chunk/CRC/readback | 不改变 active/stable，候选可为 FAILED/REJECTED |
| signature/digest mismatch | `E_INVALID_SIG`，不授予运行权限 |
| 写盘结果不明 | Receipt 进入实际失败/取消终态 + `effect=UNKNOWN`；不重试非幂等提交，重启读取 authoritative records |
| 双副本不一致 | E_IO + restricted + `recovery_status=UNKNOWN`，不回退到旧宽松副本 |
| cancel STAGING | 停止新 chunk，已写候选可保留但不受理 |
| cancel after switch/promotion | 不声称回滚，查询实际 slot/state |
| epoch/sequence exhaust | E_RANGE，要求维护策略，禁止回绕 |
| rollback failure | 保持安全/已有可运行 stable 的最小面并报告 |

取消只撤销尚未开始的步骤。已经发生的格式化、写盘、slot 切换或 reboot
效果由 Receipt 和恢复读取确认，不由 cancel 文本解释。

## 9. 预测、反馈与模型边界

更新的世界模型只可预测兼容性、资源需求、故障概率和回滚路径。实际
compatibility 只来自目标平台探测；实际 trial 效果来自 health/feedback。

```text
plan -> expected compatibility window -> trial observations
     -> prediction error -> continue/reject/rollback request
```

模型不能把预测成功写成 VERIFIED/PROMOTED，不能读取 owner confirmation
Secret，也不能依据 affect tag 提升风险等级以外的权限。Episodic/Procedural
Memory 仅保存经过同意的更新摘要和已去敏的证据引用。

## 10. 安全与能力边界

- 所有入口均由 Action Broker 绑定 requester、target slot、scope、预算和审批。
- peer 发布的包或“已验证”消息仍由本机设备重新计算 digest/验签。
- App 和 Factory 无生产签名私钥、stable 撤销根或维护窗口权限。
- 远端/工厂产物不能覆盖信任根、provisioning、安全策略或 rollback policy。
- Secret 不写入 PackageDescriptor、Plan、Memory、audit 或错误文本。
- candidate/stable/trial namespace 隔离；App KV 只在明确数据迁移策略下共享。

## 11. 当前仓库机制映射

| 责任 | 当前机制 | 边界 |
| --- | --- | --- |
| TSAP v2、stage/verify/activate | `framework/services/package/store.c` | 单一旧线格式不得擅改 |
| 设备整包 digest | `entelea_pkg_file_digest` | 与签名、slot/candidate 绑定 |
| WAMR 装载门 | `framework/services/package/wasm_host.c` | trial/stable 按摘要每次调用查询 |
| trial/confirm/grant | `framework/services/delivery/delivery.c` | 用户身份/交互由可信调用方提供 |
| stable/revoke | delivery 双副本 meta 记录 | 断电窗口未全部真机注入 |
| 双副本/CRC/回读 | `framework/services/storage/{meta,kv}.c` | 不一致 fail-closed |
| AI Core Action | `framework/include/entelea/action.h` | 当前无完整 Update Adapter |
| Factory intake | `platform/zephyr/apps/hw_factory_intake/` | 设备候选 intake，不是产品交付 |

## 12. 负向测试

- sign A/install B；declared digest 与设备计算、slot 或 manifest 不一致；
- payload kind 伪造为 Wasm/Lua/其他类型，尾部数据或未知版本；
- PENDING/REJECTED/TIMEOUT candidate 通过稳定槽执行；
- 同候选摘要不同权限/预算/epoch 被旧 confirmation 复用；
- confirm/promote/revoke/flush 在双副本中断，旧宽松状态复活；
- ACTIVE trial submit 新候选、epoch 耗尽、slot 越界、权限文法损坏；
- cancel 后继续写 chunk、切 slot、启动 App 或自动重试
  `effect=UNKNOWN` 的动作；
- peer 已声明 verified 的包未在本机重验即受理。

## 13. 验收指标

- active/stable 变化均可由设备计算 digest、签名结果和确认引用重建。
- 未确认 candidate 获得 natives/OS tool grant 的次数为 0。
- promote/revoke 的一致性采用双副本全字段比较，损坏不返回健康。
- `effect=UNKNOWN` 的非幂等写入自动重试次数为 0；恢复只能经真实读取/核对。
- 断电、损坏、slot 替换、epoch 耗尽和取消路径均有 deterministic tests。
- 吞吐、确认超时和存储寿命阈值由 D12/D06/D10 冻结后量化，本文不猜测。

## 14. 未决项

1. Full profile candidate/stable 多槽布局与文件系统原子语义。
2. 跨重启 trial 状态、数据迁移和用户可见回滚 UX。
3. 旧固件格式兼容/只读、降级与不可逆维护迁移。
4. 可信 owner confirmation transport、expiration 和多用户冲突。
5. stable 权限/预算与 package signature 的长期绑定方案。
6. 真实擦写、掉电、满盘和远程下载的平台阈值。

## 15. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| TSAP/package | 已实现 |
| trial/stable/gate | 部分实现；持久和真机边界未全验收 |
| candidate 审计/Action Adapter | 未开始 |
| Full profile update | 未开始 |
| 跨重启维护恢复 | 未决，不能自动重置为空 |
