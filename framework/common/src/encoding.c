/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/encoding.h>

/* 只由下方固定宽度的接口调用。逐字节拼接，不要求地址对齐。 */
static uint64_t unpack(struct entelea_bytes field)
{
	uint64_t value = 0;
	size_t i;

	for (i = 0; i < field.size; i++)
		value = (value << 8) | field.data[i];
	return value;
}

static entelea_result_t pack(struct entelea_buffer output, size_t *offset,
			      uint64_t value, size_t width)
{
	uint8_t data[8];
	struct entelea_bytes field = { data, width };
	size_t i;

	/* 先在本地成形，最后一次写入，不能留下半个字段。 */
	for (i = width; i; i--) {
		data[i - 1] = (uint8_t)value;
		value >>= 8;
	}
	return entelea_bytes_write(field, output, offset);
}

entelea_result_t entelea_read_u64_be(struct entelea_bytes input,
				     size_t *offset, uint64_t *out)
{
	struct entelea_bytes field;
	entelea_result_t rc;

	if (!out)
		return ENTELEA_E_INVALID;
	rc = entelea_bytes_read(input, 8, offset, &field);
	if (rc)
		return rc;
	*out = unpack(field);
	return ENTELEA_OK;
}

entelea_result_t entelea_write_u64_be(struct entelea_buffer output,
				      size_t *offset, uint64_t value)
{
	return pack(output, offset, value, 8);
}

entelea_result_t entelea_read_result_be(struct entelea_bytes input,
					size_t *offset, entelea_result_t *out)
{
	struct entelea_bytes field;
	entelea_result_t rc;
	int64_t value;
	size_t pos;

	if (!offset || !out)
		return ENTELEA_E_INVALID;
	pos = *offset;
	rc = entelea_bytes_read(input, 4, &pos, &field);
	if (rc)
		return rc;

	/*
	 * 四字节原值必能放入 int64_t。符号位置位时显式减去 2^32，
	 * 避免依赖超范围无符号值转有符号值的实现行为。
	 */
	value = (int64_t)unpack(field);
	if (value > INT32_MAX)
		value -= INT64_C(1) << 32;
	if (!entelea_result_is_valid(value))
		return ENTELEA_E_INVALID;
	*out = (entelea_result_t)value;
	*offset = pos;
	return ENTELEA_OK;
}

entelea_result_t
entelea_write_result_be(struct entelea_buffer output, size_t *offset,
			entelea_result_t value)
{
	if (!entelea_result_is_valid(value))
		return ENTELEA_E_INVALID;
	/* 转换到无符号 32 位按模 2^32 进行，保留负数的全部低位。 */
	return pack(output, offset, (uint32_t)value, 4);
}
