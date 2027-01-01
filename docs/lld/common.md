# 低层设计（LLD）：Common 公共基础合同

**文档类型**　模块低层设计（LLD） · [文档首页](../README.md) · [模块索引](README.md) · [负向测试](#9-负向测试) · [开发进度](#11-开发进度)

[结果码](#3-公共结果码) · [时钟](#5-时间与时基) · [编码与版本](#7-schema序列化与版本投影) · [缓冲区](#8-缓冲区与生命周期)

> [Common](../terminology.md#term-common) 定义跨模块复用的底层语义，不是
> 运行时服务，也不拥有设备权限。
> Common 不能依赖 [Action Broker](../terminology.md#term-action-broker)、
> [AI Core](../terminology.md#term-ai-core)、
> [platform adapter](../terminology.md#term-platform-adapter) 或具体存储后端。

## 1. 目的与边界

Common 定义项目自有模块共同使用、且不承载领域权威的最小基础合同：

- [公共 result code](../terminology.md#term-result-code)（结果码）及其稳定
  数值；
- 固定宽度 [identifier](../terminology.md#term-identifier)（标识）、版本、
  [revision](../terminology.md#term-revision) 和
  [epoch](../terminology.md#term-epoch) 与关联值的表示规则；
- 时间、时基与注入式时钟的基础表示；
- [digest](../terminology.md#term-digest)（摘要）的算法、长度和字节表示
  规则；
- [schema](../terminology.md#term-schema)（结构化数据合同）、
  [wire protocol](../terminology.md#term-wire-protocol)（线协议）与源级 C
  类型之间的版本和投影规则；
- C API 的缓冲区所有权与失败输出约定。

Common 不定义：

- [`principal`](../terminology.md#term-principal)（可信执行主体）、身份信任、
  [`capability`](../terminology.md#term-capability)（有限授权）、
  [`policy`](../terminology.md#term-policy)（稳定规则）或
  [`permit`](../terminology.md#term-permit)（单次执行资格）；
- [`ActionRequest`](../terminology.md#term-action-request)、
  [`ActionReceipt`](../terminology.md#term-receipt)、状态迁移、效果确认或
  审批规则；
- [App](../terminology.md#term-app) manifest、实例状态、Communication
  envelope、SensorSample 或其他
  领域数据对象；
- 存储介质、[journal](../terminology.md#term-journal)（顺序日志实现）
  原子性、保留、删除、恢复或平台资源预算；
- 操作系统、进程、网络或硬件适配行为。

这些领域语义分别由 [Action Broker](action-broker.md)、[安全与身份](safety-identity.md)、
[通信](communication.md)、[App Manager](app-manager.md)、[存储与记忆](storage-memory.md)
和各平台 LLD 拥有。Common 的类型可被它们引用，但不接收它们的权限或执行权威。

## 2. 依赖与权威

```text
AI / Control / Services / Domain capabilities
                    |
                    +----> Common 基础合同

Linux / Windows adapters
                    +----> Common + 所实现模块的公共端口
```

依赖方向只能由使用方指向 Common；Common 不反向依赖调用它的模块。平台
LLD 只说明如何提供已声明合同，不能重新定义公共类型或领域状态机。同一
运行事实只能有一个 [semantic owner](../terminology.md#term-semantic-owner)
（语义所有者）。

| 合同 | Common 负责 | 领域 LLD 负责 |
| --- | --- | --- |
| `entelea_result_t` | 数值、类别、未知值与投影 | 模块允许返回或保存哪些值，以及该值在领域中的含义 |
| 标识与 revision | 宽度、空值、显式作用域和回绕规则 | ID 分配、唯一范围、生命周期和冲突裁决 |
| 时间 | [instant](../terminology.md#term-instant)、[clock domain](../terminology.md#term-clock-domain)、unknown/absent 与注入式 clock 接口 | deadline、freshness、调度、取消、停止和恢复策略 |
| digest | 算法 ID、长度、字节序和不透明字节约束 | 被哈希对象的 canonical bytes、校验流程与信任来源 |
| 编码与版本 | 显式 schema、字段编号、投影与 unknown policy | 领域字段及兼容性规则 |
| 缓冲所有权 | [borrowed](../terminology.md#term-borrowed-input)、[owned](../terminology.md#term-owned-transfer)、[caller-provided](../terminology.md#term-caller-provided-output) 的通用含义 | 容量、优先级、保留与释放时机 |

## 3. 公共结果码

[result code](../terminology.md#term-result-code)（结果码）`entelea_result_t`
是公共逻辑结果编码。它可以表示：

- 当前同步 [API](../terminology.md#term-api) 是否成功完成了调用；
- 异步对象当前是否仍在处理；
- 领域动作或操作已经达到的明确结果。

调用方读取 [Receipt](../terminology.md#term-receipt)（受控动作回执）是否
成功，与 Receipt 内记录的 [Action](../terminology.md#term-action) 结果是两层
不同事实。例如，查询 API 可以成功返回 `result=ENTELEA_PENDING` 的对象；
API 调用成功，被查询 Action 仍未终结。

公共结果码使用显式的有符号 32 位映射：

| 值 | C 符号 | 含义 |
| --- | --- | --- |
| 0 | `ENTELEA_OK` | 调用或对象按照所在合同已成功完成 |
| 1 | `ENTELEA_PENDING` | 对象已创建或已进入状态机，尚未得到终态 |
| -1 | `ENTELEA_E_CANCELLED` | 操作已被取消并以取消结算 |
| -2 | `ENTELEA_E_INVALID` | 输入、字段组合、编码或参数不合法 |
| -3 | `ENTELEA_E_STATE` | 当前状态不允许请求的操作或迁移 |
| -4 | `ENTELEA_E_RANGE` | 数量、长度、时间或枚举超出合同范围 |
| -5 | `ENTELEA_E_PERM` | 主体、capability、policy、approval 或 scope 拒绝 |
| -6 | `ENTELEA_E_BUSY` | 必要槽位、实例或执行域暂时不可用 |
| -7 | `ENTELEA_E_NOMEM` | 必要内存、存储或有界结果容量不足 |
| -8 | `ENTELEA_E_IO` | 平台 I/O、存储或适配器发生错误 |
| -9 | `ENTELEA_E_TIMEOUT` | 合同时限耗尽；不能仅凭该值推断未执行 |
| -10 | `ENTELEA_E_NOT_SENT` | 有独立证据证明请求未交给执行后端 |
| -11 | `ENTELEA_E_UNSUPPORTED` | 能力、版本或后端行为未实现 |
| -12 | `ENTELEA_E_UNAVAILABLE` | 已知能力当前不健康或依赖不可用 |
| -13 | `ENTELEA_E_STALE` | 版本、代次、revision、许可或时基已失效 |
| -14 | `ENTELEA_E_CONFLICT` | 相同 ID/键绑定到不同参数、目标或代次 |
| -15 | `ENTELEA_E_CORRUPT` | 已持久化记录、镜像或证据无法可信解析 |
| -16 | `ENTELEA_E_INVALID_SIG` | 签名、摘要或验签来源不匹配 |

### 3.1 表示与兼容

- C11 调用方通过 [`<entelea/result.h>`](../../framework/common/include/entelea/result.h)
  引用结果码。`entelea_result_t` 使用 `int32_t`，匿名枚举只定义常量。
- C 侧源级类型至少能无损表示上述有符号 32 位值；公开头文件必须显式
  定义每个符号并用编译期断言核对，不能依赖 C `enum` 的底层大小。
- 跨语言、进程、网络和持久记录必须直接编码上述整数映射，不能重排为
  0、1、2…。
- [unknown value](../terminology.md#term-unknown-value)（未知值）、截断值和
  未经新协议版本批准的扩展均
  [fail-closed](../terminology.md#term-fail-closed)（安全失败）。
- `E_*` 作为既有设计文字的简称时仅指相应 `ENTELEA_E_*`，新接口和测试
  以完整 C 符号为准。

每个领域 API 必须声明其允许的结果子集。Common 不允许任意模块把
[`PENDING`](../terminology.md#term-pending) 当作统一的 Receipt
`state`，也不允许从 `TIMEOUT` 或 `IO` 自动推导 `NOT_SENT`。

### 3.2 公共结果码校验

`bool entelea_result_is_valid(int64_t value)` 只对 §3 表中的 18 个值返回
`true`，包括 `ENTELEA_PENDING` 和全部错误码。其他值返回 `false`。
函数没有输出参数。各领域仍须检查自己的结果子集。

调用方必须保留原始整数，校验通过后才能转为 `entelea_result_t`。
例如，`4294967296` 的低 32 位与 `ENTELEA_OK` 相同，原值必须被拒绝。
解码方负责检查输入字节是否完整、原值能否无损表示为 `int64_t`。
已经丢失的高位无法通过数值校验恢复。

<a id="result-encoding"></a>
### 3.3 固定宽度数值的字节表示

需要大端定宽字段的记录使用 [encoding.h](../../framework/common/include/entelea/encoding.h)。
`entelea_read_u64_be`、`entelea_write_u64_be` 读写八字节无符号整数。
`entelea_read_result_be`、`entelea_write_result_be` 读写四字节有符号补码。
读写都从调用方给出的字节偏移开始，采用[有界读写](#byte-views)的失败约定。
未定义的结果码返回 `ENTELEA_E_INVALID`，保留原偏移和输出。

例如 `FF FF FF F7` 读取得到 `ENTELEA_E_TIMEOUT`。解码函数本身返回
`ENTELEA_OK`。解码时先在 64 位有符号整数中恢复正负号，核对公共值表后
才写入结果。这个表示适用于声明了该编码的字段。确定性 CBOR 消息仍按各自
合同解码。旧账本的偏移值只在[对应的兼容入口](../integration/broker-lifecycle.md#journal)还原。

## 4. 标识、版本与 revision

Common 只固定基础表示：

- [identifier](../terminology.md#term-identifier) 和计数器使用 schema 中声明
  的定宽整数，禁止把指针、`size_t`、C `enum` 或主机字长用于跨边界关联。
- 每个 schema 必须明确零值是有效 ID、保留值还是缺失值；Common 不设
  全局“0 无效”或“0 表示首项”假设。
- [`generation`](../terminology.md#term-generation)、
  [`epoch`](../terminology.md#term-epoch)、
  [`revision`](../terminology.md#term-revision) 和
  [`sequence`](../terminology.md#term-sequence) 必须有独立名称和明确比较域，
  不得只因名称相同就相互比较。
- 同一 ID 在新的绑定中复用前，必须由领域合同定义去重期限、代际或
  唯一性恢复方式。
- 达到最大计数值时按所属域返回 `ENTELEA_E_RANGE` 或进入明确维护流程，
  不能静默回绕。

标识的分配、唯一范围、授权含义和生命周期不归 Common。例如：

- `request_id` 由 [Action Broker](action-broker.md) 的请求/回执合同拥有；
- `app_id`、`operation_id` 和实例代际由 [App Manager](app-manager.md) 拥有；
- sample、frame 和 calibration ID 由 [Sensorimotor](sensorimotor.md) 拥有；
- task/job/evidence sequence 分别由各自模块拥有。

ID、digest 和网络 sender 都不自动构成
[`principal`](../terminology.md#term-principal)。

[counter.h](../../framework/common/include/entelea/counter.h) 中的
`entelea_counter_next(current, out)` 只试算下一值。初始计数 0 得到 1，
`UINT64_MAX - 1` 得到最后一个可用值。空输出优先返回 `ENTELEA_E_INVALID`，
已达最大值返回 `ENTELEA_E_RANGE`，失败保留输出。宿主在启动和任务提交成功后
发布候选值。Broker 在互斥区找到排队位置后才发布，同一写入代次内不回退。
允许饱和的诊断计数继续按宿主合同处理。

## 5. 时间与时基

Common 的逻辑 [instant](../terminology.md#term-instant)（时点）至少包含：

```text
EnteleaInstant
  clock_id: u32
  ticks: u64
```

`clock_id` 指向可信装配声明的
[clock domain](../terminology.md#term-clock-domain)（时钟域）。该域必须确定
tick 单位、起点 epoch、跨重启语义和有效性；这些装配事实不能由请求、
[peer](../terminology.md#term-peer) 或 App 自填。

规则：

1. 只有相同 `clock_id` 的 instant 才能直接比较或相减。
2. schema 若允许“无 [deadline](../terminology.md#term-deadline)”，可以约定
   全零 `instant` 为 absent；否则
   零 `clock_id` 是未知/非法，而不表示 epoch 起点。
3. 真实 timestamp 未知时必须使用显式 unknown/quality 字段，不能填零伪造。
4. 时基回退、跨重启 epoch 变化、未知时基或可信映射缺失必须可见；不得
   把跨域值强转为本地 deadline。
5. `deadline`、freshness、expiry、readback window 和调度策略的判定由所属
   模块定义。Common 提供时点表示、时基检查、比较和[时间差计算](#instant-delta)。

组件通过[注入的时钟](#clock-read)读取当前时点。每个具体时钟首次接入时
确定该域的刻度单位、起点及适用的 [C ABI](../terminology.md#term-c-abi)。
需要跨边界传输时，字段编号由对应的消息合同规定。

<a id="time-linkage"></a>
**C 接口与链接。** [`<entelea/time.h>`](../../framework/common/include/entelea/time.h)
保留公开类型、函数声明和调用约束。§5.1 的三个判断只检查时点字段，
以 `static inline` 定义在头文件中。§5.2～§5.5 的六个函数由
[`time.c`](../../framework/common/src/time.c) 实现。使用其中任一函数时，
同一个程序的多个调用文件只需链接一份时间实现。
[UCRT64 测试入口](../development-layout.md#21-windows-宿主测试)给出了编译示例。

### 5.1 最小时间表示合同

C11 调用方通过 [`<entelea/time.h>`](../../framework/common/include/entelea/time.h)
使用 `entelea_instant_t`。字段 `clock_id` 为 `uint32_t`，`ticks` 为
`uint64_t`。以下函数按值接收时点，返回 `bool`。
`entelea_instant_is_zero` 检查两个字段是否都为零。
`entelea_instant_has_clock_id` 只检查 `clock_id` 是否非零。

| `{ clock_id, ticks }` | `entelea_instant_is_zero` | `entelea_instant_has_clock_id` | 调用方如何解释 |
| --- | --- | --- | --- |
| `{ 0, 0 }` | `true` | `false` | 仅在字段允许缺省时使用，例如无截止时间 |
| `{ 0, 1 }` | `false` | `false` | 非零刻度缺少时钟域标识，必须拒绝 |
| `{ 1, 0 }` | `false` | `true` | 有时钟域标识，零刻度可以表示该域的起点 |
| `{ 1, 7 }` | `false` | `true` | 刻度值为 7，单位由时钟域确定 |

`entelea_instant_same_clock_id(a, b)` 只在两个标识相同且非零时返回
`true`，不比较刻度。调用方在比较刻度前仍须核实标识对应的可信时基
及其有效性。三个函数均不读取时钟，也不判断截止时间是否已过。

<a id="clock-read"></a>
### 5.2 同步读取注入的时钟

调用方通过 [`<entelea/time.h>`](../../framework/common/include/entelea/time.h) 的
`entelea_clock_read(const entelea_clock_t *clock, entelea_instant_t *out)`
取得一次读数。返回值为 `entelea_result_t`。装配方为 `entelea_clock_t` 提供两个字段。

| 字段 | 来源、用途与寿命 |
| --- | --- |
| `void *context` | 来源需要的私有数据，由装配方持有。Common 将指针原样传给回调，无状态来源允许为空。调用期间不可释放上下文或更换绑定 |
| `entelea_result_t (*read)(void *context, entelea_instant_t *out)` | 同步取得当前时点。成功时须写全两个字段，不能用缓存值冒充本次读取成功。回调只在本次调用内借用临时输出，返回后不得访问它 |

调用方保证时钟和上下文在调用期间有效，按来源的并发约束安排读取。
输出由调用方独立提供，不与时钟或来源状态重叠。按下表顺序判断。

| 条件 | 调用方得到的结果 |
| --- | --- |
| `clock` 或 `out` 为空 | `ENTELEA_E_INVALID`，不调用来源 |
| `clock->read` 为空 | `ENTELEA_E_UNAVAILABLE`，没有接入来源 |
| 回调返回 `ENTELEA_OK` 且 `clock_id` 非零 | `ENTELEA_OK`，复制完整时点。刻度沿用该域的单位，零刻度有效 |
| 回调报告 `ENTELEA_E_IO`、`ENTELEA_E_UNAVAILABLE`、`ENTELEA_E_STALE` 或 `ENTELEA_E_RANGE` | 原样返回该错误，忽略回调已写的数据 |
| 回调成功却缺少时钟域，或返回其他值（含 `ENTELEA_PENDING`） | `ENTELEA_E_STATE`，来源未遵守同步读取合同 |

通过前两项检查后只调用来源一次，不重试。失败时保留调用方输出原值。
例如第一次读到 `{7, 10}`，第二次来源写入刻度 13 后报告 `ENTELEA_E_IO`，
输出仍为 `{7, 10}`。调用方必须处理读取失败，不能继续用 10 代表当前刻度。
本接口不验证时基映射、检测回退或判断期限。

<a id="timebase-check"></a>
### 5.3 时基快照与连续读数检查

时钟重启前后都可能读到 `{7, 10}`。要确定两个 10 是否从同一起点开始计数，
宿主需要保留旧时点的计时依据。[时点](#51-最小时间表示合同)仍只有域和刻度。
可信宿主在进程内提供 [`struct entelea_timebase`](../../framework/common/include/entelea/time.h)。

| 字段 | 宿主提供的含义 |
| --- | --- |
| `uint32_t clock_id` | 时钟域的非零标识。查不到某个域时传空映射，不能借用本地默认域 |
| `uint64_t ticks_per_second` | 每秒刻度数，必须非零。例如 1000 表示一刻度为一毫秒。频率变化后不能沿用旧刻度的单位 |
| `uint64_t epoch` | 非零起点代次。计时起点改变时须换代。旧时点仍可能被引用时不能复用它的代次 |
| `bool valid` | 宿主对该时基有效性的判断。原时基或当前时基任一失效，都不能继续使用旧时点 |

宿主在取得时点时**按值保存**对应时基，确保读数与快照来自同一次绑定。
如果无法确认采样期间绑定稳定，就不能把该读数当作有效样本。保留指向可变
映射的指针，或事后用当前映射补填旧快照，都会丢失换代证据。请求、App 和
对端不能指定这些可信信息。Common 只核对传入的数据，不查登记表。

两个函数返回 `entelea_result_t`。时点按值传入，`saved` 和 `current` 分别为
原快照和当前映射的只读指针，内容在调用期间保持稳定。函数不保留指针，
不修改输入，也不读取时钟。

- `entelea_instant_check_timebase(instant, saved, current)` 检查一个时点能否
  沿用原时基，不判定时点早晚。
- `entelea_clock_check_progress(previous, saved, now, current)` 用于同一来源
  按采样顺序取得的两次成功读数。先核对时基，再检查刻度是否回退。
  读取失败时须处理[读取错误](#clock-read)，不能将上次的输出作为新样本。

多种错误同时存在时，按下表从上到下返回第一个适用结果。

| 条件 | 返回值 |
| --- | --- |
| 原快照或当前映射缺失 | `ENTELEA_E_UNAVAILABLE` |
| 任一时钟域标识、频率或代次为零，或参与检查的时点与映射不同域 | `ENTELEA_E_INVALID` |
| 任一时基无效，或频率、起点代次发生变化 | `ENTELEA_E_STALE` |
| 仅连续读数检查中，当前刻度小于前次刻度 | `ENTELEA_E_STALE` |
| 其余情况，包括连续两次读到同一刻度 | `ENTELEA_OK` |

发现回退后，由宿主管理时基失效和恢复。检查函数不记忆历史。
[可控时钟走查](../testing/minimal-host.md#test-clock)分别覆盖回退与换代。

<a id="instant-compare"></a>
### 5.4 比较两个时点的先后

使用 [`entelea_instant_compare(a, a_saved, b, b_saved, current, order)`](../../framework/common/include/entelea/time.h)
比较任意两个时点。时点按值传入，每个时点都要配上取得它时保存的
[时基快照](#timebase-check)。交换时点时也要交换各自的快照。
两份快照分别与同一份当前映射 `current` 核对。三份映射只在调用期间
只读借用，宿主须保证其内容稳定。缺失的映射传 `NULL`。

**先检查返回码。** 只有返回 `ENTELEA_OK` 时，调用方提供的独立输出
`int *order` 才包含本次结果。早于、相等、晚于分别写入 `-1`、`0`、`1`。
函数直接比较无符号刻度，不读取时钟、不计算时间差、不判定期限。

| 在域 7 比较 a 和 b | 返回码 | `*order` |
| --- | --- | --- |
| 同一有效时基，a 为 10，b 为 21 | `ENTELEA_OK` | `-1` |
| 同一有效时基，a 和 b 都为 10 | `ENTELEA_OK` | `0` |
| 同一有效时基，a 为 21，b 为 10 | `ENTELEA_OK` | `1` |
| 两者都来自代次 1，当前起点已换到代次 2 | `ENTELEA_E_STALE` | 保持原值 |

空输出优先返回 `ENTELEA_E_INVALID`。其余错误沿用 [§5.3](#timebase-check)
的顺序，在两侧中优先报告缺失映射，其次是非法字段或跨域，最后是时基失效。
交换两侧不会改变错误码。失败时保留原输出，即使原值为零也不能据此判为相等。

上表第三行允许把较晚的时点放在左边。若 21 和 10 是按采样顺序取得的
连续读数，应使用 `entelea_clock_check_progress` 检查回退。

<a id="instant-delta"></a>
### 5.5 计算任务等待的时间差

[最小宿主示例](../testing/minimal-host.md#walkthrough)在刻度 10 提交任务 A，
截止刻度为 20。相差的 10 个刻度代表多久，取决于可信时基。若该域每秒
1000 个刻度，剩余时间就是 10 毫秒，即 10,000,000 纳秒。

[`<entelea/time.h>`](../../framework/common/include/entelea/time.h) 提供两个函数。
它们都返回 `entelea_result_t`，参数依次为 `start`、`start_saved`、`end`、
`end_saved`、`current`、`out`。起点和终点按值传入，各配一份原快照。
两份快照与当前映射按[时点比较](#instant-compare)的规则核对，调用期间
只读借用，内容须稳定。输出 `uint64_t *out` 由调用方提供，不能与映射重叠。

| 函数 | 返回 `ENTELEA_OK` 时写入的值 |
| --- | --- |
| `entelea_instant_delta_ticks` | 精确刻度差 `end.ticks - start.ticks`，相等时为 0，最大为 `UINT64_MAX` |
| `entelea_instant_delta_ns` | 刻度差乘以十亿再除以 `current->ticks_per_second`，向下取整到纳秒 |

**只有成功时才写入输出。** 空输出优先返回 `ENTELEA_E_INVALID`。随后按
[§5.4](#instant-compare)处理时基错误。两端可比后，若终点早于起点，
两个函数均返回 `ENTELEA_E_RANGE`，避免无符号减法回绕。
整纳秒数超过 `UINT64_MAX` 时，只有纳秒接口返回 `ENTELEA_E_RANGE`。
中间乘积超宽时仍须算出可表示的商。例如每秒十亿个刻度时，最大刻度差
恰好对应 `UINT64_MAX` 纳秒。

向下取整避免高估可等待时间。每秒 3 个刻度时，1 个刻度得到 333,333,333
纳秒。每秒 20 亿个刻度时，1 个刻度只占半纳秒，输出为 0。
**不能用零纳秒判断到期。** 期限策略由所属模块根据时点先后决定。
这两个函数都不读取时钟，也不执行等待。

## 6. Digest 与不透明字节串

[digest](../terminology.md#term-digest) 至少必须显式包含：

```text
DigestRef
  algorithm_id
  byte_length
  bytes
```

算法名称不是大小写不敏感字符串；实现按 schema 中的稳定算法 ID 决定校验
算法。只比较算法和长度均已确认的 digest，禁止把不同算法或截断值当作同一
摘要。[opaque bytes](../terminology.md#term-opaque-bytes)（不透明字节）以
原始字节解释，不做大小端转换。

版本化领域 schema 可以使用固定长度字节数组作为紧凑投影，但该 schema
必须同时固定且公开允许的算法、长度和 canonical bytes。例如，现有
`package_digest[32]` 只有在所属 App/package schema 说明“这是单一固定
算法、长度和 [canonical bytes](../terminology.md#term-canonical-bytes)
（规范字节序列）的 32 字节投影”时才合法。裸字节数组、文件路径或 C
`struct` 不能离开所属 schema 后仍宣称表示同一 digest。

Common 不决定：

- package、manifest、argument、sample 或 evidence 各自哈希哪些字节；
- canonicalization、签名域或压缩前后位置；
- 允许的算法集合、升级和禁用策略；
- digest 与内容的信任来源。

这些规则由生成或验证该对象的领域 LLD 定义。

<a id="digest-ref"></a>
### 6.1 在调用期间借用摘要

[摘要引用](../../framework/common/include/entelea/digest.h)的 `algorithm_id`
和 `byte_length` 都是 32 位无符号数。当前公共编号 1 对应完整 SHA-256。
`bytes` 借用原始范围，实际长度由已验证的字段边界或数组容量给出，不能直接
抄写声明的长度。例如声明为 32 而实际只剩 31 字节时，不能继续比较。

`entelea_digest_validate` 和 `entelea_digest_equal` 都拒绝空指针、未知算法、
声明或实际长度不等于 32 的引用，返回 `ENTELEA_E_INVALID`。两份引用都合规
时，比较函数成功写入布尔结论，失败不改输出。交付服务显式映射本地编号。
账本和日志依据各自固定格式取得算法与长度。若同一组字节末位改变，交付
核对报告 `ENTELEA_E_INVALID_SIG`，日志读回报告 `ENTELEA_E_CORRUPT`。

## 7. Schema、序列化与版本投影

所有跨模块、跨线程、跨进程、跨网络或持久化合同均使用显式
[schema](../terminology.md#term-schema)：

- 公开逻辑语义优先于 C 结构体布局；
- JSON、CBOR（Concise Binary Object Representation）或其他
  [serialization](../terminology.md#term-serialization)（序列化）投影只定义
  表示，不改变领域含义；
- C `struct` 不能作为线协议、进程间消息或持久记录直接复制；
- 字段编号、整数宽度、数组/字符串长度、字节序、UTF-8 合法性和
  digest 字段由 schema 明确约束；
- 重复控制字段、截断、尾随未定义数据、未知必选字段/版本均拒绝；
- 已知版本的未知可选字段只按明确兼容规则跳过；
- C `enum` 只作源级便利表示，协议值必须显式映射；
- 线协议、持久记录和可独立升级的接口各自声明版本与兼容规则。版本由
  消息、记录头或接口协商提供。每层转换都须可测试，保留原有权限和状态语义。

内部类型和函数遵循[名称与版本规则](../coding-style.md#versioning)。同一构建内
只有一套当前表示。跨边界先检查格式版本，再按该格式解码并校验原值。
只有在兼容规则明确且能保留语义时才允许转换。嵌入对象随外层格式一起演进时，
使用外层的版本信息即可。例如 [动作请求](action-broker.md#target-kind)采用消息封装
的格式版本。操作版本、实例代际和安全策略修订号仍按各自的比较域核验。

各模块仍拥有自己的 payload schema。Common 不定义一个万能 envelope，也不
代替 [通信](communication.md) 对签名域、重放和路由的定义。

## 8. 缓冲区与生命周期

跨边界 C API 使用下列所有权词汇；每个词只表示
[缓冲区所有权](../terminology.md#term-borrowed-input)的指定模型：

| 形式 | 含义 |
| --- | --- |
| [borrowed input](../terminology.md#term-borrowed-input) | 被调用方仅在本次调用期间有效，只读 |
| [caller-provided output](../terminology.md#term-caller-provided-output) | 调用方提供容量，成功时填充结果；失败是否修改须由 API 明确说明 |
| [owned transfer](../terminology.md#term-owned-transfer) | 所有权在成功返回时转移；失败路径仍由约定方释放 |
| [retained reference](../terminology.md#term-retained-reference) | 被调用方延长借用寿命，必须提供明确 release/ack 边界 |

每个 API 必须给出：

1. 输入/输出容量与长度单位；
2. 失败时资源和输出状态是否保留；
3. 异步返回后谁持有缓冲；
4. 取消、超时和关闭时何时回收；
5. output 是否与其他返回对象共享内存。

Common 不统一存储保留、[audit](../terminology.md#term-audit) 记录追加、journal
持久化、App instance 或
[Receipt ledger](../terminology.md#term-receipt-ledger) 的所有权；这些仍由
对应领域合同定义。

<a id="byte-views"></a>
**进程内有界读写。** [bytes.h](../../framework/common/include/entelea/bytes.h)
定义只读的 `struct entelea_bytes` 与可写的 `struct entelea_buffer`。
前者带有效字节数，后者带总容量。按值传递描述不会转移所有权。
调用方保证实际范围有效、输入稳定、输出和偏移独占，存储互不重叠。

| 接口 | 成功时 | 失败时 |
| --- | --- | --- |
| `entelea_bytes_read(input, length, offset, out)` | 子视图借用原字节，寿命不超过输入。空段得到空地址和零长度 | 偏移越界或读取不足返回 `E_RANGE` |
| `entelea_bytes_write(input, output, offset)` | 一次复制整个输入，返回后不保留地址 | 偏移越界返回 `E_RANGE`，剩余容量不足返回 `E_NOMEM` |

两者都先排除空参数及非空范围缺少地址的情况，返回 `E_INVALID`。随后先查偏移，
再用容量减偏移检查剩余空间。成功才推进偏移，失败保留原偏移及全部输出。
空范围允许空地址，不读写底层字节。异步任务仍按[宿主交接约定](../integration/task-lifecycle.md#task-ownership)
复制输入，不能靠保存子视图延长借用。

### 8.1 可替换端口的合同检查

Common 只给出 [可替换端口的检查词汇](../hld.md#modular-upgrade)；
具体值与行为由端口所属 LLD 冻结：

| 检查项 | 领域必须说明 |
| --- | --- |
| 输入与结果 | schema/版本、类型、长度与必需/可选语义；未知必需项拒绝 |
| 兼容 | 精确匹配或已声明转换；转换版本与信息损失，不以结构相似代替语义 |
| 时序与容量 | deadline、有效期、队列/在途上限、背压及超限结果 |
| 状态 | 实例代际、状态比较域、重置和迟到结果拒绝条件 |
| 所有权 | 异步引用保留与回收、取消后未结束工作的清理责任 |

功能不支持、输入无效、暂不可用与执行结果未知必须沿用各自领域及公共结果
语义，不得统一返回空成功。首版可采用严格版本匹配；没有声明的转换就拒绝。
同一构建的函数表可以随源码重编，不要求稳定动态链接 ABI。跨边界 schema
仍按 §7 单独版本化；不新建覆盖所有模块的通用配置或消息类型。

验收应包含未知必需字段、被允许跳过的可选字段、容量耗尽、异步取消后引用
仍在使用、旧代际结果和有损转换被拒绝。转换不能改变授权或领域状态。

<a id="common-checks"></a>
### 8.2 离线对照

- [边界用例](../../tests/contract/common/boundaries.c)用非零偏移读写定宽字段，
  逐字节截断，检查哨兵、原偏移、原数值与缓冲区。计数和摘要分别覆盖极值及不一致的长度。
- [Python 端](../../tests/contract/common/projection.py)构造消息，
  [C 端](../../tests/contract/common/projection.c)返回数值和规范字节，两者独立核对。
  测试端口只接受 64 字节以内、版本为 1 的样例。每项由单字节编号、单字节长度和内容组成。
  结果、序号、一个 UTF-8 标量分别使用编号 1、2、3，必须各出现一次。
  仅编号 128 的附注允许出现零或一次并跳过。拒绝有损转换和未知项。
  此规则仅适用于互测，不能用于放宽控制消息的解析。
- [使用方对照](../../tests/integration/common/consumers.c)沿用同一时基和同一摘要，
  比较宿主、Broker、身份、交付和日志的行为。固定池测试端口在交接成功时才接管输入，
  允许在归还前保留引用。取消和提前放弃另由[真实宿主逻辑](../testing/minimal-host.md#stop-cases)验证。
- [账本升级](../integration/broker-lifecycle.md#journal)用原实现留下的字节对照
  新旧记录，分别检查介质完整性、证据去重和实际占用。

## 9. 负向测试

公共基础合同至少验证：

- 结果码的明确数值、截断、未知正负值和跨语言投影；
- API 查询成功而对象仍为 `PENDING` 的双层结果语义；
- `TIMEOUT/IO` 不被推导为 `NOT_SENT`；
- 不同 `clock_id` 的比较、时钟读取失败、rollback 和 epoch 变化；
- 反向区间、纳秒换算越界、中间乘积超宽但结果可表示，以及失败时输出保持不变。
- digest 算法/长度 mismatch、截断和未知算法；
- C `enum`、`sizeof(struct)`、padding 或 `size_t` 不进入协议；
- 重复字段、未知版本、非法 UTF-8、长度越界与跨端字节流误读；
- borrowed/owned buffer 的错误路径、取消和 ack 后释放。

## 10. 未决项

1. 其余 Common 头文件布局和各字段编号随对应实现批次确定。
2. 新增摘要算法与编号时，按所属格式和验证依赖另行评审。
3. 接入实际时钟时确定 `clock_id` 到具体 tick 单位、epoch 和平台时钟的装配表。
4. 稳定的跨语言 C ABI 与生成工具尚未实现。离线互测仅覆盖字节投影。
5. 是否增加预定义 duration、bounded span 或其他基础类型，按实际两个以上
   模块的共同需求评审，不预先扩张 Common。

## 11. 开发进度

| 项目 | 状态 |
| --- | --- |
| [第 43 批接口修订](../coding-style.md#interfaces) | 时点及摘要比较统一使用 left 和 right，时基快照随对应时点命名。行为不变，已获所有者批准 |
| LLD 术语与基础合同 | T1 已获所有者批准 |
| 可替换端口与兼容检查 | 设计已获所有者批准。第 42 批的[离线对照](#common-checks)已获所有者批准，不覆盖真实跨进程适配 |
| 公共结果码定义 | 类型、18 个常量和编译期断言已获所有者批准 |
| [公共结果码校验](#32-公共结果码校验) | 整数校验已获所有者批准 |
| [结果码宿主测试](../../tests/contract/common/result.c) | UCRT64 下 18 项数值映射正确。校验函数接受全部 18 个合法值，拒绝 11 个非法值，覆盖未知正负数、整数边界和截断风险。另测位宽、符号和各常量误改，均触发对应断言 |
| [最小时间表示合同](#51-最小时间表示合同) | 时点类型和三个判断函数已获所有者批准 |
| [时点宿主测试](../../tests/contract/common/time.c) | UCRT64 下两项字段类型检查通过。5 个时点和 7 对时点覆盖全零、非法组合、零刻度、整数边界和时钟域标识匹配 |
| [同步读取注入的时钟](#clock-read) | 第 22 批已获所有者批准。[UCRT64 合同测试](../../tests/contract/common/clock_read.c)通过，覆盖空参数、缺失来源、无状态来源、边界读数、回调次数、结果码和失败时输出保持 |
| [测试侧可控时钟](../testing/minimal-host.md#test-clock) | 第 23 批已获所有者批准。[UCRT64 合同测试](../../tests/contract/common/test_clock.c)通过，覆盖重复读取、故障恢复、回退、同域重启、代次耗尽和实例隔离 |
| [时基快照与连续读数检查](#timebase-check) | 第 24 批已获所有者批准。[UCRT64 合同测试](../../tests/contract/common/timebase.c)通过，覆盖映射缺失、跨域、频率与起点变化、失效、回退、边界和输入保持 |
| [时点比较](#instant-compare) | 第 25 批已获所有者批准。[UCRT64 合同测试](../../tests/contract/common/instant_compare.c)通过，覆盖双向比较、相同刻度、整数极值、旧快照、混合错误和失败时输出保持 |
| [任务等待的时间差](#instant-delta) | 第 26 批已获所有者批准。[UCRT64 合同测试](../../tests/contract/common/instant_delta.c)通过，覆盖精确刻度差、纳秒取整、反向区间、换算边界、时基错误与失败时输出保持 |
| [时间接口与实现分离](#time-linkage) | 已获所有者批准。六个函数体与迁移前一致，UCRT64 合同测试和两个调用文件共用一份实现的链接检查通过 |
| [缓冲区合同的首个用例](../integration/task-lifecycle.md#task-buffer) | 第 28 批已获所有者批准。输入视图与输出容量由宿主定义，[UCRT64 合同测试](../../tests/contract/host/task_buffer.c)通过。Common 未新增通用缓冲区类型 |
| [宿主任务的长度与写入边界](../integration/task-lifecycle.md#task-buffer-write) | 第 29 批已获所有者批准。[UCRT64 合同测试](../../tests/contract/host/task_buffer_write.c)通过，覆盖精确长度、剩余容量、整数极值、失败保持和重试 |
| [宿主异步任务的数据所有权](../integration/task-lifecycle.md#task-ownership) | 第 30 批已获所有者批准。已走查原输入、槽内副本、执行端引用与结果的保管和回收条件。相关运行验证见[单槽任务集成测试](../testing/minimal-host.md#task-cases) |
| [宿主启动时绑定时钟](../integration/task-lifecycle.md#host-clock) | 第 31 批已获所有者批准。宿主复用 Common 的读取和时基检查，[UCRT64 单元测试](../../tests/unit/host/host_clock.c)通过。Common 接口未变 |
| [最小宿主的任务槽存储](../integration/task-lifecycle.md#task-slot) | 第 33 批已获所有者批准。[UCRT64 单元测试](../../tests/unit/host/task_slot.c)已验证空槽初始化、清理和占用保护。容量由宿主定义，Common 接口未变 |
| [宿主启动代次与资源寿命](../integration/task-lifecycle.md#host-lifecycle) | 第 34 批已获所有者批准。[UCRT64 集成测试](../../tests/integration/minimal-host/lifecycle.c)已验证同一时基上重启、代次耗尽、清理未完成时保留时钟和槽。Common 接口未变 |
| [单槽任务的输入和结果寿命](../integration/task-lifecycle.md#host-task-delivery) | 第 35 批已获所有者批准。[UCRT64 集成测试](../../tests/integration/minimal-host/task.c)已验证输入副本、连续读数、确认与释放顺序、提前放弃及旧通知。Common 接口未变 |
| [运行中核时与输入寿命](../integration/task-lifecycle.md#host-task-stop) | 第 36 批已获所有者批准。[UCRT64 集成测试](../testing/minimal-host.md#stop-cases)已验证读钟失败、回退、换代、无期限、取消及超时后保留输入至可信释放。Common 接口未变 |
| [宿主的查询后核时与诊断时点](../integration/task-lifecycle.md#host-task-diagnostics) | 第 37 批已获所有者批准。[UCRT64 离线回放](../testing/minimal-host.md#diagnostic-cases)已验证查询失败、待定和无效报告仍核时，未采样时不补读或借用旧时点。Common 接口未变 |
| [公共表示与跨模块使用](#common-checks) | 第 42 批已获所有者批准。UCRT64 已核对计数、定宽整数与结果、摘要、缓冲边界、测试端口所有权、C 与 Python 投影和账本跨版本恢复。真实时钟和平台 ABI 未验收 |
| 平台与进程间表示 | 本版设计已获所有者批准；公共结果码与时点合同不变 |
| [内部命名与外部版本](#7-schema序列化与版本投影) | 注释、断言诊断和测试输出修订已通过评审。结果码和时点的类型、数值、行为不变，UCRT64 宿主测试通过 |
