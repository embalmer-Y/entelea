/* SPDX-License-Identifier: Apache-2.0 */
#include "runtime_internal.h"

#include <entelea/action_request.h>
#include <entelea/counter.h>
#include <string.h>

/* 清除槽后序号归零，原标识不能借物理位置命中新任务。 */
struct entelea_local_slot *
host_lookup(struct entelea_host_runtime *runtime,
	    struct entelea_task_id task_id)
{
	size_t i;

	if (!task_id.sequence || task_id.generation != runtime->generation)
		return NULL;
	for (i = 0; i < ENTELEA_LOCAL_SLOTS; i++)
		if (runtime->slots[i].id.sequence == task_id.sequence)
			return &runtime->slots[i];
	return NULL;
}

void host_event(struct entelea_host_runtime *runtime,
		struct entelea_local_slot *slot,
		enum entelea_host_event_kind kind, entelea_result_t result,
		entelea_instant_t observed)
{
	const struct entelea_host_event event = {
		.id = slot->id, .kind = kind, .observed = observed,
		.time_valid = entelea_instant_has_clock_id(observed),
		.result = result, .occupied = kind != ENTELEA_HOST_RECLAIMED,
	};

	entelea_host_diagnostics_note(&runtime->diagnostics, event);
}

/* 交接前没有异步借用。交接后只有合并可信报告才能置 RELEASED。 */
void host_reclaim(struct entelea_host_runtime *runtime,
		  struct entelea_local_slot *slot,
		  entelea_instant_t observed)
{
	if (!entelea_host_reclaimable(&slot->task))
		return;
	host_event(runtime, slot, ENTELEA_HOST_RECLAIMED,
		   slot->task.result, observed);
	*slot = (struct entelea_local_slot){ 0 };
}

/*
 * 只按数量留出一份短时、两份普通容量。等待消费也计入，避免覆盖
 * 已经结束但尚未取走的结果。不因槽号固定用途或搬动在途输入。
 */
static struct entelea_local_slot *
vacancy(struct entelea_host_runtime *runtime, bool brief)
{
	struct entelea_local_slot *empty = NULL;
	size_t i, used = 0;

	for (i = 0; i < ENTELEA_LOCAL_SLOTS; i++) {
		struct entelea_local_slot *slot = &runtime->slots[i];

		if (!slot->id.sequence)
			empty = slot;
		else if (slot->operation->brief == brief)
			used++;
	}
	return used < (brief ? 2U : 3U) ? empty : NULL;
}

static const struct entelea_local_operation *
lookup_operation(const struct entelea_runtime_config *config,
		 uint32_t operation_id)
{
	size_t i;

	for (i = 0; i < config->count; i++)
		if (config->operations[i].id == operation_id)
			return &config->operations[i];
	return NULL;
}

entelea_result_t
entelea_host_runtime_submit(struct entelea_host_runtime *runtime,
			    uint32_t operation_id,
			    struct entelea_task_input input,
			    entelea_instant_t deadline,
			    const struct entelea_timebase *saved,
			    struct entelea_task_id *out)
{
	struct entelea_host_task task = {
		.deadline = deadline, .phase = ENTELEA_TASK_QUEUED,
		.result = ENTELEA_PENDING, .executor_result = ENTELEA_PENDING,
	};
	const struct entelea_local_operation *operation;
	struct entelea_local_slot *slot;
	entelea_instant_t now;
	entelea_result_t rc;
	uint64_t next;

	if (!runtime || !operation_id || !out ||
	    !entelea_task_input_is_valid(input) ||
	    !entelea_action_deadline_is_valid(deadline))
		return ENTELEA_E_INVALID;
	if (!host_try(&runtime->gate))
		return ENTELEA_E_BUSY;
	if (runtime->state != ENTELEA_HOST_READY)
		return host_leave(&runtime->gate, ENTELEA_E_STATE);
	operation = lookup_operation(&runtime->config, operation_id);
	if (!operation)
		return host_leave(&runtime->gate, ENTELEA_E_UNSUPPORTED);
	if (input.size < operation->input_min ||
	    input.size > operation->input_max)
		return host_leave(&runtime->gate, ENTELEA_E_RANGE);
	slot = vacancy(runtime, operation->brief);
	if (!slot)
		return host_leave(&runtime->gate, ENTELEA_E_BUSY);

	rc = entelea_counter_next(runtime->sequence, &next);
	if (rc)
		return host_leave(&runtime->gate, rc);
	if (!entelea_instant_is_zero(deadline)) {
		if (!saved)
			return host_leave(&runtime->gate,
					  ENTELEA_E_UNAVAILABLE);
		task.deadline_saved = *saved;
	}
	rc = entelea_host_deadline(&runtime->clock, &task,
				   runtime->config.current, &now);
	if (rc)
		return host_leave(&runtime->gate, rc);

