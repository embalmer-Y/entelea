# RF1 迁移复核与整改记录

## 结论与证据边界

独立复核的原始基线是 `84fb440`；RF1 已提交 G1–G4（截至
`f5160ae`），后续 G5/G6、追加反例修复及本文在其上继续修改。
本文所在提交及后续台账记录可用 Git 历史确认；本地构建目录不是源码
版本锚点。RF1 **仍 blocked**：WP2 已把试用确认的权限列表与运行时 natives
授权取交集，并由设备计算候选摘要（F1/F3/F4）；WP3 已实施稳定集准入（D-E）；
WP4a 已实施 D12 日额持久化与墙钟、互斥、持久端口（板级墙钟待 SNTP 接线）。
工厂权限映射与板级试用持久化闸未闭合，不能宣布软件安全闭环或框架/产品验收完成。
R13 保持 pending。

本轮未烧录、操作硬件、调用真实云、安装依赖或推送。历史真机/云
记录只证明当时的源码、配置和测试条件，不自动覆盖本轮修改。
模拟设备的写入记录、驱动返回成功、shadow 和产物构建成功均不证明
物理输出或物理停止时限。迁移状态以
[唯一资产台账](migration-assets.json)为准；这里记录证据，不另设状态源。

## 原审查 20 项反例与整改

下表中的“修复”限定为所述软件反例，不暗示相邻产品合同已完成。
测试文件列出新增或扩充的断言；初始反例还曾在 `84fb440` 上用隔离
探针运行。除特别标明外，表内测试使用 `native_sim` 或离线主机。

| # | 原反例及受影响调用链 | 处理与直接证据 | 范围 |
|---|---|---|---|
| 1 | principal 解绑后复用槽，旧副本或字段不匹配的句柄仍可判权或解绑新主体 | 绑定代数、退役和同步；[R04 测试](../platform/zephyr/tests/r04/src/main.c)测过期、穷尽与消息权限 | 代数只在本次运行有效；C 层完全匹配的伪造仍会通过，见下 |
| 2 | assistant 校验外设描述符后，以别名而非描述符绑定的 safety UID 输出 | （历史）原修复经 assist 测试验证；**该测试与 assistant 已于 2026-11-29 删除，本条目前在树内无验证**，待 Action Broker/AI Core 重新实现时重写负例 | `safety_commit` 本身不检查 principal；安全通道与提交机制仍在 |
| 3 | estop 强停写失败仅停喂 WDT，`clear_fault` 仍能恢复输出 | 升级全局失败并阻止清除；[PWM 测试](../platform/zephyr/tests/safety/src/pwm_real.c)注入强停失败 | 假设备不能证明物理停止 |
| 4 | 时钟回退被夹到旧值后仍被当作可知，另一通道速率门放行 | 以不可知拒绝提交；[safety 测试](../platform/zephyr/tests/safety/src/main.c)覆盖回退与速率基准 | 真实时钟和 ISR 随机交错未穷尽 |
| 5 | KV 满页重启后压实先擦含其他 App 唯一记录的页，数据丢失 | 重启保持活动满页；先读取并确认活动页拥有全部待保留记录，否则拒绝擦除；[store 测试](../platform/zephyr/tests/store/src/main.c)覆盖满页、唯一目标页和故障 | 非安全布局返回 `E_STATE`；维护恢复尚未定义 |
| 6 | KV/Audit 撕裂、损坏或读失败被解释成有效记录/空状态 | 新记录加 CRC、独立提交标记和回读；故障显式传播；[store 测试](../platform/zephyr/tests/store/src/main.c)注入逐阶段写失败、读失败和受保护位翻转 | CRC 非防篡改；旧记录仍可读但无法证明完整性，真断电未测 |
| 7 | Wasm 二次装载在返回 `E_BUSY` 前卸载活模块；验证/读 I/O 被误报为签名/范围错误 | 空闲检查先于修改共享模块，保留底层错误；[Wasm 测试](../platform/zephyr/tests/wasm/src/main.c)再次调用活实例及注入 I/O | 使用固定 WAMR，非其他运行时证明 |
| 8 | Wasm 调用者可替换实例 principal；宽返回类型有单槽缓冲越界风险 | 装载时绑定主体并检查导出 ABI；[Wasm 测试](../platform/zephyr/tests/wasm/src/main.c)测换主体和参数/返回类型 | 试用确认权限已与运行时 natives 授权取交集（WP2）；稳定集准入见下。 |
| 9 | 待确认包可执行；展示字段与确认、装载无关联；诊断自确认冒充用户 | 候选槽在装载/调用时核对状态和摘要，确认核对字段与纪元；[Wasm 测试](../platform/zephyr/tests/wasm/src/main.c)、[试用测试](../platform/zephyr/tests/delivery/src/main.c)覆盖待确认、改字节、过期确认和恢复 | **部分修复**：摘要由设备计算、授权与步数已绑定（WP2）；非候选槽及 `trial_end` 后的稳定集准入（D-E）未实施，纯计算仍可执行但无 natives 权限；串行存储假设下的并发改槽未证明。API 不验证真实用户身份/交互，诊断自动确认不是用户验收 |
| 10 | Forge 组装的 `spin(N)` 在 `N>=1` 死循环，SDK 工厂隔离/预算不符合承诺 | 独立 Forge 工作区修正生成循环并用真实 Wasm 执行、限额负测；当前 WAMR 回归覆盖指令配额 | **部分修复**：该工作区非 Git 仓库、无独立提交锚点；产品隔离、外发限制和 SDK 精确 token 硬上限未证明；SDK 直产替换为确定性组装的方向仍需确认 |
| 11 | 每次模型请求仅计一次却可多次传输；未知 I/O 自动重试；云诊断绕过门；时间窗/冷却失效；HTTPS 等待读取无总预算 | 每次尝试单独过门，仅 `E_NOT_SENT` 自动重试；云诊断接入模型门；修复时间回退、零时刻、冷却及读写共享预算；[D12](../platform/zephyr/tests/guard/src/main.c)；原 assist 测试与 HTTPS 传输已于 2026-11-29 删除，其中“重试逐次过门”目前在树内只由 guard 测试间接覆盖，模型传输侧的验证待 AI Core 重新实现 | 同步 DNS、连接及 TLS 后端内部仍可能阻塞，不能称端到端硬截止；200 次/日已由 WP4a 实现（持久预留，见下） |
| 12 | 复位风暴第 3 次未停，retained RAM 失败被忽略；业务镜像用弱桩或忽略 SAFE-HALT | 更正阈值、故障保守处理，并将保护装入对应镜像；[bootguard 测试](../platform/zephyr/tests/guard/src/bootguard.c)注入读写/复位原因故障 | 连续异常复位不是“一小时内三次”；当前源码的物理复位与 retained RAM 未在真机验证 |
| 13 | WAMR `register_natives` 返回 `false` 仍报告成功 | 按 bool 检查；[Wasm 测试](../platform/zephyr/tests/wasm/src/main.c)注入注册失败 | 生产与测试初始化路径应保持一致 |
| 14 | 带 deadline 的任务在启动前时钟失败仍进入 RUNNING | （历史）原修复经 R04 测试验证；**任务状态机与该测试已于 2026-11-29 删除**，规则本身仍是 Action Broker 的合同（时钟不可知时拒绝受理/开始），待其实现时重写负例 | 已运行任务的实际效果不因取消而撤回 |
| 15 | 网络队列 256 字节帧经 `uint8_t` 长度回调截成零 | （历史）原修复经 net 测试验证；**网络队列与该测试已于 2026-11-29 删除**，Communication 重新实现时须保持“长度字段不窄于帧上限” | 公开 C 回调签名/ABI 改变，调用方需重编译；sink 无回执，不证明远端送达 |
| 16 | 媒体采集中重绑覆盖旧后端，旧采集无法停止 | 采集中拒绝重绑；[media 测试](../platform/zephyr/tests/media/src/main.c)验证旧后端仍可停止 | 真实媒体后端未实现/验证 |
| 17 | 墓碑仅按时间戳过滤，删除后相同时间戳的新写入被吞 | 加写入顺序；[memory 测试](../platform/zephyr/tests/memory/src/main.c)覆盖新旧顺序 | 经历链仍仅在 RAM，不具断电恢复 |
| 18 | affect 中位初值仅测试重置后生效，生产冷启动为零 | 生产静态初值与合同一致；[非测试构建用例](../platform/zephyr/tests/affect/src/cold_start.c)覆盖冷启动 | 非长期体验验收 |
| 19 | Lua 合同 CBOR 字节长度/转义错误并触发严格编译警告 | 修正编码；[pkg 测试](../platform/zephyr/tests/pkg/src/main.c)对拍字节和错误参数 | 预算桩之外已有真实解释器的可行性实验，已在 native_sim 与 ESP32-P4 真板上通过（见下文 Lua 记录）；正式 Lua VM 也尚未交付 |
| 20 | 入口、台账和总结与实现不符；将 RAM 经历、affect reference、配额和 D12 阈值过度报告 | 更新入口、合同、台账与本复核；新增明确的默认 Wasm 配额入口；[Wasm 测试](../platform/zephyr/tests/wasm/src/main.c)覆盖默认与显式限制 | 旧入口 `timeout_ms=0` 不自动变为默认值；历史批次 `done` 不等于现状通过 |

### 本轮追加反例

- **权限重绑与 ISR 载荷**：解绑/绑定与判权竞争曾允许新旧主体混淆；
  ISR 拒绝事件曾借用栈载荷。增加代数同步和小载荷复制，R04 及 Linux
  两条确定性交错测试通过；多核和交错穷尽未证明。
- **原生主体边界**：生产配置、Linux 同源 `perm.c` 的新进程中绑定
  app 42，实际字段为 `(slot=1, gen=1, app_id=42)`；同地址空间直接
  构造这三个值后 `gpio:read:0` 裁决返回 `ENTELEA_OK`。既有负测只覆盖
  不匹配或过期字段，不能证明不可伪造。此探针不是 Wasm 越权证明；
  同地址空间原生调用必须可信，若要承载不可信原生代码，需另定隔离/
  句柄合同，不能依赖字段保密。仓库可选复现：
  `sh platform/linux/tests/run-principal-concurrency.sh <output-dir> native-guess`，
  当前退出 1；该构建含测试钩子但此探针不使用钩子，另用无
  `ENTELEA_TEST` 编译的同源代码得到同样结果。即使以后单个猜测被拒，
  也不能仅据此宣称完整隔离。
- **KV 冲突**：两页同序号有效记录内容不同时不得猜测赢家；独一目标页
  记录不能在压实前被擦。修复前反例失败，store 的 RAM 和模拟 flash
  变体验证修复。介质擦写寿命与真实断电未测。
- **试用持久状态**：未恢复即装载、损坏/缺失/不一致副本曾放开或恢复
  旧状态。首次操作先恢复，两副本必须完整且一致，否则
  `TIMEOUT + UNKNOWN`，两槽受限；中断镜像写入、读错和活候选不被覆盖
  均有测试。落盘仍由装配层显式调用，不是自动持久化承诺。
- **消息名称越界**：非终止名称跨固定字段读入相邻项可能被误授权；
  保留跨项反例布局，校验字段内终止符与长度，R04 12/12。
- **WDT 快照交错**：巡检先取 `now`，ISR 随后更新为更晚的 `last_feed`，
  无符号差值下溢曾误判超时。修复前 core 9/10，实际 `irq_offload`
  注入用例失败；修复后先快照 feed、再取时，快照改变则本轮跳过，
  core 11/11，并覆盖 32 位回绕。仅证明单核确定性交错；halt 时已在飞
  的喂狗调用可能完成，多核竞争未验证。
- **试用纪元耗尽**：构造持久 `UINT32_MAX` 后重推同一候选，旧 epoch 1
  确认曾复活；修复前 delivery 19/20，修复后返回 `E_RANGE` 且不替换
  候选，delivery 20/20。耗尽后的维护策略未定义。

## 权限反例（WP2 后）

原真实 WAMR→native 探针（`TEST_TRIAL_PERMISSION_GAP`：确认权限为 0 时宿主
仍可读 GPIO 授权）已转为默认 wasm 用例
`test_f1_native_grant_is_confirmed_intersect_host`，另有 A1、步数封顶与逐次
授权用例。修复前该探针为 17 项中 16 通过、1 失败；修复后 wasm 套件 25/25
通过，可选 CMake 选项已删除。该结果只证明软件授权路径，不证明真实 GPIO 被访问。

仍未覆盖：签名 manifest 不含权限与步数（D-D 首期不入签，由用户确认与持久
记录约束）；稳定集准入已由 WP3 实施（见下节）；工厂位图到权限列表的映射
（owner 待定）。

### WP2 验证记录（试用授权绑定）

