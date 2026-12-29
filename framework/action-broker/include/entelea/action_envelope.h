/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ACTION_ENVELOPE_H
#define ENTELEA_ACTION_ENVELOPE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <entelea/action_request.h>

/* 仅用于区分内存中字段的类型。字节编码由消息格式另行规定。 */
enum {
	ENTELEA_ACTION_FIELD_UINT = 1,
	ENTELEA_ACTION_FIELD_BOOL,
	ENTELEA_ACTION_FIELD_OBJECT,
};

/**
 * struct entelea_action_field_list - 映射中同一层的全部逻辑字段
 * @fields: 调用期间借用的只读数组。嵌套对象的子数组也须保持有效。
 * @count: 本层实际出现的项数，重复项各计一次，不计子对象内部字段。
 *
 * 每层独立编号。上游若提前按编号去重，读取方将无法拒绝重复的版本
 * 或控制字段。空列表是否合法由所在层要求的必填字段决定。
 */
struct entelea_action_field_list {
	const struct entelea_action_field *fields;
	size_t count;
};

/**
 * struct entelea_action_field - 动作封装中的一个逻辑字段
 * @number: 当前层的原始编号，零表示无法映射的字段，必须拒绝
 * @type: ENTELEA_ACTION_FIELD_* 类型标记
 * @value: UINT 的无符号整数或 BOOL 的原始值，后者只接受 0 和 1
 * @object: OBJECT 的只读子列表
 *
 * 类型决定使用哪个联合体成员。保留整数全宽和布尔类型的区别，避免
 * 把整数 1 当作布尔真。上游须在转换前拒绝负数及超出 64 位的整数。
 */
struct entelea_action_field {
	uint64_t number;
	uint32_t type;
	union {
		uint64_t value;
		struct entelea_action_field_list object;
	};
};

/**
 * entelea_action_read_uint() - 从当前位置读取一个最短编码的 CBOR 无符号整数
 * @data: 指向整数首字节的只读输入，仅在调用期间借用
 * @size: 从该位置起可读的剩余字节数，允许后面还有其他字段
 * @out: 独立的可写位置，成功时得到未经收窄的整数
 *
 * 零本身有合法编码 00，是否允许零由版本号、请求号等各字段分别判断。
 *
 * Return: 成功返回占用的字节数，含首字节。空指针、截断、类型错误
 * 或编码过长时返回 0，保留原输出。
 */
size_t
entelea_action_read_uint(const uint8_t *data, size_t size, uint64_t *out);

/**
 * entelea_action_envelope_read_prefix() - 识别版本与请求片段的字节前缀
 * @data: 从片段的 CBOR 映射头开始，只读借用，调用结束后不保留
 * @size: 从 data 起连续可读的字节数，包含前缀和已提供的请求字节
 * @request_offset: 独立的可写位置，成功时写入请求值相对 data 的字节偏移
 *
 * 只检查 Broker LLD §4.2.3 的 A2 01 <版本值> 02。格式 1 的偏移为 4。
 * 偏移等于 size 时，请求值还没有任何可读字节。调用方须另行解码请求。
 *
 * Return: 格式 1 返回 ENTELEA_OK。前缀合法但版本不支持时返回
 * ENTELEA_E_UNSUPPORTED。空指针、前缀截断或编码非法时返回
 * ENTELEA_E_INVALID。所有失败路径均保留原偏移。
 */
entelea_result_t
entelea_action_envelope_read_prefix(const uint8_t *data, size_t size,
				    size_t *request_offset);

/**
 * entelea_action_envelope_read_request_id() - 从片段开头读到请求号为止
 * @data: 含版本前缀的只读片段，调用结束后不保留引用
 * @size: 从 data 起连续可读的字节数
 * @request_id: 原请求携带的非零标识，用于关联执行设备内的请求与回执
 * @next_offset: 请求号之后的字节偏移，从 data 起算，允许等于 size
 *
 * 两个输出各用独立存储，均不得与输入重叠。这里只核对请求号的表示，
 * 不查设备内是否已占用该号码，也不检查后面的字段或受理动作。
 *
 * Return: 读到请求号返回 ENTELEA_OK。未知格式返回 ENTELEA_E_UNSUPPORTED。
 * 空指针、截断、错误编码或零请求号返回 ENTELEA_E_INVALID。
 * 失败时两个输出均保持原值。
 */
