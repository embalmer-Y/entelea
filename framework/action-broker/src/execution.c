/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

/* 每次调用只借出不可变快照。异步接手必须复制，不得保留栈上地址。 */
static entelea_result_t invoke(struct entelea_broker *broker,
			       struct entelea_admission_entry *entry,
			       uint32_t operation,
			       const struct entelea_broker_evidence *item,
			       struct entelea_broker_evidence *out)
{
	const struct entelea_broker_runtime *ports = broker->storage->runtime;
	const struct entelea_broker_job job = {
		.ref = entry->view.ref,
		.proposal = &entry->proposal,
		.revision = entry->revision,
		.command = entry->command,
		.sequence = entry->view.sequence,
		.item = item,
		.owner = &entry->owner,
	};
	entelea_result_t rc = broker_writer(broker);

	if (rc)
		return rc;
	if (!ports->invoke)
		return ENTELEA_E_UNAVAILABLE;
	rc = ports->invoke(ports->context, operation, &job, out);

	/*
	 * 只有查询允许暂时无事实可交付。交接返回错误也可能已经接手，
	 * 保留端口错误供排查，不能据此把原调度权重新发出去。
	 */
	if (operation == ENTELEA_POLL && rc == ENTELEA_PENDING)
		return rc;
	rc = broker_status(rc);
	if (rc) {
		if (operation == ENTELEA_INTERRUPT)
			entry->view.stop_error = rc;
		else
			entry->view.port_error = rc;
	}
	return rc;
}

/*
 * 记录本机决策用最近核实的时点。外部证明另带采样刻度，
 * 不能用它替换本机判定超时或关权的时间。
 */
static entelea_result_t mark(struct entelea_broker *broker,
			     struct entelea_admission_entry *entry,
			     uint64_t type, entelea_result_t cause)
{
	const struct broker_event event = {
		.type = type, .cause = cause, .ticks = entry->observed.ticks
	};

	return broker_record(broker, entry, &event);
}

/* 停止回音只抑制重发。停止窗口到期后仍查询原任务，不能释放其槽。 */
static entelea_result_t interrupt(struct entelea_broker *broker,
				  struct entelea_admission_entry *entry)
{
	entelea_result_t rc;

	if (entry->view.stopped || entry->proposal.cancel_id ||
	    entry->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED)
		return ENTELEA_OK;
	if (!entry->interrupted) {
		rc = invoke(broker, entry, ENTELEA_INTERRUPT, NULL, NULL);
		if (rc)
			return rc;
		entry->interrupted = true;
	}
	if (entry->view.reason &&
	    entry->observed.ticks - entry->closing_at >= entry->stop_window) {
		entry->view.stop_error = ENTELEA_E_TIMEOUT;
		return ENTELEA_E_TIMEOUT;
	}
	return ENTELEA_OK;
}

/*
 * 先尝试持久化关权，再通知执行端。即使介质失效也要尝试停止。
 * 关权失败优先返回存储错误，停止失败不会撤销已落盘的结论。
 */
static entelea_result_t
close_and_stop(struct entelea_broker *broker,
	       struct entelea_admission_entry *entry,
	       entelea_result_t cause)
{
	entelea_result_t rc = mark(broker, entry, BROKER_CLOSE, cause);
	entelea_result_t stop = interrupt(broker, entry);

	if (rc || stop)
		return rc ? rc : stop;
	return cause == ENTELEA_E_CANCELLED ? ENTELEA_OK : cause;
}

/* 受理的取消已经持久化。即使异步证据抢在下一轮之前到达也先关权。 */
bool broker_cancelling(const struct entelea_broker *broker, uint64_t request_id)
{
	size_t i;

	for (i = 0; i < broker->count; i++)
		if (broker->entries[i].proposal.cancel_id == request_id &&
		    broker->entries[i].receipt.result == ENTELEA_PENDING)
			return true;
	return false;
}

