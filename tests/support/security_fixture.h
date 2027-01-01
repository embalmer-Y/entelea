/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_SECURITY_FIXTURE_H
#define ENTELEA_TEST_SECURITY_FIXTURE_H

#include "security_internal.h"
#include <admission_vector.h>
#include <windows.h>
#include <bcrypt.h>

/* 主机和另一设备各持独立的临时句柄。测试从不取出私钥字节。 */
struct vault {
	BCRYPT_KEY_HANDLE keys[ENTELEA_SIGN_DOMAINS];
	BCRYPT_KEY_HANDLE other;
	struct entelea_security_snapshot current;
	struct entelea_security_change approved;
	struct security_permission permit;
	struct entelea_security_envelope delivered;
	/* 接收端按原动作和消息项号独立留证，不依赖最后一条消息的内容。 */
	struct entelea_broker_ref accepted[GUARD_HISTORY];
	uint64_t items[GUARD_HISTORY];
	const struct entelea_identity_channel *connection;
	uint64_t now, after_authentication;
	unsigned int signatures, deliveries, installs;
	bool bad_boot, broken, offline, lose_reply, changed;
};

static struct vault vault;
static struct security_store store;
static struct entelea_security service;
static struct entelea_identity_channel channel;
static struct entelea_security_config config;
static struct entelea_broker_job job;
static struct entelea_broker_proposal proposal;
static struct entelea_security_content content;
static struct entelea_broker_evidence item;
static uint64_t binding;
static const struct entelea_subject_proof proof = { ENTELEA_SUBJECT_APP, 89 };

static entelea_result_t load(void *context, struct entelea_security_snapshot *out)
{
	struct vault *provider = context;

	if (provider->bad_boot)
		return ENTELEA_E_INVALID_SIG;
	*out = provider->current;
	return ENTELEA_OK;
}

