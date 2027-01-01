/* SPDX-License-Identifier: Apache-2.0 */
#include "app_internal.h"

/*
 * 两条独立的调用链也可能各等对方的执行位置。从候选目标反向检查
 * 能否沿已有同步等待边走到请求方。异步边和已经完成的子项不占等待边。
 */
static bool circular_wait(struct app_store *store, const struct app_call *call)
{
	struct entelea_app_ref pending[APP_CALLS + 1];
	struct app_call *source = app_request(store, call->proposal.parent);
	bool seen[APP_CALLS] = { false };
	size_t head = 0, tail = 1, i;

	if (!source || !call->waiting || call->action != APP_INVOKE)
		return false;
	pending[0] = call->status.instance;
	while (head < tail) {
		struct entelea_app_ref current = pending[head++];

		if (app_same_ref(current, source->status.instance))
			return true;
		for (i = 0; i < APP_CALLS; i++) {
			struct app_call *child = &store->calls[i];
			struct app_call *parent;

			if (seen[i] || !child->waiting || child == call ||
			    child->action != APP_INVOKE || child->done ||
			    child->status.released || child->status.interrupted)
				continue;
			parent = app_request(store, child->proposal.parent);
			if (!parent || parent->done || parent->status.released ||
			    !app_same_ref(parent->status.instance, current))
				continue;
			/* 每条边至多入队一次，队列额外一项用于起点。 */
			seen[i] = true;
			pending[tail++] = child->status.instance;
		}
	}
	return false;
}

/* 只有真实等待边会形成死锁。异步分支仍受 Broker 的深度和额度限制。 */
static entelea_result_t check_parent(struct app_store *store,
				      const struct app_call *call,
				      const struct app_access_check *access)
{
	const struct app_call *parent;
	uint64_t id = call->proposal.parent;
	size_t depth = 1;

	if (access->parent != id)
		return ENTELEA_E_PERM;
	while (id) {
		if (++depth > APP_CALLS)
			return ENTELEA_E_RANGE;
		parent = app_request(store, id);
		if (!parent || !parent->status.attempted ||
		    parent->status.interrupted || parent->status.released ||
		    parent->done || parent->status.uncertain)
			return ENTELEA_E_PERM;
		if (depth == 2 && !app_same_owner(&parent->executor, &call->owner))
			return ENTELEA_E_PERM;
		id = parent->proposal.parent;
	}
	return circular_wait(store, call) ? ENTELEA_E_STATE : ENTELEA_OK;
}

/* 产物号与父号同时匹配仍不够。检查产生方是否确实成功且已被消费，
 * 防止把另一路成功或本路失败后残留的临时引用交给播放端。
 */
static entelea_result_t artifact_access(struct entelea_app_manager *manager,
					const struct app_call *call,
					const struct app_access_check *access)
{
	const struct app_call *producer =
		app_lookup(manager->config.store, access->producer);
	const struct app_call *parent =
		app_request(manager->config.store, call->proposal.parent);
	entelea_result_t rc;
	int order;

	if (!producer || !parent || !producer->status.acknowledged ||
	    producer->status.interrupted || producer->result ||
	    !producer->result_sequence ||
	    producer->proposal.parent != parent->ref.request ||
	    !app_same_owner(&producer->owner, &call->owner) ||
	    access->artifact_parent != parent->ref.request ||
	    access->artifact_purpose != call->proposal.scope.purpose ||
	    !app_same_ref(access->artifact_instance, parent->status.instance))
		return ENTELEA_E_PERM;
	rc = entelea_instant_compare(manager->now, &manager->clock,
				      access->artifact_until,
				      &access->artifact_base,
				      &manager->clock, &order);
	if (rc || order >= 0)
		return rc ? rc : ENTELEA_E_STALE;
	return ENTELEA_OK;
}

/* 装配端按命令解析访问事实，管理器不信任提案自报的用途和隔离状态。 */
entelea_result_t app_check_access(struct entelea_app_manager *manager,
				      struct app_call *call, bool first)
{
	const struct entelea_app_config *config = &manager->config;
	struct app_access_check access = { 0 };
	const unsigned int known = APP_READ | APP_WRITE | APP_EXECUTE |
				   APP_MODEL | APP_UPLOAD;
	entelea_result_t rc;

