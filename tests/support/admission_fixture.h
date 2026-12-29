/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_ADMISSION_FIXTURE_H
#define ENTELEA_TEST_ADMISSION_FIXTURE_H

#include <admission_vector.h>

#include <entelea/journal.h>

/* 故障只存在于离线介质。每份副本各自保留提交点和暂存尾部。 */
enum test_fault {
	NORMAL,
	HEAD_IO,
	READ_IO,
	NO_WRITE,		/* 未写第一字节 */
	PARTIAL,		/* 第一份主体只写一半 */
	AUDIT_FULL,		/* 关键事件无空间 */
	AUDIT_IO,		/* 另一副本审计写入中断 */
	BAD_READBACK,		/* 提交前读回错误 */
	LOST_BEFORE_COMMIT,	/* 调用提交，但实际没有推进 */
	LOST_AFTER_COMMIT,	/* 双副本已提交，应答丢失 */
	SPLIT_COMMIT,		/* 提交点只有一份推进 */
	NO_ADVANCE,		/* 回调称成功，实际未推进 */
	VERIFY_IO,		/* 已提交，复核提交点时读失败 */
};

struct test_slot {
	size_t length;
	uint8_t data[ENTELEA_JOURNAL_BYTES + 32];
};

struct test_medium {
	enum test_fault fault;
	struct test_slot copies[2][4];
	/* 生命周期用例额外提供 92 对槽，原四槽测试不分配这段空间。 */
	struct test_slot (*extra)[2];
	size_t heads[2];
	size_t stages;
	size_t commits;
};

struct entelea_journal test_journal(struct test_medium *medium);

#endif /* ENTELEA_TEST_ADMISSION_FIXTURE_H */
