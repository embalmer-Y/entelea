/* SPDX-License-Identifier: Apache-2.0 */
#include "host_lifecycle.h"

#include <entelea/action_request.h>

#include <string.h>

/* 单槽宿主最后分配的序号就是当前任务的序号。只在占槽时取用。 */
static struct entelea_task_id active_id(const struct entelea_host *host)
{
	return (struct entelea_task_id){
		.generation = host->generation,
		.sequence = host->sequence,
	};
}

static entelea_result_t check_id(const struct entelea_host *host,
				 struct entelea_task_id id)
{
	if (!host || !id.generation || !id.sequence)
		return ENTELEA_E_INVALID;

	/* 即使编号还没变，回收后的重复通知也不能操作已空的槽。 */
	if (host->slot.state != ENTELEA_TASK_SLOT_OCCUPIED ||
	    id.generation != host->generation || id.sequence != host->sequence)
		return ENTELEA_E_STALE;

	return ENTELEA_OK;
}

static entelea_result_t check_deadline(struct entelea_host_clock *clock,
				       const struct entelea_host_task *task,
				       const struct entelea_timebase *current)
{
	entelea_instant_t now;
	entelea_result_t result;

	if (entelea_instant_is_zero(task->deadline))
		return ENTELEA_OK;

	/* 取样前后都要核对映射，来源即使返回相同刻度也可能换过起点。 */
	result = entelea_instant_check_timebase(clock->sample, &clock->timebase,
						current);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_clock_read(&clock->source, &now);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_clock_check_progress(clock->sample, &clock->timebase,
					      now, current);
	if (result != ENTELEA_OK)
		return result;

	/* 即使期限已经耗尽，这次有效读数仍是下一次检查回退的依据。 */
	clock->sample = now;
	return entelea_action_deadline_check(task->deadline,
					     &task->deadline_saved, now,
					     &clock->timebase, current);
}

entelea_result_t
entelea_host_submit(struct entelea_host *host, struct entelea_task_input input,
		    entelea_instant_t deadline,
		    const struct entelea_timebase *deadline_saved,
		    const struct entelea_timebase *current,
		    struct entelea_task_id *out)
{
	struct entelea_host_task next = {
		.deadline = deadline,
		.phase = ENTELEA_TASK_QUEUED,
		.delivery = ENTELEA_TASK_UNREAD,
		.result = ENTELEA_PENDING,
	};
	entelea_result_t result;

	if (!host || !out || !entelea_action_deadline_is_valid(deadline))
		return ENTELEA_E_INVALID;
	result = entelea_task_input_check_size(input, sizeof(host->slot.input));
	if (result != ENTELEA_OK)
		return result;
	if (host->state != ENTELEA_HOST_READY)
		return ENTELEA_E_STATE;
	if (host->slot.state == ENTELEA_TASK_SLOT_OCCUPIED)
		return ENTELEA_E_BUSY;
	if (host->slot.state != ENTELEA_TASK_SLOT_EMPTY)
		return ENTELEA_E_STATE;

	/* 没有查询接口就无法消除交接应答丢失后的不确定性。 */
	if (!host->tasks.handoff || !host->tasks.poll)
		return ENTELEA_E_UNAVAILABLE;
	if (host->sequence == UINT64_MAX)
		return ENTELEA_E_RANGE;

	if (!entelea_instant_is_zero(deadline)) {
		if (!deadline_saved)
			return ENTELEA_E_UNAVAILABLE;
		next.deadline_saved = *deadline_saved;
		result = check_deadline(&host->clock, &next, current);
		if (result != ENTELEA_OK)
			return result;
	}

	/* 长度已经精确匹配。所有可能失败的检查均在复制和分配序号前。 */
	memcpy(host->slot.input, input.data, sizeof(host->slot.input));
	host->task = next;
	host->sequence++;
	host->slot.state = ENTELEA_TASK_SLOT_OCCUPIED;
	*out = active_id(host);
	return ENTELEA_OK;
}

/* 两个条件的到达顺序任意。清除控制信息和槽内数据，保留本轮序号。 */
static void try_reclaim(struct entelea_host *host)
{
	const struct entelea_host_task *task = &host->task;

	if (task->phase != ENTELEA_TASK_RELEASED)
		return;
	if (task->delivery != ENTELEA_TASK_ACKED &&
	    task->delivery != ENTELEA_TASK_ABANDONED)
		return;

	host->slot = (struct entelea_task_slot){
		.state = ENTELEA_TASK_SLOT_EMPTY,
	};
	host->task = (struct entelea_host_task){ 0 };
}

/* 只用于有证据证明本次工作不会接触输入的路径。 */
static entelea_result_t finish_without_handoff(struct entelea_host *host,
					       entelea_result_t result)
{
	host->task.result = result;
	host->task.phase = ENTELEA_TASK_RELEASED;
	try_reclaim(host);
	return result;
}

