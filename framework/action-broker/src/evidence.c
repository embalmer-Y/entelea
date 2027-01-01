/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

/* 唯一改变回执的入口。复用五字段迁移表，拒绝终态改写和跳步。 */
static entelea_result_t transition(struct entelea_admission_entry *entry,
				   uint32_t state, entelea_result_t code,
				   uint32_t effect)
{
	struct entelea_action_receipt next = entry->receipt;
	bool replay;

	next.state = state;
	next.result = code;
	next.effect = effect;
	return entelea_action_receipt_apply_update(&entry->receipt,
						   &next, &replay);
}

/*
 * 调用者须先取得执行成功，并在需要外部确认时取得独立观测。
 * 这里只把已经核清的效果映射到回执，不能从成功码推断实际效果。
 */
static entelea_result_t success(struct entelea_admission_entry *entry)
{
	return transition(entry, ENTELEA_RECEIPT_STATE_SUCCEEDED, ENTELEA_OK,
			  entry->confirmed ? ENTELEA_RECEIPT_EFFECT_CONFIRMED :
			  ENTELEA_RECEIPT_EFFECT_NONE);
}

/*
 * 调用方结论和执行端是否停止是两个事实。关权后先固定原因，
 * 停止、结果确认和清理可在后续各自到达。不能用关权推断已撤销效果。
 */
static entelea_result_t close_rights(struct entelea_admission_entry *entry,
				     entelea_result_t cause)
{
	struct entelea_broker_view *view = &entry->view;
	bool waiting = entry->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED;
	uint32_t unknown = ENTELEA_RECEIPT_EFFECT_UNKNOWN;

	if (entry->disputed)
		return ENTELEA_E_CONFLICT;
	if (cause >= 0 || view->reason ||
	    entry->receipt.result != ENTELEA_PENDING)
		return ENTELEA_E_STATE;
	view->reason = cause;
	entry->closing_at = entry->observed.ticks;
	/* 尚未派发或纯本地控制请求不持有外部执行引用。 */
	if (waiting || entry->proposal.cancel_id) {
		view->stopped = true;
		view->cleaned = true;
		view->released = true;
		view->uncertain = false;
	} else {
		view->uncertain = !view->stopped;
	}

	/*
	 * 开始运行后超时按失败处理。只有合同已排除外部效果才记 NONE。
	 * 运行中取消则统一记 UNKNOWN，保持原有五字段迁移规则。
	 */
	if (!waiting && cause == ENTELEA_E_TIMEOUT)
		return transition(entry, ENTELEA_RECEIPT_STATE_FAILED, cause,
				  entry->proposal.effect == 1 ?
				  ENTELEA_RECEIPT_EFFECT_NONE : unknown);
	return transition(entry, ENTELEA_RECEIPT_STATE_CANCELLED,
			  ENTELEA_E_CANCELLED, waiting ?
			  ENTELEA_RECEIPT_EFFECT_NONE : unknown);
}

/*
 * writer 标识签发原调度权的代次。重启后的新写入者可以补记旧证据，
 * 但不能把证明中的 writer 换成本次启动代次。
 */
static bool bound(const struct entelea_broker_ref *left,
		  const struct entelea_broker_ref *right)
{
	return left->device == right->device && left->source == right->source &&
	       left->request == right->request &&
	       left->generation == right->generation &&
	       left->writer == right->writer;
}