/*
 * 取消已被受理时应先遵守该决定。否则，动作期限与独立观察窗口
 * 均可结束等待。观察窗口从实际提交算起，到达上界即失效。
 */
static entelea_result_t
check_execution(struct entelea_broker *broker,
		struct entelea_admission_entry *entry)
{
	entelea_result_t rc = broker_check(broker, entry, false);

	if (broker_closing(broker) ||
	    broker_cancelling(broker, entry->receipt.request_id))
		return ENTELEA_E_CANCELLED;
	if (!rc && entry->proposal.effect == 2 && entry->view.submission &&
	    !entry->confirmed &&
	    entry->observed.ticks - entry->submitted_at >= entry->window)
		return ENTELEA_E_TIMEOUT;
	return rc;
}

/*
 * 仅从本次启动新受理的条目进入一次。先持久化 RUNNING，
 * 使准备或交接期间崩溃时恢复方只会按原引用查询。准备通过
 * 仍不足以证明执行端已经接手，更不能证明外部效果已发生。
 */
static entelea_result_t dispatch(struct entelea_broker *broker,
				 struct entelea_admission_entry *entry)
{
	entelea_result_t rc = check_execution(broker, entry);

	if (rc)
		return close_and_stop(broker, entry, rc);
	rc = mark(broker, entry, BROKER_START, ENTELEA_OK);
	if (rc)
		return rc;
	rc = invoke(broker, entry, ENTELEA_PREPARE, NULL, NULL);
	if (rc)
		return close_and_stop(broker, entry, rc);
	/* 存储或准备可能耗时，不能复用写 RUNNING 前的授权判断。 */
	rc = check_execution(broker, entry);
	if (rc)
		return close_and_stop(broker, entry, rc);
	return invoke(broker, entry, ENTELEA_DISPATCH, NULL, NULL);
}

/*
 * 控制回执和原动作回执各自迁移。收到取消申请或停止回音
 * 只能表明请求已送达，原任务有停止证明后才允许控制操作成功。
 */
static entelea_result_t advance_control(struct entelea_broker *broker,
					struct entelea_admission_entry *entry)
{
	struct entelea_admission_entry *target;
	entelea_result_t rc;

	target = broker_find(broker, entry->proposal.cancel_id, 0);
	if (!target ||
	    target->view.ref.source != entry->proposal.cancel_source ||
	    target->view.ref.generation != entry->proposal.cancel_generation)
		return ENTELEA_E_CONFLICT;
	if (entry->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED) {
		rc = mark(broker, entry, BROKER_START, ENTELEA_OK);
		if (rc)
			return rc;
	}
	if (target->view.stopped && target->view.reason)
		return mark(broker, entry, BROKER_CONTROL_DONE, ENTELEA_OK);
	return ENTELEA_PENDING;
}

/*
 * 轮询和外部对账都经过此处。先核验证据来源，再复核仍在执行的
 * 请求，避免查询跨过截止点后采信迟到成功。已经关闭的任务仍可
 * 接收用量、停止和清理事实，但不能再发新的逐项许可。
 */
entelea_result_t broker_receive(struct entelea_broker *broker,
				struct entelea_admission_entry *entry,
				const struct entelea_broker_evidence *evidence)
{
	const struct entelea_broker_runtime *ports = broker->storage->runtime;
	struct broker_event event = { .type = BROKER_PROOF };
	entelea_result_t rc, cause = ENTELEA_OK;
	bool next = evidence->kind == ENTELEA_NEXT_ITEM;

	if (!ports->verify)
		return ENTELEA_E_UNAVAILABLE;
	if (evidence->length > sizeof(evidence->data))
		return ENTELEA_E_RANGE;
	rc = broker_status(ports->verify(ports->context, evidence));
	if (rc)
		return rc;
	if (entry->disputed)
		return ENTELEA_E_CONFLICT;
	if (entry->receipt.state == ENTELEA_RECEIPT_STATE_RUNNING) {
		cause = check_execution(broker, entry);
		if (cause) {
			cause = close_and_stop(broker, entry, cause);
			if (broker->blocked)
				return cause;
		}
	}
	if (next && (entry->restored || entry->view.reason))
		return cause ? cause : ENTELEA_E_STALE;
	event.proof = *evidence;
	event.ticks = entry->observed.ticks;
	rc = broker_record(broker, entry, &event);
	if (entry->disputed)
		return ENTELEA_E_CONFLICT;
	/* 证明已记录。按幂等重放处理，跳过下方的逐项提交。 */
	if (rc == ENTELEA_PENDING)
		return cause;
	if (rc)
		return rc;
	if (!next)
		return cause;
	/* 许可已持久消费。撤权先到或响应丢失均不能重用这一序号。 */
	rc = check_execution(broker, entry);
	if (rc)
		return close_and_stop(broker, entry, rc);
	return invoke(broker, entry, ENTELEA_COMMIT_ITEM, evidence, NULL);
}

