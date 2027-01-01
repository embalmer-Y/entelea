/* SPDX-License-Identifier: Apache-2.0 */
#include "admission_internal.h"

#include <entelea/admission_audit.h>
#include <entelea/encoding.h>

#include <string.h>

/*
 * 头部依次为记录版本、回执三字段、十七个大端整数。中间是规范
 * CBOR，末尾是独立审计投影。存储层另加校验，结构体不直接落盘。
 */
#define HEADER (4 + 17 * 8)
#define AUDIT ENTELEA_ADMISSION_AUDIT_BYTES

_Static_assert(HEADER + ENTELEA_CALL_MAX_BYTES + AUDIT <= ENTELEA_JOURNAL_BYTES,
	       "admission record exceeds journal bound");

/*
 * 审计与初始回执共享请求号、来源和同一笔物理序号。
 * 恢复时用已解析的受理字段重新构造审计字节，核对两者归属。
 */
static entelea_result_t
audit_bytes(const struct entelea_admission_entry *entry, size_t index,
	    const uint8_t digest[32], uint8_t *out)
{
	struct entelea_admission_audit audit = {
		.sequence = index + 1,
		.request_id = entry->receipt.request_id,
		.source_id = entry->receipt.source_id,
		.subject_id = entry->owner.subject_id,
		.security_revision = entry->owner.security_revision,
		.observed = entry->observed,
		.epoch = entry->timebase.epoch,
	};

	memcpy(audit.call_digest, digest, sizeof(audit.call_digest));
	return entelea_admission_audit_encode(&audit, out);
}

entelea_result_t
entelea_admission_store(const struct entelea_journal *journal, size_t index,
			const struct entelea_admission_entry *entry,
			const struct entelea_call_bytes *bytes,
			const uint8_t digest[32], bool *uncertain)
{
	const struct entelea_principal *owner = &entry->owner;

	/*
	 * 索引从零开始，账本序号从一开始。每项独立按大端编码，
	 * 不能把这个便于排列字段的主机数组直接写入介质。
	 */
	const uint64_t words[] = {
		index + 1, entry->receipt.request_id, entry->receipt.source_id,
		owner->device_id, owner->subject_id, owner->instance_id,
			owner->generation,
		owner->credential_revision, owner->security_revision,
		owner->revocation_epoch, owner->scope_id,
			entry->observed.clock_id,
		entry->observed.ticks, entry->timebase.epoch,
		entry->timebase.ticks_per_second,
		entry->call.budget.cpu_us, entry->call.budget.memory_bytes,
	};
	struct entelea_journal_record record;
	struct entelea_buffer header = { record.data, HEADER };
	size_t i, pos = 4, offset = HEADER + bytes->size;
	entelea_result_t result;

	_Static_assert(sizeof(words) == HEADER - 4, "record field count");
	record.data[0] = 1;
	record.data[1] = (uint8_t)entry->receipt.state;
	record.data[2] = (uint8_t)entry->receipt.result;
	record.data[3] = (uint8_t)entry->receipt.effect;
	for (i = 0; i < sizeof(words) / sizeof(words[0]); i++)
		if (entelea_write_u64_be(header, &pos, words[i]))
			return ENTELEA_E_RANGE;
	memcpy(record.data + HEADER, bytes->data, bytes->size);
	result = audit_bytes(entry, index, digest, record.data + offset);
	if (result != ENTELEA_OK)
		return result;
	record.size = offset + AUDIT;
	return entelea_journal_append(journal, index, &record, offset,
				      uncertain);
}

static entelea_result_t
read_header(const uint8_t *data, size_t index,
	    const struct entelea_broker_storage *storage,
	    struct entelea_admission_entry *entry)
{
	struct entelea_principal *owner = &entry->owner;
	struct entelea_bytes header = { data, HEADER };
	uint64_t words[17];
	size_t i, pos = 4;

	/* 此版本只表示受理。未知状态不能当作较早的 ACCEPTED 恢复。 */
	if (data[0] != 1 || data[1] != ENTELEA_RECEIPT_STATE_ACCEPTED ||
	    data[2] != ENTELEA_PENDING ||
	    data[3] != ENTELEA_RECEIPT_EFFECT_NONE)
		return ENTELEA_E_CORRUPT;
	for (i = 0; i < 17; i++) {
		if (entelea_read_u64_be(header, &pos, &words[i]))
			return ENTELEA_E_CORRUPT;
		/* 只有时点的 ticks 允许为零。 */
		if (!words[i] && i != 12)
			return ENTELEA_E_CORRUPT;
	}
	if (words[0] != index + 1 || words[2] != storage->source_id ||
	    words[3] != storage->device_id)
		return ENTELEA_E_CONFLICT;
	if (words[1] != entry->call.request.request_id ||
	    words[3] != entry->call.target.device ||
	    words[4] != entry->call.requester ||
	    words[11] > UINT32_MAX || words[15] != entry->call.budget.cpu_us ||
	    words[16] != entry->call.budget.memory_bytes)
		return ENTELEA_E_CORRUPT;

	owner->device_id = words[3];
	owner->subject_id = words[4];
	owner->instance_id = words[5];
	owner->generation = words[6];
	owner->credential_revision = words[7];
	owner->security_revision = words[8];
	owner->revocation_epoch = words[9];
	owner->scope_id = words[10];
	entry->observed.clock_id = (uint32_t)words[11];
	entry->observed.ticks = words[12];
	entry->timebase.clock_id = entry->observed.clock_id;
	entry->timebase.epoch = words[13];
	entry->timebase.ticks_per_second = words[14];
	entry->timebase.valid = true;
	return entelea_action_receipt_init(words[1], words[2], &entry->receipt);
}

entelea_result_t
entelea_admission_load(const struct entelea_broker_storage *storage,
		       size_t index, struct entelea_admission_entry *out)
{
	const struct entelea_journal *journal = storage->journal;
	struct entelea_admission_entry entry = { 0 };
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
						&entry.call);
	if (result != ENTELEA_OK || !entry.call.approval || !entry.call.permit)
		return ENTELEA_E_CORRUPT;
	result = read_header(record.data, index, storage, &entry);
	if (result != ENTELEA_OK)
		return result;

	/* 重建时检查原受理时点，不拿重启后的时钟替换它。 */
	result = entelea_action_deadline_check(entry.call.request.deadline,
					       &entry.timebase, entry.observed,
					       &entry.timebase,
					       &entry.timebase);
	if (result != ENTELEA_OK)
		return ENTELEA_E_CORRUPT;
	result = journal->sha256(record.data + HEADER, length, digest);
	if (result != ENTELEA_OK)
		return ENTELEA_E_IO;
	if (audit_bytes(&entry, index, digest, audit) != ENTELEA_OK ||
	    memcmp(audit, record.data + HEADER + length, AUDIT))
		return ENTELEA_E_CORRUPT;
	result = journal->sha256(entry.call.arguments,
				 sizeof(entry.call.arguments),
				 digest);
	if (result != ENTELEA_OK)
		return ENTELEA_E_IO;
	if (memcmp(entry.call.arguments_digest, digest, sizeof(digest)))
		return ENTELEA_E_CORRUPT;
	*out = entry;
	return ENTELEA_OK;
}
