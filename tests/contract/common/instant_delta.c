/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/time.h>

#include <inttypes.h>
#include <stdio.h>

/* 失败时输出仍须是这个值，不能提前写入零、刻度差或部分纳秒数。 */
#define UNCHANGED UINT64_C(0x1122334455667788)

struct interval {
	uint64_t ticks;			/* 用来构造终点的精确跨度 */
	uint64_t rate;			/* 同一时基的每秒刻度数 */
	entelea_result_t ns_result;	/* 刻度差可表示，纳秒可能越界 */
	uint64_t ns;			/* 向下取整的结果或原输出 */
};

static const struct interval intervals[] = {
	/* 同一时点、最小宿主示例、非整除和不足一纳秒的正差。 */
	{ 0, 1, ENTELEA_OK, 0 },
	{ 10, 1000, ENTELEA_OK, 10000000 },
	{ 1, 3, ENTELEA_OK, 333333333 },
	{ 2, 3, ENTELEA_OK, 666666666 },
	{ 1, 2000000000, ENTELEA_OK, 0 },

	/* 刻度差乘十亿恰能容纳和首次超宽。换频率可让商重新可表示。 */
	{ UINT64_C(18446744073), 1,
	  ENTELEA_OK, UINT64_C(18446744073000000000) },
	{ UINT64_C(18446744074), 1, ENTELEA_E_RANGE, UNCHANGED },
	{ UINT64_C(18446744074), 1000000000,
	  ENTELEA_OK, UINT64_C(18446744074) },

	/* 每刻度一微秒。相邻两项只有最后几位纳秒决定能否写出。 */
	{ UINT64_C(18446744073709551), 1000000,
	  ENTELEA_OK, UINT64_C(18446744073709551000) },
	{ UINT64_C(18446744073709552), 1000000, ENTELEA_E_RANGE, UNCHANGED },

	/* 每刻度两纳秒。第二项末位加法恰好越界 1，乘十本身仍安全。 */
	{ INT64_MAX, 500000000, ENTELEA_OK, UINT64_MAX - 1 },
	{ UINT64_C(1) << 63, 500000000, ENTELEA_E_RANGE, UNCHANGED },

	/* 最大跨度的换算结果可恰好到上限，也可能过大或需要舍去半纳秒。 */
	{ UINT64_MAX, 1000000000, ENTELEA_OK, UINT64_MAX },
	{ UINT64_MAX, 999999999, ENTELEA_E_RANGE, UNCHANGED },
	{ UINT64_MAX, 2000000000, ENTELEA_OK, INT64_MAX },
	{ UINT64_MAX, 1, ENTELEA_E_RANGE, UNCHANGED },

	/* 恰好半秒时余数能归零。极大频率下，余数直接乘十也会溢出。 */
	{ UINT64_C(20000000000), UINT64_C(40000000000), ENTELEA_OK, 500000000 },
	{ UINT64_MAX - 1, UINT64_MAX, ENTELEA_OK, 999999999 },
	{ UINT64_MAX, UINT64_MAX, ENTELEA_OK, 1000000000 },
};

static bool check_interval(const struct interval *test_case, uint64_t origin)
{
	const struct entelea_timebase current = { 7, test_case->rate, 1, true };
	const struct entelea_timebase left = current, right = current;
	const entelea_instant_t start = { 7, origin };
	const entelea_instant_t end = { 7, origin + test_case->ticks };
	uint64_t ticks = UNCHANGED, ns = UNCHANGED;
	entelea_result_t tick_result, ns_result;

	/* 三份映射独立保存，核对时基不能依赖指针相等。 */
	tick_result = entelea_instant_delta_ticks(start, &left, end, &right,
						  &current, &ticks);
	ns_result = entelea_instant_delta_ns(start, &left, end,
					     &right, &current, &ns);
	if (tick_result == ENTELEA_OK && ticks == test_case->ticks &&
	    ns_result == test_case->ns_result && ns == test_case->ns)
		return true;

	fprintf(stderr, "start=%" PRIu64 " end=%" PRIu64 " rate=%" PRIu64
		" ticks=(%" PRId32 ", %" PRIu64 ") ns=(%" PRId32 ", %" PRIu64
		") expected ticks=%" PRIu64 " ns=(%" PRId32 ", %" PRIu64 ")\n",
		origin, end.ticks, test_case->rate, tick_result,
		ticks, ns_result, ns,
		test_case->ticks, test_case->ns_result, test_case->ns);
	return false;
}

