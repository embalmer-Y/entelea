/* SPDX-License-Identifier: Apache-2.0 */
#include "runtime_internal.h"

#include <string.h>

/* 每轮只记同级首错。任务的可查询结果保存在各自槽内。 */
enum importance {
	IDLE, CHANGED, TIMING, STOP_ERROR, REPORT_ERROR,
};

struct round {
	enum importance priority;
	entelea_result_t result;
	bool sent[2];	/* 按普通、短时分别限制本轮的交接次数 */
};

static void record(struct round *round, enum importance level,
		   entelea_result_t rc)
{
	if (level > round->priority) {
		round->priority = level;
		round->result = rc;
	}
}

/* 调用前后都在锁内采样。调用方已有结论时绝不再为该任务读钟。 */
static entelea_instant_t expire(struct entelea_host_runtime *runtime,
				struct entelea_local_slot *slot,
				struct round *round)
{
	entelea_instant_t now = { 0 };
	entelea_result_t rc;

	if (slot->task.result != ENTELEA_PENDING)
		return now;
	rc = entelea_host_deadline(&runtime->clock, &slot->task,
				   runtime->config.current, &now);
	if (rc) {
		slot->task.result = rc;
		record(round, TIMING, rc);
	}
	return now;
}

/* 先验证整份报告，再处理任何字段。冲突报告的释放位同样无效。 */
static entelea_result_t validate(const struct entelea_local_slot *slot,
				 const struct entelea_local_report *report)
{
	const struct entelea_task_report *facts = &report->facts;
	entelea_result_t rc;

	if (!facts->id.generation || !facts->id.sequence)
		return ENTELEA_E_INVALID;
	if (facts->id.generation != slot->id.generation ||
	    facts->id.sequence != slot->id.sequence)
		return ENTELEA_E_STALE;
	if (!entelea_result_is_valid(facts->result) ||
	    (facts->released && facts->result == ENTELEA_PENDING) ||
	    (facts->result && report->length))
		return ENTELEA_E_STATE;
	if (!facts->result && (report->length < slot->operation->output_min ||
			   report->length > slot->operation->output_max))
		return ENTELEA_E_RANGE;
	rc = entelea_host_execution(&slot->task, facts);
	if (rc || slot->task.executor_result == ENTELEA_PENDING)
		return rc;
	if (slot->task.executor_result != facts->result ||
	    slot->length != report->length ||
	    memcmp(slot->output, report->data, slot->length))
		return ENTELEA_E_CONFLICT;
	return ENTELEA_OK;
}

static void accept(struct entelea_host_runtime *runtime,
		   struct entelea_local_slot *slot,
		   struct round *round,
		   entelea_instant_t now)
{
	const struct entelea_local_report *report = &runtime->reply.report;
	const struct entelea_task_report *facts = &report->facts;
	struct entelea_host_task *task = &slot->task;

	if (task->execution_known != facts->execution_known ||
	    task->execution_count != facts->execution_count) {
		task->execution_known = facts->execution_known;
		task->execution_count = facts->execution_count;
		if (facts->execution_count)
			host_event(runtime, slot, ENTELEA_HOST_EXECUTED,
				   facts->result, now);
		record(round, CHANGED, ENTELEA_OK);
	}
	if (facts->result != ENTELEA_PENDING &&
	    task->executor_result == ENTELEA_PENDING) {
		task->executor_result = facts->result;
		slot->length = report->length;
		memcpy(slot->output, report->data, slot->length);
		if (task->result == ENTELEA_PENDING)
			task->result = facts->result;
		record(round, CHANGED, ENTELEA_OK);
	}
	if (facts->released) {
		task->phase = ENTELEA_TASK_RELEASED;
		host_reclaim(runtime, slot, now);
		record(round, CHANGED, ENTELEA_OK);
	}
}

/*
 * reply 只归本地推进者。即使上轮因争用提前返回，也须先按完整任务号
 * 合并回音。此时可能已有取消或消费决定，绝不能用回调前的副本覆盖。
 */
