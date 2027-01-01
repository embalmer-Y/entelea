/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_envelope.h>

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

_Static_assert(
	_Generic(&entelea_action_envelope_read_target_kind,
		 entelea_result_t (*)(const uint8_t *, size_t, uint32_t *,
				      size_t *): 1,
		 default: 0), "target kind reader signature");

/* Broker LLD §4.2.3 的请求 41。位置 8 是字段编号，位置 9 是入口值。 */
static const uint8_t app[] = {
	0xa2, 1, 1, 2, 0xa4, 1, 0x18, 0x29, 3, 1, 4, 0xa2, 1, 0, 2, 0, 5, 0xf4
};

/* 合法入口均非零。expected 为零时，要求报错且两个输出保持原值。 */
static bool check(const uint8_t *data, size_t size, size_t start,
		  uint32_t expected)
{
	uint8_t saved[sizeof(app)];
	uint32_t kind = 97;
	size_t offset = start;
	entelea_result_t result;
	size_t i;

	if (size > sizeof(saved))
		return false;
	memcpy(saved, data, size);
	result = entelea_action_envelope_read_target_kind(data, size, &kind,
							  &offset);
	if (result == (expected ? ENTELEA_OK : ENTELEA_E_INVALID) &&
	    kind == (expected ? expected : 97) &&
	    offset == (expected ? start + 2 : start) &&
	    !memcmp(saved, data, size))
		return true;

	fprintf(stderr, "target: start=%zu expected=%" PRIu32
		" code=%" PRId32 " kind=%" PRIu32 " offset=%zu bytes=",
		start, expected, result, kind, offset);
	for (i = 0; i < size; i++)
		fprintf(stderr, " %02x", (unsigned int)saved[i]);
	fputc('\n', stderr);
	return false;
}

struct integer_sample {
	size_t width;		/* 实际传入的字节数，包含整数首字节 */
	uint8_t bytes[9];	/* 原始编码，不含字段编号和数组末尾的补零 */
};

/* 两步使用同一片段，第二步的起点须取自第一步的输出。 */
static bool check_pair(const uint8_t *data, size_t size, size_t start,
		       uint32_t expected)
{
	uint64_t request_id;
	size_t offset;
	entelea_result_t result;

	result = entelea_action_envelope_read_request_id(data,
		size, &request_id,
							 &offset);
	if (result != ENTELEA_OK || offset != start)
		return false;
	return check(data, size, offset, expected);
}

static bool check_handoff(void)
{
	/* 请求号占 1、2、3、5 或 9 字节，入口编号不能固定从位置 8 取。 */
	static const struct integer_sample ids[] = {
		{ 1, { 1 } },
		{ 2, { 0x18, 0x29 } },
		{ 3, { 0x19, 1, 0 } },
		{ 5, { 0x1a, 0, 1, 0, 0 } },
		{ 9, { 0x1b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff } },
	};
	uint8_t data[sizeof(app)] = { 0xa2, 1, 1, 2, 0xa4, 1 };
	size_t i;
	uint8_t kind;

	for (i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		size_t start = 6 + ids[i].width;

		memcpy(data + 6, ids[i].bytes, ids[i].width);
		data[start] = 0x03;
		/* 入口后放入非法字节，验证本步不会尝试读取截止时间。 */
		data[start + 2] = 0xff;
		for (kind = 1; kind <= 3; kind++) {
			data[start + 1] = kind;
			if (!check_pair(data, start + 3, start, kind) ||
			    !check_pair(data, start + 2, start, kind) ||
			    !check_pair(data, start + 1, start, 0) ||
			    !check_pair(data, start, start, 0))
				return false;
		}
	}
	return true;
}

static bool check_encoding(void)
{
	/* 过长编码的 1，以及截到 8、16、32 位后可能冒充合法入口的整数。 */
	static const struct integer_sample invalid[] = {
		{ 2, { 0x18, 1 } },
		{ 3, { 0x19, 1, 1 } },
		{ 5, { 0x1a, 0, 1, 0, 2 } },
		{ 9, { 0x1b, 0, 0, 0, 1, 0, 0, 0, 1 } },
		{ 9, { 0x1b, 0, 0, 0, 1, 0, 0, 0, 2 } },
		{ 9, { 0x1b, 0, 0, 0, 1, 0, 0, 0, 3 } },
		{ 9, { 0x1b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff } },
	};
	uint8_t data[sizeof(app)];
	unsigned int byte;
	size_t i, size;

	memcpy(data, app, sizeof(data));
	/* 即使后面还有合法的 03 01，也不能跳过重复或禁用的编号。 */
	data[10] = 3;
	data[11] = 1;
	for (byte = 0; byte <= UINT8_MAX; byte++) {
		data[8] = (uint8_t)byte;
		if (!check(data, 12, 8, byte == 3 ? 1 : 0))
			return false;
	}

	/* 即使编号还原后为 3，也不能接受过长的 18 03。 */
	data[8] = 0x18;
	data[9] = 3;
	data[10] = 1;
	if (!check(data, 11, 8, 0))
		return false;

	/* 穷举入口的单字节表示，包括零、负数、布尔值和缺少载荷的整数。 */
	data[8] = 3;
	for (byte = 0; byte <= UINT8_MAX; byte++) {
		data[9] = (uint8_t)byte;
		if (!check(data, 10, 8, byte >= 1 && byte <= 3 ? byte : 0))
			return false;
	}
	/* 编码不完整以及读到完整非法值时，偏移都必须留在编号 03。 */
	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		memcpy(data + 9, invalid[i].bytes, invalid[i].width);
		for (size = 10; size <= 9 + invalid[i].width; size++) {
			if (!check(data, size, 8, 0))
				return false;
		}
	}
	return true;
}

static bool check_arguments(void)
{
	uint32_t kind = 97;
	size_t offset = 8;
	entelea_result_t result;

	result = entelea_action_envelope_read_target_kind(NULL, sizeof(app),
							  &kind, &offset);
	if (result != ENTELEA_E_INVALID || kind != 97 || offset != 8)
		return false;
	result = entelea_action_envelope_read_target_kind(app, sizeof(app),
							  NULL, &offset);
	if (result != ENTELEA_E_INVALID || offset != 8)
		return false;
	result = entelea_action_envelope_read_target_kind(app, sizeof(app),
							  &kind, NULL);
	if (result != ENTELEA_E_INVALID || kind != 97)
		return false;

	/* 极大偏移必须在解引用或递增前拒绝，避免回绕到片段开头。 */
	return check(app, sizeof(app), 8, ENTELEA_ACTION_APP_OPERATION) &&
	       check(app, 7, 8, 0) && check(app, sizeof(app), SIZE_MAX, 0);
}

int main(void)
{
	if (!check_handoff() || !check_encoding() || !check_arguments())
		return 1;
	return 0;
}
