/* SPDX-License-Identifier: Apache-2.0 */
#include "request_body.h"

/*
 * 公开合同见 <entelea/action_envelope.h>。字节读取和逻辑字段读取
 * 共用请求校验。两条路径都只处理版本与请求片段，不负责动作准入。
 */
size_t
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

entelea_result_t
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

static entelea_result_t
read_id_at(const uint8_t *data, size_t size, size_t offset,
	   uint64_t *request_id, size_t *next_offset)
{
	uint64_t decoded_id;
	size_t width;

	/*
	 * A4 声明请求对象有四个字段。内层从头编号，首个 01 指请求号。
	 * 例如 A4 01 18 29 中，18 29 表示十进制 41，共占两个字节。
	 */
	if (size - offset < 2 || data[offset] != 0xa4 ||
	    data[offset + 1] != 0x01)
		return ENTELEA_E_INVALID;

	offset += 2;
	width = entelea_action_read_uint(data + offset, size - offset,
					 &decoded_id);
	if (!width || !decoded_id)
		return ENTELEA_E_INVALID;

	*request_id = decoded_id;
	*next_offset = offset + width;
	return ENTELEA_OK;
}

entelea_result_t
entelea_action_envelope_read_request_id(const uint8_t *data, size_t size,
					uint64_t *request_id,
					size_t *next_offset)
{
	entelea_result_t result;
	size_t offset;

	if (!request_id || !next_offset)
		return ENTELEA_E_INVALID;

	/* 遇到未知版本立即返回，不能按格式 1 解释后续的请求字段。 */
	result = entelea_action_envelope_read_prefix(data, size, &offset);
	if (result != ENTELEA_OK)
		return result;

	return read_id_at(data, size, offset, request_id, next_offset);
}

entelea_result_t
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

entelea_result_t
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

entelea_result_t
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

entelea_result_t
entelea_request_body_read(const uint8_t *data, size_t size, size_t *offset,
			  struct entelea_action_request *out)
{
	struct entelea_action_request request;
	entelea_result_t result;
	size_t next_offset;

	if (!data || !offset || !out || *offset > size)
		return ENTELEA_E_INVALID;

	result = read_id_at(data, size, *offset, &request.request_id,
			    &next_offset);
	if (result != ENTELEA_OK)
		return result;
	/* 偏移始终相对同一片段。按请求内的编号顺序接续，不能跳过字段。 */
	result = entelea_action_envelope_read_target_kind(data, size,
							  &request.target_kind,
							  &next_offset);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_action_envelope_read_deadline(data, size,
						       &request.deadline,
						       &next_offset);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_action_envelope_read_idempotent(data, size,
							 &request.idempotent,
							 &next_offset);
	if (result != ENTELEA_OK)
		return result;

	if (entelea_action_request_validate(&request) != ENTELEA_OK)
		return ENTELEA_E_INVALID;

	*out = request;
	*offset = next_offset;
	return ENTELEA_OK;
}

entelea_result_t
entelea_action_envelope_decode_request(const uint8_t *data, size_t size,
				       struct entelea_action_request *out)
{
	struct entelea_action_request request;
	entelea_result_t result;
	size_t offset;

	if (!out)
		return ENTELEA_E_INVALID;

	result = entelea_action_envelope_read_prefix(data, size, &offset);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_request_body_read(data, size, &offset, &request);
	if (result != ENTELEA_OK || offset != size)
		return ENTELEA_E_INVALID;

	*out = request;
	return ENTELEA_OK;
}

const struct entelea_action_field *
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

entelea_result_t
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