/* 逐项许可与实际提交是两个事件。许可已消费但应答丢失时只查原事件。 */
static entelea_result_t item(struct entelea_admission_entry *entry,
			     const struct entelea_broker_evidence *evidence)
{
	const struct entelea_broker_view *view = &entry->view;
	size_t units = ENTELEA_COST_UNITS;

	if (!(entry->proposal.flags & ENTELEA_OP_STREAM) ||
	    view->reason || entry->done || view->stopped || entry->item ||
	    evidence->submission <= view->submission ||
	    !broker_scope(&evidence->scope, &entry->proposal.scope) ||
	    !broker_fits(&view->usage, &evidence->usage) ||
	    evidence->usage.value[units] <= view->usage.value[units] ||
	    evidence->ticks != entry->observed.ticks ||
	    evidence->ticks < entry->submitted_at || (view->submission &&
	     evidence->ticks - entry->submitted_at < entry->interval) ||
	    (entry->proposal.effect == 2 && view->submission &&
	     !entry->confirmed))
		return ENTELEA_E_PERM;

	/*
	 * 先占住这次许可对应的累计上限。执行端回音丢失期间，
	 * 不能让其他子请求重复使用同一份额度。
	 */
	entry->reserved = evidence->usage;
	entry->item = evidence->submission;
	entry->item_at = evidence->ticks;
	return ENTELEA_OK;
}

/*
 * 提交号按请求单调递增。连续操作还要证明本次提交对应已消费的
 * 那份许可，核对实际发生时间、累计数量和范围，防止串用授权。
 */
static entelea_result_t
submitted(struct entelea_admission_entry *entry,
	  const struct entelea_broker_evidence *evidence)
{
	struct entelea_broker_view *view = &entry->view;

	if (!evidence->submission || evidence->submission <= view->submission ||
	    evidence->ticks < entry->submitted_at || entry->done ||
	    view->stopped)
		return ENTELEA_E_CONFLICT;
	if (entry->proposal.flags & ENTELEA_OP_STREAM) {
		if (evidence->submission != entry->item ||
		    evidence->ticks < entry->item_at ||
		    evidence->usage.value[ENTELEA_COST_UNITS] <=
		    view->usage.value[ENTELEA_COST_UNITS] ||
		    !broker_fits(&evidence->usage, &entry->reserved) ||
		    !broker_scope(&evidence->scope, &entry->proposal.scope))
			return ENTELEA_E_CONFLICT;
		entry->item = 0;
	} else if (view->submission) {
		return ENTELEA_E_CONFLICT;
	}
	view->submission = evidence->submission;
	entry->submitted_at = evidence->ticks;
	/* 上一次采样只能证明上一次提交，不能跟随流延续到下一项。 */
	entry->confirmed = false;
	return ENTELEA_OK;
}

/*
 * 独立观测要同时匹配实际提交号、通道、校准代次和判据。
 * 采样不得早于提交，也不能落在观察窗口右端点。先有观测时只记
 * 确认事实，等执行结果到达后再决定能否结算。
 */
static entelea_result_t readback(struct entelea_admission_entry *entry,
				 const struct entelea_broker_evidence *evidence)
{
	if (entry->confirmed || entry->proposal.effect != 2 ||
	    !evidence->submission ||
	    entry->view.submission != evidence->submission ||
	    entry->channel != evidence->channel ||
	    entry->sensor != evidence->sensor ||
	    evidence->observation != entry->proposal.observation ||
	    !evidence->confirmed)
		return ENTELEA_E_CONFLICT;
	if (evidence->ticks < entry->submitted_at ||
	    evidence->ticks - entry->submitted_at >= entry->window)
		return ENTELEA_E_STALE;
	entry->confirmed = true;
	if (entry->done && entry->receipt.result == ENTELEA_PENDING)
		return success(entry);
	return ENTELEA_OK;
}

