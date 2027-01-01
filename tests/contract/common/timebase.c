/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/time.h>
#include <test_clock.h>

#include <stdio.h>

/* 装配方约定域 7 每秒 1000 个刻度。刻度值本身不携带这项约定。 */
static const struct entelea_timebase reference = {
	.clock_id = 7,
	.ticks_per_second = 1000,
	.epoch = 1,
	.valid = true,
};

/* 核对源级字段类型，不依赖结构体的填充方式或总大小。 */
_Static_assert(_Generic(reference.clock_id, uint32_t: 1, default: 0),
	       "clock_id must be uint32_t");
_Static_assert(_Generic(reference.ticks_per_second, uint64_t: 1, default: 0),
	       "ticks_per_second must be uint64_t");
_Static_assert(_Generic(reference.epoch, uint64_t: 1, default: 0),
	       "epoch must be uint64_t");
_Static_assert(_Generic(reference.valid, bool: 1, default: 0),
	       "valid must be bool");

struct mapping_case {
	struct entelea_timebase mapping;	/* 替换保存的或当前的映射 */
	entelea_result_t expected;		/* 与基准映射配对时的结果 */
};

static const struct mapping_case cases[] = {
	/* 依次为时钟域、每秒刻度数、起点代次、是否有效。 */
	{ { 7, 1000, 1, true }, ENTELEA_OK },
	{ { 0, 1000, 1, true }, ENTELEA_E_INVALID },
	{ { 7, 0, 1, true }, ENTELEA_E_INVALID },
	{ { 7, 1000, 0, true }, ENTELEA_E_INVALID },
	{ { 8, 1000, 1, true }, ENTELEA_E_INVALID },
	{ { 7, 1000, 1, false }, ENTELEA_E_STALE },
	{ { 7, 2000, 1, true }, ENTELEA_E_STALE },
	{ { 7, 1000, 2, true }, ENTELEA_E_STALE },
	/* 仅高位不同，防止比较时截断频率、代次或时钟域。 */
	{ { 7, (UINT64_C(1) << 32) + 1000, 1, true }, ENTELEA_E_STALE },
	{ { 7, 1000, (UINT64_C(1) << 32) + 1, true }, ENTELEA_E_STALE },
	{ { UINT32_C(0x80000007), 1000, 1, true }, ENTELEA_E_INVALID },
	/* 字段错误优先于失效。 */
	{ { 7, 0, 2, false }, ENTELEA_E_INVALID },
};

/* 逐字段核对输入保持，避免把结构体填充字节当成合同的一部分。 */
static bool unchanged(const struct entelea_timebase *left,
		      const struct entelea_timebase *right)
{
	return left->clock_id == right->clock_id &&
	       left->epoch == right->epoch &&
	       left->ticks_per_second == right->ticks_per_second &&
	       left->valid == right->valid;
}

static bool check_pair(const struct entelea_timebase *left,
		       const struct entelea_timebase *right,
		       entelea_result_t expected)
{
	struct entelea_timebase saved = *left;
	struct entelea_timebase current = *right;
	const entelea_instant_t at = { 7, 10 };
	entelea_result_t result;

	/* 两次采样落在同一刻度，结果应当只由时基决定。 */
	result = entelea_instant_check_timebase(at, &saved, &current);
	if (result != expected || !unchanged(&saved, left) ||
	    !unchanged(&current, right))
		return false;

	result = entelea_clock_check_progress(at, &saved, at, &current);
	return result == expected && unchanged(&saved, left) &&
	       unchanged(&current, right);
}

struct domain_case {
	entelea_instant_t previous;		/* 已保存的时点 */
	const struct entelea_timebase *saved;	/* 当时的快照，可缺失 */
	entelea_instant_t now;			/* 本次读数，可能跨域 */
	const struct entelea_timebase *current;	/* 当前映射，可缺失 */
	entelea_result_t instant_result;	/* 单独检查 previous */
	entelea_result_t progress_result;	/* 再考虑 now 的时钟域 */
};

