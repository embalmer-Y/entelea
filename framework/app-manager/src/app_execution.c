/* SPDX-License-Identifier: Apache-2.0 */
#include "app_internal.h"

/* 实际交接与原许可一致。尤其不能把相同请求号改投另一代端点。
 * proposal 来自已验证的 Broker，后端始终取得预留时的值副本。
 */
static bool bound(const struct app_call *call,
		  const struct entelea_broker_job *job)
{
	const struct entelea_broker_proposal *proposal = job->proposal;
	const struct entelea_call_target *target = &proposal->target;
	const struct entelea_call_target *saved = &call->proposal.target;

	return job->revision == call->revision &&
	       app_same_owner(&call->owner, job->owner) &&
	       !memcmp(job->command, call->command, sizeof(call->command)) &&
	       proposal->request.request_id == call->ref.request &&
	       target->device == saved->device && target->app == saved->app &&
	       target->manager == saved->manager && target->slot == saved->slot &&
	       target->generation == saved->generation &&
	       target->operation == saved->operation &&
	       target->version == saved->version &&
	       target->input == saved->input && target->output == saved->output &&
	       proposal->length == call->proposal.length &&
	       !memcmp(proposal->arguments, call->proposal.arguments,
		       proposal->length) &&
	       !memcmp(proposal->digest, call->proposal.digest,
		       sizeof(proposal->digest));
}

/* 最后一次核时仍在可信宿主。平台在实际提交点再与撤权串行复核。 */
static entelea_result_t dispatch(struct entelea_app_manager *manager,
				 struct app_call *call,
				 const struct entelea_broker_job *job)
{
	const struct entelea_app_config *config = &manager->config;
	void *context = config->upstream.context;
	enum app_dispatch outcome = APP_RT_DISPATCH_UNKNOWN;
	struct app_instance *slot;
	entelea_result_t rc;

	if (!call->prepared || call->status.attempted ||
	    call->status.interrupted || manager->restricted)
		return ENTELEA_E_STATE;
	rc = app_sample_clock(manager);
	if (!rc)
		rc = entelea_action_deadline_check(call->proposal.request.deadline,
						   &call->timebase, manager->now,
						   &manager->clock, &manager->clock);
	if (!rc)
		rc = app_check_call(manager, call, false);
	if (rc)
		return rc;

	/* 消耗许可必须发生在交接之前。错误、超时和异常返回都不能重派。 */
	call->status.attempted = true;
	call->status.uncertain = true;
	if (call->action == APP_PLATFORM) {
		rc = config->upstream.invoke(context, ENTELEA_DISPATCH, job, NULL);
		call->status.uncertain = rc != ENTELEA_OK;
		return rc;
	}
	slot = app_find(config->store, call->status.instance);
	if (!slot)
		return ENTELEA_E_STALE;
	if (call->action != APP_INVOKE && config->store->revision != UINT64_MAX)
		config->store->revision++;
	if (call->action == APP_START) {
		slot->spent = true;
		slot->status.state = ENTELEA_APP_STARTING;
		rc = config->ports.start(context, job, &outcome);
	} else if (call->action == APP_STOP) {
		slot->status.state = ENTELEA_APP_STOPPING;
		rc = config->ports.stop(context, job, &outcome);
	} else {
		rc = config->ports.submit(context, job, &outcome);
	}
	if (rc || outcome == APP_RT_DISPATCH_UNKNOWN)
		return rc ? app_status(rc) : ENTELEA_E_IO;
	if (outcome != APP_RT_QUEUED && outcome != APP_RT_NOT_SENT)
		return ENTELEA_E_STATE;
	call->status.uncertain = false;
	call->not_sent = outcome == APP_RT_NOT_SENT;
	/* 未交付仍须取得一份可由 Broker 独立核实的 NOT_DELIVERED。 */
	return outcome == APP_RT_NOT_SENT ? ENTELEA_E_NOT_SENT : ENTELEA_OK;
}