/* 执行结果可以迟到。已持久化的超时、撤权和取消不会被覆盖。 */
static entelea_result_t result(struct entelea_admission_entry *entry,
			       const struct entelea_broker_evidence *evidence)
{
	struct entelea_broker_view *view = &entry->view;

	if (entry->done || evidence->result == ENTELEA_E_NOT_SENT ||
	    (evidence->result && !entelea_receipt_combination_is_valid(
		ENTELEA_RECEIPT_STATE_FAILED, evidence->result,
		ENTELEA_RECEIPT_EFFECT_UNKNOWN)))
		return ENTELEA_E_CONFLICT;
	entry->done = true;
	view->stopped = true;
	view->uncertain = false;
	/* 迟到结果仍需要消费确认，但不再替换已定的回执和结果字节。 */
	if (entry->receipt.result != ENTELEA_PENDING)
		return ENTELEA_OK;
	if (evidence->result)
		return transition(entry, ENTELEA_RECEIPT_STATE_FAILED,
				  evidence->result,
				  entry->proposal.effect == 1 ?
				  ENTELEA_RECEIPT_EFFECT_NONE :
				  ENTELEA_RECEIPT_EFFECT_UNKNOWN);
	if (entry->item || (entry->proposal.effect == 2 && !view->submission))
		return ENTELEA_E_CONFLICT;

	/*
	 * 缺少回读时这些字节只是内部候选。inspect 会清除副本中的
	 * 长度和内容，直到成功终态已提交。
	 */
	memcpy(view->data, evidence->data, evidence->length);
	view->length = evidence->length;
	if (entry->proposal.effect == 2 && !entry->confirmed)
		return ENTELEA_OK;
	return success(entry);
}

static entelea_result_t
apply_proof(struct entelea_admission_entry *entry,
	    const struct entelea_broker_evidence *evidence)
{
	struct entelea_broker_view *view = &entry->view;

	if (entry->disputed)
		return ENTELEA_E_CONFLICT;

	/*
	 * 只有独立证明未交付且没有既有执行事实，才可按未发处理。
	 * 同一证明在受理态走取消迁移，在运行态走未送达失败迁移。
	 */
	if (evidence->kind == ENTELEA_NOT_DELIVERED) {
		if (view->submission || entry->done || view->stopped ||
		    view->sequence)
			return ENTELEA_E_CONFLICT;
		if (entry->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED)
			return close_rights(entry, ENTELEA_E_NOT_SENT);
		view->stopped = true;
		view->uncertain = false;
		view->cleaned = true;
		if (entry->receipt.result != ENTELEA_PENDING)
			return ENTELEA_OK;
		return transition(entry, ENTELEA_RECEIPT_STATE_FAILED,
				  ENTELEA_E_NOT_SENT,
				  ENTELEA_RECEIPT_EFFECT_NONE);
	}
	if (entry->receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED) {
		/*
		 * 已核实的执行事实与账本初态冲突。把矛盾本身持久化，
		 * 不把它解释成已派发，更不能采信后来的未送达并释放。
		 */
		entry->disputed = true;
		entry->restored = true;
		view->uncertain = true;
		return ENTELEA_OK;
	}
	switch (evidence->kind) {
	case ENTELEA_NEXT_ITEM:
		return item(entry, evidence);
	case ENTELEA_SUBMITTED:
		return submitted(entry, evidence);
	case ENTELEA_READBACK:
		return readback(entry, evidence);
	case ENTELEA_RESULT:
		return result(entry, evidence);
	case ENTELEA_STOPPED:
		if (!view->reason || view->stopped)
			return ENTELEA_E_STATE;
		view->stopped = true;
		view->uncertain = false;
		return ENTELEA_OK;

	/*
	 * 清理证明必须对应已停止并已结算的请求。是否能归还预留
	 * 还要在下方结合结果消费情况判断。
	 */
	case ENTELEA_CLEANED:
		if (!view->stopped || view->cleaned ||
		    entry->receipt.result == ENTELEA_PENDING)
			return ENTELEA_E_STATE;
		view->cleaned = true;
		return ENTELEA_OK;
	default:
		return ENTELEA_E_INVALID;
	}
}

