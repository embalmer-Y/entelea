/* SPDX-License-Identifier: Apache-2.0 */
#include "admission_internal.h"

#include <entelea/admission_audit.h>

#include <string.h>

/*
 * 头部依次为记录版本、回执三字段、十七个大端整数。中间是规范
 * CBOR，末尾是独立审计投影。存储层另加校验，结构体不直接落盘。
 */
#define HEADER (4 + 17 * 8)
#define AUDIT ENTELEA_ADMISSION_AUDIT_BYTES

_Static_assert(HEADER + ENTELEA_CALL_MAX_BYTES + AUDIT <= ENTELEA_JOURNAL_BYTES,
	       "admission record exceeds journal bound");

static void write_word(uint8_t *data, uint64_t value)
{
	size_t i;

	for (i = 8; i; i--) {
		data[i - 1] = (uint8_t)value;
		value >>= 8;
	}
}

static uint64_t read_word(const uint8_t *data)
{
	uint64_t value = 0;
	size_t i;

	for (i = 0; i < 8; i++)
		value = (value << 8) | data[i];
	return value;
}

/*
 * 审计与初始回执共享请求号、来源和同一笔物理序号。
 * 恢复时用已解析的受理字段重新构造审计字节，核对两者归属。
 */
static entelea_result_t
audit_bytes(const struct entelea_admission_entry *e, size_t index,
	    const uint8_t digest[32], uint8_t *out)
{
	struct entelea_admission_audit audit = {
		.sequence = index + 1,
		.request_id = e->receipt.request_id,
		.source_id = e->receipt.source_id,
		.subject_id = e->owner.subject_id,
		.security_revision = e->owner.security_revision,
		.observed = e->observed,
		.epoch = e->timebase.epoch,
	};

	memcpy(audit.call_digest, digest, sizeof(audit.call_digest));
	return entelea_admission_audit_encode(&audit, out);
}

entelea_result_t
entelea_admission_store(const struct entelea_journal *journal, size_t index,
			const struct entelea_admission_entry *e,
			const struct entelea_call_bytes *bytes,
			const uint8_t digest[32], bool *uncertain)
{
	const struct entelea_principal *p = &e->owner;

	/*
	 * 索引从零开始，账本序号从一开始。每项独立按大端编码，
	 * 不能把这个便于排列字段的主机数组直接写入介质。
	 */
	const uint64_t words[] = {
		index + 1, e->receipt.request_id, e->receipt.source_id,
		p->device_id, p->subject_id, p->instance_id, p->generation,
		p->credential_revision, p->security_revision,
		p->revocation_epoch, p->scope_id, e->observed.clock_id,
		e->observed.ticks, e->timebase.epoch,
		e->timebase.ticks_per_second,
		e->call.budget.cpu_us, e->call.budget.memory_bytes,
	};
	struct entelea_journal_record record;
	size_t i, offset = HEADER + bytes->size;
	entelea_result_t result;

	_Static_assert(sizeof(words) == HEADER - 4, "record field count");
	record.data[0] = 1;
	record.data[1] = (uint8_t)e->receipt.state;
	record.data[2] = (uint8_t)e->receipt.result;
	record.data[3] = (uint8_t)e->receipt.effect;
	for (i = 0; i < sizeof(words) / sizeof(words[0]); i++)
		write_word(record.data + 4 + i * 8, words[i]);
	memcpy(record.data + HEADER, bytes->data, bytes->size);
	result = audit_bytes(e, index, digest, record.data + offset);
	if (result != ENTELEA_OK)
		return result;
	record.size = offset + AUDIT;
	return entelea_journal_append(journal, index, &record, offset,
				      uncertain);
}

static entelea_result_t
read_header(const uint8_t *data, size_t index,
	    const struct entelea_broker_storage *storage,
	    struct entelea_admission_entry *e)
{
	struct entelea_principal *p = &e->owner;
	uint64_t words[17];
	size_t i;