entelea_result_t
entelea_action_envelope_read_request_id(const uint8_t *data, size_t size,
					uint64_t *request_id,
					size_t *next_offset);

/**
 * entelea_action_envelope_read_target_kind() - 紧接请求号读取执行入口声明
 * @data: 读取请求号时使用的同一只读片段，从外层映射头开始
 * @size: 整段可读字节数，包含已读过的版本和请求号
 * @target_kind: 成功时写入调用方声明的接手方，见 Broker LLD §4.2
 * @offset: 传入读取请求号成功后得到的偏移，成功后指向入口值之后
 *
 * 两次读取间片段须保持不变。偏移从 data 起算，由解码方传递。
 * 本步不重读前缀，也不检查后续字段。两个输出须独立且不与输入重叠。
 *
 * Return: 成功返回 ENTELEA_OK，偏移可等于 size。空指针、越界、截断、
 * 编号错误、编码非法或未知入口均返回 ENTELEA_E_INVALID，保留两个原值。
 */
entelea_result_t
entelea_action_envelope_read_target_kind(const uint8_t *data, size_t size,
					 uint32_t *target_kind, size_t *offset);

/**
 * entelea_action_envelope_read_deadline() - 紧接执行入口读取截止时间
 * @data: 读取执行入口时使用的同一只读片段，两次读取之间须保持不变
 * @size: 从片段开头算起的总字节数，包含已经读过的字段
 * @deadline: 成功时写入请求方声明的时钟域和刻度
 * @offset: 传入执行入口之后的偏移，成功时推进到刻度值之后
 *
 * 两个输出各用独立存储，均不得与输入重叠。偏移从 data 起算，
 * 可以在成功时等于 size。本步不读时钟，也不检查后面的幂等声明。
 *
 * Return: 成功返回 ENTELEA_OK。空指针、越界、截断、编码错误或时点
 * 表示非法时返回 ENTELEA_E_INVALID，保持原时点和偏移不变。
 */
entelea_result_t
entelea_action_envelope_read_deadline(const uint8_t *data, size_t size,
				      entelea_instant_t *deadline,
				      size_t *offset);

/**
 * entelea_action_envelope_read_idempotent() - 紧接截止时间读取幂等声明
 * @data: 读取截止时间时借用的同一只读片段，两次读取之间须保持不变
 * @size: 从片段开头算起的总字节数，包含已经读过的字段
 * @idempotent: 调用方是否声明重复执行同一操作不会额外增加效果
 * @offset: 传入截止时间之后的字节偏移，成功时推进到布尔值之后
 *
 * 两个输出各用独立存储，均不得与输入重叠。偏移从 data 起算。
 * 本步只读一个字段，尾随数据由片段解码方检查。即使声明为真，
 * 重试前仍须核实适配器的幂等实现及幂等键绑定的主体、目标和参数等。
 *
 * Return: 成功返回 ENTELEA_OK。空指针、越界、截断、编号或布尔编码
 * 错误均返回 ENTELEA_E_INVALID，保留原声明和偏移。
 */
entelea_result_t
entelea_action_envelope_read_idempotent(const uint8_t *data, size_t size,
					bool *idempotent, size_t *offset);

/**
 * entelea_action_envelope_decode_request() - 解码一段版本与请求字节
 * @data: 从外层映射头开始的只读片段，调用期间保持不变，返回后不保留
 * @size: 整个片段的字节数，调用方保证这些字节连续可读
 * @out: 调用方提供的独立请求对象，不得与输入重叠
 *
 * 只接受 Broker LLD §4.2.3 的双字段片段。版本决定如何解释请求，
 * 不写入请求对象。成功仅说明片段合法，尚缺实际操作和授权等准入依据。
 *
 * Return: 恰好解码一个合法片段返回 ENTELEA_OK。前缀合法但版本不支持
 * 时返回 ENTELEA_E_UNSUPPORTED。空指针、格式错误、截断或尾随字节
 * 返回 ENTELEA_E_INVALID。所有失败路径均保留原请求。
 */
entelea_result_t
entelea_action_envelope_decode_request(const uint8_t *data, size_t size,
				       struct entelea_action_request *out);

/**
 * entelea_action_find_field() - 在当前层查找唯一的指定字段
 * @list: 调用期间可读的字段数组和元素数
 * @number: 该层合同规定的编号
 * @type: 该字段应有的类型
 *
 * Return: 返回借自输入的字段指针。列表无效、缺失、重复或类型不符
 * 均返回 NULL。必须检查完这一层才能确认唯一，重复项即使同值也拒绝。
 */
