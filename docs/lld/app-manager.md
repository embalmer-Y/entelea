# LLD：App Manager 与受限运行时

> 2026-12-03 已确认 AIC-3 的共享数据模型、调用与生命周期方案及平台映射。文中的 C 接口是源级设计，不是已发布 ABI；字段编号、缓冲区大小等随实现固定并由合同测试保护。

## 1. 责任与权威

App Manager 负责受管 App 的实例启动、停止、健康检查和恢复。运行方式
由平台适配器提供，可包括固定原生服务、Wasm、Lua、隔离进程和容器。
首批验证范围见 [HLD 的 AIC-3](../hld.md#aic-3-首批平台与运行时验证)。

AI Core 通过 Action Broker 请求管理 App 或调用 App 暴露的操作。安装、
授权、晋升与执行均由可信策略裁决。

## 2. App 的运行与接口

App 是拥有身份、依赖、资源和数据域的受管软件单元。它可以独立提供
业务功能，并按需声明零个或多个供 AI Core 调用的操作。同一个 App
可以在自行运行时发布状态和事件，同时响应操作调用。

App 分别声明启动方式、可调用操作、可发布事件和它需要的宿主接口。`Operation`
指 App 向 AI Core 提供的单项接口。`Capability` 用于描述和约束相关资源访问，
调用授权由 Broker 裁决。启动方式或操作声明本身均不授予权限。

```mermaid
flowchart LR
    AI[AI Core] --> B[Action Broker]
    D[交付服务] -->|已验证版本与资格变更| M[跨平台 App Manager]
    B -->|已准入的管理和调用请求| M
    M --> P[宿主函数表 AppRuntimeOps]
    P --> L[Linux 隔离进程]
    P --> W[Zephyr WAMR]
    P --> U[Zephyr Lua]
    M -->|运行事实| B
    B -->|ActionReceipt| AI
```

公共类型、校验和生命周期逻辑由各平台共同编译。
[HLD 目标目录](../hld.md#19-目标目录)中的 `framework/system/app/` 承载平台无关的
App Manager，`framework/common/` 实现 [Common 公共基础合同](common.md)。
App Manager 使用 Common 的结果码、instant/digest 表示、编码和缓冲所有权规则，
但 App manifest、生命周期、权限和运行时语义仍由本文拥有。管理 API 通过
Common 时钟接口注入时基，以便测试超时与恢复。`platform/linux/` 和
`platform/zephyr/` 实现各自的
启动、隔离、消息编码、运行时调度和资源回收。产品装配按平台选入所需后端。

## 3. 共享数据模型

Linux 和 Zephyr 共用一套 C 源级类型与校验规则。内存中的 C 结构体、平台
函数表和序列化协议各自版本化。跨进程、宿主与来宾、持久记录均通过显式编码
投影，字段大小、长度、字节序和兼容规则由各自格式定义，并遵循
[Common schema、序列化与版本规则](common.md#7-schema序列化与版本投影)。

| 对象 | 最小字段 | 权威来源 |
| --- | --- | --- |
| `AppVersionRef` | `app_id`、`version`、`package_digest` | 交付服务验证的包记录。版本号与摘要共同固定实际载荷 |
| `AppManifest` | `schema_version`、目标平台和架构、`runtime_kind`、`entry_ref`、启动策略、依赖和健康判据、资源上限、宿主能力需求、操作表、事件表 | 经验证的版本声明。`entry_ref` 由适配器解释为包内启动入口 |
| `AppOperationDecl` | 稳定 `operation_id`、`interface_version`、`description`、输入/输出 schema、长度上限、时限、消耗上限、副作用类别、调用者所需的能力集合 | 嵌入 `AppManifest`。Broker 还须校验已批准策略与执行约束 |
| `AppEventDecl` | `event_id`、schema、最大长度和速率、数据类别 | 嵌入 `AppManifest`。来源身份和系统优先级由宿主给出 |
| `AppInstanceRef` | `manager_epoch`、`slot`、`generation` | App Manager 分配。同槽重新启动产生新代际 |
| `AppInstanceRecord` | 版本引用、实例引用、运行状态、健康及其有效期、授权代次、资源预留、私有运行时句柄 | App Manager 根据可信运行时证据维护 |
| `AppInvocation` | `request_id`、版本与实例引用、操作 ID 和接口版本、参数摘要/有界载荷、deadline | Broker 准入后形成的本地快照。授权与预算保存在 Broker 的请求记录中 |

操作身份为 `app_id + operation_id + 接口版本`。操作 ID 在同一 App 内保持稳定，删除后不复用。
不兼容变更提升接口主版本。首批要求接口版本与输入/输出 schema 引用精确匹配，
不做隐式转换。App 声明的
资源及能力需求用于校验和路由，最终授予量来自签名与试用约束、设备策略和宿主
可用能力。整包摘要由交付服务计算并放在版本引用中，包内 manifest 引用载荷
摘要。操作声明、事件声明和宿主接口需求须由签名覆盖，或由可信装配清单与载荷摘要
绑定。AIC-3 可用受信测试装配配置声明和校验测试载荷；没有验证过的声明就不暴露操作。
生产包格式由后续交付批次定义，不引入旧格式兼容层。

`description` 是面向 AI Core 的简短 UTF-8 操作说明，列出用途、适用场景和重要
副作用。新清单的每项操作必填，长度为 1 至 256 个 UTF-8 字节；可信装配补充声明也遵循
此规则。`description_len` 不含终止符，宿主拒绝缺失、空值、非法 UTF-8 或超长声明。
说明与操作声明一起绑定到已验证的版本。AI Core 将说明作为 App 提供的参考数据。
参数和返回值以 schema 为准，权限由 Broker 裁决。
例如，`set_output` 可描述为「设置测试通道的目标状态。实际输出以独立回读为准。」

以下 C 类型展示宿主侧接口形状；示例头文件和结果类型随新公共合同实现，目前不提供头文件。操作说明用于发现，数字 ID 和接口版本用于路由。
`entelea_result_t` 和 `entelea_instant_t` 的基础语义来自 Common；本文只
规定它们在 App 调用、实例和 deadline 中的领域含义。

```c
#include <stddef.h>
#include <stdint.h>
#include <entelea/time.h>

typedef struct {
    uint64_t manager_epoch;
    uint32_t slot;
    uint32_t generation;
} AppInstanceRef;

typedef struct {
    uint32_t app_id;
    uint32_t version;
    uint8_t package_digest[32];
} AppVersionRef;

typedef struct {
    uint32_t operation_id;
    uint16_t interface_major;
    uint16_t interface_minor;
} AppOperationRef;

typedef struct AppOperationDecl {
    AppOperationRef ref;
    const char *description;
    uint32_t description_len;
    uint32_t input_schema_id;
    uint32_t output_schema_id;
    uint32_t max_input_bytes;
    uint32_t max_output_bytes;
    uint32_t max_duration_ms;
    uint32_t effect_class;
    uint32_t caller_capability_set_id;
} AppOperationDecl;

typedef struct AppEventDecl {
    uint32_t event_id;
    uint32_t schema_id;
    uint32_t max_payload_bytes;
    uint32_t max_rate_hz;
    uint32_t data_class;
} AppEventDecl;

typedef struct AppManifestView {
    uint32_t schema_version;
    uint32_t app_id;
    uint32_t version;
    uint32_t runtime_kind;
    uint32_t target_profile;
    uint32_t entry_ref;
    uint32_t startup_policy;
    const AppOperationDecl *operations;
    uint32_t operation_count;
    const AppEventDecl *events;
    uint32_t event_count;
} AppManifestView;

typedef struct {
    AppVersionRef version;
    AppInstanceRef instance;
    AppOperationRef operation;
    uint32_t input_schema_id;
    uint32_t output_schema_id;
} AppInvokeTarget;

typedef struct AppInvocation {
    uint64_t request_id;
    AppInvokeTarget target;
    entelea_instant_t deadline;
    uint8_t args_digest[32];
    uint32_t args_len;
    const uint8_t *args;
} AppInvocation;

typedef enum {
    APP_INSTANCE_STARTING = 1,
    APP_INSTANCE_READY,
    APP_INSTANCE_STOPPING,
    APP_INSTANCE_STOPPED,
    APP_INSTANCE_FAILED,
    APP_INSTANCE_UNKNOWN
} AppInstanceState;

typedef struct {
    AppInstanceRef ref;
    AppVersionRef version;
    AppInstanceState state;
    uint64_t snapshot_revision;
    uint64_t grant_revision;
    entelea_instant_t health_valid_until;
} AppInstanceSnapshot;
```

`AppInstanceSnapshot` 是查询投影。管理记录另持后端句柄、健康细节和资源预留。
`AppManifestView` 节选只展示入口与声明表。完整清单还包括依赖、资源和授权请求。
管理器复制清单或持有经验证的不可变快照，版本、实例和在途请求占用有界槽位。
装配方提供缓冲区及容量。Zephyr 可静态分配，Linux 可在初始化时分配同一结构。
`args` 指向宿主已校验的缓冲区，线协议显式编码传输字段与载荷。授权与预算由
可信宿主关联到请求记录。示例中的 `package_digest[32]` 和
`args_digest[32]` 是所属 schema 的紧凑投影；实现前须固定唯一算法、长度和
canonical bytes，不得把裸数组当作跨 schema 的通用 digest。
PID、VM 指针、文件描述符与 RTOS 对象由适配器持有。

各平台可为同一逻辑 App 交付不同包，保留相同 App ID、操作 ID 和接口语义。每个
包仍以本机验证的摘要绑定。测试对拍比较调用结果、状态及效果语义。平台的包、
资源计量和来宾 ABI 可以不同。

## 4. 生命周期

包版本、运行实例和单次请求各有状态。它们通过版本摘要、实例代际和请求 ID
关联。

| 对象 | 主路径 | 故障与恢复 |
| --- | --- | --- |
| 包版本 | 暂存 → 验签 → 待确认 → 试用 → 稳定 | 交付服务处理拒绝、撤销和稳定版本选择。槽位记录不授予执行资格，资格由交付策略裁决 |
| 运行实例 | `STARTING → READY → STOPPING → STOPPED` | 受控停止且清理完成后进入 `STOPPED`。启动失败或异常退出且清理完成后进入 `FAILED`。存活或清理状态无法确认时进入受限的 `UNKNOWN`，保留资源预留直到对账完成 |
| 单次动作 | `ACCEPTED → RUNNING → SUCCEEDED / FAILED / CANCELLED`，受理后、执行前也可取消 | 使用 Action/Receipt 公共合同。执行结果和外部效果分别记录。效果不明使用 `effect=UNKNOWN` |

实例启动先固定已具备执行资格的版本，再预留实例槽和运行资源。创建运行环境后
启动程序。适配器能证明端点绑定、启动握手和声明的就绪条件满足时，管理器才
发布 `READY`。进程存活、实例就绪和心跳新鲜度分别记录。停机开始时关闭新调用，
随后请求停止并等待进程树、VM 或宿主工作终结的证据，再回收资源。

首批每个测试环境预启动一个实例，每实例只允许一个在途操作，异步执行；第二个普通
调用返回 `ENTELEA_E_BUSY`。停止、取消、撤销、宿主 I/O 子请求和回执对账不占用普通调用槽，
分别保留推进所需容量。发布 `READY` 前须通过首次健康检查；心跳过期关闭新调用。
按需冷启动、滚动升级和多实例路由不在首批范围。首批版本切换须
先关闭旧实例入口，确认在途调用和停止结果，再以新代际启动。启动和停止操作
自身也有回执，调用失败后不会静默转交另一个实例。

## 5. 公共管理 API

以下接口描述框架内的逻辑 API。AI Core 与 App 通过 Broker 或适配器协议到达，
启动、停止、调用与取消的入口接收 Broker 在可信上下文中形成的请求。

```c
typedef struct AppManager AppManager;
typedef struct AppManagerConfig AppManagerConfig;
typedef struct AppManagerStorage AppManagerStorage;
typedef struct AppEligibilityUpdate AppEligibilityUpdate;
typedef struct AppOperationQuery AppOperationQuery;
typedef struct AppOperationPage AppOperationPage;
typedef struct AppAdmittedRequest AppAdmittedRequest;
typedef struct AppDispatchPermit AppDispatchPermit;
typedef struct AppExecutionEvidence AppExecutionEvidence;

entelea_result_t app_manager_init(const AppManagerConfig *config,
                                 AppManagerStorage *storage,
                                 entelea_clock_t *clock, AppManager **out);
entelea_result_t app_register_verified(AppManager *mgr, const AppVersionRef *ref,
                                       const AppManifestView *manifest);
entelea_result_t app_apply_eligibility(AppManager *mgr,
                                       const AppEligibilityUpdate *update);
entelea_result_t app_list_operations(AppManager *mgr, const AppOperationQuery *query,
                                     AppOperationPage *out);
entelea_result_t app_get_instance(AppManager *mgr, AppInstanceRef ref,
                                   AppInstanceSnapshot *out);
entelea_result_t app_reserve_request(AppManager *mgr, const AppAdmittedRequest *req);
entelea_result_t app_commit_request(AppManager *mgr, uint64_t request_id);
entelea_result_t app_abort_reservation(AppManager *mgr, uint64_t request_id);
entelea_result_t app_dispatch_request(AppManager *mgr,
                                       const AppDispatchPermit *permit);
entelea_result_t app_query_evidence(AppManager *mgr, uint64_t request_id,
                                     AppExecutionEvidence *out);
entelea_result_t app_ack_evidence(AppManager *mgr, uint64_t request_id);
entelea_result_t app_advance(AppManager *mgr, uint32_t max_steps);
```

交付服务通过 `app_register_verified` 登记版本，通过 `app_apply_eligibility` 发布
资格变化。查询返回版本、接口和就绪状态，Broker 按调用者权限投影结果。
`AppManagerConfig` 持有后端绑定和容量配置。`AppManagerStorage` 由宿主装配层按
内部定义提供，App 作者只接触来宾接口。`AppAdmittedRequest` 是可信宿主内带类型的
请求，包含启动、调用、取消、停止及其目标。内部接口以请求 ID 关联预留、提交和结果。
生命周期逻辑分别记录运行状态与健康状态。心跳过期时关闭新调用，停止或重启仍按策略
发起独立的动作请求。

`reserve` 固定输入并预留容量。预留期间请求对后端不可见。Broker 按[回执持久化合同](action-broker.md#61-aic-3-持久化与调度边界)
持久化 `ACCEPTED` 后才调用 `commit` 并对外确认受理。仅在证明登记未成功时释放预留；提交结果不明先对账。
仍处于 `ACCEPTED` 且调度前失效的请求以 `CANCELLED / effect=NONE` 结算并记录原因。
已提交的请求通过独立的取消或停止请求处理。同一宿主代次内，相同请求 ID 和绑定信息
重复提交时返回已有记录。相同 ID 绑定不同内容时拒绝。新代次拒绝旧请求重新绑定实例。

Broker 复查授权与时限，持久化 `RUNNING` 后签发仅供可信宿主使用的调度许可。
许可由 Broker 在本机可信上下文创建，不接受来宾或网络提供的许可，不跨重启复用。
许可绑定请求 ID、参数摘要、目标版本与实例代际、授权代次和有效期。管理器在调度前
复查这些绑定及本地队列状态，并一次性消费许可。若此时拒绝且可证明未交付，按
`FAILED / effect=NONE` 结算。运行时在开始执行前复查截止时间，资源网关在提交受控
I/O 前复查授权与安全状态。

`app_advance` 每轮限制处理量，消费可查询的后端证据并更新实例状态。管理器向 Broker
交付应用结果与证据引用，Broker 确认已记录后，管理器才确认消费适配器的结果槽。

## 6. 平台兼容层

可信装配代码为每个后端绑定只读 `AppRuntimeOps`、只读配置和可变的 `ctx`。
管理器按 `runtime_kind` 选择后端，并为每个实例固定后端和私有句柄。相同后端可
服务多个实例，来宾执行状态由适配器隔离。函数表是宿主内部的 C 接口，同一构建
使用匹配头文件。App 包只声明运行时与接口要求。

```c
typedef uint64_t AppRuntimeHandle;
typedef struct AppLaunchSpec AppLaunchSpec;
typedef struct AppRuntimeSnapshot AppRuntimeSnapshot;
typedef struct AppRuntimeCallSnapshot AppRuntimeCallSnapshot;

typedef struct {
    uint64_t request_id;
    entelea_instant_t deadline;
} AppRuntimeCommand;

typedef enum {
    APP_RT_NOT_SENT = 1,
    APP_RT_QUEUED,
    APP_RT_DISPATCH_UNKNOWN
} AppDispatchState;

typedef struct {
    AppDispatchState state;
    entelea_result_t result;
} AppDispatch;

typedef struct {
    uint16_t interface_version;
    uint16_t struct_size;
    uint32_t features;
    entelea_result_t (*prepare)(void *ctx, const AppLaunchSpec *spec,
                               AppRuntimeHandle *out);
    AppDispatch (*start)(void *ctx, AppRuntimeHandle handle,
                         const AppRuntimeCommand *command);
    AppDispatch (*submit)(void *ctx, AppRuntimeHandle handle,
                          const AppInvocation *request);
    AppDispatch (*cancel)(void *ctx, AppRuntimeHandle handle,
                          const AppRuntimeCommand *command,
                          uint64_t target_request_id);
    AppDispatch (*stop)(void *ctx, AppRuntimeHandle handle,
                        const AppRuntimeCommand *command);
    entelea_result_t (*query)(void *ctx, AppRuntimeHandle handle,
                             AppRuntimeSnapshot *out);
    entelea_result_t (*query_request)(void *ctx, AppRuntimeHandle handle,
                                     uint64_t request_id,
                                     AppRuntimeCallSnapshot *out);
    entelea_result_t (*ack_request)(void *ctx, AppRuntimeHandle handle,
                                   uint64_t request_id);
    entelea_result_t (*release)(void *ctx, AppRuntimeHandle handle);
} AppRuntimeOps;

typedef struct {
    uint32_t runtime_kind;
    const AppRuntimeOps *ops;
    const void *config;
    void *ctx;
} AppRuntimeBinding;
```

`AppManagerConfig` 持有后端绑定表。装配层初始化 `ctx` 时应用对应的只读配置。
`prepare/start/submit/stop/query/query_request/ack_request/release` 是必选入口。
`features` 声明后端是否支持单次协作取消；仅声明该能力时要求 `cancel`。否则按已批准的
实例停止策略处理，没有该权限则拒绝，不把取消权限当作停止权限。

- `AppLaunchSpec` 绑定版本摘要、实例代际、已验证载荷引用、启动入口和宿主资源配置。
  `prepare` 预留后端记录和邮箱，失败时归还预留且不运行 App。后端工作线程在
  `start` 后建立隔离环境，环境就绪后才运行 App。`release` 仅在确认执行和宿主调用均已
  结束、结果已结算时回收记录。未启动的预留可以直接释放。
- `start/submit/cancel/stop` 都返回提交状态。`NOT_SENT` 带拒绝原因，并保证该请求未交给
  后端执行。`QUEUED` 带 `ENTELEA_PENDING`，表示后端接手。`DISPATCH_UNKNOWN` 表示无法
  证明是否接手，保留请求记录并进入对账，禁止盲目重发。取消请求的提交结果和被取消请求的
  停止证据分别记录。同一实例同一请求的结果保留到确认消费，去重期限由 Broker 账本决定。
- `query` 读取实例代际、就绪/退出状态和清理证据。`query_request` 按实例和请求 ID 读取
  执行阶段、提交证据、结果码以及有界结果或证据引用。后端可报告待执行、执行中或已结束，
  由 Broker 映射成对外状态。`ack_request` 在管理器完成消费且 Broker 已记录所需结果后
  才释放结果槽。通知只负责唤醒，可以合并。终态槽、停止与取消容量在受理时分别预留，
  普通遥测不能占用。
- 函数表入口只做有界工作。提交接手前复制所需字段或持有有明确释放点的缓冲引用。
  回传快照使用调用方提供的有界缓冲，后端保留原记录直到确认消费。初始化核对函数表
  版本、大小和必要入口。未实现所需行为的后端拒绝对应请求。

| 后端 | 首批映射 |
| --- | --- |
| Linux 隔离进程 | Linux 适配器管理隔离环境、启动入口、进程树与健康。使用启动器创建的私有 Unix 域 `SOCK_SEQPACKET` 通道。常驻进程和由解释器启动的程序采用同一消息合同 |
| Zephyr WAMR/Wasm | 适配器管理模块、实例和来宾缓冲，按版本绑定导出操作和导入宿主 API |
| Zephyr Lua | 适配器管理 Lua 状态、分配器、受限库、导出函数和宿主绑定。首批分别验证 VM、宿主 C 调用和物理输出的停止边界。生产隔离与停止能力待实测裁决 |

三条路径使用同一逻辑 schema 和同一组测试向量。Linux IPC 信封明确版本、消息类型、
请求 ID 和载荷长度，载荷使用有界 CBOR 子集。Zephyr 通过来宾绑定投影为同一逻辑类型，
不复制 Linux 信封。字段编号、最大尺寸和新来宾 ABI 由实现固定并写入版本化合同。

- **Linux**：启动器为每个实例创建私有通道，宿主把通道绑定到该实例代际。握手校验
  协议版本和已签名声明对应的接口。通道仅授权此实例，启动器限制描述符继承，宿主
  拒绝未声明的描述符传递和畸形消息。C、Rust、Python 等程序可用各自的协议绑定。
- **Wasm**：以版本化导出入口接收操作 ID 与来宾缓冲区，宿主检查来宾地址范围、
  缓冲长度和输出上限后复制结果。常驻行为通过宿主调度的有界事件或定时回调推进。
- **Lua**：由绑定了实例身份的宿主调用注册入口，以受限值或缓冲区传递相同的
  操作语义。Lua App 也用宿主调度的事件或定时回调推进。运行时串行访问实例状态，
  宿主 C 调用的停止界限单独测量。运行时的步数和 CPU 时间分别记录，比较以同负载的
  墙钟延迟、资源占用和停止证据为准。

## 7. 表容量与实例代际

管理器在初始化时获得预分配的版本表、实例表、请求表和邮箱。每轮推进的上限
以及每种表的容量由 profile 提供。容量不足在提交前返回 `E_NOMEM` 或 `E_BUSY`。
每个活动实例记录 `manager_epoch / slot / generation`，早期代际的消息、回调
和请求不能影响新实例。代际耗尽时拒绝继续分配该标识。管理器重启后先对账并更换
epoch，旧句柄失效。未确认终止的实例独立保留资源与清理责任。

## 8. 操作调用

1. Broker 通过 `app_list_operations()` 查询已验证的操作声明，先按调用者权限过滤，再向 AI Core
   返回 `description`、输入/输出 schema 引用、包摘要、接口版本、可用实例代际和就绪状态。
   每页同时限制条数和总编码字节，超出分页或上下文预算时不截断操作声明。就绪状态与权限在调用时复查；
   旧目标失效时由调用方重新发现，不自动切换实例或版本。
2. Broker 在可信上下文绑定调用主体、参数摘要、幂等键、预算和截止时间。验证参数 schema、
   版本资格、实例就绪和授权，预留请求、调度和结果槽，再持久化 `ACCEPTED` 后确认受理。
3. 调度前重查目标代际、版本资格、授权代次和截止时间。仍处于 `ACCEPTED` 时若资格失效，
   以 `CANCELLED / effect=NONE` 结算，并另记原因。Broker 在交出执行权前持久化
   `RUNNING`，适配器补充实际进入 App 的证据。若后端证明 `NOT_SENT`，登记
   `FAILED / effect=NONE`。若可能已交付且缺少效果证据，进入对账。终态转换沿用
   [Action/Receipt 合同](action-broker.md#6-receipt-状态机)。
4. 适配器关联请求 ID 和代际，校验输出 schema 与长度，向管理器提供运行证据。
   Broker 生成对外回执。涉及物理效果时，以对应 I/O 的独立回读为证据，App 返回值仅说明
   应用层结果。快环首批只提交有界异步请求，结果通过关键事件投影和账本查询消费。

```mermaid
sequenceDiagram
    participant AI as AI Core
    participant B as Action Broker
    participant M as App Manager
    participant R as 运行时适配器
    participant A as App 实例
    participant G as 平台 I/O 与 Safety 网关

    AI->>B: 请求调用指定版本和代际的 Operation
    B->>M: 校验版本资格、实例就绪并预留执行槽
    B->>B: 持久化 ACCEPTED
    B->>M: 提交预留，进入待调度
    B-->>AI: ACCEPTED 与请求 ID
    B->>B: 复查授权与时限，持久化 RUNNING
    B->>M: 发放一次性调度许可
    M->>R: submit，绑定请求和实例
    R->>A: 执行 Operation
    A->>R: 请求宿主 I/O
    R->>B: 以宿主绑定的 App 主体提交子动作
    B->>G: 授权后提交 I/O
    G-->>B: 独立回读与关联证据
    B-->>R: 子动作结果
    R-->>A: 返回 I/O 结果
    A-->>R: 返回 Operation 结果
    R-->>M: 可查询的执行记录
    M-->>B: 应用结果与证据引用
    B->>B: 持久化终态
    B-->>AI: 终态回执
```

首批可用同一个测试 App 合同对拍三种后端。App 启动后周期性发布 `status`，并声明
`set_output(enabled: bool)`。该操作只请求一个已授权的低风险测试通道。Broker 为
宿主 I/O 分配子请求并关联 App 调用。验收时把调用目标、请求值与独立回读关联到同一
证据。只有应用结果和所要求的读回均满足契约，父调用才报告 `SUCCEEDED / effect=CONFIRMED`。
子动作若已确认输出、父调用随后失败，保留子动作回执并由父调用引用。按 V1 合同，
父调用以 `FAILED / effect=UNKNOWN` 结算，通过关联证据
呈现已确认的子动作效果。只有能证明无外部效果时才使用 `FAILED / effect=NONE`。

常驻 App 可发布声明过的状态和事件。源身份由宿主绑定，宿主校验代际、类型、大小和
速率，记录来源时间及其质量、宿主接收时间和序号。普通事件采用有界合并或降采样。
真实 I/O 回读、实例退出和动作终态分别以平台网关、实例记录与 Broker 账本为准。

## 9. 长时操作

搜索、编译、EDA/CAD 和分析等长时工作可由 App 提供异步操作。请求和
取消均经 Action Broker，运行时按策略隔离进程并约束工作区、输出与资源。
有产物时记录证据。新 App 候选仍走正常的验证和试用流程。

## 10. 权限与数据

App Manager 维护已验证的操作目录和实例事实；平台发布可用资源及约束，目录条目本身不授予权限。
Broker 分别判定调用者能否调用指定实例的操作，以及 App 能否在该调用下访问宿主资源。
宿主从已绑定通道或 VM 上下文取得 App 实例主体，从可信在途记录取得调用上下文。有效
权限取 App 的版本授权、该调用获准委托的资源范围和本机策略的交集，并检查剩余预算。
首批以整个 App 实例作为隔离单位。Linux 的操作处理器与后台线程共享实例身份，
通道认证的粒度为实例。宿主要求 I/O 请求携带父调用的关联 ID，在当前通道绑定的
实例代际下匹配唯一有效的在途记录。过期或不匹配的 ID 直接拒绝，迟到消息不能归入
下一次操作。关联 ID 只用于查找记录，授权来自可信记录。I/O 子动作的截止时间和可用
预算受父调用约束。宿主在父调用完成、超时或撤销时关闭上下文。实例内线程共同承担
窗口内宿主调用的责任。按线程或调用隔离需要独立执行域，后台 I/O 授权另行评审。

撤销与新提交通过同一授权代次排序。已提交的请求进入停止或对账。硬件网关在提交前
复查有效授权与 L0 状态。处理宿主调用和回读的执行面独立推进，App 发起的 I/O 子动作
可以在父调用仍等待结果时完成。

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

- 接受停止后先关闭新调用。正常停止等待已在途工作在限定时间内结束，超时按平台策略
  请求取消或停止，并保留后端记录。策略撤销立即关闭授权入口和后续受控 I/O。
- 停止成功要求适配器证明进程树或 VM 工作已终止且资源已回收。未能证明时，停止回执可为
  `FAILED / E_TIMEOUT / effect=UNKNOWN`，实例保持受限，继续对账。
- 取消单次请求与停止实例各有独立请求 ID。Broker 在发出已准入的取消请求前关闭目标调用的
  宿主权限，再等待取消生效的证据。取消超时时保留清理责任，按原调用的
  截止时间和执行证据结算。终态回执保持原样，后续查证按 Broker 合同追加关联证据。
- Wasm/Lua 的 VM 执行、宿主 C 调用与物理输出分别验证停止条件。VM 或进程退出只证明
  对应执行面已停止，物理输出按 Safety 与读回合同确认。效果未知的非幂等操作不自动重发。

## 14. 崩溃恢复

启动时先关闭普通调用入口，恢复交付服务的版本资格和 Broker 的回执记录，然后由
适配器核对上一代的执行面残留。运行时私有句柄、PID 与 VM 指针不写入公共持久记录。

- Linux 首批按宿主记录的隔离域清理旧实例。确认进程树退出并清理完成后才允许启动
  新代际。同一次系统启动内，管理器进程重启仍须执行这一步。
- Zephyr 管理线程重启时仍需核对 VM 与宿主调用。整机复位能结束旧 VM 时，仍需从
  Safety 和设备反馈核实外部状态。
- 已受理请求无可靠交付证据时先对账。无法证明执行或清理结果的实例保持 `UNKNOWN`、
  受限且继续占用其资源。损坏记录进入受限恢复。依赖就绪且有有效版本资格时，才可启动
  新代际。

## 15. AI Core 交互

AI Core 可：

- 查询实例和能力；
- 提交 start/stop/upgrade 目标；
- 发现并请求调用 App 声明的操作；
- 读取 Receipt/health。

不能：

- 构造 principal；
- 改 manifest/capability；
- 跳 verify/trial；
- 复活 revoked app；
- 把 memory/affect/confidence 当权限。

## 17. 验收与负测

- **宿主合同**：用可注入时钟和假后端对拍启动、就绪、调用、取消、停止与恢复。覆盖握手失败、截止时间失效、受理后未提交、提交未知、重复和迟到结果、运行时退出。旧代际的事件和回执不得影响新实例。
- **容量与权限**：覆盖槽满、消息过长、结果槽未确认、manifest/摘要不匹配和实例串权。快环与慢环使用同一授权规则。验证普通事件洪峰不影响取消、停止、回读和终态查询。
- **平台对拍**：Linux 隔离进程与 Zephyr WAMR/Wasm、Lua 均运行等价的常驻 `status`、`set_output(enabled: bool)` 用例。覆盖正常、越权、回读缺失、普通遥测满载、取消超时和重启对账。Zephyr 先跑 `native_sim`，再在同一块 ESP32-S31 开发板上分别测量两个后端。
- **物理闭环**：AIC-3 使用低风险夹具验证 `Operation → App → I/O 授权 → Safety 网关 → 独立回读`。检查越权时无输出变化，以及提交后读回缺失时的 `effect=UNKNOWN`。按 HLD 记录资源、延迟和实际停止证据。

## 18. 指标

- no grant outside intersection；
- unknown app effects auto-retry = 0；
- untracked process/child = 0；
- stable digest mismatch acceptance = 0；
- max instances/resource usage within profile；
- start/stop latency and p99 measured。

## 19. 首批设计结论与依据

本轮已确认 §3–§10 的操作发现、生命周期、运行时映射、授权与回执方案。
实现时补全内部结构、线协议字段编号、分页与队列容量，并以假后端和共享测试向量验证；
这些细节不能改变已确认的生命周期、兼容和副作用边界。按需启动、滚动升级、多实例路由、
App 数据迁移和生产运行时留待相应批次。详见 [HLD 决策与实施边界](../hld.md#25-决策与实施边界)。

- [Zephyr Device Driver Model](https://github.com/zephyrproject-rtos/zephyr/blob/main/doc/kernel/drivers/index.rst) 将只读配置、可变实例数据和函数表分开。本设计借鉴这一结构。
- [OCI Runtime Specification 1.2.1](https://github.com/opencontainers/runtime-spec/blob/v1.2.1/runtime.md) 区分环境创建、程序启动、状态查询和资源销毁。本稿增加应用就绪判据，现阶段仅借鉴状态边界。
- [WebAssembly Component Model 的 WIT](https://component-model.bytecodealliance.org/design/wit.html) 将导入与导出作为显式接口合同。本稿把 App 提供的操作与它需要的宿主接口分开，首批使用各运行时的轻量绑定。
- [Linux unix(7)](https://www.man7.org/linux/man-pages/man7/unix.7.html) 说明 `SOCK_SEQPACKET` 保留消息边界和发送顺序。本稿同时要求由可信启动器绑定实例，调用权限继续由 Broker 裁决。

## 20. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD | 设计基线已保留；Common 依赖归属已在 T1 获所有者批准 |
| 实现 | 未开始 |
| 实现验证与验收 | 未开始 |
