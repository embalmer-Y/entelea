/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_envelope.h>

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

_Static_assert(
	_Generic(&entelea_action_envelope_read_prefix,
		 entelea_result_t (*)(const uint8_t *, size_t, size_t *): 1,
		 default: 0), "envelope prefix reader signature");

_Static_assert(
	_Generic(&entelea_action_envelope_read_request_id,
		 entelea_result_t (*)(const uint8_t *, size_t, uint64_t *,
				      size_t *): 1,
		 default: 0), "request ID reader signature");

/* Broker LLD §4.2.3 的请求 41。两个请求的入口、时钟域和幂等声明不同。 */
static const uint8_t examples[][18] = {
	{ 0xa2, 0x01, 0x01, 0x02, 0xa4, 0x01, 0x18, 0x29, 0x03,
	  0x01, 0x04, 0xa2, 0x01, 0x00, 0x02, 0x00, 0x05, 0xf4 },
	{ 0xa2, 0x01, 0x01, 0x02, 0xa4, 0x01, 0x18, 0x29, 0x03,
	  0x02, 0x04, 0xa2, 0x01, 0x07, 0x02, 0x00, 0x05, 0xf5 },
};

static bool check_id(const uint8_t *data, size_t size, entelea_result_t code,
		     uint64_t expected_id, size_t expected_offset)
{
	uint8_t saved[sizeof(examples[0])];
	uint64_t request_id = 97;
	size_t offset = SIZE_MAX;
	entelea_result_t actual;
	size_t i;

	if (size > sizeof(saved))
		return false;
	memcpy(saved, data, size);

	/* 包括版本检查失败在内，两个输出都不能被中间结果覆盖。 */
	if (code != ENTELEA_OK) {
		expected_id = request_id;
		expected_offset = offset;
	}
	actual = entelea_action_envelope_read_request_id(data,
		size, &request_id,
							 &offset);
	if (actual == code && request_id == expected_id &&
	    offset == expected_offset && !memcmp(saved, data, size))
		return true;

	fprintf(stderr, "request ID: size=%zu expected=%" PRId32 "/%" PRIu64
		"/%zu got=%" PRId32 "/%" PRIu64 "/%zu changed=%d bytes=",
		size, code, expected_id, expected_offset, actual,
		request_id, offset,
		memcmp(saved, data, size) != 0);
	for (i = 0; i < size; i++)
		fprintf(stderr, " %02x", (unsigned int)saved[i]);
	fputc('\n', stderr);
	return false;
}

static bool check(const uint8_t *data, size_t size, entelea_result_t expected)
{
	uint8_t saved[sizeof(examples[0])];
	size_t offset = SIZE_MAX;
	entelea_result_t actual;
	size_t i;

	/* 失败须保留初值 SIZE_MAX，成功时应跳过四字节前缀。 */
	if (size > sizeof(saved))
		return false;
	memcpy(saved, data, size);
	actual = entelea_action_envelope_read_prefix(data, size, &offset);
	if (actual == expected && !memcmp(saved, data, size) &&
	    offset == (expected == ENTELEA_OK ? 4 : SIZE_MAX)) {
		/* 请求号读取必须原样传回每种前缀错误，尤其是未知版本。 */
		return expected == ENTELEA_OK ||
		       check_id(data, size, expected, 0, 0);
	}

	fprintf(stderr, "prefix: size=%zu expected=%" PRId32 " got=%" PRId32
		" offset=%zu changed=%d bytes=", size, expected, actual,
		offset, memcmp(saved, data, size) != 0);
	for (i = 0; i < size; i++)
		fprintf(stderr, " %02x", (unsigned int)saved[i]);
	fputc('\n', stderr);
	return false;
}

static bool check_request_boundary(void)
{
	/* 0xff 不能作为请求对象。前缀检查必须停在它之前。 */
	const uint8_t bad_body[] = { 0xa2, 0x01, 0x01, 0x02, 0xff };
	const uint8_t unknown[] = { 0xa2, 0x01, 0x02, 0x02, 0xa0 };
	size_t i, size;

	for (i = 0; i < sizeof(examples) / sizeof(examples[0]); i++) {
		/* 保留前 4 字节就能识别版本，不能据此推断请求完整。 */
		for (size = 0; size <= sizeof(examples[i]); size++) {
			entelea_result_t expected;

			expected = size < 4 ? ENTELEA_E_INVALID : ENTELEA_OK;
			if (!check(examples[i], size, expected))
				return false;

			/* 前缀已通过时，仍要读完 A4 01 18 29 才能交出 41。 */
			if (size < 4)
				continue;
			expected = size < 8 ? ENTELEA_E_INVALID : ENTELEA_OK;
			if (!check_id(examples[i], size, expected, 41, 8))
				return false;
		}
	}
	return check(bad_body, sizeof(bad_body), ENTELEA_OK) &&
	       check(unknown, sizeof(unknown), ENTELEA_E_UNSUPPORTED);
}

/* 最长前缀由映射头、两个编号、版本首字节和八个附加字节组成。 */
struct prefix_sample {
	size_t size;		/* 实际传入的字节数，不包含数组末尾的补零 */
	uint8_t bytes[12];	/* 固定样例，不与被测函数共用编码逻辑 */
};

