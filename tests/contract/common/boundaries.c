/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/counter.h>
#include <entelea/digest.h>
#include <entelea/encoding.h>

#include <stdio.h>
#include <string.h>

#define CHECK(test)							\
	do {								\
		if (!(test)) {						\
			fprintf(stderr, "%s:%d: %s\n", __func__,	\
				__LINE__, #test);			\
			return false;					\
		}							\
	} while (0)

/* 试算不占号。领域如果没有发布候选值，可以用原值重新申请。 */
static bool counters(void)
{
	uint64_t next = 0;

	CHECK(!entelea_counter_next(0, &next) && next == 1);
	CHECK(!entelea_counter_next(UINT32_MAX, &next) &&
	      next == UINT64_C(4294967296));
	CHECK(!entelea_counter_next(UINT64_MAX - 1, &next) &&
	      next == UINT64_MAX);
	next = 42;
	CHECK(entelea_counter_next(UINT64_MAX, &next) == ENTELEA_E_RANGE);
	CHECK(next == 42);
	CHECK(entelea_counter_next(UINT64_MAX, NULL) == ENTELEA_E_INVALID);
	return true;
}

static bool ranges(void)
{
	const uint8_t data[] = { 0, 0x80, 0xff };
	const struct entelea_bytes input = { data, sizeof(data) };
	const struct entelea_bytes empty = { 0 }, bad = { NULL, 1 };
	struct entelea_bytes part = { data, 1 };
	uint8_t target[] = { 1, 2, 3, 4 };
	const uint8_t initial[] = { 1, 2, 3, 4 };
	struct entelea_buffer output = { target, sizeof(target) };
	size_t pos = 1;

	CHECK(entelea_bytes_read(input, 3, &pos, &part) == ENTELEA_E_RANGE);
	CHECK(entelea_bytes_read(input, SIZE_MAX, &pos, &part) ==
	      ENTELEA_E_RANGE);
	CHECK(entelea_bytes_read(bad, 0, &pos, &part) == ENTELEA_E_INVALID);
	CHECK(entelea_bytes_read(input, 0, NULL, &part) == ENTELEA_E_INVALID);
	CHECK(entelea_bytes_read(input, 0, &pos, NULL) == ENTELEA_E_INVALID);
	CHECK(pos == 1 && part.data == data && part.size == 1);
	CHECK(!entelea_bytes_read(input, 2, &pos, &part));
	CHECK(part.data == data + 1 && part.size == 2 && pos == 3);
	CHECK(!entelea_bytes_read(input, 0, &pos, &part));
	CHECK(!part.data && !part.size && pos == 3);

	CHECK(entelea_bytes_write(input, output, &pos) == ENTELEA_E_NOMEM);
	CHECK(entelea_bytes_write(bad, output, &pos) == ENTELEA_E_INVALID);
	CHECK(entelea_bytes_write(empty, output, NULL) == ENTELEA_E_INVALID);
	CHECK(pos == 3);
	pos = SIZE_MAX;
	CHECK(entelea_bytes_read(input, 0, &pos, &part) == ENTELEA_E_RANGE);
	CHECK(entelea_bytes_write(empty, output, &pos) == ENTELEA_E_RANGE);
	CHECK(pos == SIZE_MAX && !memcmp(initial, target, sizeof(target)));
	pos = 1;
	CHECK(!entelea_bytes_write(input, output, &pos));
	CHECK(pos == 4 && target[0] == 1 && !memcmp(target + 1, data, 3));
	CHECK(!entelea_bytes_write(empty, output, &pos) && pos == 4);
	output = (struct entelea_buffer){ NULL, 1 };
	pos = 0;
	CHECK(entelea_bytes_write(empty, output, &pos) == ENTELEA_E_INVALID);
	output.capacity = 0;
	CHECK(!entelea_bytes_write(empty, output, &pos) && !pos);
	CHECK(!entelea_bytes_read(empty, 0, &pos, &part) && !pos);
	return true;
}

/* 声明与实际范围独立变化，即使两边同样错误也不能返回相等。 */
static bool digests(void)
{
	uint8_t first_bytes[33] = { 0 }, second_bytes[33] = { 0 };
	const struct entelea_digest_ref ref = { 1, 32, { first_bytes, 32 } };
	const struct entelea_digest_ref invalid[] = {
		{ 0, 32, { second_bytes, 32 } }, { 2, 32,
			{ second_bytes, 32 } },
		{ 1, 31, { second_bytes, 31 } }, { 1, 33,
			{ second_bytes, 33 } },
		{ 1, 32, { second_bytes, 31 } }, { 1, 32,
			{ second_bytes, 33 } },
		{ 1, 31, { second_bytes, 32 } }, { 1, UINT32_MAX,
			{ second_bytes, 32 } },
		{ 1, 32, { NULL, 32 } }, { 1, 32, { NULL, 0 } },
	};
	struct entelea_digest_ref other = { 1, 32, { second_bytes, 32 } };
	bool same = false;
	size_t i;

	CHECK(!entelea_digest_validate(&ref));
	CHECK(!entelea_digest_equal(&ref, &other, &same) && same);
	for (i = 0; i < 32; i++) {
		second_bytes[i] = 1;
		CHECK(!entelea_digest_equal(&ref, &other, &same) && !same);
		second_bytes[i] = 0;
	}
	CHECK(entelea_digest_equal(NULL, &ref, &same) == ENTELEA_E_INVALID);
	CHECK(!same);
	CHECK(entelea_digest_equal(&ref, &ref, NULL) == ENTELEA_E_INVALID);
	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		const struct entelea_digest_ref *bad = &invalid[i];

		same = true;
		CHECK(entelea_digest_validate(bad) == ENTELEA_E_INVALID);
		CHECK(entelea_digest_equal(&ref, bad, &same) ==
		      ENTELEA_E_INVALID && same);
		CHECK(entelea_digest_equal(bad, bad, &same) ==
		      ENTELEA_E_INVALID && same);
	}
	return true;
}

