/* SPDX-License-Identifier: Apache-2.0 */
#include "security_internal.h"

static bool same_snapshot(const struct entelea_security_snapshot *left,
			  const struct entelea_security_snapshot *right)
{
	return left->device == right->device && left->root == right->root &&
	       left->root_revision == right->root_revision &&
	       left->revision == right->revision &&
	       left->credential == right->credential &&
	       left->revocation == right->revocation &&
	       left->profile == right->profile && left->epoch == right->epoch &&
	       left->experiment == right->experiment &&
	       !memcmp(left->keys, right->keys, sizeof(left->keys));
}

/* 不同用途必须是不同的密钥对象。根和私钥本身都不在这里传递。 */
static entelea_result_t
validate_snapshot(const struct entelea_security_snapshot *next, uint64_t device)
{
	size_t i, j;

	if (next->device != device)
		return ENTELEA_E_PERM;
	if (!next->root || !next->root_revision || !next->revision ||
	    !next->credential || !next->revocation || !next->profile ||
	    !next->epoch || next->keys[0])
		return ENTELEA_E_CORRUPT;
	for (i = 1; i < ENTELEA_SIGN_DOMAINS; i++) {
		if (!next->keys[i])
			return ENTELEA_E_UNAVAILABLE;
		for (j = 1; j < i; j++)
			if (next->keys[i] == next->keys[j])
				return ENTELEA_E_CONFLICT;
	}
	return ENTELEA_OK;
}

