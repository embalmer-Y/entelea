/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

/* 唯一改变回执的入口。复用五字段迁移表，拒绝终态改写和跳步。 */
static entelea_result_t transition(struct entelea_admission_entry *e,
				   uint32_t state, entelea_result_t code,
				   uint32_t effect)
{
	struct entelea_action_receipt next = e->receipt;
	bool replay;

	next.state = state;
	next.result = code;
	next.effect = effect;
	return entelea_action_receipt_apply_update(&e->receipt, &next, &replay);
}

/*
 * 调用者须先取得执行成功，并在需要外部确认时取得独立观测。
 * 这里只把已经核清的效果映射到回执，不能从成功码推断实际效果。
 */
static entelea_result_t success(struct entelea_admission_entry *e)
{
	return transition(e, ENTELEA_RECEIPT_STATE_SUCCEEDED, ENTELEA_OK,
			  e->confirmed ? ENTELEA_RECEIPT_EFFECT_CONFIRMED :
			  ENTELEA_RECEIPT_EFFECT_NONE);
}

/*
 * 调用方结论和执行端是否停止是两个事实。关权后先固定原因，
 * 停止、结果确认和清理可在后续各自到达。不能用关权推断已撤销效果。
 */
static entelea_result_t close_rights(struct entelea_admission_entry *e,
				     entelea_result_t cause)
{
	struct entelea_broker_view *v = &e->view;
	bool waiting = e->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED;
	uint32_t unknown = ENTELEA_RECEIPT_EFFECT_UNKNOWN;

	if (e->disputed)
		return ENTELEA_E_CONFLICT;
	if (cause >= 0 || v->reason || e->receipt.result != ENTELEA_PENDING)
		return ENTELEA_E_STATE;
	v->reason = cause;
	e->closing_at = e->observed.ticks;
	/* 尚未派发或纯本地控制请求不持有外部执行引用。 */
	if (waiting || e->proposal.cancel_id) {
		v->stopped = true;
		v->cleaned = true;
		v->released = true;
		v->uncertain = false;
	} else {
		v->uncertain = !v->stopped;
	}

	/*
	 * 开始运行后超时按失败处理。只有合同已排除外部效果才记 NONE。
	 * 运行中取消则统一记 UNKNOWN，保持原有五字段迁移规则。
	 */
	if (!waiting && cause == ENTELEA_E_TIMEOUT)
		return transition(e, ENTELEA_RECEIPT_STATE_FAILED, cause,
				  e->proposal.effect == 1 ?
				  ENTELEA_RECEIPT_EFFECT_NONE : unknown);
	return transition(e, ENTELEA_RECEIPT_STATE_CANCELLED,
			  ENTELEA_E_CANCELLED, waiting ?
			  ENTELEA_RECEIPT_EFFECT_NONE : unknown);
}

/*
 * writer 标识签发原调度权的代次。重启后的新写入者可以补记旧证据，
 * 但不能把证明中的 writer 换成本次启动代次。
 */
static bool bound(const struct entelea_broker_ref *x,
		  const struct entelea_broker_ref *y)
{
	return x->device == y->device && x->source == y->source &&
	       x->request == y->request && x->generation == y->generation &&
	       x->writer == y->writer;
}

/* 逐项许可与实际提交是两个事件。许可已消费但应答丢失时只查原事件。 */
static entelea_result_t item(struct entelea_admission_entry *e,
			     const struct entelea_broker_evidence *p)
{
	const struct entelea_broker_view *v = &e->view;
	size_t units = ENTELEA_COST_UNITS;

	if (!(e->proposal.flags & ENTELEA_OP_STREAM) || v->reason || e->done ||
	    v->stopped || e->item || p->submission <= v->submission ||
	    !broker_scope(&p->scope, &e->proposal.scope) ||
	    !broker_fits(&v->usage, &p->usage) ||
	    p->usage.value[units] <= v->usage.value[units] ||
	    p->ticks != e->observed.ticks || p->ticks < e->submitted_at ||
	    (v->submission && p->ticks - e->submitted_at < e->interval) ||
	    (e->proposal.effect == 2 && v->submission && !e->confirmed))
		return ENTELEA_E_PERM;

	/*
	 * 先占住这次许可对应的累计上限。执行端回音丢失期间，
	 * 不能让其他子请求重复使用同一份额度。
	 */
	e->reserved = p->usage;
	e->item = p->submission;
	e->item_at = p->ticks;
	return ENTELEA_OK;
}

/*
 * 提交号按请求单调递增。连续操作还要证明本次提交对应已消费的
 * 那份许可，核对实际发生时间、累计数量和范围，防止串用授权。
 */
