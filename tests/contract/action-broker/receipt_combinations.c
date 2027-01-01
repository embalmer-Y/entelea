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

struct receipt_case {
	struct entelea_action_receipt input;
	entelea_result_t expected;
};

/*
 * 已解码字段按 request_id、state、result、effect、source_id 排列。
 * 两个 ID 分别检查非零。它们属于不同的编号空间，数值可以相同。
 * 仅高位非零的 ID 和最大编号也合法。来源是否已登记由宿主另查。
 */
static const struct receipt_case receipts[] = {
	{ { 0, 1, ENTELEA_PENDING, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 1, ENTELEA_PENDING, 0, 0 }, ENTELEA_E_INVALID },
	{ { 1, 1, ENTELEA_PENDING, 0, 1 }, ENTELEA_OK },
	{ { UINT64_C(1) << 32, 3, ENTELEA_OK, 1, UINT64_MAX }, ENTELEA_OK },
	{ { UINT64_MAX, 4, ENTELEA_E_IO, 2, UINT64_C(1) << 32 }, ENTELEA_OK },

	/* 每次只改变一个字段。257 和 65537 被收窄后可能冒充 1。 */
	{ { 41, 0, ENTELEA_PENDING, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 6, ENTELEA_PENDING, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 257, ENTELEA_PENDING, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 65537, ENTELEA_PENDING, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, UINT32_MAX, ENTELEA_PENDING, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 4, -17, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 4, 2, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 3, INT32_MIN, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 4, INT32_MAX, 0, 7 }, ENTELEA_E_INVALID },
	{ { 41, 3, ENTELEA_OK, 3, 7 }, ENTELEA_E_INVALID },
	{ { 41, 3, ENTELEA_OK, 257, 7 }, ENTELEA_E_INVALID },
	{ { 41, 3, ENTELEA_OK, 65537, 7 }, ENTELEA_E_INVALID },
	{ { 41, 3, ENTELEA_OK, UINT32_MAX, 7 }, ENTELEA_E_INVALID },
};

/* 只固定五个字段的类型，结构体的填充与总大小由编译器决定。 */
_Static_assert(_Generic(receipts[0].input.request_id, uint64_t: 1, default: 0),
	       "request_id must be uint64_t");
_Static_assert(_Generic(receipts[0].input.state, uint32_t: 1, default: 0),
	       "state must be uint32_t");
_Static_assert(_Generic(receipts[0].input.result, entelea_result_t: 1,
		       default: 0), "result must be entelea_result_t");
_Static_assert(_Generic(receipts[0].input.effect, uint32_t: 1, default: 0),
	       "effect must be uint32_t");
_Static_assert(_Generic(receipts[0].input.source_id, uint64_t: 1, default: 0),
	       "source_id must be uint64_t");

/* 既要在运行时检查输入不变，也要防止接口丢失 const 约束。 */
_Static_assert(
	_Generic(&entelea_action_receipt_validate,
		 entelea_result_t (*)(const struct entelea_action_receipt *): 1,
		 default: 0), "receipt validator signature");

_Static_assert(
	_Generic(&entelea_action_receipt_check_update,
		 entelea_result_t (*)(const struct entelea_action_receipt *,
				      const struct entelea_action_receipt *,
				      bool *): 1,
		 default: 0), "receipt update checker signature");

/* 只有原回执和重放标志可写，候选回执仍由调用方只读提供。 */
_Static_assert(
	_Generic(&entelea_action_receipt_apply_update,
		 entelea_result_t (*)(struct entelea_action_receipt *,
				      const struct entelea_action_receipt *,
				      bool *): 1,
		 default: 0), "receipt update signature");

/* 只比较有定义的字段，结构体内的填充字节不属于回执内容。 */
static bool same_receipt(const struct entelea_action_receipt *left,
			 const struct entelea_action_receipt *right)
{
	return left->request_id == right->request_id &&
	       left->state == right->state &&
	       left->result == right->result && left->effect == right->effect &&
	       left->source_id == right->source_id;
}

static bool check_receipt(struct entelea_action_receipt original,
			  entelea_result_t expected)
{
	struct entelea_action_receipt receipt = original;
	entelea_result_t actual;
	bool changed;

	/* 逐字段比较副本与原值，确保成功和失败都没有改动输入。 */
	actual = entelea_action_receipt_validate(&receipt);
	changed = !same_receipt(&receipt, &original);
	if (!changed && actual == expected)
		return true;

	fprintf(stderr, "request=%" PRIu64 " state=%" PRIu32 " result=%" PRId32
		" effect=%" PRIu32 " source=%" PRIu64 " expected=%" PRId32
		" got=%" PRId32 " input_changed=%d\n", original.request_id,
		original.state, original.result, original.effect,
		original.source_id, expected, actual, changed);
	return false;
}

