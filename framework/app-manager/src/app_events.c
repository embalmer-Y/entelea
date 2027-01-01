/* SPDX-License-Identifier: Apache-2.0 */
#include "app_internal.h"

/* 一个样本只能来自仍有效的后台订阅。每次读写都要重新查用途和权限，
 * 不能把 FIFO 中残留的订阅号当作继续读取数据的许可。
 */
bool app_subscription_current(struct entelea_app_manager *manager,
			      const struct app_call *call)
{
	const struct entelea_app_config *config = &manager->config;
	struct entelea_broker_context current = { 0 };
	struct entelea_broker_rule rule = { 0 };
	struct entelea_principal owner;
	int order;

	if (call->done || !call->status.attempted || call->status.uncertain ||
	    call->status.released || call->status.interrupted ||
	    !(call->proposal.flags & ENTELEA_OP_BACKGROUND))
		return false;
	if (config->upstream.resolve(config->upstream.context, &call->owner,
				     &call->proposal, &current, &rule))
		return false;
	if (!rule.enabled || !rule.background || !current.approval ||
	    !current.approval->active || rule.revision != call->revision ||
	    !app_same_owner(&rule.executor, &call->executor) ||
	    !app_same_owner(&current.approval->principal, &call->owner))
		return false;
	if (entelea_identity_resolve(current.channel, current.identity,
				     manager->now, &manager->clock, &owner) ||
	    !app_same_owner(&owner, &call->owner))
		return false;
	if (entelea_instant_compare(manager->now, &manager->clock,
				    current.approval->expires,
				    &current.approval->timebase,
				    &manager->clock, &order))
		return false;
	return order < 0 && !entelea_action_deadline_check(
		call->proposal.request.deadline, &call->timebase,
		manager->now, &manager->clock, &manager->clock);
}

static entelea_result_t subscription(struct entelea_app_manager *manager,
				      struct app_call *call,
				      const struct entelea_app_sample *sample)
{
	const struct entelea_app_entry *entry = &call->path.entry;
	entelea_result_t rc;

	if (call->action != APP_INVOKE || entry->kind == ENTELEA_APP_CALL ||
	    !app_same_ref(sample->instance, call->status.instance))
		return ENTELEA_E_STALE;
	if (!app_subscription_current(manager, call))
		return ENTELEA_E_PERM;
	rc = app_check_call(manager, call, false);
	if (!rc)
		rc = entelea_instant_check_timebase(sample->at, &sample->timebase,
						    &manager->clock);
	if (rc)
		return rc;
	if (sample->at.ticks > manager->now.ticks ||
	    manager->now.ticks - sample->at.ticks > entry->interval)
		return ENTELEA_E_STALE;
	if (!app_same_operation(&entry->operation, &sample->operation) ||
	    entry->output_size != sample->length ||
	    sample->quality < entry->quality || sample->quality > 100)
		return ENTELEA_E_INVALID;
	return ENTELEA_OK;
}

entelea_result_t
entelea_app_manager_event(struct entelea_app_manager *manager,
			  const struct entelea_broker_context *context,
			  const struct entelea_app_sample *sample)
{
	struct entelea_principal caller;
	struct app_store *store;
	struct app_call *call;
	struct app_instance *slot;
	entelea_result_t rc;

	if (!sample || !sample->sequence)
		return ENTELEA_E_INVALID;
	rc = app_caller(manager, context, &caller);
	if (rc)
		return rc;
	store = manager->config.store;
	call = app_lookup(store, sample->subscription);
	if (!call || !app_same_owner(&caller, &call->executor))
		return ENTELEA_E_PERM;
	rc = subscription(manager, call, sample);
	if (rc)
		return rc;
	if (sample->sequence <= call->last_sample ||
	    (call->last_sample && (sample->at.ticks < call->sample_ticks ||
	     sample->at.ticks - call->sample_ticks < call->path.entry.interval)))
		return ENTELEA_E_STALE;

	/* 满载也记录已见序号，重试同一事件不会挤掉控制或重复触发。 */
	call->last_sample = sample->sequence;
	call->sample_ticks = sample->at.ticks;
	if (store->queued == APP_EVENTS) {
		slot = app_find(store, sample->instance);
		if (slot && slot->status.dropped != UINT64_MAX)
			slot->status.dropped++;
		return ENTELEA_E_BUSY;
	}
	store->events[store->queued] = *sample;
	memset(store->events[store->queued].data + sample->length, 0,
	       ENTELEA_BROKER_PAYLOAD - sample->length);
	store->queued++;
	return ENTELEA_OK;
}

entelea_result_t
entelea_app_manager_next_event(struct entelea_app_manager *manager,
			       const struct entelea_broker_context *context,
			       struct entelea_app_sample *out)
{
	struct entelea_principal caller;
	struct app_store *store;
	entelea_result_t rc;
	size_t i = 0;

	if (!out)
		return ENTELEA_E_INVALID;
	rc = app_caller(manager, context, &caller);
	if (rc)
		return rc;
	store = manager->config.store;
	while (i < store->queued) {
		struct entelea_app_sample *sample = &store->events[i];
		struct app_call *call = app_lookup(store, sample->subscription);

		if (call && !app_same_owner(&caller, &call->owner)) {
			i++;
			continue;
		}
		rc = call ? subscription(manager, call, sample) : ENTELEA_E_STALE;
		if (!rc)
			*out = *sample;
		store->queued--;
		memmove(sample, sample + 1, (store->queued - i) * sizeof(*sample));
		if (!rc)
			return ENTELEA_OK;
	}
	return ENTELEA_E_UNAVAILABLE;
}
