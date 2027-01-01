/* SPDX-License-Identifier: Apache-2.0 */
#include "host_lifecycle.h"

#include <entelea/action_request.h>
#include <entelea/counter.h>

#include <string.h>

/* 单槽宿主最后分配的序号标识当前任务，直到记录完这次回收。 */
static struct entelea_task_id active_id(const struct entelea_host *host)
{
	return (struct entelea_task_id){
		.generation = host->generation,
		.sequence = host->sequence,
	};
}

/* 诊断只借用本步实际得到的样本，不额外读钟或沿用上一步的时间。 */
static const entelea_instant_t no_sample = { 0 };

static void note_event(struct entelea_host *host,
		       enum entelea_host_event_kind kind,
		       entelea_result_t result, entelea_instant_t observed)
{
	struct entelea_host_event event = {
		.id = active_id(host),
		.kind = kind,
		.observed = observed,
		.time_valid = entelea_instant_has_clock_id(observed),
		.result = result,
		.occupied = host->slot.state == ENTELEA_TASK_SLOT_OCCUPIED,
	};

	entelea_host_diagnostics_note(&host->diagnostics, event);
}

static entelea_result_t check_id(const struct entelea_host *host,
				 struct entelea_task_id task_id)
{
	if (!host || !task_id.generation || !task_id.sequence)
		return ENTELEA_E_INVALID;

	/* 即使编号还没变，回收后的重复通知也不能操作已空的槽。 */
	if (host->slot.state != ENTELEA_TASK_SLOT_OCCUPIED ||
	    task_id.generation != host->generation ||
	    task_id.sequence != host->sequence)
		return ENTELEA_E_STALE;

	return ENTELEA_OK;
}

entelea_result_t
entelea_host_deadline(struct entelea_host_clock *clock,
		      const struct entelea_host_task *task,
		      const struct entelea_timebase *current,
		      entelea_instant_t *observed)
{
	entelea_instant_t now;
	entelea_result_t result;

	/* 查询后采样失败时不能把查询前的有效样本当作本次观察时间。 */
	*observed = no_sample;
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
	*observed = now;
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
		.executor_result = ENTELEA_PENDING,
		.stop = ENTELEA_TASK_STOP_NONE,
	};
	entelea_instant_t observed = no_sample;
	entelea_result_t result;
	uint64_t sequence;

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

	/* 即使没有期限，交接应答丢失后也必须能停止并查询原任务。 */
	if (!host->tasks.handoff || !host->tasks.poll || !host->tasks.stop)
		return ENTELEA_E_UNAVAILABLE;
	result = entelea_counter_next(host->sequence, &sequence);
	if (result)
		return result;

	if (!entelea_instant_is_zero(deadline)) {
		if (!deadline_saved)
			return ENTELEA_E_UNAVAILABLE;
		next.deadline_saved = *deadline_saved;
		result = entelea_host_deadline(&host->clock, &next, current,
					       &observed);
		if (result != ENTELEA_OK)
			return result;
	}

	/* 长度已经精确匹配。所有可能失败的检查均在复制和分配序号前。 */
	memcpy(host->slot.input, input.data, sizeof(host->slot.input));
	host->task = next;
	host->sequence = sequence;
	host->slot.state = ENTELEA_TASK_SLOT_OCCUPIED;
	*out = active_id(host);
	note_event(host, ENTELEA_HOST_QUEUED, ENTELEA_PENDING, observed);
	return ENTELEA_OK;
}

/* 两个条件的到达顺序任意。清除控制信息和槽内数据，保留本轮序号。 */
static void try_reclaim(struct entelea_host *host, entelea_instant_t observed)
{
	const struct entelea_host_task *task = &host->task;

	if (!entelea_host_reclaimable(task))
		return;

	host->slot = (struct entelea_task_slot){
		.state = ENTELEA_TASK_SLOT_EMPTY,
	};
	/* 槽已归还，控制信息仍保有这次回收对应的结论和标识。 */
	note_event(host, ENTELEA_HOST_RECLAIMED, task->result, observed);
	host->task = (struct entelea_host_task){ 0 };
}

/* 只用于有证据证明本次工作不会接触输入的路径。 */
static entelea_result_t
finish_without_handoff(struct entelea_host *host, entelea_result_t result,
		       entelea_instant_t observed)
{
	host->task.result = result;
	host->task.phase = ENTELEA_TASK_RELEASED;
	try_reclaim(host, observed);
	return result;
}

