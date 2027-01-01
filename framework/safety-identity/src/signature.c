/* SPDX-License-Identifier: Apache-2.0 */
#include "security_internal.h"

/* 固定宽度的大端字段加显式长度，避免结构体填充和宿主字节序进入签名。 */
static void put_number(uint8_t *bytes, uint64_t value)
{
	size_t i;

	for (i = 0; i < 8; i++) {
		bytes[7 - i] = (uint8_t)value;
		value >>= 8;
	}
}

static entelea_result_t
content_hash(const struct entelea_security_config *config,
	     const struct entelea_security_content *content, uint8_t *out)
{
	const struct entelea_security_snapshot *floor = &config->store->floor;
	const struct entelea_broker_ref *action = &content->action;
	const uint64_t fields[] = {
		content->domain, content->key, content->revision,
		action->device, action->source, action->request,
		action->generation, action->writer, content->target,
		content->approval, content->sequence, content->length,
	};
	uint8_t input[sizeof(fields) + 32 + ENTELEA_BROKER_PAYLOAD];
	uint8_t digest[32];
	entelea_result_t rc;
	size_t i;

	if (!content->domain || content->domain >= ENTELEA_SIGN_DOMAINS ||
	    !content->target || !content->approval || !content->sequence ||
	    !action->source || !action->request || !action->generation ||
	    !action->writer || !content->length ||
	    content->length > sizeof(content->bytes))
		return ENTELEA_E_INVALID;
	if (action->device != floor->device ||
	    content->key != floor->keys[content->domain])
		return ENTELEA_E_PERM;
	if (content->revision != floor->revision)
		return ENTELEA_E_STALE;
	rc = guard_status(config->hash(content->bytes, content->length, digest));
	if (rc)
		return rc;
	if (memcmp(digest, content->digest, sizeof(digest)))
		return ENTELEA_E_INVALID_SIG;
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
		put_number(input + i * 8, fields[i]);
	memcpy(input + sizeof(fields), digest, sizeof(digest));
	memcpy(input + sizeof(fields) + 32, content->bytes, content->length);
	return guard_status(config->hash(input, sizeof(fields) + 32 +
					 content->length, out));
}

entelea_result_t
entelea_security_verify(struct entelea_security *service,
			const struct entelea_security_envelope *envelope,
			struct entelea_security_content *out)
{
	const struct entelea_security_config *config;
	uint8_t digest[32];
	entelea_result_t rc;

	if (!service || !envelope || !out)
		return ENTELEA_E_INVALID;
	config = &service->config;
	rc = security_current(service);
	if (!rc)
		rc = content_hash(config, &envelope->content, digest);
	if (!rc)
		rc = guard_status(config->verify(config->context,
						  envelope->content.key,
						  digest, envelope->signature));
	if (!rc) {
		/* 签名只覆盖声明长度。不向消费者透传未签名的缓冲区尾部。 */
		*out = envelope->content;
		memset(out->bytes + out->length, 0, sizeof(out->bytes) - out->length);
	}
	return rc;
}

