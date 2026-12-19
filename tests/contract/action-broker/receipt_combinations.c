/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_receipt.h>
#include <entelea/result.h>

#include <inttypes.h>
#include <stdio.h>

struct allowed_pair {
	int64_t state;
	int64_t result;
	bool effects[3];
};

/*
 * 按 Broker LLD §4 独立列出允许的状态和结果码，未列出的配对全部拒绝。
 * 三列依次为 NONE、CONFIRMED、UNKNOWN。状态和效果用合同中的原始编号，
 * 便于逐格核对。尤其是 FAILED，直接列出允许的 13 项，避免照抄排除条件。
 */
static const struct allowed_pair allowed[] = {
	{ 1, ENTELEA_PENDING,       { true, false, false } }, /* ACCEPTED */
	{ 2, ENTELEA_PENDING,       { true, false, false } }, /* RUNNING */
	{ 3, ENTELEA_OK,            { true, true,  false } }, /* SUCCEEDED */

	{ 4, ENTELEA_E_INVALID,     { true, false, true } },
	{ 4, ENTELEA_E_RANGE,       { true, false, true } },
	{ 4, ENTELEA_E_PERM,        { true, false, true } },
	{ 4, ENTELEA_E_BUSY,        { true, false, true } },
	{ 4, ENTELEA_E_NOMEM,       { true, false, true } },
	{ 4, ENTELEA_E_IO,          { true, false, true } },
	{ 4, ENTELEA_E_TIMEOUT,     { true, false, true } },
	{ 4, ENTELEA_E_NOT_SENT,    { true, false, true } },
	{ 4, ENTELEA_E_UNSUPPORTED, { true, false, true } },
	{ 4, ENTELEA_E_UNAVAILABLE, { true, false, true } },
	{ 4, ENTELEA_E_STALE,       { true, false, true } },
	{ 4, ENTELEA_E_CORRUPT,     { true, false, true } },
	{ 4, ENTELEA_E_INVALID_SIG, { true, false, true } },

	{ 5, ENTELEA_E_CANCELLED,   { true, false, true } }, /* CANCELLED */
};

struct invalid_case {
	int64_t state;
	int64_t result;
	int64_t effect;
};

/* 只让一个字段越界。宽整数的低 32 位会使对应组合重新合法。 */
static const struct invalid_case invalid[] = {
	{ 0, ENTELEA_PENDING, 0 },
	{ 6, ENTELEA_PENDING, 0 },
	{ INT64_C(4294967297), ENTELEA_PENDING, 0 },

	{ 4, -17, 0 },
	{ 4, 2, 0 },
	{ 3, INT64_C(4294967296), 1 },
	{ 4, -INT64_C(4294967304), 2 }, /* 截断后为 ENTELEA_E_IO */

	{ 3, ENTELEA_OK, -1 },
	{ 3, ENTELEA_OK, 3 },
	{ 3, ENTELEA_OK, INT64_C(4294967297) },
};

static bool check_combination(int64_t state, int64_t result, int64_t effect,
			      bool expected)
{
	bool actual;

	actual = entelea_receipt_combination_is_valid(state, result, effect);
	if (actual == expected)
		return true;

	fprintf(stderr, "state=%" PRId64 " result=%" PRId64 " effect=%" PRId64
		" expected=%d got=%d\n", state, result, effect,
		expected, actual);
	return false;
}

/* 先查找状态和结果码，再逐个检查全部三种效果，包括不允许的效果。 */
static bool check_pair(int64_t state, int64_t result)
{
	const bool *effects = NULL;
	int64_t effect;
	size_t i;

	for (i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
		if (allowed[i].state == state && allowed[i].result == result) {
			effects = allowed[i].effects;
			break;
		}
	}

	for (effect = 0; effect <= 2; effect++) {
		bool expected = effects && effects[effect];

		if (!check_combination(state, result, effect, expected))
			return false;
	}

	return true;
}

int main(void)
{
	int64_t state, result;
	size_t i;

	/* 5 × 18 × 3 种组合逐格比较，防止误收和误拒在总数上相互抵消。 */
	for (state = 1; state <= 5; state++) {
		for (result = -16; result <= 1; result++) {
			if (!check_pair(state, result))
				return 1;
		}
	}

	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		const struct invalid_case *c = &invalid[i];

		if (!check_combination(c->state, c->result, c->effect, false))
			return 1;
	}

	return 0;
}
