# LLD：Linux Full 平台

## 1. 责任、Profile 与权威

Linux Full 为 ARM64/x86 设备提供 AI Core、App Manager、受控文件/命令、模型、
Zenoh、存储/记忆、Factory Tool 与受控 I/O。平台负责进程、文件系统、网络、
资源和 OS sandbox；Action Broker 仍是所有高层能力的控制门，Safety Plane
仍是输出和停止的最终权威。

开发 diagnostic binary、普通 shell 和仅 timeout 的子进程不能宣称为生产
Full profile。Full 运行面必须让不可信 Tool 与管理服务、Secret、设备私钥和
硬件驱动处于不同信任域。

## 2. 三环执行模型

| 环 | Linux 形态 | 隔离/调度约束 |
| --- | --- | --- |
| Fast/reactive | 预加载 deterministic skill 或固定进程/线程 | 有界 RT/normal 队列、短 IPC、固定预算 |
| Slow/deliberative | 异步 model/tool/planner worker | workspace、cgroup、取消与结果回收 |
| Safety | 最小 service + 驱动/设备控制核 | 独立身份、优先级与停止面 |

Global Working State 是有界本地 IPC（snapshot + event），不承载 capability
token。Attention 只调节快/慢队列和采样，Affect 只允许 0..100 modulation。
两者都不能提高 `ActionRequest` 的权限或抢占 Safety。

## 3. 进程与组件

```text
ai-core-service
  fast worker / slow worker / Working-State bus
action-broker-service
  policy, capability, budget, receipts, audit
system-service adapters
  file / command / app / zenoh / storage / memory / model
tool workers (isolated users + namespaces + cgroup)
safety-control service / driver gateway (separate trust)
```

Broker service 不运行为桌面用户 root。Factory 工具、App 和 CommandTool 均
由 Broker 创建；AI Core 不直接 fork/exec 或打开任意系统路径。

## 4. Tool Runtime 与数据类型

```text
ToolLaunch
  request_id, executable_allowlist_id
  workspace_id, argv_digest, env_allowlist
  principal, capabilities, data_classes
  cpu_us, memory, pid, io, output, wall_deadline
  network_policy, model_policy, factory_policy
  cancellation_token

ToolResult
  request_id, state, exit_code
  stdout/stderr digests, artifact_refs, effect
  resource_usage, timing, stop_confirmation
```

可执行文件和 argv 受 policy allowlist；模型不能拼接任意解释器参数、环境
变量或提权命令。所有绝对路径与 capability URI 在运行时 canonicalize。

## 5. Linux 隔离契约

每个非可信 Tool 至少组合：

- 独立 UID/GID、PID/user/mount namespace；
- workspace bind mount，Landlock 文件/网络权限（按内核能力选择）；
- seccomp policy 与 `no_new_privs`；
- cgroup v2 CPU、memory、IO、PID 和 freeze/kill 限额；
- 独立 network namespace 或经批准代理的明确 endpoint policy；
- output/stdout/stderr 上限、磁盘额度、wall deadline；
- kill-on-cancel/close 的进程组与完整子/孙进程清理。

`Landlock`/路径检查不得因缺少 `no_new_privs` 让 setuid/file capability
形成 confused deputy。rootless container 不等价于上述最小隔离；如使用
container，仍需映射并验证同一 Action 预算。

## 6. FileTool

支持 list/read/write/search/move/delete/diff/snapshot，仅可见：

- Action 分配的 workspace 或明确批准路径；
- 按 operation 授权的只读/append/write/delete scope；
- 有大小、深度、结果数和 symlink/mount traversal 限额。

解析路径必须覆盖 symlink、`..`、hardlink、mount namespace、file swap/TOCTOU、
特殊文件、device node 与 recursive deletion。Secret、root、设备节点、系统
service account 和全局 cloud credential 默认不可见。

## 7. Command/App/Factory 运行

CommandTool、Process App 和 Factory tool 启动后不能继承 Broker/AI Core 的
ambient capability。删除、提权、安装 system package、driver、credential、
签名、部署、I/O、burn/assemble 分属高风险 capability，默认不存在。

容器/VM/进程的 Receipt 只说明平台执行事实；Factory candidate 仍经 Artifact
验证，物理 workcell 需新的 Action level。进程自述 deployed/safe 不改变状态。

## 8. 网络、模型与存储