const struct entelea_action_field *
entelea_action_find_field(struct entelea_action_field_list list,
			  uint64_t number, uint32_t type);

/**
 * entelea_action_envelope_read_request() - 从版本与请求字段读取动作请求
 * @fields: 仅含外层版本和请求的只读列表，顺序不限
 * @count: 列表中的字段数，包含重复项
 * @out: 独立的可写请求对象，失败时保持原值
 *
 * 调用方保证各层数组在调用期间稳定且可读，返回后不保留指针。
 * 只核对 Broker LLD §4.2.1 的逻辑字段，不解码字节或受理动作。
 *
 * Return: 读取成功返回 ENTELEA_OK。唯一合法但不支持的版本返回
 * ENTELEA_E_UNSUPPORTED。空指针、缺失、重复、禁用或未知字段、
 * 类型错误和非法值返回 ENTELEA_E_INVALID。
 */
entelea_result_t
entelea_action_envelope_read_request(const struct entelea_action_field *fields,
				     size_t count,
				     struct entelea_action_request *out);

/* 完整只读调用使用独立入口。M1 的双字段片段不能作为受理依据。 */
#define ENTELEA_CALL_MAX_BYTES 640
#define ENTELEA_CALL_RESOURCES 2

enum {
	ENTELEA_RESOURCE_WINDOW = 1,	/* 读取既有触觉窗口 */
	ENTELEA_RESOURCE_COMPUTE = 2,	/* 使用本机计算额度 */
	ENTELEA_ACCESS_READ = 1,
	ENTELEA_ACCESS_USE = 2,
	ENTELEA_GOAL_OWNER = 1,		/* 所有者提出，仍须判权 */
	ENTELEA_GOAL_SELF = 2,		/* 本机提出，不由此提升权限 */
	ENTELEA_RISK_READ_ONLY = 1,
	ENTELEA_EFFECT_READ_ONLY = 1,
	ENTELEA_CANCEL_SINGLE_CALL = 1,	/* 只取消调用，不停用实例 */
};

/**
 * struct entelea_call_target - 一次只读调用选定的目标
 * @device: 执行设备，不能用网络对端替代。
 * @app: 提供者编号，不是包版本。
 * @manager: 实例管理服务的启动代次。
 * @slot: 管理服务内的实例槽，不是包的部署槽。
 * @generation: 实例代际。三项引用必须完整，禁止重新发现后换绑。
 * @operation: 该 App 内的操作号。
 * @version: 操作接口版本，独立于外层消息版本。
 * @input: 经核实的窗口输入定义，含触点顺序与时间要求。
 * @output: 经核实的输出含义，信号质量不能替代滑动迹象。
 */
struct entelea_call_target {
	uint64_t device;
	uint64_t app;
	uint64_t manager;
	uint64_t slot;
	uint64_t generation;
	uint64_t operation;
	uint32_t version;
	uint64_t input;
	uint64_t output;
};

/**
 * struct entelea_resource_request - 同一项资源的完整约束
 * @resource: 只读格式依次为窗口和计算资源，通用提案按资源号递增。
 * @access: 窗口只读，计算只允许使用。不能拼接两条授权。
 * @constraint: 分别绑定窗口号和 CPU 微秒数，不按位解释。
 * @revision: 期望的资源定义版本。版本变化必须重新申请。
 */
struct entelea_resource_request {
	uint64_t resource;
	uint64_t access;
	uint64_t constraint;
	uint64_t revision;
};

/**
 * struct entelea_call_budget - 同时预留的两个维度，均为正数
 * @cpu_us: 单次调用的 CPU 时间上限，单位为微秒。
 * @memory_bytes: 工作内存上限，单位为字节。
 */
struct entelea_call_budget {
	uint64_t cpu_us;
	uint64_t memory_bytes;
};

