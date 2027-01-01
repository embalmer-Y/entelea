/* SPDX-License-Identifier: Apache-2.0 */
#include <test_clock.h>

#include <stdio.h>

struct read_step {
	uint64_t ticks;			/* 本次读取前设置的绝对刻度 */
	bool fail_read;			/* 本步是否模拟来源故障 */
	entelea_result_t result;	/* 经 Common 接口读取的预期结果 */
	uint64_t output;		/* 调用结束后输出中应保留的刻度 */
};

static const struct read_step steps[] = {
	{ 10, false, ENTELEA_OK, 10 },
	{ 12, false, ENTELEA_OK, 12 },
	/* 跨过任务 A 的期限也不能把失败读数 21 当成有效输出。 */
	{ 21, true, ENTELEA_E_IO, 12 },
	{ 21, false, ENTELEA_OK, 21 },
	/* 同一代次内回退。来源如实报告，是否允许比较由使用方判断。 */
	{ 10, false, ENTELEA_OK, 10 },
};

/* 只比较有意义的字段，结构体填充字节不属于时钟状态。 */
static bool same_state(const struct entelea_test_clock *left,
		       const struct entelea_test_clock *right)
{
	return left->now.clock_id == right->now.clock_id &&
	       left->now.ticks == right->now.ticks &&
	       left->epoch == right->epoch &&
	       left->fail_read == right->fail_read;
}

static bool check_sequence(void)
{
	struct entelea_test_clock source = { .now = { 7, 10 }, .epoch = 1 };
	const entelea_clock_t clock = {
		.context = &source,
		.read = entelea_test_clock_read,
	};
	entelea_instant_t out = { 0 };
	size_t i;

	for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
		const struct read_step *step = &steps[i];
		struct entelea_test_clock before;
		unsigned int attempt;

		source.now.ticks = step->ticks;
		source.fail_read = step->fail_read;
		before = source;
		/* 两次查询之间不重设来源，检查故障持续且读数不自增。 */
		for (attempt = 0; attempt < 2; attempt++) {
			if (entelea_clock_read(&clock, &out) != step->result ||
			    out.clock_id != 7 || out.ticks != step->output ||
			    !same_state(&source, &before)) {
				fprintf(stderr, "step %zu, read %u failed\n",
					i, attempt);
				return false;
			}
		}
	}

	/* 保留原绑定。即使重启前有故障，也应读到新起点的零刻度。 */
	source.fail_read = true;
	if (entelea_test_clock_restart(&source) != ENTELEA_OK ||
	    source.epoch != 2 || source.fail_read ||
	    entelea_clock_read(&clock, &out) != ENTELEA_OK ||
	    out.clock_id != 7 || out.ticks != 0)
		return false;

	/* 与首个读数同域、同刻度，只有驱动能看到代次已经改变。 */
	source.now.ticks = 10;
	return entelea_clock_read(&clock, &out) == ENTELEA_OK &&
	       out.clock_id == 7 && out.ticks == 10 && source.epoch == 2;
}

/* Common 自带临时输出，单测公共接口无法发现回调在失败时误写。 */
static bool check_read_error(const entelea_clock_t *clock,
			     entelea_result_t expected)
{
	entelea_instant_t out = { 9, 42 };

	return clock->read(clock->context, &out) == expected &&
	       out.clock_id == 9 && out.ticks == 42 &&
	       entelea_clock_read(clock, &out) == expected &&
	       out.clock_id == 9 && out.ticks == 42;
}

static bool check_invalid_sources(void)
{
	struct entelea_test_clock invalid[] = {
		{ .now = { 0, 10 }, .epoch = 1, .fail_read = true },
		{ .now = { 7, 10 }, .epoch = 0, .fail_read = true },
	};
	entelea_clock_t clock = { .read = entelea_test_clock_read };
	size_t i;

	if (!check_read_error(&clock, ENTELEA_E_UNAVAILABLE) ||
	    entelea_test_clock_read(&invalid[0], NULL) != ENTELEA_E_INVALID ||
	    entelea_test_clock_restart(NULL) != ENTELEA_E_INVALID)
		return false;

	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		struct entelea_test_clock *bad = &invalid[i];
		const struct entelea_test_clock before = *bad;

		/* 缺少时钟域或代次时，打开故障开关也不能掩盖装配错误。 */
		clock.context = bad;
		if (!check_read_error(&clock, ENTELEA_E_UNAVAILABLE) ||
		    entelea_test_clock_restart(bad) != ENTELEA_E_INVALID ||
		    !same_state(bad, &before))
			return false;
	}
	return true;
}

static bool check_limits_and_isolation(void)
{
	struct entelea_test_clock source = {
		.now = { UINT32_MAX, UINT64_MAX },
		.epoch = UINT64_MAX - 1,
	};
	struct entelea_test_clock other = { .now = { 7, 12 }, .epoch = 1 };
	const struct entelea_test_clock saved = other;
	const entelea_clock_t left = { &source, entelea_test_clock_read };
	const entelea_clock_t right = { &other, entelea_test_clock_read };
	struct entelea_test_clock before;
	entelea_instant_t out = { 0 };

	/* 最后一个非零代次仍然可用，不能提前一代报告耗尽。 */
	if (entelea_clock_read(&left, &out) != ENTELEA_OK ||
	    out.clock_id != UINT32_MAX || out.ticks != UINT64_MAX ||
	    entelea_test_clock_restart(&source) != ENTELEA_OK ||
	    source.epoch != UINT64_MAX || source.now.clock_id != UINT32_MAX ||
	    source.now.ticks != 0)
		return false;

	/* 失败重启不能清除 A 的故障，也不能影响使用相同回调的 B。 */
	source.now.ticks = 13;
	source.fail_read = true;
	before = source;
	return entelea_test_clock_restart(&source) == ENTELEA_E_RANGE &&
	       same_state(&source, &before) &&
	       entelea_clock_read(&right, &out) == ENTELEA_OK &&
	       out.clock_id == 7 && out.ticks == 12 &&
	       check_read_error(&left, ENTELEA_E_IO) &&
	       same_state(&other, &saved);
}

int main(void)
{
	/* 两轮都对照同一组固定预期，避免两轮结果相同却一起出错。 */
	if (!check_sequence() || !check_sequence()) {
		fprintf(stderr, "test clock sequence or restart failed\n");
		return 1;
	}
	if (!check_invalid_sources()) {
		fprintf(stderr, "invalid test clock source accepted\n");
		return 1;
	}
	if (!check_limits_and_isolation()) {
		fprintf(stderr, "test clock limits or isolation failed\n");
		return 1;
	}
	return 0;
}
