/* SPDX-License-Identifier: Apache-2.0 */
#include "app_internal.h"

/* 变更一个普通提供者也可能影响必需巡检。沿反向依赖逐轮传播，
 * 每个实例至多加入一次。此处使用部署方的完整视图，不向申请人列出
 * 隐藏的依赖。保守核对所有匹配的候选，包括即将启用的替代实现。
 */
static bool depends_on(const struct entelea_app_manifest *consumer,
		       const struct entelea_app_manifest *provider)
{
	size_t i, j;

	if (consumer->shadow != provider->shadow ||
	    consumer->scope_id != provider->scope_id ||
	    consumer->package.device_id != provider->package.device_id)
		return false;
	for (i = 0; i < consumer->need_count; i++) {
		const struct entelea_app_need *need = &consumer->needs[i];

		if (need->provider && need->provider != provider->package.app_id)
			continue;
		for (j = 0; j < provider->count; j++) {
			const struct entelea_app_entry *entry =
				&provider->entries[j];

			if (need->kind == entry->kind &&
			    need->purpose == entry->purpose &&
			    app_same_operation(&need->operation, &entry->operation))
				return true;
		}
	}
	return false;
}

entelea_result_t app_maintenance(struct entelea_app_manager *manager,
				 const struct entelea_app_manifest *candidate,
				 const struct entelea_principal *caller)
{
	const struct entelea_app_config *config = &manager->config;
	const struct entelea_app_manifest *queue[APP_INSTANCES + 1];
	bool seen[APP_INSTANCES] = { false };
	size_t head = 0, count = 1, i;

	queue[0] = candidate;
	while (head < count) {
		const struct entelea_app_manifest *provider = queue[head++];

		for (i = 0; i < APP_INSTANCES; i++) {
			const struct entelea_app_manifest *consumer =
				&config->store->instances[i].manifest;
			struct app_facts facts = { 0 };
			entelea_result_t rc;

			if (seen[i] || !consumer->instance.slot ||
			    !depends_on(consumer, provider))
				continue;
			rc = config->ports.attest(config->upstream.context,
						  consumer, caller, &facts);
			if (rc || (facts.protection && !facts.maintenance))
				return ENTELEA_E_PERM;
			seen[i] = true;
			queue[count++] = consumer;
		}
	}
	return ENTELEA_OK;
}

/* 使用路径栈，两个独立分支共用提供方不构成环。工作预算防止分支爆炸。 */
struct walk {
	struct entelea_app_manager *manager;
	const struct entelea_principal *caller;
	struct app_instance *exclude;
	struct app_instance *path[APP_INSTANCES];
	size_t remaining;
	bool affected;
};

static entelea_result_t visit(struct walk *walk, struct app_instance *slot,
			       uint64_t operation, size_t depth,
			       bool starting, struct entelea_app_item *out);

/* 流只有在授权仍有效且近期确实收到合格输入时才满足依赖。 */
static bool fresh(const struct walk *walk, const struct app_instance *slot,
		  const struct entelea_app_entry *entry)
{
	struct entelea_app_manager *manager = walk->manager;
	size_t i;

	if (entry->kind == ENTELEA_APP_CALL)
		return true;
	for (i = 0; i < APP_CALLS; i++) {
		const struct app_call *call = &manager->config.store->calls[i];

		if (!call->last_sample || call->status.interrupted ||
		    call->status.released || call->done ||
		    !app_same_ref(call->status.instance, slot->manifest.instance) ||
		    !app_same_owner(&call->owner, walk->caller) ||
		    call->proposal.target.operation != entry->operation.operation_id)
			continue;
		if (manager->now.ticks - call->sample_ticks <= entry->interval &&
		    app_subscription_current(manager, call))
			return true;
	}
	return false;
}

static entelea_result_t select_provider(struct walk *walk,
					const struct entelea_app_need *need,
					size_t depth, bool shadow,
					struct entelea_app_ref *out)
{
	struct app_store *store = walk->manager->config.store;
	entelea_result_t failure = ENTELEA_E_UNAVAILABLE;
	size_t i;

	for (i = 0; i < APP_INSTANCES; i++) {
		struct app_instance *slot = &store->instances[i];
		const struct entelea_app_entry *entry;
		entelea_result_t rc;

		if (!slot->manifest.instance.slot ||
		    slot->manifest.shadow != shadow ||
		    (need->provider &&
		     slot->manifest.package.app_id != need->provider))
			continue;
		entry = app_definition(slot, need->operation.operation_id);
		if (!entry || entry->kind != need->kind ||
		    entry->purpose != need->purpose ||
		    !app_same_operation(&entry->operation, &need->operation))
			continue;
		rc = visit(walk, slot, need->operation.operation_id, depth,
			   false, NULL);
		if (rc == ENTELEA_E_STATE || rc == ENTELEA_E_RANGE)
			failure = rc;
		if (rc || !fresh(walk, slot, entry))
			continue;
		*out = slot->manifest.instance;
		return ENTELEA_OK;
	}
	return failure;
}

