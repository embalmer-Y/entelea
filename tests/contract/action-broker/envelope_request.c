/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_envelope.h>

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

_Static_assert(
	_Generic(&entelea_action_envelope_read_request,
		 entelea_result_t (*)(const struct entelea_action_field *,
				      size_t,
				      struct entelea_action_request *): 1,
		 default: 0), "envelope request reader signature");

/* 各层多留一格，专门插入重复字段，不能用覆盖原值来模拟重复。 */
struct sample {
	size_t count;
	struct entelea_action_field outer[3];
	struct entelea_action_field request[5];
	struct entelea_action_field deadline[3];
};

/* 按 Broker LLD §4.2.1 的请求 41 独立填写编号。子列表指向本样本。 */
static void init_sample(struct sample *s)
{
	*s = (struct sample) {
		.count = 2,
		.outer = {
			{ 1, ENTELEA_ACTION_FIELD_UINT, .value = 1 },
			{ 2, ENTELEA_ACTION_FIELD_OBJECT,
			  .object = { s->request, 4 } },
		},
		.request = {
			{ 1, ENTELEA_ACTION_FIELD_UINT, .value = 41 },
			{ 3, ENTELEA_ACTION_FIELD_UINT, .value = 1 },
			{ 4, ENTELEA_ACTION_FIELD_OBJECT,
			  .object = { s->deadline, 2 } },
			{ 5, ENTELEA_ACTION_FIELD_BOOL, .value = 0 },
		},
		.deadline = {
			{ 1, ENTELEA_ACTION_FIELD_UINT, .value = 0 },
			{ 2, ENTELEA_ACTION_FIELD_UINT, .value = 0 },
		},
	};
}

static bool check(const struct sample *s, entelea_result_t code,
		  const struct entelea_action_request *expected)
{
	/* 所有失败路径均须保留原输出，包括最后一个字段才出错的情况。 */
	const struct entelea_action_request before = { 99, 3, { 8, 9 }, true };
	struct entelea_action_request out = before;
	unsigned char saved[sizeof(*s)];
	entelea_result_t actual;

	/* 仅对同一块输入存储做前后快照，覆盖两层子列表。输出按字段比。 */
	memcpy(saved, s, sizeof(saved));
	actual = entelea_action_envelope_read_request(s->outer, s->count, &out);
	if (code != ENTELEA_OK)
		expected = &before;

	if (actual == code && !memcmp(saved, s, sizeof(saved)) &&
	    out.request_id == expected->request_id &&
	    out.target_kind == expected->target_kind &&
	    out.deadline.clock_id == expected->deadline.clock_id &&
	    out.deadline.ticks == expected->deadline.ticks &&
	    out.idempotent == expected->idempotent)
		return true;

	fprintf(stderr, "envelope: count=%zu expected=%" PRId32 " got=%"
		PRId32 " input_changed=%d request=%" PRIu64 " target=%"
		PRIu32 " clock=%" PRIu32 " ticks=%" PRIu64 " idempotent=%d\n",
		s->count, code, actual, memcmp(saved, s, sizeof(saved)) != 0,
		out.request_id, out.target_kind, out.deadline.clock_id,
		out.deadline.ticks, out.idempotent);
	return false;
}

static void swap_fields(struct entelea_action_field *a,
			struct entelea_action_field *b)
{
	struct entelea_action_field tmp = *a;

	*a = *b;
	*b = tmp;
}

static bool check_valid(void)
{
	const struct entelea_action_request app = { 41, 1, { 0, 0 }, false };
	const struct entelea_action_request platform = {
		41, 2, { 7, 0 }, true
	};
	const struct entelea_action_request limits = {
		UINT64_MAX, 3, { UINT32_MAX, UINT64_MAX }, false
	};
	struct sample s;

	init_sample(&s);
	if (!check(&s, ENTELEA_OK, &app))
		return false;

	/* 有时钟域的零刻度必须保留，不能解释成未指定截止时间。 */
	s.request[1].value = 2;
	s.deadline[0].value = 7;
	s.request[3].value = 1;
	if (!check(&s, ENTELEA_OK, &platform))
		return false;

	/* 三层都换序，版本在请求之后。编号和完整位宽决定结果。 */
	init_sample(&s);
	s.request[0].value = UINT64_MAX;
	s.request[1].value = 3;
	s.deadline[0].value = UINT32_MAX;
	s.deadline[1].value = UINT64_MAX;
	swap_fields(&s.outer[0], &s.outer[1]);
	swap_fields(&s.request[0], &s.request[3]);
	swap_fields(&s.deadline[0], &s.deadline[1]);
	return check(&s, ENTELEA_OK, &limits);
}

