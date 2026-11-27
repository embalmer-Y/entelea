# LLD：Factory 数字候选与受控制造编排

## 1. 责任、范围与权威

Factory 是 Full profile 上可装载的高权限工具域，负责软件/固件、EDA、CAD、
BOM、仿真、构建、测试、制造说明与证据图。它必须严格区分：

- **数字候选**：源码、固件、Gerber、机械模型、BOM、测试和 provenance；
- **已验证产物**：验证器独立运行并绑定输出 digest 的候选；
- **已授权物理工作**：Action level L4/L5、work permit、安全区域和真停止面。

Factory 能提出和生成候选，不持生产签名根、不决定 stable、不自主部署，也
不得绕过 Action Broker/设备 Safety 直连 workcell。数字成功不代表制造、物理
安全、产品验收或复制已批准。

## 2. 脑式回路

Factory 主要位于慢环：

```text
goal/requirement -> design/planning -> isolated tools
                -> simulation/build/test -> evidence graph
                -> digital candidate -> approval request
                -> optional workcell action
```

快环只发布短、确定性的健康/预算/安全状态，不在真机周期内运行无限 Agent。
Global Working State/attention 可帮助选择工具和恢复阶段，但不能将 candidate
变成 approved；Affect 仅是内部调制信号，不影响签名、permit 或数量上限。

## 3. 组件

| 组件 | 责任 |
| --- | --- |
| JobPlanner | requirement/constraint 到结构化阶段计划 |
| Workspace | 不可共享审批器/私钥的隔离工作区 |
| ProgrammingAdapter | DeepSeek harness 的有限上下文、读取和候选生成 |
| BuildAdapter | 编译器、CMake、Ninja、Zephyr、测试 |
| EDAAdapter | KiCad ERC/DRC/Gerber/drill/BOM |
| CADAdapter | FreeCAD/OpenSCAD export/simulation/diff |
| VerificationRunner | owner 冻结的独立验收器与产物比较 |
| ArtifactGraph | input/product/builder/test/attestation 关系 |
| BudgetGuard | token/CPU/memory/time/output/egress/tool 预算 |
| PromotionProposal | 只形成签名/试用/部署 Action proposal |
| WorkcellBrokerAdapter | L4/L5 work permit，不直接控制 endpoint |

## 4. FactoryJob 类型

```text
FactoryJob
  job_id, parent_goal_id, requester
  target_profile, requirement_digest
  architecture_constraints, safety_constraints
  allowed_tools, tool_versions
  workspace_id, data_class, egress_policy
  budgets: cpu/time/memory/token/output/energy/qty
  output_contract, verification_plan
  approval_level, permit_ref, lineage_parent
  state, cancellation_epoch
```

每个 step：

```text
FactoryStep
  step_id, kind, tool_id/version
  command_spec_digest, input_digests
  output_digests, exit/result
  verifier_id/result, evidence_refs
  resource_usage, start/end, effect, retry_class
```

Job/Step 不携带 owner private key、model credential 或 workcell global token。
模型输出只提供参数候选；Adapter/Verifier 生成真实结构化结果。

## 5. 数字生产状态机

```text
SUBMITTED -> PLANNED -> TOOL_RUNNING -> GENERATED
          -> VERIFYING -> VERIFIED_CANDIDATE
                        -> DELIVERY_PROPOSED
                        -> REJECTED / CANCELLED / FAILED
```

`GENERATED` 不是 VERIFIED；`VERIFIED_CANDIDATE` 不是 PROMOTED/INSTALLED。
只有设备 delivery pipeline 的独立 Receipt 能声明 trial/stable。物理工序另
使用：

```text
PHYSICAL_PROPOSED -> PERMIT_CHECK -> APPROVED_WORK
                  -> RUNNING -> SUCCEEDED/FAILED/CANCELLED/STOPPED
                  -> STOPPED
```

Factory 不能自行跨越两个状态机。
两类状态机的副作用不确定性统一写在 `ActionReceipt.effect`：
`NONE | CONFIRMED | UNKNOWN`；`UNKNOWN` 不是独立 Job/Step 状态。

## 6. 编程引擎与 Workspace

owner 已确认完全弃用 OpenHands，并采用仓库内 DeepSeek harness v1。
当前实现只使用 Python 标准库调用 DeepSeek 官方兼容端点；模型只能读取
`tasks/`、`packer/` 和本次 run 目录，唯一写动作是一次性 `app.wasm` 交付，
没有任意 shell 或宿主文件编辑。Forge 继续负责 Entelea ABI、TSAP/Wasm/Lua
约束、独立预算、产物打包和证据导出。

Workspace 禁止共享验收器目录、stable Artifact、trust root、生产 signer、
workcell config 或仓库外 credential。harness 升级、model/API pin、session/cancel/
recovery 必须版本化；执行成功不是隔离成功，也不自动批准外发。

## 7. 数字工具域

| 域 | 工具接口与产物 |
| --- | --- |
| 软件/固件 | compiler/CMake/Ninja/Zephyr/test、SBOM、binary |
| Wasm/TSAP | app.wasm、manifest、TSAP、package digest |
| EDA | schematic/PCB、ERC/DRC、Gerber、drill、BOM |
| CAD | mechanical model、DFM、mesh/drawing、assembly checks |
| Simulation | scenario、version、inputs、pass/fail、uncertainty |
| Evidence | SLSA/in-toto 候选、CycloneDX SBOM/HBOM/ML-BOM |
| Manufacturing | 只输出 WorkOrder proposal，不调用端点 |

ERC/DRC/build/test 必须由与生成器隔离的 verifier 运行，输出 digest 与
结果绑定；Agent 自述“tests pass”不能替代测试 Receipt。

## 8. Artifact Graph

