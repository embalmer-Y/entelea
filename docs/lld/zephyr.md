# LLD：Zephyr Core-Lite 平台

## 1. 责任、Profile 与权威

Zephyr Core-Lite 在 MCU 上运行固定设备模型、有限工具、受限 Wasm/Lua、
Zenoh-Pico、状态/更新和安全闭环；不提供任意 shell、文件、私钥或 Factory。

它可执行 fast loop、轻量确定性规划和可选远端/小模型慢环；所有动作仍经
Action Broker/Safety Plane。模型失效时固定功能按自身依赖工作。

## 2. 能力分级

| 层 | 目标 | 约束 |
| --- | --- | --- |
| L0 | 固定控制、App、状态、安全 | deterministic-first，无模型要求 |
| L1 | 本地/远端计划、有限工具、通信 | 有界 request/receipt/work memory |
| L2 | 小模型、更多 App/预测 | 仅在资源和停止机制实测后开放 |

L0/L1/L2 是选择而非完成宣告；正式 Lua、Zenoh-Pico 和多 App 仍需验收。

## 3. 三环与实时调度

```text
ISR / control thread   Fast -> sample, estimate, cached skill, command
Agent workqueue        Slow -> context, bounded remote/local planning
Safety ISR/patrol      Stop -> e-stop, link/fault, WDT, system_fail
             \          |         /
              +-> Action Broker --+
                    -> Safety commit
```

- Safety 有最高优先级，不分配、排普通 workq 或访问网络/存储。
- Fast thread 有冻结周期、deadline/overrun 与栈预算；Slow 不得耗尽共享资源。
- Global Working State 是有界最新值；不存 principal/Secret。
- attention/affect 只影响选择/采样，不可增大权限和输出范围。

## 4. 组件

| 组件 | 责任 | RT/资源边界 |
| --- | --- | --- |
| Scheduler/Bus | fast/slow/Working State、overrun | 固定 thread/ring/sequence |
| Broker/Runtime | Action、WAMR/Lua、step/budget | 静态 table、独立 arena |
| Sensor/Estimator | sample quality、prediction | ISR copy、bounded model |
| SafetyAdapter | channel/driver/readback | 唯一产品输出路径 |
| Zenoh Adapter | presence/task/receipt | locator、queue 有界 |
| Store/Update | KV/audit/meta/trial/stable | 双副本，独立 namespace |

## 5. 数据类型与约束

```text
CoreLiteObservation
  source/channel/sequence, clock_id/t_ms, value/unit/uncertainty/quality

CoreLitePrediction
  model_epoch/target/horizon, expected range, confidence/expiry

CoreLiteWorkingState
  goal/phase/capability, estimate/error
  attention/affect[bounded], resource/safety revision

CoreLiteAction
  ActionV1 projection, target/capability/args digest
  step/memory/output budget, expected observation
```

Zephyr 跨线程/跨网络不序列化 C struct。索引、数组、payload 都有编译期上限；
未知 CDDL 字段/版本按 profile fail-closed 或明确投影拒绝。

## 6. Sensorimotor 闭环

```text
ISR sample -> copy/epoch -> estimator -> predicted state
                         -> broker action -> safety preflight
                         -> driver commit -> readback
                         -> error/effect -> Working State
```

所有 sensor sample 必须带时基、序号、来源和 quality。缺 sample、时钟回退、
stale readback 或 uncertainty 超界使 estimator 领域质量为
UNKNOWN/DEGRADED（不是 ActionReceipt state），不插值成确认。
Fast loop 采用本地确定性控制；Slow loop 可改变目标/模型，但任何输出仍经
Broker 与 Safety。

## 7. 运行时状态机

App runtime：

```text
STAGED -> VERIFIED -> LOADED -> RUNNING
                -> STOPPING -> STOPPED
  \-> INITED AI: SAFE_FIXED_ONLY -> FAST_READY
       + [SLOW_AVAILABLE | SLOW_DOWN] -> SAFETY_LIMITED/FAULT
LOADED/RUNNING -> TIMEOUT/TRAP/FAILED/STOPPED
```

WAMR 调用前复核 trial/stable gate、digest 与 principal；Lua 仅在正式支持
批次进入产品，否则只作为 diagnostic/feasibility。任一 runtime stop 不能
绕过 step/heap quota 让出全局 Safety thread。副作用不确定写在
`ActionReceipt.effect=UNKNOWN`，不是 runtime state。

## 8. 时序、资源和预算

每个 profile 在配置装配前冻结：

