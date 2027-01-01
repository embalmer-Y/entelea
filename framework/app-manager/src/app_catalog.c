/* SPDX-License-Identifier: Apache-2.0 */
#include "app_internal.h"

/* 只接受最短 UTF-8，排除代理码点和越界值。数组内必须有终止符。 */
static bool description_valid(const char *description)
{
	const unsigned char *text = (const unsigned char *)description;
	size_t pos = 0;

	while (pos < ENTELEA_APP_NAME) {
		unsigned int lead = text[pos++], remaining;
		uint32_t value, minimum;

		if (!lead)
			return pos > 1;
		if (lead < 128)
			continue;
		if (lead < 194 || lead > 244)
			return false;
		remaining = lead < 224 ? 1U : lead < 240 ? 2U : 3U;
		minimum = remaining == 1 ? 128U : remaining == 2 ? 2048U : 65536U;
		value = lead & (63U >> remaining);
		while (remaining--) {
			if (pos == ENTELEA_APP_NAME || (text[pos] & 192U) != 128)
				return false;
			value = (value << 6) | (text[pos++] & 63U);
		}
		if (value < minimum || value > 0x10ffff ||
		    (value >= 0xd800 && value <= 0xdfff))
			return false;
	}
	return false;
}

bool app_same_operation(const struct entelea_app_operation *left,
			const struct entelea_app_operation *right)
{
	return left->operation_id == right->operation_id &&
	       left->interface_version == right->interface_version &&
	       left->input_binding == right->input_binding &&
	       left->output_binding == right->output_binding &&
	       left->read_only == right->read_only;
}

static bool valid_operation(const struct entelea_app_operation *operation,
			    enum entelea_app_kind kind)
{
	return operation->operation_id && operation->interface_version &&
	       operation->input_binding && operation->output_binding &&
	       kind >= ENTELEA_APP_CALL && kind <= ENTELEA_APP_STREAM;
}

const struct entelea_app_entry *
app_definition(const struct app_instance *instance, uint64_t operation)
{
	const struct entelea_app_manifest *manifest = &instance->manifest;
	size_t i;

	for (i = 0; i < manifest->count; i++)
		if (manifest->entries[i].operation.operation_id == operation)
			return &manifest->entries[i];
	return NULL;
}

static entelea_result_t
check_manifest(const struct entelea_app_manifest *manifest,
	       bool cooperative)
{
	size_t i, j;

	if (!manifest->instance.slot || !manifest->instance.generation ||
	    !manifest->scope_id || !manifest->start || !manifest->stop ||
	    manifest->start == manifest->stop)
		return ENTELEA_E_INVALID;
	if (manifest->count > ENTELEA_APP_ENTRIES ||
	    manifest->need_count > ENTELEA_APP_NEEDS)
		return ENTELEA_E_RANGE;
	for (i = 0; i < manifest->count; i++) {
		const struct entelea_app_entry *entry = &manifest->entries[i];

		if (!description_valid(entry->description) ||
		    !valid_operation(&entry->operation, entry->kind) ||
		    (!entry->purpose && !entry->operation.read_only))
			return ENTELEA_E_INVALID;
		if (entry->input_size > ENTELEA_BROKER_PAYLOAD ||
		    entry->output_size > ENTELEA_BROKER_PAYLOAD ||
		    entry->quality > 100)
			return ENTELEA_E_RANGE;
		if (entry->kind == ENTELEA_APP_CALL) {
			if (entry->interval || entry->quality)
				return ENTELEA_E_INVALID;
		} else if (!entry->interval || !entry->output_size ||
			   entry->input_size || !entry->purpose) {
			return ENTELEA_E_INVALID;
		}
		if (entry->cooperative && !cooperative)
			return ENTELEA_E_UNSUPPORTED;
		for (j = 0; j < i; j++)
			if (manifest->entries[j].operation.operation_id ==
			    entry->operation.operation_id)
				return ENTELEA_E_CONFLICT;
	}
	for (i = 0; i < manifest->need_count; i++) {
		const struct entelea_app_need *need = &manifest->needs[i];

		if (!valid_operation(&need->operation, need->kind) ||
		    (!need->consumer && need->fallback))
			return ENTELEA_E_INVALID;
		if (!need->consumer)
			continue;
		for (j = 0; j < manifest->count; j++)
			if (manifest->entries[j].operation.operation_id ==
			    need->consumer)
				break;
		if (j == manifest->count)
			return ENTELEA_E_INVALID;
	}
	return ENTELEA_OK;
}

/* 换代前先核对旧实例和所有借用。不能靠新包自报不受保护来替换旧包。 */
static entelea_result_t replaceable(struct entelea_app_manager *manager,
				    const struct entelea_principal *caller,
				    const struct app_instance *slot,
				    struct entelea_app_ref instance)
{
	const struct entelea_app_config *config = &manager->config;
	struct app_facts old = { 0 };
	entelea_result_t rc;
	size_t i;

