/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/admission_audit.h>
#include <entelea/encoding.h>

#include <string.h>

entelea_result_t
entelea_admission_audit_encode(const struct entelea_admission_audit *event,
			       uint8_t out[ENTELEA_ADMISSION_AUDIT_BYTES])
{
	uint8_t data[ENTELEA_ADMISSION_AUDIT_BYTES] = { 1 };
	struct entelea_buffer buffer = { data, sizeof(data) };
	size_t i, offset = 1;

	/* 确认输入有效后再构造字段列表，避免读取空事件。 */
	if (!event || !out || !event->sequence || !event->request_id ||
	    !event->source_id || !event->subject_id ||
	    !event->security_revision ||
	    !entelea_instant_has_clock_id(event->observed) || !event->epoch)
		return ENTELEA_E_INVALID;

	/* 事件格式 1。按固定顺序写八个大端整数，最后写入完整调用摘要。 */
	const uint64_t values[] = {
		event->sequence, event->request_id, event->source_id,
		event->subject_id, event->security_revision,
		event->observed.clock_id, event->observed.ticks, event->epoch,
	};

	/* 先填完整的临时记录。即使字段布局改错，也不交付部分输出。 */
	_Static_assert(1 + sizeof(values) + sizeof(event->call_digest) ==
		       ENTELEA_ADMISSION_AUDIT_BYTES, "audit field count");
	for (i = 0; i < sizeof(values) / sizeof(values[0]); i++)
		if (entelea_write_u64_be(buffer, &offset, values[i]))
			return ENTELEA_E_INVALID;
	memcpy(data + offset, event->call_digest, sizeof(event->call_digest));
	memcpy(out, data, sizeof(data));
	return ENTELEA_OK;
}