static bool check_transition(int64_t from, int64_t to, int64_t result,
			     int64_t effect, bool expected)
{
	bool actual;

	actual = entelea_receipt_transition_is_valid(from, to, result, effect);
	if (actual == expected)
		return true;

	fprintf(stderr, "from=%" PRId64 " to=%" PRId64 " result=%" PRId64
		" effect=%" PRId64 " expected=%d got=%d\n",
		from, to, result, effect, expected, actual);
	return false;
}

/*
 * 从 Broker LLD §6 的迁移图反向查表。对每个合法目标组合，最多只有
 * 一个前态能直接到达它。0 表示没有前态，1 为 ACCEPTED，2 为 RUNNING。
 * 例如 CANCELLED 的前态随效果变化，不能只看目标状态。
 */
static const int64_t predecessor[6][3] = {
	/*       NONE  CONFIRMED  UNKNOWN */
	[1] = {    0,         0,       0 }, /* ACCEPTED */
	[2] = {    1,         0,       0 }, /* RUNNING */
	[3] = {    2,         2,       0 }, /* SUCCEEDED */
	[4] = {    2,         0,       2 }, /* FAILED */
	[5] = {    1,         0,       2 }, /* CANCELLED */
};

struct invalid_transition {
	int64_t from;
	int64_t to;
	int64_t result;
	int64_t effect;
};

/* 每次只破坏一个字段。宽整数被截为低 32 位后会冒充合法迁移。 */
static const struct invalid_transition invalid_transitions[] = {
	{ 0, 2, ENTELEA_PENDING, 0 },
	{ 6, 2, ENTELEA_PENDING, 0 },
	{ INT64_C(4294967297), 2, ENTELEA_PENDING, 0 },
	{ 1, 0, ENTELEA_PENDING, 0 },
	{ 1, 6, ENTELEA_PENDING, 0 },
	{ 1, INT64_C(4294967298), ENTELEA_PENDING, 0 },
	{ 2, 4, -17, 0 },
	{ 2, 4, 2, 0 },
	{ 2, 3, INT64_C(4294967296), 1 },
	{ 1, 5, ENTELEA_E_CANCELLED, -1 },
	{ 2, 5, ENTELEA_E_CANCELLED, 3 },
	{ 2, 5, ENTELEA_E_CANCELLED, -INT64_C(4294967294) },
};

/*
 * 在副本上执行写入，保留原样本作为比较依据。每次都从相同的前态开始，
 * 避免上一轮成功迁移使下一轮只测到重放。空指针和同一对象也要原样模拟。
 */
static bool check_apply_update(const struct entelea_action_receipt *from,
			       const struct entelea_action_receipt *to,
			       entelea_result_t expected, bool replay)
{
	const struct entelea_action_receipt *after = from;
	struct entelea_action_receipt current = { 0 }, copy = { 0 };
	const struct entelea_action_receipt *candidate = to ? &copy : NULL;
	int seed;

	if (to)
		copy = *to;
	if (from && from == to)
		candidate = &current;
	if (expected == ENTELEA_OK && !replay)
		after = to;

	for (seed = 0; seed <= 1; seed++) {
		bool flag = seed != 0;
		bool wanted = expected == ENTELEA_OK ? replay : flag;
		bool wrong_current, changed_candidate;
		entelea_result_t actual;

		if (from)
			current = *from;
		actual = entelea_action_receipt_apply_update(
			from ? &current : NULL, candidate, &flag);
		wrong_current = from && !same_receipt(&current, after);
		changed_candidate = to && !same_receipt(candidate, to);
		if (actual != expected || flag != wanted ||
		    wrong_current || changed_candidate) {
			fprintf(stderr, "apply: expected=%" PRId32 " flag=%d "
				"got=%" PRId32 " flag=%d seed=%d "
				"wrong_current=%d changed_candidate=%d\n",
				expected, wanted, actual, flag, seed,
				wrong_current, changed_candidate);
			return false;
		}

		/* 合法迁移后再次提交同一候选，标志应从 false 变为 true。 */
		if (expected != ENTELEA_OK || replay)
			continue;
		actual = entelea_action_receipt_apply_update(
			&current, candidate, &flag);
		if (actual != ENTELEA_OK || !flag ||
		    !same_receipt(&current, to) ||
		    !same_receipt(candidate, to)) {
			fprintf(stderr, "replay after transition failed\n");
			return false;
		}
	}
	return true;
}