static bool check_versions(void)
{
	/* 各宽度下未知版本的上下界，另测低 32 位恰好为 1 的版本。 */
	static const struct prefix_sample versions[] = {
		{ 4, { 0xa2, 1, 2, 2 } },
		{ 4, { 0xa2, 1, 0x17, 2 } },
		{ 5, { 0xa2, 1, 0x18, 0x18, 2 } },
		{ 5, { 0xa2, 1, 0x18, 0xff, 2 } },
		{ 6, { 0xa2, 1, 0x19, 1, 0, 2 } },
		{ 6, { 0xa2, 1, 0x19, 0xff, 0xff, 2 } },
		{ 8, { 0xa2, 1, 0x1a, 0, 1, 0, 0, 2 } },
		{ 8, { 0xa2, 1, 0x1a, 0xff, 0xff, 0xff, 0xff, 2 } },
		{ 12, { 0xa2, 1, 0x1b, 0, 0, 0, 1, 0, 0, 0, 0, 2 } },
		{ 12, { 0xa2, 1, 0x1b, 0, 0, 0, 1, 0, 0, 0, 1, 2 } },
		{ 12, { 0xa2, 1, 0x1b, 0xff, 0xff, 0xff, 0xff,
			0xff, 0xff, 0xff, 0xff, 2 } },
	};
	size_t i, size;

	for (i = 0; i < sizeof(versions) / sizeof(versions[0]); i++) {
		struct prefix_sample sample = versions[i];

		if (!check(sample.bytes, sample.size, ENTELEA_E_UNSUPPORTED))
			return false;

		/* 即使版本值已读完，缺少或重复编号时也要优先报非法。 */
		for (size = 0; size < sample.size; size++) {
			if (!check(sample.bytes, size, ENTELEA_E_INVALID))
				return false;
		}
		sample.bytes[sample.size - 1] = 0x01;
		if (!check(sample.bytes, sample.size, ENTELEA_E_INVALID))
			return false;
	}
	return true;
}

static bool check_invalid(void)
{
	static const struct prefix_sample cases[] = {
		/* 外层数量、编码、字段次序或编号不符合合同。 */
		{ 4, { 0xa1, 1, 1, 2 } },
		{ 4, { 0xa3, 1, 1, 2 } },
		{ 5, { 0xb8, 2, 1, 1, 2 } },
		{ 6, { 0xbf, 1, 1, 2, 0xa0, 0xff } },
		{ 4, { 0xa2, 0, 1, 2 } },
		{ 4, { 0xa2, 2, 1, 1 } },
		{ 5, { 0xa2, 0x18, 1, 1, 2 } },
		{ 5, { 0xa2, 1, 1, 0x18, 2 } },
		{ 4, { 0xa2, 1, 1, 3 } },
		{ 5, { 0xa2, 1, 1, 1, 1 } },
		{ 5, { 0xa2, 1, 2, 1, 2 } },
		/* 零、保留编码、负数、布尔真都不能充当版本。 */
		{ 4, { 0xa2, 1, 0, 2 } },
		{ 4, { 0xa2, 1, 0x1c, 2 } },
		{ 4, { 0xa2, 1, 0x20, 2 } },
		{ 4, { 0xa2, 1, 0xf5, 2 } },
		/* 故意多用字节编码版本 1 及每个较窄档位的最大值。 */
		{ 5, { 0xa2, 1, 0x18, 1, 2 } },
		{ 5, { 0xa2, 1, 0x18, 0x17, 2 } },
		{ 6, { 0xa2, 1, 0x19, 0, 0xff, 2 } },
		{ 8, { 0xa2, 1, 0x1a, 0, 0, 0xff, 0xff, 2 } },
		{ 12, { 0xa2, 1, 0x1b, 0, 0, 0, 0,
			0xff, 0xff, 0xff, 0xff, 2 } },
	};
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		if (!check(cases[i].bytes, cases[i].size, ENTELEA_E_INVALID))
			return false;
	}
	return true;
}

static bool check_uint(void)
{
	const uint8_t zero[] = { 0 };
	const uint8_t overlong[] = { 0x19, 0, 0x29 };
	uint64_t value = 97;

	/* 非最短编码、截断及空指针均须返回长度 0，保留原值。 */
	if (entelea_action_read_uint(overlong, sizeof(overlong), &value) ||
	    value != 97)
		return false;
	if (entelea_action_read_uint(overlong, 2, &value) || value != 97)
		return false;
	if (entelea_action_read_uint(NULL, 1, &value) || value != 97 ||
	    entelea_action_read_uint(zero, 1, NULL))
		return false;

	/* 整数零占一个字节。读取整数成功后，请求号规则才会拒绝它。 */
	return entelea_action_read_uint(zero, 1, &value) == 1 && !value;
}