/* 首次签署找到当前通道后保留其代次，关闭后即使同一主体重连也不能交出。 */
static entelea_result_t
check_signer(struct entelea_security *service, struct security_signature *entry)
{
	const struct entelea_security_config *config = &service->config;
	const struct entelea_security_content *content = &entry->envelope.content;
	struct entelea_broker_job job = guard_restore(&entry->saved);
	const struct entelea_broker_proposal *proposal = job.proposal;
	const struct security_store *store = config->store;
	entelea_instant_t deadline = proposal->request.deadline;
	struct entelea_identity_binding binding;
	struct security_permission permit = { 0 };
	uint8_t challenge[8];
	entelea_result_t rc;
	size_t i;

	/* 先取原许可指向的通道，再核实其身份，以较晚的采样判断有效期。 */
	rc = guard_status(config->authorize(config->context, &job, &permit));
	if (rc)
		return rc;
	for (i = 0; i < config->slots; i++) {
		const struct security_binding *current = &service->bindings[i];

		if (!current->serial || permit.binding != current->serial ||
		    (entry->binding && entry->binding != current->serial) ||
		    !guard_owner_equal(job.owner, &current->binding.principal))
			continue;
		rc = entelea_security_resolve(service, current->binding.channel,
					      current->serial, &binding);
		if (rc)
			return rc;
		entry->binding = current->serial;
		break;
	}
	if (i == config->slots || store->floor.profile != proposal->profile ||
	    store->floor.epoch != proposal->epoch ||
	    content->revision != store->floor.revision)
		return ENTELEA_E_STALE;
	if (!guard_action_equal(job.ref, content->action) ||
	    content->approval != proposal->approval ||
	    content->sequence != entry->saved.ref.item ||
	    content->target != proposal->scope.destination)
		return ENTELEA_E_PERM;
	if (job.item && (content->domain != ENTELEA_SIGN_TRANSPORT ||
			 !(proposal->flags & ENTELEA_OP_EXPORT)))
		return ENTELEA_E_PERM;
	if (deadline.clock_id) {
		if (deadline.clock_id != store->clock.basis.clock_id)
			return ENTELEA_E_INVALID;
		if (store->clock.last.ticks >= deadline.ticks)
			return ENTELEA_E_TIMEOUT;
	}
	if (store->clock.last.ticks >= permit.expires ||
	    store->clock.last.ticks < permit.next_tick)
		return ENTELEA_E_STALE;
	if (permit.domain != content->domain || permit.key != content->key ||
	    permit.target != content->target ||
	    permit.approval != content->approval ||
	    permit.sequence != content->sequence || !permit.remaining ||
	    permit.source != proposal->scope.origin ||
	    permit.purpose != proposal->scope.purpose ||
	    permit.category != proposal->scope.category ||
	    permit.filter != proposal->scope.filter)
		return ENTELEA_E_PERM;
	/* 证明由独立度量端生成。其余载荷必须吻合事先核准的完整样本。 */
	if (content->domain == ENTELEA_SIGN_DEVICE) {
		put_number(challenge, permit.challenge);
		if (!permit.challenge || content->length != 136 ||
		    memcmp(content->bytes, challenge, sizeof(challenge)))
			return ENTELEA_E_PERM;
	} else if (permit.length != content->length ||
		   memcmp(permit.digest, content->digest, sizeof(permit.digest)))
		return ENTELEA_E_INVALID_SIG;
	return ENTELEA_OK;
}

static entelea_result_t sign_content(struct entelea_security *service,
				     const struct entelea_broker_job *job,
				     const struct entelea_security_content *content,
				     struct entelea_guard_ref *out)
{
	const struct entelea_security_config *config = &service->config;
	struct security_signature candidate = { .envelope.content = *content };
	struct security_store *store = config->store;
	struct security_signature *slot = NULL;
	struct entelea_broker_job copy;
	uint8_t digest[32];
	entelea_result_t rc;
	size_t i;

	rc = security_current(service);
	if (rc)
		return rc;
	rc = guard_capture(job, config->device, UINT64_MAX, &candidate.saved);
	if (rc)
		return rc;
	rc = content_hash(config, &candidate.envelope.content, digest);
	if (rc)
		return rc;
	/* 同样约束出口副本，不能在获准的样本后夹带额外应用数据。 */
	memset(candidate.envelope.content.bytes + content->length, 0,
	       sizeof(content->bytes) - content->length);
	rc = check_signer(service, &candidate);
	if (rc)
		return rc;
	for (i = 0; i < config->slots; i++) {
		struct guard_job *other = &store->signatures[i].saved;

		if (!other->outcome)
			slot = &store->signatures[i];
		if (other->outcome == ENTELEA_GUARD_UNCERTAIN &&
		    guard_action_equal(other->ref.action, job->ref))
			return ENTELEA_E_BUSY;
	}
	if (!slot)
		return ENTELEA_E_NOMEM;

	/* 先消费序号。提供方即便丢失签名应答也不能再次签同一项。 */
	rc = guard_reserve(&store->history, &candidate.saved);
	if (rc)
		return rc;
	copy = guard_restore(&candidate.saved);
	rc = guard_status(config->sign(config->context, &copy,
				       &candidate.envelope.content, digest,
				       candidate.envelope.signature));
	if (rc)
		return rc;
	*slot = candidate;
	*out = slot->saved.ref;
	return ENTELEA_OK;
}

