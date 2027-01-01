/* SPDX-License-Identifier: Apache-2.0 */
#include "app_internal.h"

/* 除轮询外，服务端口不允许用 PENDING 代替一次同步核对。 */
entelea_result_t app_status(entelea_result_t rc)
{
	return rc <= 0 && entelea_result_is_valid(rc) ? rc : ENTELEA_E_STATE;
}

bool app_same_ref(struct entelea_app_ref left, struct entelea_app_ref right)
{
	return left.manager_generation == right.manager_generation &&
	       left.slot == right.slot && left.generation == right.generation;
}

bool app_same_owner(const struct entelea_principal *left,
		    const struct entelea_principal *right)
{
	return left->device_id == right->device_id &&
	       left->subject_id == right->subject_id &&
	       left->instance_id == right->instance_id &&
	       left->generation == right->generation &&
	       left->scope_id == right->scope_id &&
	       left->credential_revision == right->credential_revision &&
	       left->security_revision == right->security_revision &&
	       left->revocation_epoch == right->revocation_epoch;
}

/* 槽号来自本机登记，允许稀疏值，不能直接用来寻址数组。 */
struct app_instance *app_find(struct app_store *store,
			      struct entelea_app_ref instance)
{
	size_t i;

	for (i = 0; i < APP_INSTANCES; i++) {
		struct app_instance *slot = &store->instances[i];

		if (slot->manifest.instance.slot &&
		    app_same_ref(slot->manifest.instance, instance))
			return slot;
	}
	return NULL;
}

entelea_result_t app_sample_clock(struct entelea_app_manager *manager)
{
	const struct entelea_app_config *config = &manager->config;
	struct entelea_timebase current = { 0 };
	entelea_instant_t now = { 0 };
	entelea_result_t rc;

	rc = app_status(config->ports.sample(config->upstream.context,
					      &now, &current));
	if (rc)
		return rc;
	if (manager->now.clock_id)
		rc = entelea_clock_check_progress(manager->now, &manager->clock,
						    now, &current);
	else
		rc = entelea_instant_check_timebase(now, &current, &current);
	if (!rc) {
		manager->now = now;
		manager->clock = current;
	}
	return rc;
}

/* 必须先核实通道再接触目录。翻页、事件消费和在途查询都走此路径。 */
entelea_result_t app_caller(struct entelea_app_manager *manager,
			    const struct entelea_broker_context *context,
			    struct entelea_principal *out)
{
	entelea_result_t rc;

	if (!manager || !context || !context->policy)
		return ENTELEA_E_INVALID;
	if (!manager->active || manager->restricted ||
	    manager->config.generation != manager->config.store->generation)
		return ENTELEA_E_STATE;
	rc = app_sample_clock(manager);
	if (!rc)
		rc = entelea_identity_resolve(context->channel, context->identity,
					      manager->now, &manager->clock, out);
	if (rc)
		return rc;
	if (!context->policy->can_query ||
	    !app_same_owner(out, &context->policy->principal))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

entelea_result_t app_attest(struct entelea_app_manager *manager,
			    const struct entelea_app_manifest *manifest,
			    const struct entelea_principal *caller,
			    struct app_facts *out)
{
	const struct entelea_app_config *config = &manager->config;
	entelea_result_t rc;

