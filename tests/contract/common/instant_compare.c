/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/time.h>

#include <inttypes.h>
#include <stdio.h>

/* 用表中位置确定预期顺序，覆盖低 32 位重复和跨越有符号上限的刻度。 */
static const uint64_t ticks[] = {
	0, 1, UINT64_C(1) << 32,
	INT64_MAX, UINT64_C(1) << 63,
	UINT64_MAX - 1, UINT64_MAX,
};

static bool check_order(void)
{
	const struct entelea_timebase limit = {
		.clock_id = UINT32_MAX,
		.ticks_per_second = UINT64_MAX,
		.epoch = UINT64_MAX,
		.valid = true,
	};
	const size_t count = sizeof(ticks) / sizeof(ticks[0]);
	size_t i, j;

	/*
	 * 同一份稳定快照可只读共享。遍历全部有序对，包含交换和自比。
	 * 预期值只对两个 0 或 1 的判断结果做减法，不对刻度做减法。
	 */
	for (i = 0; i < count; i++) {
		entelea_instant_t left = { limit.clock_id, ticks[i] };

		for (j = 0; j < count; j++) {
			entelea_instant_t right = { limit.clock_id, ticks[j] };
			int expected = (i > j) - (i < j);
			entelea_result_t result;
			int order = 42;

			result = entelea_instant_compare(left,
				&limit, right, &limit,
							 &limit, &order);
			if (result != ENTELEA_OK || order != expected) {
				fprintf(stderr, "ticks[%zu] vs ticks[%zu]: "
					"result=%" PRId32 ", order=%d "
					"(expected %d)\n",
					i, j, result, order, expected);
				return false;
			}
		}
	}
	return true;
}

/* 时基字段依次为时钟域、每秒刻度数、起点代次和有效性。 */
static const struct entelea_timebase base = { 7, 1000, 2, true };
static const struct entelea_timebase other = { 8, 1000, 2, true };
static const struct entelea_timebase old = { 7, 1000, 1, true };
static const struct entelea_timebase changed = { 7, 2000, 2, true };
static const struct entelea_timebase inactive = { 7, 1000, 2, false };
static const struct entelea_timebase zero_rate = { 7, 0, 2, true };
static const struct entelea_timebase zero_epoch = { 7, 1000, 0, true };

struct rejected_pair {
	uint32_t left_id;				/* 左侧时点的域 */
	const struct entelea_timebase *left_saved;	/* 左侧时基快照 */
	uint32_t right_id;				/* 右侧时点的域 */
	const struct entelea_timebase *right_saved;	/* 右侧时基快照 */
	const struct entelea_timebase *current;	/* 宿主当前提供的映射 */
	entelea_result_t expected;		/* 两种顺序都应返回的错误 */
};

static const struct rejected_pair rejected[] = {
	/* 映射缺失、域不匹配和字段非法。每行还会反向检查。 */
	{ 7, NULL, 7, &base, &base, ENTELEA_E_UNAVAILABLE },
	{ 7, &base, 7, &base, NULL, ENTELEA_E_UNAVAILABLE },
	{ 0, &base, 7, &base, &base, ENTELEA_E_INVALID },
	{ 8, &other, 7, &base, &base, ENTELEA_E_INVALID },
	{ 7, &other, 7, &base, &base, ENTELEA_E_INVALID },
	{ 7, &base, 7, &base, &other, ENTELEA_E_INVALID },
	{ 7, &zero_rate, 7, &base, &base, ENTELEA_E_INVALID },
	{ 7, &base, 7, &base, &zero_rate, ENTELEA_E_INVALID },
	{ 7, &zero_epoch, 7, &base, &base, ENTELEA_E_INVALID },
	{ 7, &base, 7, &base, &zero_epoch, ENTELEA_E_INVALID },

	/* 一侧失效、两侧同属旧起点、频率改变或当前映射被撤销。 */
	{ 7, &old, 7, &base, &base, ENTELEA_E_STALE },
	{ 7, &old, 7, &old, &base, ENTELEA_E_STALE },
	{ 7, &changed, 7, &base, &base, ENTELEA_E_STALE },
	{ 7, &inactive, 7, &base, &base, ENTELEA_E_STALE },
	{ 7, &base, 7, &base, &inactive, ENTELEA_E_STALE },

	/* 两侧同时出错，缺失优先于非法，非法优先于失效。 */
	{ 7, NULL, 8, &other, &base, ENTELEA_E_UNAVAILABLE },
	{ 7, NULL, 7, &old, &base, ENTELEA_E_UNAVAILABLE },
	{ 7, &old, 7, &zero_rate, &base, ENTELEA_E_INVALID },
};

static bool check_rejected(const struct rejected_pair *test_case)
{
	entelea_instant_t left = { test_case->left_id, 10 };
	entelea_instant_t right = { test_case->right_id, 10 };
	entelea_result_t result;
	int order = 42;

	/* 刻度恰好相同也不能写入 0。哨兵值能暴露任一种顺序的误写。 */
	result = entelea_instant_compare(left, test_case->left_saved,
					 right, test_case->right_saved,
					 test_case->current, &order);
	if (result != test_case->expected || order != 42)
		return false;

	result = entelea_instant_compare(right, test_case->right_saved,
					 left, test_case->left_saved,
					 test_case->current, &order);
	return result == test_case->expected && order == 42;
}

/* 用字段核对快照，避免比较结构体填充字节。 */
static bool same_timebase(const struct entelea_timebase *left,
			  const struct entelea_timebase *right)
{
	return left->clock_id == right->clock_id &&
	       left->epoch == right->epoch &&
	       left->ticks_per_second == right->ticks_per_second &&
	       left->valid == right->valid;
}

static bool check_restart(void)
{
	struct entelea_timebase left_saved = old, right_saved = old,
		current = old;
	const entelea_instant_t left = { 7, 21 };
	const entelea_instant_t right = { 7, 10 };
	entelea_result_t result;
	int order = 42;

	/* 两份快照独立保存。较晚的时点放在左侧仍然可以比较。 */
	result = entelea_instant_compare(left, &left_saved, right, &right_saved,
					 &current, &order);
	if (result != ENTELEA_OK || order != 1 ||
	    !same_timebase(&left_saved, &old) ||
	    !same_timebase(&right_saved, &old) ||
	    !same_timebase(&current, &old))
		return false;

	/* 模拟重启后只更换当前映射。即使刻度不同也不能沿用旧结论。 */
	current = base;
	result = entelea_instant_compare(left, &left_saved, right, &right_saved,
					 &current, &order);
	return result == ENTELEA_E_STALE && order == 1 &&
	       same_timebase(&left_saved, &old) &&
	       same_timebase(&right_saved, &old) &&
	       same_timebase(&current, &base);
}

int main(void)
{
	const entelea_instant_t at = { 7, 10 };
	size_t i;

	if (entelea_instant_compare(at, &base, at, &base, &base, NULL) !=
	    ENTELEA_E_INVALID ||
	    entelea_instant_compare(at, NULL, at, NULL, NULL, NULL) !=
	    ENTELEA_E_INVALID) {
		fprintf(stderr, "null output must take precedence\n");
		return 1;
	}
	if (!check_order())
		return 1;
	if (!check_restart()) {
		fprintf(stderr, "restart or input preservation failed\n");
		return 1;
	}
	for (i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++) {
		if (!check_rejected(&rejected[i])) {
			fprintf(stderr, "rejected pair %zu failed\n", i);
			return 1;
		}
	}
	return 0;
}