/*
 * 快照保留调用前的字段值。直接传入原指针，也覆盖两个参数指向同一对象。
 * 每次从两种输出初值开始，既能发现成功漏写，也能发现失败时覆盖旧值。
 */
static bool check_update(const struct entelea_action_receipt *from,
			 const struct entelea_action_receipt *to,
			 entelea_result_t expected, bool replay)
{
	struct entelea_action_receipt saved_from = { 0 }, saved_to = { 0 };
	int seed;

	if (from)
		saved_from = *from;
	if (to)
		saved_to = *to;

	for (seed = 0; seed <= 1; seed++) {
		bool flag = seed != 0;
		bool wanted = expected == ENTELEA_OK ? replay : flag;
		entelea_result_t actual;
		bool changed;

		actual = entelea_action_receipt_check_update(from, to, &flag);
		changed = (from && !same_receipt(from, &saved_from)) ||
			  (to && !same_receipt(to, &saved_to));
		if (actual == expected && flag == wanted && !changed)
			continue;

		fprintf(stderr, "update: expected=%" PRId32 " flag=%d got=%"
			PRId32 " flag=%d seed=%d input_changed=%d\n",
			expected, wanted, actual, flag, seed, changed);
		return false;
	}
	/* 两个接口共用合同表，不用只读检查的实测结果作为写入预期。 */
	return check_apply_update(from, to, expected, replay);
}

static bool check_update_matrix(void)
{
	struct entelea_action_receipt samples[32];
	const size_t count = sizeof(samples) / sizeof(samples[0]);
	size_t i, j, used = 0;
	uint32_t effect;

	/* 从独立的合同表展开 32 份合法回执，避免用被测函数筛选样本。 */
	for (i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
		for (effect = 0; effect <= 2; effect++) {
			if (!allowed[i].effects[effect])
				continue;
			if (used == count)
				return false;
			samples[used++] = (struct entelea_action_receipt) {
				.request_id = 41,
				.state = (uint32_t)allowed[i].state,
				.result = (entelea_result_t)allowed[i].result,
				.effect = effect,
				.source_id = 7,
			};
		}
	}
	if (used != count)
		return false;

	for (i = 0; i < count; i++) {
		for (j = 0; j < count; j++) {
			struct entelea_action_receipt to = samples[j];
			uint32_t from = samples[i].state;
			entelea_result_t expected;

			/* 对角线是重放。其余按前态表和状态分组判定。 */
			if (i == j || predecessor[to.state][to.effect] == from)
				expected = ENTELEA_OK;
			else if (from == to.state)
				expected = ENTELEA_E_CONFLICT;
			else
				expected = ENTELEA_E_STATE;

			if (!check_update(&samples[i], &to, expected, i == j))
				goto failed;

			/* 只改来源最高位，连合法迁移和重放也必须拒绝。 */
			to.source_id |= UINT64_C(1) << 63;
			if (!check_update(&samples[i], &to,
					  ENTELEA_E_CONFLICT, false))
				goto failed;
		}
	}
	return true;

failed:
	fprintf(stderr, "update sample %zu -> %zu\n", i, j);
	return false;
}