static entelea_result_t
compare_snapshot(const struct entelea_security_snapshot *current,
		 const struct entelea_security_snapshot *next)
{
	size_t i, j;

	if (next->revision < current->revision ||
	    next->root_revision < current->root_revision ||
	    next->credential < current->credential ||
	    next->revocation < current->revocation ||
	    next->epoch < current->epoch)
		return ENTELEA_E_STALE;
	if ((next->revision == current->revision &&
	    !same_snapshot(current, next)) ||
	    (next->root != current->root &&
	     next->root_revision == current->root_revision) ||
	    (next->epoch == current->epoch &&
	     (next->profile != current->profile ||
	      next->experiment != current->experiment)))
		return ENTELEA_E_CONFLICT;

	/* 切换实验与生产时拒绝沿用另一域中任一用途的密钥。 */
	for (i = 1; i < ENTELEA_SIGN_DOMAINS; i++)
		for (j = 1; j < ENTELEA_SIGN_DOMAINS; j++)
			if (next->keys[i] == current->keys[j] &&
			    (i != j || next->experiment != current->experiment))
				return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

/* 必须精确命中本机受保护状态。单有较高的自报版本不能解除封锁。 */
static entelea_result_t
load_current(const struct entelea_security_config *config,
	     const struct entelea_security_snapshot *expected)
{
	struct entelea_security_snapshot actual = { 0 };
	struct security_store *store = config->store;
	entelea_result_t rc;

	rc = guard_status(config->load(config->context, &actual));
	if (rc)
		return rc;
	rc = validate_snapshot(&actual, config->device);
	if (rc)
		return rc;
	if (store->floor.revision) {
		if (actual.device != store->floor.device)
			return ENTELEA_E_PERM;
		rc = compare_snapshot(&store->floor, &actual);
		if (rc)
			return rc;
	}
	if (expected && !same_snapshot(expected, &actual))
		return ENTELEA_E_CONFLICT;
	store->floor = actual;
	return ENTELEA_OK;
}

entelea_result_t security_current(struct entelea_security *service)
{
	const struct entelea_security_config *config = &service->config;
	struct security_store *store = config->store;
	struct entelea_timebase current = { 0 };
	entelea_instant_t now = { 0 };
	entelea_result_t rc;

	if (!store || service->closing)
		return ENTELEA_E_STATE;
	if (store->blocked)
		return ENTELEA_E_STALE;
	rc = load_current(config, &store->floor);
	if (rc) {
		store->blocked = true;
		return rc;
	}
	rc = guard_status(config->sample(config->context, &now, &current));
	return rc ? rc : guard_sample(&store->clock, now, &current);
}

entelea_result_t
entelea_security_open(struct entelea_security *service,
		      const struct entelea_security_config *config)
{
	struct security_store *store;
	entelea_result_t rc;

	if (!service || !config || !config->store || !config->device ||
	    !config->slots || config->slots > GUARD_SLOTS)
		return ENTELEA_E_INVALID;
	if (service->config.store)
		return ENTELEA_E_STATE;
	store = config->store;
	if (store->occupied)
		return ENTELEA_E_BUSY;
	if (!config->load || !config->approve || !config->install ||
	    !config->authenticate || !config->sample || !config->authorize ||
	    !config->hash || !config->sign || !config->verify ||
	    !config->measure || !config->deliver || !config->proof)
		return ENTELEA_E_UNAVAILABLE;
	/* 写入不明允许重新装配以便恢复，仍禁止新工作。 */
	if (!store->blocked) {
		rc = load_current(config, NULL);
		if (rc)
			return rc;
	} else if (store->floor.device != config->device) {
		return ENTELEA_E_PERM;
	}
	*service = (struct entelea_security){ .config = *config };
	store->occupied = true;
	return ENTELEA_OK;
}

entelea_result_t
entelea_security_recover(struct entelea_security *service,
			 const struct entelea_security_snapshot *snapshot)
{
	entelea_result_t rc;

	if (!service || !snapshot)
		return ENTELEA_E_INVALID;
	if (!service->config.store || service->closing)
		return ENTELEA_E_STATE;
	rc = load_current(&service->config, snapshot);
	if (rc)
		return rc;
	memset(service->bindings, 0, sizeof(service->bindings));
	service->config.store->blocked = false;
	return ENTELEA_OK;
}

entelea_result_t entelea_security_close(struct entelea_security *service)
{
	struct security_store *store;
	size_t i;

	if (!service)
		return ENTELEA_E_INVALID;
	store = service->config.store;
	if (!store)
		return ENTELEA_OK;
	service->closing = true;
	memset(service->bindings, 0, sizeof(service->bindings));
	for (i = 0; i < GUARD_SLOTS; i++) {
		struct guard_job *saved = &store->signatures[i].saved;

		if (saved->outcome == ENTELEA_GUARD_READY)
			saved->outcome = ENTELEA_GUARD_DENIED;
	}
	for (i = 0; i < GUARD_SLOTS; i++)
		if (store->signatures[i].saved.outcome)
			return ENTELEA_E_BUSY;
	store->occupied = false;
	*service = (struct entelea_security){ 0 };
	return ENTELEA_OK;
}

static entelea_result_t security_change(struct entelea_security *service,
				       const struct entelea_security_change *change,
				       bool revoke)
{
	const struct entelea_security_config *config;
	struct security_store *store;
	entelea_result_t rc;
	size_t i;

	if (!service || !change || !change->approval)
		return ENTELEA_E_INVALID;
	config = &service->config;
	store = config->store;
	if (!store || service->closing)
		return ENTELEA_E_STATE;
	if (store->blocked)
		return ENTELEA_E_STALE;
	/*
	 * 恢复可以引入更新的快照，但不会给旧批准号追加授权。
	 * 尤其不能让普通更新的成功回音被误解为已经撤权。
	 */
	if (store->decision == change->approval) {
		if (store->decision_revoked != revoke ||
		    store->decision_revision != store->floor.revision ||
		    !same_snapshot(&change->next, &store->floor))
			return ENTELEA_E_CONFLICT;
		return ENTELEA_OK;
	}
	rc = validate_snapshot(&change->next, config->device);
	if (rc)
		return rc;
	rc = compare_snapshot(&store->floor, &change->next);
	if (rc)
		return rc;
	if (change->next.revision == store->floor.revision ||
	    revoke != (change->next.revocation > store->floor.revocation))
		return ENTELEA_E_STALE;
	rc = guard_status(config->approve(config->context, &store->floor, change));
	if (rc)
		return rc;

	/* 不依赖普通时钟执行独立撤权。先抬高恢复下限，再尝试安装。 */
	store->blocked = true;
	store->floor = change->next;
	store->decision = change->approval;
	store->decision_revision = change->next.revision;
	store->decision_revoked = revoke;
	memset(service->bindings, 0, sizeof(service->bindings));
	for (i = 0; i < GUARD_SLOTS; i++) {
		struct guard_job *saved = &store->signatures[i].saved;

		if (saved->outcome == ENTELEA_GUARD_READY)
			saved->outcome = ENTELEA_GUARD_DENIED;
	}
	rc = guard_status(config->install(config->context, change));
	if (!rc)
		rc = load_current(config, &change->next);
	store->blocked = rc != ENTELEA_OK;
	return rc;
}

entelea_result_t
entelea_security_update(struct entelea_security *service,
			const struct entelea_security_change *change)
{
	return security_change(service, change, false);
}

entelea_result_t
entelea_security_revoke(struct entelea_security *service,
			const struct entelea_security_change *revocation)
{
	return security_change(service, revocation, true);
}