- RAM/heap/PSRAM/stack/flash 与元数据 headroom；
- thread/workqueue 数、fast 周期、worst-case path、queue depths；
- WAMR/Lua step、allocator 和单调用 C-code 停止局限；
- Zenoh payload、session/reconnect/TLS 资源；
- model window/token/output/egress/cost；
- Safety/WDT/e-stop/boot/link loss 的 D12 阈值。

普通队列不替 Safety 计时。Lua/Wasm 长循环使用平台强制 budget；只靠 deadline
不成立。一个 App 耗尽配额不得破坏另一个独立 arena 或恢复栈。

## 9. 失败、未知与取消

| 故障 | Core-Lite 行为 |
| --- | --- |
| cloud/model DOWN | 关闭慢环，固定功能继续 |
| Zenoh partition | 本地 Action/安全继续；peer task unavailable |
| storage/AUDIT error | 按数据域 fail-safe/degraded，不伪造空状态 |
| Wasm/Lua timeout/trap | 终止实例，Receipt FAILED；副作用按 effect 判定 |
| Action cancel before RUNNING | CANCELLED/effect=NONE |
| cancel after IO commit | `state=CANCELLED/effect=UNKNOWN`，等待 readback/stop state |
| clock/WDT blind | 拒绝未证明时序动作；达到阈值 system_fail |
| heap/stack/queue exhaustion | bounded failure，不 OOM 杀 Safety |

重启只从 meta/delivery/trial/slot 已验证记录恢复。Boot 进入安全态后才装配
非安全业务步骤；记录缺失或不一致不重置为空角色。

## 10. 内存与数据域

Working/Episodic/Semantic/Procedural/Affect/Audit/Artifact 分域；MCU 可选最小
后端，但保留 consent、deletion、provenance 和权限语义。采集≠保存、上传；
原始音视频和 Secret/私钥不得默认进入 Flash、Zenoh、日志或 Working State。

## 11. 安全与能力边界

- AI Core/App/WAMR/Lua/Zenoh 不直接读私钥、写驱动或调用 Safety 内部。
- principal 由宿主注入；App 整数不能转换为 principal。
- 所有 non-observe 动作经 Broker 的 capability + budget + current health。
- peer 不可 direct-execute 本地能力；Zenoh 只携带候选 task。
- 固定 Native 仅 trusted build；Lua/Wasm host bridge 对每次调用复查 grant。
- Affect/attention 不参与 output limit、trial grant、approval 或 e-stop。

## 12. 当前仓库机制映射

| 责任 | 当前路径 |
| --- | --- |
| boot/safety/WDT | supervision、safety、`platform/zephyr/boot_steps.c` |
| 板级镜像 | `minimal`、`hw_flash_persist`、`hw_factory_intake`、`tf_probe`（`hw_wifi_netmon`、`hw_cloud_chat` 已于 2026-11-29 删除） |
| Model transport | 已删除（2026-11-29）：原 `platform/zephyr/https_chat.c`、`ca_roots`、`platform/https_{http,json,time}.h` | 随 AI Core 重新实现，不复用旧代码 |
| clock/flash/provision | `platform/zephyr/{clock,flash_store,guard_*}.c`、apps |
| WAMR/package | `framework/services/package/wasm_host.c`、zephyr wasm tests |
| Lua feasibility | `lua_contract`/`lua_feasibility` 与 `tests/lua_vm` |
| task/package/delivery/net/storage/memory | 对应 common/service 模块 |
| Zenoh/Action Broker | 尚未实现 |

`native_sim` 只证明软件路径；真板、PSRAM、网络和 stop 需要独立硬件证据。

## 13. 负向测试与验收指标

- RAM/flash/stack/thread/queue/heap 头部在 D12 载荷下满足冻结余量；
- ISR static payload、队列 overflow、时钟回退、WDT 和 e-stop 抢入 commit；
- WAMR/Lua infinite loop、trap、allocator fail、instance confusion、identity spoof；
- model/Zenoh/storage DOWN 时状态清晰且 Safety/固定功能正常；
- peer 无法直接执行；slot/digest/grant 逐次复核，复位恢复 trial/meta/audit。
- MCU Action/effect/cancel 语义与 Full profile 对拍。

## 14. 未决项

1. L0/L1/L2 哪些进入首个产品 profile 及板卡型号。
2. WAMR 多实例、Lua 正式支持、heap/PSRAM 和停止合同。
3. zenoh-pico/TLS/session 及 local model arena/deadline 与资源门槛。
5. 多记忆 persistence subset 与真板停止/功耗/唤醒/并发/长期 D12 数值。

## 15. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| safety/task/package/storage/net | 部分实现 |
| WAMR 单实例/Lua | 已实现基础/可行性，Lua 非正式支持 |
| Core-Lite Broker/Zenoh-Pico/硬件验收 | 未开始/未授权 |
