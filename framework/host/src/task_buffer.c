/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/task_buffer.h>

#include <string.h>

entelea_result_t
entelea_task_input_check_size(struct entelea_task_input input, size_t expected)
{
	/* 长度恰好相等也不能让缺少数据地址的非空输入通过。 */
	if (!entelea_task_input_is_valid(input))
		return ENTELEA_E_INVALID;

	return input.size == expected ? ENTELEA_OK : ENTELEA_E_RANGE;
}

entelea_result_t
entelea_task_buffer_write(struct entelea_task_input input,
			  struct entelea_task_output output, size_t *offset)
{
	size_t pos;

	if (!offset || !entelea_task_input_is_valid(input) ||
	    !entelea_task_output_is_valid(output))
		return ENTELEA_E_INVALID;

	/*
	 * 先排除越界偏移，保证减法不会下溢。用剩余空间比较长度，
	 * 避免先算 pos + input.size 时发生回绕，让超长输入通过。
	 */
	pos = *offset;
	if (pos > output.capacity)
		return ENTELEA_E_RANGE;
	if (input.size > output.capacity - pos)
		return ENTELEA_E_NOMEM;

	/* 空范围允许 NULL，不能对它做指针运算或传给 memcpy。 */
	if (!input.size)
		return ENTELEA_OK;

	/* 全部检查通过才动目标字节。此时新偏移至多等于总容量。 */
	memcpy(output.data + pos, input.data, input.size);
	*offset = pos + input.size;
	return ENTELEA_OK;
}