```text
input requirements
  -> tool/version/command digest
  -> workspace snapshot
  -> output digest
  -> test/verifier result
  -> builder/signer separation
  -> delivery or work permit
```

Node 至少含 kind、digest、target profile、schema、size、parent、toolchain、
license、attestation 和 approval state。Graph mismatch、未知 builder、重名
产物或不完整输入都阻止 candidate 晋升。Provenance 证明来源，不证明产物安全。

## 9. 时序、预算与预测

慢环 Job 是异步且可暂停；每一步有 CPU、memory、time、output、tool、network、
token 和 artifact 上限。预测的预期复杂度/时间/风险只供调度，不缩短验证。

- Fast/attention 不能抢占 safety 或让变更未经验证直接发布。
- 预算耗尽停止新 step，现存 child/tool 按取消策略终止。
- token/cost 失败不得把可能已发出请求标为未发送。
- 预测/仿真误差与真实 DRC/编译/测试结果分开记录。
- 背景 job 不得饿死设备 Safety、Receipt 或本地 fixed App。

## 10. 失败、取消与恢复

- Tool 创建失败：`state=FAILED/effect=NONE`，保留 input/output snapshot。
- Tool timeout 后进程/外发可能已发生：`state=FAILED/effect=UNKNOWN`，
  先 kill/reconcile。
- Build/DRC/ERC/test fail：候选 REJECTED，不可自动修正验收器。
- Partial Artifact/Graph mismatch：不导入 Artifact Store；可删除 workspace
  临时数据但记录 job failure。
- Cancel before command/permit：`state=CANCELLED/effect=NONE`。
- Cancel after write/upload/workcell submit：不承诺回滚；
  `state=CANCELLED/effect=UNKNOWN`。
- Factory crash 只从持久 Job/Step/Artifact status 恢复；无法确认的运行不
  自动重复。
- Workcell 的 `effect=UNKNOWN` 禁止重放非幂等 burn/assembly。

## 11. 安全与能力边界

- Factory Workspace 与 Action Broker/Safety/Identity 实现分离。
- Agent/SDK 不读取生产私钥、签名根、采购 credential、workcell token。
- 文件、命令、网络、model、EDA、CAD 和 physical 都是独立 capability。
- candidate 输出先进入 Artifact/Evidence Store，不能直写 stable/active slot。
- Zenoh peer 可请求/交换产物，但目标设备必须自己验签、审计和 Action。
- affect/attention 不写 verification_plan、approval_level、permit 或 quantity。
- 复制/产线能力不进入默认 allowed_tools。

## 12. 当前仓库机制映射

| LLD 责任 | 当前机制 | 边界 |
| --- | --- | --- |
| DeepSeek programming harness | `factory/forge/packer/run_factory.py` | v1、官方兼容端点、白名单读取/一次性交付；产品隔离待验 |
| TSAP pack/sign | `factory/forge/packer/{tsap_pack,wasm_gen}.py` | 公开测试根，非生产 signer |
| candidate gate | `factory/forge/gate/` | 现有 native/device gate，not product acceptance |
| software artifact | `factory/forge/artifacts/run004/` | 固定候选，非完整 Factory graph |
| device intake | package/delivery/zephyr factory app | 单候选 trial 边界 |
| budgets/tests | `run_factory.py`、`test_run_factory_budget.py` | token/预算基础 |
| EDA/CAD/artifact graph | 尚无 | 需独立工具与 provenance 评审 |
| physical workcell | 尚无 | 未实现、未授权 |

## 13. 负向测试

- harness/Tool 试图读取私钥、外部凭据、验收器、stable artifact 或 workcell token；
- 命令摘要与实际 argv/tool/version/input/output 不一致；
- forge 自报 test pass、DRC pass、signed/deployed/approved；
- Artifact digest mismatch、path substitution、SBOM/HBOM 与产物不一致；
- builder 产物替换 signer/verifier、reproducible build 在受控输入下漂移；
- token/time/output 预算耗尽后进程继续执行；cancel 后子进程/上传存活；
- 数字 candidate 被直接装 stable；Factory job 直接越过 Broker 去物理端点；
- affect/attention/peer 修改 permit、数量、energy 或 approval level。

## 14. 验收指标

- candidate 的每个关键输出都可由 Graph 中的 input/tool/version/result 重建。
- SDK/Agent 访问生产 key、credential、workcell endpoint 的负测通过率 100%。
- build/DRC/ERC/test 接收只来自独立 verifier，Agent 自述结果采用率为 0。
- cancel/timeout/`effect=UNKNOWN` 自动重试非幂等数字/物理动作次数为 0。
- token、CPU、memory、output、egress 和 workspace quota 可实测且达到 hard stop。
- Factory 与 Action Broker 的所有部署/物理入口无旁路。

## 15. 未决项

1. DeepSeek model/API 生产 pin、workspace 隔离、域工具桥、预算/恢复产品矩阵。
2. EDA/CAD 首批工具、版本、headless API 和许可/数据管理。
3. Artifact Graph/Evidence schema、后端、SBOM/HBOM/ML-BOM 签名。
4. reproducibility 定义：允许的时间/host/编译器/并发漂移。
5. signing/deployment separation、独立 verifier 与 owner acceptance UX。
6. L4/L5 permit、数字/物理工单关系、数量/能量/材料/费用上限。

## 16. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 已同步 |
| 软件 candidate Forge | 部分实现 |
| DeepSeek harness/budget wiring | v1 已接入离线闸，真实调用与完整隔离未验收 |
| Artifact Graph/provenance | 未开始 |
| KiCad/FreeCAD adapter | 未开始 |
| digital verifier separation | 未开始 |
| physical workcell adapter | 未实现/未授权 |
