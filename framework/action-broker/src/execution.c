/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

/* 每次调用只借出不可变快照。异步接手必须复制，不得保留栈上地址。 */
static entelea_result_t invoke(struct entelea_broker *b,
			       struct entelea_admission_entry *e,
			       uint32_t op,
			       const struct entelea_broker_evidence *item,
			       struct entelea_broker_evidence *out)
{
	const struct entelea_broker_runtime *rt = b->storage->runtime;
	const struct entelea_broker_job job = {
		.ref = e->view.ref,
		.proposal = &e->proposal,
		.revision = e->revision,
		.command = e->command,
		.sequence = e->view.sequence,
		.item = item,
	};
	entelea_result_t rc = broker_writer(b);

	if (rc)
		return rc;
	if (!rt->invoke)
		return ENTELEA_E_UNAVAILABLE;
	rc = rt->invoke(rt->context, op, &job, out);

	/*
	 * 只有查询允许暂时无事实可交付。交接返回错误也可能已经接手，
	 * 保留端口错误供排查，不能据此把原调度权重新发出去。
	 */
	if (op == ENTELEA_POLL && rc == ENTELEA_PENDING)
		return rc;
	rc = broker_status(rc);
	if (rc) {
		if (op == ENTELEA_INTERRUPT)
			e->view.stop_error = rc;
		else
			e->view.port_error = rc;
	}
	return rc;
}

/*
 * 记录本机决策用最近核实的时点。外部证明另带采样刻度，
 * 不能用它替换本机判定超时或关权的时间。
 */
static entelea_result_t mark(struct entelea_broker *b,
			     struct entelea_admission_entry *e, uint64_t type,
			     entelea_result_t cause)
{
	const struct broker_event event = {
		.type = type, .cause = cause, .ticks = e->observed.ticks
	};

	return broker_record(b, e, &event);
}

/* 停止回音只抑制重发。停止窗口到期后仍查询原任务，不能释放其槽。 */
static entelea_result_t interrupt(struct entelea_broker *b,
				  struct entelea_admission_entry *e)
{
	entelea_result_t rc;

	if (e->view.stopped || e->proposal.cancel_id ||
	    e->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED)
		return ENTELEA_OK;
	if (!e->interrupted) {
		rc = invoke(b, e, ENTELEA_INTERRUPT, NULL, NULL);
		if (rc)
			return rc;
		e->interrupted = true;
	}
	if (e->view.reason &&
	    e->observed.ticks - e->closing_at >= e->stop_window) {
		e->view.stop_error = ENTELEA_E_TIMEOUT;
		return ENTELEA_E_TIMEOUT;
	}
	return ENTELEA_OK;
}

/*
 * 先尝试持久化关权，再通知执行端。即使介质失效也要尝试停止。
 * 关权失败优先返回存储错误，停止失败不会撤销已落盘的结论。
 */
static entelea_result_t shut(struct entelea_broker *b,
			     struct entelea_admission_entry *e,
			     entelea_result_t cause)
{
	entelea_result_t rc = mark(b, e, BROKER_CLOSE, cause);
	entelea_result_t stop = interrupt(b, e);

	if (rc || stop)
		return rc ? rc : stop;
	return cause == ENTELEA_E_CANCELLED ? ENTELEA_OK : cause;
}

/* 受理的取消已经持久化。即使异步证据抢在下一轮之前到达也先关权。 */
bool broker_cancelling(const struct entelea_broker *b, uint64_t id)
{
	size_t i;

	for (i = 0; i < b->count; i++)
		if (b->entries[i].proposal.cancel_id == id &&
		    b->entries[i].receipt.result == ENTELEA_PENDING)
			return true;
	return false;
}

/*
 * 取消已被受理时应先遵守该决定。否则，动作期限与独立观察窗口
 * 均可结束等待。观察窗口从实际提交算起，到达上界即失效。
 */
static entelea_result_t check(struct entelea_broker *b,
			      struct entelea_admission_entry *e)
{
	entelea_result_t rc = broker_check(b, e, false);

	if (broker_cancelling(b, e->receipt.request_id))
		return ENTELEA_E_CANCELLED;
	if (!rc && e->proposal.effect == 2 && e->view.submission &&
	    !e->confirmed && e->observed.ticks - e->submitted_at >= e->window)
		return ENTELEA_E_TIMEOUT;
	return rc;
}

/*
 * 仅从本次启动新受理的条目进入一次。先持久化 RUNNING，
 * 使准备或交接期间崩溃时恢复方只会按原引用查询。准备通过
 * 仍不足以证明执行端已经接手，更不能证明外部效果已发生。
 */
static entelea_result_t dispatch(struct entelea_broker *b,
				 struct entelea_admission_entry *e)
{
	entelea_result_t rc = check(b, e);

