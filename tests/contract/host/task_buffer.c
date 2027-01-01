/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/task_buffer.h>

#include <stdio.h>

struct buffer_case {
	bool has_data;		/* true 时提供非空地址，false 时传 NULL */
	size_t bytes;		/* 分别作为输入有效长度和输出可写容量 */
	bool expected;		/* 两种描述都应得到的表示检查结果 */
};

static const struct buffer_case cases[] = {
	/* 零字节时，保留原缓冲区地址和传 NULL 都能表示空范围。 */
	{ false, 0, true },
	{ true,  0, true },
	{ false, 1, false },
	{ true,  1, true },
	{ false, 2, false },
	{ true,  2, true },

	/*
	 * 只测试字段关系，不按以下长度读写。最高位单独置位时，
	 * 若先把字节数收窄，就可能把非零长度误当成空范围。
	 */
	{ false, SIZE_MAX / 2 + 1, false },
	{ true,  SIZE_MAX / 2 + 1, true },
	{ false, SIZE_MAX, false },
	{ true,  SIZE_MAX, true },
};

static bool check_case(const struct buffer_case *test_case)
{
	const uint8_t source[] = { 0x03, 0x09 };
	uint8_t destination[] = { 0xa5, 0x5a };
	struct entelea_task_input input = {
		.data = test_case->has_data ? source : NULL,
		.size = test_case->bytes,
	};
	struct entelea_task_output output = {
		.data = test_case->has_data ? destination : NULL,
		.capacity = test_case->bytes,
	};

	/* 分别核对指向只读字节和可写字节的指针，不依赖结构体布局。 */
	_Static_assert(_Generic(input.data, const uint8_t *: 1, default: 0),
		       "input must point to const bytes");
	_Static_assert(_Generic(input.size, size_t: 1, default: 0),
		       "input size must be size_t");
	_Static_assert(_Generic(output.data, uint8_t *: 1, default: 0),
		       "output must point to writable bytes");
	_Static_assert(_Generic(output.capacity, size_t: 1, default: 0),
		       "output capacity must be size_t");

	if (entelea_task_input_is_valid(input) != test_case->expected ||
	    entelea_task_output_is_valid(output) != test_case->expected)
		return false;

	/* 表示检查即使成功也不能提前写结果或清空调用方的缓冲区。 */
	return source[0] == 0x03 && source[1] == 0x09 &&
	       destination[0] == 0xa5 && destination[1] == 0x5a;
}

int main(void)
{
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		if (!check_case(&cases[i])) {
			fprintf(stderr, "task buffer: data=%s bytes=%zu\n",
				cases[i].has_data ? "present" : "NULL",
				cases[i].bytes);
			return 1;
		}
	}
	return 0;
}
