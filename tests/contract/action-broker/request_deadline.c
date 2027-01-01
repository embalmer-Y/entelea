/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_request.h>
#include <test_clock.h>

#include <inttypes.h>
#include <stdio.h>

/* 时基字段依次为时钟域、每秒刻度数、起点代次和有效性。 */
static const struct entelea_timebase base = { 7, 1000, 1, true };
static const struct entelea_timebase fast = { 7, 2000000000, 1, true };
static const struct entelea_timebase other = { 8, 1000, 1, true };
static const struct entelea_timebase later = { 7, 1000, 2, true };
static const struct entelea_timebase inactive = { 7, 1000, 1, false };

struct boundary {
	uint64_t now;			/* 本次检查的当前刻度 */
	uint64_t deadline;		/* 首个禁止新交接的刻度 */
	entelea_result_t expected;	/* 仅针对这一项期限的结论 */
};

static const struct boundary boundaries[] = {
	/* 同一时刻分别检查 A 和 B，A 到期不应影响 B。 */
	{ 19, 20, ENTELEA_OK },
	{ 20, 20, ENTELEA_E_TIMEOUT },
	{ 21, 20, ENTELEA_E_TIMEOUT },
	{ 19, 30, ENTELEA_OK },
	{ 20, 30, ENTELEA_OK },
	{ 21, 30, ENTELEA_OK },

	/* 域 7 的零刻度有明确含义。极大跨度不能靠有符号相减判断。 */
	{ 0, 0, ENTELEA_E_TIMEOUT },
	{ 1, 0, ENTELEA_E_TIMEOUT },
	{ 0, UINT64_MAX, ENTELEA_OK },
	{ UINT64_MAX, 0, ENTELEA_E_TIMEOUT },
	{ UINT64_MAX - 1, UINT64_MAX, ENTELEA_OK },
	{ UINT64_MAX, UINT64_MAX, ENTELEA_E_TIMEOUT },
};

static bool check_boundaries(const struct entelea_timebase *map)
{
	/* 两个时点取得时间不同，分别保存的快照不必具有相同地址。 */
	const struct entelea_timebase limit_map = *map, now_map = *map;
	size_t i;

	for (i = 0; i < sizeof(boundaries) / sizeof(boundaries[0]); i++) {
		const struct boundary *test_case = &boundaries[i];
		entelea_instant_t deadline = { map->clock_id,
			test_case->deadline };
		entelea_instant_t now = { map->clock_id, test_case->now };
		entelea_result_t result;

		result = entelea_action_deadline_check(deadline, &limit_map,
						       now, &now_map, map);
		if (result != test_case->expected) {
			fprintf(stderr, "rate=%" PRIu64 " now=%" PRIu64
				" deadline=%" PRIu64 " got=%" PRId32
				" expected=%" PRId32 "\n",
				map->ticks_per_second, test_case->now,
				test_case->deadline,
				result, test_case->expected);
			return false;
		}
	}
	return true;
}

static bool check_representation(void)
{
	const entelea_instant_t none = { 0, 0 }, malformed = { 0, 1 };
	const entelea_instant_t deadline = { 7, 20 }, across = { 8, 19 };

	/* 只有全零期限允许没有读数。缺失的当前读数不能冒充域内零刻度。 */
	return entelea_action_deadline_check(none, NULL, none, NULL, NULL) ==
	       ENTELEA_OK &&
	       entelea_action_deadline_check(malformed, NULL, none, NULL,
					     NULL) == ENTELEA_E_INVALID &&
	       entelea_action_deadline_check(deadline, &base, none, &base,
					     &base) == ENTELEA_E_INVALID &&
	       entelea_action_deadline_check(deadline, &base, across, &other,
					     &base) == ENTELEA_E_INVALID;
}

