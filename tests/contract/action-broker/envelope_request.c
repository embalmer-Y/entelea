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
static void init_sample(struct sample *sample)
{
	*sample = (struct sample) {
		.count = 2,
		.outer = {
			{ 1, ENTELEA_ACTION_FIELD_UINT, .value = 1 },
			{ 2, ENTELEA_ACTION_FIELD_OBJECT,
			  .object = { sample->request, 4 } },
		},
		.request = {
			{ 1, ENTELEA_ACTION_FIELD_UINT, .value = 41 },
			{ 3, ENTELEA_ACTION_FIELD_UINT, .value = 1 },
			{ 4, ENTELEA_ACTION_FIELD_OBJECT,
			  .object = { sample->deadline, 2 } },
			{ 5, ENTELEA_ACTION_FIELD_BOOL, .value = 0 },
		},
		.deadline = {
			{ 1, ENTELEA_ACTION_FIELD_UINT, .value = 0 },
			{ 2, ENTELEA_ACTION_FIELD_UINT, .value = 0 },
		},
	};
}

static bool check(const struct sample *sample, entelea_result_t code,
		  const struct entelea_action_request *expected)
{
	/* 所有失败路径均须保留原输出，包括最后一个字段才出错的情况。 */
	const struct entelea_action_request before = { 99, 3, { 8, 9 }, true };
	struct entelea_action_request out = before;
	unsigned char saved[sizeof(*sample)];
	entelea_result_t actual;

	/* 仅对同一块输入存储做前后快照，覆盖两层子列表。输出按字段比。 */
	memcpy(saved, sample, sizeof(saved));
	actual = entelea_action_envelope_read_request(sample->outer,
						      sample->count, &out);
	if (code != ENTELEA_OK)
		expected = &before;

	if (actual == code && !memcmp(saved, sample, sizeof(saved)) &&
	    out.request_id == expected->request_id &&
	    out.target_kind == expected->target_kind &&
	    out.deadline.clock_id == expected->deadline.clock_id &&
	    out.deadline.ticks == expected->deadline.ticks &&
	    out.idempotent == expected->idempotent)
		return true;

	fprintf(stderr, "envelope: count=%zu expected=%" PRId32 " got=%"
		PRId32 " input_changed=%d request=%" PRIu64 " target=%"
		PRIu32 " clock=%" PRIu32 " ticks=%" PRIu64 " idempotent=%d\n",
		sample->count, code, actual,
		memcmp(saved, sample, sizeof(saved)) != 0,
		out.request_id, out.target_kind, out.deadline.clock_id,
		out.deadline.ticks, out.idempotent);
	return false;
}

static void swap_fields(struct entelea_action_field *left,
			struct entelea_action_field *right)
{
	struct entelea_action_field tmp = *left;

	*left = *right;
	*right = tmp;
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
	struct sample sample;

	init_sample(&sample);
	if (!check(&sample, ENTELEA_OK, &app))
		return false;

	/* 有时钟域的零刻度必须保留，不能解释成未指定截止时间。 */
	sample.request[1].value = 2;
	sample.deadline[0].value = 7;
	sample.request[3].value = 1;
	if (!check(&sample, ENTELEA_OK, &platform))
		return false;

	/* 三层都换序，版本在请求之后。编号和完整位宽决定结果。 */
	init_sample(&sample);
	sample.request[0].value = UINT64_MAX;
	sample.request[1].value = 3;
	sample.deadline[0].value = UINT32_MAX;
	sample.deadline[1].value = UINT64_MAX;
	swap_fields(&sample.outer[0], &sample.outer[1]);
	swap_fields(&sample.request[0], &sample.request[3]);
	swap_fields(&sample.deadline[0], &sample.deadline[1]);
	return check(&sample, ENTELEA_OK, &limits);
}

