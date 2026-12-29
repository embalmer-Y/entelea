/* SPDX-License-Identifier: Apache-2.0 */
#include "host_diagnostics.h"

#include <stddef.h>

entelea_result_t
entelea_host_diagnostics_bind(struct entelea_host_diagnostics *binding,
			      struct entelea_host_diagnostic_record *record)
{
	if (!binding || !record)
		return ENTELEA_E_INVALID;

	/* 同一宿主再次绑定原记录时，优先报告它已有绑定。 */
	if (binding->record)
		return ENTELEA_E_STATE;
	if (record->bound)
		return ENTELEA_E_BUSY;

	/* 所有检查通过后才开始新一轮。未列出的计数字段均初始化为零。 */
	*record = (struct entelea_host_diagnostic_record){ .bound = true };
	binding->record = record;
	return ENTELEA_OK;
}

entelea_result_t
entelea_host_diagnostics_unbind(struct entelea_host_diagnostics *binding)
{
	if (!binding)
		return ENTELEA_E_INVALID;
	if (!binding->record)
		return ENTELEA_OK;

	/* 留下计数供调用方核对。断开引用后，重复解绑不会影响新借用者。 */
	binding->record->bound = false;
	binding->record = NULL;
	return ENTELEA_OK;
}

/* 达到最大值本身仍然精确。下一次递增才标明统计已无法完整表示。 */
static void increment(struct entelea_host_diagnostic_record *record,
		      uint64_t *counter)
{
	if (*counter == UINT64_MAX)
		record->overflow = true;
	else
		(*counter)++;
}

void entelea_host_diagnostics_note(struct entelea_host_diagnostics *binding,
				   struct entelea_host_event event)
{
	struct entelea_host_diagnostic_record *record = binding->record;
	size_t tail;

	/* 事件由宿主在唯一的状态变化处生成。队列是否有空间不影响计数。 */
	switch (event.kind) {
	case ENTELEA_HOST_HANDOFF:
		increment(record, &record->handoffs);
		break;
	case ENTELEA_HOST_EXECUTED:
		increment(record, &record->executions);
		break;
	case ENTELEA_HOST_RECLAIMED:
		increment(record, &record->reclaims);
		break;
	case ENTELEA_HOST_QUEUED:
		break;
	default:
		/* 未定义的内部事件不占用普通队列，也不冒充已发生的操作。 */
		return;
	}

	if (record->count == ENTELEA_HOST_EVENT_CAPACITY) {
		increment(record, &record->dropped);
		return;
	}
	tail = (record->head + record->count) % ENTELEA_HOST_EVENT_CAPACITY;
	record->events[tail] = event;
	record->count++;
}

entelea_result_t
entelea_host_diagnostics_pop(struct entelea_host_diagnostic_record *record,
			     struct entelea_host_event *out)
{
	if (!record || !out)
		return ENTELEA_E_INVALID;
	if (!record->count)
		return ENTELEA_E_UNAVAILABLE;

	*out = record->events[record->head];
	record->head = (record->head + 1) % ENTELEA_HOST_EVENT_CAPACITY;
	record->count--;
	return ENTELEA_OK;
}