	if (rc)
		return shut(b, e, rc);
	rc = mark(b, e, BROKER_START, ENTELEA_OK);
	if (rc)
		return rc;
	rc = invoke(b, e, ENTELEA_PREPARE, NULL, NULL);
	if (rc)
		return shut(b, e, rc);
	/* 存储或准备可能耗时，不能复用写 RUNNING 前的授权判断。 */
	rc = check(b, e);
	if (rc)
		return shut(b, e, rc);
	return invoke(b, e, ENTELEA_DISPATCH, NULL, NULL);
}

/*
 * 控制回执和原动作回执各自迁移。收到取消申请或停止回音
 * 只能表明请求已送达，原任务有停止证明后才允许控制操作成功。
 */
static entelea_result_t advance_control(struct entelea_broker *b,
					struct entelea_admission_entry *e)
{
	struct entelea_admission_entry *target;
	entelea_result_t rc;

	target = broker_find(b, e->proposal.cancel_id, 0);
	if (!target || target->view.ref.source != e->proposal.cancel_source ||
	    target->view.ref.generation != e->proposal.cancel_generation)
		return ENTELEA_E_CONFLICT;
	if (e->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED) {
		rc = mark(b, e, BROKER_START, ENTELEA_OK);
		if (rc)
			return rc;
	}
	if (target->view.stopped && target->view.reason)
		return mark(b, e, BROKER_CONTROL_DONE, ENTELEA_OK);
	return ENTELEA_PENDING;
}

/*
 * 轮询和外部对账都经过此处。先核验证据来源，再复核仍在执行的
 * 请求，避免查询跨过截止点后采信迟到成功。已经关闭的任务仍可
 * 接收用量、停止和清理事实，但不能再发新的逐项许可。
 */
entelea_result_t broker_receive(struct entelea_broker *b,
				struct entelea_admission_entry *e,
				const struct entelea_broker_evidence *proof)
{
	const struct entelea_broker_runtime *rt = b->storage->runtime;
	struct broker_event event = { .type = BROKER_PROOF };
	entelea_result_t rc, cause = ENTELEA_OK;
	bool next = proof->kind == ENTELEA_NEXT_ITEM;

	if (!rt->verify)
		return ENTELEA_E_UNAVAILABLE;
	if (proof->length > sizeof(proof->data))
		return ENTELEA_E_RANGE;
	rc = broker_status(rt->verify(rt->context, proof));
	if (rc)
		return rc;
	if (e->disputed)
		return ENTELEA_E_CONFLICT;
	if (e->receipt.state == ENTELEA_RECEIPT_STATE_RUNNING) {
		cause = check(b, e);
		if (cause) {
			cause = shut(b, e, cause);
			if (b->blocked)
				return cause;
		}
	}
	if (next && (e->restored || e->view.reason))
		return cause ? cause : ENTELEA_E_STALE;
	event.proof = *proof;
	event.ticks = e->observed.ticks;
	rc = broker_record(b, e, &event);
	if (e->disputed)
		return ENTELEA_E_CONFLICT;
	/* 证明已记录。按幂等重放处理，跳过下方的逐项提交。 */
	if (rc == ENTELEA_PENDING)
		return cause;
	if (rc)
		return rc;
	if (!next)
		return cause;
	/* 许可已持久消费。撤权先到或响应丢失均不能重用这一序号。 */
	rc = check(b, e);
	if (rc)
		return shut(b, e, rc);
	return invoke(b, e, ENTELEA_COMMIT_ITEM, proof, NULL);
}

entelea_result_t
entelea_broker_reconcile(struct entelea_broker *b,
			 const struct entelea_broker_context *c,
			 const struct entelea_broker_evidence *p)
{
	struct entelea_admission_entry *e;
	entelea_result_t rc;

	if (!b || !c || !p || !p->sequence || !p->ref.request)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;
	rc = broker_writer(b);
	if (rc)
		return broker_leave(b, rc);

	/*
	 * 先限定归属设备和本机 Broker，再按请求号取记录。
	 * 外部发送者无法直接提供本机回执的下一状态。
	 */
	if (c->source_id != b->storage->source_id ||
	    p->ref.device != b->storage->device_id ||
	    p->ref.source != c->source_id)
		return broker_leave(b, ENTELEA_E_CONFLICT);
	e = broker_find(b, p->ref.request, 0);
	if (!e)
		return broker_leave(b, ENTELEA_E_STALE);
	rc = broker_receive(b, e, p);
	return broker_leave(b, rc);
}

/*
 * 只确认已持久化的执行结果。回音或确认记录丢失时，可对原引用
 * 重复确认。这里不重新派发动作，也不把消费确认当作清理证明。
 */
static entelea_result_t acknowledge(struct entelea_broker *b,
				    struct entelea_admission_entry *e)
{
	entelea_result_t rc = invoke(b, e, ENTELEA_ACK_RESULT, NULL, NULL);