/* 映射字段依次是时钟域、每秒刻度数、起点代次和有效性。 */
static const struct entelea_timebase base = { 7, 1000, 2, true };
static const struct entelea_timebase other = { 8, 1000, 2, true };
static const struct entelea_timebase zero_rate = { 7, 0, 2, true };
static const struct entelea_timebase old = { 7, 1000, 1, true };
static const struct entelea_timebase changed = { 7, 2000, 2, true };
static const struct entelea_timebase inactive = { 7, 1000, 2, false };

struct rejected_interval {
	const struct entelea_timebase *start_saved;	/* 起点原快照 */
	const struct entelea_timebase *end_saved;	/* 终点原快照 */
	const struct entelea_timebase *current;		/* 当前映射 */
	entelea_result_t expected;			/* 共同错误码 */
};

static const struct rejected_interval rejected[] = {
	/* 反向相差一刻度。只有两端都可信时才能报告区间反向。 */
	{ &base, &base, &base, ENTELEA_E_RANGE },
	{ NULL, &base, &base, ENTELEA_E_UNAVAILABLE },
	{ &base, NULL, &base, ENTELEA_E_UNAVAILABLE },
	{ &base, &base, NULL, ENTELEA_E_UNAVAILABLE },
	{ &other, &base, &base, ENTELEA_E_INVALID },
	{ &base, &base, &zero_rate, ENTELEA_E_INVALID },
	{ &old, &old, &base, ENTELEA_E_STALE },
	{ &base, &changed, &base, ENTELEA_E_STALE },
	{ &base, &base, &inactive, ENTELEA_E_STALE },

	/* 两端均有问题时，缺失优先于非法，非法优先于失效。 */
	{ &other, NULL, &base, ENTELEA_E_UNAVAILABLE },
	{ &old, &zero_rate, &base, ENTELEA_E_INVALID },
};

static bool check_rejected(const struct rejected_interval *test_case,
			   uint64_t origin)
{
	const entelea_instant_t start = { 7, origin }, end = { 7, 20 };
	uint64_t ticks = UNCHANGED, ns = UNCHANGED;
	entelea_result_t tick_result, ns_result;

	tick_result = entelea_instant_delta_ticks(start,
						  test_case->start_saved, end,
						  test_case->end_saved,
						  test_case->current,
						  &ticks);
	ns_result = entelea_instant_delta_ns(start, test_case->start_saved, end,
					     test_case->end_saved,
					     test_case->current, &ns);
	return tick_result == test_case->expected && ticks == UNCHANGED &&
	       ns_result == test_case->expected && ns == UNCHANGED;
}

int main(void)
{
	const entelea_instant_t at = { 7, 10 };
	size_t i;

	/* 即使时基缺失，空输出仍优先报错。 */
	if (entelea_instant_delta_ticks(at, &base, at, &base, &base, NULL) !=
	    ENTELEA_E_INVALID ||
	    entelea_instant_delta_ns(at, &base, at, &base, &base, NULL) !=
	    ENTELEA_E_INVALID ||
	    entelea_instant_delta_ticks(at, NULL, at, NULL, NULL, NULL) !=
	    ENTELEA_E_INVALID ||
	    entelea_instant_delta_ns(at, NULL, at, NULL, NULL, NULL) !=
	    ENTELEA_E_INVALID) {
		fprintf(stderr, "null output must take precedence\n");
		return 1;
	}
	for (i = 0; i < sizeof(intervals) / sizeof(intervals[0]); i++) {
		const struct interval *test_case = &intervals[i];

		/* 覆盖零起点、示例起点 10 和最大终点，构造时也避免回绕。 */
		if (!check_interval(test_case, 0) ||
		    (test_case->ticks <= UINT64_MAX - 10 &&
		     !check_interval(test_case, 10)) ||
		    !check_interval(test_case, UINT64_MAX - test_case->ticks))
			return 1;
	}
	for (i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++) {
		const struct rejected_interval *test_case = &rejected[i];

		/* 时基错误也不能被正向区间或零差的快捷返回掩盖。 */
		if (!check_rejected(test_case, 21) ||
		    (test_case->expected != ENTELEA_E_RANGE &&
		     (!check_rejected(test_case, 10) ||
		      !check_rejected(test_case, 20)))) {
			fprintf(stderr, "rejected interval %zu failed\n", i);
			return 1;
		}
	}
	return 0;
}
