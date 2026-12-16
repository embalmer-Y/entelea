# 低层设计（LLD）：App Manager 与受限运行时

> 本文遵循[术语与文档写作规范](../terminology.md)。
> [App](../terminology.md#term-app)（受管软件单元）的
> [manifest](../terminology.md#term-manifest)、
> [Operation](../terminology.md#term-operation)（可调用操作）、实例生命周期
> 和调用关联由 App Manager 拥有；版本资格由
> [更新/交付](update-delivery.md)拥有，授权与 Receipt 由
> [Action Broker](../terminology.md#term-action-broker) 拥有。
> [Receipt](../terminology.md#term-receipt) 的
> [`state`](../terminology.md#term-receipt-state)、
> [`result`](../terminology.md#term-receipt-result) 和
> [`effect`](../terminology.md#term-receipt-effect) 是三类不同事实。
> 2026-12-03 已确认
> [Architecture Increment](../terminology.md#term-aic) 3（AIC-3）的共享
> 数据模型、调用、生命周期和平台映射。
> 本文 C 接口是源级设计，不是已发布
> [C ABI](../terminology.md#term-c-abi)；字段编号、容量和编码由实现合同
> 固定并由测试保护。

## 1. 责任与权威

App Manager 拥有以下权威：

- App manifest 和已验证 Operation 目录的共享视图；
- App 实例启动、就绪、停止、健康、崩溃和恢复状态；
- 版本引用、实例 [generation](../terminology.md#term-generation)、请求关联
  和运行时证据的组织；
- 公共管理 API、平台运行时端口与实例容量规则。

运行时隔离由
[platform adapter](../terminology.md#term-platform-adapter)（平台适配器）
实现，可以使用固定原生服务、Wasm、Lua、隔离进程或容器。适配器只实现
`AppRuntimeOps` 和平台 [evidence](../terminology.md#term-evidence)，不重新
定义 App lifecycle。

交付服务拥有版本验证、candidate、trial、stable、rollback 和撤销资格。
Broker 拥有 [`principal`](../terminology.md#term-principal)、
[`capability`](../terminology.md#term-capability)、
[`budget`](../terminology.md#term-budget)、审批、
[Action](../terminology.md#term-action) 调度和 Receipt。
[AI Core](../terminology.md#term-ai-core) 只能请求管理 App 或调用 App
提供的 Operation，不能直接创建实例、授予权限或修改版本状态。在
[Experiment Profile](../terminology.md#term-experiment-profile) 中，它可以
按预批准 policy 请求生成候选、自动试用、冷切换和回滚；资格仍由
Update/Delivery，实例仍由 App Manager，权限仍由 Broker 判定。

首批验证范围见 [HLD 的 AIC-3](../hld.md#aic-3-首批平台与运行时验证)。

## 2. App 的运行与接口

App 是拥有 [identity](../terminology.md#term-identity)、依赖、资源和数据域的
受管软件单元。它不等同于进程。同一 App 可以由进程、Wasm、Lua 或其他
运行时承载。它可以独立提供业务功能，并按需声明零个或多个 Operation。

例如，平台可将定期巡检指定为[受保护系统 App](../terminology.md#term-protected-system-app)，
限制个体自行停用或替换它。巡检可以报告设备状况，不能承担必须在
应用服务失效时仍然工作的[底层保护](safety-identity.md#fixed-control)。

App 分别声明启动方式、Operation、事件和所需
[host](../terminology.md#term-host) 接口。
[`manifest`](../terminology.md#term-manifest) 是这些需求和约束的结构化
声明；声明本身不授予 capability、
[permit](../terminology.md#term-permit) 或执行权。Broker 必须将 manifest、
交付资格、设备
[`policy`](../terminology.md#term-policy) 和运行时健康交集后，才可准入调用。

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
App Manager 使用 Common 的结果码、
[instant](../terminology.md#term-instant)、
[digest](../terminology.md#term-digest)、
[schema](../terminology.md#term-schema) 和缓冲所有权规则，但不继承平台
执行状态或 Receipt 语义。管理 API 通过 Common 时钟接口注入时基，以便测试
deadline 与恢复。

`platform/linux/` 和 `platform/zephyr/` 只实现各自的启动、隔离、消息编码、
运行时调度和资源回收。平台 Adapter 的状态和证据进入 App Manager 的实例
事实或 Broker 的执行证据，但不得修改公共 lifecycle。

## 3. 共享数据模型

Linux 和 Zephyr 共用一套 C 源级类型与校验规则。内存中的 C `struct`、平台
函数表和序列化协议各自版本化。跨进程、host/guest 和持久记录边界必须通过
显式 [schema](../terminology.md#term-schema) 与
[serialization](../terminology.md#term-serialization) 投影；字段大小、长度、
字节序和兼容规则由各自格式定义，并遵循
[Common schema、序列化与版本规则](common.md#7-schema序列化与版本投影)。

| 对象 | 最小字段 | 权威来源 |
| --- | --- | --- |
| `AppVersionRef` | `app_id`、`version`、`package_digest` | 交付服务验证的包记录；版本与 digest 固定实际载荷。可运行 profile 由单独资格快照与 candidate epoch 绑定，不扩张 V1 引用 |
| 模型生成候选来源 | `generator_ref`、模型/会话版本、目标 profile、输入/测试 digest、父版本 | 作为 Package/Artifact provenance；不改变版本资格或实例身份 |
| `AppManifest` | `schema_version`、目标平台/架构、`runtime_kind`、`entry_ref`、启动策略、依赖/健康、资源上限、host 需求、Operation/Event 表 | App Manager 解释的已验证声明；`entry_ref` 由 Adapter 映射到包内入口 |
| `AppOperationDecl` | 稳定 `operation_id`、`interface_version`、`description`、输入/输出 schema、长度/时限/消耗上限、副作用类别、调用者 capability 集合 | 嵌入 `AppManifest`；声明不授予权限，Broker 仍复查 policy 和执行约束 |
| `AppEventDecl` | `event_id`、schema、最大长度/速率、data class | 嵌入 `AppManifest`；来源 identity 和优先级由可信 host 给出 |
| `AppInstanceRef` | `manager_epoch`、`slot`、`generation` | App Manager 分配；同槽重新启动产生新 generation |
| `AppInstanceRecord` | 版本、实例、运行状态、健康/有效期、grant revision、资源预留、私有 runtime handle | App Manager 根据可信运行时 evidence 维护 |
| `AppInvocation` | `request_id`、版本/实例/Operation 引用、参数 digest 或有界载荷、[deadline](../terminology.md#term-deadline) | Broker 准入后形成的本地快照；授权和 budget 留在 Broker 请求记录 |

Operation 身份为 `app_id + operation_id + 接口版本`。Operation ID 在同一
App 内必须保持稳定，删除后不得复用。不兼容变更必须提升接口主版本。
首批要求接口版本与输入/输出 schema 引用精确匹配，不做隐式转换。

App 声明的资源与 host 能力需求只用于验证和路由。最终授权来自已验证包、
trial/stable 资格、设备 policy、host 可用约束和本次
[scope](../terminology.md#term-scope)/capability 交集。
整包 digest 由 Update/Delivery 计算并放入版本引用；包内 manifest 必须绑定
载荷 digest。Operation、Event 和 host 接口声明必须由签名覆盖，或由可信
装配清单与载荷 digest 绑定。

AIC-3 可以使用受信测试装配配置声明和校验测试载荷；没有验证过的声明不得
暴露 Operation。生产包格式由后续交付批次定义，不引入旧格式兼容层。

`description` 是面向 AI Core 的简短 UTF-8 操作说明，列出用途、适用场景和重要
副作用。新清单的每项操作必填，长度为 1 至 256 个 UTF-8 字节；可信装配补充声明也遵循
此规则。`description_len` 不含终止符，宿主拒绝缺失、空值、非法 UTF-8 或超长声明。
说明与 Operation 声明一起绑定到已验证版本。AI Core 只能将它作为 App 提供
的参考数据；参数和返回值以 schema 为准，权限仍由 Broker 裁决。
例如，`set_output` 可描述为「设置测试通道的目标状态。实际输出以独立回读为准。」

以下 C 类型只展示 host 侧源级接口形状，不发布 C ABI，也不定义
[wire protocol](../terminology.md#term-wire-protocol)。示例头文件和结果类型
随新公共合同实现，目前不提供头文件。Operation 说明用于发现，数字 ID
和接口版本用于路由。

`entelea_result_t` 和 `entelea_instant_t` 的基础语义来自 Common；本文只
规定它们在 App 调用、实例和
[deadline](../terminology.md#term-deadline) 中的领域含义。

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

`AppInstanceSnapshot` 是查询投影。管理记录另持 backend handle、健康细节和
资源预留。`AppManifestView` 只展示入口与声明表；完整清单还包括依赖、
资源和授权请求。管理器复制清单或持有经验证的不可变 snapshot，版本、
实例和在途请求必须占用有界槽位。

装配方提供缓冲区和容量。Zephyr 可以静态分配，Linux 可以在初始化时分配同一
逻辑结构。`args` 指向 host 已校验的缓冲区；wire protocol 必须显式编码
字段和载荷。授权与
[budget](../terminology.md#term-budget) 由可信 host 关联到请求记录。

`APP_INSTANCE_UNKNOWN` 只表示 App Manager 无法确认实例存活、清理或恢复
状态；它不是 Receipt `state=UNKNOWN`。V1 Receipt 没有 `UNKNOWN` state，
Action 的不确定效果只写入 `effect=UNKNOWN`。

示例中的 `package_digest[32]` 和 `args_digest[32]` 是所属 schema 的紧凑
投影；实现前必须固定唯一算法 ID、长度、字节序和
[canonical bytes](../terminology.md#term-canonical-bytes)，不得把裸数组
当作跨 schema 通用 digest。PID、VM pointer、文件描述符与 RTOS object 只由
Adapter 持有，不进入公共 wire schema。

各平台可以为同一逻辑 App 交付不同包，但必须保留相同 `app_id`、Operation
ID 和接口语义。每个包仍以本机验证的 digest 绑定。测试对拍比较调用结果、
instance state 和 Action effect 语义；平台包格式、资源计量和
[guest ABI](../terminology.md#term-guest-abi) 可以不同。

## 4. 生命周期

包资格、运行实例和单次 Action 是三个独立状态域。它们通过版本
digest、实例 generation 和 request ID 关联，任何一层都不得替代另一层。

| 对象 | 主路径 | 故障与恢复 |
| --- | --- | --- |
| 包版本 | 暂存 → 验证 → 待确认 → trial → stable | Update/Delivery 处理拒绝、撤销、stable 选择和 rollback；App Manager 槽位不授予资格 |
| 运行实例 | `APP_INSTANCE_STARTING → APP_INSTANCE_READY → APP_INSTANCE_STOPPING → APP_INSTANCE_STOPPED` | 停止/清理完成进入 `APP_INSTANCE_STOPPED`；启动或运行失败且清理完成进入 `APP_INSTANCE_FAILED`；存活或清理不明进入受限的 `APP_INSTANCE_UNKNOWN` |
| 单次 Action | `ACCEPTED → CANCELLED` 或 `ACCEPTED → RUNNING → SUCCEEDED / FAILED / CANCELLED` | 按 [Broker 状态机](action-broker.md#6-receipt-状态机)分开记录 `result` 和 `effect`，取消效果由原回执的前态决定 |

实例启动必须先固定 Update/Delivery 已授予执行资格的版本，再预留实例槽和
资源。创建运行环境后启动程序。Adapter 只有能证明端点绑定、启动握手和声明
的就绪条件均满足时，App Manager 才能发布 `APP_INSTANCE_READY`。

进程存活、实例就绪和 health
[freshness](../terminology.md#term-freshness) 必须分别记录。停机开始时先
关闭新
调用，再请求停止并等待进程树、VM 或 host 工作终止 evidence，最后回收
资源。

AIC-3 首批必须在每个测试环境预启动一个实例，每实例只允许一个在途普通
Operation，异步执行；第二个普通调用返回 `ENTELEA_E_BUSY`。停止、取消、
撤销、host I/O 子请求和 Receipt 对账不占普通调用槽，必须各自预留推进
容量。

发布 `READY` 前必须通过首次健康检查；health 过期必须关闭新调用。按需冷
启动、滚动升级和多实例路由不在首批范围。版本切换必须先关闭旧实例入口，
确认在途调用和停止结果，再以新 generation 启动。启动和停止自身也有
Action Receipt；调用失败时不得静默切换到其他实例。

<a id="protected-system-app"></a>
### 4.1 受保护系统 App

独立部署策略指定受保护的 App 身份、适用设备、必需时段和允许的维护
范围。保护状态不由 App 自报，不能从包名、预装位置或常驻状态推断。
App Manager 按可信策略和获准版本管理实例。AIC-3 预启动的测试实例
不会因此成为受保护系统 App。

平台可按策略安排开机启动、定时巡检或事件回调，不依赖 AI Core 主动发起。
启动和受控调用仍须经 Broker。个体可以查询获准的状态或申请调用公开
操作，但不得自行修改、禁用、卸载或替换受保护系统 App，也不得停止
必需实例。保护不授予 App 额外权限。后台回调不能借用已结束的父调用
访问 I/O，也不改变 §10 对 AIC-3 后台 I/O 的限制。

必要的安全停止、撤权和故障隔离优先。经独立授权的维护可以停机，
按[交付规则](update-delivery.md#10-安全与能力边界)更新或回滚。恢复时先按
§14 对账，重查当前保护策略、版本资格和实例健康。无法确认时报告故障，
关闭依赖该实例的新调用，不得强行重启或换用同名 App。

## 5. 公共管理 API

以下接口描述可信装配层内部使用的逻辑
[API](../terminology.md#term-api)。AI Core 和 App 不直接调用 C 管理函数；
它们必须通过 Broker 或已声明 Adapter 协议提交 Action。
启动、停止、调用与取消的入口只接收 Broker 在可信本地上下文形成的请求。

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

Update/Delivery 通过 `app_register_verified` 登记其已经验证的版本引用和
manifest，通过 `app_apply_eligibility` 发布 trial/stable/revoke 等资格变化。
`app_register_verified` 不执行包验证、签名验证或晋升决策。

查询返回版本、接口、实例和就绪状态；Broker 必须按调用者权限投影结果。
`AppManagerConfig` 持有 backend binding 和容量配置。`AppManagerStorage` 由
可信 host 装配层提供，App 作者只接触 guest interface。
`AppAdmittedRequest` 是 Broker 在可信上下文建立的类型化请求，包含 start、
invoke、cancel、stop 及其目标。内部接口必须以 request ID 关联预留、提交和
evidence。

App Manager 分别记录实例运行状态和 health。health 过期时必须关闭新调用；
停止或重启仍须作为独立 Action 请求，经 Broker 准入。

`app_reserve_request` 固定输入并预留容量；预留期间请求对后端不可见。
Broker 按[回执持久化合同](action-broker.md#61-aic-3-持久化与调度边界)
持久化 `ACCEPTED` 后，才能调用 `app_commit_request` 并对外确认受理。
登记未成功且有独立证据时才可释放预留；提交结果不明必须先对账。

仍处于 `ACCEPTED` 且未调度即失效的请求可结算为
`state=CANCELLED/result=ENTELEA_E_CANCELLED/effect=NONE`，并记录原因。
已经提交的请求必须通过独立 cancel 或 stop Action 处理。同一 manager epoch
内，相同 request ID 和绑定信息的重复提交必须返回已有记录；ID 绑定不同内容
必须拒绝。新 epoch 必须拒绝旧请求重新绑定实例。

Broker 复查授权和 deadline 后，先持久化 `RUNNING`，再创建仅供可信 host
使用的一次性 `AppDispatchPermit`。这里的 permit 是 App Manager 内部调度
许可，不是 Physical I/O
[permit](../terminology.md#term-permit)，也不是可跨进程、跨设备或跨重启
转移的 capability。

`AppDispatchPermit` 绑定 request ID、参数 digest、目标版本和实例 generation、
grant revision 与 expiry。guest、[peer](../terminology.md#term-peer) 或网络
消息不得构造该对象。App
Manager 必须在调度前复查全部绑定和队列状态，并一次性消费。

进入 `RUNNING` 后，若派发失败且 Adapter 提供独立未提交证据，Broker 可记录
`state=FAILED`、对应错误 `result` 和 `effect=NONE`。若原动作从 `RUNNING` 取消，
即使尚未交给运行时，也必须记 `effect=UNKNOWN`。运行时在开始执行前必须
复查 deadline；资源 gateway 在提交受控 I/O 前必须复查授权和 Safety state。

`app_advance` 必须限制每轮处理量，只消费可查询的 backend evidence 并更新
实例状态。App Manager 向 Broker 交付应用结果和 evidence reference；Broker
确认已记录后，App Manager 才确认消费 Adapter 结果槽。

## 6. 平台兼容层

可信装配代码为每个后端绑定只读 `AppRuntimeOps`、只读配置和可变 `ctx`。
App Manager 按 `runtime_kind` 选择后端，并为每个实例固定 backend 和私有
handle。相同后端可以服务多个实例，但 guest 执行状态必须由 Adapter 隔离。

`AppRuntimeOps` 是 host 内部函数表，不是 C ABI、wire protocol 或
[guest ABI](../terminology.md#term-guest-abi)。同一构建使用匹配头文件；
App 包只声明 runtime kind 与接口需求。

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

`AppManagerConfig` 持有 backend binding table。装配层初始化 `ctx` 时必须应用
只读配置。`prepare/start/submit/stop/query/query_request/ack_request/release`
是必选入口。`features` 声明支持单次协作取消时还必须提供 `cancel`。
缺少必选入口或声明支持却未提供 `cancel` 时，初始化必须拒绝绑定。
未声明时不得调用 `cancel`。是否需要通知后端、能否停止实例，按
[单次取消与实例停止的条件](#13-停止取消与未知)分别判定。

- `AppLaunchSpec` 必须绑定版本 digest、实例 generation、已验证载荷引用、
  启动入口和 host 资源配置。`prepare` 预留 backend 记录和 mailbox；失败时
  必须归还预留且不运行 App。backend worker 在 `start` 后建立隔离环境，
  环境就绪后才能运行 App。`release` 只在实例执行和 host call 均已结束、
  清理已确认且结果已结算并确认消费时回收后端记录。尚未提交 `start` 的
  空闲预留可以直接释放。
- `start/submit/cancel/stop` 返回 `AppDispatch`。其中的 `state` 表示
  `AppDispatchState`，不代表 Receipt `state` 或 Action `result`。
  `APP_RT_NOT_SENT` 必须带拒绝原因，并有证据证明请求没有交给 backend。
  `APP_RT_QUEUED` 可以带 `ENTELEA_PENDING`，只表示 backend 接手，不能证明
  App 已开始执行。`APP_RT_DISPATCH_UNKNOWN` 表示无法证明是否交付，必须
  保留记录并对账，禁止盲目重发或写 `effect=NONE`。
- cancel 请求的 dispatch state 与被取消请求的 stop evidence 必须分别记录。
  同一实例和 request ID 的结果保留到确认消费；去重期限由 Broker
  [Receipt ledger](../terminology.md#term-receipt-ledger) 决定。
- `query` 读取实例 generation、就绪/退出状态和 cleanup evidence。
  `query_request` 按实例和 request ID 读取 backend 阶段、submission evidence、
  result 和有界输出/evidence 引用。backend `result` 是平台结果，不是
  `ActionReceiptV1.result`；Broker 必须按公共状态合同映射对外 Receipt。
- App Manager 消费结果、Broker 按合同完成记录后，才能调用 `ack_request`。
  要求持久化的终态写入失败时不得确认消费。`ack_request` 只释放该请求的
  结果槽，不释放实例记录或[执行额度](action-broker.md#91-执行额度与清理)。
  通知只负责唤醒，可以合并。terminal、stop 和 cancel 容量
  必须在受理时分别预留，普通 telemetry 不得占用。
- 函数表入口只做有界工作。接手提交前必须复制所需字段或持有明确释放点的
  [borrowed reference](../terminology.md#term-borrowed-input)。回传 snapshot
  使用
  [caller-provided buffer](../terminology.md#term-caller-provided-output)；backend
  保留原记录直到确认消费。初始化必须核对函数表版本、大小和必要入口。
  未实现所需行为的 backend 必须拒绝对应请求。

| 后端 | 首批映射 |
| --- | --- |
| Linux 隔离进程 | Linux Adapter 管理隔离环境、启动入口、进程树和 health；使用 launcher 创建的私有 Unix domain `SOCK_SEQPACKET` 通道 |
| Zephyr WAMR/Wasm | Zephyr Adapter 管理模块、实例和 guest buffer，并按版本绑定 export/import API |
| Zephyr Lua | Zephyr Adapter 管理 Lua state、allocator、受限库、export function 和 host binding；首批分别验证 VM、host C call 和物理输出停止边界；生产隔离与停止能力须实测裁决 |

三条路径必须使用同一逻辑 schema 和同一组测试向量。Linux IPC envelope
明确 version、消息类型、request ID 和 payload length，载荷使用有界 CBOR
子集。Zephyr 通过 guest binding 投影为相同逻辑类型，不复制 Linux envelope。
字段编号、最大尺寸和 guest ABI 由实现合同固定并版本化。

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

App Manager 初始化时获得预分配的版本表、实例表、请求表和 mailbox。每轮
推进上限和各表容量必须由 profile 提供。容量不足时必须在提交前返回
`ENTELEA_E_NOMEM` 或 `ENTELEA_E_BUSY`，不得降级为动态无限队列。

每个活动实例必须记录 `manager_epoch`、`slot` 和
[generation](../terminology.md#term-generation)。早期 generation 的消息、
回调和请求不得影响新实例。generation 耗尽时必须拒绝继续分配该标识。
App Manager 重启后必须先对账并更换 epoch；旧 runtime handle 必须失效。
终止未确认的实例必须独立保留资源与清理责任。

## 8. 操作调用

1. Broker 通过 `app_list_operations()` 查询已验证 Operation 声明，先按
   调用者 capability 过滤，再向 AI Core 返回 `description`、输入/输出
   schema、包 digest、接口版本、可用实例 generation 和就绪状态。每页必须
   同时限制条数和总编码字节；超出页面或上下文 budget 时不得截断单项声明。
   就绪状态和权限必须在调用时复查；旧目标失效时由调用方重新发现，不得
   静默切换实例或版本。
2. Broker 在可信上下文绑定 `principal`、参数 digest、
   [idempotency key](../terminology.md#term-idempotency)、budget 和 deadline。
   Broker 验证参数 schema、Update/Delivery 资格、实例
   就绪和授权，预留请求、调度与结果容量，再持久化 `ACCEPTED` 才确认受理。
3. 调度前必须复查目标 generation、版本资格、grant revision 和 deadline。
   仍处 `ACCEPTED` 时若资格失效，可结算为
   `state=CANCELLED/result=ENTELEA_E_CANCELLED/effect=NONE`，并记录原因。
   Broker 在交出执行权前持久化 `RUNNING`；Adapter 只补充实际 submission
   evidence。
4. 派发失败时，只有 Adapter 返回独立 `APP_RT_NOT_SENT` 证据，Broker 才可登记
   `state=FAILED`、对应错误 `result` 和 `effect=NONE`。若可能已交付且
   效果 evidence 不足，必须进入对账，不能由
   `APP_RT_DISPATCH_UNKNOWN` 推导 `effect=NONE`。终态迁移严格沿用
   [Action/Receipt 合同](action-broker.md#6-receipt-状态机)。
5. Adapter 关联 request ID 和 generation，校验输出 schema 与长度，并向
   App Manager 提供运行 evidence。Broker 生成最终 Receipt；涉及物理效果
   时必须使用 I/O 独立
   [readback](../terminology.md#term-readback)，App 返回值只说明应用层结果。
   AIC-3
   [Fast Loop](../terminology.md#term-fast-loop) 只提交有界异步请求，结果
   通过关键事件投影和 Receipt ledger
   查询消费。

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

首批必须用同一个测试 App 合同对拍三条后端。App 启动后周期性发布
`status`，并声明 `set_output(enabled: bool)`。该 Operation 只请求一个已授权
的低风险测试通道。Broker 为 host I/O 分配子 Action，并关联父 App Action。
验收必须把调用目标、请求值和独立 readback 关联到同一 evidence。

只有应用结果和合同要求的 readback 均满足时，父调用才可记录
`state=SUCCEEDED/result=ENTELEA_OK/effect=CONFIRMED`。子 Action 已确认输出
但父调用随后失败时，必须保留子 Receipt 并由父调用引用；父调用必须记录
对应终态 Action error 为 `result`，并使用 `state=FAILED/effect=UNKNOWN`。
只有独立证据证明父 Action 无外部效果时，才可使用 `effect=NONE`。

常驻 App 可以发布已声明状态和 Event。可信 host 必须绑定来源
[identity](../terminology.md#term-identity)，校验实例 generation、类型、
大小和速率，并记录来源时间、
[quality](../terminology.md#term-quality)、host 接收时间和序号。普通 Event
采用有界合并或采样。真实 I/O readback、实例退出和 Action terminal state
必须分别以平台 gateway、App 实例记录和 Broker Receipt ledger 为准。

## 9. 长时操作

搜索、编译、EDA/CAD 和分析等长时工作可以由 App 提供异步 Operation。
请求和 cancel 仍必须经过 Broker；runtime 仍须按 policy 隔离进程，并约束
workspace、output、network 和 resource budget。有
[Artifact](../terminology.md#term-artifact) 时必须记录 source、digest 和
evidence reference。新 App candidate 仍须通过正常验证和 trial 流程。模型或 AI Core 生成的
候选与其他候选采用同一 Package/Operation schema；来源标签不能减少验证。

## 10. 权限与数据

App Manager 维护已验证 Operation 目录和实例事实；平台 Adapter 发布可用
资源及约束。目录项只说明“可调用目标”，不授予权限。

Broker 必须分别判定：

1. 调用方是否可以调用指定实例的 Operation；
2. App 实例是否可以在该调用下访问特定 host resource。

可信 [host](../terminology.md#term-host) 从已绑定通道或 VM 上下文取得
App 实例 `principal`，从可信在途记录取得调用上下文。有效授权必须取 App
版本授权、父调用获准委托 scope 和本机 policy 的交集，并检查剩余 budget。

AIC-3 以整个 App 实例作为隔离单位。Linux 的 Operation handler 与后台线程
共享实例 identity，通道认证粒度为实例。host 必须要求 I/O 子 Action 携带
父调用关联 ID，并在当前通道绑定的实例 generation 下匹配唯一有效记录。
过期或不匹配 ID 必须拒绝；迟到消息不得归入下一次 Operation。关联 ID
只用于查找记录，授权必须来自可信记录。

子 Action deadline 和 budget 必须受父调用约束。父调用完成、timeout 或
撤销时，host 必须关闭相关上下文。实例内线程共同承担该窗口 host call
责任。按线程或单次调用隔离需要独立执行域；后台 I/O 授权不属于 AIC-3。

撤销与新提交必须按同一 grant revision 排序。已经提交的请求进入 stop 或
对账。硬件 gateway 在提交前必须复查有效授权、Safety revision 以及独立保护
与底层控制的状态。
host call 与 readback 可以独立推进，App I/O 子 Action 可以在父调用等待时
先终结。

一个 App 不得读取：

- 其他 App namespace；
- SecretStore；
- audit/policy 的可写面；
- raw stable/candidate slot；
- 其他 instance principal。

## 11. 资源与依赖

App Manager 与平台 Adapter 必须共同维持以下资源边界：

- CPU/thread/process/job；
- RAM/stack/heap/file/output；
- network/egress/model token；
- I/O capability；
- startup/stop deadline；
- dependency subset。

[Fast Loop](../terminology.md#term-fast-loop) slot 与
[Slow Loop](../terminology.md#term-slow-loop) worker 必须分池或使用显式共享
budget。Slow worker 不得饿死
[Safety Path](../terminology.md#term-safety-path) 或固定 Fast Loop service。
资源耗尽时必须拒绝新启动，不得静默降低已声明隔离或输出预算。

## 12. 试用与稳定

- App candidate 必须绑定 manifest、digest、permission、version、slot 和 epoch。
- trial 只对该 candidate bytes 生效。
- stable record 只对已绑定 digest 和权限生效。
- `confirm/promote` 必须来自可信调用方和独立 policy，不由 App Manager
  自行生成。
- 在 Production Profile 中，模型或 Agent 自述不等于
  [Owner](../terminology.md#term-owner)/User confirmation。
- 在 Experiment Profile 中，独立 policy 可以预先授权自动
  `trial`/`promote`；`promotion` 仍由 Update/Delivery 结合验证器、健康、
  budget、rollback anchor 和候选 digest 产生，不由模型自签或 App Manager
  自报结果。
- trial 期间产生的 data 不得未经明确晋升进入 stable。

Update/Delivery 拥有 candidate/trial/stable/rollback 资格；App Manager 只
消费已验证资格和运行时事实。Broker 仍对确认、晋升和回滚 Action 逐次判权。

## 13. 停止、取消与未知

- 单次 `cancel` 和实例 `stop` 必须分别经 Broker 判权，各用独立的请求 ID
  和回执。取消权限不包含停止实例的权限。
- 能证明尚未交给后端时，取消获准后阻止派发，使未消费的调度许可失效，
  无需停止实例。按[原回执前态](action-broker.md#6-receipt-状态机)结算取消：
  从 `ACCEPTED` 直接取消记 `NONE`，从 `RUNNING` 取消仍记 `UNKNOWN`。
- 后端已接手或交付不明时，按以下条件判权。获准后，Broker 必须先关闭
  目标调用的 host 权限，再通知后端。
  - 支持协作取消：按实例代际和 `target_request_id` 调用 `cancel`。即使
    常驻实例只有一个在途调用，也不得因此停止整个实例。
  - 不支持协作取消：只有已批准的实例停止策略允许且 Broker 另行批准
    `stop`，才可停止该实例。否则拒绝，不发送停止请求，也不改写原回执。
- 接受 stop Action 后必须先关闭新调用。正常停止可以等待在途工作在限定
  时间内结束；超时后按平台 policy 请求 cancel 或强制 stop，并保留
  backend 记录。policy 或 grant 撤销必须立即关闭授权入口和后续受控 I/O。
- 只有 Adapter 证明该实例涉及的进程树、VM 和 host 工作均已终止且资源
  已回收，才能报告停止成功。`stop` 已进入 `RUNNING`，超时仍无法确认停止时，
  停止回执可以记 `state=FAILED/result=ENTELEA_E_TIMEOUT/effect=UNKNOWN`。
  存活或清理不明的实例保持 `APP_INSTANCE_UNKNOWN`，拒绝新调用并继续占用相应资源。
- 单次取消超时也必须继续对账。Broker 根据原动作的 deadline、提交和停止
  证据按[回执状态机](action-broker.md#6-receipt-状态机)结算。取消或停止
  请求的返回值不能代替目标调用的停止证据。
- Receipt [terminal state](../terminology.md#term-terminal-state) 不得被迟到
  evidence 回写。迟到 readback 只能作为
  关联 evidence 追加。
- Wasm/Lua 的 VM 执行、host C call 和物理输出必须分别验证停止条件。VM
  或进程退出只证明相应执行面停止；物理输出必须按 Safety 和独立 readback
  合同判断。`effect=UNKNOWN` 的
  [非幂等](../terminology.md#term-idempotency) Action 不得自动重放。

## 14. 崩溃恢复

启动时必须先关闭普通调用入口，恢复 Update/Delivery 资格和 Broker Receipt，
然后由 Adapter 核对上一 generation 的执行面残留。runtime 私有 handle、PID
和 VM pointer 不得写入公共持久记录。

- Linux AIC-3 必须按 host 记录的隔离域清理旧实例。只有进程树退出和清理
  证据完整时，才可启动新 generation。同一 boot 内 App Manager 重启也必须
  重复该检查。
- Zephyr manager thread 重启时必须核对 VM 与 host call。整机复位结束旧 VM
  后，仍须从 Safety 和设备
  [feedback](../terminology.md#term-feedback) 核实外部状态。
- 已受理请求缺少可靠 submission evidence 时必须先对账。无法证明执行或
  清理结果的实例保持 `APP_INSTANCE_UNKNOWN`、受限并继续占用资源。
- 损坏记录必须进入受限恢复。只有依赖就绪且 Update/Delivery 给出有效版本
  资格时，才可启动新 generation。

## 15. AI Core 交互

AI Core 可以：

- 查询已获权过滤的实例和 Operation；
- 请求开发工具或受控远端模型生成 Lua/App candidate；
- 在 [§4.1](#protected-system-app) 的管理边界内提交 start、stop 或版本切换 Action 候选；
- 在 Experiment Profile 包络内请求自动 shadow/trial、实验 stable
  promotion 和 rollback；
- 发现并请求调用 App 声明的 Operation；
- 读取 Broker 允许投影的 Receipt 和 health。

AI Core 不得：

- 构造 `principal` 或 App instance identity；
- 修改 manifest、schema、capability、policy 或 grant；
- 跳过 verify、trial、stable 或 rollback gate；
- 复活 revoked App；
- 将 Memory、[Affect/Drive](../terminology.md#term-affect)、
  [confidence](../terminology.md#term-confidence) 或模型文本当作权限；
- 直接调用 AppRuntimeOps、VM/进程或 host driver。

模型生成的候选不得直接覆盖当前 active instance、Lua state 或 guest
memory。生成、加载和验证使用独立 candidate 实例/slot；在 API 边界完成
在途调用后冷切换 generation，失败时回到已验证 rollback slot。AIC-3
仍只承诺单 active instance；额外 shadow/trial 容量只在后续产品 profile
通过资源和停止验证后开放。

### 15.1 模型工作负载与运行时替换

模型可以由受管 App/隔离 worker 承载，也可以由 AI Core 适配获准远端服务；不强制
把每个规则函数包装成 App。App Manager 只管理自己承载的实例，不替
AI Core 解释模型结果，也不把远端服务宣称为本地已停止的进程。

模型实例在既有 READY 检查之外，必须由对应角色的验证步骤确认
[兼容集合](../terminology.md#term-compatibility-set)（版本与配置的绑定集合）、
数据变换及有界初始化可用；进程已启动、权重已加载不等于角色已就绪。
资源预留包括模型/缓存内存、输入输出上限、推理在途数和取消后清理余量。
无法满足时拒绝新实例，不侵占保护路径或静默改用远端。

替换仍用冷切换：关闭入口，处理在途调用、实际提交与停止证据，确认旧
实例清理后启动新 generation，再发布已验证操作。旧 Event、隐藏状态、
缓存和未执行动作段不能跨代复用；只有明确版本化的数据迁移合同可导入
允许的持久数据。清理未知时维持受限，不仅因为模型“无输出”就释放预算。

模型兼容资格由 Update/Delivery 提供；运行时和输入配置的就绪证据不能
反过来授予 trial/stable。影子实例与活动实例分开记录 generation 和预算，
影子结果不得进入真实执行投递。

运行时替换对拍 READY、取消/停止、host 子调用、旧代际、队列满与恢复；
算法结果可以不同，隔离与回执语义必须相同。WIT 仅作为类型合同设计参考，
不假定 WAMR 支持特定 Component Model，也不扩大首批调用并发。

在 Experiment Profile 中，可选资源用于：

- 保留 active instance 和一个独立 candidate/trial instance；
- 从模型候选构建、静态验证和行为测试 package；
- 将 candidate 绑定到限定 host interface 与 data/network/I/O scope；
- 让 Update/Delivery 在策略满足时自动 promote 或 rollback。

影子运行和真实 trial 不得共享 active instance 的动态状态。候选读取的
历史、Secret 或数据权限必须在本次 trial scope 中重新判定；active 版本
的状态越权不能继承。

## 16. 验收与负测

- **host 合同**：使用可注入 clock 和假 backend 对拍 start、READY、
  Operation、cancel、stop 和 recovery。覆盖 handshake failure、deadline
  失效、受理后未提交、dispatch unknown、重复和迟到结果、runtime exit。
  旧 generation event/evidence 不得影响新实例。
- **后端入口**：逐一缺失必选入口、声明协作取消却缺少 `cancel`，均拒绝绑定。
  未声明且不提供 `cancel` 的完整后端可以绑定。结果未确认前不得复用结果槽，
  确认后仍有 host 工作或清理未完成时不得 `release`。
- **受保护系统 App**：不启动 AI Core，验证按策略启动的巡检只发布获准
  状态。个体申请停用必需实例时不得派发。对照独立维护获准停止、撤权
  后停止和健康过期，核对受保护身份不会阻止隔离或使旧实例重新就绪。
- **取消范围**：常驻 App 持续发布 `status`。后端接手后，协作取消该调用，实例仍能
  发布状态。不支持协作取消且只有取消权限时，`stop` 派发次数为 0。
  另获准停止时，核对独立请求、关闭入口、清理证据和超时后的受限恢复。
- **状态域负测**：`APP_INSTANCE_UNKNOWN` 不得变成 Receipt
  `state=UNKNOWN`；`APP_RT_DISPATCH_UNKNOWN` 不得推导
  `effect=NONE`；`APP_RT_QUEUED` 不得证明 Operation 已执行。
- **容量与权限**：覆盖槽满、消息过长、结果槽未确认、manifest/digest
  mismatch、实例串权和 stale generation。Fast Loop 与 Slow Loop 必须使用
  同一授权规则。普通 Event 洪峰不得占用 cancel、stop、readback 或 terminal
  query 容量。
- **manifest/capability 负测**：manifest 声明、Operation ID 或 App
  self-report 不得授予 capability；guest 或 peer 不得构造
  `AppDispatchPermit`。
- **自演化负测**：模型直接 patch active instance、继承 active Secret/
  I/O scope、复用旧 generation、跳过 candidate 验证、在 profile 过期后
  promotion、把实验 stable 搬到 Production Profile 时全部拒绝；rollback
  anchor 失效时不得继续使用 candidate。
- **平台对拍**：Linux 隔离进程与 Zephyr WAMR/Wasm、Lua 必须运行等价
  `status` 和 `set_output(enabled: bool)` 合同。覆盖正常、越权、readback
  缺失、telemetry 满载、cancel timeout 和 restart reconcile。Zephyr 先跑
  `native_sim`，再在同一 ESP32-S31 开发板分别测量两个 backend。
- **物理闭环**：AIC-3 使用经授权的低风险夹具验证
  `Operation -> App -> I/O authorization -> Safety gateway -> independent readback`。
  越权请求不得改变输出；提交后缺有效 readback 时必须保留
  `effect=UNKNOWN`。资源、延迟和真实停止 evidence 按 HLD 记录。

## 17. 指标

- 超出 manifest/policy/host/当前请求 scope 交集的 grant 数为 0。
- `effect=UNKNOWN` 的非幂等 App/host Action 自动重试次数为 0。
- 未跟踪 process、child 或 VM instance 数为 0。
- stable digest mismatch acceptance 数为 0。
- active instance、queue 和资源使用必须在 profile 上限内。
- start、stop、Operation-to-readback 和 restart reconcile 的 p99/最大值必须
  在目标平台实测；本文不预先声明阈值。

## 18. 首批设计结论与依据

2026-12-03 已确认本 LLD §3–§10 的 Operation 发现、lifecycle、runtime
mapping、授权和 Receipt 方案。实现时只补内部结构、wire field number、
分页与队列容量；必须用假 backend 和共享测试向量验证，且不得改变已确认的
lifecycle、兼容和副作用边界。

按需启动、滚动升级、多实例路由、App 数据迁移和生产 runtime 集合留待相应
批次；Zephyr 产品运行时必须根据同板 AIC-3 evidence 裁决。详见
[HLD 决策与实施边界](../hld.md#25-决策与实施边界)。

- [Zephyr Device Driver Model](https://github.com/zephyrproject-rtos/zephyr/blob/main/doc/kernel/drivers/index.rst) 将只读配置、可变实例数据和函数表分开。本设计借鉴这一结构。
- [OCI Runtime Specification 1.2.1](https://github.com/opencontainers/runtime-spec/blob/v1.2.1/runtime.md) 区分环境创建、程序启动、状态查询和资源销毁。本稿增加应用就绪判据，现阶段仅借鉴状态边界。
- [WebAssembly Component Model 的 WIT](https://component-model.bytecodealliance.org/design/wit.html) 将导入与导出作为显式接口合同。本稿把 App 提供的操作与它需要的宿主接口分开，首批使用各运行时的轻量绑定。
- [Linux unix(7)](https://www.man7.org/linux/man-pages/man7/unix.7.html) 说明 `SOCK_SEQPACKET` 保留消息边界和发送顺序。本稿同时要求由可信启动器绑定实例，调用权限继续由 Broker 裁决。

## 19. 开发进度

| 项目 | 状态 |
| --- | --- |
| 术语与文档写作规范 | 已获所有者批准；运行语义未改变 |
| LLD | 设计基线已保留；Common 依赖归属已在 T1 获所有者批准 |
| 模型工作负载与冷切换 | 已获所有者批准；AIC-3 范围不变，未实现 |
| 自发生成 App 与 Experiment 自动试用/回滚 | 已获所有者批准；未实现 |
| 独立保护与调度边界上的取消回执 | 已获所有者批准；未实现 |
| 运行时入口、单次取消与实例清理 | 已获所有者批准；未实现 |
| 受保护系统 App 的调度和维护边界 | 已获所有者批准；未实现 |
| 新实现 | 未开始 |
| 实现验证与验收 | 未开始 |
