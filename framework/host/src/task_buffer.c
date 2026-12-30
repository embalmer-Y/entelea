/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/task_buffer.h>

#include <entelea/bytes.h>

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
	/* 只投影本次借用的地址和长度。异步输入副本仍归宿主管理。 */
	struct entelea_bytes from = { input.data, input.size };
	struct entelea_buffer to = { output.data, output.capacity };

	return entelea_bytes_write(from, to, offset);
}
