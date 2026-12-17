/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_request.h>

#include <inttypes.h>
#include <stdio.h>

/* 独立固定 V1 映射。两个名称互换数值时，仅测合法范围发现不了。 */
_Static_assert(ENTELEA_ACTION_OBSERVE == 1, "OBSERVE");
_Static_assert(ENTELEA_ACTION_WORKSPACE == 2, "WORKSPACE");
_Static_assert(ENTELEA_ACTION_MANAGED_SYSTEM == 3, "MANAGED_SYSTEM");
_Static_assert(ENTELEA_ACTION_DEVICE_IO == 4, "DEVICE_IO");
_Static_assert(ENTELEA_ACTION_PHYSICAL_PROCESS == 5, "PHYSICAL_PROCESS");
_Static_assert(ENTELEA_ACTION_REPLICATION == 6, "REPLICATION");

struct request_case {
	struct entelea_action_request_v1 input;
	entelea_result_t expected;
};

static const struct request_case cases[] = {
	/*
	 * 每对合法请求只改变幂等声明，验证类别不会限制该声明的取值。
	 * { 请求 ID, 类别, { 时钟 ID, 刻度 }, 幂等声明 }, 预期校验结果
	 */
	{ { 1, 1, { 0, 0 }, false }, ENTELEA_OK },
	{ { 1, 1, { 0, 0 }, true }, ENTELEA_OK },
	{ { 1, 2, { 1, 0 }, false }, ENTELEA_OK },
	{ { 1, 2, { 1, 0 }, true }, ENTELEA_OK },
	{ { 1, 3, { 1, 7 }, false }, ENTELEA_OK },
	{ { 1, 3, { 1, 7 }, true }, ENTELEA_OK },
	{ { UINT64_C(1) << 32, 4, { 0, 0 }, false }, ENTELEA_OK },
	{ { UINT64_C(1) << 32, 4, { 0, 0 }, true }, ENTELEA_OK },
	{ { 1, 5, { UINT32_MAX, UINT64_MAX }, false }, ENTELEA_OK },
	{ { 1, 5, { UINT32_MAX, UINT64_MAX }, true }, ENTELEA_OK },
	{ { UINT64_MAX, 6, { 1, 0 }, false }, ENTELEA_OK },
	{ { UINT64_MAX, 6, { 1, 0 }, true }, ENTELEA_OK },

	/* 每次只破坏一个条件。截成 8 位或 16 位可能让未知类别变成 1。 */
	{ { 0, 1, { 0, 0 }, false }, ENTELEA_E_INVALID },
	{ { 1, 0, { 0, 0 }, false }, ENTELEA_E_INVALID },
	{ { 1, 7, { 0, 0 }, false }, ENTELEA_E_INVALID },
	{ { 1, 257, { 0, 0 }, true }, ENTELEA_E_INVALID },
	{ { 1, 65537, { 0, 0 }, true }, ENTELEA_E_INVALID },
	{ { 1, UINT32_MAX, { 0, 0 }, true }, ENTELEA_E_INVALID },
	{ { 1, 1, { 0, 1 }, false }, ENTELEA_E_INVALID },
	{ { 1, 1, { 0, UINT64_C(1) << 32 }, true }, ENTELEA_E_INVALID },
};

/* 按字段核对源级类型，避免依赖某个平台的结构体布局。 */
_Static_assert(_Generic(cases[0].input.request_id, uint64_t: 1, default: 0),
	       "request_id must be uint64_t");
_Static_assert(_Generic(cases[0].input.level, uint32_t: 1, default: 0),
	       "level must be uint32_t");
_Static_assert(_Generic(cases[0].input.deadline, entelea_instant_t: 1,
		       default: 0), "deadline must be entelea_instant_t");
_Static_assert(_Generic(cases[0].input.idempotent, bool: 1, default: 0),
	       "idempotent must be bool");

/* 结构体可能有填充字节。逐字段比较，避免把填充当成请求内容。 */
static bool same_request(const struct entelea_action_request_v1 *a,
			 const struct entelea_action_request_v1 *b)
{
	return a->request_id == b->request_id && a->level == b->level &&
	       a->deadline.clock_id == b->deadline.clock_id &&
	       a->deadline.ticks == b->deadline.ticks &&
	       a->idempotent == b->idempotent;
}

int main(void)
{
	size_t i;

	if (entelea_action_request_validate(NULL) != ENTELEA_E_INVALID) {
		fprintf(stderr, "NULL request must return ENTELEA_E_INVALID\n");
		return 1;
	}

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct request_case *c = &cases[i];
		struct entelea_action_request_v1 request = c->input;
		entelea_result_t actual;

		/* 传入独立副本，成功和失败路径都必须保留原字段。 */
		actual = entelea_action_request_validate(&request);
		if (!same_request(&request, &c->input)) {
			fprintf(stderr, "case %zu: input changed\n", i);
			return 1;
		}
		if (actual != c->expected) {
			fprintf(stderr, "case %zu: expected %" PRId32
				", got %" PRId32 "\n", i, c->expected, actual);
			return 1;
		}
	}

	return 0;
}