/* 每次只破坏一个条件。替换编号和类型时保持总数不变。 */
static bool check_list(struct sample *sample, struct entelea_action_field *list,
		       size_t *count)
{
	size_t i, original_count;

	/* 三层复用相同的检查，count 指向所选层的长度。 */
	init_sample(sample);
	original_count = *count;
	for (i = 0; i < original_count; i++) {
		init_sample(sample);
		list[i] = list[original_count - 1];
		*count = original_count - 1;
		if (!check(sample, ENTELEA_E_INVALID, NULL))
			return false;

		init_sample(sample);
		list[original_count] = list[i];
		*count = original_count + 1;
		if (!check(sample, ENTELEA_E_INVALID, NULL))
			return false;

		init_sample(sample);
		list[i].number |= UINT64_C(1) << 32;
		if (!check(sample, ENTELEA_E_INVALID, NULL))
			return false;

		/* 整数 1 和布尔真在内存中数值相同，类型不能互换。 */
		init_sample(sample);
		if (list[i].type == ENTELEA_ACTION_FIELD_BOOL)
			list[i].type = ENTELEA_ACTION_FIELD_UINT;
		else
			list[i].type = ENTELEA_ACTION_FIELD_BOOL;
		list[i].value = 1;
		if (!check(sample, ENTELEA_E_INVALID, NULL))
			return false;
	}

	/* 保留所有必需字段再追加未知项，单独验证每一层的数量限制。 */
	init_sample(sample);
	list[original_count] = list[0];
	list[original_count].number = 6;
	*count = original_count + 1;
	return check(sample, ENTELEA_E_INVALID, NULL);
}

static bool check_membership(void)
{
	struct sample sample;

	return check_list(&sample, sample.outer, &sample.count) &&
	       check_list(&sample, sample.request,
			  &sample.outer[1].object.count) &&
	       check_list(&sample, sample.deadline,
			  &sample.request[2].object.count);
}

static bool check_versions(void)
{
	struct sample sample;

	init_sample(&sample);
	sample.outer[0].value = 0;
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	sample.outer[0].value = 2;
	if (!check(&sample, ENTELEA_E_UNSUPPORTED, NULL))
		return false;

	/* 先查版本，不能把高位丢掉后按格式 1 读取损坏的请求。 */
	sample.outer[0].value = UINT64_C(4294967297);
	sample.outer[1].object.fields = NULL;
	swap_fields(&sample.outer[0], &sample.outer[1]);
	if (!check(&sample, ENTELEA_E_UNSUPPORTED, NULL))
		return false;

	/* 版本重复时连版本号本身都不可信，优先报非法输入。 */
	sample.outer[2] = sample.outer[1];
	sample.count = 3;
	return check(&sample, ENTELEA_E_INVALID, NULL);
}

static bool check_request_fields(void)
{
	/*
	 * 保留号 2 和没有合法编号的名称（旧 level 或内嵌版本，用 0 表示）。
	 * 原请求的合法入口仍在，不能忽略多余项。
	 */
	const uint64_t extra[] = { 2, 0 };
	struct sample sample;
	size_t i;

	init_sample(&sample);
	sample.outer[1].object.count = 5;
	sample.request[4] = sample.request[1];
	for (i = 0; i < sizeof(extra) / sizeof(extra[0]); i++) {
		sample.request[4].number = extra[i];
		if (!check(&sample, ENTELEA_E_INVALID, NULL))
			return false;
	}

	init_sample(&sample);
	sample.request[0].value = 0;
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&sample);
	/* 4 在 32 位范围内，但不属于任何一个执行入口。 */
	sample.request[1].value = 4;
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	sample.request[1].value = UINT64_C(4294967297);
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&sample);
	/* 布尔类型的非法值和类型本身错误分别测试。 */
	sample.request[3].value = 2;
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	sample.request[3].type = ENTELEA_ACTION_FIELD_UINT;
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&sample);
	sample.deadline[1].value = 1;
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	sample.deadline[0].value = UINT64_C(4294967297);
	return check(&sample, ENTELEA_E_INVALID, NULL);
}

static bool check_pointers(void)
{
	struct entelea_action_request out = { 41, 2, { 7, 8 }, true };
	struct sample sample;

	init_sample(&sample);
	if (entelea_action_envelope_read_request(sample.outer, 2, NULL) !=
	    ENTELEA_E_INVALID ||
	    entelea_action_envelope_read_request(NULL, 2, &out) !=
	    ENTELEA_E_INVALID || out.request_id != 41 || out.target_kind != 2 ||
	    out.deadline.clock_id != 7 || out.deadline.ticks != 8 ||
	    !out.idempotent)
		return false;

	sample.count = SIZE_MAX;
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&sample);
	sample.outer[1].object.fields = NULL;
	if (!check(&sample, ENTELEA_E_INVALID, NULL))
		return false;
	init_sample(&sample);
	sample.request[2].object.fields = NULL;
	return check(&sample, ENTELEA_E_INVALID, NULL);
}

int main(void)
{
	if (!check_valid() || !check_membership() || !check_versions() ||
	    !check_request_fields() || !check_pointers())
		return 1;
	return 0;
}
