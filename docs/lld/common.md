# 低层设计（LLD）：Common 公共基础合同

> 本文遵循[术语与文档写作规范](../terminology.md)。术语首次出现时链接
> 全局定义；API 标识和稳定枚举值保持不变。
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
- OS/RTOS、Wasm、Lua、网络或硬件适配行为。

这些领域语义分别由 [Action Broker](action-broker.md)、[安全与身份](safety-identity.md)、
[通信](communication.md)、[App Manager](app-manager.md)、[存储与记忆](storage-memory.md)
和各平台 LLD 拥有。Common 的类型可被它们引用，但不接收它们的权限或执行权威。

## 2. 依赖与权威

```text
AI / Control / Services / Domain capabilities
                    |
                    +----> Common 基础合同

Linux / Windows / Zephyr adapters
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
是 V1 的公共逻辑结果编码。它可以表示：

- 当前同步 [API](../terminology.md#term-api) 是否成功完成了调用；
- 异步对象当前是否仍在处理；
- 领域动作或操作已经达到的明确结果。

调用方读取 [Receipt](../terminology.md#term-receipt)（受控动作回执）是否
成功，与 Receipt 内记录的 [Action](../terminology.md#term-action) 结果是两层
不同事实。例如，查询 API 可以成功返回 `result=ENTELEA_PENDING` 的对象；
API 调用成功，被查询 Action 仍未终结。

V1 使用显式的有符号 32 位映射：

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

## 5. 时间与时基

Common 的逻辑 [instant](../terminology.md#term-instant)（时点）至少包含：

```text
EnteleaInstantV1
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
   模块定义；Common 只提供表示与比较前提。

测试和可注入组件通过逻辑 `entelea_clock_t` 读取当前 instant。读取失败时
返回明确 `entelea_result_t`，不得用缓存值冒充成功读取。具体
[C ABI](../terminology.md#term-c-abi)、字段编号和 tick 单位由首次实现该时钟
的批次冻结。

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

## 7. Schema、序列化与版本投影

所有跨模块、跨线程、跨进程、跨网络或持久化合同均使用显式
[schema](../terminology.md#term-schema)：

- 公开逻辑语义优先于 C 结构体布局；
- JSON、CBOR（Concise Binary Object Representation）或其他
  [serialization](../terminology.md#term-serialization)（序列化）投影只定义
  表示，不改变领域含义；
- C `struct` 不能作为线协议、[guest ABI](../terminology.md#term-guest-abi)
  或持久记录直接复制；
- 字段编号、整数宽度、数组/字符串长度、字节序、UTF-8 合法性和
  digest 字段由 schema 明确约束；
- 重复控制字段、截断、尾随未定义数据、未知必选字段/版本均拒绝；
- 已知版本的未知可选字段只按明确兼容规则跳过；
- C `enum` 只作源级便利表示，协议值必须显式映射；
- schema、C 源级类型、函数表和线协议可以分别版本化，但每层的转换必须
  可测试且不改变权限或状态语义。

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

## 9. 负向测试

公共基础合同至少验证：

- 结果码的明确数值、截断、未知正负值和跨语言投影；
- API 查询成功而对象仍为 `PENDING` 的双层结果语义；
- `TIMEOUT/IO` 不被推导为 `NOT_SENT`；
- 不同 `clock_id` 的比较、时钟读取失败、rollback 和 epoch 变化；
- digest 算法/长度 mismatch、截断和未知算法；
- C `enum`、`sizeof(struct)`、padding 或 `size_t` 不进入协议；
- 重复字段、未知版本、非法 UTF-8、长度越界与跨端字节流误读；
- borrowed/owned buffer 的错误路径、取消和 ack 后释放。

## 10. 未决项

1. AIC 实现时固定 Common 源级头文件布局和各字段编号。
2. 首批允许的 digest 算法和算法 ID 由验证依赖合同确定。
3. `clock_id` 到具体 tick 单位、epoch 和平台时钟的装配表随 AIC-2/AIC-3 固定。
4. Common C ABI 与跨语言生成工具不在本批实现。
5. 是否增加预定义 duration、bounded span 或其他基础类型，按实际两个以上
   模块的共同需求评审，不预先扩张 Common。

## 11. 开发进度

| 项目 | 状态 |
| --- | --- |
| LLD 术语与基础合同 | T1 已获所有者批准；未实现 |
| 可替换端口与兼容检查 | 已获所有者批准；未实现 |
| 结果码、时间、digest、编码与所有权归属 | 已文档化；未实现 |
| 实现 | 未开始 |
| 实现验证与验收 | 未开始 |