static void merge(struct entelea_host_runtime *runtime, struct round *round)
{
	struct entelea_local_reply *reply = &runtime->reply;
	struct entelea_local_slot *slot = host_lookup(runtime, reply->id);
	entelea_result_t rc = entelea_host_callback_result(reply->status);
	entelea_instant_t now = { 0 };

	if (!slot || slot->task.phase != ENTELEA_TASK_TRACKING) {
		record(round, REPORT_ERROR, ENTELEA_E_STALE);
	} else if (reply->call == ENTELEA_LOCAL_HANDOFF) {
		now = reply->observed;
		if (rc == ENTELEA_E_NOT_SENT) {
			if (slot->task.result == ENTELEA_PENDING)
				slot->task.result = rc;
			slot->task.phase = ENTELEA_TASK_RELEASED;
			host_reclaim(runtime, slot, now);
		} else {
			host_event(runtime, slot, ENTELEA_HOST_HANDOFF,
				   rc, now);
		}
		record(round, rc ? REPORT_ERROR : CHANGED, rc);
	} else if (reply->call == ENTELEA_LOCAL_STOP) {
		if (!rc)
			slot->task.stop = ENTELEA_TASK_STOP_ACCEPTED;
		record(round, rc ? STOP_ERROR : CHANGED, rc);
	} else {
		/* 错误、旧号、待定也可能跨期，核时先于采信首次终态。 */
		now = expire(runtime, slot, round);
		if (!rc)
			rc = validate(slot, &reply->report);
		if (rc)
			record(round, REPORT_ERROR, rc);
		else
			accept(runtime, slot, round, now);
	}
	reply->call = ENTELEA_LOCAL_IDLE;
}

/*
 * 先独占执行额度再离开入口锁。此后槽在 TRACKING，消费和取消都
 * 不能让出地址。返回 false 表示没有重获入口锁，回音留给下次合并。
 */
static bool invoke(struct entelea_host_runtime *runtime,
		   struct entelea_local_slot *slot,
		   enum entelea_local_call call,
		   struct round *round)
{
	const struct entelea_runtime_config *config = &runtime->config;
	struct entelea_local_reply *reply = &runtime->reply;
	struct entelea_task_input input = { slot->input, slot->size };
	uint32_t operation_id = slot->operation->id;

	reply->call = call;
	reply->id = slot->id;
	if (call == ENTELEA_LOCAL_HANDOFF)
		slot->task.phase = ENTELEA_TASK_TRACKING;
	else if (call == ENTELEA_LOCAL_STOP)
		slot->task.stop = ENTELEA_TASK_STOP_UNCONFIRMED;
	host_leave(&runtime->gate, ENTELEA_OK);

	if (call == ENTELEA_LOCAL_HANDOFF) {
		reply->status = config->handoff(config->context, reply->id,
					     operation_id, input);
	} else if (call == ENTELEA_LOCAL_STOP) {
		reply->status = config->stop(config->context, reply->id);
	} else {
		reply->report = (struct entelea_local_report){
			.facts.result = INT32_MAX,
		};
		reply->status = config->poll(config->context, reply->id,
					  &reply->report);
	}

	if (!host_try(&runtime->gate))
		return false;
	merge(runtime, round);
	return true;
}

static bool needs_stop(const struct entelea_host_runtime *runtime,
		       const struct entelea_local_slot *slot)
{
	return slot->task.phase == ENTELEA_TASK_TRACKING &&
	       (runtime->closing || slot->task.result != ENTELEA_PENDING) &&
	       slot->task.executor_result == ENTELEA_PENDING &&
	       slot->task.stop != ENTELEA_TASK_STOP_ACCEPTED;
}

/* 每个在途任务至多一次停止和一次查询。失败的停止不阻断本轮查询。 */
static bool advance(struct entelea_host_runtime *runtime,
		    struct entelea_local_slot *slot,
		    struct round *round)
{
	entelea_instant_t now;
	bool stopped;

