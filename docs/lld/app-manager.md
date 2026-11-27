# LLD：App Manager 与受限运行时

## 1. 责任与权威

App Manager 是所有可长期驻留代码的生命周期入口，统一管理：

- Native fixed service；
- Wasm；
- Lua；
- Linux process/package/container；
- Windows process/service/AppContainer；
- Tool runtime 和可控 Skill bundle。

AI Core 只产生 App ActionIntent/Request；App Manager 不接受模型文本作为
安装、权限、晋升或执行许可。

## 2. App 的两类角色

### 2.1 System App

App 提供用户/业务功能，拥有自己的 principal、依赖、资源和数据域。

### 2.2 Cognitive Skill

Skill 是 Fast Loop 的已批准程序化知识，可实现为 Wasm、FSM、native
plugin、Tool procedure 或参数包。Skill 仍是 App/Package 受管对象，不能
因来源是 AI Core 而绕过 package/trial。

## 3. AppManifest

```text
AppManifest
  app_id
  version
  target_platform / architecture
  runtime kind
  entrypoint / command / service id
  capabilities[]
  data classes
  cpu / memory / stack / process / thread budgets
  file / network / io / model / storage / factory budget
  dependencies and health criteria
  artifact digest
  builder / source / attestations
  candidate / stable / rollback policy
  cognitive role: none | fast_skill | slow_tool | system_service
```

任何未声明能力默认拒绝。`cognitive role` 只影响调度/上下文接口，不增加权限。

## 4. 生命周期

```text
DISCOVERED
 -> STAGED
 -> VERIFIED
 -> PENDING_TRIAL
 -> ACTIVE_TRIAL
 -> PROMOTED_STABLE

ACTIVE_TRIAL/ PROMOTED_STABLE
 -> STOPPING -> STOPPED
 -> REJECTED / TIMEOUT / REVOKED / ROLLED_BACK
```

`pkg_activate` 是槽事实，不是执行资格；trial/stable gate、principal 和
runtime health 是独立状态。

## 5. Install/Start/Stop API

```text
discover(request)
stage(request, artifact)
verify(app_id, digest)
submit_trial(app_id, permission projection)
confirm_trial(subject)
start(instance request)
stop(instance, reason)
promote(stable proof)
rollback(instance/version)
revoke(app/version)
status(instance)
```

所有调用经 Action Broker，返回 ActionReceipt/instance handle。Stop 有
deadline、UNKNOWN 和重启恢复语义。

## 6. Runtime Adapter

| Runtime | Adapter 责任 |
| --- | --- |
| Native service | 可信加载、principal、生命周期、停止、健康 |
| Wasm | module/instance、指令/内存、natives、owner、stop |
| Lua | allocator/库集合/停止、principal/状态隔离 |
| Linux process | sandbox、argv/env、workspace、network/cgroup |
| Windows process/service | token/job/AppContainer/sandbox |
| Container/VM | image digest、mount/net/capability、guest receipt |

Adapter 不自行批准 App，也不提供跨实例 principal。

## 7. 多实例模型

每个 instance：

```text
Instance
  app_id/version/digest
  runtime_instance_id
  owner principal
  granted capability projection
  resource reservation
  cognitive role
  state
  started_at/revision
  health/dependency
  stop deadline
```

固定 profile 决定最大 instance 数。耗尽返回 E_NOMEM/E_BUSY；不得悄悄终止
正在运行实例为新 App 腾位。

## 8. Fast Skill 调度

Fast Skill 必须满足：

- deterministic/有界入口；
- 明确 input/output schema；
- 最大 step/call/stack/memory；
- state revision/freshness requirements；
- prediction/expected feedback（若有外部效果）；
- stable/trial version；
- deterministic replay evidence。

Fast Skill 只能在 Fast Loop 的授权 lease 内执行；`Slow Loop` 生成的
Skill candidate 先进入 staging/trial。

## 9. Slow Tool 进程

Model、搜索、编译、EDA/CAD、analysis worker 是 Slow Tool，不直接作为
Fast Skill。它们：

- 可异步取消；
- 可有较大工作区和模型预算；
- 不获得 safety/kernel key；
- 输出必须经过 artifact/evidence 和 Action Broker。

## 10. 权限与数据