	rc = app_status(config->ports.access(config->upstream.context,
					      &call->proposal, &access));
	if (rc)
		return rc;
	if (!access.input_valid)
		return ENTELEA_E_INVALID;
	if (!access.isolated || access.sensitive ||
	    (access.artifact && !access.reference_valid) ||
	    (access.required & ~known) || (access.required & ~access.granted))
		return ENTELEA_E_PERM;
	if ((access.required & (APP_READ | APP_WRITE | APP_EXECUTE)) &&
	    !access.workspace)
		return ENTELEA_E_PERM;
	if ((access.required & APP_UPLOAD) &&
	    (!access.export_allowed || !(call->proposal.flags & ENTELEA_OP_EXPORT)))
		return ENTELEA_E_PERM;
	if (call->action != APP_PLATFORM) {
		const struct app_instance *slot =
			app_find(config->store, call->status.instance);

		if (!slot)
			return ENTELEA_E_STALE;
		if (slot->manifest.shadow != access.shadow)
			return ENTELEA_E_PERM;
	}
	if (access.artifact) {
		rc = artifact_access(manager, call, &access);
		if (rc)
			return rc;
	}
	if (first) {
		call->executor = access.executor;
		call->waiting = access.waiting;
	} else if (!app_same_owner(&access.executor, &call->executor) ||
		   call->waiting != access.waiting) {
		return ENTELEA_E_STALE;
	}
	return check_parent(config->store, call, &access);
}

/* 父请求号只用于关联，发送方必须是原执行实例。交付不明时不能
 * 凭猜测恢复权限。父项复核还要重复检查语义、依赖和授权修订。
 */
static entelea_result_t child_context(struct entelea_app_manager *manager,
				       const struct entelea_principal *caller,
				       struct entelea_broker_ref ref,
				       const struct entelea_broker_proposal *proposal)
{
	struct app_call *parent = app_lookup(manager->config.store, ref);
	uint64_t root;

	if (!parent || parent->action != APP_INVOKE || parent->done ||
	    parent->status.released || parent->status.interrupted ||
	    !parent->status.attempted || parent->status.uncertain ||
	    !app_same_owner(caller, &parent->executor))
		return ENTELEA_E_PERM;
	root = parent->proposal.root ? parent->proposal.root : ref.request;
	if (proposal->parent != ref.request || proposal->root != root ||
	    proposal->subject != caller->subject_id ||
	    proposal->flags & ENTELEA_OP_BACKGROUND)
		return ENTELEA_E_PERM;
	return app_check_call(manager, parent, false);
}

entelea_result_t app_stage_child(struct entelea_app_manager *manager,
				 const struct entelea_broker_context *context,
				 struct entelea_broker_ref parent,
				 const struct entelea_broker_proposal *proposal)
{
	struct entelea_principal caller;
	struct app_intent *empty = NULL;
	entelea_result_t rc;
	size_t i;

	if (!proposal || !proposal->request.request_id ||
	    proposal->length > sizeof(proposal->arguments))
		return ENTELEA_E_INVALID;
	rc = app_caller(manager, context, &caller);
	if (!rc)
		rc = child_context(manager, &caller, parent, proposal);
	if (rc)
		return rc;
	if (manager->closing)
		return ENTELEA_E_STATE;
	for (i = 0; i < APP_CALLS; i++) {
		struct app_intent *intent = &manager->intents[i];

		if (!intent->parent.request)
			empty = intent;
		else if (intent->proposal.request.request_id ==
			 proposal->request.request_id)
			return ENTELEA_E_CONFLICT;
	}
	if (!empty)
		return ENTELEA_E_BUSY;
	*empty = (struct app_intent){ parent, *proposal, caller };
	return ENTELEA_OK;
}

entelea_result_t app_take_child(struct entelea_app_manager *manager,
				const struct entelea_broker_context *context,
				uint64_t request_id,
				struct entelea_broker_proposal *out)
{
	struct entelea_principal caller;
	entelea_result_t rc;
	size_t i;

	if (!request_id || !out)
		return ENTELEA_E_INVALID;
	rc = app_caller(manager, context, &caller);
	if (rc)
		return rc;
	for (i = 0; i < APP_CALLS; i++) {
		struct app_intent *intent = &manager->intents[i];

		if (intent->proposal.request.request_id != request_id ||
		    !app_same_owner(&caller, &intent->owner))
			continue;
		rc = child_context(manager, &caller, intent->parent,
				   &intent->proposal);
		if (!rc)
			*out = intent->proposal;
		*intent = (struct app_intent){ 0 };
		return rc;
	}
	return ENTELEA_E_PERM;
}