/**
 * struct entelea_action_envelope - 完整的本机单次只读调用
 * @request: M1 已定义的四个请求字段。版本仅在字节边界核对。
 * @parent_goal: 非零父目标引用，不能代替调用者身份。
 * @origin: 目标来源，不授予权限或调度优先级。
 * @profile: 已选的执行配置，须与宿主当前配置相同。
 * @profile_epoch: 配置代次，切换后原有许可不可复用。
 * @requester: 待核实的主体声明，不能用来选择私有通道。
 * @key_id: 声明的凭据标识，独立于凭据版本。
 * @auth_digest: 可信认证上下文的 SHA-256 声明，逐字节核对。
 * @target: 选定的唯一操作和具体实例。
 * @scope_digest: 授权范围规范字节的 SHA-256，不是权限票据。
 * @arguments: 两个非零大端 64 位引用，依次为对象和触觉窗口。
 * @arguments_digest: 仅对上述 16 个原始参数字节计算的 SHA-256。
 * @resources: 按资源编号严格递增的两项申请。
 * @budget: 单次额度，判权后仍要检查并发可用量。
 * @risk: 声明的风险类型，由可信操作合同复核。
 * @effect: 只读操作的预期影响类别，独立于回执中的实际效果。
 * @idempotency_key: 设备内非零的去重键，不能跨请求换绑。
 * @approval: 独立审批记录引用，不能只凭引用放行。
 * @permit: 只读操作许可引用，须与审批和完整请求同时匹配。
 * @work_permit: 本操作没有制造工作单，必须显式为零。
 * @observation: 无物理回读窗口，必须显式为零。
 * @cancel_policy: 只允许取消这一次调用，不授予管理权限。
 */
struct entelea_action_envelope {
	struct entelea_action_request request;
	uint64_t parent_goal;
	uint64_t origin;
	uint64_t profile;
	uint64_t profile_epoch;
	uint64_t requester;
	uint64_t key_id;
	uint8_t auth_digest[32];
	struct entelea_call_target target;
	uint8_t scope_digest[32];
	uint8_t arguments[16];
	uint8_t arguments_digest[32];
	struct entelea_resource_request resources[ENTELEA_CALL_RESOURCES];
	struct entelea_call_budget budget;
	uint64_t risk;
	uint64_t effect;
	uint64_t idempotency_key;
	uint64_t approval;
	uint64_t permit;
	uint64_t work_permit;
	uint64_t observation;
	uint64_t cancel_policy;
};

/**
 * struct entelea_call_requirements - 宿主从可信只读操作合同取得
 * @target: 已核验的操作与语义，不从请求反填。
 * @object_id: 允许分析的对象，必须与窗口归属一致。
 * @window_id: 由宿主验证属于该对象的只读窗口。
 * @window_revision: 当前触觉窗口的版本。
 * @compute_revision: 当前计算资源约束的版本。
 * @sha256: 可信平台同步计算完整摘要，失败不使用其输出。
 */
struct entelea_call_requirements {
	struct entelea_call_target target;
	uint64_t object_id;
	uint64_t window_id;
	uint64_t window_revision;
	uint64_t compute_revision;
	entelea_result_t (*sha256)(const uint8_t *data, size_t size,
				   uint8_t out[32]);
};

/**
 * entelea_action_envelope_decode() - 严格解码一份完整调用
 * @data: 只读确定性 CBOR 字节，仅调用内借用。
 * @size: 整份消息字节数，最多 ENTELEA_CALL_MAX_BYTES。
 * @out: 独立存储，成功写入值副本，失败保持不变。
 *
 * Return: 成功为 ENTELEA_OK，格式错误为 ENTELEA_E_INVALID，
 * 超限为 ENTELEA_E_RANGE，未知消息版本为 ENTELEA_E_UNSUPPORTED。
 */
entelea_result_t
entelea_action_envelope_decode(const uint8_t *data, size_t size,
			       struct entelea_action_envelope *out);

/**
 * entelea_action_envelope_validate() - 复核目标、实际参数及必需资源
 * @envelope: 已解码对象，调用期间只读。
 * @requirements: 当前可信要求及摘要服务，串行只读借用。
 *
 * Return: 匹配为 ENTELEA_OK，非法组合为 ENTELEA_E_INVALID，
 * 未支持的操作或版本为 ENTELEA_E_UNSUPPORTED，旧代次为
 * ENTELEA_E_STALE，摘要不符为 ENTELEA_E_INVALID_SIG，越范围为
 * ENTELEA_E_PERM。成功也不代表已授权或受理。
 */
entelea_result_t
entelea_action_envelope_validate(
	const struct entelea_action_envelope *envelope,
	const struct entelea_call_requirements *requirements);

#endif /* ENTELEA_ACTION_ENVELOPE_H */
