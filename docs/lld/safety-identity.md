# LLD：Safety Plane、安全输出与设备身份

## 1. 责任、权威与范围

Safety Plane 是独立于 AI Core、App、Factory、模型和 Zenoh 的安全控制核。
它拥有真实输出状态、限幅、互锁、e-stop、系统停机和设备信任根的最终
权威；Action Broker 可以编排和预检查，但不能覆盖它。

安全面不为 AI Core 做推理，不读取 prompt/memory，不依赖云模型，也不把
affect/attention 解释为授权。Safety/Identity 的批准反向约束所有快环和慢环。
缺失信任根、时间、输出 readback 或必要互锁时必须拒绝或保持安全态。

## 2. 三环关系

```text
Fast / reactive:    sample -> estimate -> bounded command -> readback
Slow / deliberative:goal -> world/policy model -> plan proposal
                              |
                              v
                       Action Broker
                              |
                         Safety preflight
                              |
                  atomic resource + output commit
                              |
                        readback / stop
```

- 快环不得绕过 Broker 获得权限；可信实时控制器可被预授权为固定 capability，
  但 Action/周期预算、安全值和撤销仍显式。
- 慢环建议可预测风险和效果，但不能直接调用 driver、signer 或 output commit。
- Safety interrupt/force path 不进入普通任务队列，不等待模型、网络或磁盘。
- Global Working State/attention bus 只能读取 safety state 的摘要，不能修改。

## 3. 组件

| 组件 | 责任 |
| --- | --- |
| TrustAnchor | 固化 root、secure/verified boot 测量、key enablement |
| DeviceIdentity | 实例 key/cert/attestation 和轮换/revocation |
| PrincipalBinder | 从可信 host/session 建立 actor/generation |
| CapabilityRegistry | channel/type/scope 与可用状态 |
| SafetyChannel | POWERON/ACTIVE/LINKLOSS/FAULT/latched output state |
| OutputCommitter | capability、budget、限幅、slew、final driver write |
| StopController | e-stop、互锁、system_fail、WDT halt |
| ReadbackVerifier | 观测、tolerance、freshness、effect confirmation |
| SignBroker | 有界 hash/type/sign request，不导出私钥 |
| AttestationBuilder | 固件、policy、config、artifact measurement |
| SafetyAudit | 最小拒绝、fault、stop、recovery 记录 |

## 4. 信任链与身份类型

```text
immutable root / MCUboot / Secure Boot
 -> verified firmware + measured configuration
 -> protected device identity
 -> signed app/artifact/trust-root updates
 -> Action Broker principal/capability
 -> Safety output commit
 -> readback/attestation receipt
```

身份至少区分 `OWNER / DEVICE / AI_CORE / APP / TOOL / PEER / FACTORY /
BUILDER / WORKCELL`。名称与分层不自动授予 capability；Factory/peer 只是
profile。复制的新设备必须生成唯一 key，不能复制父设备私钥或安全根。

```text
PrincipalBinding
  slot, generation, app_id
  identity_class, credential_epoch
  session/device, expiry, revocation_epoch
```

同址 C 结构不是不可信 native 的防伪 token；可信 host 必须控制 bind/unbind。
Wasm/Lua/peer/文件内容不能把整数或对象转换为有效 principal。

## 5. 能力与输出类型

```text
SafetyCommand
  request_id, principal_handle, channel_uid
  capability, target_revision, requested_value
  prediction_id, predicted_range, deadline
  budget_reservation, idempotency/effect_class

OutputObservation
  channel_uid, sample_time, clock_id
  value, uncertainty, freshness
  driver_status, readback_source, safety_revision
```

所有 GPIO/PWM/功率/执行器请求都携带 channel uid，不依赖候选名称或模型
自报描述符。Commit 的返回 success 只表示最终驱动写调用结果；物理 effect
由独立 readback、受保护控制器反馈或明确契约确认。

## 6. Safety 状态机

```text
SAFE_POWERON -> ACTIVE
ACTIVE -> SAFE_LINKLOSS -> ACTIVE
ANY -> SAFE_FAULT
SAFE_FAULT -> ACTIVE only via explicit recovery/re-init
SYSTEM_FAIL -> HALT (terminal)
```

- 连接恢复不自动回写旧输出。
- 驱动/后端失败使对应 channel 的实际 `effect=UNKNOWN`；安全值写失败时进入
  SAFE_FAULT/撤销资格。
- e-stop latch 只有独立 clear 操作释放，system_fail 不允许 clear。
- power/resource 和 output commit 在最终临界区复核 safety state；预算检查
  与提交间不得被其他线程插入。
- 事件表示历史迁移，不代表发布时的当前状态；消费者应查询权威摘要。

## 7. 输出提交顺序

1. 验证 request/principal/deadline/capability/channel revision。
2. 检查 channel ACTIVE、互锁、latched stop 与 system state。
3. 检查资源账本、最大值、方向、slew/jerk 和物理区域。
4. 读取时钟；失败、回退或同一时基无法证明间隔时拒绝连续变化。
5. 计算 clamp/饱和及 prediction/tolerance。
6. 在 write lock 内再次检查 forced/fault/state。
7. 调用唯一 driver dispatch；只有成功时更新影子/last-confirmed anchor。
8. 采集 fresh readback；动作未开始/无副作用时 Receipt `effect=NONE`；
   已提交但没有确认时 `effect=UNKNOWN`。
9. 写最小 Audit；审计失败不回滚已发物理效果。

其他源码不得直接调用产品 GPIO/PWM 写 API。正常恢复必须显式 commit，不
沿用模型保存的旧 target。

