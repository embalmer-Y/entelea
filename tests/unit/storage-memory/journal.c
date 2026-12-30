/* SPDX-License-Identifier: Apache-2.0 */
#include <admission_fixture.h>

#include <entelea/admission_audit.h>

/* 同步回调违规返回待处理。任何未写入的摘要都不得继续使用。 */
static entelea_result_t pending(const uint8_t *data, size_t size,
				uint8_t out[32])
{
	(void)data;
	(void)size;
	(void)out;
	return ENTELEA_PENDING;
}

static bool check_journal(void)
{
	struct test_medium m = { 0 };
	struct entelea_journal j = test_journal(&m);
	struct entelea_journal_record r = { .size = 3, .data = { 1, 2, 3 } };
	struct entelea_journal_record out = { .size = 777 };
	size_t count = 19;
	bool uncertain;

	j.capacity = 1;
	CHECK(entelea_journal_count(NULL, &count) == ENTELEA_E_INVALID);
	CHECK(count == 19);
	CHECK(entelea_journal_read(&j, 0, &out) == ENTELEA_E_RANGE);
	CHECK(entelea_journal_append(&j, 0, &r, 3, &uncertain) ==
	      ENTELEA_E_INVALID);
	CHECK(!uncertain && !m.stages);
	CHECK(entelea_journal_read(&j, 0, NULL) == ENTELEA_E_INVALID);
	CHECK(entelea_journal_append(&j, 0, &r, 2, NULL) == ENTELEA_E_INVALID);
	j.sha256 = pending;
	CHECK(entelea_journal_append(&j, 0, &r, 2, &uncertain) ==
	      ENTELEA_E_IO);
	CHECK(!uncertain && !m.stages);
	j.sha256 = test_sha256;
	m.fault = PARTIAL;
	CHECK(entelea_journal_append(&j, 0, &r, 2, &uncertain) ==
	      ENTELEA_E_IO);
	CHECK(!uncertain && !m.commits);
	CHECK(entelea_journal_read(&j, 0, &out) == ENTELEA_E_RANGE);
	CHECK(out.size == 777);

	/* 覆盖暂存尾部可以成功。重新覆盖已提交的槽则必须失败。 */
	m.fault = NORMAL;
	CHECK(entelea_journal_append(&j, 0, &r, 2, &uncertain) == ENTELEA_OK);
	CHECK(!uncertain && m.commits == 1);
	CHECK(entelea_journal_read(&j, 0, &out) == ENTELEA_OK);
	CHECK(out.size == r.size && !memcmp(r.data, out.data, r.size));
	CHECK(entelea_journal_append(&j, 0, &r, 2, &uncertain) ==
	      ENTELEA_E_CONFLICT);
	CHECK(entelea_journal_append(&j, 1, &r, 2, &uncertain) ==
	      ENTELEA_E_NOMEM);
	CHECK(!uncertain && m.commits == 1);

	/* 同样的缺失不能伪装成空账本。 */
	m.fault = READ_IO;
	CHECK(entelea_journal_read(&j, 0, &out) == ENTELEA_E_IO);
	m.fault = NORMAL;
	j.sha256 = pending;
	CHECK(entelea_journal_read(&j, 0, &out) == ENTELEA_E_IO);
	j.sha256 = test_sha256;
	m.fault = HEAD_IO;
	CHECK(entelea_journal_read(&j, 0, &out) == ENTELEA_E_IO);
	CHECK(entelea_journal_append(&j, 1, &r, 2, &uncertain) ==
	      ENTELEA_E_IO);
	CHECK(!uncertain && m.commits == 1);
	CHECK(entelea_journal_count(&j, &count) == ENTELEA_E_IO && count == 19);
	m.fault = NORMAL;

	/*
	 * 容量仅一条。计数 2 本身越界，计数 0 虽合法却与另一份不一致。
	 * 分别期望记录损坏和副本冲突，不能一律退回较短的前缀。
	 */
	m.heads[1] = 2;
	CHECK(entelea_journal_count(&j, &count) == ENTELEA_E_CORRUPT);
	m.heads[1] = 0;
	CHECK(entelea_journal_count(&j, &count) == ENTELEA_E_CONFLICT);
	m.heads[1] = 1;
	m.copies[0][0].length = 1;
	CHECK(entelea_journal_read(&j, 0, &out) == ENTELEA_E_CORRUPT);
	CHECK(out.size == 3 && out.data[2] == 3);
	j.commit = NULL;
	CHECK(entelea_journal_count(&j, &count) == ENTELEA_E_UNAVAILABLE);
	return true;
}

/*
 * 按固定偏移检查版本、八个大端整数和摘要首尾。零刻度合法；
 * 标识无效时要保留上次成功编码的完整事件。
 */
static bool check_audit(void)
{
	struct entelea_admission_audit event = {
		.sequence = 1, .request_id = 41, .source_id = 7,
		.subject_id = 31, .security_revision = 35,
		.observed = { 7, 0 }, .epoch = 3,
		.call_digest = { 0xab },
	};
	/* 预期值不调用被测编码器。未显式列出的高字节和尾部均为零。 */
	const uint8_t expected[97] = {
		[0] = 1, [8] = 1, [16] = 41, [24] = 7, [32] = 31,
		[40] = 35, [48] = 7, [64] = 3, [65] = 0xab,
	};
	uint8_t bytes[ENTELEA_ADMISSION_AUDIT_BYTES];

	_Static_assert(sizeof(bytes) == sizeof(expected), "audit width");

	CHECK(entelea_admission_audit_encode(&event, bytes) == ENTELEA_OK);
	CHECK(bytes[0] == 1 && bytes[8] == 1 && bytes[16] == 41);
	CHECK(bytes[24] == 7 && bytes[32] == 31 && bytes[40] == 35);
	CHECK(bytes[48] == 7 && bytes[56] == 0 && bytes[64] == 3);
	CHECK(bytes[65] == 0xab && bytes[96] == 0);
	CHECK(!memcmp(bytes, expected, sizeof(bytes)));
	event.source_id = 0;
	CHECK(entelea_admission_audit_encode(&event, bytes) ==
	      ENTELEA_E_INVALID);
	CHECK(bytes[24] == 7);
	CHECK(!memcmp(bytes, expected, sizeof(bytes)));
	return true;
}

int main(void)
{
	return check_journal() && check_audit() ? 0 : 1;
}