natives/OS grant = manifest/confirmed permission ∩ trusted host grant。
principal 由宿主注入；Wasm/Lua 参数不可构造 principal。File/process/network/
secret access 由平台 Adapter 与 Action Broker 再次判定。

一个 App 不得读取：

- 其他 App namespace；
- SecretStore；
- audit/policy 的可写面；
- raw stable/candidate slot；
- 其他 instance principal。

## 11. 资源与依赖

App Manager 管理：

- CPU/thread/process/job；
- RAM/stack/heap/file/output；
- network/egress/model token；
- I/O capability；
- startup/stop deadline；
- dependency subset。

Fast Loop 的 slot 与 Slow Loop worker 分池或显式 shared budget；Slow worker
不得饿死 safety/Fast fixed service。资源耗尽时拒绝新启动，不静默降额。

## 12. 试用与稳定

- candidate manifest/digest/permission/version/slot/epoch 绑定；
- trial 只对本 candidate bytes；
- stable record 只对绑定摘要与权限；
- `confirm/promote` 必须来自可信调用方真实策略；
- 模型/Agent 自述不等于 owner/user confirmation；
- 试用期间产生的 data 不能未经晋升进入 stable。

## 13. 停止、取消与未知

- ACTIVE stop accepted 后实例仍可能运行，直到终态 Receipt；
- stop timeout 不覆盖 instance state；stop Receipt 为 `state=FAILED`，
  `result=E_TIMEOUT`，若已发送停止命令则 `effect=UNKNOWN`；
- `effect=UNKNOWN` 的非幂等 stop 不自动重复；
- process/container child tree 必须整体可观察/终止；
- Wasm/Lua C 代码、native call 的有界停止必须平台实测；
- restart reconciliation 先查询真实状态。

## 14. 崩溃恢复

启动时：

1. 恢复 package/slot/trial stable record；
2. 校验副本一致；
3. 恢复 runtime registry；
4. 对无法确定状态的 instance 将 `runtime_status=UNKNOWN` 并标 restricted；
   这是 App/运行时领域状态，不是 ActionReceipt state；
5. 只启动 policy 允许且依赖就绪的 App；
6. Fast Skill/Slow worker 分开恢复。

不允许坏记录默认为 empty/none。

## 15. AI Core 交互

AI Core 可：

- 查询实例和能力；
- 提交 start/stop/upgrade 目标；
- 选择已授权 Fast Skill；
- 读取 Receipt/health。

不能：

- 构造 principal；
- 改 manifest/capability；
- 跳 verify/trial；
- 复活 revoked app；
- 把 memory/affect/confidence 当权限。

## 16. 现有映射

- [package contract](../../framework/services/package/contract.md)
- [delivery contract](../../framework/services/delivery/contract.md)
- `framework/services/package/`
- `framework/services/delivery/`
- [Linux LLD](linux.md)
- [Windows LLD](windows.md)
- [Zephyr LLD](zephyr.md)

## 17. 验收与负测

- payload kind 不按后缀猜；
- digest/manifest/permission/step/slot mismatch；
- principal/instance 串权；
- stop timeout、child process escape、Wasm trap；
- same app multi-instance budget isolation；
- trial/stable cross pollution；
- start/stop/restart unknown reconciliation；
- Fast Skill 不能提升 ActionLevel；
- Slow Tool 不能绕 process sandbox。

## 18. 指标

- no grant outside intersection；
- unknown app effects auto-retry = 0；
- untracked process/child = 0；
- stable digest mismatch acceptance = 0；
- max instances/resource usage within profile；
- start/stop latency and p99 measured。

## 19. 未决项

1. Full profile 运行时集合：Wasm/Lua/process/container/VM。
2. 多实例上限、资源池和优先级。
3. Fast Skill 格式与签名/trial。
4. Process/Container 权限 schema。
5. App 数据晋升/删除策略。
6. Zephyr 正式 Lua VM 批次。
7. Windows service 与 container 组合。

## 20. 开发进度

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| LLD | 已完成 | 本文 |
| TSAP/Wasm 单实例 | 已实现 | R05 |
| trial/stable | 部分实现 | R12/RF1，恢复/持久边界未全闭 |
| Fast Skill model | 未开始 | 需 AI Core + procedure memory |
| 多实例 | 未开始 | WAMR `MAX_INST 1` |
| Linux/Windows App Manager | 未开始 | 等平台 sandbox 与 Action Broker |