## 8. 感知-预测-确认闭环

AI Core 的 sensorimotor loop 预测输出，但 Safety 只接受结构化限幅请求：

```text
sample(t, uncertainty)
 -> state estimate
 -> predicted state(t+dt)
 -> allowed command envelope
 -> commit
 -> sample/readback(t+window)
 -> confirmation/error
```

读数延迟、uncertainty、传感器冲突或错误 channel 使动作确认的
`effect=UNKNOWN`。预测器
误差可改进 Planner 或降低可用 range；不得改变 principal、approval 或 e-stop。
快环可使用本地 deterministic fallback，慢环可以重建世界模型，两者最终
共用 Safety command。

## 9. 时序与优先级

- e-stop/force path 采用 ISR/独立安全上下文，禁止分配、队列、模型和文件 I/O。
- Safety patrol/WDT 独立时基；连续盲时间达到冻结阈值后 fail-safe。
- GPIO/PWM commit 是有界短临界区；普通 Action/Broker 不持有 IRQ/Safety
  lock 访问日志或网络。
- readback 窗和停止时限按设备/负载/D12 冻结；本文不猜测数值。
- 快环丢普通预测帧可计数，但不能丢 stop/revoke/safety state transition。
- affect/attention 不能抢占、延迟或抑制 Safety。

## 10. 失败、取消与恢复

- Broker cancel 只停止尚未 commit 的动作；已 commit 由 readback 判断 effect。
- commit 中断后 `effect=UNKNOWN` 不自动重试，必须先查询 channel/readback。
- 读时钟失败/回退使 slew 无法证明，拒绝输出更新。
- e-stop/WDT/system_fail 驱动写失败时按合同升级停机；不能只报软件错误。
- principal 解绑/epoch 变更后旧副本拒绝；generation 不回绕。
- Trust root/provision 缺失、零值、版本倒退或双副本不一致 fail-closed。
- 设备复位从 last-confirmed safety/noinit/audit 信息恢复；未知故障状态不
  自动清 fault。

## 11. 密钥与签名边界

SignBroker 接受 `SignRequest {type, digest, domain, target, policy_ref}`
与原始数据，拒绝任意容器/私钥导出。它不得签名不一致的 package、permit
或将 AI Core 文本作为身份。Attestation 包含 firmware/policy/config/target
measurement 和受保护设备声明；attestation 不等于安全证明。

SecretStore、TLS credential、owner approval token、Factory signer 与 device
private key 分域。Memory/Plan/日志只可记录 key id、digest 和操作结果。

## 12. 当前仓库机制映射

| 责任 | 当前机制 |
| --- | --- |
| output state/channel/limits | `framework/execution/safety/channel.c` |
| 唯一 commit 路径 | `framework/execution/safety/commit.c` |
| e-stop/system_fail | `framework/execution/safety/force.c` |
| 产品驱动写点 | `framework/execution/safety/drivers.c` |
| principal/capability | `framework/execution/capability/perm.c`（暂留；`desc.c` 已于 2026-11-29 删除，待 `control/` 落地后删除重写） |
| WDT/boot/event | `framework/runtime/supervision/` |
| trust/config/provision | `framework/services/storage/trust.c`、`config/` |
| Action effect semantics | `framework/include/entelea/action.h` |

以上机制为底座，但生产 trust root、provisioning、attestation 和完整硬件验收
尚未闭合。

## 13. 负向测试

- 伪造 native principal、Wasm/Lua 输入 identity、解绑后旧 handle ABA；
- root/provision 零值、低版本、签名域错误、key duplication、private key 读取；
- Safety ACTIVE/FAULT/LINKLOSS 期间非法 commit、clock rollback、slew 失明；
- 驱动错误、readback stale/mismatch、确认来自错误 channel/device；
- e-stop ISR 同时 commit；锁存 clear、system halt、WDT 重入；
- affect/attention 将范围扩大、修改安全参数或延迟 force；
- peer/Factory 把 signed/approved/attested 文本转换为 output authority；
- 取消已 commit 输出后尝试自动重试或报告 rolled back。

## 14. 验收指标

- 全部产品保护输出源只有 Safety driver/commit 路径，机械扫描无旁路。
- 任何 `CONFIRMED` 物理 effect 都有渠道、时窗和来源绑定的 readback。
- 时钟未知、互锁、fault、latched/system fail 时非法输出成功次数为 0。
- Broker/model/App/Factory/peer 无法读取私钥、清 root 或跳过 sign policy。
- principal 旧 generation/跨设备伪造拒绝率 100%。
- 停止延迟、slew、WDT、e-stop 和 readback 阈值按 D12 参考板实测冻结。

## 15. 未决项

1. Secure Boot/MCUboot、生产 root/provisioning 和平台 key storage 等级。
2. Full platform 的 signer/attestation 服务、key rotation/revocation。
3. 物理 readback 来源、容忍、freshness 和不能确认动作的产品处置。
4. D12 参考板停止、唤醒、时钟、并发和长期阈值。
5. C native 是否/何时需要真正进程/VM 隔离，不能继续依赖可信同址。
6. 复制设备 identity issuance、onboarding、数量与撤销流程。

## 16. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| Safety channel/commit/force/driver | 部分实现；物理验收未完成 |
| principal/capability | 部分实现；native 边界受限 |
| trust/provision/storage | 部分实现 |
| 生产 trust root/启动链 | 未闭合 |
| device signing/attestation | 未实现 |
| 物理停止与复制 identity | 未授权/未验收 |
