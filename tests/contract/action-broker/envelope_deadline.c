/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_envelope.h>

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

_Static_assert(
	_Generic(&entelea_action_envelope_read_deadline,
		 entelea_result_t (*)(const uint8_t *, size_t,
				      entelea_instant_t *, size_t *): 1,
		 default: 0), "deadline reader signature");

/* Broker LLD §4.2.3 的请求 41。两例都是零刻度，只有第一例未指定期限。 */
static const uint8_t examples[][18] = {
	{ 0xa2, 1, 1, 2, 0xa4, 1, 0x18, 0x29, 3, 1,
	  4, 0xa2, 1, 0, 2, 0, 5, 0xf4 },
	{ 0xa2, 1, 1, 2, 0xa4, 1, 0x18, 0x29, 3, 2,
	  4, 0xa2, 1, 7, 2, 0, 5, 0xf5 },
};

/* expected 为空表示应拒绝。失败时逐字段核对原时点，避免比较结构体填充。 */
static bool check(const uint8_t *data, size_t size, size_t start,
		  const entelea_instant_t *expected, size_t end)
{
	const entelea_instant_t before = { 97, 123456 };
	entelea_instant_t out = before;
	entelea_result_t code = expected ? ENTELEA_OK : ENTELEA_E_INVALID;
	entelea_result_t result;
	uint8_t saved[37];
	size_t offset = start;
	size_t i;

	if (size > sizeof(saved))
		return false;
	memcpy(saved, data, size);
	if (!expected) {
		expected = &before;
		end = start;
	}
	result = entelea_action_envelope_read_deadline(data, size, &out,
						       &offset);
	if (result == code && offset == end &&
	    out.clock_id == expected->clock_id &&
	    out.ticks == expected->ticks && !memcmp(data, saved, size))
		return true;

	fprintf(stderr, "deadline: size=%zu start=%zu code=%" PRId32
		" clock=%" PRIu32 " ticks=%" PRIu64 " offset=%zu bytes=",
		size, start, result, out.clock_id, out.ticks, offset);
	for (i = 0; i < size; i++)
		fprintf(stderr, " %02x", (unsigned int)saved[i]);
	fputc('\n', stderr);
	return false;
}

static bool check_handoff(void)
{
	const entelea_instant_t expected[] = { { 0, 0 }, { 7, 0 } };
	size_t i, offset;
	uint64_t request_id;
	uint32_t kind;
	entelea_result_t result;

	for (i = 0; i < sizeof(examples) / sizeof(examples[0]); i++) {
		const uint8_t *data = examples[i];
		size_t size = sizeof(examples[i]);

		result = entelea_action_envelope_read_request_id(data, size,
								 &request_id,
			&offset);
		if (result != ENTELEA_OK || request_id != 41)
			return false;
		result = entelea_action_envelope_read_target_kind(data, size,
								  &kind,
								  &offset);
		if (result != ENTELEA_OK || offset != 10 ||
		    !check(data, size, offset, &expected[i], 16))
			return false;
	}
	return true;
}

struct integer_sample {
	uint64_t value;		/* 解码前的完整数值，含时钟域可能溢出的高位 */
	size_t width;		/* 包含整数首字节的编码长度 */
	uint8_t bytes[9];	/* 固定大端样例，不含字段编号 */
};

static bool check_pair(const struct integer_sample *clock,
		       const struct integer_sample *ticks)
{
	/* 请求号 1 只占一个字节，截止时间从偏移 9 开始，比请求 41 早一字节。 */
	uint8_t data[37] = { 0xa2, 1, 1, 2, 0xa4, 1, 1, 3, 1, 4, 0xa2, 1 };
	size_t key = 12 + clock->width;
	size_t end = key + 1 + ticks->width;
	entelea_instant_t expected;
	size_t size;

	/* 时钟域从位置 12 开始，紧随它的刻度编号 02 随整数宽度移动。 */
	memcpy(data + 12, clock->bytes, clock->width);
	data[key] = 2;
	memcpy(data + key + 1, ticks->bytes, ticks->width);

	/* 逐字节截断，尤其检查只缺最后一个刻度字节时的输出。 */
	for (size = 9; size < end; size++) {
		if (!check(data, size, 9, NULL, 0))
			return false;
	}
	if (clock->value > UINT32_MAX || (!clock->value && ticks->value))
		return check(data, end, 9, NULL, 0);

	expected.clock_id = (uint32_t)clock->value;
	expected.ticks = ticks->value;
	/* 恰好读完或后接非法字节时，偏移都应停在同一位置。 */
	data[end] = 0xff;
	return check(data, end, 9, &expected, end) &&
	       check(data, end + 1, 9, &expected, end);
}

