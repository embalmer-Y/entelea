/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/bytes.h>

#include <string.h>

entelea_result_t entelea_bytes_read(struct entelea_bytes input, size_t length,
				    size_t *offset, struct entelea_bytes *out)
{
	size_t pos;

	if (!offset || !out || (input.size && !input.data))
		return ENTELEA_E_INVALID;
	pos = *offset;
	/* 先验证减数，再比较余量。不能让超长字段经加法回绕后通过。 */
	if (pos > input.size || length > input.size - pos)
		return ENTELEA_E_RANGE;

	/* 即使偏移为零，也不能对空地址做指针运算。 */
	out->data = length ? input.data + pos : NULL;
	out->size = length;
	*offset = pos + length;
	return ENTELEA_OK;
}

entelea_result_t entelea_bytes_write(struct entelea_bytes input,
				     struct entelea_buffer output,
				     size_t *offset)
{
	size_t pos;

	if (!offset || (input.size && !input.data) ||
	    (output.capacity && !output.data))
		return ENTELEA_E_INVALID;
	pos = *offset;
	if (pos > output.capacity)
		return ENTELEA_E_RANGE;
	if (input.size > output.capacity - pos)
		return ENTELEA_E_NOMEM;

	/* 通过全部检查才开始写。空范围可能没有地址，不能交给 memcpy。 */
	if (input.size) {
		memcpy(output.data + pos, input.data, input.size);
		*offset = pos + input.size;
	}
	return ENTELEA_OK;
}