entelea_result_t
entelea_broker_reconcile(struct entelea_broker *broker,
			 const struct entelea_broker_context *context,
			 const struct entelea_broker_evidence *evidence)
{
	struct entelea_admission_entry *entry;
	entelea_result_t rc;

	if (!broker || !context || !evidence || !evidence->sequence ||
	    !evidence->ref.request)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;
	rc = broker_writer(broker);
	if (rc)
		return broker_leave(broker, rc);

	/*
	 * 先限定归属设备和本机 Broker，再按请求号取记录。
	 * 外部发送者无法直接提供本机回执的下一状态。
	 */
	if (context->source_id != broker->storage->source_id ||
	    evidence->ref.device != broker->storage->device_id ||
	    evidence->ref.source != context->source_id)
		return broker_leave(broker, ENTELEA_E_CONFLICT);
	entry = broker_find(broker, evidence->ref.request, 0);
	if (!entry)
		return broker_leave(broker, ENTELEA_E_STALE);
	rc = broker_receive(broker, entry, evidence);
	return broker_leave(broker, rc);
}

/*
 * 只确认已持久化的执行结果。回音或确认记录丢失时，可对原引用
 * 重复确认。这里不重新派发动作，也不把消费确认当作清理证明。
 */
static entelea_result_t acknowledge(struct entelea_broker *broker,
				    struct entelea_admission_entry *entry)
{
	entelea_result_t rc = invoke(broker, entry, ENTELEA_ACK_RESULT,
				     NULL, NULL);

	if (rc)
		return rc;
	return mark(broker, entry, BROKER_ACK, ENTELEA_OK);
}

/* 排序依据是错误发生的阶段。同一结果码也可能来自不同的端口。 */
enum priority {
	PROGRESS = 1,
	DEADLINE,
	STOP_FAILED,
	PORT_FAILED,
	COMMIT_FAILED,
};

/*
 * 后端可能再次交付未确认的同一份事实。即使序号相同也要先核实来源和
 * 内容，再把合法重投视为没有新进展。本轮其他写入仍由提交下界识别。
 */
static entelea_result_t
poll_evidence(struct entelea_broker *broker,
	      struct entelea_admission_entry *entry)
{
	struct entelea_broker_evidence evidence = { 0 };
	uint64_t prior;
	entelea_result_t rc;

	rc = invoke(broker, entry, ENTELEA_POLL, NULL, &evidence);
	if (rc)
		return rc;
	prior = entry->view.sequence;
	rc = broker_receive(broker, entry, &evidence);
	if (!rc && broker->storage->host && evidence.sequence == prior)
		return ENTELEA_PENDING;
	return rc;
}

/*
 * 每轮最多一次查询，错误和待处理同样复核期限。ACK 的重试独立于
 * 任务交接，且只能发生在终态与结果已经作为同一笔记录落盘之后。
 */
static entelea_result_t
poll_action(struct entelea_broker *broker,
	    struct entelea_admission_entry *entry,
	    enum priority *priority)
{
	entelea_result_t stop_result = ENTELEA_OK;
	entelea_result_t ack_result = ENTELEA_OK;
	entelea_result_t poll_result, cause;
	bool was_running;