static bool check_values(void)
{
	static const struct integer_sample values[] = {
		{ 0, 1, { 0 } },
		{ 7, 1, { 7 } },
		{ 23, 1, { 0x17 } },
		{ 24, 2, { 0x18, 0x18 } },
		{ 255, 2, { 0x18, 0xff } },
		{ 256, 3, { 0x19, 1, 0 } },
		{ 65535, 3, { 0x19, 0xff, 0xff } },
		{ 65536, 5, { 0x1a, 0, 1, 0, 0 } },
		{ UINT32_MAX, 5, { 0x1a, 0xff, 0xff, 0xff, 0xff } },
		{ UINT64_C(4294967296), 9, { 0x1b, 0, 0, 0, 1, 0, 0, 0, 0 } },
		{ UINT64_C(4294967303), 9, { 0x1b, 0, 0, 0, 1, 0, 0, 0, 7 } },
		{ UINT64_MAX, 9,
		  { 0x1b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff } },
	};
	const size_t count = sizeof(values) / sizeof(values[0]);
	size_t i, j;

	/* 同一组整数分别用作 32 位时钟域和 64 位刻度，核对不同上限。 */
	for (i = 0; i < count; i++) {
		for (j = 0; j < count; j++) {
			if (!check_pair(&values[i], &values[j]))
				return false;
		}
	}
	return true;
}

static bool check_encoding(void)
{
	/* 保持外层前缀不变，每行只替换截止时间字段。 */
	static const uint8_t invalid[][7] = {
		{ 5, 0xa2, 1, 7, 2, 0x18, 41 },	/* 跳过截止时间 */
		{ 4, 0xa1, 1, 7, 2, 0x18, 41 },	/* 映射少报一项 */
		{ 4, 0xa3, 1, 7, 2, 0x18, 41 },	/* 映射多报一项 */
		{ 4, 0xb8, 2, 1, 7, 2, 0 },	/* 映射头过长 */
		{ 4, 0xa2, 2, 0x18, 41, 1, 7 },	/* 时钟域和刻度换序 */
		{ 4, 0xa2, 1, 7, 1, 0x18, 41 },	/* 时钟域重复 */
		{ 4, 0xa2, 1, 7, 3, 0x18, 41 },	/* 未知刻度编号 */
		{ 0x18, 4, 0xa2, 1, 7, 2, 0 },	/* 截止时间编号过长 */
		{ 4, 0xa2, 0x18, 1, 7, 2, 0 },	/* 时钟域编号过长 */
		{ 4, 0xa2, 1, 7, 0x18, 2, 0 },	/* 刻度编号过长 */
		{ 4, 0xa2, 1, 0x18, 7, 2, 0 },	/* 时钟域编码过长 */
		{ 4, 0xa2, 1, 7, 2, 0x18, 0 },	/* 刻度编码过长 */
		{ 4, 0xa2, 1, 0xf5, 2, 0x18, 41 }, /* 布尔真冒充时钟域 */
		{ 4, 0xa2, 1, 7, 2, 0x38, 24 },	/* 负刻度 */
	};
	uint8_t data[17];
	size_t i;

	memcpy(data, examples[0], 10);
	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		memcpy(data + 10, invalid[i], sizeof(invalid[i]));
		if (!check(data, sizeof(data), 10, NULL, 0))
			return false;
	}
	return true;
}

static bool check_arguments(void)
{
	const uint8_t *data = examples[0];
	size_t size = sizeof(examples[0]);
	entelea_instant_t out = { 7, 42 };
	size_t offset = 10;
	entelea_result_t code;

	code = entelea_action_envelope_read_deadline(NULL, size, &out, &offset);
	if (code != ENTELEA_E_INVALID || offset != 10 ||
	    out.clock_id != 7 || out.ticks != 42)
		return false;
	code = entelea_action_envelope_read_deadline(data, size, NULL, &offset);
	if (code != ENTELEA_E_INVALID || offset != 10)
		return false;
	code = entelea_action_envelope_read_deadline(data, size, &out, NULL);
	if (code != ENTELEA_E_INVALID || out.clock_id != 7 || out.ticks != 42)
		return false;
	return check(data, size, size + 1, NULL, 0) &&
	       check(data, size, SIZE_MAX, NULL, 0);
}

int main(void)
{
	if (!check_handoff() || !check_values() || !check_encoding() ||
	    !check_arguments())
		return 1;
	return 0;
}
