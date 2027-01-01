/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_request.h>

#include <inttypes.h>
#include <stdio.h>

/* 独立固定数值映射。两个名称互换数值时，仅测合法范围发现不了。 */
_Static_assert(ENTELEA_ACTION_APP_OPERATION == 1, "APP_OPERATION");
_Static_assert(ENTELEA_ACTION_PLATFORM_OPERATION == 2, "PLATFORM_OPERATION");
_Static_assert(ENTELEA_ACTION_SYSTEM_OPERATION == 3, "SYSTEM_OPERATION");

struct request_case {
	struct entelea_action_request input;
	entelea_result_t expected;
};

/*
 * 每个模板分别以两种幂等声明运行。未指定的 deadline 按 C 规则全零，
 * 表示本次请求未指定期限。合法入口用符号指定，避免误用旧类别编号。
 */
static const struct request_case cases[] = {
	{ { .request_id = 1, .target_kind = ENTELEA_ACTION_APP_OPERATION },
	  ENTELEA_OK },
	{ { .request_id = 1, .target_kind = ENTELEA_ACTION_PLATFORM_OPERATION,
	    .deadline = { 1, 0 } }, ENTELEA_OK },
	{ { .request_id = 1, .target_kind = ENTELEA_ACTION_SYSTEM_OPERATION,
	    .deadline = { 1, 7 } }, ENTELEA_OK },

	/* 只改变 ID 或时点。即使 ID 低 32 位全零，完整值也可能非零。 */
	{ { .request_id = UINT64_C(1) << 32,
	    .target_kind = ENTELEA_ACTION_APP_OPERATION }, ENTELEA_OK },
	{ { .request_id = 1, .target_kind = ENTELEA_ACTION_PLATFORM_OPERATION,
	    .deadline = { UINT32_MAX, UINT64_MAX } }, ENTELEA_OK },
	{ { .request_id = UINT64_MAX,
	    .target_kind = ENTELEA_ACTION_SYSTEM_OPERATION,
	    .deadline = { 1, 0 } }, ENTELEA_OK },

	/* 每次只破坏一个条件，确保拒绝原因不会被其他非法字段掩盖。 */
	{ { .request_id = 0, .target_kind = ENTELEA_ACTION_APP_OPERATION },
	  ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = ENTELEA_ACTION_APP_OPERATION,
	    .deadline = { 0, 1 } }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = ENTELEA_ACTION_APP_OPERATION,
	    .deadline = { 0, UINT64_C(1) << 32 } }, ENTELEA_E_INVALID },

	/* 零保留。旧类别 4～6 和先前提议的 7～9 都不是合法入口。 */
	{ { .request_id = 1, .target_kind = 0 }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = 4 }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = 5 }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = 6 }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = 7 }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = 8 }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = 9 }, ENTELEA_E_INVALID },

	/* 257 和 65537 截为 8 位或 16 位时可能冒充入口 1。 */
	{ { .request_id = 1, .target_kind = 257 }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = 65537 }, ENTELEA_E_INVALID },
	{ { .request_id = 1, .target_kind = UINT32_MAX }, ENTELEA_E_INVALID },
};

/* 按字段核对源级类型，避免依赖某个平台的结构体布局。 */
_Static_assert(_Generic(cases[0].input.request_id, uint64_t: 1, default: 0),
	       "request_id must be uint64_t");
_Static_assert(_Generic(cases[0].input.target_kind, uint32_t: 1, default: 0),
	       "target_kind must be uint32_t");
_Static_assert(_Generic(cases[0].input.deadline, entelea_instant_t: 1,
		       default: 0), "deadline must be entelea_instant_t");
_Static_assert(_Generic(cases[0].input.idempotent, bool: 1, default: 0),
	       "idempotent must be bool");

/* 结构体可能有填充字节。逐字段比较，避免把填充当成请求内容。 */
static bool same_request(const struct entelea_action_request *left,
			 const struct entelea_action_request *right)
{
	return left->request_id == right->request_id &&
	       left->target_kind == right->target_kind &&
	       left->deadline.clock_id == right->deadline.clock_id &&
	       left->deadline.ticks == right->deadline.ticks &&
	       left->idempotent == right->idempotent;
}

static bool check_case(size_t index, bool idempotent)
{
	const struct request_case *test_case = &cases[index];
	struct entelea_action_request original = test_case->input;
	struct entelea_action_request request;
	entelea_result_t actual;

	/* 只把副本交给校验函数，原值用于检查所有成功和失败路径。 */
	original.idempotent = idempotent;
	request = original;
	actual = entelea_action_request_validate(&request);
	if (!same_request(&request, &original)) {
		fprintf(stderr, "case %zu idempotent=%d: input changed\n",
			index, idempotent);
		return false;
	}
	if (actual != test_case->expected) {
		fprintf(stderr, "case %zu idempotent=%d: expected %" PRId32
			", got %" PRId32 "\n", index, idempotent,
			test_case->expected, actual);
		return false;
	}

	return true;
}

int main(void)
{
	size_t i;

	if (entelea_action_request_validate(NULL) != ENTELEA_E_INVALID) {
		fprintf(stderr, "NULL request must return ENTELEA_E_INVALID\n");
		return 1;
	}

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		if (!check_case(i, false) || !check_case(i, true))
			return 1;
	}

	return 0;
}