- native_sim（退出码 0）：delivery 22/22、wasm 25/25、r13 2/2、pkg 9/9、r04 12/12。
- 主机：`cmake -S . -B build/rf1-host` 配置与构建，`ctest` 6/6（含 governance_tests、architecture、migration_sources、dependency_manifest）。
- 板级交叉编译（未烧录）：`hw_factory_intake`、`hw_flash_persist` 通过链接；`check_board_ram.py` 为 449,008 与 98,036 字节，红线 552,960。
- 修复前证据：F1 由历史探针 16/17 失败（上节）。F3、F4 及授权路径的修复前可执行对拍未做，因为接口已变更、旧测试不能在新接口上编译；这些修复目前依据代码审阅与 fail-closed 推理，并由修复后的用例覆盖。
- VS Code CMake Tools 入口（WP1）已恢复：选择 kit `GCC 15.2.0 x86_64-linux-gnu` 后，`Build_CMakeTools` 配置并构建通过，`RunCtest_CMakeTools` 6/6 通过（此前扩展报 `no kit selected`）。
- 未测：并发改槽与多核；真实 GPIO 物理效果；真板包加载与试用持久化（`hw_flash_persist` 的试用闸已按决定移出，SRAM 预算下另行规划）。

### WP3 验证记录（稳定集准入，D-E）

- 修复前证据：新增回归断言“晋升须持久结束试用”在首版实现上失败（delivery 22/23
  通过，1 失败：`entelea_trial_state()` 不等于 NONE）。首版只在内存中结束试用，
  未持久化，重启后试用恢复为 ACTIVE，撤销稳定记录对同槽试用无效。修复后该断言通过。
- 修复后（native_sim，退出码 0，双副本 v4 修订）：delivery 24/24（含
  `test_stable_record_corruption_fails_closed`，覆盖单副本损坏、双副本皆损、版本与长度不符）、
  wasm 26/26（含 `test_stable_record_grants_natives_only_for_its_bytes`）、store 33/33、
  r13 2/2、pkg 9/9、r04 12/12。
- 主机：`RunCtest_CMakeTools` 6/6；`check_migration.py --sources` PASS（800 项，117 资产）；
  `unittest discover` 通过；`git diff --check` 无输出。
- 板级（修订后）：`hw_factory_intake` 与 `hw_flash_persist`（esp32p4c5_core_board/esp32p4/hpcore）
  交叉编译通过（未烧录）；静态 SRAM 449,264 / 98,036 字节，红线 552,960（`check_board_ram.py`）。
  meta 缓冲随记录上限增大带来的栈增量未单独测量。
- owner 裁决与实现：①owner 要求双副本 meta（首版误用 KV，已改）：稳定项置于同一 meta
  记录的 v4 稳定区，记录上限 256→448，副本步长与物理布局不变；②计划 D-E 原文“非候选槽默认拒绝”与
  A1 冲突，owner 已确认 `pure_compute_allowed`，故纯计算可执行，仅 natives 需授权。
- 未测：多线程并发晋升与撤销；真实断电注入（当前仅以 `entelea_trial_test_reset` 模拟重启）；
  写入后回读失败的真机复现。残余窗口见[交付合同](../framework/services/delivery/contract.md)“稳定集准入”。

### WP4a 验证记录（D12 日额与平台端口）

- 修复前证据：`calls_total` 仅为自启动计数，`GUARD_CALLS_LIFETIME_MAX` 是每启动上限，
  重启即清零，既无每日 200 上限，也无互斥。新接口下无法编译旧行为对拍，此项以代码审阅为证。
  另：`build/rf1-d12` 残留陈旧 CMake 缓存，导致 `guardretained` 未定义（源码无误）；清洁重配后
  构建通过。此前 14/14 的运行结果来自旧二进制，已作废。
- 实现：`framework/services/config/guard.c`、`framework/include/entelea/guard.h` 按 UTC 日界计
  日额 200；持久记录 12 字节（magic `D12G`、version 1、flags 0、reserved u16、utc_day u32），
  存于 KV 保留键 `0x44313247`；预留步长 K=10，计数达到预留值时先写入 `min(预留+K, 200)`
  再放行；重启后计数取持久预留值（偏保守）；墙钟未知、读失败、记录损坏、写失败均 `E_STATE`；
  日期回退取较晚日、不放宽；入口经互斥端口，未绑定即拒绝，ISR 由锁端口拒绝。
- 平台端口：Zephyr `platform/zephyr/guard_ports.{h,c}`（k_mutex；墙钟在 SNTP 接线前恒未同步）、
  `platform/zephyr/guard_store.c`（KV 适配，仅 `hw_cloud_chat` 链接 `kv.c`）；`boot_steps.c` 绑定，
  持久端口缺席不阻止启动并输出 printk 提示 fail-closed；14 个 boot_steps 目标加入 `guard_ports.c`。
  Linux 宿主 `platform/linux/guard_ports.{h,c}`（pthread、CLOCK_REALTIME、进程内存持久，进程退出后
  不保留）；`cloud_main.c` 绑定；`build-support/build-f2-cloud.sh` 编入。
- 删除：每启动累计上限 `GUARD_CALLS_LIFETIME_MAX`。`entelea_guard_model_calls()` 仅为自启动观测值。
- 测试：`platform/zephyr/tests/guard` 新增 9 个用例（未绑锁、墙钟未知、读失败、损坏记录、写失败、
  掉电重启不重置、每日写入 20 次、墙钟回退不放宽、多线程并发）；`assist`、`wasm` 改用绑定替身与
  真实互斥端口；`platform/linux/tests/guard_concurrency.c` 登记为 CTest `guard_runtime_host`。