static entelea_result_t submitted(struct entelea_admission_entry *e,
				  const struct entelea_broker_evidence *p)
{
	struct entelea_broker_view *v = &e->view;

	if (!p->submission || p->submission <= v->submission ||
	    p->ticks < e->submitted_at || e->done || v->stopped)
		return ENTELEA_E_CONFLICT;
	if (e->proposal.flags & ENTELEA_OP_STREAM) {
		if (p->submission != e->item || p->ticks < e->item_at ||
		    p->usage.value[ENTELEA_COST_UNITS] <=
		    v->usage.value[ENTELEA_COST_UNITS] ||
		    !broker_fits(&p->usage, &e->reserved) ||
		    !broker_scope(&p->scope, &e->proposal.scope))
			return ENTELEA_E_CONFLICT;
		e->item = 0;
	} else if (v->submission) {
		return ENTELEA_E_CONFLICT;
	}
	v->submission = p->submission;
	e->submitted_at = p->ticks;
	/* 上一次采样只能证明上一次提交，不能跟随流延续到下一项。 */
	e->confirmed = false;
	return ENTELEA_OK;
}

/*
 * 独立观测要同时匹配实际提交号、通道、校准代次和判据。
 * 采样不得早于提交，也不能落在观察窗口右端点。先有观测时只记
 * 确认事实，等执行结果到达后再决定能否结算。
 */
static entelea_result_t readback(struct entelea_admission_entry *e,
				 const struct entelea_broker_evidence *p)
{
	if (e->confirmed || e->proposal.effect != 2 || !p->submission ||
	    e->view.submission != p->submission ||
	    e->channel != p->channel || e->sensor != p->sensor ||
	    p->observation != e->proposal.observation || !p->confirmed)
		return ENTELEA_E_CONFLICT;
	if (p->ticks < e->submitted_at ||
	    p->ticks - e->submitted_at >= e->window)
		return ENTELEA_E_STALE;
	e->confirmed = true;
	if (e->done && e->receipt.result == ENTELEA_PENDING)
		return success(e);
	return ENTELEA_OK;
}

/* 执行结果可以迟到。已持久化的超时、撤权和取消不会被覆盖。 */
static entelea_result_t result(struct entelea_admission_entry *e,
			       const struct entelea_broker_evidence *p)
{
	struct entelea_broker_view *v = &e->view;

	if (e->done || p->result == ENTELEA_E_NOT_SENT ||
	    (p->result && !entelea_receipt_combination_is_valid(
		ENTELEA_RECEIPT_STATE_FAILED, p->result,
		ENTELEA_RECEIPT_EFFECT_UNKNOWN)))
		return ENTELEA_E_CONFLICT;
	e->done = true;
	v->stopped = true;
	v->uncertain = false;
	/* 迟到结果仍需要消费确认，但不再替换已定的回执和结果字节。 */
	if (e->receipt.result != ENTELEA_PENDING)
		return ENTELEA_OK;
	if (p->result)
		return transition(e, ENTELEA_RECEIPT_STATE_FAILED, p->result,
				  e->proposal.effect == 1 ?
				  ENTELEA_RECEIPT_EFFECT_NONE :
				  ENTELEA_RECEIPT_EFFECT_UNKNOWN);
	if (e->item || (e->proposal.effect == 2 && !v->submission))
		return ENTELEA_E_CONFLICT;

	/*
	 * 缺少回读时这些字节只是内部候选。inspect 会清除副本中的
	 * 长度和内容，直到成功终态已提交。
	 */
	memcpy(v->data, p->data, p->length);
	v->length = p->length;
	if (e->proposal.effect == 2 && !e->confirmed)
		return ENTELEA_OK;
	return success(e);
}

static entelea_result_t apply_proof(struct entelea_admission_entry *e,
				    const struct entelea_broker_evidence *p)
{
	struct entelea_broker_view *v = &e->view;

	if (e->disputed)
		return ENTELEA_E_CONFLICT;

	/*
	 * 只有独立证明未交付且没有既有执行事实，才可按未发处理。
	 * 同一证明在受理态走取消迁移，在运行态走未送达失败迁移。
	 */
	if (p->kind == ENTELEA_NOT_DELIVERED) {
		if (v->submission || e->done || v->stopped || v->sequence)
			return ENTELEA_E_CONFLICT;
		if (e->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED)
			return close_rights(e, ENTELEA_E_NOT_SENT);
		v->stopped = true;
		v->uncertain = false;
		v->cleaned = true;
		if (e->receipt.result != ENTELEA_PENDING)
			return ENTELEA_OK;
		return transition(e, ENTELEA_RECEIPT_STATE_FAILED,
				  ENTELEA_E_NOT_SENT,
				  ENTELEA_RECEIPT_EFFECT_NONE);
	}
	if (e->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED) {
		/*
		 * 已核实的执行事实与账本初态冲突。把矛盾本身持久化，
		 * 不把它解释成已派发，更不能采信后来的未送达并释放。
		 */
		e->disputed = true;
		e->restored = true;
		v->uncertain = true;
		return ENTELEA_OK;
	}
	switch (p->kind) {
	case ENTELEA_NEXT_ITEM:
		return item(e, p);
	case ENTELEA_SUBMITTED:
		return submitted(e, p);
	case ENTELEA_READBACK:
		return readback(e, p);
	case ENTELEA_RESULT:
		return result(e, p);
	case ENTELEA_STOPPED:
		if (!v->reason || v->stopped)
			return ENTELEA_E_STATE;
		v->stopped = true;
		v->uncertain = false;
		return ENTELEA_OK;

	/*
	 * 清理证明必须对应已停止并已结算的请求。是否能归还预留
	 * 还要在下方结合结果消费情况判断。
	 */
	case ENTELEA_CLEANED:
		if (!v->stopped || v->cleaned ||
		    e->receipt.result == ENTELEA_PENDING)
			return ENTELEA_E_STATE;
		v->cleaned = true;
		return ENTELEA_OK;
	default:
		return ENTELEA_E_INVALID;
	}
}

