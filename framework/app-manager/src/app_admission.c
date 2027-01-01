/* SPDX-License-Identifier: Apache-2.0 */
#include "app_internal.h"

struct app_call *app_lookup(struct app_store *store,
			     struct entelea_broker_ref ref)
{
	size_t i;

	for (i = 0; i < APP_CALLS; i++) {
		const struct entelea_broker_ref *key = &store->calls[i].ref;

		if (key->request && key->request == ref.request &&
		    key->source == ref.source && key->device == ref.device &&
		    key->generation == ref.generation && key->writer == ref.writer)
			return &store->calls[i];
	}
	return NULL;
}

struct app_call *app_request(struct app_store *store, uint64_t request_id)
{
	size_t i;

	if (!request_id)
		return NULL;
	for (i = 0; i < APP_CALLS; i++)
		if (store->calls[i].ref.request == request_id)
			return &store->calls[i];
	return NULL;
}

/* 同一受理记录只可沿原路径推进。可选提供者或退化方案变化也需新申请。 */
static entelea_result_t bind_path(struct entelea_app_manager *manager,
				   struct app_call *call,
				   struct app_instance *slot, bool first)
{
	struct entelea_app_item path = { 0 };
	const struct entelea_app_entry *entry;
	const struct entelea_broker_proposal *proposal = &call->proposal;
	const struct entelea_call_target *target = &proposal->target;
	entelea_result_t rc;
	size_t i;

	entry = app_definition(slot, target->operation);
	if (!entry || entry->operation.interface_version != target->version)
		return ENTELEA_E_UNSUPPORTED;
	if (entry->operation.input_binding != target->input ||
	    entry->operation.output_binding != target->output ||
	    entry->input_size != proposal->length)
		return ENTELEA_E_INVALID;
	if (entry->purpose != proposal->scope.purpose ||
	    (entry->operation.read_only && proposal->effect != 1))
		return ENTELEA_E_PERM;
	if (entry->kind != ENTELEA_APP_CALL &&
	    (!(proposal->flags & ENTELEA_OP_BACKGROUND) || proposal->parent))
		return ENTELEA_E_PERM;
	rc = app_path(manager, &call->owner, slot, target->operation,
		      false, &path);
	if (rc)
		return rc;
	if (!first) {
		if (call->path.degraded != path.degraded)
			return ENTELEA_E_STALE;
		for (i = 0; i < slot->manifest.need_count; i++)
			if (!app_same_ref(path.providers[i], call->path.providers[i]))
				return ENTELEA_E_STALE;
	}
	path.entry = *entry;
	call->path = path;
	call->cooperates = entry->cooperative;
	return ENTELEA_OK;
}

/* 检查系统入口时不能以普通 App 调用权限替代维护许可。
 * 已停实例的同一代际不得再次启动，必须先重新发布新的实例引用。
 */
static entelea_result_t management(struct entelea_app_manager *manager,
				    struct app_call *call,
				    struct app_instance *slot,
				    const struct app_facts *facts)
{
	const struct entelea_broker_proposal *proposal = &call->proposal;
	const struct entelea_app_manifest *manifest = &slot->manifest;
	enum entelea_app_state state = slot->status.state;
	size_t i;

	if (call->action == APP_START) {
		if (manifest->start != proposal->target.operation)
			return ENTELEA_E_UNSUPPORTED;
		if (call->status.attempted)
			return state == ENTELEA_APP_FAILED ? ENTELEA_E_IO :
			       ENTELEA_OK;
		if (slot->spent || state != ENTELEA_APP_STOPPED)
			return ENTELEA_E_STATE;
		return app_path(manager, &call->owner, slot, 0, true, NULL);
	}
	if (manifest->stop != proposal->target.operation ||
	    (facts->protection && (!facts->maintenance ||
				   !(proposal->flags & ENTELEA_OP_PROTECTED))))
		return ENTELEA_E_PERM;
	if (call->status.attempted)
		return ENTELEA_OK;
	if (state == ENTELEA_APP_STOPPED || state == ENTELEA_APP_FAILED)
		return ENTELEA_E_STATE;
	for (i = 0; i < APP_CALLS; i++) {
		const struct app_call *other = &manager->config.store->calls[i];

		if (other != call && other->ref.request != call->ref.request &&
		    !other->status.released &&
		    app_same_ref(other->status.instance, manifest->instance))
			return ENTELEA_E_BUSY;
	}
	return app_maintenance(manager, manifest, &call->owner);
}