static entelea_result_t handoff(struct entelea_host *host,
				const struct entelea_timebase *current)
{
	const struct entelea_task_input input = {
		.data = host->slot.input,
		.size = sizeof(host->slot.input),
	};
	entelea_instant_t observed;
	entelea_result_t result;

	if (host->state == ENTELEA_HOST_CLOSING)
		return finish_without_handoff(host, ENTELEA_E_NOT_SENT,
					      no_sample);
	result = entelea_host_deadline(&host->clock, &host->task,
				      current, &observed);
	if (result != ENTELEA_OK)
		return finish_without_handoff(host, result, observed);

	/*
	 * 先记下已经尝试，再交出只读副本。即使回调报告 I/O 错误，
	 * 对方也可能已经在读它。下次推进只能查询，不能再次交接。
	 */
	host->task.phase = ENTELEA_TASK_TRACKING;
	result = host->tasks.handoff(host->executor.context, active_id(host),
				     input);
	if (result == ENTELEA_E_NOT_SENT)
		return finish_without_handoff(host, result, observed);

	/* 应答丢失也占用这次交接。后续停止、查询都不再增加次数。 */
	result = entelea_host_callback_result(result);
	note_event(host, ENTELEA_HOST_HANDOFF, result, observed);
	return result;
}

entelea_result_t entelea_host_request_stop(struct entelea_host *host)
{
	struct entelea_host_task *task = &host->task;
	entelea_result_t result;

	/* 已报终态但尚未释放时只等清理，不再要求停止一次。 */
	if (task->phase != ENTELEA_TASK_TRACKING ||
	    task->executor_result != ENTELEA_PENDING ||
	    task->stop == ENTELEA_TASK_STOP_ACCEPTED)
		return ENTELEA_OK;

	/*
	 * 包括 E_NOT_SENT 在内的错误只描述这次停止调用，不能据此
	 * 推断先前的任务未交出，也不能放弃查询原交接。
	 */
	task->stop = ENTELEA_TASK_STOP_UNCONFIRMED;
	result = host->tasks.stop(host->executor.context, active_id(host));
	if (result == ENTELEA_OK)
		task->stop = ENTELEA_TASK_STOP_ACCEPTED;
	return entelea_host_callback_result(result);
}

entelea_result_t entelea_host_cancel(struct entelea_host *host,
				     struct entelea_task_id task_id)
{
	entelea_result_t status = check_id(host, task_id);

	if (status != ENTELEA_OK)
		return status;

	switch (host->task.phase) {
	case ENTELEA_TASK_QUEUED:
		/* 先关闭已阻止交接，保留下一次推进的 E_NOT_SENT。 */
		if (host->state != ENTELEA_HOST_CLOSING)
			finish_without_handoff(host, ENTELEA_E_CANCELLED,
					       no_sample);
		return ENTELEA_OK;
	case ENTELEA_TASK_TRACKING:
		if (host->task.result == ENTELEA_PENDING)
			host->task.result = ENTELEA_E_CANCELLED;
		return entelea_host_request_stop(host);
	case ENTELEA_TASK_RELEASED:
		return ENTELEA_OK;
	default:
		return ENTELEA_E_STATE;
	}
}

/*
 * 执行端报告本标识的累计值。未知、已知零、已执行只能向前变化。
 * 先核对证据再改任何状态，避免冲突报告中的释放位导致过早回收。
 */
entelea_result_t
entelea_host_execution(const struct entelea_host_task *task,
		       const struct entelea_task_report *report)
{
	if (!report->execution_known) {
		if (report->execution_count ||
		    report->result != ENTELEA_PENDING)
			return ENTELEA_E_STATE;
		return task->execution_known ? ENTELEA_E_CONFLICT : ENTELEA_OK;
	}

	if (report->execution_count > 1 ||
	    report->execution_count < task->execution_count ||
	    (task->executor_result != ENTELEA_PENDING &&
	     report->execution_count != task->execution_count))
		return ENTELEA_E_CONFLICT;

	if ((report->result == ENTELEA_OK && !report->execution_count) ||
	    (report->result == ENTELEA_E_NOT_SENT && report->execution_count))
		return ENTELEA_E_STATE;
	return ENTELEA_OK;
}

/* 仅验证快照。在整份报告可信之前，连其中的释放标志也不能使用。 */
static entelea_result_t poll_task(struct entelea_host *host,
				  struct entelea_task_report *report)
{
	const struct entelea_host_task *task = &host->task;
	entelea_result_t result;

	result = host->tasks.poll(host->executor.context, active_id(host),
				  report);
	if (result != ENTELEA_OK)
		return entelea_host_callback_result(result);

	/* 查的是 B 也可能收到 A 的旧通知。先核对原标识再看任何证据。 */
	result = check_id(host, report->id);
	if (result != ENTELEA_OK)
		return result;
	if (!entelea_result_is_valid(report->result) ||
	    (report->result == ENTELEA_PENDING && report->released))
		return ENTELEA_E_STATE;

	result = entelea_host_execution(task, report);
	if (result != ENTELEA_OK)
		return result;

	/*
	 * 超时后执行端仍可能算出 09。比较的是同一执行端的两份报告，
	 * 不能拿它的成功与调用方先前的超时比较，否则无法回收输入。
	 */
	if (task->executor_result == ENTELEA_PENDING)
		return ENTELEA_OK;
	if (report->result != task->executor_result)
		return ENTELEA_E_CONFLICT;
	if (report->result == ENTELEA_OK &&
	    report->value != task->executor_value)
		return ENTELEA_E_CONFLICT;
	return ENTELEA_OK;
}