/* 只列 A4 01 后的整数。id 为 0 的行表示该编码必须被请求号接口拒绝。 */
struct id_sample {
	uint64_t id;		/* 期望的完整请求号，不能只比低 32 位 */
	size_t width;		/* 整数首字节和附加字节合计 */
	uint8_t bytes[9];	/* 按协议顺序手写，独立于本机字节序 */
};

static bool check_id_values(void)
{
	static const struct id_sample cases[] = {
		{ 1, 1, { 1 } },
		{ 23, 1, { 0x17 } },
		{ 24, 2, { 0x18, 0x18 } },
		{ 255, 2, { 0x18, 0xff } },
		{ 256, 3, { 0x19, 1, 0 } },
		{ 65535, 3, { 0x19, 0xff, 0xff } },
		{ 65536, 5, { 0x1a, 0, 1, 0, 0 } },
		{ UINT32_MAX, 5, { 0x1a, 0xff, 0xff, 0xff, 0xff } },
		{ UINT64_C(4294967296), 9, { 0x1b, 0, 0, 0, 1, 0, 0, 0, 0 } },
		{ UINT64_C(0x0102030405060708), 9,
		  { 0x1b, 1, 2, 3, 4, 5, 6, 7, 8 } },
		{ UINT64_MAX, 9,
		  { 0x1b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff } },
		/* 零、负数、布尔真、大整数标签及各档非最短编码。 */
		{ 0, 1, { 0 } },
		{ 0, 1, { 0x20 } },
		{ 0, 1, { 0xf5 } },
		{ 0, 3, { 0xc2, 0x41, 1 } },
		{ 0, 2, { 0x18, 0x17 } },
		{ 0, 3, { 0x19, 0, 0x29 } },
		{ 0, 5, { 0x1a, 0, 0, 0xff, 0xff } },
		{ 0, 9, { 0x1b, 0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff } },
	};
	uint8_t data[16] = { 0xa2, 1, 1, 2, 0xa4, 1 };
	size_t i, size;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct id_sample *sample = &cases[i];
		size_t end = 6 + sample->width;

		memcpy(data + 6, sample->bytes, sample->width);
		if (!sample->id) {
			if (!check_id(data, end, ENTELEA_E_INVALID, 0, 0))
				return false;
			continue;
		}

		/* 保留完整样例，逐次缩短可读范围，验证截断不会被误判为成功。 */
		for (size = 6; size < end; size++) {
			if (!check_id(data, size, ENTELEA_E_INVALID, 0, 0))
				return false;
		}
		/* 即使下一字节非法，也应停在整数末尾，交给下一步检查。 */
		data[end] = 0xff;
		if (!check_id(data, end, ENTELEA_OK, sample->id, end) ||
		    !check_id(data, end + 1, ENTELEA_OK, sample->id, end))
			return false;
	}
	return true;
}

static bool check_id_header(void)
{
	uint8_t data[] = { 0xa2, 1, 1, 2, 0xa4, 1, 1 };
	size_t pos;
	unsigned int byte;

	/* 逐个替换映射头和首个编号，不能跳过保留号或先找后面的 01。 */
	for (pos = 4; pos <= 5; pos++) {
		uint8_t original = data[pos];

		for (byte = 0; byte <= UINT8_MAX; byte++) {
			if (byte == original)
				continue;
			data[pos] = (uint8_t)byte;
			if (!check_id(data, sizeof(data), ENTELEA_E_INVALID,
				      0, 0))
				return false;
		}
		data[pos] = original;
	}
	return true;
}

static bool check_id_pointers(void)
{
	uint8_t data[sizeof(examples[0])];
	uint64_t request_id = 97;
	size_t offset = 23;
	entelea_result_t code;

	memcpy(data, examples[0], sizeof(data));
	code = entelea_action_envelope_read_request_id(NULL, sizeof(data),
						       &request_id,
						       &offset);
	if (code != ENTELEA_E_INVALID || request_id != 97 || offset != 23)
		return false;
	code = entelea_action_envelope_read_request_id(data, sizeof(data), NULL,
						       &offset);
	if (code != ENTELEA_E_INVALID || offset != 23)
		return false;
	code = entelea_action_envelope_read_request_id(data, sizeof(data),
						       &request_id,
						       NULL);
	return code == ENTELEA_E_INVALID && request_id == 97 &&
	       !memcmp(data, examples[0], sizeof(data));
}

int main(void)
{
	uint8_t data[sizeof(examples[0])];
	size_t offset = 7;

	memcpy(data, examples[0], sizeof(data));
	if (entelea_action_envelope_read_prefix(NULL, sizeof(data), &offset) !=
	    ENTELEA_E_INVALID || offset != 7 ||
	    entelea_action_envelope_read_prefix(data, sizeof(data), NULL) !=
	    ENTELEA_E_INVALID || memcmp(data, examples[0], sizeof(data))) {
		fputs("prefix: null pointer contract failed\n", stderr);
		return 1;
	}
	if (!check_request_boundary() || !check_versions() || !check_invalid())
		return 1;
	if (!check_uint() || !check_id_pointers()) {
		fputs("request ID: integer or pointer check failed\n", stderr);
		return 1;
	}
	if (!check_id_values() || !check_id_header())
		return 1;
	return 0;
}