static bool check_missing_and_domains(void)
{
	const struct entelea_timebase *base = &reference;
	const struct entelea_timebase no_id = { 0, 1000, 1, true };
	const struct entelea_timebase stale = { 7, 1000, 1, false };
	const entelea_instant_t at = { 7, 10 };
	const entelea_instant_t other = { 8, 10 };
	const entelea_instant_t zero = { 0, 0 };
	const struct domain_case domains[] = {
		/* 查不到域 8 时传空指针，不能拿域 7 的映射代替。 */
		{ other, base, other, NULL,
		  ENTELEA_E_UNAVAILABLE, ENTELEA_E_UNAVAILABLE },
		{ at, NULL, at, base,
		  ENTELEA_E_UNAVAILABLE, ENTELEA_E_UNAVAILABLE },
		{ at, base, other, NULL,
		  ENTELEA_E_UNAVAILABLE, ENTELEA_E_UNAVAILABLE },
		/* 标识全部为零，或两次读数都与映射不同域。 */
		{ zero, &no_id, zero, &no_id,
		  ENTELEA_E_INVALID, ENTELEA_E_INVALID },
		{ other, base, other, base,
		  ENTELEA_E_INVALID, ENTELEA_E_INVALID },
		/* 只有连续读取检查才涉及 now。跨域优先于时基失效。 */
		{ at, base, zero, base, ENTELEA_OK, ENTELEA_E_INVALID },
		{ at, base, other, base, ENTELEA_OK, ENTELEA_E_INVALID },
		{ at, base, other, &stale, ENTELEA_E_STALE, ENTELEA_E_INVALID },
	};
	size_t i;

	for (i = 0; i < sizeof(domains) / sizeof(domains[0]); i++) {
		const struct domain_case *test_case = &domains[i];
		entelea_result_t single, progress;

		single = entelea_instant_check_timebase(test_case->previous,
			test_case->saved,
							test_case->current);
		progress = entelea_clock_check_progress(test_case->previous,
			test_case->saved,
							test_case->now,
			test_case->current);
		if (single != test_case->instant_result ||
		    progress != test_case->progress_result) {
			fprintf(stderr, "domain case %zu failed\n", i);
			return false;
		}
	}
	return true;
}

static bool check_limits(void)
{
	const struct entelea_timebase base = {
		.clock_id = UINT32_MAX,
		.ticks_per_second = UINT64_MAX,
		.epoch = UINT64_MAX,
		.valid = true,
	};
	const entelea_instant_t first = { UINT32_MAX, 0 };
	const entelea_instant_t last = { UINT32_MAX, UINT64_MAX };

	/* 两端相距超过有符号 64 位范围，仍能直接识别前进和回退。 */
	return entelea_clock_check_progress(first, &base, last, &base) ==
	       ENTELEA_OK &&
	       entelea_clock_check_progress(last, &base, first, &base) ==
	       ENTELEA_E_STALE;
}

static bool check_clock(void)
{
	struct entelea_test_clock source = { .now = { 7, 10 }, .epoch = 1 };
	const entelea_clock_t clock = {
		.context = &source,
		.read = entelea_test_clock_read,
	};
	struct entelea_timebase current = reference;
	struct entelea_timebase saved;
	entelea_instant_t initial, later, now;
	entelea_result_t result;

	/* 测试驱动模拟可信宿主。采样与保存时基之间不允许切换起点。 */
	if (entelea_clock_read(&clock, &initial) != ENTELEA_OK)
		return false;
	current.epoch = source.epoch;
	saved = current;

	/* 相邻两次都读到 {7, 10}，唯一变化是宿主观察到的起点代次。 */
	if (entelea_test_clock_restart(&source) != ENTELEA_OK)
		return false;
	source.now.ticks = 10;
	if (entelea_clock_read(&clock, &now) != ENTELEA_OK ||
	    now.clock_id != initial.clock_id || now.ticks != initial.ticks)
		return false;
	current.epoch = source.epoch;
	result = entelea_instant_check_timebase(initial, &saved, &current);
	if (result != ENTELEA_E_STALE)
		return false;
	result = entelea_clock_check_progress(initial, &saved, now, &current);
	if (result != ENTELEA_E_STALE)
		return false;

	/* 旧样本不能沿用。用重启后的样本及其快照重新开始。 */
	saved = current;
	result = entelea_instant_check_timebase(now, &saved, &current);
	if (result != ENTELEA_OK)
		return false;
	source.now.ticks = 21;
	if (entelea_clock_read(&clock, &later) != ENTELEA_OK)
		return false;
	result = entelea_clock_check_progress(now, &saved, later, &current);
	if (result != ENTELEA_OK)
		return false;

	/* 时基没换，只有按采样顺序核对 21 到 10 才能发现回退。 */
	source.now.ticks = 10;
	if (entelea_clock_read(&clock, &now) != ENTELEA_OK)
		return false;
	result = entelea_instant_check_timebase(later, &saved, &current);
	if (result != ENTELEA_OK)
		return false;
	result = entelea_clock_check_progress(later, &saved, now, &current);
	return result == ENTELEA_E_STALE;
}

int main(void)
{
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct mapping_case *test_case = &cases[i];

		/* 分别替换两侧，确保旧快照与当前映射都会被检查。 */
		if (!check_pair(&test_case->mapping, &reference,
				test_case->expected) ||
		    !check_pair(&reference, &test_case->mapping,
				test_case->expected)) {
			fprintf(stderr, "timebase case %zu failed\n", i);
			return 1;
		}
	}
	if (!check_missing_and_domains() || !check_limits()) {
		fprintf(stderr, "timebase domain or boundary check failed\n");
		return 1;
	}
	if (!check_clock()) {
		fprintf(stderr, "clock rollback or restart check failed\n");
		return 1;
	}
	return 0;
}