static bool check_update_inputs(void)
{
	const struct entelea_action_receipt start = {
		41, 1, ENTELEA_PENDING, 0, 7
	};
	const struct entelea_action_receipt running = {
		41, 2, ENTELEA_PENDING, 0, 7
	};
	struct entelea_action_receipt current = start;
	struct entelea_action_receipt candidate = current;
	size_t i;

	if (entelea_action_receipt_check_update(&current, &candidate, NULL) !=
	    ENTELEA_E_INVALID || !same_receipt(&current, &start) ||
	    !same_receipt(&candidate, &start))
		return false;
	/* 选用合法迁移，确保不会先写入 RUNNING 再发现输出指针为空。 */
	candidate = running;
	if (entelea_action_receipt_apply_update(&current, &candidate, NULL) !=
	    ENTELEA_E_INVALID || !same_receipt(&current, &start) ||
	    !same_receipt(&candidate, &running))
		return false;
	candidate = start;
	if (!check_update(NULL, &current, ENTELEA_E_INVALID, false) ||
	    !check_update(&current, NULL, ENTELEA_E_INVALID, false))
		return false;

	/* LLD §12.2 的请求 41 归 7 号 Broker，8 号原样重报仍冲突。 */
	candidate.source_id = 8;
	if (!check_update(&current, &candidate, ENTELEA_E_CONFLICT, false))
		return false;

	/* 两个操作数都有可能不合法。字段错误须优先于来源冲突。 */
	candidate.result = ENTELEA_OK; /* ACCEPTED 只能搭配 PENDING。 */
	if (!check_update(&current, &candidate, ENTELEA_E_INVALID, false) ||
	    !check_update(&candidate, &current, ENTELEA_E_INVALID, false))
		return false;

	candidate = current;
	candidate.request_id = 42;
	if (!check_update(&current, &candidate, ENTELEA_E_INVALID, false))
		return false;

	/* 请求号只差最高位。即使来源也改变，请求号不匹配仍优先。 */
	candidate.request_id = current.request_id | (UINT64_C(1) << 63);
	if (!check_update(&current, &candidate, ENTELEA_E_INVALID, false))
		return false;
	candidate.source_id = UINT64_MAX;
	if (!check_update(&current, &candidate, ENTELEA_E_INVALID, false) ||
	    !check_update(&candidate, &candidate, ENTELEA_OK, true))
		return false;

	/* 非法回执放在任意一边均应先报参数错误，不能归为来源冲突。 */
	for (i = 0; i < sizeof(receipts) / sizeof(receipts[0]); i++) {
		const struct entelea_action_receipt *result_receipt =
			&receipts[i].input;

		if (receipts[i].expected == ENTELEA_OK)
			continue;
		if (!check_update(result_receipt, &current,
				  ENTELEA_E_INVALID, false) ||
		    !check_update(&current, result_receipt,
				  ENTELEA_E_INVALID, false))
			return false;
	}
	return true;
}

/* 先查找状态和结果码，再逐个检查全部三种效果，包括不允许的效果。 */
static bool check_pair(uint32_t state, entelea_result_t result)
{
	struct entelea_action_receipt receipt = {
		.request_id = 41,
		.state = state,
		.result = result,
		.source_id = 7,
	};
	const bool *effects = NULL;
	uint32_t effect;
	size_t i;

	for (i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
		if (allowed[i].state == state && allowed[i].result == result) {
			effects = allowed[i].effects;
			break;
		}
	}

	for (effect = 0; effect <= 2; effect++) {
		bool valid = effects && effects[effect];
		entelea_result_t expected;
		int64_t from, expected_from;

		if (!check_combination(state, result, effect, valid))
			return false;

		/* 各接口都用表中的期望值，不能用一个函数校验另一个。 */
		receipt.effect = effect;
		expected = valid ? ENTELEA_OK : ENTELEA_E_INVALID;
		if (!check_receipt(receipt, expected))
			return false;

		/* 两份内容相同的非法回执也不能被认作重放。 */
		if (!valid && !check_update(&receipt, &receipt,
					    ENTELEA_E_INVALID, false))
			return false;

		/* 非法目标没有前态。对每个目标测试全部五个前态。 */
		expected_from = valid ? predecessor[state][effect] : 0;
		for (from = 1; from <= 5; from++) {
			if (!check_transition(from, state, result, effect,
					      from == expected_from))
				return false;
		}
	}

	return true;
}

int main(void)
{
	uint32_t state;
	entelea_result_t result;
	size_t i;

	if (entelea_action_receipt_validate(NULL) != ENTELEA_E_INVALID) {
		fprintf(stderr, "NULL receipt must return ENTELEA_E_INVALID\n");
		return 1;
	}
	for (i = 0; i < sizeof(receipts) / sizeof(receipts[0]); i++) {
		if (!check_receipt(receipts[i].input, receipts[i].expected))
			return 1;
	}

	/* 5 × 18 × 3 种组合逐格比较，防止误收和误拒在总数上相互抵消。 */
	for (state = 1; state <= 5; state++) {
		for (result = -16; result <= 1; result++) {
			if (!check_pair(state, result))
				return 1;
		}
	}

	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		const struct invalid_case *test_case = &invalid[i];

		if (!check_combination(test_case->state, test_case->result,
				       test_case->effect, false))
			return 1;
	}

	for (i = 0; i < sizeof(invalid_transitions) /
			sizeof(invalid_transitions[0]); i++) {
		const struct invalid_transition *test_case =
			&invalid_transitions[i];

		if (!check_transition(test_case->from, test_case->to,
				      test_case->result, test_case->effect,
				      false))
			return 1;
	}

	if (!check_update_inputs() || !check_update_matrix()) {
		fprintf(stderr, "receipt update check failed\n");
		return 1;
	}

	return 0;
}
