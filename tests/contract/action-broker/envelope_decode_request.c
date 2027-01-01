/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_envelope.h>

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

_Static_assert(
	_Generic(&entelea_action_envelope_decode_request,
		 entelea_result_t (*)(const uint8_t *, size_t,
				      struct entelea_action_request *): 1,
		 default: 0), "request decoder signature");

/* 每个样例单独给出期望字段，避免把另一条读取路径当成唯一依据。 */
struct sample {
	size_t size;		/* 实际字节数，不包含数组末尾的填充 */
	uint8_t data[37];	/* 格式 1 的最大长度，包含版本前缀 */
	struct entelea_action_request expected;
};

static const struct sample samples[] = {
	/* Broker LLD §4.2.3 的两个请求 41，区分未指定期限和有域零刻度。 */
	{ 18, { 0xa2, 1, 1, 2, 0xa4, 1, 0x18, 0x29, 3, 1,
		4, 0xa2, 1, 0, 2, 0, 5, 0xf4 },
	  { 41, 1, { 0, 0 }, false } },
	{ 18, { 0xa2, 1, 1, 2, 0xa4, 1, 0x18, 0x29, 3, 2,
		4, 0xa2, 1, 7, 2, 0, 5, 0xf5 },
	  { 41, 2, { 7, 0 }, true } },
	/* 最短片段的请求号只有一字节。最长片段的三个变长整数均取上限。 */
	{ 17, { 0xa2, 1, 1, 2, 0xa4, 1, 1, 3, 1,
		4, 0xa2, 1, 0, 2, 0, 5, 0xf4 },
	  { 1, 1, { 0, 0 }, false } },
	{ 37, { 0xa2, 1, 1, 2, 0xa4, 1,
		0x1b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		3, 1, 4, 0xa2, 1, 0x1a, 0xff, 0xff, 0xff, 0xff, 2,
		0x1b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		5, 0xf4 },
	  { UINT64_MAX, 1, { UINT32_MAX, UINT64_MAX }, false } },
	/* 系统管理入口。时钟域和刻度取不同的非零值，便于发现错位。 */
	{ 20, { 0xa2, 1, 1, 2, 0xa4, 1, 0x19, 1, 0, 3, 3,
		4, 0xa2, 1, 7, 2, 0x18, 0x18, 5, 0xf5 },
	  { 256, 3, { 7, 24 }, true } },
};

/* 按语义逐字段比较，结构体之间的填充字节没有约定值。 */
static bool same_request(const struct entelea_action_request *left,
			 const struct entelea_action_request *right)
{
	return left->request_id == right->request_id &&
	       left->target_kind == right->target_kind &&
	       left->deadline.clock_id == right->deadline.clock_id &&
	       left->deadline.ticks == right->deadline.ticks &&
	       left->idempotent == right->idempotent;
}

/* 从期望字段独立构造逻辑列表。编号 5 的布尔值在列表中用 0 或 1。 */
static bool check_logical(const struct entelea_action_request *request)
{
	const entelea_instant_t *deadline = &request->deadline;
	const struct entelea_action_field time[] = {
		{ 1, ENTELEA_ACTION_FIELD_UINT, .value = deadline->clock_id },
		{ 2, ENTELEA_ACTION_FIELD_UINT, .value = deadline->ticks },
	};
	const struct entelea_action_field body[] = {
		{ 1, ENTELEA_ACTION_FIELD_UINT, .value = request->request_id },
		{ 3, ENTELEA_ACTION_FIELD_UINT, .value = request->target_kind },
		{ 4, ENTELEA_ACTION_FIELD_OBJECT, .object = { time, 2 } },
		{ 5, ENTELEA_ACTION_FIELD_BOOL, .value = request->idempotent },
	};
	const struct entelea_action_field outer[] = {
		{ 1, ENTELEA_ACTION_FIELD_UINT, .value = 1 },
		{ 2, ENTELEA_ACTION_FIELD_OBJECT, .object = { body, 4 } },
	};
	struct entelea_action_request out = { 0 };
	entelea_result_t code;

	code = entelea_action_envelope_read_request(outer, 2, &out);
	return code == ENTELEA_OK && same_request(&out, request);
}

static bool check(const uint8_t *data, size_t size, entelea_result_t code,
		  const struct entelea_action_request *expected)
{
	/* 即使最后一步才发现尾随字节，也不应写回已经读到的字段。 */
	const struct entelea_action_request before = { 99, 3, { 8, 9 }, true };
	struct entelea_action_request out = before;
	uint8_t saved[38];	/* 最长片段加一个尾随字节 */
	entelea_result_t actual;
	size_t i;

	if (size > sizeof(saved))
		return false;
	if (data)
		memcpy(saved, data, size);
	if (code != ENTELEA_OK)
		expected = &before;
	actual = entelea_action_envelope_decode_request(data, size, &out);
	if (actual == code && same_request(&out, expected) &&
	    (!data || !memcmp(saved, data, size)))
		return true;

	fprintf(stderr, "decode: size=%zu expected=%" PRId32 " got=%" PRId32
		" bytes=", size, code, actual);
	for (i = 0; data && i < size; i++)
		fprintf(stderr, " %02x", (unsigned int)saved[i]);
	fputc('\n', stderr);
	return false;
}

