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

/* 每层独立编号。保留所有出现项，提前去重会掩盖重复的控制字段。 */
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
static inline size_t
entelea_action_read_uint(const uint8_t *data, size_t size, uint64_t *out)
{
	/* 每档的下界。低于它的数能用更短的编码表示，必须拒绝。 */
	static const uint64_t minimum[] = {
		24,			/* 0x18 后接 1 字节 */
		256,			/* 0x19 后接 2 字节 */
		65536,			/* 0x1a 后接 4 字节 */
		UINT64_C(4294967296),	/* 0x1b 后接 8 字节 */
	};
	uint64_t value = 0;
	size_t index, extra, i;
	uint8_t head;

	if (!data || !size || !out)
		return 0;

	/* 0～23 直接写在首字节。更大的无符号整数须按最短宽度读取。 */
	head = data[0];
	if (head < 0x18) {
		*out = head;
		return 1;
	}

	/* 排除保留编码和其他类型，不能把布尔真等同于整数 1。 */
	if (head > 0x1b)
		return 0;

	/* 下标只可能是 0～3，左移后得到 1、2、4、8 个附加字节。 */
	index = (size_t)head - 0x18;
	extra = 1U << index;
	if (size < 1 + extra)
		return 0;

	/* 高位在前。保留全部 64 位，避免把 4294967297 误读为 1。 */
	for (i = 0; i < extra; i++)
		value = (value << 8) | data[1 + i];
	if (value < minimum[index])
		return 0;

	*out = value;
	return 1 + extra;
}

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
static inline entelea_result_t
entelea_action_envelope_read_prefix(const uint8_t *data, size_t size,
				    size_t *request_offset)
{
	uint64_t version;
	size_t width;

	if (!data || !request_offset || size < 4)
		return ENTELEA_E_INVALID;

	/* A2 限定外层恰有两个字段。编号 01 后面是封装的格式版本。 */
	if (data[0] != 0xa2 || data[1] != 0x01)
		return ENTELEA_E_INVALID;
	width = entelea_action_read_uint(data + 2, size - 2, &version);
	if (!width || !version)
		return ENTELEA_E_INVALID;

	/*
	 * 编号 02 标记请求。先排除版本重复，再判断是否支持该版本。
	 * 例如 A2 01 02 01 02 写了两次版本 2，应当报字段非法。
	 */
	if (2 + width >= size || data[2 + width] != 0x02)
		return ENTELEA_E_INVALID;
	if (version != 1)
		return ENTELEA_E_UNSUPPORTED;

	*request_offset = 3 + width;
	return ENTELEA_OK;
}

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
static inline entelea_result_t
entelea_action_envelope_read_request_id(const uint8_t *data, size_t size,
					uint64_t *request_id,
					size_t *next_offset)
{
	entelea_result_t result;
	size_t offset, width;
	uint64_t id;

	if (!request_id || !next_offset)
		return ENTELEA_E_INVALID;

	/* 遇到未知版本立即返回，不能按格式 1 解释后续的请求字段。 */
	result = entelea_action_envelope_read_prefix(data, size, &offset);
	if (result != ENTELEA_OK)
		return result;

	/*
	 * A4 声明请求对象有四个字段。内层从头编号，首个 01 指请求号。
	 * 例如 A4 01 18 29 中，18 29 表示十进制 41，共占两个字节。
	 */
	if (size - offset < 2 || data[offset] != 0xa4 ||
	    data[offset + 1] != 0x01)
		return ENTELEA_E_INVALID;

	offset += 2;
	width = entelea_action_read_uint(data + offset, size - offset, &id);
	if (!width || !id)
		return ENTELEA_E_INVALID;

	*request_id = id;
	*next_offset = offset + width;
	return ENTELEA_OK;
}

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
static inline entelea_result_t
entelea_action_envelope_read_target_kind(const uint8_t *data, size_t size,
					 uint32_t *target_kind, size_t *offset)
{
	size_t pos, width;
	uint64_t value;

	if (!data || !target_kind || !offset)
		return ENTELEA_E_INVALID;

	/*
	 * 请求内编号 02 保留禁用，编号 01 的请求号之后必须直接出现 03。
	 * 例如 03 01 声明调用 App。向后搜索 03 会掩盖重复或禁用字段。
	 */
	pos = *offset;
	if (pos >= size || data[pos] != 0x03)
		return ENTELEA_E_INVALID;

	/* 跳过编号后按剩余长度读取，先检查完整值再收窄。 */
	pos++;
	width = entelea_action_read_uint(data + pos, size - pos, &value);
	if (!width || !entelea_action_target_kind_is_valid(value))
		return ENTELEA_E_INVALID;

	*target_kind = (uint32_t)value;
	*offset = pos + width;
	return ENTELEA_OK;
}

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
static inline entelea_result_t
entelea_action_envelope_read_deadline(const uint8_t *data, size_t size,
				      entelea_instant_t *deadline,
				      size_t *offset)
{
	entelea_instant_t instant;
	size_t pos, width;
	uint64_t clock_id;

	if (!data || !deadline || !offset)
		return ENTELEA_E_INVALID;

	/*
	 * 04 是请求内的截止时间，A2 声明该时点恰有两个字段。
	 * 内层从 01 重新编号。即使未指定期限，也必须显式传入两个零。
	 */
	pos = *offset;
	if (pos > size || size - pos < 3 || data[pos] != 0x04 ||
	    data[pos + 1] != 0xa2 || data[pos + 2] != 0x01)
		return ENTELEA_E_INVALID;
	pos += 3;

	/* 01 指定时钟域。先检查原值，避免截断高位后误指另一个时钟域。 */
	width = entelea_action_read_uint(data + pos, size - pos, &clock_id);
	if (!width || clock_id > UINT32_MAX)
		return ENTELEA_E_INVALID;
	instant.clock_id = (uint32_t)clock_id;
	pos += width;

	/*
	 * 02 给出该域内的刻度，单位和起点由时钟域定义。
	 * 零刻度须与时钟域一起解释，不能仅凭它判断请求未指定期限。
	 */
	if (pos >= size || data[pos] != 0x02)
		return ENTELEA_E_INVALID;
	pos++;
	width = entelea_action_read_uint(data + pos, size - pos,
					 &instant.ticks);
	if (!width || !entelea_action_deadline_is_valid(instant))
		return ENTELEA_E_INVALID;

	/* 两个字段都通过后再写回，避免刻度出错时只更新时钟域。 */
	*deadline = instant;
	*offset = pos + width;
	return ENTELEA_OK;
}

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
static inline entelea_result_t
entelea_action_envelope_read_idempotent(const uint8_t *data, size_t size,
					bool *idempotent, size_t *offset)
{
	size_t pos;
	uint8_t value;

	if (!data || !idempotent || !offset)
		return ENTELEA_E_INVALID;

	/*
	 * 截止时间的内层映射已经结束，05 是请求内的字段编号。
	 * 先确认偏移有效再做减法，避免用 pos + 2 判断长度时回绕。
	 */
	pos = *offset;
	if (pos > size || size - pos < 2 || data[pos] != 0x05)
		return ENTELEA_E_INVALID;

	/* CBOR 的 F4 和 F5 分别表示假和真。整数 00 和 01 也必须拒绝。 */
	value = data[pos + 1];
	if (value != 0xf4 && value != 0xf5)
		return ENTELEA_E_INVALID;

	*idempotent = value == 0xf5;
	*offset = pos + 2;
	return ENTELEA_OK;
}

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
static inline entelea_result_t
entelea_action_envelope_decode_request(const uint8_t *data, size_t size,
				       struct entelea_action_request *out)
{
	struct entelea_action_request request;
	entelea_result_t result;
	size_t offset;