- Zenoh native client 经 Communication Adapter，peer 仍须经本地 Broker。
- Model transport 使用受控 outbound policy、Secret broker 和累计用量。
- Working/Episodic/Semantic/Procedural/Affect/Audit/Artifact 各自 API。
- Tool 不得直接访问 SecretStore、device identity key、trust root 或全局 KV。
- 离线模型不可伪装本地智能；固定 App/维护面按自己的依赖继续。

## 9. Sensorimotor 与闭环

Linux 可以运行复杂 estimator/world model，但 I/O adapter 必须输出有界
`ControlObservation`：

```text
sample(timestamp, uncertainty) -> estimate -> prediction
      -> Broker Action -> platform adapter
      -> readback/effect -> prediction_error
```

相机/麦克风/传感器读取是设备能力，不自动允许保存/上传。驱动接口与
readback 必须在 Separate safety domain；模型进程没有 `/dev` 或 GPIO escape。

## 10. 生命周期、取消与恢复

- 启动采用 reservation -> sandbox setup -> exec -> RUNNING。
- Cancel 先关闭新工作，再 terminate 整个进程组/cgroup；超时强杀。
- 强杀只确认进程消失，不确认磁盘、网络或物理副作用。
- Action 超时/崩溃产生 `effect=UNKNOWN` 时先查
  artifact/workcell/readback，不自动重试。
- Broker 重启从持久 Receipt、process liveness 和预算 reservation 对账；僵尸
  cgroup 不释放其权限或额度。
- 平台 kernel/namespace/cgroup 初始化失败返回 `UNAVAILABLE/FAILED`，不降低
  成开发模式后继续宣称 Full。

## 11. 安全与能力边界

- AI Core/Fast/Slow/Affect 都是普通 service，不拥有 root key 或 raw driver。
- 所有 Local Action 使用 Unix socket/IPC 请求，由 kernel identity、peer
  credential 和 Action envelope 交叉验证。
- C/C++ native plugin 若无独立地址空间只可作为 trusted platform code。
- Zenoh peer、Artifact、SDK Tool 无法把路径/argv/text 转换为本地主体。
- Factory/workcell adapter 单独 capability，数字 build 不得直连 `/dev`。
- Audit 写入/密钥/服务控制使用独立 ACL，不可由 workspace 数据覆盖。

## 12. 当前仓库映射

| 平台责任 | 当前机制 | 状态 |
| --- | --- | --- |
| clock/host/diagnostic | `platform/linux/{clock,host_main,zephyr_shim}.c` | 同源与诊断基础 |
| action/task/capability | `framework/common`、execution modules | host 可编译，未装配 service |
| net/model/transport | 已删除：原 `platform/linux/{https_chat,cloud_main}.c`（2026-11-29） | 生产 Model transport 未开始；须走受控 outbound policy 与 Secret broker |
| package/delivery/storage | common framework | 需 Full 多实例/文件后端 |
| safety | framework execution | Linux 输出后端未形成产品 |
| concurrency tests | `platform/linux/tests/` | 机制级，不等于 sandbox acceptance |
| Factory | `factory/forge/` | 数字候选基础，不是工作系统 |

## 13. 负向测试与验收指标

- 路径/symlink/mount/hardlink/TOCTOU/recursive delete escape 拒绝率 100%。
- child/grandchild/breakaway 在 cancel/timeouts 后无存活进程或 cgroup 泄漏。
- seccomp、setuid、file capability、`/proc`/credential/device node escape 全拒绝。
- network/device/secret/model/Factory 默认 none；缺隔离不能降为 development。
- CPU/memory/PID/I/O/output/time 限额在负载下真实触发并产出资源账单。
- Linux 与 Zephyr/Windows 对 Action/Receipt/effect 语义对拍。

## 14. 未决项

1. ARM64/x86 参考发行版、内核、cgroup/Landlock 可用性和服务 manager。
2. app/container/sandbox 工具链、rootless/VM 边界和 CPU 优先级。
3. Broker IPC schema、service identity、审计签名和持久位置。
4. Full 文件/存储/模型/Zenoh 的生产 backend 与 quota。
5. Safety 独立控制器/服务形态与 D12 启停、并发、内存、输出/soak 阈值。

## 15. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| host 合同/基础诊断 | 部分实现 |
| Linux sandbox/File/Command Tool | 未开始 |
| 多 App/Tool 生命周期 | 未开始 |
| Zenoh/model/full storage | 未开始 |
| Factory Full 集成 | 部分数字基础 |