	if (!slot->id.sequence || slot->task.phase == ENTELEA_TASK_RELEASED)
		return true;
	if (slot->task.phase == ENTELEA_TASK_QUEUED) {
		if (runtime->closing) {
			slot->task.result = ENTELEA_E_NOT_SENT;
			record(round, TIMING, slot->task.result);
			now = (entelea_instant_t){ 0 };
		} else {
			now = expire(runtime, slot, round);
		}
		if (slot->task.result != ENTELEA_PENDING) {
			slot->task.phase = ENTELEA_TASK_RELEASED;
			host_reclaim(runtime, slot, now);
		}
		return true;
	}
	expire(runtime, slot, round);
	stopped = needs_stop(runtime, slot);
	if (stopped && !invoke(runtime, slot, ENTELEA_LOCAL_STOP, round))
		return false;
	if (!invoke(runtime, slot, ENTELEA_LOCAL_POLL, round))
		return false;
	return stopped || !needs_stop(runtime, slot) ||
	       invoke(runtime, slot, ENTELEA_LOCAL_STOP, round);
}

/*
 * 从事实重新计算用量，消除两套计数在出错路径上漂移的可能。
 * 包括接手不明和待停止的工作，已释放但结果未取走的不占执行额度。
 */
static bool available(const struct entelea_host_runtime *runtime,
		      const struct entelea_local_operation *operation)
{
	size_t i, active = 0, same = 0, resource = 0;

	for (i = 0; i < ENTELEA_LOCAL_SLOTS; i++) {
		const struct entelea_local_slot *slot = &runtime->slots[i];

		if (!slot->id.sequence ||
		    slot->task.phase != ENTELEA_TASK_TRACKING)
			continue;
		active++;
		if (slot->operation->brief == operation->brief)
			same++;
		if (slot->operation->resource == operation->resource)
			resource++;
	}
	return active < ENTELEA_LOCAL_WORKERS && same < 2 &&
	       resource < operation->limit;
}

/* 同一资源争用取最早合格序号，另一后端繁忙不能堵住独立计算。 */
static struct entelea_local_slot *
select_next(struct entelea_host_runtime *runtime, const struct round *round)
{
	struct entelea_local_slot *first = NULL;
	size_t i;

	for (i = 0; i < ENTELEA_LOCAL_SLOTS; i++) {
		struct entelea_local_slot *slot = &runtime->slots[i];

		if (!slot->id.sequence ||
		    slot->task.phase != ENTELEA_TASK_QUEUED ||
		    round->sent[slot->operation->brief] ||
		    !available(runtime, slot->operation))
			continue;
		if (!first || slot->id.sequence < first->id.sequence)
			first = slot;
	}
	return first;
}

entelea_result_t
entelea_host_runtime_step_local(struct entelea_host_runtime *runtime)
{
	struct round round = { .result = ENTELEA_E_UNAVAILABLE };
	struct entelea_local_slot *slot;
	entelea_instant_t now;
	size_t i;

	if (!runtime)
		return ENTELEA_E_INVALID;
	if (!host_try(&runtime->gate))
		return ENTELEA_E_BUSY;
	if (!host_active(runtime))
		return host_leave(&runtime->gate, ENTELEA_E_STATE);
	if (!host_try(&runtime->local))
		return host_leave(&runtime->gate, ENTELEA_E_BUSY);

	if (runtime->reply.call != ENTELEA_LOCAL_IDLE)
		merge(runtime, &round);
	for (i = 0; i < ENTELEA_LOCAL_SLOTS; i++)
		if (!advance(runtime, &runtime->slots[i], &round))
			goto retry;

	/* 第一份交接回调可能耗时。每次重新选择并在交接边界采样。 */
	for (i = 0; i < 2 && !runtime->closing; i++) {
		slot = select_next(runtime, &round);
		if (!slot)
			break;
		round.sent[slot->operation->brief] = true;
		now = expire(runtime, slot, &round);
		if (slot->task.result != ENTELEA_PENDING) {
			slot->task.phase = ENTELEA_TASK_RELEASED;
			host_reclaim(runtime, slot, now);
			continue;
		}
		runtime->reply.observed = now;
		if (!invoke(runtime, slot, ENTELEA_LOCAL_HANDOFF, &round))
			goto retry;
	}
	host_leave(&runtime->local, ENTELEA_OK);
	return host_leave(&runtime->gate, round.result);

retry:
	/* 此处未持 gate。下轮先合并，已有错误优先于单纯争用。 */
	return host_leave(&runtime->local, round.result < 0 && round.priority ?
			  round.result : ENTELEA_E_BUSY);
}