entelea_result_t app_check_call(struct entelea_app_manager *manager,
				struct app_call *call, bool first)
{
	const struct entelea_broker_proposal *proposal = &call->proposal;
	struct app_instance *slot;
	struct app_facts facts;
	entelea_result_t rc;

	if (call->status.instance.manager_generation != manager->config.generation &&
	    call->action != APP_PLATFORM)
		return ENTELEA_E_STALE;
	rc = app_check_access(manager, call, first);
	if (rc || call->action == APP_PLATFORM)
		return rc;
	slot = app_find(manager->config.store, call->status.instance);
	if (!slot || slot->manifest.package.app_id != proposal->target.app)
		return ENTELEA_E_STALE;
	rc = app_attest(manager, &slot->manifest, &call->owner, &facts);
	if (rc)
		return rc;
	if (call->action == APP_INVOKE)
		return bind_path(manager, call, slot, first);
	return management(manager, call, slot, &facts);
}

static enum app_action
action_for(const struct entelea_broker_proposal *proposal)
{
	if (proposal->request.target_kind == ENTELEA_ACTION_PLATFORM_OPERATION)
		return APP_PLATFORM;
	if (proposal->request.target_kind == ENTELEA_ACTION_APP_OPERATION)
		return APP_INVOKE;
	return proposal->flags & ENTELEA_OP_STOP ? APP_STOP : APP_START;
}

static struct entelea_app_ref
target_instance(const struct entelea_call_target *target)
{
	return (struct entelea_app_ref){
		target->manager, target->slot, target->generation,
	};
}

/* 保留一份普通容量供子调用推进，控制票据始终不经过此处。 */
static entelea_result_t reserve_call(void *context,
				      const struct entelea_broker_job *job)
{
	struct entelea_app_manager *manager = context;
	const struct entelea_app_config *config = &manager->config;
	struct app_store *store = config->store;
	struct app_call *empty = NULL;
	struct app_call next = {
		.ref = job->ref, .proposal = *job->proposal,
		.owner = *job->owner, .revision = job->revision,
		.status.instance = target_instance(&job->proposal->target),
		.action = action_for(job->proposal), .timebase = manager->clock,
		.outcome = ENTELEA_RESERVATION_UNCERTAIN,
	};
	size_t i, active = 0;
	entelea_result_t rc;

	if (manager->restricted || (manager->closing && next.action != APP_STOP))
		return ENTELEA_E_STATE;
	if (app_request(store, job->ref.request))
		return ENTELEA_E_CONFLICT;
	for (i = 0; i < APP_CALLS; i++) {
		struct app_call *call = &store->calls[i];

		if (!call->ref.request)
			empty = call;
		else if (!call->status.released)
			active++;
	}
	if (!empty)
		return ENTELEA_E_NOMEM;
	if (active >= config->slots ||
	    (!next.proposal.parent && next.action == APP_INVOKE &&
	     config->slots > 1 && active + 1 == config->slots))
		return ENTELEA_E_BUSY;
	rc = app_check_call(manager, &next, true);
	if (rc)
		return rc;
	memcpy(next.command, job->command, sizeof(next.command));
	*empty = next;
	return ENTELEA_OK;
}

static void finish_reservation(void *context,
			       const struct entelea_broker_ref *ref,
			       enum entelea_reservation_outcome outcome)
{
	struct entelea_app_manager *manager = context;
	struct app_call *call = app_lookup(manager->config.store, *ref);

	/* 与 reserve 在同一个独占区。只有明确未提交才能就地归还。 */
	if (!call) {
		manager->restricted = true;
		return;
	}
	if (outcome == ENTELEA_RESERVATION_ABORTED)
		*call = (struct app_call){ 0 };
	else
		call->outcome = outcome;
}

static entelea_result_t registered(void *context, uint64_t device,
				   uint64_t source, uint64_t writer)
{
	struct entelea_app_manager *manager = context;
	const struct entelea_broker_runtime *ports = &manager->config.upstream;

	if (!manager->active ||
	    manager->config.generation != manager->config.store->generation)
		return ENTELEA_E_STALE;
	return ports->registered(ports->context, device, source, writer);
}