/* 由治理端另存批准对象。测试比对字段，不签署原生结构体。 */
static entelea_result_t approve(void *context,
				const struct entelea_security_snapshot *current,
				const struct entelea_security_change *change)
{
	struct vault *provider = context;
	const struct entelea_security_snapshot *approved = &provider->approved.next;
	const struct entelea_security_snapshot *next = &change->next;

	if (current->root != provider->current.root ||
	    current->revision != provider->current.revision ||
	    provider->approved.approval != change->approval ||
	    approved->root != next->root || approved->device != next->device ||
	    approved->root_revision != next->root_revision ||
	    approved->revision != next->revision ||
	    approved->credential != next->credential ||
	    approved->revocation != next->revocation ||
	    approved->epoch != next->epoch ||
	    approved->profile != next->profile ||
	    approved->experiment != next->experiment ||
	    memcmp(approved->keys, next->keys, sizeof(next->keys)))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

static entelea_result_t install(void *context,
				const struct entelea_security_change *change)
{
	struct vault *provider = context;

	provider->installs++;
	if (provider->broken)
		return ENTELEA_E_IO;
	provider->current = change->next;
	return ENTELEA_OK;
}

static entelea_result_t authenticate(void *context,
				     const struct entelea_identity_channel *connection,
				     const struct entelea_subject_proof *actual)
{
	struct vault *provider = context;

	if (connection != provider->connection || actual->kind != proof.kind ||
	    actual->credential != proof.credential ||
	    !guard_owner_equal(&connection->authenticated, &observer_client))
		return ENTELEA_E_PERM;
	/* 认证开始时仍有效，在提供方返回之前跨过外部期限。 */
	if (provider->after_authentication)
		provider->now = provider->after_authentication;
	return ENTELEA_OK;
}

static entelea_result_t sample(void *context, entelea_instant_t *now,
			       struct entelea_timebase *current)
{
	const struct vault *provider = context;

	if (provider->offline)
		return ENTELEA_E_IO;
	*now = (entelea_instant_t){ 7, provider->now };
	*current = mapping;
	return ENTELEA_OK;
}

static entelea_result_t authorize(void *context,
				  const struct entelea_broker_job *actual,
				  struct security_permission *out)
{
	const struct vault *provider = context;

	if (!guard_action_equal(job.ref, actual->ref) ||
	    !guard_owner_equal(actual->owner, &observer_client))
		return ENTELEA_E_PERM;
	*out = provider->permit;
	out->binding = binding;
	return ENTELEA_OK;
}

static entelea_result_t sign_message(void *context,
				      const struct entelea_broker_job *actual,
				      const struct entelea_security_content *payload,
				      const uint8_t *digest, uint8_t *signature)
{
	struct vault *provider = context;
	uint8_t hash[32];
	ULONG length = 0;
	BCRYPT_KEY_HANDLE key = provider->keys[payload->domain];

	if (!guard_action_equal(actual->ref, payload->action) ||
	    provider->permit.key != payload->key ||
	    provider->current.revision != payload->revision)
		return ENTELEA_E_PERM;
	memcpy(hash, digest, sizeof(hash));
	provider->signatures++;
	if (BCryptSignHash(key, NULL, hash, 32, signature, 64, &length, 0) ||
	    length != 64)
		return ENTELEA_E_IO;
	return ENTELEA_OK;
}

static entelea_result_t verify_signature(void *context, uint64_t key,
					  const uint8_t *digest,
					  const uint8_t *signature)
{
	const struct vault *provider = context;
	uint8_t hash[32], copy[64];
	BCRYPT_KEY_HANDLE handle;

	if (!key || key >= ENTELEA_SIGN_DOMAINS)
		return ENTELEA_E_INVALID_SIG;
	handle = provider->changed ? provider->other : provider->keys[key];
	memcpy(hash, digest, sizeof(hash));
	memcpy(copy, signature, sizeof(copy));
	if (BCryptVerifySignature(handle, NULL, hash, 32, copy, 64, 0))
		return ENTELEA_E_INVALID_SIG;
	return ENTELEA_OK;
}

static entelea_result_t measure(void *context, uint8_t *measurements)
{
	struct vault *provider = context;
	size_t i;

	if (provider->bad_boot)
		return ENTELEA_E_UNAVAILABLE;
	for (i = 0; i < 4; i++)
		memset(measurements + 32 * i, (int)i + 1, 32);
	return ENTELEA_OK;
}

static entelea_result_t deliver(void *context,
				const struct entelea_broker_job *actual,
				const struct entelea_security_envelope *envelope)
{
	struct vault *provider = context;

	if (provider->current.revision != envelope->content.revision ||
	    !guard_action_equal(actual->ref, envelope->content.action) ||
	    provider->permit.sequence != envelope->content.sequence)
		return ENTELEA_E_NOT_SENT;
	if (provider->deliveries == GUARD_HISTORY)
		return ENTELEA_E_NOT_SENT;
	provider->accepted[provider->deliveries] = actual->ref;
	provider->items[provider->deliveries] = envelope->content.sequence;
	provider->delivered = *envelope;
	provider->deliveries++;
	return provider->lose_reply ? ENTELEA_E_IO : ENTELEA_OK;
}

static entelea_result_t receipt(void *context,
				const struct entelea_guard_evidence *evidence)
{
	const struct vault *provider = context;
	bool found = false;
	size_t i;

	for (i = 0; i < provider->deliveries; i++) {
		if (provider->items[i] == evidence->ref.item &&
		    guard_action_equal(provider->accepted[i],
				       evidence->ref.action)) {
			found = true;
			break;
		}
	}
	if (evidence->proof != 71 ||
	    found != (evidence->outcome == ENTELEA_GUARD_SENT))
		return ENTELEA_E_INVALID_SIG;
	return ENTELEA_OK;
}

static bool setup_security(void)
{
	static const uint8_t command[32] = { 2 };
	size_t i;

	store = (struct security_store){ 0 };
	service = (struct entelea_security){ 0 };
	channel = (struct entelea_identity_channel){
		.authenticated = observer_client, .timebase = mapping,
		.expires = { 7, 25 },
	};
	vault.current = (struct entelea_security_snapshot){
		.device = observer_client.device_id, .root = 17, .root_revision = 3,
		.revision = 35, .credential = 34, .revocation = 36,
		.profile = 12, .epoch = 13, .experiment = true,
	};
	for (i = 1; i < ENTELEA_SIGN_DOMAINS; i++)
		vault.current.keys[i] = i;
	vault.connection = &channel;
	vault.now = 19;
	vault.after_authentication = 0;
	vault.signatures = vault.deliveries = vault.installs = 0;
	vault.bad_boot = vault.broken = vault.offline = false;
	vault.lose_reply = vault.changed = false;
	config = (struct entelea_security_config){
		.store = &store, .slots = 2, .device = observer_client.device_id,
		.context = &vault, .load = load, .approve = approve,
		.install = install, .authenticate = authenticate, .sample = sample,
		.authorize = authorize, .hash = test_sha256, .sign = sign_message,
		.verify = verify_signature, .measure = measure,
		.deliver = deliver, .proof = receipt,
	};
	proposal = (struct entelea_broker_proposal){
		.request = { 41, ENTELEA_ACTION_PLATFORM_OPERATION, { 7, 20 }, true },
		.target = { .device = config.device, .generation = 53 },
		.profile = 12, .epoch = 13, .approval = 91, .permit = 92,
		.scope = { 1, 2, 3, 4, 5, 6 },
		.flags = ENTELEA_OP_STREAM | ENTELEA_OP_EXPORT,
	};
	item = (struct entelea_broker_evidence){
		.ref = { config.device, 7, 41, 53, 101 },
		.kind = ENTELEA_NEXT_ITEM, .submission = 1,
	};
	job = (struct entelea_broker_job){
		.ref = item.ref, .owner = &observer_client, .proposal = &proposal,
		.revision = 5, .command = command, .item = &item,
	};
	content = (struct entelea_security_content){
		.action = item.ref, .domain = ENTELEA_SIGN_TRANSPORT,
		.key = ENTELEA_SIGN_TRANSPORT, .revision = 35,
		.target = 3, .approval = 91, .sequence = 1,
		.length = 2, .bytes = { 17, 24 },
	};
	CHECK(!test_sha256(content.bytes, content.length, content.digest));
	vault.permit = (struct security_permission){
		.domain = content.domain, .key = content.key,
		.target = 3, .approval = 91, .sequence = 1, .expires = 22,
		.source = 2, .purpose = 1, .category = 4, .filter = 5,
		.next_tick = 18, .remaining = 2, .length = 2,
	};
	memcpy(vault.permit.digest, content.digest, 32);
	CHECK(!entelea_security_open(&service, &config));
	CHECK(!entelea_security_bind(&service, &channel, &proof, &binding));
	return true;
}

#endif /* ENTELEA_TEST_SECURITY_FIXTURE_H */