	if (rc)
		return rc;
	return mark(b, e, BROKER_ACK, ENTELEA_OK);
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
 * 每轮最多一次查询，错误和待处理同样复核期限。ACK 的重试独立于
 * 任务交接，且只能发生在终态与结果已经作为同一笔记录落盘之后。
 */
static entelea_result_t poll(struct entelea_broker *b,
			     struct entelea_admission_entry *e,
			     enum priority *priority)
{
	struct entelea_broker_evidence p = { 0 };
	entelea_result_t stop = ENTELEA_OK, rc, err, ack = ENTELEA_OK;
	bool running = e->receipt.state == ENTELEA_RECEIPT_STATE_RUNNING;

	*priority = PORT_FAILED;
	if (running) {
		err = check(b, e);
		if (err)
			stop = shut(b, e, err);
	} else if (e->view.reason && !e->view.stopped) {
		/* 即使撤权也尝试更新停止计时，但不能改写原结论。 */
		broker_check(b, e, false);
		stop = interrupt(b, e);
	}
	if (b->blocked)
		return stop ? stop : ENTELEA_E_STATE;
	rc = invoke(b, e, ENTELEA_POLL, NULL, &p);
	if (!rc)
		rc = broker_receive(b, e, &p);

	/*
	 * 轮询没有带回可采信证明时也可能已经跨期。
	 * 只复查仍在运行的任务，避免覆盖先前结论或重复发停。
	 */
	if (e->receipt.state == ENTELEA_RECEIPT_STATE_RUNNING && !b->blocked) {
		err = check(b, e);
		if (err)
			stop = shut(b, e, err);
	}
	if (!b->blocked && e->done && !e->view.acknowledged &&
	    e->receipt.result != ENTELEA_PENDING)
		ack = acknowledge(b, e);
	if (b->blocked)
		return ack ? ack : rc;
	if (rc < 0 && rc != ENTELEA_E_TIMEOUT)
		return rc;
	if (ack)
		return ack;
	if (stop) {
		*priority = stop == ENTELEA_E_TIMEOUT && running ?
			DEADLINE : STOP_FAILED;
		return stop;
	}
	if (rc == ENTELEA_E_TIMEOUT && e->view.reason == rc)
		*priority = DEADLINE;
	return e->done && e->view.acknowledged && e->view.released ?
		ENTELEA_OK : rc;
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

entelea_result_t entelea_broker_step(struct entelea_broker *b)
{
	struct round_result status = { .code = ENTELEA_PENDING };
	entelea_result_t rc;
	struct entelea_admission_entry *e;
	enum priority priority;
	size_t i, before;

	if (!b)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;
	rc = broker_writer(b);
	if (rc)
		return broker_leave(b, rc);

	/*
	 * 保存本轮起点，用于识别只推进了停止或确认记录的情况。
	 * 先接纳一个控制请求，让后续扫描能及时看见取消决定。
	 */
	before = b->committed_floor;
	if (!b->blocked) {
		rc = broker_dequeue(b, true);
		collect(&status, b->blocked, PORT_FAILED, rc);
	}
	/* 一条坏报告不能饿死其他请求。隔离时保留停止通道，禁止交接。 */
	for (i = 0; i < b->count; i++) {
		e = &b->entries[i];
		if (e->proposal.cancel_id || e->view.released)
			continue;
		if (b->blocked) {
			interrupt(b, e);
			continue;
		}
		if (e->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED &&
		    !e->restored) {
			if (broker_cancelling(b, e->receipt.request_id)) {
				rc = shut(b, e, ENTELEA_E_CANCELLED);
				collect(&status, b->blocked, PORT_FAILED, rc);
			}
			continue;
		}
		rc = poll(b, e, &priority);
		collect(&status, b->blocked, priority, rc);
	}
	for (i = 0; !b->blocked && i < b->count; i++) {
		e = &b->entries[i];
		/* 第二遍再看控制回执，使本轮取得的停止证明立即生效。 */
		if (e->proposal.cancel_id && !e->view.released) {
			rc = advance_control(b, e);
			collect(&status, b->blocked, PORT_FAILED, rc);
		}
	}
	if (!b->blocked) {
		rc = broker_dequeue(b, false);
		collect(&status, b->blocked, PORT_FAILED, rc);
	}
	for (i = 0; !b->blocked && i < b->count; i++) {
		e = &b->entries[i];

		/*
		 * 每轮最多消费一个普通调度权。恢复出的受理记录只对账，
		 * 即使幂等声明为真也不能从这里重新交接。
		 */
		if (!e->proposal.cancel_id && !e->restored &&
		    e->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED) {
			rc = dispatch(b, e);
			priority = rc == ENTELEA_E_TIMEOUT ?
				DEADLINE : PORT_FAILED;
			collect(&status, b->blocked, priority, rc);
			break;
		}
	}
	/* 本轮可能已经关权或补确认，但下一份执行证明仍在等待。 */
	if (status.code == ENTELEA_PENDING && before != b->committed_floor)
		status.code = ENTELEA_OK;
	if (b->blocked && status.code >= 0)
		status.code = ENTELEA_E_STATE;
	if (status.code == ENTELEA_PENDING)
		status.code = ENTELEA_E_UNAVAILABLE;
	return broker_leave(b, status.code);
}