	if (caller && (manifest->scope_id != caller->scope_id ||
		       manifest->package.device_id != caller->device_id))
		return ENTELEA_E_PERM;
	*out = (struct app_facts){ 0 };
	rc = app_status(config->ports.attest(config->upstream.context,
					      manifest, caller, out));
	if (rc)
		return rc;
	if (caller && !out->visible)
		return ENTELEA_E_PERM;
	if (!out->compatible)
		return ENTELEA_E_UNSUPPORTED;
	return entelea_delivery_check_qualification(&manifest->package,
						     &out->qualification,
						     manager->now,
						     &manager->clock);
}

/* 恢复输入来自装配方独立保留的值存储。先限制所有可用于寻址或复制
 * 的长度，随后才允许目录遍历。内容和执行进展仍须与可信来源对账。
 */
static bool storage_valid(const struct app_store *store)
{
	size_t i, j;

	if (store->committed.count > APP_CALLS || store->queued > APP_EVENTS)
		return false;
	for (i = 0; i < APP_INSTANCES; i++) {
		const struct entelea_app_manifest *manifest =
			&store->instances[i].manifest;

		if (manifest->count > ENTELEA_APP_ENTRIES ||
		    manifest->need_count > ENTELEA_APP_NEEDS)
			return false;
		for (j = 0; j < manifest->count; j++) {
			const struct entelea_app_entry *entry = &manifest->entries[j];

			if (!memchr(entry->description, 0, ENTELEA_APP_NAME) ||
			    entry->input_size > ENTELEA_BROKER_PAYLOAD ||
			    entry->output_size > ENTELEA_BROKER_PAYLOAD)
				return false;
		}
	}
	for (i = 0; i < APP_CALLS; i++) {
		const struct app_call *call = &store->calls[i];

		if (call->length > sizeof(call->data) ||
		    call->proposal.length > sizeof(call->proposal.arguments) ||
		    call->proposal.count > ENTELEA_BROKER_RESOURCES ||
		    call->ref.request != call->proposal.request.request_id)
			return false;
	}
	return true;
}

static entelea_result_t validate_config(const struct entelea_app_config *config)
{
	const struct app_runtime_ports *ports = &config->ports;
	const struct entelea_broker_runtime *upstream = &config->upstream;

	if (!config->store || !config->generation || !upstream->writer)
		return ENTELEA_E_INVALID;
	if (!config->slots || config->slots > APP_CALLS)
		return ENTELEA_E_RANGE;
	if (ports->version != APP_PORT_VERSION)
		return ENTELEA_E_UNSUPPORTED;
	if (!upstream->registered || !upstream->resolve || !upstream->verify ||
	    !upstream->invoke || !ports->sample || !ports->attest ||
	    !ports->access || !ports->prepare || !ports->start ||
	    !ports->stop || !ports->submit || !ports->query ||
	    !ports->query_request || !ports->ack_request || !ports->release ||
	    !ports->sync || (ports->cooperative && !ports->cancel))
		return ENTELEA_E_UNAVAILABLE;
	if (!storage_valid(config->store))
		return ENTELEA_E_CORRUPT;
	if (config->store->generation == UINT64_MAX)
		return ENTELEA_E_RANGE;
	if (config->generation <= config->store->generation)
		return ENTELEA_E_STALE;
	return ENTELEA_OK;
}

entelea_result_t
entelea_app_manager_open(struct entelea_app_manager *manager,
			 const struct entelea_app_config *config)
{
	struct entelea_app_manager next = { 0 };
	entelea_result_t rc;

	if (!manager || !config)
		return ENTELEA_E_INVALID;
	if (manager->active)
		return ENTELEA_E_STATE;
	rc = validate_config(config);
	if (rc)
		return rc;
	next.config = *config;
	rc = app_sample_clock(&next);
	if (rc)
		return rc;
	next.active = true;
	next.restricted = true;
	*manager = next;
	app_install(manager);
	config->store->generation = config->generation;
	return ENTELEA_OK;
}

/* 即使包资格失效也必须能处理原隔离域的退出与清理。 */
static entelea_result_t health_report(struct entelea_app_manager *manager,
				      struct app_instance *instance)
{
	const struct entelea_app_manifest *manifest = &instance->manifest;
	struct entelea_app_status *status = &instance->status;
	const struct entelea_app_config *config = &manager->config;
	struct app_health health = { 0 };
	struct app_facts facts;
	entelea_result_t rc;