static entelea_result_t handoff(struct entelea_host *host,
			       const struct entelea_timebase *current)
{
	const struct entelea_task_input input = {
		.data = host->slot.input,
		.size = sizeof(host->slot.input),
	};
	entelea_result_t result;

	if (host->state == ENTELEA_HOST_CLOSING)
		return finish_without_handoff(host, ENTELEA_E_NOT_SENT);
	result = check_deadline(&host->clock, &host->task, current);
	if (result != ENTELEA_OK)
		return finish_without_handoff(host, result);

	/*
	 * 先记下已经尝试，再交出只读副本。即使回调报告 I/O 错误，
	 * 对方也可能已经在读它。下次推进只能查询，不能再次交接。
	 */
	host->task.phase = ENTELEA_TASK_TRACKING;
	result = host->tasks.handoff(host->executor.context, active_id(host),
				     input);
	if (result == ENTELEA_E_NOT_SENT)
		return finish_without_handoff(host, result);
	return entelea_host_callback_result(result);
}

static entelea_result_t poll_task(struct entelea_host *host)
{
	/* 未写 result 的报告不能因默认值为零而被判为任务成功。 */
	struct entelea_task_report report = { .result = INT32_MAX };
	struct entelea_host_task *task = &host->task;
	entelea_result_t result;

	result = host->tasks.poll(host->executor.context, active_id(host),
				  &report);
	if (result != ENTELEA_OK)
		return entelea_host_callback_result(result);

	/* 查的是 B 也可能收到 A 的旧通知。先核对原标识再看任何证据。 */
	result = check_id(host, report.id);
	if (result != ENTELEA_OK)
		return result;
	if (!entelea_result_is_valid(report.result) ||
	    (report.result == ENTELEA_PENDING && report.released))
		return ENTELEA_E_STATE;

	/*
	 * 先收到结果、后收到释放证据时，第二份快照必须与第一份一致。
	 * 冲突报告中的释放标志也不能单独采信。
	 */
	if (task->result != ENTELEA_PENDING) {
		if (report.result != task->result)
			return ENTELEA_E_CONFLICT;
		if (report.result == ENTELEA_OK &&
		    report.value != host->slot.output[0])
			return ENTELEA_E_CONFLICT;
	}

	task->result = report.result;
	if (report.result == ENTELEA_OK)
		host->slot.output[0] = report.value;
	if (report.released) {
		task->phase = ENTELEA_TASK_RELEASED;
		try_reclaim(host);
	}
	return ENTELEA_OK;
}

entelea_result_t entelea_host_step(struct entelea_host *host,
				   const struct entelea_timebase *current)
{
	if (!host)
		return ENTELEA_E_INVALID;
	if (host->state != ENTELEA_HOST_READY &&
	    host->state != ENTELEA_HOST_CLOSING)
		return ENTELEA_E_STATE;
	if (host->slot.state == ENTELEA_TASK_SLOT_EMPTY)
		return ENTELEA_OK;
	if (host->slot.state != ENTELEA_TASK_SLOT_OCCUPIED)
		return ENTELEA_E_STATE;

	switch (host->task.phase) {
	case ENTELEA_TASK_QUEUED:
		return handoff(host, current);
	case ENTELEA_TASK_TRACKING:
		return poll_task(host);
	case ENTELEA_TASK_RELEASED:
		/* 等调用方确认或放弃，不再访问已经释放输入的执行端。 */
		return ENTELEA_OK;
	default:
		return ENTELEA_E_STATE;
	}
}

entelea_result_t entelea_host_query(struct entelea_host *host,
				    struct entelea_task_id id,
				    struct entelea_task_output output,
				    entelea_result_t *result)
{
	struct entelea_host_task *task;
	entelea_result_t status;

	if (!result || !entelea_task_output_is_valid(output))
		return ENTELEA_E_INVALID;
	status = check_id(host, id);
	if (status != ENTELEA_OK)
		return status;

	task = &host->task;
	if (task->delivery == ENTELEA_TASK_ABANDONED ||
	    task->delivery == ENTELEA_TASK_ACKED)
		return ENTELEA_E_STATE;

	if (task->result == ENTELEA_OK) {
		struct entelea_task_input value = {
			.data = host->slot.output,
			.size = sizeof(host->slot.output),
		};
		size_t offset = 0;

		/* 容量不足时既不交付部分结果，也不允许据此确认。 */
		status = entelea_task_buffer_write(value, output, &offset);
		if (status != ENTELEA_OK)
			return status;
	}

	*result = task->result;
	if (task->result != ENTELEA_PENDING)
		task->delivery = ENTELEA_TASK_READ;
	return ENTELEA_OK;
}

entelea_result_t entelea_host_ack(struct entelea_host *host,
				  struct entelea_task_id id)
{
	entelea_result_t status = check_id(host, id);

	if (status != ENTELEA_OK)
		return status;
	if (host->task.delivery == ENTELEA_TASK_ACKED)
		return ENTELEA_OK;
	if (host->task.delivery != ENTELEA_TASK_READ)
		return ENTELEA_E_STATE;

	host->task.delivery = ENTELEA_TASK_ACKED;
	try_reclaim(host);
	return ENTELEA_OK;
}

entelea_result_t entelea_host_abandon(struct entelea_host *host,
				      struct entelea_task_id id)
{
	entelea_result_t status = check_id(host, id);

	if (status != ENTELEA_OK)
		return status;
	if (host->task.delivery == ENTELEA_TASK_ACKED)
		return ENTELEA_E_STATE;

	/* 放弃只改变结果的归属。若仍在排队，下一步照常核对期限。 */
	host->task.delivery = ENTELEA_TASK_ABANDONED;
	try_reclaim(host);
	return ENTELEA_OK;
}
