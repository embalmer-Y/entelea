/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/admission_audit.h>

#include <string.h>

entelea_result_t
entelea_admission_audit_encode(const struct entelea_admission_audit *event,
			       uint8_t out[ENTELEA_ADMISSION_AUDIT_BYTES])
{
	size_t i, j, offset = 1;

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

	out[0] = 1;
	for (i = 0; i < sizeof(values) / sizeof(values[0]); i++)
		for (j = 8; j; j--)
			out[offset++] = (uint8_t)(values[i] >> (8 * (j - 1)));
	memcpy(out + offset, event->call_digest, sizeof(event->call_digest));
	return ENTELEA_OK;
}
