/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_envelope.h>

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

_Static_assert(
	_Generic(&entelea_action_envelope_read_idempotent,
		 entelea_result_t (*)(const uint8_t *, size_t, bool *,
				      size_t *): 1,
		 default: 0), "idempotent reader signature");

/* Broker LLD §4.2.3 的两条请求 41，分别声明不保证幂等和保证幂等。 */
static const uint8_t examples[][18] = {
	{ 0xa2, 1, 1, 2, 0xa4, 1, 0x18, 0x29, 3, 1,
	  4, 0xa2, 1, 0, 2, 0, 5, 0xf4 },
	{ 0xa2, 1, 1, 2, 0xa4, 1, 0x18, 0x29, 3, 2,
	  4, 0xa2, 1, 7, 2, 0, 5, 0xf5 },
};

/* 合法的假值也要写回，不能把它与读取失败混为一谈。 */
enum expectation {
	REJECT,
	READ_FALSE,
	READ_TRUE,
};

static bool check(const uint8_t *data, size_t size, size_t start,
		  enum expectation expected)
{
	bool reject = expected == REJECT;
	entelea_result_t code = reject ? ENTELEA_E_INVALID : ENTELEA_OK;
	size_t end = reject ? start : start + 2;
	uint8_t saved[37];
	unsigned int i;

	if (size > sizeof(saved))
		return false;
	memcpy(saved, data, size);

	/* 两种初值都要试，既能发现失败时清零，也能发现成功时漏写。 */
	for (i = 0; i < 2; i++) {
		bool out = i != 0;
		bool want = reject ? out : expected == READ_TRUE;
		size_t offset = start;
		entelea_result_t result;
		size_t j;

		result = entelea_action_envelope_read_idempotent(data, size,
								 &out, &offset);
		if (result == code && out == want && offset == end &&
		    !memcmp(data, saved, size))
			continue;

		fprintf(stderr, "idempotent: size=%zu start=%zu initial=%u"
			" code=%" PRId32 " out=%d offset=%zu bytes=",
			size, start, i, result, out, offset);
		for (j = start; j < size; j++)
			fprintf(stderr, " %02x", (unsigned int)saved[j]);
		fputc('\n', stderr);
		return false;
	}
	return true;
}

/* 用前三个读取函数实际返回的偏移，防止把请求 41 的位置写死。 */
static bool check_handoff(const uint8_t *data, size_t size, size_t start,
			  enum expectation expected)
{
	entelea_instant_t deadline;
	uint64_t request_id;
	uint32_t kind;
	size_t offset;
	entelea_result_t code;

	code = entelea_action_envelope_read_request_id(data, size, &request_id,
						       &offset);
	if (code != ENTELEA_OK)
		return false;
	code = entelea_action_envelope_read_target_kind(data, size, &kind,
							&offset);
	if (code != ENTELEA_OK)
		return false;
	code = entelea_action_envelope_read_deadline(data, size, &deadline,
						     &offset);
	if (code != ENTELEA_OK)
		return false;
	return offset == start && check(data, size, offset, expected);
}

static bool check_positions(void)
{
	/* 格式 1 最短片段。请求号 1 只占一字节，幂等声明从偏移 15 开始。 */
	static const uint8_t shortest[] = {
		0xa2, 1, 1, 2, 0xa4, 1, 1, 3, 1,
		4, 0xa2, 1, 0, 2, 0, 5, 0xf4,
	};
	/* 请求号、时钟域和刻度都取最大值时，字段移到偏移 35。 */
	static const uint8_t longest[] = {
		0xa2, 1, 1, 2, 0xa4, 1,
		0x1b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		3, 2, 4, 0xa2, 1, 0x1a, 0xff, 0xff, 0xff, 0xff, 2,
		0x1b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		5, 0xf5,
	};
	const size_t size = sizeof(examples[0]);

	return check_handoff(examples[0], size, 16, READ_FALSE) &&
	       check_handoff(examples[1], size, 16, READ_TRUE) &&
	       check_handoff(shortest, sizeof(shortest), 15, READ_FALSE) &&
	       check_handoff(longest, sizeof(longest), 35, READ_TRUE);
}

static bool check_encoding(void)
{
	uint8_t data[20];
	unsigned int byte;

	memcpy(data, examples[0], sizeof(examples[0]));
	for (byte = 0; byte <= UINT8_MAX; byte++) {
		enum expectation expected = REJECT;

		/* 固定合法的假值，逐个替换编号，只有 05 可以通过。 */
		data[16] = (uint8_t)byte;
		data[17] = 0xf4;
		if (!check(data, 18, 16, byte == 5 ? READ_FALSE : REJECT))
			return false;

		/* 固定编号再遍历值，覆盖整数 00、01 以及其余非布尔类型。 */
		data[16] = 5;
		data[17] = (uint8_t)byte;
		if (byte == 0xf4)
			expected = READ_FALSE;
		if (byte == 0xf5)
			expected = READ_TRUE;
		if (!check(data, 18, 16, expected))
			return false;
	}

	/* 后面另有 05 F5 时仍只读当前字段，编号错误时也不能向后搜索。 */
	data[17] = 0xf4;
	data[18] = 5;
	data[19] = 0xf5;
	if (!check(data, sizeof(data), 16, READ_FALSE))
		return false;
	data[16] = 4;
	return check(data, sizeof(data), 16, REJECT);
}

static bool check_arguments(void)
{
	const uint8_t *data = examples[0];
	size_t size = sizeof(examples[0]);
	size_t offset = 16;
	bool out = true;
	entelea_result_t code;

	code = entelea_action_envelope_read_idempotent(NULL, size, &out,
						       &offset);
	if (code != ENTELEA_E_INVALID || !out || offset != 16)
		return false;
	code = entelea_action_envelope_read_idempotent(data, size, NULL,
						       &offset);
	if (code != ENTELEA_E_INVALID || offset != 16)
		return false;
	code = entelea_action_envelope_read_idempotent(data, size, &out, NULL);
	if (code != ENTELEA_E_INVALID || !out)
		return false;

	/* 偏移仍是 16，分别缺少整个字段和仅缺少值。超大偏移不可回绕。 */
	return check(data, 16, 16, REJECT) && check(data, 17, 16, REJECT) &&
	       check(data, size, size + 1, REJECT) &&
	       check(data, size, SIZE_MAX, REJECT);
}

int main(void)
{
	if (!check_positions() || !check_encoding() || !check_arguments())
		return 1;
	return 0;
}