	rc = app_status(config->ports.query(config->upstream.context,
					     manifest->instance, &health));
	if (rc)
		return rc;
	if (!app_same_ref(health.instance, manifest->instance))
		return ENTELEA_E_STALE;
	if (health.cleaned && !health.terminated)
		return ENTELEA_E_CONFLICT;
	if (instance->terminated && !health.terminated)
		return ENTELEA_E_CONFLICT;
	if (health.terminated) {
		instance->terminated = true;
		if (!health.cleaned)
			return ENTELEA_E_BUSY;
		status->state = health.failed ||
			status->state != ENTELEA_APP_STOPPING ?
			ENTELEA_APP_FAILED : ENTELEA_APP_STOPPED;
		status->until = (entelea_instant_t){ 0 };
		return ENTELEA_OK;
	}
	if (status->state == ENTELEA_APP_STOPPING)
		return ENTELEA_OK;
	if (manifest->instance.manager_generation != config->generation ||
	    health.failed || !health.isolated || !health.bound ||
	    !health.handshake || !health.healthy ||
	    (manifest->model && !health.initialized))
		return ENTELEA_E_UNAVAILABLE;

	/* 装载包与声明各自对照交付资格，不能仅凭端点自报 ready。 */
	rc = app_sample_clock(manager);
	if (!rc)
		rc = app_attest(manager, manifest, NULL, &facts);
	if (!rc)
		rc = entelea_delivery_check_qualification(&health.package,
							    &facts.qualification,
							    manager->now,
							    &manager->clock);
	if (!rc)
		rc = entelea_instant_check_timebase(health.until,
						    &health.timebase,
						    &manager->clock);
	if (rc)
		return rc;
	if (health.until.ticks <= manager->now.ticks)
		return ENTELEA_E_UNAVAILABLE;
	status->state = ENTELEA_APP_READY;
	status->until = health.until;
	instance->health_base = health.timebase;
	return ENTELEA_OK;
}

entelea_result_t entelea_app_manager_step(struct entelea_app_manager *manager)
{
	entelea_result_t first = ENTELEA_OK;
	struct app_store *store;
	size_t i;

	if (!manager)
		return ENTELEA_E_INVALID;
	if (!manager->active)
		return ENTELEA_E_STATE;
	if (manager->config.generation != manager->config.store->generation)
		return ENTELEA_E_STALE;
	store = manager->config.store;
	for (i = 0; i < APP_INSTANCES; i++) {
		struct app_instance *slot = &store->instances[i];
		enum entelea_app_state state = slot->status.state;
		entelea_result_t rc;

		if (!slot->manifest.instance.slot || state == ENTELEA_APP_STOPPED ||
		    state == ENTELEA_APP_FAILED)
			continue;
		rc = health_report(manager, slot);
		if (rc) {
			if (state != ENTELEA_APP_STOPPING)
				slot->status.state = ENTELEA_APP_UNKNOWN;
			if (!first)
				first = rc;
		}
		if (state != slot->status.state && store->revision != UINT64_MAX)
			store->revision++;
	}
	return first;
}

entelea_result_t entelea_app_manager_close(struct entelea_app_manager *manager)
{
	struct app_store *store;
	size_t i;

	if (!manager)
		return ENTELEA_E_INVALID;
	if (!manager->active)
		return ENTELEA_OK;
	store = manager->config.store;
	if (manager->config.generation != store->generation)
		return ENTELEA_E_STALE;
	manager->closing = true;
	if (manager->restricted)
		return ENTELEA_E_BUSY;
	for (i = 0; i < APP_CALLS; i++)
		if (store->calls[i].ref.request &&
		    !store->calls[i].status.released)
			return ENTELEA_E_BUSY;
	for (i = 0; i < APP_INSTANCES; i++) {
		enum entelea_app_state state = store->instances[i].status.state;

		if (state && state != ENTELEA_APP_STOPPED &&
		    state != ENTELEA_APP_FAILED)
			return ENTELEA_E_BUSY;
	}
	store->queued = 0;
	*manager = (struct entelea_app_manager){ 0 };
	return ENTELEA_OK;
}
