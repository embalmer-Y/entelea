/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/task_buffer.h>

#include <stdio.h>
#include <string.h>

static const uint8_t source[] = { 0x03, 0x09, 0x17 };

struct size_case {
	struct entelea_task_input input;	/* 地址与有效字节数 */
	size_t required;			/* 任务只接受这一长度 */
	entelea_result_t expected;		/* 表示检查优先于长度比较 */
};

static const struct size_case sizes[] = {
	{ { NULL, 0 }, 0, ENTELEA_OK },
	{ { source, 0 }, 0, ENTELEA_OK },
	{ { NULL, 2 }, 2, ENTELEA_E_INVALID },
	{ { NULL, 1 }, 2, ENTELEA_E_INVALID },
	{ { source, 0 }, 2, ENTELEA_E_RANGE },
	{ { source, 1 }, 2, ENTELEA_E_RANGE },
	{ { source, 2 }, 2, ENTELEA_OK },
	{ { source, 3 }, 2, ENTELEA_E_RANGE },
	/* 这里只比较长度，不按构造的极值访问数据。 */
	{ { source, SIZE_MAX }, SIZE_MAX, ENTELEA_OK },
	{ { source, SIZE_MAX / 2 + 1 }, 0, ENTELEA_E_RANGE },
};

static bool check_write(size_t size, size_t capacity, size_t start)
{
	/* 用独立副本提供输入，调用后也能核对原始字节是否被改写。 */
	uint8_t data[sizeof(source)];
	/* 从第二字节开始提供至多四字节。首尾始终在可写区外。 */
	uint8_t bytes[] = { 0xa5, 0xaa, 0xbb, 0xcc, 0xdd, 0x5a };
	uint8_t expected[sizeof(bytes)];
	struct entelea_task_input input = { data, size };
	struct entelea_task_output output = { bytes + 1, capacity };
	entelea_result_t result;
	size_t offset = start;
	size_t end = start;
	size_t i;

	/*
	 * 这里仅遍历小缓冲区，start + size 至多为 8。
	 * 用终点和逐字节赋值作对照，独立核对实现中的减法与复制。
	 */
	memcpy(data, source, sizeof(data));
	memcpy(expected, bytes, sizeof(bytes));
	if (start > capacity) {
		result = ENTELEA_E_RANGE;
	} else if (start + size > capacity) {
		result = ENTELEA_E_NOMEM;
	} else {
		result = ENTELEA_OK;
		end = start + size;
		for (i = 0; i < size; i++)
			expected[1 + start + i] = source[i];
	}

	return entelea_task_buffer_write(input, output, &offset) == result &&
	       offset == end && !memcmp(bytes, expected, sizeof(bytes)) &&
	       !memcmp(data, source, sizeof(data));
}

struct limit_case {
	struct entelea_task_input input;	/* 本次传入的地址与长度 */
	bool has_output;			/* false 时目标地址为 NULL */
	size_t capacity;			/* 目标描述声明的总容量 */
	size_t start;				/* 调用前后应相同的偏移 */
	entelea_result_t expected;		/* 本表各行均不应写入 */
};

static const struct limit_case limits[] = {
	/* 空范围允许 NULL，非空输入在零容量下仍须报空间不足。 */
	{ { NULL, 0 }, false, 0, 0, ENTELEA_OK },
	{ { NULL, 0 }, true, 2, 2, ENTELEA_OK },
	{ { source, 2 }, false, 0, 0, ENTELEA_E_NOMEM },
	/* 非法描述优先于偏移越界，空输入也不能绕过输出检查。 */
	{ { NULL, 1 }, true, 2, 0, ENTELEA_E_INVALID },
	{ { NULL, 1 }, true, 2, 3, ENTELEA_E_INVALID },
	{ { NULL, 0 }, false, 1, 0, ENTELEA_E_INVALID },
	{ { source, 2 }, false, 1, 2, ENTELEA_E_INVALID },
	/* 极端偏移或长度须在访问数据前拒绝。1 + SIZE_MAX 会回绕。 */
	{ { NULL, 0 }, true, 2, SIZE_MAX, ENTELEA_E_RANGE },
	{ { source, 2 }, true, 2, SIZE_MAX, ENTELEA_E_RANGE },
	{ { source, SIZE_MAX }, true, 2, 1, ENTELEA_E_NOMEM },
	/* 仅最高位置位，防止先收窄再把偏移或长度当成零。 */
	{ { source, 2 }, true, 2, SIZE_MAX / 2 + 1, ENTELEA_E_RANGE },
	{ { source, SIZE_MAX / 2 + 1 }, true, 2, 0, ENTELEA_E_NOMEM },
};

static bool check_unchanged(const struct limit_case *test_case)
{
	uint8_t bytes[] = { 0xaa, 0xbb };
	const uint8_t before[] = { 0xaa, 0xbb };
	struct entelea_task_output output = {
		.data = test_case->has_output ? bytes : NULL,
		.capacity = test_case->capacity,
	};
	size_t offset = test_case->start;
	entelea_result_t result;

	result = entelea_task_buffer_write(test_case->input, output, &offset);
	return result == test_case->expected && offset == test_case->start &&
	       !memcmp(bytes, before, sizeof(bytes));
}

static bool check_retry(void)
{
	uint8_t bytes[] = { 0xaa, 0xbb, 0xcc };
	const uint8_t before[] = { 0xaa, 0xbb, 0xcc };
	const uint8_t after[] = { 0xaa, 0x03, 0x09 };
	struct entelea_task_input input = { source, 2 };
	struct entelea_task_output output = { bytes, 2 };
	size_t offset = 1;
	entelea_result_t result;

	/* 缺少偏移时即使容量够用也不能从头写入。 */
	result = entelea_task_buffer_write(input, output, NULL);
	if (result != ENTELEA_E_INVALID || memcmp(bytes, before, sizeof(bytes)))
		return false;

	/* 少一个字节时保留原内容和偏移。只扩充容量就能原位重试。 */
	result = entelea_task_buffer_write(input, output, &offset);
	if (result != ENTELEA_E_NOMEM || offset != 1 ||
	    memcmp(bytes, before, sizeof(bytes)))
		return false;

	output.capacity = sizeof(bytes);
	result = entelea_task_buffer_write(input, output, &offset);
	return result == ENTELEA_OK && offset == 3 &&
	       !memcmp(bytes, after, sizeof(bytes));
}

int main(void)
{
	size_t i, size, capacity, start;

	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		const struct size_case *test_case = &sizes[i];

		if (entelea_task_input_check_size(test_case->input,
						  test_case->required) !=
		    test_case->expected) {
			fprintf(stderr, "task input size case %zu\n", i);
			return 1;
		}
	}

	for (capacity = 0; capacity <= 4; capacity++) {
		for (start = 0; start <= capacity + 1; start++) {
			for (size = 0; size <= sizeof(source); size++) {
				if (check_write(size, capacity, start))
					continue;
				fprintf(stderr, "write %zu at %zu of %zu\n",
					size, start, capacity);
				return 1;
			}
		}
	}
	for (i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
		if (!check_unchanged(&limits[i])) {
			fprintf(stderr, "task write limit case %zu\n", i);
			return 1;
		}
	}
	if (!check_retry()) {
		fprintf(stderr, "task write retry\n");
		return 1;
	}
	return 0;
}