static bool check_boundaries(void)
{
	uint8_t data[38];
	size_t i, size;

	for (i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
		const struct sample *sample = &samples[i];

		if (!check(sample->data, sample->size, ENTELEA_OK,
			   &sample->expected) ||
		    !check_logical(&sample->expected))
			return false;

		/* 对每例逐字节截断，再在有效载荷后追加一个零字节。 */
		for (size = 0; size < sample->size; size++) {
			if (!check(sample->data, size, ENTELEA_E_INVALID, NULL))
				return false;
		}
		memcpy(data, sample->data, sample->size);
		data[sample->size] = 0;
		if (!check(data, sample->size + 1, ENTELEA_E_INVALID, NULL))
			return false;
	}
	return true;
}

static bool check_versions(void)
{
	/* 少了第二个编号或版本重复时，不能先报告版本不支持。 */
	static const uint8_t duplicate[] = { 0xa2, 1, 2, 1, 2 };
	static const uint8_t unknown[] = { 0xa2, 1, 2, 2, 0xa0 };
	uint8_t large[38] = { 0xa2, 1, 2, 2 };

	/* 唯一版本为 2 时，余下内容和格式 1 的长度范围都不参与判断。 */
	return check(duplicate, 3, ENTELEA_E_INVALID, NULL) &&
	       check(duplicate, sizeof(duplicate), ENTELEA_E_INVALID, NULL) &&
	       check(unknown, 4, ENTELEA_E_UNSUPPORTED, NULL) &&
	       check(unknown, sizeof(unknown), ENTELEA_E_UNSUPPORTED, NULL) &&
	       check(large, sizeof(large), ENTELEA_E_UNSUPPORTED, NULL);
}

/* 按 §4.2.3 固定反例中的原始偏移，每次只替换第一个样例的一段字节。 */
struct replacement {
	size_t start;		/* 第一个被替换的字节 */
	size_t remove;		/* 从原样例跳过的字节数 */
	size_t count;		/* 实际写入的字节数 */
	uint8_t bytes[9];	/* 新编码，最长为一个 64 位无符号整数 */
	entelea_result_t code;
};

static bool check_encoding(void)
{
	static const struct replacement cases[] = {
		/* 未知版本，特别是低 32 位恰好等于 1 的版本号。 */
		{ 2, 1, 1, { 2 }, ENTELEA_E_UNSUPPORTED },
		{ 2, 1, 9, { 0x1b, 0, 0, 0, 1, 0, 0, 0, 1 },
		  ENTELEA_E_UNSUPPORTED },
		/* 版本值、外层映射长度和编号必须使用规定的最短编码。 */
		{ 2, 1, 1, { 0 }, ENTELEA_E_INVALID },
		{ 2, 1, 1, { 0x20 }, ENTELEA_E_INVALID },
		{ 2, 1, 1, { 0xf5 }, ENTELEA_E_INVALID },
		{ 2, 1, 2, { 0x18, 1 }, ENTELEA_E_INVALID },
		{ 0, 1, 2, { 0xb8, 2 }, ENTELEA_E_INVALID },
		{ 1, 1, 2, { 0x18, 1 }, ENTELEA_E_INVALID },
		/* 插入禁用编号、先读入口、过长的请求号、超宽的入口。 */
		{ 4, 4, 6, { 0xa5, 1, 0x18, 0x29, 2, 1 }, ENTELEA_E_INVALID },
		{ 5, 5, 5, { 3, 1, 1, 0x18, 0x29 }, ENTELEA_E_INVALID },
		{ 6, 2, 3, { 0x19, 0, 0x29 }, ENTELEA_E_INVALID },
		{ 9, 1, 9, { 0x1b, 0, 0, 0, 1, 0, 0, 0, 1 },
		  ENTELEA_E_INVALID },
		/* 重复时钟域、无域却有刻度、整数冒充布尔值。 */
		{ 12, 4, 4, { 1, 0, 1, 0 }, ENTELEA_E_INVALID },
		{ 15, 1, 1, { 1 }, ENTELEA_E_INVALID },
		{ 17, 1, 1, { 0 }, ENTELEA_E_INVALID },
		{ 17, 1, 1, { 1 }, ENTELEA_E_INVALID },
	};
	const struct sample *sample = &samples[0];
	uint8_t data[38];
	size_t i;

	/* 不定长映射即使以 FF 正确结束，也违反本片段的编码合同。 */
	memcpy(data, sample->data, sample->size);
	data[0] = 0xbf;
	data[sample->size] = 0xff;
	if (!check(data, sample->size + 1, ENTELEA_E_INVALID, NULL))
		return false;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct replacement *replacement = &cases[i];
		size_t tail, size;

		/* 先检查样例表本身，防止增补反例时错写替换范围。 */
		if (replacement->start > sample->size ||
		    replacement->remove > sample->size - replacement->start ||
		    replacement->count > sizeof(replacement->bytes))
			return false;
		tail = replacement->start + replacement->remove;
		size = sample->size - replacement->remove + replacement->count;
		if (size > sizeof(data))
			return false;
		memcpy(data, sample->data, replacement->start);
		memcpy(data + replacement->start, replacement->bytes,
		       replacement->count);
		memcpy(data + replacement->start + replacement->count,
		       sample->data + tail,
		       sample->size - tail);
		if (!check(data, size, replacement->code, NULL))
			return false;
	}
	return true;
}

int main(void)
{
	const struct sample *sample = &samples[0];
	entelea_result_t code;

	code = entelea_action_envelope_decode_request(sample->data,
						      sample->size, NULL);
	if (code != ENTELEA_E_INVALID ||
	    !check(NULL, sample->size, ENTELEA_E_INVALID, NULL))
		return 1;
	if (!check_boundaries() || !check_versions() || !check_encoding())
		return 1;
	return 0;
}
