/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/journal.h>

#include <entelea/digest.h>

#include <string.h>

#define SEAL_SIZE ENTELEA_SHA256_BYTES

/* 存储回调必须同步给出结论，不能把 PENDING 误认为已经提交。 */
static entelea_result_t status(entelea_result_t code)
{
	if (code > 0 || !entelea_result_is_valid(code))
		return ENTELEA_E_IO;
	return code;
}

entelea_result_t entelea_journal_count(const struct entelea_journal *journal,
				       size_t *out)
{
	size_t count[2] = { SIZE_MAX, SIZE_MAX };
	entelea_result_t result;
	unsigned int i;

	if (!journal || !out || !journal->capacity)
		return ENTELEA_E_INVALID;
	if (!journal->head || !journal->read || !journal->stage ||
	    !journal->commit || !journal->sha256)
		return ENTELEA_E_UNAVAILABLE;
	for (i = 0; i < 2; i++) {
		result = status(journal->head(journal->context, i, &count[i]));
		if (result != ENTELEA_OK)
			return result;
		if (count[i] > journal->capacity)
			return ENTELEA_E_CORRUPT;
	}

	/*
	 * 取较小值可能遗失已生效操作，取较大值可能发布未完成事务。
	 * 两个副本不一致时交给上层隔离，不能自行选择提交点。
	 */
	if (count[0] != count[1])
		return ENTELEA_E_CONFLICT;
	*out = count[0];
	return ENTELEA_OK;
}

/*
 * 日志格式只允许整份 SHA-256。调用方已按记录长度切出末尾封印，
 * 不把封印本身纳入计算。相等仅说明内容匹配，不能证明写入来源。
 */
static bool seal_matches(const uint8_t *digest, const uint8_t *seal)
{
	struct entelea_digest_ref calculated = {
		.algorithm_id = ENTELEA_DIGEST_SHA256,
		.byte_length = SEAL_SIZE,
		.bytes = { digest, SEAL_SIZE },
	};
	struct entelea_digest_ref stored = calculated;
	bool same;

	stored.bytes.data = seal;
	return !entelea_digest_equal(&calculated, &stored, &same) && same;
}

/* 暂存核对也走同一路径，但调用者必须先确认序号和提交边界。 */
static entelea_result_t
read_pair(const struct entelea_journal *journal, size_t index,
	  struct entelea_journal_record *out)
{
	struct entelea_journal_record first = { 0 };
	uint8_t data[ENTELEA_JOURNAL_BYTES + SEAL_SIZE], digest[SEAL_SIZE];
	entelea_result_t result;
	unsigned int i;
	size_t size;

	for (i = 0; i < 2; i++) {
		size = 0;
		result = status(journal->read(journal->context, i, index, data,
					sizeof(data), &size));
		if (result != ENTELEA_OK)
			return result;
		if (size <= SEAL_SIZE || size > sizeof(data))
			return ENTELEA_E_CORRUPT;
		size -= SEAL_SIZE;
		result = status(journal->sha256(data, size, digest));
		if (result != ENTELEA_OK)
			return result;
		if (!seal_matches(digest, data + size))
			return ENTELEA_E_CORRUPT;

		/*
		 * 每份副本必须先通过自己的封印检查。两份都合法仍须内容相同，
		 * 否则无法确定哪一笔记录与当前提交点对应。
		 */
		if (!i) {
			first.size = size;
			memcpy(first.data, data, size);
		} else if (first.size != size ||
			   memcmp(first.data, data, size)) {
			return ENTELEA_E_CONFLICT;
		}
	}
	*out = first;
	return ENTELEA_OK;
}

entelea_result_t
entelea_journal_read(const struct entelea_journal *journal, size_t index,
		     struct entelea_journal_record *out)
{
	entelea_result_t result;
	size_t count;

	if (!out)
		return ENTELEA_E_INVALID;
	result = entelea_journal_count(journal, &count);
	if (result != ENTELEA_OK)
		return result;
	if (index >= count)
		return ENTELEA_E_RANGE;
	return read_pair(journal, index, out);
}

static entelea_result_t
stage_pair(const struct entelea_journal *journal, size_t index,
	   const struct entelea_journal_record *record, size_t offset)
{
	uint8_t tail[ENTELEA_JOURNAL_BYTES + SEAL_SIZE];
	size_t length = record->size - offset;
	entelea_result_t result;
	unsigned int i;

	/* 校验值覆盖两段。即使写完回执，审计写满仍不能推进提交点。 */
	memcpy(tail, record->data + offset, length);
	result = status(journal->sha256(record->data, record->size,
					tail + length));
	if (result != ENTELEA_OK)
		return result;
	for (i = 0; i < 2; i++) {
		result = status(journal->stage(journal->context, i, index, 0,
					 record->data, offset));
		if (result != ENTELEA_OK)
			return result;
		result = status(journal->stage(journal->context,
					       i, index, offset,
					 tail, length + SEAL_SIZE));
		if (result != ENTELEA_OK)
			return result;
	}
	return ENTELEA_OK;
}

entelea_result_t
entelea_journal_append(const struct entelea_journal *journal, size_t index,
		       const struct entelea_journal_record *record,
		       size_t critical_offset, bool *uncertain)
{
	struct entelea_journal_record staged;
	entelea_result_t result;
	size_t count;

	if (!uncertain)
		return ENTELEA_E_INVALID;
	*uncertain = false;
	if (!record || record->size > ENTELEA_JOURNAL_BYTES ||
	    !critical_offset || critical_offset >= record->size)
		return ENTELEA_E_INVALID;
	result = entelea_journal_count(journal, &count);
	if (result != ENTELEA_OK)
		return result;
	if (index != count)
		return ENTELEA_E_CONFLICT;
	if (count == journal->capacity)
		return ENTELEA_E_NOMEM;
	result = stage_pair(journal, index, record, critical_offset);
	if (result != ENTELEA_OK)
		return result;

	/*
	 * 回读比较覆盖正文与关键审计。尚未移动提交点，
	 * 任何暂存或回读错误都不能使这笔候选对普通读取可见。
	 */
	result = read_pair(journal, index, &staged);
	if (result != ENTELEA_OK)
		return result;
	if (staged.size != record->size ||
	    memcmp(staged.data, record->data, staged.size))
		return ENTELEA_E_CORRUPT;

	/* 从此刻起，调用失败也可能已经发布。保留不确定性直至恢复。 */
	*uncertain = true;
	result = status(journal->commit(journal->context, index));
	if (result != ENTELEA_OK)
		return result;
	result = entelea_journal_count(journal, &count);
	if (result != ENTELEA_OK)
		return result;
	if (count != index + 1)
		return ENTELEA_E_IO;
	*uncertain = false;
	return ENTELEA_OK;
}