/* 使用固定字节核对端序。每个可能的截断位置都保留旧值与前缀。 */
static bool encoding(void)
{
	const uint8_t bytes[] = {
		0xaa, 1, 2, 3, 4, 5, 6, 7, 8, 0xff, 0xff, 0xff, 0xf7,
	};
	const uint64_t word = UINT64_C(0x0102030405060708);
	struct entelea_bytes input = { bytes, sizeof(bytes) };
	uint8_t data[sizeof(bytes)] = { 0xaa };
	struct entelea_buffer output = { data, sizeof(data) };
	uint64_t value = 11;
	entelea_result_t result = 12;
	size_t pos = 1, size;

	for (size = 1; size < 9; size++) {
		input.size = output.capacity = size;
		CHECK(entelea_read_u64_be(input, &pos, &value) ==
		      ENTELEA_E_RANGE);
		CHECK(entelea_write_u64_be(output, &pos, word) ==
		      ENTELEA_E_NOMEM);
		CHECK(pos == 1 && value == 11 && data[0] == 0xaa);
		CHECK(!memcmp(data + 1, (uint8_t[12]){ 0 }, 12));
	}
	input.size = output.capacity = 9;
	CHECK(!entelea_read_u64_be(input, &pos, &value));
	CHECK(value == word && pos == 9);
	pos = 1;
	CHECK(!entelea_write_u64_be(output, &pos, word));
	CHECK(pos == 9 && !memcmp(data, bytes, 9));
	for (size = 9; size < sizeof(data); size++) {
		input.size = output.capacity = size;
		CHECK(entelea_read_result_be(input, &pos, &result) ==
		      ENTELEA_E_RANGE);
		CHECK(entelea_write_result_be(output, &pos, -9) ==
		      ENTELEA_E_NOMEM);
		CHECK(pos == 9 && result == 12 && !memcmp(data, bytes, 9));
		CHECK(!memcmp(data + 9, (uint8_t[4]){ 0 }, 4));
	}
	input.size = output.capacity = sizeof(data);
	CHECK(!entelea_read_result_be(input, &pos, &result));
	CHECK(result == ENTELEA_E_TIMEOUT && pos == sizeof(data));
	pos = 9;
	CHECK(!entelea_write_result_be(output, &pos, result));
	CHECK(pos == sizeof(data) && !memcmp(data, bytes, sizeof(data)));
	return true;
}

static bool unknown_results(void)
{
	const uint8_t unknown[][4] = {
		{ 0, 0, 0, 2 }, { 0xff, 0xff, 0xff, 0xef },
		{ 0x80, 0, 0, 0 }, { 0x7f, 0xff, 0xff, 0xff },
	};
	const int32_t values[] = { 2, -17, INT32_MIN, INT32_MAX };
	uint8_t data[4] = { 1, 2, 3, 4 };
	struct entelea_buffer output = { data, sizeof(data) };
	struct entelea_bytes input = { data, sizeof(data) };
	entelea_result_t result = ENTELEA_PENDING;
	uint64_t value = 55;
	size_t pos = 0, i;

	for (i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
		input.data = unknown[i];
		CHECK(entelea_read_result_be(input, &pos, &result) ==
		      ENTELEA_E_INVALID);
		CHECK(entelea_write_result_be(output, &pos, values[i]) ==
		      ENTELEA_E_INVALID);
		CHECK(!pos && result == ENTELEA_PENDING);
		CHECK(!memcmp(data, "\x01\x02\x03\x04", 4));
	}
	CHECK(entelea_read_result_be(input, &pos, NULL) == ENTELEA_E_INVALID);
	CHECK(entelea_read_u64_be(input, &pos, NULL) == ENTELEA_E_INVALID);
	CHECK(entelea_read_result_be(input, NULL, &result) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_write_result_be(output, NULL, 0) == ENTELEA_E_INVALID);
	pos = SIZE_MAX;
	CHECK(entelea_write_result_be(output, &pos, 0) == ENTELEA_E_RANGE);
	CHECK(entelea_read_u64_be(input, &pos, &value) == ENTELEA_E_RANGE);
	CHECK(value == 55 && pos == SIZE_MAX && result == ENTELEA_PENDING);
	return true;
}

int main(void)
{
	if (!ranges() || !counters() || !digests() || !encoding() ||
	    !unknown_results())
		return 1;
	puts("PASS: Common counters, borrowed ranges, digests and encoding");
	return 0;
}
