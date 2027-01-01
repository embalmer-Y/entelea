/* SPDX-License-Identifier: Apache-2.0 */
#include "security_internal.h"

static entelea_result_t
check_binding(struct entelea_security *service,
	      const struct entelea_identity_channel *channel,
	      const struct security_binding *entry)
{
	const struct entelea_security_config *config = &service->config;
	const struct entelea_security_snapshot *floor = &config->store->floor;
	const struct guard_clock *clock = &config->store->clock;
	const struct entelea_principal *owner = &entry->binding.principal;
	struct entelea_principal actual;
	entelea_result_t rc;

	if (channel != entry->binding.channel ||
	    owner->device_id != floor->device)
		return ENTELEA_E_PERM;
	if (owner->security_revision != floor->revision ||
	    owner->revocation_epoch != floor->revocation ||
	    owner->credential_revision < floor->credential ||
	    channel->expires.clock_id != entry->expires.clock_id ||
	    channel->expires.ticks != entry->expires.ticks)
		return ENTELEA_E_STALE;
	rc = entelea_instant_check_timebase(entry->expires, &entry->basis,
					    &clock->basis);
	if (rc)
		return rc;
	rc = entelea_identity_resolve(channel, &entry->binding, clock->last,
				      &clock->basis, &actual);
	if (rc)
		return rc;
	rc = guard_status(config->authenticate(config->context, channel,
					       &entry->proof));
	if (rc)
		return rc;

	/*
	 * 认证端返回时可能已经过期或换代。重新取得可信配置和时点，
	 * 通道检查与后续动作期限检查都使用这次较晚的读数。
	 */
	rc = security_current(service);
	if (rc)
		return rc;
	return entelea_identity_resolve(channel, &entry->binding, clock->last,
					&clock->basis, &actual);
}

entelea_result_t
entelea_security_bind(struct entelea_security *service,
		      const struct entelea_identity_channel *channel,
		      const struct entelea_subject_proof *proof,
		      uint64_t *out)
{
	struct security_binding *slot = NULL, candidate;
	struct security_store *store;
	entelea_result_t rc;
	size_t i;

	if (!service || !channel || !proof || !out || !proof->credential ||
	    proof->kind < ENTELEA_SUBJECT_DEVICE ||
	    proof->kind > ENTELEA_SUBJECT_WORKCELL)
		return ENTELEA_E_INVALID;
	rc = security_current(service);
	if (rc)
		return rc;
	store = service->config.store;
	candidate = (struct security_binding){
		.binding = {
			.channel = channel, .principal = channel->authenticated,
		},
		.expires = channel->expires, .basis = channel->timebase,
		.proof = *proof,
	};
	rc = check_binding(service, channel, &candidate);
	if (rc)
		return rc;
	for (i = 0; i < service->config.slots; i++) {
		if (service->bindings[i].binding.channel == channel)
			return ENTELEA_E_BUSY;
		if (!service->bindings[i].serial)
			slot = &service->bindings[i];
	}
	if (!slot)
		return ENTELEA_E_NOMEM;
	if (store->binding_serial == UINT64_MAX)
		return ENTELEA_E_RANGE;
	candidate.serial = ++store->binding_serial;
	*slot = candidate;
	*out = candidate.serial;
	return ENTELEA_OK;
}

entelea_result_t
entelea_security_resolve(struct entelea_security *service,
			 const struct entelea_identity_channel *channel,
			 uint64_t ref,
			 struct entelea_identity_binding *out)
{
	entelea_result_t rc;
	size_t i;

	if (!service || !channel || !ref || !out)
		return ENTELEA_E_INVALID;
	rc = security_current(service);
	if (rc)
		return rc;
	for (i = 0; i < service->config.slots; i++) {
		struct security_binding *entry = &service->bindings[i];

		if (entry->serial != ref)
			continue;
		rc = check_binding(service, channel, entry);
		if (!rc)
			*out = entry->binding;
		return rc;
	}
	return ENTELEA_E_STALE;
}

entelea_result_t entelea_security_unbind(struct entelea_security *service,
					uint64_t ref)
{
	size_t i;

	if (!service || !ref)
		return ENTELEA_E_INVALID;
	for (i = 0; i < service->config.slots; i++) {
		struct security_binding *entry = &service->bindings[i];

		if (entry->serial == ref) {
			*entry = (struct security_binding){ 0 };
			return ENTELEA_OK;
		}
	}
	return ENTELEA_E_STALE;
}