	if (!out)
		return ENTELEA_E_INVALID;

	/*
	 * 请求号读取会先核对版本前缀。未知版本也可能只有四字节前缀，
	 * 不能提前套用格式 1 的长度范围，否则会误报为截断。
	 */
	result = entelea_action_envelope_read_request_id(data, size,
							 &request.request_id,
							 &offset);
	if (result != ENTELEA_OK)
		return result;

	/* 偏移始终相对同一片段。按请求内的编号顺序接续，不能跳过字段。 */
	result = entelea_action_envelope_read_target_kind(data, size,
							  &request.target_kind,
							  &offset);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_action_envelope_read_deadline(data, size,
						       &request.deadline,
						       &offset);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_action_envelope_read_idempotent(data, size,
							 &request.idempotent,
							 &offset);
	if (result != ENTELEA_OK)
		return result;

	/*
	 * 单字段读取允许后面还有数据，整个片段必须恰好在布尔值后结束。
	 * 最后与逻辑字段读取共用请求校验，通过后才一次写回所有字段。
	 */
	if (offset != size ||
	    entelea_action_request_validate(&request) != ENTELEA_OK)
		return ENTELEA_E_INVALID;

	*out = request;
	return ENTELEA_OK;
}

/**
 * entelea_action_find_field() - 在当前层查找唯一的指定字段
 * @list: 调用期间可读的字段数组和元素数
 * @number: 该层合同规定的编号
 * @type: 该字段应有的类型
 *
 * Return: 返回借自输入的字段指针。列表无效、缺失、重复或类型不符
 * 均返回 NULL。必须检查完这一层才能确认唯一，重复项即使同值也拒绝。
 */