	was_running = entry->receipt.state == ENTELEA_RECEIPT_STATE_RUNNING;

	*priority = PORT_FAILED;
	if (was_running) {
		cause = check_execution(broker, entry);
		if (cause)
			stop_result = close_and_stop(broker, entry, cause);
	} else if (entry->view.reason && !entry->view.stopped) {
		/* 即使撤权也尝试更新停止计时，但不能改写原结论。 */
		broker_check(broker, entry, false);
		stop_result = interrupt(broker, entry);
	}
	if (broker->blocked)
		return stop_result ? stop_result : ENTELEA_E_STATE;
	/* 后端尚未接受上一份落账进度时，不索取下一份事实。 */
	if (broker_paused(broker))
		return stop_result ? stop_result : ENTELEA_PENDING;
	poll_result = poll_evidence(broker, entry);

	/*
	 * 轮询没有带回可采信证明时也可能已经跨期。
	 * 只复查仍在运行的任务，避免覆盖先前结论或重复发停。
	 */
	if (entry->receipt.state == ENTELEA_RECEIPT_STATE_RUNNING &&
	    !broker->blocked) {
		cause = check_execution(broker, entry);
		if (cause)
			stop_result = close_and_stop(broker, entry, cause);
	}
	if (!broker->blocked && entry->done && !entry->view.acknowledged &&
	    entry->receipt.result != ENTELEA_PENDING)
		ack_result = acknowledge(broker, entry);
	/*
	 * 先保留提交或端口故障，再比较停止与期限。两个端口都可能返回
	 * E_TIMEOUT，要从原运行状态和关权原因判断它是否为动作到期。
	 */
	if (broker->blocked)
		return ack_result ? ack_result : poll_result;
	if (poll_result < 0 && poll_result != ENTELEA_E_TIMEOUT)
		return poll_result;
	if (ack_result)
		return ack_result;
	if (stop_result) {
		*priority = stop_result == ENTELEA_E_TIMEOUT && was_running ?
			DEADLINE : STOP_FAILED;
		return stop_result;
	}
	if (poll_result == ENTELEA_E_TIMEOUT &&
	    entry->view.reason == poll_result)
		*priority = DEADLINE;
	return entry->done && entry->view.acknowledged && entry->view.released ?
		ENTELEA_OK : poll_result;
}

/* 先记录各自结果，再决定本轮的单个返回码。同级保留最早的错误。 */
struct round_result {
	entelea_result_t code;
	enum priority priority;
};

/*
 * 每个请求先独立推进，再按错误来源汇总整轮返回值。
 * 优先级相同则保留最早一项，单个任务的状态仍以查询为准。
 */
static void collect(struct round_result *round, bool blocked,
		    enum priority priority, entelea_result_t rc)
{
	if (rc == ENTELEA_PENDING)
		return;
	if (!rc)
		priority = PROGRESS;
	else if (blocked)
		priority = COMMIT_FAILED;
	if (priority > round->priority) {
		round->code = rc;
		round->priority = priority;
	}
}

/*
 * 只有本次运行中新受理、尚未交接的普通动作可以派发。恢复出的
 * ACCEPTED 也要查询原引用，不能因为没有看到 RUNNING 就重新交接。
 */
static bool awaiting_dispatch(const struct entelea_admission_entry *entry)
{
	return !entry->proposal.cancel_id && !entry->restored &&
	       entry->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED;
}

/*
 * 每个未释放的动作都要有一次推进机会。某次写入可能让账本在扫描途中
 * 进入隔离，后续动作仍要尝试停止，不能因前一项出错提前离开循环。
 */
static void advance_actions(struct entelea_broker *broker,
			    struct round_result *round)
{
	size_t i;

