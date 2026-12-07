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
ISR / control thread   Fast -> sample, estimate, evaluate rules, request action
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

包资格、实例状态和调用回执采用 [App Manager 生命周期](app-manager.md#4-生命周期)。
WAMR 与 Lua 在各自的工作上下文推进来宾代码。来宾事件或定时回调可维持 App 的独立
行为，宿主通过 [平台兼容层](app-manager.md#6-平台兼容层) 管理就绪、调用、停止与回收。
`LOADED` 是后端内部事实。初始化和宿主绑定完成后才能发布 `READY`。运行时超时和 trap
进入相应的失败或对账流程。独立 L0 根据安全合同维持或切断输出。

WAMR 调用前复核 trial/stable gate、digest 与 principal。Lua 依据 AIC-3 收集数据后
裁决产品支持。实例清理状态未知时保留实例记录和预算。外部效果未知写入
`ActionReceipt.effect=UNKNOWN`。

## 8. 时序、资源和预算

每个 profile 在配置装配前冻结：

- RAM/heap/PSRAM/stack/flash 与元数据 headroom；
- thread/workqueue 数、fast 周期、worst-case path、queue depths；
- WAMR/Lua step、allocator 和单调用 C-code 停止局限；
- Zenoh payload、session/reconnect/TLS 资源；
- model window/token/output/egress/cost；
- Safety/WDT/e-stop/boot/link loss 阈值。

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

## 13. 负向测试与验收指标

- RAM/flash/stack/thread/queue/heap 头部在获批负载下满足约定余量；
- ISR static payload、队列 overflow、时钟回退、WDT 和 e-stop 抢入 commit；
- WAMR/Lua infinite loop、trap、allocator fail、instance confusion、identity spoof；
- model/Zenoh/storage DOWN 时状态清晰且 Safety/固定功能正常；
- peer 无法直接执行；slot/digest/grant 逐次复核，复位恢复 trial/meta/audit。
- MCU Action/effect/cancel 语义与 Full profile 对拍。

[AIC-3 首批验证](../hld.md#aic-3-首批平台与运行时验证)以 ESP32-S31 开发板为开发与真机验收基线，
分别运行 WAMR/Wasm 与 Lua 测试 App。两者实现等价行为，并共用宿主侧的授权、I/O、回执和
[反馈合同](sensorimotor.md#51-模块化反馈与注意力)。先在 `native_sim` 核对软件语义，再在
同一板卡、外设、负载和测量方法下记录 Flash、适用的 SRAM/PSRAM、堆与栈峰值、冷启动、
I/O 尾延迟、超限、停止和恢复。可分别构建测试镜像。停止记录区分 VM 指令执行、宿主调用与
真实输出，分别测量。产品运行时按同板数据和已确认的资源及停止约束裁决。

## 14. 未决项

1. 按 [App Manager](app-manager.md#6-平台兼容层) 实现首批宿主绑定；板级开发前核对 ESP32-S31 的具体板型、Zephyr 支持状态和工具链，真机阶段落实低风险 I/O 夹具、负载、测量方法和验收阈值。不沿用 ESP32-P4 的板级配置、实测数据或阈值。
2. 产品运行时取舍、实例数、heap/PSRAM 和停止合同。
3. 首个产品 profile 的最小能力，以及 zenoh-pico/TLS/session 和本地模型资源门槛。
4. 记忆持久化范围及真板功耗、唤醒、并发和长期验收阈值。

## 15. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 设计基线已保留 |
| 新实现 | 未开始 |
| 验证与所有者评审 | 未开始 |