- 验证（真实命令与退出码）：
  - native_sim `guard`：清洁重配构建退出码 0；运行 33/33（framework_guard 23 + bootguard 10），退出码 0。
  - native_sim `assist` 12/12、`wasm` 26/26、`core` 11/11、`r04` 12/12、`store` 33/33、`net` 6/6、
    `safety` 7/7、`wdt_start` 5/5、`wdt_hardware` 1/1；构建与运行退出码均为 0，计数与 WP2/WP3 基线一致。
  - 主机 `RunCtest_CMakeTools` 7/7（新增 `guard_runtime_host`）。
  - Linux 云诊断 `sh build-support/build-f2-cloud.sh`：退出码 0（仅编译链接，未运行云程序）。
  - 板级交叉编译（`esp32p4c5_core_board/esp32p4/hpcore`，未烧录）：`minimal` 91,124、
    `hw_wifi_netmon` 280,120、`hw_factory_intake` 449,268、`hw_flash_persist` 98,040、
    `hw_cloud_chat` 481,648 字节；红线 552,960；`check_board_ram.py` 全部 PASS，且与 `size -A`
    输出段求和逐镜像一致（见[资源预算表](board-osptek-p4c5-resource-budget.md#rf1-静态红线复核)）。
- 未测与边界：
  1. 板级墙钟未接 SNTP（owner 已确认留待板级授权批次）：墙钟恒未知，云模型调用 fail-closed，
     `hw_cloud_chat` 等演示不可用。
  2. 掉电由 `reboot()` 与宿主重绑模拟，未在真板注入掉电；KV 磨损按每日约 20 次预留写入估算，
     未以真实 flash 寿命验证。
  3. KV 处于需维护状态（压实返回 `E_STATE`）时 D12 拒绝模型调用；维护恢复策略未定义。
  4. 宿主诊断面的持久为进程内存；产品闸以板级为准。
  5. 未来日期的持久记录会按该日计数（不放宽），时钟异常后额度可能冻结到该日；清理策略未实现。
  6. “连续 3 次异常复位”仍不等于“一小时 3 次”窗口，未实现。
  7. ISR 拒绝由锁端口代码保证，未做中断注入测试；并发仅在主机与 native_sim 线程中验证，未在真板多核验证。
  8. 名称已改为 `guard`（WP4b，提交 30954d1）；改名后的复验见下节“WP4b 改名验证记录”。

### 依赖布局与 Forge 并入验证记录（2026-11-12）

- 决策：所有者表单确认受管检出位于 `.deps/`（Zephyr 经 `west init -l` 绑定固定提交 41d10b5，
  模块经 `west update` 按 west.yml 拉取，修订与 `dependencies.json` 逐项一致）；SDK 迁入
  `.deps/zephyr-sdk-1.0.1` 并以 `ZEPHYR_SDK_INSTALL_DIR` 选择；esp-hosted-mcu 复制入 `.deps/`；
  Forge 并入 `factory/forge/`（推翻 D-M 与 D1 的两仓库约定）；当时 OpenHands
  环境迁入 `/home/emb/project/envs/openhands`，这是历史验证事实，不是现行
  依赖；该环境/锁已于 2026-11-27 从现行工程退出。legacy 保持冻结原位。
- 缺陷复现与修复：west 位于构建解释器时，Zephyr 继承整个工作区模块集，`build_zephyr.py`
  preflight 报 `Effective module set differs from the verified set`（gate nsim 首次运行失败）。
  修复：west 移出 `.venv`（单独位于 `/home/emb/project/envs/west`，v1.5.0）；`build_zephyr.py`
  新增守卫，`--python` 可导入 west 即拒绝。负测：`--python /home/emb/project/envs/west/bin/python --dry-run`
  退出码 1，未创建构建目录。
- 验证（真实命令与退出码）：
  - 主机 `RunCtest_CMakeTools` 7/7；`python3 -m unittest discover -s tools/tests -v` 退出码 0。
  - `RUN=run004 factory/forge/gate/gate_run.sh nsim`：product、dev、pending 重启三段 `ALL PASS`，退出码 0。
  - Forge 当时的 OpenHands 离线预算单测为 16/16 OK；该结果只保留为历史证据。
  - native_sim 构建与运行退出码均为 0，无 `FAIL -` 行，套件均报告 `succeeded`：wasm、guard、delivery、
    store、r13、pkg、r04、assist、core、media、affect、memory、net、safety、wdt_start、wdt_hardware。
  - 板级交叉编译（`esp32p4c5_core_board/esp32p4/hpcore`，未烧录）：`hw_factory_intake` 退出码 0，
    RAM 449,268；`hw_flash_persist` 退出码 0，RAM 98,040；红线 552,960，`check_board_ram.py` PASS。
  - Linux 云诊断 `build-support/build-f2-cloud.sh` 退出码 0（仅编译，未运行）。
  - `python3 tools/check_migration.py --sources`：PASS，800 项，117 资产。
  - 模块与补丁：`check_dependencies.py --dependency zephyr --checkout .deps/zephyrproject/zephyr` PASS；
    `--dependency wamr --checkout .deps/wamr` PASS；esp-hosted-mcu HEAD `2e3f6c8`；SDK `sdk_version` 1.0.1，GCC 14.3.0。
  - 当时 OpenHands 环境版本集合已逐行核验（已退役）；
    当前 Forge 依赖改为仓库内 DeepSeek harness + `pynacl`。
- 证据迁出（2026-11-12）：仓库内日志与笔记迁入 `docs/evidence/`（路径与原 `build/` 子目录同名）；
  仓库外二进制与备份位于 `/home/emb/project/backups/`，逐个 `cmp` 核对一致：
  `hw-gate/p4-full-16m.bin` sha256 `c00800dbc24a43c7876c428bf246cd1da3b56cb47b82c4594c81d996cb33b0d6`；
  `hw-gate/legacy-app-0x2000.bin` `faff1a461f7c211f2a47ebe14081090301366c2689f0f32bcce4d36725d652ad`；
  `r02-hwgate/zephyr/zephyr.bin` `b4221a5e54f7153542c3bc90bd0d26cd1272ae60636d7306354904dc56c9fe1e`；
  `r14-tf-final/zephyr/zephyr.bin` `269ee7e25570afcf115fd4941aafb92813d4be1b5c491d21327427fc79b3ae51`；
  `r15-cloud/zephyr/zephyr.bin` `d12b32456ac2db926a03e5a1a4eea468c48db1fbab5e56410d407caac36cd9b0`。
  `build/` 中其余内容均为可再生构建树，删除不影响证据。
- 证据归档（2026-11-29，owner 决定）：`docs/evidence/` 下 25 个历史运行日志全部迁出主树——
  仓库只保留结果，不再跟踪原始串口/闸门日志。归档位置
  `/home/emb/project/entelea-archive/evidence/`（仓库外，保留原相对路径；
  `MANIFEST.sha256` 逐文件列出哈希；迁出前已与提交逐一 `cmp` 一致）。
  其中 4 个不再保留为独立证据：`boot4-quiet-8s.log`（0 字节，当时未捕获到输出）、
  `boot3-reset-{1,2,3}.log`（与 `boot2-first-run.log` 字节相同的重复副本）；
  归档中仍保留全部 25 个文件以便回溯。提交 `371c349` 及更早的 Git 历史也可用
  `git show 371c349:docs/evidence/<path>` 读取。各次运行证明的内容以本记录的
  结论为准；`r14-evidence/tf-v3-nc-pins-INITFAIL.log` 是负结果，归档未剔除。
- 诊断入口精简（2026-11-29，owner 决定）：删除 `platform/linux/tests/` 下三个无调用方的
  运行脚本 `run-cloud-diagnostic.sh`、`run-netmon-concurrency.sh`、`run-p4c2.sh`。
  它们是上面“离线主机”三条结论的运行入口，RF1 结论不变；被编译的 `.c` 本批不动，
  随所属批次处理（`cloud_diagnostic.c`→Linux 云诊断，`p4c2.c`→板级云/Wi-Fi 诊断，
  `netmon_concurrency.c`→通信模块，保留）。删除前复跑：`netmon-concurrency` PASS、
  `p4c2`（ASan/UBSan）PASS；`cloud-diagnostic` 需 mbedtls/PSA 源码树，本次未复跑。
  不经脚本重建 `netmon` 并发测试（仓库根目录）：
  `cc -D_POSIX_C_SOURCE=200809L -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -pthread -Iplatform/linux/zephyr_inc -Iplatform/linux -Iframework/include framework/services/net/netmon.c platform/linux/tests/netmon_concurrency.c -Wl,--gc-sections -o /tmp/netmon-concurrency && /tmp/netmon-concurrency`。
- 旧云/Wi-Fi 工具删除（2026-11-29，owner 决定）：删除四个无调用方的工具——
  `tools/model_smoke.py`（R08 BigModel 冒烟，凭据格式与现行 DeepSeek Forge 不兼容；
  仓库内现无模型真调用冒烟入口）、`build-support/build-f2-cloud.sh`（仅用于编译
  Linux 云诊断 `cloud_main.c`；上文三处“仅编译链接，退出码 0”是历史事实，
  其 mbedtls/PSA pin 校验与库构建流程是否保留为通用片段随 Linux 云诊断批次再定）、
  `factory/forge/gate/cloud_inject_board.py` 与 `wifi_inject.py`（向串口注入明文
  Wi-Fi/API 凭据以驱动 `hw_cloud_chat`、`hw_wifi_netmon`，不在 `gate_run.sh`
  调用链内；`P4C1`/`P4C2` 注入格式随板级凭据解析一并废弃，新架构凭据走
  SecretBroker/Zenoh 配对）。本批未触碰板子；被驱动的两个板级 app 与
  `cloud_main.c` 留待各自批次处理。
- Linux 云诊断删除（2026-11-29，owner 决定）：删除 `platform/linux/cloud_main.c`、
  `platform/linux/https_chat.c`、`platform/linux/https_chat.h` 和
  `platform/linux/tests/cloud_diagnostic.c`。它们的调用方（`build-f2-cloud.sh`、
  `run-cloud-diagnostic.sh`）已在前两批删除，删除时仓库内无任何目标编译它们。
  上文“Linux 云诊断 6 项通过”“HTTPS 各 46 种故障模式”是历史结论，被测的 Linux
  侧代码已不在树中。共享头 `platform/{https_http,https_json,https_time,secure_zero}.h`
  本批保留——仍被 `platform/zephyr/https_chat.c` 与两个板级 app 使用，随板级云/Wi-Fi
  批次处理；其中积累的 HTTPS 故障模式清单应转为新 Model transport 的测试用例，
  不随文件丢弃。`source-policy.json` 已摘除三个对应条目，Linux LLD 映射同步。
  Zephyr 侧 `https_chat.{c,h}` 与 `hw_cloud_chat/CMakeLists.txt` 里“与
  `platform/linux/https_chat` 同合同”的注释随该批改写。
- 板级云/Wi-Fi 诊断删除（2026-11-29，owner 决定）：删除 11 个文件——
  `platform/zephyr/apps/hw_cloud_chat/`（5 个）、`platform/zephyr/apps/hw_wifi_netmon/`
  （4 个）、`platform/zephyr/wifi_credentials.h`、`platform/linux/tests/p4c2.c`。
  两个 app 是旧云端伴侣与网络闸的板级装配面：凭据经串口明文注入（P4C1/P4C2），
  新架构的设备凭据走 SecretBroker/Zenoh 配对，设备间通信走 Zenoh，均不再需要。
  它们此前是 `platform/zephyr/https_chat.c` 的唯一编译方。
  **保留并标为待重构（6 个）**：`platform/https_json.h`、`platform/https_time.h`、
  `platform/zephyr/https_chat.{c,h}`、`platform/zephyr/ca_roots.{c,decl.h}`。
  保留理由：新架构的 Model transport 走 DeepSeek Chat Completions（HTTPS+JSON），
  而 Zephyr 自带的 `lib/utils/json.c` 词法器不校验字符串内 UTF-8、未转义控制字符
  与 `\u` 代理项配对，`https_json.h` 会拒绝这三类（模型输出是不可信输入）。
  `https_chat.c` 保留作新传输层的起点。**这 6 个文件当前没有任何目标编译**，
  文件头已加 `REFACTOR PENDING` 标注并列出待办（可插拔 transport、改用 Zephyr
  `http_client`、信任根来源与轮换、独立测试）。`platform/https_http.h` 不在本批
  清单内，仅因 `https_chat.c` 仍 include 它而保留，随该重构删除（Zephyr 自带的
  nodejs `http-parser` 移植覆盖其全部能力）。
  二次确认记录：首批建议曾把三个 `platform/https_*.h` 一并列为删除；owner 指出
  HTTP 文件与云端模型调用有关，复核后更正。
  配套：`source-policy.json` 摘除 3 个条目；`build-support/README.md` 烧录前擦除
  适用镜像由 5 个改为 3 个；`boot_steps.h`、`apps/minimal/prj.conf` 注释、网络
  合同三条 app 行为条款、通信与 Zephyr LLD、资源预算表同步（测量数字保留为历史）。
  上文 P17/P21 引用的 `platform/zephyr/apps/hw_cloud_chat/main.c` 行号指向已删文件，
  结论本身不变（当时产品镜像没有设备身份密钥、没有板端推理）。
  `tf_probe`（板级 dts 注释的 SDMMC 引脚对拍验证工具）与 `platform/secure_zero.h`
  按同日决定保留。
- 观察者移动（2026-11-29）：`platform/zephyr/wifi_observer.h` →
  `platform/linux/net_observer.h`（纯移动，`entelea_wifi_*` 标识符未改）。它在两个
  板级 app 删除后只剩 `platform/linux/tests/netmon_concurrency.c` 一个使用方，
  而 `netmon_concurrency.c` 按决定保留，故移到该使用方旁边。主机侧的 `k_spinlock`
  由 `platform/linux/zephyr_shim.h` 提供，与移动前相同。上面 netmon 并发测试的
  重建命令已去掉不再需要的 `-Iplatform/zephyr`，两种形式均复跑通过。
- assistant/model/context 审查（2026-11-29，owner 决定）：这一批**没有删除**。
  与前几批的旧云端诊断不同，它们是框架核心机制，有测试与台账验证记录。
  - `framework/include/entelea/context.h`：与 AI 无关，只定义主体前向声明
    `entelea_principal_t` 与来源标签 `entelea_source_t`，被 action/app/assistant/
    memory/principal 及整个执行层使用；台账为 R01 `N-CONTRACT`（已迁移、已验证）。
    本批不动；后续可改名移到 `framework/common/`（纯移动，单独提交）。
  - `framework/services/assistant/model.c`、`framework/include/entelea/model.h`：
    保留不改。它已是可插拔传输层（`entelea_model_transport_t` 注入，框架不含
    网络栈），并已实现每次传输尝试过 D12 守卫、仅 `E_NOT_SENT` 重试、用量饱和
    累加——即 AI Core LLD 的 `ModelAdapter` 形状；C 组保留的
    `platform/zephyr/https_chat.c` 重构后即插入此处。`assist` 测试有专项用例覆盖。
  - `framework/services/assistant/assistant.c`、`framework/include/entelea/
    assistant.h`：保留并标为待重构（文件头已加 `REFACTOR PENDING`）。它是 R08
    的最小辅助智能闭环，`assist` 测试 12 个用例和多条 RF1 安全反例修复以它为
    证据；台账为 `N-CONTEXT`/`N-DELIBERATION`（已迁移、已验证）。它尚不是 AI Core
    （无快慢环、CognitiveFrame、计划与状态 revision），重构方向是**扩展为 L1 Fast
    Loop**，不重写；模型仅为建议者、模型输入不能构造主体/来源/能力、动作必须过
    权限闸与保护层、云不可用只停智能不停独立 App——这四条不变量必须在重构后保持。
- net/memory/affect/media 审查（2026-11-29，owner 决定）：
  - **media 删除**：`framework/services/media/{media.c,contract.md}`、
    `framework/include/entelea/media.h`、`platform/zephyr/tests/media/`（3 个）。
    它只有假后端，从未接入真硬件，按“可选媒体”设计；台账 `A-AV` 为
    `in_progress`、验证 `not_run`。owner 决定 **Sensorimotor 重写、不复用旧媒体
    接口**。配套：`tests/r13` 去掉 media 的 include/reset/源文件（它在该测试里
    只有这两行，没有专项断言）；`source-policy.json` 摘除 2 个条目；HLD 源码
    映射表、服务表、Sensorimotor LLD 进度表、wiki、规划 R09 节同步；
    `A-AV` 状态改为 `deferred` 并清空 `target_paths`，旧 `av.c` 源项仍为
    `pending_review`（参考，待 Sensorimotor 外感受输入合同冻结后再定迁入方式）。
    现树内目前没有任何图像/音频/显示的采集面。
  - **queue.c 下沉到 common 并待重构**（见下一提交）：它是两个有界环
    （`pubq` 发布环、`avq` 帧环），只依赖 `result.h` 与标准库，是纯机制，
    应属 common 层而非 net 服务。待重构原因：sink 是 `void` 回调，没有传输结果，
    不保证至少送达一次——适合承载数据，不适合承载需要回执的控制消息。
  - `netmon`（依赖状态机）与 `affect`（有界调制原型）保留不改；
    `memory`（RAM 有界链）保留待重构，方向是分层记忆与持久化，
    “写入需同意”“删除用墓碑且派生面不复活”两条语义必须保持。
- **按目标架构清理（2026-11-29，owner 原则）**：owner 明确——只保留未来架构里有同名同职责
  模块的代码；不因“将来也许用得上”而保留；名字相同但结构不同的也删除重写，
  以免后续开发被现有结构带偏。据此推翻此前几批“保留待重构”的结论，分两次提交：
  - **删除旧 HTTPS 传输与解析（提交 `e9e9b24`，8 个文件）**：`platform/{https_http,https_json,
    https_time,secure_zero}.h`、`platform/zephyr/https_chat.{c,h}`、`ca_roots.{c,decl.h}`。
    `https_json.h` 对非法 UTF-8/未转义控制字符/孤立代理项的拒绝是**对新 Model transport 的
    要求**，不是保留这份文件的理由；信任根固定编译进镜像的问题随该工作处理。
  - **删除 queue / netmon / assistant / model / task / desc / resource（提交见下，30 个文件）**：
    `framework/common/queue.c` 与 `entelea/queue.h`（上周才由 net 下沉到 common，一并删除）、
    `framework/services/net/`（含 `entelea/netmon.h`）、`framework/services/assistant/`
    （含 `entelea/{assistant,model}.h`）、`framework/execution/task/`（含 `task.h`）、
    `execution/capability/desc.c` 与 `capability.h`、`execution/resource/`（含 `resource.h`），
    以及测试 `tests/{assist,r04,net}/`、`platform/linux/tests/{netmon_concurrency,
    principal_concurrency}.c`、`run-principal-concurrency.sh`、`platform/linux/net_observer.h`。
    依据：`task.c` 与 `common/action.c` 是同一状态机的两份实现；`principal.h` 是写死的
    10×6 位图加 4 个主体槽，无法表达目标架构的身份与能力；`resource` 只做电流预算；
    `assistant` 的目标位置是 `ai_core/`；目标目录的 `common/` 下没有队列。
  - **保留并说明理由（非“将来会用到”）**：`execution/safety/`（目标目录有同名模块、
    唯一受保护输出路径、四个产品镜像链接、有真机与仿真记录）、`runtime/supervision/`
    （HLD 明确保留）、`common/{time,action,cbor,sha256}.c`。
  - **`perm.c` + `principal.h` 暂留，标为待替换、不得扩展**：`delivery.c` 与 `wasm_host.c`
    的试用授权仍调用 `entelea_perm_check`/`entelea_perm_parse_list`，`hw_factory_intake`
    是唯一链接它的产品镜像。现在删除会使产品镜像失去全部 App 权限检查（WP2 的基础），
    因此保留到 `control/` 的身份与能力模型落地、产品路径换接之后。
  - **证据影响（如实）**：随测试删除，反例 #2（别名绑定的 safety UID）、#11 的模型传输侧
    （重试逐次过门）、#14（时钟不可知拒绝启动）、#15（帧长度字段宽度）目前在树内没有验证；
    上表已逐条标注。其中 #2、#11 测的是**保留下来的** safety/guard 行为，新模块实现时
    必须重写这些负例。
  - **台账**：`N-CAPABILITY`、`N-RESOURCE`、`N-TASK`、`N-DEPENDENCY`、`N-CONTEXT`、
    `N-DELIBERATION` 六个新实现资产改为 `deferred` 并清空目标路径，约束里写明目标位置；
    旧树 `net/{cmd,lease,linkmon}.c`、`periph/desc.c`、`power/{budget,slots}.c` 六个源项
    的迁移目标全部消失，退回 `pending_review`；`hal/perm.c` 源项的迁移目标去掉已删的
    R04 测试，`perm.c`/`principal.h` 仍在。
  - **现状**：仓库内目前没有 Action Broker、任务、资源配额、能力目录、设备间通信、
    依赖状态、认知/模型调用、HTTPS 传输、有界队列、媒体采集。`tests/r13` 去掉了对应的
    代表性断言。
- 未测与边界：
  1. `build-support/build-c5-firmware.sh` 未运行（它会对 IDF 副本执行 patch-idf，并覆盖产物与 sha256）；
     仅路径已改，需授权后再执行。
  2. 旧副本 `/home/emb/project/deps/esp-hosted-mcu` 与 `deps/.eh-comp` 已于 2026-11-12 删除（删除前核对 `.deps/esp-hosted-mcu` HEAD 为 `2e3f6c8`）。
  3. 历史验证文档中的旧路径（`../entelea-legacy/.deps/...`）未改写，随历史文档处理。
  4. 板级烧录与真机验证未执行（未授权）；native_sim 结果不代表真板行为。
  5. ruff 版本由 Zephyr 官方依赖固定为 0.14.2，未采用此前计划的 0.17.4。

### WP4b 改名验证记录（30954d1）

- 改名范围：`d12` 模块的文件、目录、公共 API、CMake 选项、DT 标签 `guardretained`、运行时日志前缀 `[guard]` 与 `[guard] SAFE-HALT`、步骤名 `guard_bootguard`、阈值文档 `docs/guard-threshold-proposal.md`。持久魔数（`D12G`、`D12M`、`0xD12`）、哈希与“D12”决策标签保持不变；历史证据日志未改。
- 验证（真实命令与退出码）：
  - 主机 `Build_CMakeTools` 退出码 0；`RunCtest_CMakeTools` 7/7（含 `guard_runtime_host`）。
  - `python3 tools/check_migration.py --sources`：PASS，800 项，117 资产。
  - `python3 -m unittest discover -s tools/tests -v`：109 项 OK。
  - native_sim 16 个套件构建退出码 0，于临时目录运行，均报告 `PROJECT EXECUTION SUCCESSFUL`，无 `FAIL -` 行；`START -` 计数与基线一致：wasm 26、delivery 24、store 33、r13 2、pkg 9、r04 12。
  - 板级交叉编译（`esp32p4c5_core_board/esp32p4/hpcore`，仅编译，未烧录），退出码与静态 SRAM（红线 552,960）：hw_factory_intake 0 / 449,268；hw_flash_persist 0 / 98,040；hw_cloud_chat 0 / 481,648；hw_wifi_netmon 0 / 280,120；minimal 0 / 91,124；tf_probe 0 / 69,068。
  - hw_fault_stop 编译退出码 0，但静态 SRAM 为 640,248，超过红线。以基线提交 55559c2 的导出树复测，同为 640,248，故为既有问题，本次未改变。该应用的 R02 验证记录已删除；owner 决定移除，已从仓库删除（历史见 55559c2）。
  - Linux 云诊断 `ENTELEA_CLOUD_OUT=build/rf1-f2-cloud ENTELEA_MBEDTLS_BUILD=build/rf1-mbedtls-host sh build-support/build-f2-cloud.sh` 退出码 0（仅编译链接，未运行）。
- 排障：hw_cloud_chat 与 hw_wifi_netmon 首次失败，原因是复用的构建目录缓存了旧的 `ZEPHYR_MODULES`（仅 hal_espressif），nanopb 未进入模块集，Kconfig 中止。删除目录后，以 `--module nanopb`（云应用另加 mbedtls、tf_psa_crypto）重建通过。
- 未测与边界：未烧录、未运行板级程序，未做真机验证；native_sim 结果不代表真板行为。

### 文档一致性修订记录（仅文档与注释，不改行为）

逐项对照文档与实现后修订，提交号见台账 RF1 批注。代码行为、测试、持久格式
与构建产物未变；板级 5 个镜像的静态 SRAM 与上表逐字节一致。

- 更正与实现不符的陈述：板级资源预算表与阈值方案的 Wasm 配额（代码上限
  为 1×10^8，没有 2×10^9 钳制）；构建说明中不存在的空白样式检查与构建入口
  引用的 README 小节；本记录里已删除的可选探针参数；Forge README/AGENTS 的
  提交号、`run` 指令编码与失败轮次产物大小。
- 阈值方案新增 §11“落地情况对照”：标明 §5 运行时堆余量、§6 事件丢弃判定、
  §2 停止路径时间戳打印未落地，B9 soak 结果无在树记录，复位保护没有
  一小时窗口。
- 状态文字：台账 M-CONFIG、M-APP、M-DELIVERY、M-TEST、M-FACTORY 与
  R04/R05 备注按 WP2–WP4a 的实现更新；Wiki 的 Forge 位置、`guard` 改名和
  linked worktree 表述（后者仅在原开发机成立；旧 Forge 基线 `ca5219e7`
  未发布到远端）。
- 注释与提示：`commit.c` 文件头、稳定记录的持久方式、假 PWM 周期、测试私钥
  位置、WAMR 垫片版本、云应用 TLS 堆、板级 DTS、`boot_steps.h`；
  `hw_flash_persist` 的复位提示语由“SW reset <=~5s”改为实测的 WDT 复位。
- `.editorconfig` 对 `*.patch` 关闭行尾空白裁剪（6 个补丁含 18 行单空格
  上下文行，字节被 SHA-256 钉死）；`wiki/runtime.md` 重复行与本记录
  反例表的挤行已修。

验证（独立克隆，真实命令与退出码；该环境没有相邻的 `entelea-legacy`）：

- `ctest --test-dir build/r01-venv --output-on-failure`：退出码 8，7 项中 5 项
  通过；`migration_sources` 失败，`governance_tests` 109 项中 105 项通过，
  失败的 4 项与 `migration_sources` 同因（`Git check failed in
  ../entelea-legacy`），属环境受阻，改动前后相同。
- `python3 tools/check_migration.py --sources`：同样受阻，退出码 1；仅元数据
  模式通过（800 条源项、117 个资产）。
- `check_architecture.py`、`check_dependencies.py` 通过；6 个补丁与钉死摘要
  一致；`ruff check` 与 `ruff format --check`（tools 与 factory/forge，18 个
  文件）通过；文档 95 个相对链接无断链。
- native_sim：16 个套件与 5 个构建变体共 21 项全部通过，计数与 WP4b 一致。
- 板级交叉编译（未烧录）：minimal 91,124、hw_flash_persist 98,040、
  hw_wifi_netmon 280,120、hw_cloud_chat 481,648、hw_factory_intake 449,268
  字节，红线 552,960，与上表一致。

本批未改（非文字改动或需所有者裁决）：

1. 阈值方案 §5 运行时堆余量、§6 事件丢弃判定、§2 停止路径时间戳打印的落地。
2. 引导程序未定型：`Kconfig.sysbuild` 缺省 MCUboot，`image.cmake` 仅在
   simple-boot 下生效，应用目录没有 sysbuild 文件。
3. estop 仅在 `minimal` 的 overlay 绑定；`hw_flash_persist` 未链接启动保护。
   （原同列的 `hw_wifi_netmon` 已于 2026-11-29 删除；该项对 `hw_flash_persist`
   仍未闭合。）
4. `tests/contracts/main.c` 第 273、274、278 行的断言不经过框架代码；21 个
   公共函数没有测试直接调用。

### 质量债批次验证记录（仅测试与检查，不改固件行为）

按规划 10.6 的裁决补测试与检查，提交号见台账 RF1 批注。生产源码没有行为
改动：`package.h` 只做了 clang-format 的换行归位，板级 5 个镜像的静态 SRAM
与上表逐字节相同。

恢复与新增的检查：

- `tools/check_architecture.py` 补回四条旧 L5 机械安全规则，只扫生产源码：
  通道描述符必须声明三个安全态；estop 入口函数体与保护驱动源不得出现分配、
  锁、队列、`printk` 或协议栈符号；provisioning 装载源不得有存储写调用；
  包槽分区标识只允许出现在存储端口、包存储及其公共头。各配负测与放行用例。
  旧 L5 的常量出处注释规则和内核 checkpatch 严格门没有恢复：前者依赖旧出处
  词汇（77 个数值常量里 52 个不满足），后者在当前源码上有 951 条发现，主要
  是块注释与 SPDX 注释约定。两者都是需要所有者裁决的风格约定。
- 新增 `tools/check_style.py`：clang-format 23.1.5（实测与现有布局一致，
  其他版本被拒绝）对全部第一方 C/H 做只检查，加受跟踪文本文件的空白卫生
  检查。豁免被钉死字节的补丁、上游 TweetNaCl 源码、生成的工厂产物和取证
  日志。`package.h`、`tests/assist`、`tests/guard`、`tests/contracts` 四个
  此前没有按该版本归位的文件已格式化，前三个逐个标记不变。

新增与修正的测试。native_sim 合计由 247 增至 269 个用例（含变体）；默认
配置的 16 个套件由 196 增至 209：

| 套件 | 之前 | 之后 | 新增内容 |
|---|---|---|---|
| safety / safety-pwm | 7 / 14 | 12 / 19 | 按状态计数；输出值编码与写记录对拍；未绑定的硬件后端显式报告缺席；持锁提交；estop 事件每次闩锁恰补发一次并携带触发时刻；安全态变化事件 |
| pkg | 9 | 11 | 包槽直接读取；装载门依赖的流式 SHA-256 与公共库的另一实现在多分块包上对拍；单趟捕获窗口 |
| store / store-flash | 33 / 32 | 37 / 36 | 各分区大小与共享端口的隔离读取、越界拒绝；provisioning 校验不改已装载状态；失败原因钩子的留痕；六步启动表真实执行到 `BOOT_DONE` |
| r04 | 12 | 13 | 权限列表解析：定长输入、空列表、畸形列表整体拒绝 |
| guard | 33 | 34 | 日额经生产 KV 适配器（`guard_store.c`）持久：落盘、掉电后仅凭记录重建、用尽后重启仍用尽、跨日恢复 |
| 宿主 `common_contracts` | — | — | `tests/contracts` 中三处不经过框架代码的断言，换成运行时种类、计量单位、效果与调用状态取值的钉定，App 结构布局的静态断言，以及预算字段上“无截止时间不等于 0 毫秒截止时间”的时间契约行为 |

此前列出的 21 个没有测试直接调用的公共函数，按裁决只补安全、存储、配置与
授权相关的；本批之后其中 14 个有了直接调用，仍未被任何测试引用的 7 个是
`entelea_be16`、`entelea_be32`、`entelea_tsap_parse_fields`、
`entelea_periph_count`、`entelea_power_budget_ma`、
`entelea_power_used_ma`、`entelea_pubq_pop`。

验证（独立克隆，真实命令与退出码；该环境没有相邻的 `entelea-legacy`）：

- native_sim：16 个套件与 5 个构建变体共 21 项全部通过，269 个用例 0 失败。
- 板级交叉编译（未烧录）：5 个镜像全部通过，静态 SRAM 与上表相同。
- `ctest --test-dir build/r01-venv --output-on-failure`：退出码 8，7 项中 5 项
  通过。`migration_sources` 与 `governance_tests` 的失败原因与上一节相同，
  属环境受阻；`governance_tests` 由 109 项增至 126 项。
- 带 ASan/UBSan 的宿主配置：`common_contracts` 与 `guard_runtime_host` 通过。
- `python3 tools/check_style.py`：通过，145 个第一方 C 源与 clang-format
  23.1.5 一致，空白卫生无发现。`python3 tools/check_architecture.py`：通过。
- `ruff check` 与 `ruff format --check`（tools 与 factory/forge，20 个文件）、
  `check_dependencies.py`、`check_migration.py`（仅元数据）通过；
  `check_migration.py --sources` 仍受阻，退出码 1。
- Forge 离线预算单测 15 项，1 项因无用量台账跳过。

本批发现但没有改的问题：

1. 存储的测试复位钩子 `entelea_storage_test_reset()` 只擦分区，不清 noinit
   模块缓存的上次复位原因；而 ztest 按用例名排序执行。既有的
   `test_system_fail_reason_persisted` 此前只是碰巧排在前面才通过，新用例
   因此刻意不调用 `entelea_storage_init()`。是否补全复位钩子待裁决。
2. 运行时种类有两套编码并存：`app.h` 的 `entelea_runtime_kind_t`
   （Wasm=1，Lua=2）与工厂候选结构的 `payload_kind`（0=wasm，1=lua）。
   没有发现混用，但属于易错点。
3. `entelea_perm_parse_list` 对空列表不清权限表，依赖调用方先清零。三个
   生产调用方都这样做，已由用例钉住。
4. 事件总线没有退订接口，订阅是进程级的静态资源；新增订阅者的测试要避开
   其他用例的容量断言，启动用例因此放在 store 套件而不是 core。

### 环境固化批次验证记录（仅新增工具与文档，不改固件行为）

按规划 10.6 的裁决，把在新机器上重建环境的过程固化为可复现的入口；提交号
见台账 RF1 批注。

- `build-support/setup-env.sh`：幂等重建 `.venv`、west 环境、带批准补丁的
  Zephyr、四个固定模块、WAMR/Lua/esp-hosted-mcu 和 Zephyr SDK 1.0.1。
  每一步用 `tools/check_dependencies.py` 核验；提交号和补丁只取自
  `dependencies.json`，没有回退到未固定来源的路径，west 不进入 `.venv`。
- `build-support/requirements-zephyr.lock`：`.venv` 的带哈希锁（CPython
  3.12、Linux，167 个包，west 被排除），取代原先现场解析依赖的做法。
  clang-format 23.1.5 与 `tools/check_style.py` 要求的版本由单测交叉核对。
- `tools/tests/test_setup_env.py`：8 项治理单测（脚本语法与帮助、未知选项
  拒绝、提交号不得写死在脚本里、west 不入锁、每个钉定的包都有哈希、锁头部
  的再生成命令）。
- 构建说明新增“搭建开发环境”，写明此前没有记录的前置条件：32 位编译支持、
  主机工具、uv，以及 Zephyr 构建须把 `.venv/bin` 放在 PATH 最前。

验证（真实命令与退出码）：

- 幂等重跑：在现有环境上 `setup-env.sh` 退出码 0，各阶段识别为已就绪并完成
  核验。第一次重跑暴露并修正了脚本的两个缺陷（补丁列表的读取、`west list`
  的参数），上述结果是修正之后的。
- 从零重建：把仓库克隆到临时目录，`setup-env.sh --proxy <镜像前缀>` 退出
  码 0，全部阶段通过检查器。随后在该环境里：
  - native_sim `safety` 套件构建与运行退出码 0，12/12；
  - 板级 `hw_wifi_netmon` 交叉编译退出码 0（经过 nanopb 生成和 RISC-V
    工具链），静态 SRAM 280,120 字节，与本记录中的数值相同；
  - 宿主 CTest 5/7，失败的 2 项原因同前；`.venv` 中 west 不可导入。
- 锁：对现有 `.venv` 带哈希安装的结果是“无改动”；在全新环境按锁同步后
  关键模块可导入，clang-format 23.1.5、ruff 0.14.2。
- `unittest discover -s tools/tests`：134 项，失败的 4 项原因同前。

没有实测的两处：`--system`（用 apt 安装主机包）没有在脚本里跑过，因为本机的
主机包在脚本写成之前已经装好，它只是一条 `apt-get install`；直连 GitHub 的
路径也没有在脚本里跑过，本机直连约 20 KB/s，测试走的是镜像前缀。

### Lua 真实可行性验证记录（仅新增可选实验与文档，不改固件行为）

本节是提交 e7f95b9 在 Lua 5.4.9 上的记录；依赖此后按所有者裁决改为
5.5.1 并已上板实测，见下一节。

按所有者裁决（Lua 只在 Zephyr 中构建）与 D03 的“关键可行性验证”，新增
选择加入的实验 `platform/zephyr/tests/lua_vm`，把合同的内存闸、步数闸和
宿主调用接到钉定的真实 Lua 5.4.9（`312b9ef`，不改源码）上。测量值、发现的
边界、未测项与待裁决事项在 [docs/lua-feasibility.md](lua-feasibility.md)；
本节只记范围、命令与结果。

- 范围：实验应用、板级专用的失败即关闭桩、三个源码的来源策略分类、包合同
  D03 的“如实边界”、本记录与第 19 项和 R05 行的现状文字。没有改任何已有
  固件源码或测试；实验不进入产品镜像，也不在默认回归集内。
- 选择加入的拒绝：不带 `-DLUA_VM_FEASIBILITY=ON` 构建退出码 1。

验证（真实命令与退出码）：

- native_sim 默认配置：构建退出码 0，`lua_feas` 1/1，失败掩码 0x0。配额、
  有界停止（恰在第 100,000 步）、协程内停止、状态复用、宿主身份、实例隔离、
  模式递归上限、语法与 C 调用嵌套上限均按合同或按源码预期的行为成立。
- 测量变体（native_sim，`CONFIG_ZTEST_STACK_SIZE=2097152`）：
  `LUA_VM_MAXCCALLS=20/40/80/200/400` 各构建并运行一次，退出码 0，均通过。
  C 调用嵌套到上限时的 C 栈深度依次为 25,895 / 51,815 / 103,655 / 259,175 /
  518,375 字节（i386 帧，下界）。
- 板级交叉编译（`esp32p4c5_core_board/esp32p4/hpcore`）：退出码 0；
  `check_board_ram.py` 通过，静态 HP SRAM 238,136 / 552,960 字节。镜像没有
  运行：板上的栈、堆与耗时均未实测。
- 回归：默认 native_sim 21 个目标全部通过，269/269 用例；
  `check_architecture.py` 通过（88 个已分类源码）；`check_style.py` 通过
  （149 个源文件）；`check_migration.py` 元数据检查通过；`--sources` 仍因
  本机没有 `entelea-legacy` 而失败；宿主 CTest 5/7、治理单测 134 项中 4 项
  失败，原因同前。

### Lua 5.5.1 重钉定与真机验证记录（2026-11-24）

按所有者对上一节待裁决项的答复：依赖以最新版本为准；嵌套上限保持 200；
标准库尽可能开放；板卡已接入并授权上板测试。

- 重钉定：Lua 依赖由 5.4.9（`312b9ef`）改为 5.5.1（`7579fc9`，上游标签
  v5.5.1），`build-support/dependencies.json` 与 `tools/check_dependencies.py`
  同步，检查器核对检出目录通过。两处 API 变化（`LUA_NUMTAGS` 改名、
  `lua_newstate` 增加种子参数）在实验里适配。合同的载荷识别本就原样返回
  版本字节，只补了 5.5=0x55 的说明与测试向量。
- 范围：实验应用、板级桩、包合同 D03 的“沙箱面”与“如实边界”、
  `docs/lua-feasibility.md` 与本记录。没有改任何产品源码。
- 沙箱库：按裁决开放 io、os、package，只排除 `debug`，并移除 `os.exit`、
  `os.execute`；文件加载函数保持关闭（待确认）。
- 解释器内存：改用专用内核堆。第一次真机运行暴露出板级镜像的 libc
  `malloc` 只用 `_end` 到 `_heap_sentry` 的剩余 SRAM（该镜像 109,760 B，
  而 `CONFIG_HEAP_MEM_POOL_SIZE` 是 327,680），配额检查因此失败
  （失败掩码 0x2）。这条事实不限于 Lua，待所有者决定是否在框架层面处置。

验证（真实命令与退出码）：

- native_sim 默认配置：构建退出码 0，`lua_feas` 1/1，失败掩码 0x0。
  嵌套上限 20/40/80/200/400 各运行一次均通过；C 调用嵌套到上限的 C 栈
  深度为 25,879 / 51,479 / 102,679 / 256,279 / 512,279 字节。
- 真机（ESP32-P4 修订版 v3.2，主核 400 MHz）：烧录前把 16 MB 闪存完整
  备份到仓库外；共烧录运行三次：
  - 用 libc 堆的合同验证镜像：运行结束，仅配额检查失败（失败掩码 0x2），
    原因见上；
  - 栈斜率镜像（上限 80，栈 384 KB）：`PROJECT EXECUTION SUCCESSFUL`，
    失败掩码 0x0；
  - 出厂上限镜像（上限 200，栈 320 KB，专用堆 192 KB，配额 128 KB）：
    `PROJECT EXECUTION SUCCESSFUL`，失败掩码 0x0。

  真机上每层 C 调用嵌套约 1,472 B、语法嵌套约 176 B；上限 200 时语法
  嵌套实测 36,803 B，C 调用嵌套在 320 KB 栈内完成，按斜率约 294 KB。
  计数钩子的吞吐代价约 2.6×（每 100 或每万条指令触发）、7.7×（每条）。
- 这两个真机镜像的静态 HP SRAM 为 603,632 字节，`check_board_ram.py`
  判为超出红线（552,960）：它们是量测镜像，脚本线程栈与解释器堆按测量
  需要配置，不是产品镜像。
- 回归：默认 native_sim 21 个目标全部通过，269/269 用例（含新增的 5.5
  版本字节向量）；`check_architecture.py`、`check_style.py`、
  `check_dependencies.py` 通过；`check_migration.py --sources` 与 CTest、
  治理单测的失败原因同前（本机没有 `entelea-legacy`）。

真机上没有测的部分，以及由此新增的待裁决项（按嵌套上限 200 脚本线程
栈约 300 KB，产品镜像放不下等），见 docs/lua-feasibility.md。

### Lua 改用 PSRAM 的尝试记录（2026-11-24）

按所有者对上一节的答复：首期不施加步数预算，也不约束 C 代码；分配改用
PSRAM，改完重新评估。前一条已记入包合同 D03 的“执行预算与有界停止”。

- 实验改为在自己的线程里运行，栈大小由 `LUA_VM_STACK_KB` 给定；启用
  `CONFIG_ESP_SPIRAM=y` 时，栈和解释器堆的缓冲区经 `.ext_ram_noinit.*` 段放进
  PSRAM，否则都是普通静态对象。
- 核对源码：所钉定的 Zephyr 4.5 带有 ESP32-P4 的 PSRAM 支持（HEX 模式、
  200 MHz、共享多堆）；板级资源文档里“无上游集成”的说法已更正。

验证（真实命令与退出码）：

- native_sim 默认配置：构建与运行退出码 0，失败掩码 0x0；1 MB 的线程栈使
  上限 200 的 C 调用嵌套深度首次完整量到（256,407 B）。
- PSRAM 镜像：交叉编译退出码 0，`check_board_ram.py` 通过，静态 HP SRAM
  90,380 B（栈与堆在 SRAM 的同类镜像是 638,448 B，超红线）。烧录退出码 0，
  但真机启动停在 PSRAM 初始化：`PSRAM chip is not connected`，随后内核停机。
  六种配置结果相同：PSRAM 时钟 200/80/20 MHz、ECC 开或关、闪存 80/40 MHz
  （80 MHz 不开 ECC 的那一次是无后续输出）。实验里走 PSRAM 的代码段在真机
  上没有验证过。
- SRAM 镜像（改造后的实验，上限 200，栈 352 KB，堆 192 KB，配额 128 KB）：
  烧录退出码 0，`PROJECT EXECUTION SUCCESSFUL`，失败掩码 0x0，约 216 秒。
  静态 HP SRAM 638,448 B，`check_board_ram.py` 判为超红线：量测镜像。
- 到这一步只对板子做过复位，没有断电。PSRAM 为何不应答尚未确定，需要所有者
  断电重启后重跑，或确认硬件与原先固件的配置。

### 内存布局裁决的落实准备（2026-11-24，仅文档）

所有者裁决：红线改为三档（最低、紧凑、宽松），按总内存需求定义；有 PSRAM
则必须开启；内部 SRAM 只放驱动固定缓冲区、内核核心、main 线程栈等，其余
全部放 PSRAM。已记入规划 10.6 与阈值方案 §5。

- “原先的三档定义”在仓库、`main` 分支及全部 Git 历史中均不存在（按三档、
  最低、紧凑、宽松及其英文检索）。三档的口径与数值待所有者提供，没有代为
  定义；现有单一红线继续生效。
- PSRAM 重试一次（200 MHz），真机仍报 `PSRAM chip is not connected`；板子
  未断过电。板子已恢复为已验证的 SRAM 测试镜像。
- 链接层实验：`hw_cloud_chat` 启用 PSRAM 并用上游机制把应用、网络、TLS 与
  内核堆池所在对象的 `.bss` 指定进 PSRAM，交叉编译退出码 0，静态 HP SRAM
  由 481,648 降到 366,592 B。上游机制只搬 `.bss`，`.noinit` 对象未动；
  该镜像没有运行。
- 三个较大镜像的静态 SRAM 按库的构成见板级资源表 §6。

### 三档内存红线落地与 PSRAM 排查记录（2026-11-24）

所有者确认三档红线按评估表定案，并要求核对 PSRAM 不应答是否因为板卡配置
写错。

- `tools/check_board_ram.py` 改为三档、按总内存：从映射文件读取 PSRAM 区域
  （`ext_dram_seg`），SRAM 与 PSRAM 里的输出段都计入总需求，逐档判定；
  镜像默认须满足紧凑档，`--tier` 可改，原 `--limit` 取消。原有的失败即拒绝
  各项保留，新增 PSRAM 区域重叠、越界与段跨越边界。
- `tools/tests/test_check_board_ram.py`：13 项，含三档各自的精确边界。
- 对真实映射文件运行的结果与评估表一致：minimal 91,124、hw_flash_persist
  98,040、hw_wifi_netmon 280,120 三档都满足；hw_factory_intake 449,268 与
  hw_cloud_chat 481,648 满足紧凑档、不满足宽松档，退出码 0；Lua 的 SRAM
  量测镜像 638,448 不满足紧凑档，退出码 1；Lua 的 PSRAM 镜像 SRAM 90,380 +
  PSRAM 3,146,368，三档都满足。
- PSRAM 排查（细节见 docs/lua-feasibility.md 的“PSRAM”一节）：厂商资料确认
  PSRAM 为片内叠封 32 MB，板级定义与上游同类板子一致，没有查出错误；打开
  厂商 HAL 的早期调试日志后，连接检测读回固定的 `0x3b3b3b3b`，时钟正确；
  上游 2026-09-28 的 ECC 残留修复不适用于本板（相关寄存器本来就是 0）；
  片选脉冲会改变现象。原因未定。排查用的寄存器操作没有留在仓库里，钉定的
  HAL 与 Zephyr 没有改动（检查器核对通过），板子已恢复为已验证的 SRAM 镜像。

### PSRAM 根因定位与 ESP-IDF 6.1 对照（2026-11-24，按所有者要求）

所有者要求在 `~/sdk` 安装 ESP-IDF 6.1 并烧录最小测试验证 PSRAM，同时核对板卡
配置是否写错。

- **ESP-IDF v6.1 安装**：`~/sdk/espressif-esp32p4/esp-idf-v6.1`（上游标签 v6.1，提交
  `fff9895c82d744c7237be8847347bdd1b07c6643`，与 GitHub 上带签名的标签对象
  核对一致；主仓库取自 Espressif 的 Gitee 官方镜像，28 个子模块全部检出到
  上层仓库钉定的提交）；工具链与 Python 环境在 `~/toolchain/esp-idf-v6.1`
  （riscv32-esp-elf-gcc 15.2.0，Python 3.12.16），`activate.sh` 一键加载。
  子模块中只有 WiFi 库需要走代理（直连 18 KB/s，代理约 1.9 MB/s）。
- **最小自检**（`~/workspace/sandbox/esp-idf-psram-selftest`）：构建退出码 0，
  烧录退出码 0，串口输出 `Found 32MB PSRAM device`、`Speed: 200MHz`、
  `SPI SRAM memory test OK`，自检结果 `RESULT: PASS`——32 MB 逐字写入读回零错误，
  顺序写 83.7 MB/s、读 106.5 MB/s。**硬件没有问题。**
- **对照实验**：ESP-IDF 成功初始化 PSRAM 之后，板子没有断过电，紧接着刷入
  Zephyr 的 PSRAM 镜像，读回的仍是 `0x3b3b3b3b`。“需要断电重启”这一说法被否定。
- **根因**：叠封 PSRAM 与其锁相环由芯片内部 LDO 通道 2（1.8 V）供电。ESP-IDF
  默认在 `esp_clk_tree_mpll_acquire()` 里打开该通道；Zephyr 移植层编译同一份
  代码时不带这些选项，改为由板级设备树声明该通道为稳压器。上游带叠封 PSRAM
  的板子（waveshare P4 套件、esp32p4x_function_ev_board）都在设备树里声明
  `ldo2@2`（1.8 V、开机即开、常开）并默认开启稳压器驱动；**本工程的板级定义
  两者都没有**，PSRAM 无电，驱动的每次读回都是固定图案。寄存器证据：初始化前
  `ext_ldo xpd = 1 0 0 0`（2 号通道关）、`mspi_phy_xpd=0 mpll500m_en=0`。
- **修法（已进板级定义并真机验证）**：板级设备树里声明 `ldo2@2`（1.8 V、
  `regulator-boot-on`、`regulator-always-on`）与 `ldo1@1`（3.3 V，闪存通道），
  板级默认配置加 `CONFIG_REGULATOR=y`：Zephyr 的稳压器驱动在 PRE_KERNEL_1、
  优先级 20 打开 2 号通道，内核在优先级 40 初始化 PSRAM。hal_espressif 也是这个
  约定（`CONFIG_REGULATOR_ESP32` 存在时跳过自己的 LDO 获取）。真机结果：驱动报
  `vendor id 0x0d (AP)`、`density 0x07 (256 Mbit)`、`X16 Mode`，
  `PSRAM initialized 1`、`reported size 33554432 bytes`、`failed mask=0x0`
  （213.5 秒）。
- **此前“稳压器驱动会带进 PMU 时钟驱动、板子起不来”的判断不成立，已撤回**：
  PMU 时钟驱动对所有 ESP32-P4 镜像都编译进去，与 `CONFIG_REGULATOR` 无关
  （两版镜像的 map 里都在）；应用侧供电的临时文件
  `platform/zephyr/tests/lua_vm/src/psram_power.c` 已删除。
- **新的实测值**：内存配额 512 KB（合同上限）在真机上验证通过（拒绝 2 次，已用
  524,198 B）；嵌套 C 调用到上限 200 的 C 栈深度精确为 294,515 B；静态 HP SRAM
  90,524 B、静态 PSRAM 3,146,368 B、总内存需求 3,236,892 B，按三档红线全部满足。
  数据放在 PSRAM 的速度代价：解释器循环约慢 4%，回挡约慢 7%。
- 钉定的 Zephyr 与厂商 HAL 未改动（`check_dependencies.py` 核对通过）；排查用的
  临时寄存器操作没有留在仓库里。


### libc 分配器接入整块 PSRAM 池的验证记录（2026-11-24）

owner 裁决（2026-11-24）：`malloc` 走“设备树声明池子”的通用分配器，libc 入口用
`-Wl,--wrap`，P4 的池子取整块 PSRAM，烧录验证随时允许。实现与数字见
[board-osptek-p4c5-resource-budget.md](board-osptek-p4c5-resource-budget.md) §6.7。

- **实现**：`platform/zephyr/libc_heap.c`（不含芯片名、地址或链接符号）、
  `libc_heap.cmake`、板级设备树节点 `psram_heap` 与板级默认配置、五个产品镜像接入、
  测试 `platform/zephyr/tests/heap`、`tools/check_board_ram.py` 识别池子。
- **真机**（烧录已获授权）：`tests/heap` 8 个用例全过，1.97 秒。整块 32 MB PSRAM
  分配、逐字节写入读回、全部归还后一次拿下约 32 MB；3 个线程并发 300 轮互不破坏；
  池子登记之前取得的内存归还原处。此前“PSRAM 只验证到前 3 MB”的缺口就此补上。
  速度数据点：`malloc(1024)`+写+释放约 4 微秒一次，顺序写约 85 MB/s。
- **真机**：`minimal`（带分配器）在擦净存储分区后正常启动，池子登记为整块 PSRAM，
  启动步骤全部完成，心跳每 5 秒一次。Lua PSRAM 量测镜像在新板级配置下复验通过
  （失败掩码 0x0，212.9 秒）。
- **仿真器**：`tests/heap` 8 个用例全过（两块池子）；native_sim 回归 23 个目标、
  25 个套件、278 个用例全过。
- **只编译链接、未上板**：`hw_flash_persist`、`hw_wifi_netmon`、`hw_factory_intake`、
  `hw_cloud_chat`。静态核对：池子表为整块 PSRAM，与链接器放置的内容不重叠，libc
  分配族的调用全部转入（这几个镜像里实际使用它的只有 nanopb）。它们没有上板，因为
  会写持久化状态或访问真实网络与云端，不在本次烧录验证的范围内。
- **门禁**：样式门 153 个源文件；架构门 91 个；依赖钉定与迁移元数据通过；工具单测
  149 项中 145 项通过，失败的 4 项仍是本机没有相邻旧仓库的既有问题。
- **没验证的**：其它厂商的芯片；flash 写擦期间 PSRAM 池里的数据（四个产品镜像里
  没有把池里的内存交给 flash 或 DMA 的路径，但这是读代码得出的，没有实测）；
  池子的长期运行与高水位。

**顺带暴露的既有缺陷（对照实验确认不是本批引入）。** `minimal` 首次上板时无限
重启。用提交 `c8989c0`（不含本批改动）在隔离目录构建同一镜像，现象相同。定位链：
启动步骤 `storage_init` 返回 `ENTELEA_E_IO` → 审计分区扫描遇到既非擦除状态也非
合法记录的内容 → 启动步骤失败走失效保护（停止喂狗）→ 约 3 秒后被任务看门狗复位
→ 防复位风暴的 `guard_bootguard` 排在最后一步，永远轮不到执行 → 无限循环。
那片内容是厂商固件留在存储分区里的无关数据（整片备份与板上读回一致）。

两点后果，发现时都超出当批范围：

1. **产品镜像刷到存储分区不干净的板子上会无限重启**，例如出厂的新板子。审计环
   是观测数据，遇到无法识别的内容时本可以当作空环处理，但现在会拖垮整个启动。
2. **复位风暴保护对“启动步骤自身持续失败”无效**，因为它排在那些步骤之后。

本批为了让 `minimal` 上板，擦除了板上的存储分区（`esptool erase-region 0x120000
0x100000`，擦前已读回核对，内容是厂商的无关数据；整片备份在
`~/project/entelea-board-backup/`）。擦净后守卫因之前的连续异常复位进入
SAFE-HALT，按设计要断电重启才退出。该缺陷随后修复，见下节。

### 启动缺陷修复的验证记录（2026-11-24）

owner 裁决（2026-11-24）：按建议修复——审计环遇到无法识别的内容时清空当作
空环；防复位风暴的步骤提到其它启动步骤之前；启动步骤失败时打印步骤名。
同一裁决：libc 分配器的池子**不计入**红线里的总内存需求（工具现行口径）；
板子由 owner 断电重启以退出 SAFE-HALT；其余产品镜像不上板。

实现：

- **审计环**（`framework/services/storage/audit.c`）：三个标记（魔数、tag、
  完成标记）一个都不带的槽不是本环的记录，当作不存在——不可见、不复用、
  不断尾，不阻止启动，也不擦除本环的有效记录。整环都是外来内容时就是一个
  空环。`entelea_storage_audit_foreign_slots` 报告槽数，启动日志如实说明。
- **启动表**（`platform/zephyr/boot_steps.c`）：`guard_bootguard` 由末步提到
  首步。它的持久端口在 flash 里，所以 flash 后端的挂载提成两步共用的入口
  （挂载幂等），守卫先挂载再读 KV。
- **执行器**（`framework/runtime/supervision/boot.c`）：步骤带“安全态”标记；
  守卫判定 SAFE-HALT 的那次启动只运行带标记的步骤，业务步骤不运行、不发
  `BOOT_DONE`。只把守卫提前并不够：它判了 SAFE-HALT 之后，持续失败的那一步
  照样让每次启动以复位收场。步骤失败与未运行经平台钩子打印序号、名字和
  返回码（框架层不打印）。

与建议的字面有两处出入，都是实现时收窄或补全：

1. “清空”按槽处理，不在启动时整环擦除。这样环里若还有本环的有效记录会
   保留；外来数据在该页下一次页首写前擦除时清掉。RF1 复核立的“本环记录
   损坏必须显式报错”与“坏槽不断尾”两条既有断言原样通过，没有改动。
2. 用板上读回的真实数据做离线回放时，第一版规则被证伪：128 个审计槽里有
   4 个以 `FF FF FF FF` 开头、后面才是数据，被漏判成本环的坏记录，启动仍然
   失败。当时按随机数据估计这种情况可以忽略，而厂商数据是有结构的。改为
   只看标记之后回放通过；这 4 个槽的位置已写进用例。

验证（修复后的镜像没有上板）：

- **native_sim 回归**：23 个目标、25 个套件、289 个用例全过（上一轮 278，
  新增 11 个：`tests/store` RAM 与模拟 flash 两个变体各 5 个，`tests/guard`
  1 个端到端）。端到端用例用真实守卫加真实启动表，令 `storage_init` 每次
  启动都失败：前三次启动失败并被复位，第 4 次守卫判定 SAFE-HALT，业务步骤
  不运行、执行器返回，再来一次复位仍是 SAFE-HALT，断电重启后完整启动。
- **变异检查**：分别弄坏 SAFE-HALT 跳过、外来槽规则、平台打印钩子，对应的
  用例都失败；源文件校验恢复。
- **真实数据回放**：把板上读回的 1 MB 存储分区写进 native_sim 的模拟 flash，
  启动工厂镜像。修复前（提交 `4f6f9e9`）打印第一行后即复位，控制台没有
  任何原因；修复后六步全部完成，并打印
  `[storage] audit ring: 128 slots hold content that is not this ring's records`。
- **工厂闸仿真器阶段**（`gate_run.sh nsim`）三个阶段全过。
- **板级**：五个产品镜像只编译链接，全部通过，RAM 红线全过。静态 SRAM：
  `minimal` 100,472；`hw_flash_persist` 107,388；`hw_wifi_netmon` 289,592；
  `hw_cloud_chat` 490,992（与修复前相同）；`hw_factory_intake` 458,620，
  比修复前多 128 字节——对照构建确认是本批带来的：审计模块多一个计数字段
  （16 字节，含对齐），外加 RAM 末尾重新对齐的 112 字节填充。
- **门禁**：样式 153 个源文件；架构 91 个；依赖钉定与迁移元数据通过；工具
  单测 149 项中 145 项通过，主机 CTest 7 项中 5 项通过——没过的仍是本机没有
  相邻旧仓库 `entelea-legacy` 的既有问题（`check_migration.py --sources` 及
  依赖它的 4 项单测、2 项 CTest），与本批无关。

**同一根因的另一半：按规程处置（owner 2026-11-24）。** 厂商残留不只在审计分区。在主机上
把同一份板上数据喂给框架的各个存储使用方（并用一份全擦除的镜像做对照）：

| 使用方 | 厂商残留数据 | 全擦除 |
|---|---|---|
| 启动 `storage_init` | 通过 | 通过 |
| META（试用状态） | 非擦除的无法识别内容，按损坏处理 `E_IO` | 空记录，正常 |
| KV（守卫日额、活动包） | `E_IO`，守卫持久端口绑不上，模型闸门拒绝 | 正常 |
| 信任表 | 只剩工厂根 | 相同 |
| 配置、包槽 | 安全侧缺省；无有效包 | 相同 |

所以这类板子修复后能启动、不再无限复位，但 META 与 KV 仍按既有的失效保护
语义拒绝：工厂镜像过不了第一项业务检查（`restore trial state`），走它自己的
失效路径，三次异常复位后进 SAFE-HALT；带守卫持久端口的镜像里模型闸门一直
拒绝。设备要能工作，存储分区仍须先擦除。

owner 裁决（2026-11-24）：不把“没有本环标记即视为不存在”推广到 META 与
KV，改为规程要求——烧录产品镜像之前先擦除存储分区，框架的失效保护语义
不变。规程写在 `build-support/README.md`“烧录与存储分区”；工厂闸的板级阶段
在烧录前加了这一步，该阶段没有在真板上运行过。

**没验证的**：修复后的任何镜像在真板上的行为（owner 要求其余镜像不上板）；
启动保护提前后，输出进入上电安全态的时刻晚了它自己那一段（读 KV，估计
几毫秒），没有实测；安全态步骤自身失败时的真机表现；装配阶段（执行器之前
的时钟绑定）失败不经过守卫。

## 对照原规划和批准修订

| 批次 | 当前范围与未完成项 |
|---|---|
| R00–R01 | 来源分类、公共原语和台账检查已有；入口状态已纠正。历史治理测试不是固件行为证明。 |
| R02 | 输出、安全态和监督机制已有并修复上述反例；单核确定性交错有证据。真实输出波形、定量停止延迟、WDT 复位和长期运行在当前源码未验收。 |
| R03 | KV、Audit、meta、信任表及配置机制已有；旧记录完整性、真实断电/磨损与不安全布局维护仍有限制。 |
| R04 | 身份、能力、资源、任务和仲裁机制已有；权限表由可信宿主绑定，不能由试用位图自动推导；同地址空间原生代码不在句柄防伪边界内。 |
| R05 | TSAP 签名与单实例 WAMR 有机制测试；Lua 合同与真实解释器（5.5.1）的可行性验证已有，native_sim 与 ESP32-P4 真板均通过，正式 VM 未交付；产品级配额/签名事实绑定仍待完成。 |
| R06 | 网络机制与依赖状态机已有；队列发送无远端回执，真网历史记录不代表本轮验收。 |
| R07 | Linux 现为共享机制合同宿主及诊断，依 R-V5 不等于完整 Linux Wasm/App 产品；ARM64 未实跑。 |
| R08 | 有辅助决策、受检输出和模型适配机制；不是完整常驻认知产品；同步 HTTPS 非硬截止。 |
| R09 | 有媒体接口和假后端；真实语音/视觉/显示及 D11 闸未完成，接口不等于设备功能。 |
| R10 | 有同意、删除和有界 RAM 经历；原规划的可恢复持久经历链尚未交付，不能仅归因于 schema 待定。 |
| R11 | 有模拟 affect 机制；台账中的 20 个旧源为 reference，不是 20 个已迁移源，真实长期行为未验收。 |
| R12 | 试用状态、候选摘要（设备计算）、授权与步数绑定，以及稳定集准入（D-E，WP3）已有；Forge 的版本化与隔离尚未证明。 |
| R13 | 配置矩阵和两条代表性机制断言不等于完整框架或产品验收；依赖 RF1 及未闭合决策，保持 pending。 |

R-V1–R-V5 是原规划的批准范围修订，不能反推其余原要求已交付。
追加 r14–r16 的板级、云和阈值记录保留为历史证据；D12 是设计
决策编号，不是行业标准，实际 `guard` API 的兼容重命名需单独设计。

## 本轮实际验证

- 固定环境：Zephyr `41d10b59`、WAMR `25bd7eb`、板级 SDK 1.0.1 /
  RISC-V GCC 14.3.0；只读使用冻结依赖和已有虚拟环境。
- 16 个 `native_sim` 测试应用基础回归通过；最后一次 WDT/纪元修改后，
  重新运行受影响的 core 11、R04 12、assist 12、net 6、R13 2、
  safety 7、store 33、wdt_start 5、wdt_hardware 1、delivery 20、
  Wasm 16；各数值为通过用例数。D12 包括运行闸 14 和 bootguard 10。
- 变体：模拟 flash store 32、假 PWM safety 14、生产 affect 冷启动 1、
  必需 WDT 缺失 3、WDT 设备未就绪 1、WiFi 诊断 7、云诊断装配 8。
  首次 flash 变体漏加 `prj-flash.conf` 链接失败，补齐后通过。
- 离线主机：principal 判权与消息名单两种确定性交错、netmon 并发、
  P4C2 ASan/UBSan、Linux 云诊断 6 项通过；Linux 和 Zephyr HTTPS
  各 46 种故障模式通过。未连接网络或调用真实云。
- 板级仅交叉构建 minimal、hw_factory_intake、hw_flash_persist、
  hw_wifi_netmon、hw_cloud_chat；对每个 map 独立运行 RAM 检查并检查
  退出码，再与该 ELF 的 `size -A` 输出段对拍。数值见
  [资源预算表](board-osptek-p4c5-resource-budget.md#rf1-静态红线复核)，
  不代表动态堆/栈峰值或真机行为。五个产物配置均为
  `CONFIG_MP_MAX_NUM_CPUS=1`、`CONFIG_SMP` 未启用；不能外推多核。
- 原审查曾对 `84fb440` 运行 CTest 6/6；本轮 VS Code CMake/CTest
  专用入口返回 `Unable to configure the project`，没有本轮 CTest 通过
  证据。`python3 -m unittest discover -s tools/tests -v` 通过 106 项；
  `check_architecture.py` 检查 85 个分类 C 源，依赖元数据检查通过，
  更新台账后 `check_migration.py --sources` 核对 800 条源项、117 个
  资产组；治理单测也再次通过 106 项。

### 复现配置

以下为本轮使用的基本命令形态；构建产物写在新树 `build/`，测试程序
在独立临时运行目录运行，避免覆盖工作区中的持久化文件。路径、依赖
固定版本和具体测试参数是证据的一部分：

```sh
cd /home/emb/project/entelea
/usr/bin/python3 tools/build_zephyr.py --app platform/zephyr/tests/delivery \
  --board native_sim --zephyr-base .deps/zephyrproject/zephyr \
  --python .venv/bin/python3 \
  --build-dir build/rf1-delivery-epoch-after-fix --build
# 在独立临时目录运行 build/rf1-delivery-epoch-after-fix/zephyr/zephyr.exe
```

模拟 flash 变体另加 `--cmake-arg=-DTEST_FLASH_BACKEND=ON` 和
`--cmake-arg=-DEXTRA_CONF_FILE=prj-flash.conf`。板级使用
`esp32p4c5_core_board/esp32p4/hpcore` 和对应精确模块，构建后分别运行
`tools/check_board_ram.py <map>` 与 RISC-V `size -A <elf>`；构建脚本经
管道摘要的 RAM 状态不可替代独立退出码。

## 未完成与决策

1. 工厂产物权限位图到权限列表的映射待 owner 决定（`hw_factory_intake`
   当前以空列表提交）。`hw_flash_persist` 的试用持久化闸已按决定移出
   （SRAM 预算），板级恢复须在获批预算后另行规划。
2. 规划持久经历 schema、真实介质恢复和满盘策略；明确试用数据晋升、
   双副本异常与纪元耗尽的维护流程。
3. 每日限额与跨重启持久已由 WP4a 实现（板级墙钟待 SNTP 接线）；仍需确定板级可信时基、一小时复位窗口及端到端
   超时语义。
4. 逐项决定 D11 真实媒体、Linux 完整宿主/ARM64、Lua VM、
   Forge 产品隔离/版本锚点及 SDK 产物方向的后续范围；若需要不可信
   原生扩展，同步决定进程隔离及身份传递边界。Lua 一侧已裁决依赖版本
   （5.5.1）、嵌套上限（保持 200）、沙箱库（尽可能开放）、首期不施加步数
   预算与 C 代码约束，并已上板；分配改用 PSRAM 的新批已实测可用（根因与修法见
   下节；供电已按上游做法进板级定义并真机验证）。仍待裁决的（PSRAM 的用量
   红线、脚本线程栈、文件加载、数字类型等）见
   [docs/lua-feasibility.md](lua-feasibility.md)。
5. 硬件授权后单独规定负载、测量仪器、触发条件与停止阈值，再验证
   当前源码的物理停止、真复位、掉电与长期运行。历史日志不足以
   代替此验收。（烧录验证自 2026-11-24 起随时允许；真网、真云与付费调用
   仍按原授权纪律。2026-11-24 owner 补充：板子已由 owner 断电重启以退出
   SAFE-HALT；其余产品镜像不上板。）
6. **启动缺陷**已按 owner 裁决修复（见“启动缺陷修复的验证记录”），修复后的
   镜像没有上板。META 与 KV 里的厂商残留，owner 同日裁决按规程处置：烧录产品
   镜像之前先擦除存储分区（`build-support/README.md`“烧录与存储分区”），
   框架语义不变。工厂闸板级阶段新加的擦除步骤没有在真板上运行过。
7. **红线口径（owner 2026-11-24 定案）：libc 分配器的池子不计入总内存需求，
   工具现行口径不变，同时列出“静态占用加池子”。
8. **Forge 编程引擎**（owner 2026-11-27）：OpenHands 已完全退役，现行引擎为
   仓库内 DeepSeek harness v1。入口、工具白名单、默认 DeepSeek API/model、
   预算闸与离线边界测试已接入；真实调用、隔离、外发、取消/恢复和产品验收
   仍待 R12 逐项验证。
9. **环境重建批次（2026-11-26，独立克隆环境）发现的安装面缺口**：
   `setup-env.sh` 的 `HOST_PACKAGES` 漏 `make`。Zephyr 自身 CMakeLists 在
   `CONFIG_BUILD_OUTPUT_EXE`（即 native_sim 目标）下执行
   `find_program(MAKE make REQUIRED)` 以构建 native_simulator runner，缺它
   则所有 native_sim configure 直接失败；板级目标不需要它。已在同一批把
   `make` 补入 `HOST_PACKAGES` 并写明依据。该批同时核实（本机实测，非
   历史记录）：宿主工具链（gcc 15.2.0 / cmake 4.2.3 / ninja 1.13.2 /
   dtc 1.7.2）、8 个钉定依赖与 Zephyr SDK 1.0.1 全部经
   `check_dependencies.py` 校验 PASS；native_sim 18 套件 224 例、板级
   交叉编译与 D12 三档内存红线、D-3 工厂闭环闸全链均在本机复现通过。
   范围边界：本机未烧录、未联网、未调用付费模型；板级只做到交叉编译与
   静态红线测量，物理行为仍需按第 5 条另行验收。
10. **板级 flash 分区节点名过期**：应用 overlay 把 `storage_partition` 的
    `reg` 覆盖为 `0x120000`（1 MB，与“烧录与存储分区”规程一致），但节点名
    仍是上游 `partitions_0x2000_default_16M.dtsi` 的 `partition@fb0000`，
    dtc 因此报 unit-address 与 reg 首址不一致的告警。`reg` 值本身正确，
    实际分区表已核实为 slot0 `0x20000`/1 MB 与 storage `0x120000`/1 MB；
    该节点名不被任何代码引用（全仓检索确认），属命名陈旧而非布局错误。
    改名与否待 owner 决定：改则消除每次板级 configure 的一条告警，不改
    则只保留告警、不影响产物。
11. **历史 v4 自治设计静态审查（2026-11-26，非当前目标架构）**。
    下表中的现树事实保留审计价值，但表中“职责、角色、R/FM、元能力”等
    推论已由 [系统 HLD](hld.md) 取代，不得继续作为
    D13 的实现模型。范围边界：当时只读与静态核实，未修改实现、未上板、
    未联网；表内现树缺陷本身仍需逐项复核。

    | # | 缺陷 | 位置 | 影响 |
    | --- | --- | --- | --- |
    | P1 | `entelea_prov_load()` **不在产品启动路径**：六步启动表无 prov 步 | `platform/zephyr/boot_steps.c:194-205`；`framework/services/config/prov.c:32-35` | 非 TEST 生产镜像的 `root_pubkeys[0]==[1]==32 个零字节`，`entelea_pkg_verify` 的有效信任集退化为零字节根 ⇒ **“产物经工厂根验签”当前不成立** |
    | P2 | TSAP 签名覆盖 manifest，但**设备从不解析 manifest**；预算与权限取自未签名通道 | `framework/services/package/store.c:212-226`；`framework/services/delivery/delivery.c:127-132`；`framework/services/delivery/contract.md:42-43` | 已登记为 D-D；自治形态须把范围与预算移入签名范围并由设备解析 |
    | P3 | `entelea_trust_write` **无签名校验、无 ver 单调性**，且无撤销列表（全量替换） | `framework/services/storage/trust.c:192-233`；`framework/include/entelea/trust.h:5-12` | 一次写入即可**复活已撤销的密钥**；信任表当前**只有测试调用者**，生产无写者 |
    | P4 | 审计环 `actor` 字段**没有任何生产写入者填充** | `framework/execution/safety/commit.c:210-218`；`framework/execution/safety/force.c:188-193` | 无法把一次拒绝归属到具体 App；证据链缺归属维度 |
    | P5 | “prov 零写”机械检查有三个洞：只覆盖 `prov.c`（不覆盖 `prov_maint.c`）；正则不匹配 `entelea_store_backend.write(...)`（这正是树内存储层惯用拼写）；词法而非调用图 | `tools/check_architecture.py:38-39`、`:122-125` | 授权状态写入路径的“不可从 App/native 可达”**无法保证** |
    | P6 | 存储端口**无按分区的授权**；`ENTELEA_PERM_FS/KV/SYS` 已解析但无任何存储路径引用 | `framework/services/storage/part.c:271-276`；`framework/include/entelea/principal.h:28-33` | 同上；仅 `PERM_POWER`、`PERM_AV` 真正生效 |
    | P7 | 审计读**全有或全无**：任一损坏槽使整个读返回 `E_IO` 并置 `ready=false` | `framework/services/storage/audit.c:338-341` | 自动化验收闸的单点故障 |
    | P8 | 审计 `seq` 在整环擦除或仅含外来内容时**从 1 重启** | `framework/services/storage/audit.c:261` | `seq` 不是跨擦除的防篡改计数，不能作证据新鲜度依据 |
    | P9 | `entelea_evt_publish` **返回 void** ⇒ 线程侧发布错误不可见 | `framework/include/entelea/events.h:78-79` | 观测事件的送达证据需另寻途径（如 `entelea_evt_queue_dropped()`） |
    | P10 | prov 每靴一次窗口标志**在写成功后才置位且非原子** ⇒ 写失败不消耗窗口，并发可竞态 | `framework/services/config/prov_maint.c:19`、`:40-47` | 身份/封套安装路径须自身串行化 |
    | P11 | epoch 是**单向棘轮且无复位路径** | `framework/services/delivery/delivery.c:62-64`；`framework/services/delivery/contract.md:77` | 持续提交的无人值守回路最终会**永久砖化准入路径** |
    | P12 | 板级无可信墙钟 ⇒ D12 门 fail-closed ⇒ **板级模型调用根本发不出去** | `platform/zephyr/guard_ports.c:42-48`；`framework/services/config/guard.c:292-296`；`framework/services/assistant/model.c:84-88` | `guard_wall_read` 恒 `E_STATE` ⇒ `daily_admit` `E_STATE` ⇒ `model_allow` `E_STATE` ⇒ `model_call` 在触碰传输之前即 `E_STATE`；模型依赖因此永远无法恢复为 UP |
    | P13 | `entelea_trial_promote()` **不更新“活动槽”事实**（不调用 `entelea_pkg_activate()`），而启动按活动槽装载 | `framework/services/delivery/delivery.c:411-446`；`framework/services/package/store.c:481` | 采纳后若不同时激活新槽，重启回落到旧产物 |
    | P14 | `admit_check()` 在**任何非 NONE 状态下拒绝新 submit**；PENDING 跨重启存活原为人工确认而设计 | `framework/services/delivery/delivery.c:47-56`；`platform/zephyr/tests/delivery/src/main.c:196-197` | 一条悬挂的 PENDING 会永久堵死准入路径 |
    | P15 | **产品镜像里没有能力目录**：`entelea_periph_register` 无生产调用者，`framework/execution/capability/desc.c` 未被任何产品 app 链接（仅 `tests/r04`、`tests/assist`、`tests/r13` 链接） | `framework/execution/capability/desc.c:59`；`framework/include/entelea/capability.h:22` | 工厂的“现有硬件能否达成目标”覆盖检查（自治设计 §4.1）没有输入源 |
    | P16 | **没有设备↔设备/工厂的传输面**：无消息总线（全仓无 `msg_send`/`msg_publish`）；`framework/services/net/queue.c` 未被任何产品 app 链接；pubq 载荷 32 B 定长、8 项、`void` sink、无回执、不保证 at-least-once；`entelea_perm_check_msg` 无生产调用者 | `framework/services/net/contract.md:64-67`；`framework/services/net/queue.c:80`、`:138`；`framework/execution/capability/perm.c:380-415` | 自治设计的 ⑦ 状态上报与 ⑧ 同侪互联两条通道都要新建 |
    | P17 | **产品镜像里没有设备身份密钥**：仅 `framework/services/assistant/model.c` 被 `hw_cloud_chat` 链接；`assistant.c`、`execution/task/task.c`、`media/media.c`、`resource/power.c`、`capability/desc.c` 均未被任何产品 app 链接；设备侧无任何签名密钥材料（`crypto_sign` 仅测试使用） | `framework/services/package/crypto/tweetnacl.c:711`；`framework/services/assistant/assistant.c:78`；`framework/execution/task/task.c:108` | 工单验签（设备验工厂）与跨设备观测归属都要设备侧签名密钥 |
    | P18 | **设备侧观测/自治面未接入产品构建**：`assistant.c`、`task.c`、`media.c`、`power.c` 均无产品 app 链接 ⇒ 现役产品镜像不含”感知—上报—响应”闭环 | 同上；`framework/services/media/media.c`（唯一读面，且只有假后端） | 机队的 ⑦ 上报与 ⑨ 本地反应在现役镜像里没有宿主 |
    | P19 | **没有”职责/角色”这个概念**：`role` 只出现在聊天消息角色里；`profile`/`objective`/`职责`/`适用范围` 全仓零命中；设备侧只有 `node_id`/`cube_id` 两个身份串 | `framework/include/entelea/model.h:30`；`framework/include/entelea/prov.h:29-30` | 自治设计 v3 的锚（角色描述符 R + 职责目录 + 判据库）全部没有载体 |
    | P20 | **没有度量与判据层**：全仓无评分/评估/成功率/成功判据/结果载荷代码；任务的”成功”由调用方自称；任务记录只有 16 字节名字与截止时间 | `framework/execution/task/task.c:250-255`；`framework/include/entelea/task.h:41-49` | v3 的”设备自评”与职责级验收没有实现基础 |
    | P21 | **本板无板端推理**：唯一模型是远端 HTTPS，且当前被墙钟闸卡死；本板 SoC 无 NPU | `platform/zephyr/apps/hw_cloud_chat/main.c:347-351`；`platform/zephyr/guard_ports.c:42-48`；`framework/services/config/guard.c:292-296` | owner 要的”硬件内部 AI 自评”在今天的板上没有可执行的载体 ⇒ v3 处置：触发只认确定性裁决（L1），模型降为 advisory |
    | P22 | **没有应用层签名信封与重放防护**：设备/工厂之间的消息没有统一的签名格式，也没有重放窗口 | 实测（仅 TSAP 自身有 COSE_Sign1，覆盖域是 `manifest‖wasm`）；`framework/services/package/crypto/tweetnacl.c:711` | Zenoh 不提供信任（pico 无 ACL、ZID 无认证）⇒ 签名信封是主控，且 `crypto_sign` 当前被链接期 gc 丢弃 |
    | P23 | **没有多角色与签发链的概念**：R 是单份、无签发者字段、无链、无租约；没有 FM 这种"可再委托的工厂授权" | 实测（`entelea_prov_t` 只有身份与端点字段）；`framework/include/entelea/prov.h:29-33` | 自治设计 v4 的工厂角色化载体不存在：签发链、深度、租约都要新建 |
    | P24 | **Wasm 宿主单实例**：一个镜像同时只能有一个活 App | `framework/services/package/wasm_host.c:25`（`#define MAX_INST 1`）；`:221`（已有实例时 `E_BUSY`） | v4 的"工厂在某个设备之上"在今天的宿主里无法实现 ⇒ 需要角色槽或独立宿主层 |
    | P25 | **没有元能力（meta-capability）概念**：能力目录只描述外围设备，无法表达"会编译程序""会设计硬件" | `framework/include/entelea/capability.h:31-37`；`framework/execution/capability/desc.c:59` | 工厂资格没有可描述、可比较、可证明的对象 |
    | P26 | **权限类无治理/签发类**：十类权限里没有"请求签发""请求升级""请求协作" | `framework/include/entelea/principal.h:23-35` | 工厂 App 想请求框架代签，需要一个受控的治理操作面 |
    | P27 | **没有设备侧密钥托管方案**：节点身份私钥无处安放；闪存加密与 Secure Boot 是 SoC 能力但树内未启用 | SoC 能力已核实（ESP32-P4 `soc_caps.h`：HMAC/ECDSA/Key Manager/Secure Boot V2/Flash Encryption）；树内无 `CONFIG_SECURE_BOOT`/`CONFIG_FLASH_ENCRYPTION` | 框架代签与签名信封都要节点私钥；**这是硬件级批次，周期最长** |
    | P28 | **没有"证明设备状态"的面**：无远程证明、无密钥证明、无测量记录 | 树内只有 TSAP 自身的 COSE_Sign1（覆盖 `manifest‖wasm`）；`framework/services/package/store.c:210-228` | v4 的工厂资格证明（须是设备自产的测量证据，非出厂清单）与嵌套工厂的证据绑定都要它 |

    P1 与 P3 的共同后果：当前**没有任何活的生产路径**能更换或校验工厂信任根，
    且默认情况下根是零字节。建议作为独立批次先行闭合，再谈自治。

    P15–P18 为自治设计 v2（工厂中枢回路）新增：v2 把”工厂先做能力覆盖检查、
    机队互联、工厂派工”提到回路主线上，这四项正是它依赖的地基。

    **P19–P22 为自治设计 v3（职责为锚回路）新增**：v3 把权威锚点从”工厂的工单”
    改回”设备自己的职责”，并加入设备自评与同侪协作。这四项是 v3 的地基：
    没有职责概念（P19）就没有判据的归属，没有度量层（P20）就没有自评，
    没有板端推理（P21）就必须把升级触发交给确定性裁决，没有签名信封（P22）
    则任何传输都只是明文。**P21 与 P12 是一对**：P12 使板级模型调用当前不可用，
    P21 说明硬件本身也没有推理能力 ⇒ 二者共同决定”自评只能由 L1 触发”。

    **P23–P28 为自治设计 v4（工厂角色化回路）新增**：v4 把”工厂”从节点类型
    降为角色 ⇒ 节点与角色必须解耦、一个节点可持多角色、工厂可嵌套托管、
    工厂可有多个。这五项是 v4 的地基：**P24**（宿主单实例）使”工厂在某个设备
    之上”今天无法落地；**P25** 使工厂资格没有可证明的描述对象；**P26** 使工厂
    App 没有受控的请求通道；**P23** 使签发链、深度与租约无处安放；
    **P27**（设备侧密钥托管）是**硬件级批次**，周期最长，建议最先启动；
    **P28**（无设备状态证明面）则使"工厂资格"这件事目前只能靠人工见证，
    无法机械化复核。

12. **v5 AI Core / AgentOS 方向对应的当前基础缺口**。v5 不再以职责令牌或
    工厂授权森林作为架构中心；AI Core 通过统一 Action Broker 管理 App、
    文件、命令、通信、存储、I/O 和 Factory 工具。现树至少仍有以下阻塞：

    | 基础 | 当前状态 | v5 影响 |
    | --- | --- | --- |
    | 生产 provisioning/trust root | 产品启动未形成可靠加载/校验闭环 | AI/设备/产物签名无法形成可信链 |
    | 设备身份、签名与 attestation | 生产私钥托管、安全启动和状态证明未闭合 | Full/Zenoh/Factory 的身份与来源无法落地 |
    | native 隔离 | 同址 principal 仅适用于可信原生调用者 | Linux/Windows Tool/Plugin 不能把 C 字段当安全边界 |
    | Action Broker | 只有分散的 task/permission/safety 机制 | AI Core 必须统一经过 capability、budget、receipt、cancel |
    | App Manager | 当前单实例 WAMR + 候选/稳定集门 | Full 多 App 需独立实例、生命周期和权限 |
    | 文件/命令工具 | Linux 仍非完整 Agent；Windows 平台不存在 | Full profile 的 namespace/AppContainer/Job Object 等需新建 |
    | 通信控制面 | 小发布队列 sink 无送达回执 | Zenoh 需明确 schema、签名、seq、幂等与 Task/Receipt |
    | Factory | 现有 Forge 只覆盖软件候选打包/验证 | EDA/CAD、HBOM、制造/试验 workcell 与产物图未实现 |
    | 物理安全 | 现树不等于真实停止、长期、掉电和真网验收 | 任何 L4/L5 制造/复制必须独立硬件评审 |

    v5 的完整论证、迁移顺序和待裁决项见
    [AI 运行核心与自治设备架构](hld.md)。