static entelea_result_t visit(struct walk *walk, struct app_instance *slot,
			       uint64_t operation, size_t depth,
			       bool starting, struct entelea_app_item *out)
{
	const struct entelea_app_manifest *manifest = &slot->manifest;
	struct entelea_app_manager *manager = walk->manager;
	struct app_facts facts;
	entelea_result_t rc;
	size_t i;

	if (slot == walk->exclude) {
		walk->affected = true;
		return ENTELEA_E_UNAVAILABLE;
	}
	if (!walk->remaining)
		return ENTELEA_E_RANGE;
	walk->remaining--;
	rc = app_attest(manager, manifest, walk->caller, &facts);
	if (rc)
		return rc;
	if (manifest->instance.manager_generation != manager->config.generation)
		return ENTELEA_E_STALE;
	for (i = 0; i < depth; i++)
		if (walk->path[i] == slot)
			return ENTELEA_E_STATE;
	if (depth == APP_INSTANCES)
		return ENTELEA_E_RANGE;
	walk->path[depth] = slot;
	for (i = 0; i < manifest->need_count; i++) {
		const struct entelea_app_need *need = &manifest->needs[i];
		struct entelea_app_ref provider = { 0 };

		if (need->consumer && need->consumer != operation)
			continue;
		rc = select_provider(walk, need, depth + 1, manifest->shadow,
				     &provider);
		if (rc && (!need->fallback || rc == ENTELEA_E_RANGE))
			return rc;
		if (out) {
			out->providers[i] = provider;
			if (rc)
				out->degraded = true;
		}
	}
	if (starting)
		return ENTELEA_OK;
	if (slot->status.state != ENTELEA_APP_READY)
		return ENTELEA_E_UNAVAILABLE;
	rc = entelea_instant_check_timebase(slot->status.until,
					    &slot->health_base, &manager->clock);
	if (rc)
		return rc;
	return manager->now.ticks < slot->status.until.ticks ?
	       ENTELEA_OK : ENTELEA_E_UNAVAILABLE;
}

entelea_result_t app_path(struct entelea_app_manager *manager,
			  const struct entelea_principal *caller,
			  struct app_instance *instance, uint64_t operation,
			  bool starting, struct entelea_app_item *out)
{
	struct walk walk = {
		.manager = manager, .caller = caller, .remaining = 128,
	};

	return visit(&walk, instance, operation, 0, starting, out);
}

/* 只为可见候选构造值副本，影响查询必须实际遇到拟排除的提供方。 */
static bool describe_item(struct walk *walk, struct app_instance *slot,
			  const struct entelea_app_search *query, size_t index,
			  struct entelea_app_item *out)
{
	const struct entelea_app_manifest *manifest = &slot->manifest;
	const struct entelea_app_entry *entry = &manifest->entries[index];

	if (entry->kind != query->kind || (query->tag && query->tag != entry->tag))
		return false;
	*out = (struct entelea_app_item){
		.instance = manifest->instance, .entry = *entry,
		.app_id = manifest->package.app_id,
		.version = manifest->package.version,
	};
	walk->remaining = 128;
	walk->affected = false;
	out->reason = visit(walk, slot, entry->operation.operation_id, 0,
			    false, out);
	return !walk->exclude || walk->affected;
}

/* 游标只在可见集合中计数，不用底层数组下标泄露隐藏条目数量。 */
static entelea_result_t list_entries(struct entelea_app_manager *manager,
			     const struct entelea_broker_context *context,
			     const struct entelea_app_search *query,
			     const struct entelea_app_ref *change,
			     struct entelea_app_page *out)
{
	struct entelea_app_page page = { 0 };
	struct entelea_principal caller;
	struct app_store *store;
	struct app_facts facts;
	struct walk walk = { .manager = manager, .caller = &caller };
	entelea_result_t rc;
	size_t i, j, seen = 0;

	if (!out || !query || query->kind < ENTELEA_APP_CALL ||
	    query->kind > ENTELEA_APP_STREAM)
		return ENTELEA_E_INVALID;
	rc = app_caller(manager, context, &caller);
	if (rc)
		return rc;
	store = manager->config.store;
	if (!query->limit || query->limit > ENTELEA_APP_PAGE)
		return ENTELEA_E_RANGE;
	if (query->revision != (query->cursor ? store->revision : 0))
		return ENTELEA_E_STALE;
	page.revision = store->revision;
	if (change) {
		walk.exclude = app_find(store, *change);
		if (!walk.exclude ||
		    app_attest(manager, &walk.exclude->manifest, &caller, &facts))
			return ENTELEA_E_PERM;
	}
	for (i = 0; i < APP_INSTANCES; i++) {
		struct app_instance *slot = &store->instances[i];
		const struct entelea_app_manifest *manifest = &slot->manifest;

		if (!manifest->instance.slot ||
		    app_attest(manager, manifest, &caller, &facts))
			continue;
		for (j = 0; j < manifest->count; j++) {
			struct entelea_app_item item;

			if (!describe_item(&walk, slot, query, j, &item))
				continue;
			if (seen++ < query->cursor)
				continue;
			if (query->bytes < sizeof(item))
				return ENTELEA_E_NOMEM;
			if (page.count >= query->limit ||
			    page.count >= query->bytes / sizeof(item)) {
				page.next = seen - 1;
				*out = page;
				return ENTELEA_OK;
			}
			page.items[page.count++] = item;
		}
	}
	*out = page;
	return ENTELEA_OK;
}

entelea_result_t
entelea_app_manager_discover(struct entelea_app_manager *manager,
			     const struct entelea_broker_context *context,
			     const struct entelea_app_search *query,
			     struct entelea_app_page *out)
{
	return list_entries(manager, context, query, NULL, out);
}

entelea_result_t
entelea_app_manager_impact(struct entelea_app_manager *manager,
			   const struct entelea_broker_context *context,
			   const struct entelea_app_change *change,
			   struct entelea_app_page *out)
{
	if (!change)
		return ENTELEA_E_INVALID;
	return list_entries(manager, context, &change->search, &change->instance, out);
}