	if (slot->status.state != ENTELEA_APP_STOPPED &&
	    slot->status.state != ENTELEA_APP_FAILED)
		return ENTELEA_E_BUSY;
	if (slot->manifest.instance.manager_generation ==
	    instance.manager_generation &&
	    slot->manifest.instance.generation >= instance.generation)
		return ENTELEA_E_STALE;
	for (i = 0; i < APP_CALLS; i++) {
		const struct app_call *call = &config->store->calls[i];

		if (!call->status.released &&
		    app_same_ref(call->status.instance, slot->manifest.instance))
			return ENTELEA_E_BUSY;
	}
	rc = app_status(config->ports.attest(config->upstream.context,
					      &slot->manifest, caller, &old));
	if (rc)
		return rc;
	return old.publisher && (!old.protection || old.maintenance) ?
	       ENTELEA_OK : ENTELEA_E_PERM;
}

/* 先扫描完整张表，再选择原位置或空槽。不得因提前找到空槽而绕过旧域。 */
static entelea_result_t
select_slot(struct entelea_app_manager *manager,
	    const struct entelea_app_manifest *manifest,
	    const struct entelea_principal *caller, struct app_instance **out)
{
	struct app_store *store = manager->config.store;
	struct app_instance *slot = NULL;
	entelea_result_t rc;
	size_t i;

	for (i = 0; i < APP_INSTANCES; i++) {
		struct app_instance *other = &store->instances[i];

		if (!other->manifest.instance.slot) {
			if (!slot)
				slot = other;
			continue;
		}
		/* 未知旧域不能靠另换槽号绕过冷切换。 */
		if (other->manifest.instance.slot != manifest->instance.slot) {
			if (other->manifest.package.app_id ==
			    manifest->package.app_id &&
			    other->manifest.shadow == manifest->shadow &&
			    other->status.state != ENTELEA_APP_STOPPED &&
			    other->status.state != ENTELEA_APP_FAILED &&
			    (other->status.state == ENTELEA_APP_UNKNOWN ||
			     other->manifest.instance.manager_generation !=
			     store->generation))
				return ENTELEA_E_BUSY;
			continue;
		}
		rc = replaceable(manager, caller, other, manifest->instance);
		if (rc)
			return rc;
		slot = other;
	}
	if (!slot)
		return ENTELEA_E_NOMEM;
	*out = slot;
	return ENTELEA_OK;
}

entelea_result_t
entelea_app_manager_publish(struct entelea_app_manager *manager,
			    const struct entelea_app_manifest *manifest,
			    const struct entelea_broker_context *context)
{
	struct app_instance *slot;
	struct entelea_principal caller;
	struct app_store *store;
	struct app_facts facts;
	entelea_result_t rc;

	if (!manifest)
		return ENTELEA_E_INVALID;
	rc = app_caller(manager, context, &caller);
	if (rc)
		return rc;
	store = manager->config.store;
	if (manager->closing)
		return ENTELEA_E_STATE;
	if (store->revision == UINT64_MAX)
		return ENTELEA_E_RANGE;
	if (manifest->instance.manager_generation != store->generation)
		return ENTELEA_E_STALE;
	rc = check_manifest(manifest, manager->config.ports.cooperative);
	if (!rc)
		rc = app_attest(manager, manifest, &caller, &facts);
	if (rc)
		return rc;
	if (!facts.publisher || (facts.protection && !facts.maintenance))
		return ENTELEA_E_PERM;
	rc = select_slot(manager, manifest, &caller, &slot);
	if (rc)
		return rc;
	rc = app_maintenance(manager, manifest, &caller);
	if (!rc && slot->manifest.instance.slot)
		rc = app_maintenance(manager, &slot->manifest, &caller);
	if (rc)
		return rc;
	*slot = (struct app_instance){
		.manifest = *manifest, .status.state = ENTELEA_APP_STOPPED,
	};
	store->revision++;
	return ENTELEA_OK;
}

entelea_result_t
entelea_app_manager_inspect(struct entelea_app_manager *manager,
			    const struct entelea_broker_context *context,
			    struct entelea_app_ref instance,
			    struct entelea_app_status *out)
{
	struct entelea_principal caller;
	struct app_instance *slot;
	struct app_facts facts;
	entelea_result_t rc;

	if (!out || !instance.manager_generation ||
	    !instance.slot || !instance.generation)
		return ENTELEA_E_INVALID;
	rc = app_caller(manager, context, &caller);
	if (rc)
		return rc;
	slot = app_find(manager->config.store, instance);
	if (!slot)
		return ENTELEA_E_STALE;
	rc = app_attest(manager, &slot->manifest, &caller, &facts);
	if (rc)
		return rc;
	*out = slot->status;
	out->reason = app_path(manager, &caller, slot, 0, false, NULL);
	out->available = !out->reason;
	return ENTELEA_OK;
}