	/* 此版本只表示受理。未知状态不能当作较早的 ACCEPTED 恢复。 */
	if (data[0] != 1 || data[1] != ENTELEA_RECEIPT_STATE_ACCEPTED ||
	    data[2] != ENTELEA_PENDING ||
	    data[3] != ENTELEA_RECEIPT_EFFECT_NONE)
		return ENTELEA_E_CORRUPT;
	for (i = 0; i < 17; i++) {
		words[i] = read_word(data + 4 + i * 8);
		/* 只有时点的 ticks 允许为零。 */
		if (!words[i] && i != 12)
			return ENTELEA_E_CORRUPT;
	}
	if (words[0] != index + 1 || words[2] != storage->source_id ||
	    words[3] != storage->device_id)
		return ENTELEA_E_CONFLICT;
	if (words[1] != e->call.request.request_id ||
	    words[3] != e->call.target.device ||
	    words[4] != e->call.requester ||
	    words[11] > UINT32_MAX || words[15] != e->call.budget.cpu_us ||
	    words[16] != e->call.budget.memory_bytes)
		return ENTELEA_E_CORRUPT;

	p->device_id = words[3];
	p->subject_id = words[4];
	p->instance_id = words[5];
	p->generation = words[6];
	p->credential_revision = words[7];
	p->security_revision = words[8];
	p->revocation_epoch = words[9];
	p->scope_id = words[10];
	e->observed.clock_id = (uint32_t)words[11];
	e->observed.ticks = words[12];
	e->timebase.clock_id = e->observed.clock_id;
	e->timebase.epoch = words[13];
	e->timebase.ticks_per_second = words[14];
	e->timebase.valid = true;
	return entelea_action_receipt_init(words[1], words[2], &e->receipt);
}

entelea_result_t
entelea_admission_load(const struct entelea_broker_storage *storage,
		       size_t index, struct entelea_admission_entry *out)
{
	const struct entelea_journal *journal = storage->journal;
	struct entelea_admission_entry e = { 0 };
	struct entelea_journal_record record;
	uint8_t digest[32], audit[AUDIT];
	entelea_result_t result;
	size_t length;

	result = entelea_journal_read(journal, index, &record);
	if (result != ENTELEA_OK)
		return result;
	if (record.size <= HEADER + AUDIT)
		return ENTELEA_E_CORRUPT;

	/*
	 * 先验证两个固定区段都在记录中，再相减取得中间的消息长度。
	 * 否则损坏的短记录会使无符号减法回绕。
	 */
	length = record.size - HEADER - AUDIT;
	result = entelea_action_envelope_decode(record.data + HEADER, length,
						&e.call);
	if (result != ENTELEA_OK || !e.call.approval || !e.call.permit)
		return ENTELEA_E_CORRUPT;
	result = read_header(record.data, index, storage, &e);
	if (result != ENTELEA_OK)
		return result;

	/* 重建时检查原受理时点，不拿重启后的时钟替换它。 */
	result = entelea_action_deadline_check(e.call.request.deadline,
					       &e.timebase, e.observed,
					       &e.timebase, &e.timebase);
	if (result != ENTELEA_OK)
		return ENTELEA_E_CORRUPT;
	result = journal->sha256(record.data + HEADER, length, digest);
	if (result != ENTELEA_OK)
		return ENTELEA_E_IO;
	if (audit_bytes(&e, index, digest, audit) != ENTELEA_OK ||
	    memcmp(audit, record.data + HEADER + length, AUDIT))
		return ENTELEA_E_CORRUPT;
	result = journal->sha256(e.call.arguments, sizeof(e.call.arguments),
				 digest);
	if (result != ENTELEA_OK)
		return ENTELEA_E_IO;
	if (memcmp(e.call.arguments_digest, digest, sizeof(digest)))
		return ENTELEA_E_CORRUPT;
	*out = e;
	return ENTELEA_OK;
}