struct rejected_mapping {
	const struct entelea_timebase *deadline_saved;	/* 期限原快照 */
	const struct entelea_timebase *now_saved;	/* 读数原快照 */
	const struct entelea_timebase *current;		/* 当前映射 */
	entelea_result_t expected;			/* 不能比较的原因 */
};

static const struct rejected_mapping rejected[] = {
	{ NULL, &base, &base, ENTELEA_E_UNAVAILABLE },
	{ &base, NULL, &base, ENTELEA_E_UNAVAILABLE },
	{ &base, &base, NULL, ENTELEA_E_UNAVAILABLE },
	{ &other, &base, &base, ENTELEA_E_INVALID },
	{ &fast, &base, &base, ENTELEA_E_STALE },
	{ &base, &later, &base, ENTELEA_E_STALE },
	{ &base, &base, &inactive, ENTELEA_E_STALE },
	/* 两侧同时出错，沿用 Common 的缺失、非法、失效优先级。 */
	{ &other, NULL, &base, ENTELEA_E_UNAVAILABLE },
	{ &other, &fast, &base, ENTELEA_E_INVALID },
};

/* 模拟宿主在交接前重新采样。读取或回退检查失败时必须在比较前返回。 */
static entelea_result_t check_sample(const entelea_clock_t *clock,
				     entelea_instant_t previous)
{
	const entelea_instant_t deadline = { 7, 20 };
	entelea_instant_t now;
	entelea_result_t result;

	result = entelea_clock_read(clock, &now);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_clock_check_progress(previous, &base, now, &base);
	if (result != ENTELEA_OK)
		return result;
	return entelea_action_deadline_check(deadline, &base, now, &base,
					     &base);
}

static bool check_clock(void)
{
	struct entelea_test_clock source = { { 7, 19 }, 1, false };
	const entelea_clock_t clock = { &source, entelea_test_clock_read };
	const entelea_instant_t deadline = { 7, 20 };
	struct entelea_timebase current = base;
	entelea_instant_t previous, now;

	if (entelea_clock_read(&clock, &previous) != ENTELEA_OK ||
	    check_sample(&clock, previous) != ENTELEA_OK)
		return false;

	/* 读取失败不能沿用旧值。回退后即使刻度很小也不能重新放行。 */
	source.fail_read = true;
	if (check_sample(&clock, previous) != ENTELEA_E_IO)
		return false;
	source.fail_read = false;
	source.now.ticks = 18;
	if (check_sample(&clock, previous) != ENTELEA_E_STALE)
		return false;

	/* 重启后重新走到 19。新读数有效，旧期限已不能用新起点解释。 */
	if (entelea_test_clock_restart(&source) != ENTELEA_OK)
		return false;
	current.epoch = source.epoch;
	source.now.ticks = previous.ticks;
	if (entelea_clock_read(&clock, &now) != ENTELEA_OK)
		return false;
	return entelea_action_deadline_check(deadline, &base, now, &current,
					     &current) == ENTELEA_E_STALE;
}

int main(void)
{
	const entelea_instant_t at = { 7, 20 };
	size_t i;

	/* fast 中一个刻度仅半纳秒。剩余一刻度时仍允许继续检查。 */
	if (!check_boundaries(&base) || !check_boundaries(&fast))
		return 1;
	if (!check_representation()) {
		fprintf(stderr, "deadline representation failed\n");
		return 1;
	}
	if (!check_clock()) {
		fprintf(stderr, "deadline clock sequence failed\n");
		return 1;
	}
	for (i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++) {
		const struct rejected_mapping *test_case = &rejected[i];
		entelea_result_t result;

		/* 相同刻度也必须先核实时基，不能把不可比误报为超时。 */
		result = entelea_action_deadline_check(
			at, test_case->deadline_saved, at,
			test_case->now_saved, test_case->current);
		if (result != test_case->expected) {
			fprintf(stderr, "deadline mapping %zu got=%" PRId32
				" expected=%" PRId32 "\n",
				i, result, test_case->expected);
			return 1;
		}
	}
	return 0;
}