static inline const struct entelea_action_field *
entelea_action_find_field(struct entelea_action_field_list list,
			  uint64_t number, uint32_t type)
{
	const struct entelea_action_field *found = NULL;
	size_t i;

	if (!list.fields || list.count > SIZE_MAX / sizeof(*list.fields))
		return NULL;

	for (i = 0; i < list.count; i++) {
		const struct entelea_action_field *field = &list.fields[i];

		if (field->number != number)
			continue;
		if (found || field->type != type)
			return NULL;
		found = field;
	}
	return found;
}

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
static inline entelea_result_t
entelea_action_envelope_read_request(const struct entelea_action_field *fields,
				     size_t count,
				     struct entelea_action_request *out)
{
	struct entelea_action_field_list outer = { fields, count };
	struct entelea_action_field_list body, instant;
	const struct entelea_action_field *version, *request, *id, *target;
	const struct entelea_action_field *deadline, *flag, *clock_id, *ticks;
	struct entelea_action_request result;

	if (!out)
		return ENTELEA_E_INVALID;

	/* 先确认外层 1 号版本。未知格式下不能套用当前请求的字段规则。 */
	version = entelea_action_find_field(outer, 1,
					     ENTELEA_ACTION_FIELD_UINT);
	if (!version || !version->value)
		return ENTELEA_E_INVALID;
	if (version->value != 1)
		return ENTELEA_E_UNSUPPORTED;

	/*
	 * 各层都要求字段数精确匹配，且每个必需编号恰好出现一次。
	 * 因此不能夹带额外字段，也不能拿保留的 2/2 替换合法字段。
	 */
	if (count != 2)
		return ENTELEA_E_INVALID;
	request = entelea_action_find_field(outer, 2,
					     ENTELEA_ACTION_FIELD_OBJECT);
	if (!request || request->object.count != 4)
		return ENTELEA_E_INVALID;

	body = request->object;
	id = entelea_action_find_field(body, 1, ENTELEA_ACTION_FIELD_UINT);
	target = entelea_action_find_field(body, 3, ENTELEA_ACTION_FIELD_UINT);
	deadline = entelea_action_find_field(body, 4,
					      ENTELEA_ACTION_FIELD_OBJECT);
	flag = entelea_action_find_field(body, 5, ENTELEA_ACTION_FIELD_BOOL);
	if (!id || !target || !deadline || !flag || deadline->object.count != 2)
		return ENTELEA_E_INVALID;

	instant = deadline->object;
	clock_id = entelea_action_find_field(instant, 1,
					      ENTELEA_ACTION_FIELD_UINT);
	ticks = entelea_action_find_field(instant, 2,
					  ENTELEA_ACTION_FIELD_UINT);
	if (!clock_id || !ticks || target->value > UINT32_MAX ||
	    clock_id->value > UINT32_MAX || flag->value > 1)
		return ENTELEA_E_INVALID;

	/* 收窄前已检查范围。先校验局部对象，避免失败留下半份请求。 */
	result.request_id = id->value;
	result.target_kind = (uint32_t)target->value;
	result.deadline.clock_id = (uint32_t)clock_id->value;
	result.deadline.ticks = ticks->value;
	result.idempotent = flag->value != 0;
	if (entelea_action_request_validate(&result) != ENTELEA_OK)
		return ENTELEA_E_INVALID;

	*out = result;
	return ENTELEA_OK;
}

#endif /* ENTELEA_ACTION_ENVELOPE_H */