/* 只验证值，不访问介质。相同序号的相同事实返回内部的“已记录”。 */
static entelea_result_t proof(struct entelea_admission_entry *e,
			      const struct entelea_broker_evidence *p,
			      const uint8_t hash[32])
{
	struct entelea_broker_view *v = &e->view;
	entelea_result_t rc;

	if (!p->kind || p->kind > ENTELEA_NEXT_ITEM)
		return ENTELEA_E_INVALID;
	if (!p->sequence || !bound(&p->ref, &v->ref) ||
	    p->revision != e->revision || p->epoch != e->timebase.epoch ||
	    p->clock_id != e->timebase.clock_id || p->ticks < e->born ||
	    memcmp(p->command, e->command, 32) || e->proposal.cancel_id)
		return ENTELEA_E_CONFLICT;

	/*
	 * 仅保留最后一条证明的摘要。同序同内容可安全重放，
	 * 同序异内容是冲突，更旧序号或跳号都不得推进状态。
	 */
	if (p->sequence == v->sequence)
		return memcmp(e->last, hash, 32) ? ENTELEA_E_CONFLICT :
		       ENTELEA_PENDING;
	if (p->sequence < v->sequence)
		return ENTELEA_E_STALE;
	if (p->sequence - v->sequence != 1 || v->released ||
	    !broker_fits(&v->usage, &p->usage) ||
	    !broker_fits(&p->usage, &e->proposal.budget))
		return ENTELEA_E_CONFLICT;
	if ((p->kind != ENTELEA_RESULT && (p->result || p->length)) ||
	    (p->length && p->result) ||
	    (p->confirmed && p->kind != ENTELEA_READBACK))
		return ENTELEA_E_INVALID;
	if (p->ticks > e->observed.ticks && !v->reason &&
	    e->receipt.state == ENTELEA_RECEIPT_STATE_RUNNING)
		return ENTELEA_E_STALE;
	rc = apply_proof(e, p);
	if (rc)
		return rc;
	v->sequence = p->sequence;
	if (p->kind != ENTELEA_NEXT_ITEM && !e->disputed)
		v->usage = p->usage;

	/*
	 * 没有执行结果时不需要消费确认。有结果时允许两种到达顺序，
	 * 另一条路径在 BROKER_ACK 分支检查此前是否已经清理。
	 */
	if (v->cleaned && (!e->done || v->acknowledged))
		v->released = true;
	memcpy(e->last, hash, 32);
	return ENTELEA_OK;
}

/*
 * 现场提交和账本重建使用同一张迁移表。e 是可丢弃的候选副本，
 * 此处只计算状态，既不写介质也不通知执行端。失败时调用者丢弃
 * 整个候选，包含已改动的时点、状态位和用量。
 */
entelea_result_t broker_apply(struct entelea_broker *b,
			      struct entelea_admission_entry *e,
			      const struct broker_event *event,
			      const uint8_t digest[32])
{
	struct entelea_broker_view *v = &e->view;
	struct entelea_admission_entry *target;

	e->observed.ticks = event->ticks;
	if (event->type != BROKER_CLOSE && event->cause)
		return ENTELEA_E_STATE;
	switch (event->type) {
	case BROKER_START:
		v->uncertain = !e->proposal.cancel_id;
		if (e->receipt.state != ENTELEA_RECEIPT_STATE_ACCEPTED)
			return ENTELEA_E_STATE;
		return transition(e, ENTELEA_RECEIPT_STATE_RUNNING,
				  ENTELEA_PENDING, ENTELEA_RECEIPT_EFFECT_NONE);
	case BROKER_CLOSE:
		return close_rights(e, event->cause);
	case BROKER_PROOF:
		return proof(e, &event->proof, digest);
	case BROKER_ACK:
		if (!e->done || e->receipt.result == ENTELEA_PENDING ||
		    v->acknowledged)
			return ENTELEA_E_STATE;
		v->acknowledged = true;
		v->released = v->cleaned;
		return ENTELEA_OK;
	case BROKER_CONTROL_DONE:
		target = broker_find(b, e->proposal.cancel_id, 0);
		if (!target || !target->view.stopped || !target->view.reason)
			return ENTELEA_E_STATE;
		v->stopped = true;
		v->cleaned = true;
		v->released = true;
		return success(e);
	default:
		return ENTELEA_E_CORRUPT;
	}
}