static entelea_result_t result_shape(struct entelea_app_manager *manager,
				     const struct app_call *call,
				     const struct app_report *report)
{
	const struct entelea_broker_evidence *proof = &report->evidence;
	const struct entelea_app_entry *entry = &call->path.entry;
	struct app_instance *slot;

	if (proof->kind != ENTELEA_RESULT || proof->result)
		return ENTELEA_OK;
	if (!report->valid || report->output != call->proposal.target.output)
		return ENTELEA_E_INVALID;
	if (call->action != APP_INVOKE) {
		slot = app_find(manager->config.store, call->status.instance);
		if (!slot || proof->length)
			return ENTELEA_E_INVALID;
		/* 启动应答不能替代握手，停止应答也不能替代整树清理。 */
		if (call->action == APP_START)
			return app_path(manager, &call->owner, slot, 0,
					false, NULL);
		return slot->status.state == ENTELEA_APP_STOPPED ?
		       ENTELEA_OK : ENTELEA_PENDING;
	}
	if (proof->length != entry->output_size)
		return ENTELEA_E_RANGE;
	/* 沿用只读观察员专用格式。通用操作的数值域由其绑定校验器核实。 */
	if (!call->proposal.scope.purpose &&
	    (proof->length != 1 || proof->data[0] > 100))
		return ENTELEA_E_INVALID;
	return ENTELEA_OK;
}

static entelea_result_t poll(struct entelea_app_manager *manager,
			     struct app_call *call,
			     const struct entelea_broker_job *job,
			     struct entelea_broker_evidence *out)
{
	const struct entelea_app_config *config = &manager->config;
	struct app_report report = { 0 };
	entelea_result_t rc;

	rc = config->ports.query_request(config->upstream.context, job, &report);
	if (rc)
		return rc == ENTELEA_PENDING ? rc : app_status(rc);
	if (app_lookup(config->store, report.evidence.ref) != call ||
	    !app_same_ref(report.instance, call->status.instance))
		return ENTELEA_E_CONFLICT;
	if ((!call->status.attempted || call->not_sent) &&
	    report.evidence.kind != ENTELEA_NOT_DELIVERED)
		return ENTELEA_E_CONFLICT;
	rc = result_shape(manager, call, &report);
	if (rc)
		return rc;
	if (report.evidence.kind == ENTELEA_RESULT) {
		const struct entelea_broker_evidence *result = &report.evidence;

		if (result->length > sizeof(call->data))
			return ENTELEA_E_RANGE;
		/* 已落账的结果不可变。未通过独立核验的候选允许原端重报。 */
		if (!call->result_sequence ||
		    call->sequence < call->result_sequence) {
			call->length = result->length;
			call->result_sequence = result->sequence;
			call->result = result->result;
			memcpy(call->data, result->data, result->length);
		}
	}
	/* 仅交付候选证据。序号和释放下界要等宿主同步后才前移。 */
	*out = report.evidence;
	return ENTELEA_OK;
}

entelea_result_t app_invoke(void *context, uint32_t operation,
			     const struct entelea_broker_job *job,
			     struct entelea_broker_evidence *out)
{
	struct entelea_app_manager *manager = context;
	const struct entelea_app_config *config = &manager->config;
	struct app_call *call = app_lookup(config->store, job->ref);
	struct entelea_broker_job copy = *job;
	void *backend = config->upstream.context;
	entelea_result_t rc;

	if (!call || call->status.released || !bound(call, job))
		return ENTELEA_E_CONFLICT;
	copy.proposal = &call->proposal;
	if (operation == ENTELEA_PREPARE) {
		if (call->prepared || call->status.interrupted ||
		    call->outcome != ENTELEA_RESERVATION_COMMITTED)
			return ENTELEA_E_STATE;
		if (call->action == APP_PLATFORM)
			rc = config->upstream.invoke(backend, operation, &copy, NULL);
		else
			rc = config->ports.prepare(backend, &copy);
		if (!rc)
			call->prepared = true;
		return app_status(rc);
	}
	if (operation == ENTELEA_DISPATCH)
		return dispatch(manager, call, &copy);
	if (operation == ENTELEA_INTERRUPT)
		call->status.interrupted = true;
	if (call->action == APP_PLATFORM || operation == ENTELEA_COMMIT_ITEM)
		return config->upstream.invoke(backend, operation, &copy, out);
	switch (operation) {
	case ENTELEA_INTERRUPT:
		if (!call->status.attempted)
			return ENTELEA_OK;
		if (!call->cooperates)
			return ENTELEA_E_UNSUPPORTED;
		return config->ports.cancel(backend, &call->ref);
	case ENTELEA_POLL:
		return poll(manager, call, &copy, out);
	case ENTELEA_ACK_RESULT:
		call->done = true;
		return config->ports.ack_request(backend, &call->ref);
	default:
		return ENTELEA_E_UNSUPPORTED;
	}
}