/* 每次只破坏一个条件。替换编号和类型时保持总数不变。 */
static bool check_list(struct sample *s, struct entelea_action_field *list,
		       size_t *count)
{
	size_t i, n;

	/* 三层复用相同的检查，count 指向所选层的长度。 */
	init_sample(s);
	n = *count;
	for (i = 0; i < n; i++) {
		init_sample(s);
		list[i] = list[n - 1];
		*count = n - 1;
		if (!check(s, ENTELEA_E_INVALID, NULL))
			return false;

		init_sample(s);
		list[n] = list[i];
		*count = n + 1;
		if (!check(s, ENTELEA_E_INVALID, NULL))
			return false;

		init_sample(s);
		list[i].number |= UINT64_C(1) << 32;
		if (!check(s, ENTELEA_E_INVALID, NULL))
			return false;

		/* 整数 1 和布尔真在内存中数值相同，类型不能互换。 */
		init_sample(s);
		if (list[i].type == ENTELEA_ACTION_FIELD_BOOL)
			list[i].type = ENTELEA_ACTION_FIELD_UINT;
		else
			list[i].type = ENTELEA_ACTION_FIELD_BOOL;
		list[i].value = 1;
		if (!check(s, ENTELEA_E_INVALID, NULL))
			return false;
	}

	/* 保留所有必需字段再追加未知项，单独验证每一层的数量限制。 */
	init_sample(s);
	list[n] = list[0];
	list[n].number = 6;
	*count = n + 1;
	return check(s, ENTELEA_E_INVALID, NULL);
}

static bool check_membership(void)
{
	struct sample s;

	return check_list(&s, s.outer, &s.count) &&
	       check_list(&s, s.request, &s.outer[1].object.count) &&
	       check_list(&s, s.deadline, &s.request[2].object.count);
}

static bool check_versions(void)
{
	struct sample s;

	init_sample(&s);
	s.outer[0].value = 0;
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	s.outer[0].value = 2;
	if (!check(&s, ENTELEA_E_UNSUPPORTED, NULL))
		return false;

	/* 先查版本，不能把高位丢掉后按格式 1 读取损坏的请求。 */
	s.outer[0].value = UINT64_C(4294967297);
	s.outer[1].object.fields = NULL;
	swap_fields(&s.outer[0], &s.outer[1]);
	if (!check(&s, ENTELEA_E_UNSUPPORTED, NULL))
		return false;

	/* 版本重复时连版本号本身都不可信，优先报非法输入。 */
	s.outer[2] = s.outer[1];
	s.count = 3;
	return check(&s, ENTELEA_E_INVALID, NULL);
}

static bool check_request_fields(void)
{
	/*
	 * 保留号 2 和没有合法编号的名称（旧 level 或内嵌版本，用 0 表示）。
	 * 原请求的合法入口仍在，不能忽略多余项。
	 */
	const uint64_t extra[] = { 2, 0 };
	struct sample s;
	size_t i;

	init_sample(&s);
	s.outer[1].object.count = 5;
	s.request[4] = s.request[1];
	for (i = 0; i < sizeof(extra) / sizeof(extra[0]); i++) {
		s.request[4].number = extra[i];
		if (!check(&s, ENTELEA_E_INVALID, NULL))
			return false;
	}

	init_sample(&s);
	s.request[0].value = 0;
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&s);
	/* 4 在 32 位范围内，但不属于任何一个执行入口。 */
	s.request[1].value = 4;
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	s.request[1].value = UINT64_C(4294967297);
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&s);
	/* 布尔类型的非法值和类型本身错误分别测试。 */
	s.request[3].value = 2;
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	s.request[3].type = ENTELEA_ACTION_FIELD_UINT;
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&s);
	s.deadline[1].value = 1;
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	s.deadline[0].value = UINT64_C(4294967297);
	return check(&s, ENTELEA_E_INVALID, NULL);
}

static bool check_pointers(void)
{
	struct entelea_action_request out = { 41, 2, { 7, 8 }, true };
	struct sample s;

	init_sample(&s);
	if (entelea_action_envelope_read_request(s.outer, 2, NULL) !=
	    ENTELEA_E_INVALID ||
	    entelea_action_envelope_read_request(NULL, 2, &out) !=
	    ENTELEA_E_INVALID || out.request_id != 41 || out.target_kind != 2 ||
	    out.deadline.clock_id != 7 || out.deadline.ticks != 8 ||
	    !out.idempotent)
		return false;

	s.count = SIZE_MAX;
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&s);
	s.outer[1].object.fields = NULL;
	if (!check(&s, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&s);
	s.request[2].object.fields = NULL;
	return check(&s, ENTELEA_E_INVALID, NULL);
}

int main(void)
{
	if (!check_valid() || !check_membership() || !check_versions() ||
	    !check_request_fields() || !check_pointers())
		return 1;
	return 0;
}
