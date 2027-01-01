# 开发环境、SDK、测试与第三方依赖布局

**文档类型**　开发规范 · [文档首页](README.md) · [UCRT64 宿主测试](#21-windows-宿主测试) · [测试源码](#3-测试源码) · [依赖准入](#4-第三方代码准入)

本文规定 Entelea 新实现的目录、版本管理与构建隔离。路径以当前工作树根目录为基准，除明确标注的外置 SDK 外，不依赖工作树的父目录、其他工作树或历史归档。目录按首次使用建立，不提前提交空目录。

## 1. 目录与提交规则

| 内容 | 位置 | 是否纳入版本控制 |
| --- | --- | --- |
| 项目维护的环境声明、依赖清单与锁文件、构建预设与入口 | `build-support/` | 是。构建系统要求放在源码旁的入口文件可随对应模块提交 |
| Python 开发工具环境 | `.venv/` | 否。每个工作树独立创建；环境可由已提交的依赖声明重建 |
| 其他开发工具的项目专用安装与缓存 | `.deps/tooling/<tool>/<version>/` | 否。共享宿主工具或容器镜像可由系统管理；项目仅提交版本约束和配置 |
| 下载的第三方源码 | `.deps/<name>/<revision>/` | 否。`revision` 是锁定版本对应的目录标识，不用浮动分支作为构建输入 |
| 经批准入库的第三方源码 | `third_party/<name>/` | 是。保留上游许可、归属和来源记录，不与项目自有代码混放 |
| 项目维护的第三方补丁 | `build-support/patches/<name>/` | 是。声明适用的上游版本、应用顺序和变更理由 |
| 编译产物、固件、测试生成数据、日志及覆盖率 | `build/<target>/<preset>/` | 否。目标包含足以区分平台、架构或板卡的标识，预设区分配置和运行时 |

首次引入本地环境、依赖工作区或产物目录的批次，应同时补齐对应的 Git 忽略规则。除经批准入库的 `third_party/` 外，不提交下载的依赖源码。安装产物、缓存、凭据、签名私钥、个人 IDE 配置和本机绝对路径一律不入库。构建不得隐式读取个人配置。

### 1.1 模块头文件

跨模块使用的接口及调用方需要的值类型放在 `framework/<模块>/include/entelea/`。
调用方只将相应的 `include/` 加入搜索路径，用 `<entelea/...>` 引用。
公开头应可独立包含，不能依赖其他文件先包含某个声明或把私有目录加入搜索路径。

只服务于实现的协作函数、存储布局和可信装配细节留在本模块 `src/`，
用双引号包含。其他模块的生产代码不能通过相对路径或额外搜索路径访问它们。
测试需要检查内部不变量或构造规范输入时，可以只为相应测试程序提供 `-iquote`。
文件可见性用于约束编译依赖，运行时的身份、权限和隔离仍由各自机制保证。

## 2. SDK 与工具链

SDK、交叉编译器、sysroot 和完整的厂商工具链安装在仓库外。开发者或构建环境显式提供 SDK 位置，仓库内只记录所需版本、来源、目标架构及选择方式。统一用 `ENTELEA_SDK_ROOT` 表示外置 SDK 根目录；项目管理的多版本安装按 `<sdk>/<version>/<host>/` 分隔。系统或厂商管理的安装可由版本化构建预设映射到显式传入的路径，不需要复制到项目目录。

配置或构建时，须输出实际选中的工具版本和目标，并核对架构及 SDK 是否匹配。所需工具不可用或版本不匹配时直接报错，不静默切换到 `PATH` 上其他 SDK、不从另一个工作树借用产物，也不在构建过程中隐式联网安装。原生宿主工具也应通过受支持的版本约束和构建预设确定。

### 2.1 Windows 宿主测试

在 MSYS2 UCRT64 终端的仓库根目录运行
[`bash build-support/test-result-ucrt64.sh`](../build-support/test-result-ucrt64.sh)，
依次编译并运行公共结果码、时点表示、[同步时钟读取](lld/common.md#clock-read)、
[可控时钟](testing/minimal-host.md#test-clock)、[时基检查](lld/common.md#timebase-check)、
[时点比较](lld/common.md#instant-compare)、[时间差](lld/common.md#instant-delta)、
[宿主任务缓冲区](integration/task-lifecycle.md#task-buffer)、
[输入长度与写入边界](integration/task-lifecycle.md#task-buffer-write)、
[宿主时钟绑定与解绑](integration/task-lifecycle.md#host-clock)、
[宿主诊断记录的借用与归还](integration/task-lifecycle.md#host-diagnostics)、
[任务槽的准备与清理](integration/task-lifecycle.md#task-slot)、
动作请求、[单项截止时间判断](lld/action-broker.md#request-deadline)、
[宿主启动、退出与重启](integration/task-lifecycle.md#host-lifecycle)、
[单槽任务交接与回收](integration/task-lifecycle.md#host-task)（含[超时、取消与关闭](testing/minimal-host.md#stop-cases)
以及[诊断与离线回放](testing/minimal-host.md#diagnostic-cases)）、
封装中的逻辑字段读取、
字节前缀与请求号读取、执行入口读取、截止时间读取、幂等声明读取、
版本与请求片段解码、回执单字段校验、回执组合与完整对象校验、
初始回执构造，以及[公共字节、摘要与计数边界](../tests/contract/common/boundaries.c)。
共二十一组合同测试、三组宿主单元测试和两组宿主集成测试。

该入口还编译 `test-projection.exe`。运行后在仓库根目录用本机 CPython 3.12.10
执行 `python -I tests/contract/common/projection.py`，单独进行
[双向字节验证](lld/common.md#common-checks)。脚本只使用标准库，临时数据放在
测试程序所在的构建目录。Python 不参与生产构建。

脚本将 [Common 时间实现](../framework/common/src/time.c)单独编译一次，
生成 `build/windows-x86_64/ucrt64/time.o`。同步时钟读取、可控时钟、时基检查、
时点比较、时间差、宿主单元和集成测试与单项截止时间判断共用这份目标文件。
时点表示测试只用头文件。仅编译可控时钟、时基检查、宿主单元和集成测试
及单项截止时间判断用例时加入 `tests/support/` 搜索路径。
编译 `time.c` 时只提供 Common 的公开头文件目录。

宿主缓冲区实现及其两组测试使用 Common 和 `framework/host/include/` 的公开头文件。
[缓冲区表示检查](../tests/contract/host/task_buffer.c)只需头文件。
[长度与写入测试](../tests/contract/host/task_buffer_write.c)链接由
[宿主缓冲区实现](../framework/host/src/task_buffer.c)单独编译的 `task_buffer.o` 和 Common 的 `bytes.o`。

[宿主时钟](../framework/host/src/host_clock.c)、[诊断记录](../framework/host/src/host_diagnostics.c)、
[任务槽](../framework/host/src/task_slot.c)、[生命周期](../framework/host/src/host_lifecycle.c)
和[任务管理](../framework/host/src/host_task.c)各自单独编译。私有头文件与实现放在
同一目录，仅宿主单元和集成测试通过 `-iquote framework/host/src` 引入该目录。
诊断、任务管理和运行时接口共用[任务标识](../framework/host/include/entelea/task_id.h)。
生命周期和任务管理使用宿主的公开输入输出类型。任务管理另用 Broker 的公开
期限接口。关闭时要请求停止原任务，因此两组集成测试链接同一套宿主实现。
执行端替身只编入集成测试程序。运行脚本后，可在构建目录分别运行
`test-host-lifecycle.exe` 和 `test-host-task.exe`。

| 宿主测试 | 链接的目标文件 |
| --- | --- |
| [时钟](../tests/unit/host/host_clock.c) | `time.o`、`host_clock.o` |
| [诊断](../tests/unit/host/host_diagnostics.c) | `time.o`、`host_clock.o`、`host_diagnostics.o` |
| [任务槽](../tests/unit/host/task_slot.c) | `time.o`、`host_clock.o`、`host_diagnostics.o`、`task_slot.o` |
| [生命周期集成](../tests/integration/minimal-host/lifecycle.c)与[单槽任务集成](../tests/integration/minimal-host/task.c) | `time.o`、`host_clock.o`、`host_diagnostics.o`、`task_slot.o`、`host_lifecycle.o`、`task_buffer.o`、`bytes.o`、`action_request.o`、`host_task.o` |

[Action Broker](lld/action-broker.md#broker-linkage) 的三份实现各编译一次。
单项截止时间判断测试和两组宿主集成测试共用 `action_request.o` 与 Common 的 `time.o`。
六组封装测试只链接 `action_envelope.o`。回执组合与更新、初始回执构造
这两组测试只链接 `action_receipt.o`。动作请求校验和回执单字段取值测试
只需头文件。生产代码的编译均不引入 `tests/support/`。

逻辑字段测试直接提供带类型的字段列表。字节测试先检查格式版本和请求号，
再按各步返回的偏移依次读取执行入口、截止时间和幂等声明。
幂等声明测试分别遍历编号和值的全部单字节取值。
整段解码测试核对固定样例、逐字节截断、版本判断顺序和尾随数据，
并对合法请求逐字段比较字节解码、逻辑字段读取和预期结果。
回执组合测试还检查五个前态到各目标组合的迁移，并将 32 种合法回执
两两配对，核对重放、冲突、迁移和失败时的输出保持。内存更新测试在
副本上核对写入结果，并在每次合法迁移后再次提交同一候选回执。
脚本使用当前 MSYS2 安装的 `/ucrt64/bin/gcc`，要求 GCC 16.2.0 和
`x86_64-w64-mingw32` 目标。测试程序写入 `build/windows-x86_64/ucrt64/`。

在同一终端运行 [`bash build-support/test-app-discovery-ucrt64.sh`](../build-support/test-app-discovery-ucrt64.sh)
验证[可信主体与只读实例](integration/app-discovery.md#acceptance)。该入口独立编译
Common 时间与摘要、[身份](../framework/safety-identity/src/identity.c)、
[交付资格](../framework/update-delivery/src/delivery.c)和[只读查找](../framework/app-manager/src/app_discovery.c)。
前两个领域模块各自只依赖 Common。App Manager 使用它们的公开接口和 Broker 的入口常量。
只有测试源码引入 `tests/support/`。两个单元测试和一个集成测试的产物写在
`build/windows-x86_64/ucrt64/app-discovery/`，无需预先运行其他构建脚本。

运行 [`bash build-support/test-broker-admission-ucrt64.sh`](../build-support/test-broker-admission-ucrt64.sh)
独立验证[完整调用与受理](integration/broker-admission.md#acceptance)和
[动作从提案到清理](integration/broker-lifecycle.md#acceptance)。合同测试、
账本与关键审计单元测试、双线程集成测试写入 `build/windows-x86_64/ucrt64/broker-admission/`。
该入口也运行[多使用方对照](../tests/integration/common/consumers.c)和
[账本升级测试](integration/broker-lifecycle.md#journal)。固定的
[旧账本样本](../tests/support/ledger_history.h)只含测试数据。
同一脚本还运行[多槽宿主集成测试](integration/host-runtime.md#verification)，
生成 `test-host-local.exe`、`test-host-actions.exe` 和 `test-host-parallel.exe`。
[宿主调用接口](../framework/host/include/entelea/host_runtime.h)只声明运行时和配置指针所需的类型。
宿主装配和集成测试通过[私有存储定义](../framework/host/src/runtime_storage.h)创建实例。
宿主生产代码只使用 Broker 公开接口。测试夹具需要生成与审批一致的规范提案字节，
因此单独通过 `-iquote framework/action-broker/src` 访问内部编码器。
Windows 线程和事件仅用于测试。

同一入口编译 [App Manager](lld/app-manager.md) 的七份新增实现，链接到
[受管实例测试](integration/managed-app.md#acceptance)。生成
`test-app-managed.exe`、`test-app-catalog.exe` 和 `test-app-cooperation.exe`。
[输出网关联调](integration/safety-identity.md)沿用这些装配和宿主测试夹具，
另生成 `test-managed-output.exe`，对照受控提交和提交前撤权。
生产模块通过公开头连接，运行时端口由可信装配提供。
[故障介质](../tests/support/admission_store.c)只供测试。生产模块通过回调使用摘要服务。
[UCRT64 测试适配器](../tests/support/sha256_ucrt64.c)用 `-lbcrypt` 连接本机
Microsoft Windows 自带的 CNG，实测 `System32/bcrypt.dll` 文件版本 `10.0.26100.9949`。
该系统组件随 Windows 许可使用，项目不分发其二进制文件。头文件和导入库来自下表的
MinGW-w64。无需下载额外依赖。

[`bash build-support/test-safety-identity-ucrt64.sh`](../build-support/test-safety-identity-ucrt64.sh)
独立构建[安全与身份测试](../tests/unit/safety-identity/)，在
`build/windows-x86_64/ucrt64/safety-identity/` 生成 `security.exe`、
`protection.exe` 和 `gateway.exe`。测试装配通过 `-iquote framework/safety-identity/src`
取得私有存储定义。签名测试复用上述本机 CNG，临时密钥仅供本次进程内使用。
独立保护测试不链接宿主、Broker 调度或 App Manager。

本次使用本机已有的工具。CPython 按本机安装信息记录，其余按 MSYS2 包元数据记录。
GCC、Binutils、MinGW-w64 的包名前缀均为 `mingw-w64-ucrt-x86_64-`。

| 工具 | 包版本 | 许可证 |
| --- | --- | --- |
| [CPython](https://www.python.org/downloads/release/python-31210/) 本机解释器及标准库，仅用于离线互测 | `3.12.10` | PSF-2.0，附带许可见安装目录的 `LICENSE.txt` |
| [GCC](https://gcc.gnu.org/) 的 `gcc`、`libgcc` | `16.2.0-7` | GPL-3.0-or-later WITH GCC-exception-3.1 AND GFDL-1.3-or-later |
| [Binutils](https://www.gnu.org/software/binutils/) | `2.47-5` | GPL-3.0-or-later AND GPL-2.0-or-later AND LGPL-3.0-or-later AND LGPL-2.0-or-later |
| [MinGW-w64](https://www.mingw-w64.org/) 的 `crt`、`headers` | `14.0.0.r777.g38da246f8-2` | `crt` 为 ZPL-2.1，`headers` 为 ZPL-2.1 AND LGPL-2.1-or-later |
| [Bash](https://www.gnu.org/software/bash/bash.html) | `5.3.20-3` | GPL-3.0-or-later |
| [Coreutils](https://www.gnu.org/software/coreutils) | `9.0-1` | GPL-3.0-or-later |

## 3. 测试源码

| 类别 | 位置 | 边界 |
| --- | --- | --- |
| 单元测试 | `tests/unit/<module>/` | 测试模块行为与错误路径，默认不依赖网络和硬件 |
| 公共合同与跨平台对照用例 | `tests/contract/<contract>/` | 共享状态机断言、协议向量和测试 App 行为；平台提供各自测试入口 |
| 模块集成测试 | `tests/integration/<scenario>/` | 使用假后端或受控本机资源验证完整路径 |
| 平台与仿真测试 | `tests/platform/<platform>/<suite>/` | 放平台入口、仿真和适配器测试配置 |
| 真机测试 | `tests/hardware/<board>/<suite>/` | 放板级配置、夹具说明、测量方法和断言；刷写及操作须显式授权 |
| 测试专用公共辅助代码、固定数据 | `tests/support/`、`tests/fixtures/` | 提交必要且无敏感数据的最小样本；运行生成的数据留在 `build/` |

生产目标不得链接测试替身、夹具或注入入口。不能把测试专用实现放进生产目录来绕过目标隔离。常规宿主检查不得默认执行真机测试或启用真实云服务。

## 4. 第三方代码准入

1. 默认通过锁定清单获取上游依赖。记录名称、用途、上游地址、精确版本或提交、许可证；归档包和预编译产物还须记录可验证的摘要。地址、版本或内容无法核实时，不将其纳入正式构建。
2. 只有离线交付、上游不可稳定获取等明确需求，才经所有者审查将源码纳入 `third_party/`。同一依赖在一个构建目标中只允许一种声明过的来源，不在下载版与内置版之间静默回退。
3. 原始上游文件保留许可和风格；项目适配器放在对应模块目录。需要改上游源码时，用受版本控制的补丁表达，不将 `.deps/` 下的手工修改作为构建输入。
4. 依赖升级连同清单或锁、补丁、许可变化和受影响的测试证据一起提交评审。下载、依赖安装和构建是显式分离的操作。

### 4.1 模型与评估资产

模型 SDK 与框架按已有工具/源码依赖规则管理，不进入公共 C 合同；外置厂商
SDK 仍使用显式位置与版本。获准下载的模型权重可按
`.deps/<name>/<revision>/` 管理，精确记录来源、版本、摘要、代码与权重
各自许可证、所需数据变换。
研究网页的浮动分支、模型别名不能作为正式构建锁。

评估脚本和最小非敏感固定样本按既有测试目录归类；获准采集的真实数据按
Storage/Memory 的数据域和 consent 管理，不默认入库。训练、评估与转换
产物留在 `build/<target>/<preset>/`，记录输入与处理版本。下载/外发/
训练各需独立授权，不由构建或文档链接触发。不提前建立目录或安装依赖。

实验设备使用开放实验网段不代表开发主机、构建脚本或包下载自动获得开放
egress。模型服务、数据类别、token/费用和端点类别仍由
[Experiment Profile](hld.md#experiment) 固定；生产构建/数据域
不得复用实验 credential、缓存或网络策略。

## 5. 开发进度

| 项目 | 状态 |
| --- | --- |
| 目录、隔离与依赖准入规范 | 已记录 |
| 模型与评估资产归类 | 已获所有者批准；未引入依赖 |
| Experiment 网络、数据与生产隔离 | 已获所有者批准；未实现 |
| 构建预设、依赖锁、忽略规则和自动检查 | 公共结果码、时点表示、动作请求、回执校验与构造共用 UCRT64 测试入口，构建产物由 `/build/` 忽略，其余按需引入 |
| 运行平台范围 | 本版设计已获所有者批准；未增减实际工具或依赖 |