	/* 此后无失败点。序号随完整副本一起发布。 */
	slot->task = task;
	slot->operation = operation;
	slot->size = input.size;
	if (input.size)
		memcpy(slot->input, input.data, input.size);
	runtime->sequence = next;
	slot->id = (struct entelea_task_id){ runtime->generation, next };
	*out = slot->id;
	host_event(runtime, slot, ENTELEA_HOST_QUEUED, ENTELEA_PENDING, now);
	return host_leave(&runtime->gate, ENTELEA_OK);
}

/* 仅成功时把入口锁交给调用者。 */
static entelea_result_t acquire(struct entelea_host_runtime *runtime,
				struct entelea_task_id task_id,
				struct entelea_local_slot **out)
{
	if (!runtime || !task_id.generation || !task_id.sequence)
		return ENTELEA_E_INVALID;
	if (!host_try(&runtime->gate))
		return ENTELEA_E_BUSY;
	if (!host_active(runtime))
		return host_leave(&runtime->gate, ENTELEA_E_STATE);
	*out = host_lookup(runtime, task_id);
	if (!*out)
		return host_leave(&runtime->gate, ENTELEA_E_STALE);
	return ENTELEA_OK;
}

entelea_result_t
entelea_host_runtime_query(struct entelea_host_runtime *runtime,
			   struct entelea_task_id task_id,
			   struct entelea_task_output output,
			   struct entelea_local_status *out)
{
	struct entelea_local_slot *slot;
	struct entelea_host_task *task;
	entelea_result_t rc;
	size_t written = 0;

	if (!out || !entelea_task_output_is_valid(output))
		return ENTELEA_E_INVALID;
	rc = acquire(runtime, task_id, &slot);
	if (rc)
		return rc;
	task = &slot->task;
	if (task->delivery == ENTELEA_TASK_ACKED ||
	    task->delivery == ENTELEA_TASK_ABANDONED)
		return host_leave(&runtime->gate, ENTELEA_E_STATE);
	if (task->result == ENTELEA_OK) {
		struct entelea_task_input bytes = {
			.data = slot->output, .size = slot->length,
		};

		rc = entelea_task_buffer_write(bytes, output, &written);
		if (rc)
			return host_leave(&runtime->gate, rc);
	}
	*out = (struct entelea_local_status){
		.result = task->result, .length = written,
		.execution_known = task->execution_known,
		.execution_count = task->execution_count,
		.released = task->phase == ENTELEA_TASK_RELEASED,
	};
	if (task->result != ENTELEA_PENDING)
		task->delivery = ENTELEA_TASK_READ;
	return host_leave(&runtime->gate, ENTELEA_OK);
}

static entelea_result_t consume(struct entelea_host_runtime *runtime,
				struct entelea_task_id task_id, bool abandon)
{
	struct entelea_local_slot *slot;
	entelea_result_t rc = acquire(runtime, task_id, &slot);

	if (rc)
		return rc;
	if (abandon) {
		if (slot->task.delivery == ENTELEA_TASK_ACKED)
			return host_leave(&runtime->gate, ENTELEA_E_STATE);
		slot->task.delivery = ENTELEA_TASK_ABANDONED;
	} else {
		if (slot->task.delivery != ENTELEA_TASK_READ &&
		    slot->task.delivery != ENTELEA_TASK_ACKED)
			return host_leave(&runtime->gate, ENTELEA_E_STATE);
		slot->task.delivery = ENTELEA_TASK_ACKED;
	}
	host_reclaim(runtime, slot, (entelea_instant_t){ 0 });
	return host_leave(&runtime->gate, ENTELEA_OK);
}

entelea_result_t entelea_host_runtime_ack(struct entelea_host_runtime *runtime,
					  struct entelea_task_id task_id)
{
	return consume(runtime, task_id, false);
}

entelea_result_t
entelea_host_runtime_abandon(struct entelea_host_runtime *runtime,
			     struct entelea_task_id task_id)
{
	return consume(runtime, task_id, true);
}

entelea_result_t
entelea_host_runtime_cancel(struct entelea_host_runtime *runtime,
			    struct entelea_task_id task_id)
{
	struct entelea_local_slot *slot;
	entelea_result_t rc = acquire(runtime, task_id, &slot);

	if (rc)
		return rc;
	/* 只固定调用方结论。回调可能正在锁外执行，停止交给唯一推进者。 */
	if (slot->task.result == ENTELEA_PENDING) {
		if (slot->task.phase == ENTELEA_TASK_QUEUED) {
			slot->task.result = runtime->closing ?
				ENTELEA_E_NOT_SENT :
					 ENTELEA_E_CANCELLED;
			slot->task.phase = ENTELEA_TASK_RELEASED;
			host_reclaim(runtime, slot, (entelea_instant_t){ 0 });
		} else {
			slot->task.result = ENTELEA_E_CANCELLED;
		}
	}
	return host_leave(&runtime->gate, ENTELEA_OK);
}