/* 只验证值，不访问介质。相同序号的相同事实返回内部的“已记录”。 */
static entelea_result_t proof(struct entelea_admission_entry *entry,
			      const struct entelea_broker_evidence *evidence,
			      const uint8_t hash[32])
{
	struct entelea_broker_view *view = &entry->view;
	entelea_result_t rc;

	if (!evidence->kind || evidence->kind > ENTELEA_NEXT_ITEM)
		return ENTELEA_E_INVALID;
	if (!evidence->sequence || !bound(&evidence->ref, &view->ref) ||
	    evidence->revision != entry->revision ||
	    evidence->epoch != entry->timebase.epoch ||
	    evidence->clock_id != entry->timebase.clock_id ||
	    evidence->ticks < entry->born ||
	    memcmp(evidence->command, entry->command, 32) ||
	    entry->proposal.cancel_id)
		return ENTELEA_E_CONFLICT;

	/*
	 * 仅保留最后一条证明的摘要。同序同内容可安全重放，
	 * 同序异内容是冲突，更旧序号或跳号都不得推进状态。
	 */
	if (evidence->sequence == view->sequence)
		return memcmp(entry->last, hash, 32) ? ENTELEA_E_CONFLICT :
		       ENTELEA_PENDING;
	if (evidence->sequence < view->sequence)
		return ENTELEA_E_STALE;
	if (evidence->sequence - view->sequence != 1 || view->released ||
	    !broker_fits(&view->usage, &evidence->usage) ||
	    !broker_fits(&evidence->usage, &entry->proposal.budget))
		return ENTELEA_E_CONFLICT;
	if ((evidence->kind != ENTELEA_RESULT &&
	     (evidence->result || evidence->length)) ||
	    (evidence->length && evidence->result) ||
	    (evidence->confirmed && evidence->kind != ENTELEA_READBACK))
		return ENTELEA_E_INVALID;
	if (evidence->ticks > entry->observed.ticks && !view->reason &&
	    entry->receipt.state == ENTELEA_RECEIPT_STATE_RUNNING)
		return ENTELEA_E_STALE;
	rc = apply_proof(entry, evidence);
	if (rc)
		return rc;
	view->sequence = evidence->sequence;
	if (evidence->kind != ENTELEA_NEXT_ITEM && !entry->disputed)
		view->usage = evidence->usage;

	/*
	 * 没有执行结果时不需要消费确认。有结果时允许两种到达顺序，
	 * 另一条路径在 BROKER_ACK 分支检查此前是否已经清理。
	 */
	if (view->cleaned && (!entry->done || view->acknowledged))
		view->released = true;
	memcpy(entry->last, hash, 32);
	return ENTELEA_OK;
}

/*
 * 现场提交和账本重建使用同一张迁移表。entry 是可丢弃的候选副本，
 * 此处只计算状态，既不写介质也不通知执行端。失败时调用者丢弃
 * 整个候选，包含已改动的时点、状态位和用量。
 */
entelea_result_t broker_apply(struct entelea_broker *broker,
			      struct entelea_admission_entry *entry,
			      const struct broker_event *event,
			      const uint8_t digest[32])
{
	struct entelea_broker_view *view = &entry->view;
	struct entelea_admission_entry *target;

	entry->observed.ticks = event->ticks;
	if (event->type != BROKER_CLOSE && event->cause)
		return ENTELEA_E_STATE;
	switch (event->type) {
	case BROKER_START:
		view->uncertain = !entry->proposal.cancel_id;
		if (entry->receipt.state != ENTELEA_RECEIPT_STATE_ACCEPTED)
			return ENTELEA_E_STATE;
		return transition(entry, ENTELEA_RECEIPT_STATE_RUNNING,
				  ENTELEA_PENDING, ENTELEA_RECEIPT_EFFECT_NONE);
	case BROKER_CLOSE:
		return close_rights(entry, event->cause);
	case BROKER_PROOF:
		return proof(entry, &event->proof, digest);
	case BROKER_ACK:
		if (!entry->done || entry->receipt.result == ENTELEA_PENDING ||
		    view->acknowledged)
			return ENTELEA_E_STATE;
		view->acknowledged = true;
		view->released = view->cleaned;
		return ENTELEA_OK;
	case BROKER_CONTROL_DONE:
		target = broker_find(broker, entry->proposal.cancel_id, 0);
		if (!target || !target->view.stopped || !target->view.reason)
			return ENTELEA_E_STATE;
		view->stopped = true;
		view->cleaned = true;
		view->released = true;
		return success(entry);
	default:
		return ENTELEA_E_CORRUPT;
	}
}
