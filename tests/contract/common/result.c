/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/result.h>

#include <inttypes.h>
#include <stdio.h>

struct result_case {
	entelea_result_t actual;
	int32_t expected;
};

/*
 * 把每个常量写进调用方实际使用的类型，再与合同规定的整数比较。
 * 期望值独立列出，即使头文件中的定义和断言一起改错也能发现。
 */
static const struct result_case cases[] = {
	{ ENTELEA_OK,              0 },
	{ ENTELEA_PENDING,         1 },
	{ ENTELEA_E_CANCELLED,    -1 },
	{ ENTELEA_E_INVALID,      -2 },
	{ ENTELEA_E_STATE,        -3 },
	{ ENTELEA_E_RANGE,        -4 },
	{ ENTELEA_E_PERM,         -5 },
	{ ENTELEA_E_BUSY,         -6 },
	{ ENTELEA_E_NOMEM,        -7 },
	{ ENTELEA_E_IO,           -8 },
	{ ENTELEA_E_TIMEOUT,      -9 },
	{ ENTELEA_E_NOT_SENT,    -10 },
	{ ENTELEA_E_UNSUPPORTED, -11 },
	{ ENTELEA_E_UNAVAILABLE, -12 },
	{ ENTELEA_E_STALE,       -13 },
	{ ENTELEA_E_CONFLICT,    -14 },
	{ ENTELEA_E_CORRUPT,     -15 },
	{ ENTELEA_E_INVALID_SIG, -16 },
};

/* 直接传入原值。先存进 entelea_result_t 会丢掉要检查的高位。 */
static const int64_t invalid[] = {
	-17, 2,			/* 紧邻合法区间两端的未知码 */
	INT32_MIN, INT32_MAX,
	(int64_t)INT32_MIN - 1,	/* 先扩展再运算，避免有符号溢出 */
	(int64_t)INT32_MAX + 1,
	INT64_MIN, INT64_MAX,

	/* 仅保留低 32 位时，以下值会分别冒充 0、1 和 -1。 */
	-INT64_C(4294967296),
	INT64_C(4294967297),
	UINT32_MAX,
};

int main(void)
{
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		if (!entelea_result_is_valid(cases[i].actual)) {
			fprintf(stderr, "rejected valid result %" PRId32 "\n",
				cases[i].actual);
			return 1;
		}

		if (cases[i].actual == cases[i].expected)
			continue;

		fprintf(stderr, "expected %" PRId32 ", got %" PRId32 "\n",
			cases[i].expected, cases[i].actual);
		return 1;
	}

	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		if (entelea_result_is_valid(invalid[i])) {
			fprintf(stderr, "accepted unknown result %" PRId64 "\n",
				invalid[i]);
			return 1;
		}
	}

	return 0;
}
