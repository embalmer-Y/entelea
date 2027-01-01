/* SPDX-License-Identifier: Apache-2.0 */
#include "guard_internal.h"

bool guard_owner_equal(const struct entelea_principal *left,
			  const struct entelea_principal *right)
{
	return left->device_id == right->device_id &&
	       left->subject_id == right->subject_id &&
	       left->instance_id == right->instance_id &&
	       left->generation == right->generation &&
	       left->credential_revision == right->credential_revision &&
	       left->security_revision == right->security_revision &&
	       left->revocation_epoch == right->revocation_epoch &&
	       left->scope_id == right->scope_id;
}

bool guard_action_equal(struct entelea_broker_ref left,
			struct entelea_broker_ref right)
{
	return left.device == right.device && left.source == right.source &&
	       left.request == right.request &&
	       left.generation == right.generation &&
	       left.writer == right.writer;
}

bool guard_equal(struct entelea_guard_ref left, struct entelea_guard_ref right)
{
	return left.serial && left.serial == right.serial &&
	       left.domain == right.domain && left.item == right.item &&
	       guard_action_equal(left.action, right.action);
}

/* 时基改变必须由独立恢复路径确认，不能自动接受较小的重启刻度。 */
entelea_result_t guard_sample(struct guard_clock *clock, entelea_instant_t now,
			      const struct entelea_timebase *current)
{
	entelea_result_t rc;

	if (clock->basis.clock_id)
		rc = entelea_clock_check_progress(clock->last, &clock->basis,
						  now, current);
	else
		rc = entelea_instant_check_timebase(now, current, current);
	if (!rc) {
		clock->last = now;
		clock->basis = *current;
	}
	return rc;
}

entelea_result_t guard_capture(const struct entelea_broker_job *job,
			       uint64_t device, uint64_t domain,
			       struct guard_job *saved)
{
	const struct entelea_broker_proposal *proposal;
	struct entelea_broker_ref action;
	uint64_t item = 1;

	if (!job || !job->owner || !job->proposal || !job->command)
		return ENTELEA_E_INVALID;
	action = job->ref;
	proposal = job->proposal;
	if (!action.device || !action.source || !action.request ||
	    !action.generation ||
	    !action.writer || !job->revision ||
	    proposal->length > sizeof(proposal->arguments) ||
	    proposal->count > ENTELEA_BROKER_RESOURCES ||
	    entelea_action_request_validate(&proposal->request))
		return ENTELEA_E_INVALID;
	if (!job->owner->subject_id || !job->owner->generation ||
	    !job->owner->instance_id || !job->owner->security_revision ||
	    !job->owner->credential_revision || !job->owner->scope_id ||
	    !job->owner->revocation_epoch || !proposal->profile ||
	    !proposal->epoch ||
	    !proposal->approval || !proposal->permit)
		return ENTELEA_E_INVALID;
	if (action.device != device || job->owner->device_id != device ||
	    proposal->target.device != device ||
	    proposal->target.generation != action.generation ||
	    proposal->request.request_id != action.request ||
	    proposal->request.target_kind != ENTELEA_ACTION_PLATFORM_OPERATION)
		return ENTELEA_E_PERM;

	/* 流的初次 DISPATCH 只建立运行环境，逐项许可才允许交付。 */
	if (proposal->flags & ENTELEA_OP_STREAM) {
		if (!job->item || !job->item->submission ||
		    job->item->kind != ENTELEA_NEXT_ITEM ||
		    !guard_action_equal(job->item->ref, action))
			return ENTELEA_E_PERM;
		item = job->item->submission;
	} else if (job->item) {
		return ENTELEA_E_INVALID;
	}
	*saved = (struct guard_job){
		.ref = { .action = action, .item = item, .domain = domain },
		.owner = *job->owner, .proposal = *proposal,
		.revision = job->revision, .sequence = job->sequence,
		.outcome = ENTELEA_GUARD_READY,
	};
	if (job->item)
		saved->item = *job->item;
	memcpy(saved->command, job->command, sizeof(saved->command));
	return ENTELEA_OK;
}

struct entelea_broker_job guard_restore(const struct guard_job *saved)
{
	return (struct entelea_broker_job){
		.ref = saved->ref.action, .proposal = &saved->proposal,
		.revision = saved->revision, .command = saved->command,
		.sequence = saved->sequence, .owner = &saved->owner,
		.item = saved->item.submission ? &saved->item : NULL,
	};
}

/* 槽回收不清除历史。同设备请求号唯一，换来源也不能重用。 */
entelea_result_t guard_reserve(struct guard_history *history,
			       struct guard_job *saved)
{
	struct entelea_guard_ref *free_entry = NULL;
	struct entelea_broker_ref action = saved->ref.action;
	size_t i;

	for (i = 0; i < GUARD_HISTORY; i++) {
		struct entelea_guard_ref *last = &history->last[i];

		if (!last->serial) {
			free_entry = last;
			continue;
		}
		if (last->action.request != action.request)
			continue;
		if (!guard_action_equal(last->action, action))
			return ENTELEA_E_CONFLICT;
		if (history->cancelled[i])
			return ENTELEA_E_CANCELLED;
		if (saved->ref.item <= last->item)
			return ENTELEA_E_STALE;
		free_entry = last;
		break;
	}
	if (!free_entry)
		return ENTELEA_E_NOMEM;
	if (history->serial == UINT64_MAX)
		return ENTELEA_E_RANGE;
	saved->ref.serial = ++history->serial;
	*free_entry = saved->ref;
	return ENTELEA_OK;
}

void guard_cancel(struct guard_history *history, struct entelea_broker_ref action)
{
	size_t i;

	for (i = 0; i < GUARD_HISTORY; i++)
		if (guard_action_equal(history->last[i].action, action))
			history->cancelled[i] = true;
}

/* 调用方另查原始证明。未曾交出的内容不能借清理证明变成已交付。 */
entelea_result_t guard_finish(const struct guard_job *saved,
			      const struct entelea_guard_evidence *evidence)
{
	if (!evidence->proof ||
	    (evidence->outcome != ENTELEA_GUARD_SENT &&
	     evidence->outcome != ENTELEA_GUARD_DENIED))
		return ENTELEA_E_INVALID;
	if (!guard_equal(saved->ref, evidence->ref) ||
	    (saved->outcome != ENTELEA_GUARD_UNCERTAIN &&
	     saved->outcome != evidence->outcome))
		return ENTELEA_E_CONFLICT;
	if (!evidence->accounted || !evidence->released || !evidence->stopped)
		return ENTELEA_E_BUSY;
	return ENTELEA_OK;
}
