/* SPDX-License-Identifier: Apache-2.0 */
#include <admission_fixture.h>

/*
 * 提交后才注入读取错误，以区分初次获取提交点失败和提交复核失败。
 * 后者即使没有成功应答，也可能已经对恢复方可见。
 */
static entelea_result_t read_head(void *context, unsigned int copy, size_t *out)
{
	struct test_medium *medium = context;

	if (copy > 1 || medium->fault == HEAD_IO)
		return ENTELEA_E_IO;
	if (medium->fault == VERIFY_IO && medium->commits)
		return ENTELEA_E_IO;
	*out = medium->heads[copy];
	return ENTELEA_OK;
}

static entelea_result_t
read_slot(void *context, unsigned int copy, size_t index, uint8_t *out,
	  size_t capacity, size_t *size)
{
	struct test_medium *medium = context;
	struct test_slot *slot;

	if (copy > 1 || (index >= 4 && (!medium->extra || index >= 96)) ||
	    medium->fault == READ_IO)
		return ENTELEA_E_IO;
	slot = index < 4 ? &medium->copies[copy][index] :
		&medium->extra[index - 4][copy];
	if (slot->length > capacity)
		return ENTELEA_E_CORRUPT;
	memcpy(out, slot->data, slot->length);
	*size = slot->length;
	if (medium->fault == BAD_READBACK && copy && slot->length)
		out[0] ^= 1;
	return ENTELEA_OK;
}

/*
 * 同一物理槽分两段暂存。非零偏移代表第二段，可单独模拟
 * 正文写完后关键审计或封印写满。暂存本身不改变已提交条数。
 */
static entelea_result_t stage(void *context, unsigned int copy, size_t index,
			      size_t offset, const uint8_t *data, size_t size)
{
	struct test_medium *medium = context;
	struct test_slot *slot;

	if (copy > 1 || (index >= 4 && (!medium->extra || index >= 96)) ||
	    index != medium->heads[copy])
		return ENTELEA_E_CONFLICT;
	medium->stages++;
	if (medium->fault == NO_WRITE)
		return ENTELEA_E_IO;
	slot = index < 4 ? &medium->copies[copy][index] :
		&medium->extra[index - 4][copy];
	if ((offset && offset != slot->length) || offset > sizeof(slot->data) ||
	    size > sizeof(slot->data) - offset)
		return ENTELEA_E_RANGE;
	if (medium->fault == PARTIAL) {
		slot->length = size / 2;
		memcpy(slot->data, data, slot->length);
		return ENTELEA_E_IO;
	}
	if (offset && medium->fault == AUDIT_FULL)
		return ENTELEA_E_NOMEM;
	if (offset && copy && medium->fault == AUDIT_IO)
		return ENTELEA_E_IO;
	memcpy(slot->data + offset, data, size);
	slot->length = offset + size;
	return ENTELEA_OK;
}

/*
 * 故障位置决定重启后能看见的记录。推进前丢失应答，两份都未提交。
 * 只推进第一个副本会留下冲突。两份都推进后丢失应答则可通过
 * 恢复证明该笔已生效，不能据调用失败再执行一遍。
 */
static entelea_result_t commit(void *context, size_t index)
{
	struct test_medium *medium = context;

	medium->commits++;
	if (medium->heads[0] != index || medium->heads[1] != index)
		return ENTELEA_E_CONFLICT;
	if (medium->fault == LOST_BEFORE_COMMIT)
		return ENTELEA_E_IO;
	if (medium->fault == NO_ADVANCE)
		return ENTELEA_OK;
	medium->heads[0]++;
	if (medium->fault == SPLIT_COMMIT)
		return ENTELEA_E_IO;
	medium->heads[1]++;
	return medium->fault == LOST_AFTER_COMMIT ? ENTELEA_E_IO : ENTELEA_OK;
}

struct entelea_journal test_journal(struct test_medium *medium)
{
	return (struct entelea_journal){
		.context = medium,
		.capacity = 4,
		.head = read_head,
		.read = read_slot,
		.stage = stage,
		.commit = commit,
		.sha256 = test_sha256,
	};
}