entelea_result_t
entelea_security_sign(struct entelea_security *service,
		      const struct entelea_broker_job *job,
		      const struct entelea_security_content *content,
		      struct entelea_guard_ref *out)
{
	if (!service || !job || !content || !out)
		return ENTELEA_E_INVALID;
	/* 设备证明的字节只能在下方独立度量路径形成。 */
	if (content->domain == ENTELEA_SIGN_DEVICE)
		return ENTELEA_E_PERM;
	return sign_content(service, job, content, out);
}

entelea_result_t entelea_security_attest(struct entelea_security *service,
					const struct entelea_broker_job *job,
					uint64_t challenge,
					struct entelea_guard_ref *out)
{
	const struct entelea_security_config *config;
	struct entelea_security_content content = { 0 };
	entelea_result_t rc;

	if (!service || !job || !job->proposal || !challenge || !out)
		return ENTELEA_E_INVALID;
	config = &service->config;
	rc = security_current(service);
	if (rc)
		return rc;
	content.action = job->ref;
	content.domain = ENTELEA_SIGN_DEVICE;
	content.key = config->store->floor.keys[content.domain];
	content.revision = config->store->floor.revision;
	content.target = job->proposal->scope.destination;
	content.approval = job->proposal->approval;
	content.sequence = 1;
	/* 挑战号之后依次是固件、策略、配置、目标的四个完整度量。 */
	content.length = 8 + 4 * 32;
	put_number(content.bytes, challenge);
	rc = guard_status(config->measure(config->context, content.bytes + 8));
	if (!rc)
		rc = guard_status(config->hash(content.bytes, content.length,
					       content.digest));
	return rc ? rc : sign_content(service, job, &content, out);
}

static struct security_signature *
find_signature(struct entelea_security *service, struct entelea_guard_ref ref)
{
	struct security_store *store = service->config.store;
	size_t i;

	if (!store)
		return NULL;
	for (i = 0; i < GUARD_SLOTS; i++)
		if (guard_equal(store->signatures[i].saved.ref, ref))
			return &store->signatures[i];
	return NULL;
}

entelea_result_t entelea_security_release(struct entelea_security *service,
					 struct entelea_guard_ref ref)
{
	const struct entelea_security_config *config;
	struct security_signature *entry;
	struct entelea_security_content verified;
	struct entelea_broker_job job;
	entelea_result_t rc;

	if (!service || !ref.serial)
		return ENTELEA_E_INVALID;
	config = &service->config;
	entry = find_signature(service, ref);
	if (!entry || entry->saved.outcome == ENTELEA_GUARD_DENIED)
		return ENTELEA_E_STALE;
	if (entry->saved.outcome == ENTELEA_GUARD_SENT)
		return ENTELEA_OK;
	if (entry->saved.outcome != ENTELEA_GUARD_READY)
		return ENTELEA_E_BUSY;
	rc = entelea_security_verify(service, &entry->envelope, &verified);
	if (!rc)
		rc = check_signer(service, entry);
	if (rc) {
		entry->saved.outcome = ENTELEA_GUARD_DENIED;
		return rc;
	}
	entry->saved.outcome = ENTELEA_GUARD_UNCERTAIN;
	job = guard_restore(&entry->saved);
	rc = guard_status(config->deliver(config->context, &job, &entry->envelope));
	if (!rc)
		entry->saved.outcome = ENTELEA_GUARD_SENT;
	else if (rc == ENTELEA_E_NOT_SENT)
		entry->saved.outcome = ENTELEA_GUARD_DENIED;
	return rc;
}

entelea_result_t
entelea_security_reconcile(struct entelea_security *service,
			   struct entelea_guard_ref ref,
			   const struct entelea_guard_evidence *evidence)
{
	struct security_signature *entry;
	entelea_result_t rc;

	if (!service || !ref.serial || !evidence)
		return ENTELEA_E_INVALID;
	entry = find_signature(service, ref);
	if (!entry)
		return ENTELEA_E_STALE;
	rc = guard_finish(&entry->saved, evidence);
	if (!rc)
		rc = guard_status(service->config.proof(service->config.context,
						        evidence));
	if (!rc)
		*entry = (struct security_signature){ 0 };
	return rc;
}
