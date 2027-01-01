/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_receipt.h>

#include <inttypes.h>
#include <stdio.h>

/* 按 Broker LLD §4 逐项固定编号。互换两个名称不会改变合法值集合。 */
_Static_assert(ENTELEA_RECEIPT_STATE_ACCEPTED == 1, "ACCEPTED");
_Static_assert(ENTELEA_RECEIPT_STATE_RUNNING == 2, "RUNNING");
_Static_assert(ENTELEA_RECEIPT_STATE_SUCCEEDED == 3, "SUCCEEDED");
_Static_assert(ENTELEA_RECEIPT_STATE_FAILED == 4, "FAILED");
_Static_assert(ENTELEA_RECEIPT_STATE_CANCELLED == 5, "CANCELLED");

_Static_assert(ENTELEA_RECEIPT_EFFECT_NONE == 0, "NONE");
_Static_assert(ENTELEA_RECEIPT_EFFECT_CONFIRMED == 1, "CONFIRMED");
_Static_assert(ENTELEA_RECEIPT_EFFECT_UNKNOWN == 2, "UNKNOWN");

struct receipt_value_case {
	int64_t value;
	bool valid_state;
	bool valid_effect;
};

/*
 * 两列分别回答同一个原始整数能否用作状态、能否用作效果。
 * 例如 0 只能表示效果 NONE，3 只能表示状态 SUCCEEDED。
 */
static const struct receipt_value_case cases[] = {
	{ -1, false, false },
	{  0, false, true  },
	{  1, true,  true  },
	{  2, true,  true  },
	{  3, true,  false },
	{  4, true,  false },
	{  5, true,  false },
	{  6, false, false },

	/* 若先收窄为 8 位或 16 位，以下两个值分别会变成 1。 */
	{ 257, false, false },
	{ 65537, false, false },

	/* 截掉高 32 位后，这些值依次会变成 0、1、0、1。 */
	{ -INT64_C(4294967296), false, false },
	{ -INT64_C(4294967295), false, false },
	{  INT64_C(4294967296), false, false },
	{  INT64_C(4294967297), false, false },
	{ INT64_MIN, false, false },
	{ INT64_MAX, false, false },
};

int main(void)
{
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct receipt_value_case *test_case = &cases[i];
		bool state = entelea_receipt_state_is_valid(test_case->value);
		bool effect = entelea_receipt_effect_is_valid(test_case->value);

		if (state == test_case->valid_state &&
		    effect == test_case->valid_effect)
			continue;

		fprintf(stderr, "value %" PRId64 ": expected state=%d "
			"effect=%d, got state=%d effect=%d\n", test_case->value,
			test_case->valid_state, test_case->valid_effect,
			state, effect);
		return 1;
	}

	return 0;
}