/* 只在等待调用方结论时依赖时钟。故障持续期间也必须能核实释放。 */
static entelea_result_t check_wait(struct entelea_host *host,
				   const struct entelea_timebase *current,
				   entelea_instant_t *observed)
{
	entelea_result_t result;

	if (host->task.result != ENTELEA_PENDING)
		return ENTELEA_OK;

	result = entelea_host_deadline(&host->clock, &host->task,
				      current, observed);
	if (result != ENTELEA_OK)
		host->task.result = result;
	return result;
}

/* 在首次收到可信终态时保留原始结果。只有仍在等待时才对外结算。 */
static void record_terminal(struct entelea_host *host,
			    const struct entelea_task_report *report)
{
	struct entelea_host_task *task = &host->task;

	task->executor_result = report->result;
	if (report->result == ENTELEA_OK)
		task->executor_value = report->value;
	if (task->result != ENTELEA_PENDING)
		return;

	task->result = report->result;
	if (report->result == ENTELEA_OK)
		host->slot.output[0] = report->value;
}

/* 只处理经过完整校验的报告。执行可先于结果，释放也可晚于两者。 */
static void accept_report(struct entelea_host *host,
			  const struct entelea_task_report *report,
			  entelea_instant_t observed)
{
	struct entelea_host_task *task = &host->task;

	task->execution_known = report->execution_known;
	if (report->execution_count > task->execution_count) {
		task->execution_count = report->execution_count;
		note_event(host, ENTELEA_HOST_EXECUTED, report->result,
			   observed);
	}
	if (report->result != ENTELEA_PENDING &&
	    task->executor_result == ENTELEA_PENDING)
		record_terminal(host, report);
	if (report->released) {
		task->phase = ENTELEA_TASK_RELEASED;
		try_reclaim(host, observed);
	}
}

static entelea_result_t track_task(struct entelea_host *host,
				   const struct entelea_timebase *current)
{
	/* 未写 result 的报告不能因默认值为零而被判为任务成功。 */
	struct entelea_task_report report = { .result = INT32_MAX };
	struct entelea_host_task *task = &host->task;
	entelea_instant_t observed = no_sample;
	entelea_result_t timing, stop = ENTELEA_OK, status;
	bool tried_stop;

	timing = check_wait(host, current, &observed);
	tried_stop = timing != ENTELEA_OK ||
		     task->stop == ENTELEA_TASK_STOP_UNCONFIRMED;
	if (tried_stop)
		stop = entelea_host_request_stop(host);

	/* 停止应答可能永远丢失。每一步仍给原执行端报告退出清理的机会。 */
	status = poll_task(host, &report);
	if (task->result == ENTELEA_PENDING) {
		/*
		 * 查询失败、收到旧号或仍待处理，也可能已经跨过截止点。
		 * 错误快照中的终态不可信。只有本步尚未尝试过停止，且
		 * 没有可信终态时，才需要在查询后补一次停止。
		 */
		timing = check_wait(host, current, &observed);
		if (timing != ENTELEA_OK && !tried_stop &&
		    (status != ENTELEA_OK || report.result == ENTELEA_PENDING))
			stop = entelea_host_request_stop(host);
	}
	if (status != ENTELEA_OK)
		return status;

	accept_report(host, &report, observed);
	/* 到这里槽可能已经回收。只返回本步的调用状态，不再读取任务。 */
	return stop != ENTELEA_OK ? stop : timing;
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
		return track_task(host, current);
	case ENTELEA_TASK_RELEASED:
		/* 等调用方确认或放弃，不再访问已经释放输入的执行端。 */
		return ENTELEA_OK;
	default:
		return ENTELEA_E_STATE;
	}
}

entelea_result_t entelea_host_query(struct entelea_host *host,
				    struct entelea_task_id task_id,
				    struct entelea_task_output output,
				    entelea_result_t *result)
{
	struct entelea_host_task *task;
	entelea_result_t status;

	if (!result || !entelea_task_output_is_valid(output))
		return ENTELEA_E_INVALID;
	status = check_id(host, task_id);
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
				  struct entelea_task_id task_id)
{
	entelea_result_t status = check_id(host, task_id);

	if (status != ENTELEA_OK)
		return status;
	if (host->task.delivery == ENTELEA_TASK_ACKED)
		return ENTELEA_OK;
	if (host->task.delivery != ENTELEA_TASK_READ)
		return ENTELEA_E_STATE;

	host->task.delivery = ENTELEA_TASK_ACKED;
	try_reclaim(host, no_sample);
	return ENTELEA_OK;
}

entelea_result_t entelea_host_abandon(struct entelea_host *host,
				      struct entelea_task_id task_id)
{
	entelea_result_t status = check_id(host, task_id);

	if (status != ENTELEA_OK)
		return status;
	if (host->task.delivery == ENTELEA_TASK_ACKED)
		return ENTELEA_E_STATE;

	/* 放弃只改变结果的归属。若仍在排队，下一步照常核对期限。 */
	host->task.delivery = ENTELEA_TASK_ABANDONED;
	try_reclaim(host, no_sample);
	return ENTELEA_OK;
}