/* 原有观察员接口仍经 app_resolve 判定，不从提案反填运行证据。 */
static entelea_result_t observer(struct entelea_app_manager *manager,
				  const struct entelea_principal *owner,
				  const struct entelea_broker_proposal *proposal,
				  struct entelea_broker_context *current)
{
	struct app_instance *slot = app_find(manager->config.store,
					      target_instance(&proposal->target));
	const struct entelea_app_entry *entry;
	entelea_result_t rc;

	if (!slot)
		return ENTELEA_E_STALE;
	entry = app_definition(slot, proposal->target.operation);
	if (!entry)
		return ENTELEA_E_UNSUPPORTED;
	rc = app_attest(manager, &slot->manifest, owner, &manager->facts);
	if (rc)
		return rc;
	manager->actual = (struct entelea_app_runtime){
		.active = {
			.package = slot->manifest.package,
			.instance = slot->manifest.instance,
			.operation = entry->operation,
			.scope_id = slot->manifest.scope_id,
		},
		.ready = slot->status.state == ENTELEA_APP_READY,
		.healthy_until = slot->status.until,
		.timebase = slot->health_base,
	};
	manager->registry = (struct entelea_app_registry){
		.registered = true, .entry = manager->actual.active,
	};
	manager->current.runtime = &manager->actual;
	manager->current.qualification = &manager->facts.qualification;
	current->apps = &manager->registry;
	return ENTELEA_OK;
}

static entelea_result_t resolve(void *context,
				const struct entelea_principal *owner,
				const struct entelea_broker_proposal *proposal,
				struct entelea_broker_context *current,
				struct entelea_broker_rule *rule)
{
	struct entelea_app_manager *manager = context;
	const struct entelea_broker_runtime *ports = &manager->config.upstream;
	struct app_call *call;
	entelea_result_t rc;

	rc = app_status(ports->resolve(ports->context, owner, proposal,
				       current, rule));
	if (!rc)
		rc = app_sample_clock(manager);
	if (rc)
		return rc;
	manager->current = (struct entelea_app_context){
		.now = manager->now, .current = &manager->clock,
	};
	current->current = &manager->current;
	if (!proposal->scope.purpose) {
		rc = observer(manager, owner, proposal, current);
		if (rc)
			return rc;
	}
	if (proposal->cancel_id) {
		call = app_request(manager->config.store, proposal->cancel_id);
		if (call && call->action != APP_PLATFORM && !call->cooperates)
			return ENTELEA_E_UNSUPPORTED;
		return ENTELEA_OK;
	}
	call = app_request(manager->config.store, proposal->request.request_id);
	if (call) {
		if (!app_same_owner(owner, &call->owner) ||
		    !app_same_owner(&call->executor, &rule->executor))
			return ENTELEA_E_PERM;
		return app_check_call(manager, call, false);
	}
	return ENTELEA_OK;
}

static entelea_result_t verify(void *context,
			       const struct entelea_broker_evidence *evidence)
{
	struct entelea_app_manager *manager = context;
	const struct entelea_broker_runtime *ports = &manager->config.upstream;
	const struct app_call *call = app_lookup(manager->config.store,
						 evidence->ref);

	/* 外部对账也会经过 verify。成功结果必须曾由本机受管端口检查，
	 * 禁止从旁路交付同号但不同内容的结果来绕过语义核验。 */
	if (!call)
		return ENTELEA_E_STALE;
	if (call->action != APP_PLATFORM && evidence->kind == ENTELEA_RESULT &&
	    (call->result_sequence != evidence->sequence ||
	     call->result != evidence->result ||
	     call->length != evidence->length ||
	     memcmp(call->data, evidence->data, call->length)))
		return ENTELEA_E_CONFLICT;
	return ports->verify(ports->context, evidence);
}

/* 装配方只把这个适配器交给宿主，保留原服务上下文用于独立核验。 */
void app_install(struct entelea_app_manager *manager)
{
	manager->adapter = manager->config.upstream;
	manager->adapter.context = manager;
	manager->adapter.registered = registered;
	manager->adapter.resolve = resolve;
	manager->adapter.verify = verify;
	manager->adapter.invoke = app_invoke;
	manager->adapter.reserve = reserve_call;
	manager->adapter.finish_reservation = finish_reservation;
}