	for (i = 0; i < broker->count; i++) {
		struct entelea_admission_entry *entry = &broker->entries[i];
		enum priority priority = PORT_FAILED;
		entelea_result_t rc;

		if (entry->proposal.cancel_id || entry->view.released)
			continue;
		if (broker->blocked) {
			/* 保留提交故障的优先级，停止端口另记自己的错误。 */
			interrupt(broker, entry);
			continue;
		}
		if (awaiting_dispatch(entry)) {
			uint64_t request_id = entry->receipt.request_id;

			if (!broker_closing(broker) &&
			    !broker_cancelling(broker, request_id))
				continue;
			rc = close_and_stop(broker, entry,
					    ENTELEA_E_CANCELLED);
		} else {
			rc = poll_action(broker, entry, &priority);
		}
		collect(round, broker->blocked, priority, rc);
	}
}

/*
 * 先完成整轮轮询，再结算控制回执。即使控制项排在目标前面，也能用
 * 这一轮刚取得的停止证明。账本隔离后不再追加控制事件。
 */
static void settle_controls(struct entelea_broker *broker,
			    struct round_result *round)
{
	size_t i;

	for (i = 0; !broker->blocked && i < broker->count; i++) {
		struct entelea_admission_entry *entry = &broker->entries[i];
		entelea_result_t rc;

		if (!entry->proposal.cancel_id || entry->view.released)
			continue;
		rc = advance_control(broker, entry);
		collect(round, broker->blocked, PORT_FAILED, rc);
	}
}

/*
 * 每轮只尝试一个普通动作，失败也不把机会转给下一项。后端未确认
 * 持久进度时暂停交接，前面的停止、核时和清理路径仍然有效。
 */
static void dispatch_one(struct entelea_broker *broker,
			 struct round_result *round)
{
	size_t i;

	if (broker->blocked || broker_paused(broker))
		return;
	for (i = 0; i < broker->count; i++) {
		struct entelea_admission_entry *entry = &broker->entries[i];
		enum priority priority;
		entelea_result_t rc;

		if (!awaiting_dispatch(entry))
			continue;
		/* 普通票据落账时可能已开始关闭，不能沿用入队时的判断。 */
		if (broker_closing(broker))
			rc = close_and_stop(broker, entry,
					    ENTELEA_E_CANCELLED);
		else
			rc = dispatch(broker, entry);
		priority = rc == ENTELEA_E_TIMEOUT ? DEADLINE : PORT_FAILED;
		collect(round, broker->blocked, priority, rc);
		return;
	}
}

/* 轮询尚无新证据时，单独落账的关权或消费确认也算进展。 */
static entelea_result_t round_status(const struct entelea_broker *broker,
				     const struct round_result *round,
				     size_t initial_floor)
{
	if (round->code < 0)
		return round->code;
	if (broker->blocked)
		return ENTELEA_E_STATE;
	if (round->code == ENTELEA_PENDING &&
	    initial_floor == broker->committed_floor)
		return ENTELEA_E_UNAVAILABLE;
	return ENTELEA_OK;
}

entelea_result_t entelea_broker_step(struct entelea_broker *broker)
{
	struct round_result round = { .code = ENTELEA_PENDING };
	entelea_result_t rc;
	size_t initial_floor;

	if (!broker)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;
	rc = broker_writer(broker);
	if (rc)
		return broker_leave(broker, rc);

	/* 控制请求先受理，目标本轮即可关权。各阶段都可能改变隔离状态。 */
	initial_floor = broker->committed_floor;
	if (!broker->blocked) {
		rc = broker_dequeue(broker, true);
		collect(&round, broker->blocked, PORT_FAILED, rc);
	}
	advance_actions(broker, &round);
	settle_controls(broker, &round);

	/* 普通请求最后受理，避免派发与前面的取消判定交错。 */
	if (!broker->blocked) {
		rc = broker_dequeue(broker, false);
		collect(&round, broker->blocked, PORT_FAILED, rc);
	}
	dispatch_one(broker, &round);
	rc = round_status(broker, &round, initial_floor);
	return broker_leave(broker, rc);
}
