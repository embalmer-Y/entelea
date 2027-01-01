/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/time.h>

#include <stdio.h>

struct instant_case {
	entelea_instant_t value;
	bool is_zero;
	bool has_clock_id;
};

static const struct instant_case cases[] = {
	/* { clock_id, ticks }, 是否全零，是否携带时钟 ID */
	{ { 0, 0 }, true, false },
	{ { 0, 1 }, false, false },
	{ { 0, UINT64_C(1) << 32 }, false, false }, /* 仅高 32 位有值 */
	{ { 1, 0 }, false, true },
	{ { UINT32_MAX, UINT64_MAX }, false, true },
};

/* 用 C11 的 _Generic 核对字段类型，不对结构体的填充或总大小做假设。 */
_Static_assert(_Generic(cases[0].value.clock_id, uint32_t: 1, default: 0),
	       "clock_id must be uint32_t");
_Static_assert(_Generic(cases[0].value.ticks, uint64_t: 1, default: 0),
	       "ticks must be uint64_t");

struct clock_pair {
	entelea_instant_t left;
	entelea_instant_t right;
	bool expected;
};

static const struct clock_pair pairs[] = {
	/* 任一方缺少 ID 都不能判为同域，即使两边字段完全相同。 */
	{ { 0, 0 }, { 0, 0 }, false },
	{ { 0, 1 }, { 0, 1 }, false },
	{ { 0, 1 }, { 1, 1 }, false },

	/* 刻度相同的时点可以来自不同域，同域的刻度也可以相差很远。 */
	{ { 1, 7 }, { 2, 7 }, false },
	{ { 1, 7 }, { UINT32_C(0x80000001), 7 }, false }, /* ID 仅最高位不同 */
	{ { 1, 0 }, { 1, UINT64_MAX }, true },
	{ { UINT32_MAX, 1 }, { UINT32_MAX, 1 }, true },
};

int main(void)
{
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct instant_case *test_case = &cases[i];

		if (entelea_instant_is_zero(test_case->value) !=
		    test_case->is_zero) {
			fprintf(stderr, "cases[%zu]: is_zero failed\n", i);
			return 1;
		}
		if (entelea_instant_has_clock_id(test_case->value) !=
		    test_case->has_clock_id) {
			fprintf(stderr, "cases[%zu]: has_clock_id failed\n", i);
			return 1;
		}
	}

	for (i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
		const struct clock_pair *pair = &pairs[i];

		/* 交换两个参数不应影响判断。 */
		if (entelea_instant_same_clock_id(pair->left, pair->right) !=
		    pair->expected ||
		    entelea_instant_same_clock_id(pair->right, pair->left) !=
		    pair->expected) {
			fprintf(stderr, "pairs[%zu]: same_clock_id\n", i);
			return 1;
		}
	}

	return 0;
}
