/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/time.h>

#include <inttypes.h>
#include <stdio.h>

struct read_case {
	entelea_instant_t sample;	/* 来源尝试写出的时点 */
	entelea_result_t reported;	/* 回调实际返回的结果码 */
	entelea_result_t expected;	/* 调用方应收到的结果码 */
};

/* 按表中顺序复用同一份输出，检查读数更新、失败保持和故障后恢复。 */
static const struct read_case cases[] = {
	{ { 7, 0 }, ENTELEA_OK, ENTELEA_OK },
	{ { 7, UINT64_C(1) << 32 }, ENTELEA_OK, ENTELEA_OK },

	/* 来源先写刻度就失败，缺少标识不能掩盖真实的读取错误。 */
	{ { 0, 13 }, ENTELEA_E_IO, ENTELEA_E_IO },
	{ { 8, 14 }, ENTELEA_E_UNAVAILABLE, ENTELEA_E_UNAVAILABLE },
	{ { 8, 14 }, ENTELEA_E_STALE, ENTELEA_E_STALE },
	{ { 8, 14 }, ENTELEA_E_RANGE, ENTELEA_E_RANGE },

	/* 当前时点没有“缺省”写法，不能借用上一次成功的时钟域。 */
	{ { 0, 0 }, ENTELEA_OK, ENTELEA_E_STATE },
	{ { 0, 14 }, ENTELEA_OK, ENTELEA_E_STATE },

	/* 其余公共结果码和未知值都不属于同步时钟的返回合同。 */
	{ { 8, 14 }, ENTELEA_PENDING, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_CANCELLED, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_INVALID, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_STATE, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_PERM, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_BUSY, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_NOMEM, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_TIMEOUT, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_NOT_SENT, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_UNSUPPORTED, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_CONFLICT, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_CORRUPT, ENTELEA_E_STATE },
	{ { 8, 14 }, ENTELEA_E_INVALID_SIG, ENTELEA_E_STATE },
	{ { 8, 14 }, INT32_MIN, ENTELEA_E_STATE },
	{ { 8, 14 }, INT32_MAX, ENTELEA_E_STATE },
	{ { UINT32_MAX, UINT64_MAX }, ENTELEA_OK, ENTELEA_OK },
};

struct test_source {
	const struct read_case *current;	/* 借用测试选定的当前用例 */
	size_t calls;				/* 累计次数，检测漏读或重试 */
};

/* 只返回本例指定的值，不推进时间。空上下文模拟无状态来源。 */
static entelea_result_t read_sample(void *context, entelea_instant_t *out)
{
	struct test_source *source = context;
	const struct read_case *test_case;

	if (!source) {
		*out = (entelea_instant_t){ 3, 42 };
		return ENTELEA_OK;
	}

	source->calls++;
	test_case = source->current;
	/* 非零刻度缺少标识时只写刻度，另用全零时点检查显式写零。 */
	if (!test_case->sample.clock_id && test_case->sample.ticks)
		out->ticks = test_case->sample.ticks;
	else
		*out = test_case->sample;
	return test_case->reported;
}

int main(void)
{
	struct test_source source = { .current = &cases[0] };
	const entelea_clock_t clock = {
		.context = &source,
		.read = read_sample,
	};
	const entelea_clock_t missing = { 0 };
	const entelea_clock_t stateless = { .read = read_sample };
	entelea_instant_t out = { 9, 27 };
	size_t i;

	/* 参数错误优先于来源缺失。连一次回调也不能发生。 */
	if (entelea_clock_read(NULL, NULL) != ENTELEA_E_INVALID ||
	    entelea_clock_read(NULL, &out) != ENTELEA_E_INVALID ||
	    entelea_clock_read(&clock, NULL) != ENTELEA_E_INVALID ||
	    entelea_clock_read(&missing, NULL) != ENTELEA_E_INVALID ||
	    entelea_clock_read(&missing, &out) != ENTELEA_E_UNAVAILABLE ||
	    source.calls || out.clock_id != 9 || out.ticks != 27) {
		fprintf(stderr, "invalid arguments or missing source\n");
		return 1;
	}

	if (entelea_clock_read(&stateless, &out) != ENTELEA_OK ||
	    out.clock_id != 3 || out.ticks != 42) {
		fprintf(stderr, "stateless source failed\n");
		return 1;
	}

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct read_case *test_case = &cases[i];
		entelea_instant_t expected = out;
		entelea_result_t result;

		/* 预期输出取决于合同，不能根据被测函数的实际返回值选择。 */
		if (test_case->expected == ENTELEA_OK)
			expected = test_case->sample;
		source.current = test_case;
		result = entelea_clock_read(&clock, &out);
		if (result != test_case->expected || source.calls != i + 1 ||
		    out.clock_id != expected.clock_id ||
		    out.ticks != expected.ticks) {
			fprintf(stderr, "cases[%zu]: result=%" PRId32
				" calls=%zu clock_id=%" PRIu32
				" ticks=%" PRIu64 "\n", i, result,
				source.calls, out.clock_id, out.ticks);
			return 1;
		}
	}

	return 0;
}