entelea_result_t
entelea_app_manager_query_request(struct entelea_app_manager *manager,
				  const struct entelea_broker_context *context,
				  struct entelea_broker_ref ref,
				  struct entelea_app_call_status *out)
{
	struct entelea_principal caller;
	const struct app_call *call;
	entelea_result_t rc;

	if (!out || !ref.request || !ref.source || !ref.writer ||
	    !ref.device || !ref.generation)
		return ENTELEA_E_INVALID;
	rc = app_caller(manager, context, &caller);
	if (rc)
		return rc;
	call = app_lookup(manager->config.store, ref);
	if (!call || !app_same_owner(&caller, &call->owner) ||
	    context->source_id != ref.source)
		return ENTELEA_E_PERM;
	*out = call->status;
	return ENTELEA_OK;
}

/* 先验证整个快照。任何缺口都不能被解释为旧调用已经释放。 */
static entelea_result_t
validate_progress(struct app_store *store,
		  const struct entelea_broker_progress *progress)
{
	const struct entelea_broker_progress *old = &store->committed;
	size_t i, j;

	if (progress->count > APP_CALLS || progress->count < old->count ||
	    progress->floor < old->floor)
		return ENTELEA_E_CONFLICT;
	for (i = 0; i < progress->count; i++) {
		const struct entelea_broker_position *at = &progress->positions[i];
		const struct app_call *call = app_lookup(store, at->ref);

		if (!call || at->sequence < call->sequence ||
		    (!at->acknowledged && call->status.acknowledged) ||
		    (!at->released && call->status.released))
			return ENTELEA_E_CONFLICT;
		if (i < old->count &&
		    app_lookup(store, old->positions[i].ref) != call)
			return ENTELEA_E_CONFLICT;
		for (j = 0; j < i; j++)
			if (progress->positions[j].ref.request == at->ref.request)
				return ENTELEA_E_CONFLICT;
	}
	for (i = 0; i < APP_CALLS; i++) {
		const struct app_call *call = &store->calls[i];

		if (!call->ref.request)
			continue;
		for (j = 0; j < progress->count; j++)
			if (app_lookup(store, progress->positions[j].ref) == call)
				break;
		if (j == progress->count &&
		    (call->outcome != ENTELEA_RESERVATION_UNCERTAIN ||
		     call->status.attempted || call->prepared))
			return ENTELEA_E_CONFLICT;
	}
	return ENTELEA_OK;
}

entelea_result_t
entelea_app_manager_recover(struct entelea_app_manager *manager,
			    const struct entelea_broker_progress *progress)
{
	const struct entelea_app_config *config;
	struct app_store *store;
	entelea_result_t rc;
	size_t i;

	if (!manager || !progress)
		return ENTELEA_E_INVALID;
	if (!manager->active)
		return ENTELEA_E_STATE;
	config = &manager->config;
	store = config->store;
	if (store->generation != config->generation)
		return ENTELEA_E_STALE;
	manager->restricted = true;
	rc = validate_progress(store, progress);
	if (!rc)
		rc = app_status(config->ports.sync(config->upstream.context,
						    progress));
	if (rc)
		return rc;
	for (i = 0; i < progress->count; i++) {
		const struct entelea_broker_position *at = &progress->positions[i];
		struct app_call *call = app_lookup(store, at->ref);

		call->outcome = ENTELEA_RESERVATION_COMMITTED;
		call->sequence = at->sequence;
		if (at->sequence)
			call->status.uncertain = false;
		call->status.acknowledged = at->acknowledged;
		if (!at->released || call->status.released)
			continue;
		if (call->prepared && call->action != APP_PLATFORM) {
			rc = config->ports.release(config->upstream.context,
						    &call->ref);
			if (rc)
				return app_status(rc);
		}
		call->status.released = true;
	}
	/* 只有已核实的新快照确实不含暂占项，才证明受理没有提交。 */
	for (i = 0; i < APP_CALLS; i++) {
		struct app_call *call = &store->calls[i];

		if (call->outcome == ENTELEA_RESERVATION_UNCERTAIN)
			*call = (struct app_call){ 0 };
	}
	store->committed = *progress;
	manager->restricted = false;
	return ENTELEA_OK;
}
