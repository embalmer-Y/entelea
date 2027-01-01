/* SPDX-License-Identifier: Apache-2.0 */
#include <security_fixture.h>

static bool roots(void)
{
	struct entelea_identity_binding current = { 0 };
	struct entelea_identity_channel copy;
	struct entelea_security_change change;
	struct entelea_subject_proof forged = proof;
	uint64_t old, untouched = 56;

	CHECK(setup_security());
	copy = channel;
	CHECK(!entelea_security_resolve(&service, &channel, binding, &current));
	CHECK(entelea_security_resolve(&service, &copy, binding, &current) ==
	      ENTELEA_E_PERM);
	CHECK(current.channel == &channel);
	forged.kind = ENTELEA_SUBJECT_SERVICE;
	CHECK(entelea_security_bind(&service, &channel, &forged, &untouched) ==
	      ENTELEA_E_PERM);
	CHECK(untouched == 56);
	old = binding;
	CHECK(!entelea_security_unbind(&service, binding));
	CHECK(!entelea_security_bind(&service, &channel, &proof, &binding));
	CHECK(old != binding);
	CHECK(entelea_security_resolve(&service, &channel, old, &current) ==
	      ENTELEA_E_STALE);
	channel.authenticated.generation++;
	CHECK(entelea_security_resolve(&service, &channel, binding, &current) ==
	      ENTELEA_E_STALE);
	channel = copy;
	vault.now = 25;
	CHECK(entelea_security_resolve(&service, &channel, binding, &current) ==
	      ENTELEA_E_STALE);
	change = (struct entelea_security_change){ vault.current, 13 };
	change.next.root++;
	change.next.revision++;
	CHECK(entelea_security_update(&service, &change) == ENTELEA_E_CONFLICT);
	change.next.root_revision++;
	CHECK(entelea_security_update(&service, &change) == ENTELEA_E_PERM);
	vault.approved = change;
	CHECK(!entelea_security_update(&service, &change));
	CHECK(!entelea_security_update(&service, &change) && vault.installs == 1);
	change.next.root_revision--;
	CHECK(entelea_security_update(&service, &change) == ENTELEA_E_CONFLICT);
	change.approval++;
	CHECK(entelea_security_update(&service, &change) == ENTELEA_E_STALE);
	CHECK(!entelea_security_close(&service));
	vault.bad_boot = true;
	CHECK(entelea_security_open(&service, &config) ==
	      ENTELEA_E_INVALID_SIG);
	vault.bad_boot = false;
	vault.current.root = 0;
	CHECK(entelea_security_open(&service, &config) == ENTELEA_E_CORRUPT);
	vault.current.root = 18;
	vault.current.keys[ENTELEA_SIGN_APPROVAL] = ENTELEA_SIGN_DEVICE;
	CHECK(entelea_security_open(&service, &config) == ENTELEA_E_CONFLICT);
	vault.current.device++;
	CHECK(entelea_security_open(&service, &config) == ENTELEA_E_PERM);
	CHECK(setup_security());
	CHECK(!entelea_security_unbind(&service, binding));
	store.binding_serial = UINT64_MAX;
	CHECK(entelea_security_bind(&service, &channel, &proof, &untouched) ==
	      ENTELEA_E_RANGE);
	CHECK(untouched == 56 && !entelea_security_close(&service));
	return true;
}

static bool complete(struct entelea_guard_ref ref, uint32_t outcome)
{
	struct entelea_guard_evidence evidence = { ref, 71, outcome, true, true, true };

	CHECK(!entelea_security_reconcile(&service, ref, &evidence));
	CHECK(entelea_security_reconcile(&service, ref, &evidence) ==
	      ENTELEA_E_STALE);
	return true;
}

static bool signatures(void)
{
	struct entelea_guard_ref ref = { .serial = 99 };
	struct entelea_guard_evidence denied;
	struct entelea_security_content actual, forged;
	struct entelea_security_envelope copy;

	CHECK(setup_security());
	forged = content;
	forged.bytes[0]++;
	CHECK(entelea_security_sign(&service, &job, &forged, &ref) ==
	      ENTELEA_E_INVALID_SIG);
	CHECK(!test_sha256(forged.bytes, forged.length, forged.digest));
	CHECK(entelea_security_sign(&service, &job, &forged, &ref) ==
	      ENTELEA_E_INVALID_SIG);
	forged = content;
	forged.target++;
	CHECK(entelea_security_sign(&service, &job, &forged, &ref) ==
	      ENTELEA_E_PERM);
	forged = content;
	forged.domain = ENTELEA_SIGN_COMMAND;
	forged.key = ENTELEA_SIGN_COMMAND;
	CHECK(entelea_security_sign(&service, &job, &forged, &ref) ==
	      ENTELEA_E_PERM);
	/* 请求不存在的密钥导出用途，不能进入提供方。 */
	forged.domain = ENTELEA_SIGN_DOMAINS;
	CHECK(entelea_security_sign(&service, &job, &forged, &ref) ==
	      ENTELEA_E_INVALID);
	CHECK(!vault.signatures && ref.serial == 99);
	content.bytes[content.length] = 0xab;
	CHECK(!entelea_security_sign(&service, &job, &content, &ref));
	content.bytes[0]++;
	CHECK(!entelea_security_release(&service, ref));
	CHECK(!entelea_security_release(&service, ref));
	CHECK(vault.signatures == 1 && vault.deliveries == 1);
	copy = vault.delivered;
	CHECK(copy.content.bytes[copy.content.length] == 0);
	copy.content.bytes[copy.content.length] = 0xcd;
	CHECK(!entelea_security_verify(&service, &copy, &actual));
	CHECK(actual.bytes[0] == 17 && !actual.bytes[actual.length]);
	copy.content.target++;
	CHECK(entelea_security_verify(&service, &copy, &actual) ==
	      ENTELEA_E_INVALID_SIG);
	CHECK(actual.target == 3);
	vault.changed = true;
	CHECK(entelea_security_verify(&service, &vault.delivered, &actual) ==
	      ENTELEA_E_INVALID_SIG);
	vault.changed = false;
	CHECK(complete(ref, ENTELEA_GUARD_SENT));
	content.bytes[0]--;
	CHECK(entelea_security_sign(&service, &job, &content, &ref) ==
	      ENTELEA_E_STALE);
	CHECK(vault.signatures == 1);
	item.submission = ++content.sequence;
	vault.permit.sequence++;
	CHECK(!entelea_security_sign(&service, &job, &content, &ref));
	vault.lose_reply = true;
	CHECK(entelea_security_release(&service, ref) == ENTELEA_E_IO);
	CHECK(entelea_security_release(&service, ref) == ENTELEA_E_BUSY);
	CHECK(entelea_security_close(&service) == ENTELEA_E_BUSY);
	CHECK(vault.signatures == 2 && vault.deliveries == 2);
	/* 出口已记下第二项，丢失的是应答。不得凭错误否认释放记录。 */
	denied = (struct entelea_guard_evidence){
		ref, 71, ENTELEA_GUARD_DENIED, true, true, true,
	};
	CHECK(entelea_security_reconcile(&service, ref, &denied) ==
	      ENTELEA_E_INVALID_SIG);
	CHECK(entelea_security_close(&service) == ENTELEA_E_BUSY);
	CHECK(complete(ref, ENTELEA_GUARD_SENT));
	CHECK(!entelea_security_close(&service));
	CHECK(!entelea_security_open(&service, &config));
	CHECK(!entelea_security_bind(&service, &channel, &proof, &binding));
	CHECK(entelea_security_sign(&service, &job, &content, &ref) ==
	      ENTELEA_E_STALE);
	CHECK(!entelea_security_close(&service));
	return true;
}

static bool revoke(void)
{
	struct entelea_security_change change;
	struct entelea_guard_ref ref;
	struct entelea_identity_binding current;

	CHECK(setup_security());
	CHECK(!entelea_security_sign(&service, &job, &content, &ref));
	change = (struct entelea_security_change){ vault.current, 74 };
	change.next.revocation++;
	change.next.revision++;
	vault.approved = change;
	vault.broken = vault.offline = true;
	CHECK(entelea_security_revoke(&service, &change) == ENTELEA_E_IO);
	CHECK(entelea_security_release(&service, ref) == ENTELEA_E_STALE);
	CHECK(!vault.deliveries && vault.signatures == 1);
	CHECK(complete(ref, ENTELEA_GUARD_DENIED));
	CHECK(!entelea_security_close(&service));
	CHECK(!entelea_security_open(&service, &config));
	CHECK(entelea_security_recover(&service, &vault.current) ==
	      ENTELEA_E_STALE);
	vault.current = change.next;
	vault.offline = false;
	CHECK(!entelea_security_recover(&service, &vault.current));
	CHECK(!entelea_security_revoke(&service, &change));
	CHECK(entelea_security_resolve(&service, &channel, binding, &current) ==
	      ENTELEA_E_STALE);
	CHECK(entelea_security_bind(&service, &channel, &proof, &binding) ==
	      ENTELEA_E_STALE);
	CHECK(!entelea_security_close(&service));
	return true;
}

static bool attest_device(void)
{
	struct entelea_guard_ref ref;
	struct entelea_security_envelope copy;
	struct entelea_security_content actual;
	size_t i;

	CHECK(setup_security());
	job.item = NULL;
	proposal.flags = 0;
	vault.permit.domain = ENTELEA_SIGN_DEVICE;
	vault.permit.key = ENTELEA_SIGN_DEVICE;
	vault.permit.challenge = 35;
	CHECK(entelea_security_attest(&service, &job, 17, &ref) ==
	      ENTELEA_E_PERM);
	CHECK(!vault.signatures);
	CHECK(!entelea_security_attest(&service, &job, 35, &ref));
	CHECK(!entelea_security_release(&service, ref));
	CHECK(!entelea_security_verify(&service, &vault.delivered, &actual));
	CHECK(actual.bytes[7] == 35 && actual.length == 136);
	for (i = 0; i < 5; i++) {
		copy = vault.delivered;
		copy.content.bytes[i ? 8 + 32 * (i - 1) : 7]++;
		CHECK(!test_sha256(copy.content.bytes, copy.content.length,
				   copy.content.digest));
		CHECK(entelea_security_verify(&service, &copy, &actual) ==
		      ENTELEA_E_INVALID_SIG);
	}
	CHECK(complete(ref, ENTELEA_GUARD_SENT));
	CHECK(!entelea_security_close(&service));
	return true;
}

static bool signing_boundaries(void)
{
	struct entelea_guard_ref ref = { .serial = 86 };
	struct entelea_security_change change;

	CHECK(setup_security());
	change = (struct entelea_security_change){ vault.current, 55 };
	change.next.experiment = false;
	change.next.revision++;
	change.next.epoch++;
	vault.approved = change;
	CHECK(entelea_security_update(&service, &change) == ENTELEA_E_PERM);
	CHECK(!vault.installs);
	vault.permit.remaining = 0;
	CHECK(entelea_security_sign(&service, &job, &content, &ref) ==
	      ENTELEA_E_PERM);
	vault.permit.remaining = 1;
	vault.permit.next_tick = 20;
	CHECK(entelea_security_sign(&service, &job, &content, &ref) ==
	      ENTELEA_E_STALE);
	vault.permit.next_tick = 19;
	job.ref.device++;
	CHECK(entelea_security_sign(&service, &job, &content, &ref) ==
	      ENTELEA_E_PERM);
	job.ref.device--;
	CHECK(!vault.signatures && ref.serial == 86);
	CHECK(!entelea_security_sign(&service, &job, &content, &ref));
	CHECK(!entelea_security_unbind(&service, binding));
	CHECK(!entelea_security_bind(&service, &channel, &proof, &binding));
	CHECK(entelea_security_release(&service, ref) == ENTELEA_E_STALE);
	CHECK(!vault.deliveries && complete(ref, ENTELEA_GUARD_DENIED));
	item.submission = ++content.sequence;
	vault.permit.sequence++;
	CHECK(!entelea_security_sign(&service, &job, &content, &ref));
	vault.now = 20;
	CHECK(entelea_security_release(&service, ref) == ENTELEA_E_TIMEOUT);
	CHECK(!vault.deliveries && complete(ref, ENTELEA_GUARD_DENIED));
	CHECK(!entelea_security_close(&service));
	return true;
}

/* 更新和撤销即便携带完全相同的快照，也不能互相充当成功应答。 */
static bool decision_replay(void)
{
	struct entelea_security_change change;

	CHECK(setup_security());
	change = (struct entelea_security_change){ vault.current, 74 };
	change.next.revision++;
	vault.approved = change;
	CHECK(!entelea_security_update(&service, &change));
	CHECK(entelea_security_revoke(&service, &change) ==
	      ENTELEA_E_CONFLICT);
	CHECK(!entelea_security_update(&service, &change));
	CHECK(vault.installs == 1 && vault.current.revocation == 36);

	change.next.revision++;
	change.next.revocation++;
	change.approval++;
	vault.approved = change;
	CHECK(!entelea_security_revoke(&service, &change));
	CHECK(!entelea_security_close(&service));
	CHECK(!entelea_security_open(&service, &config));
	CHECK(entelea_security_update(&service, &change) ==
	      ENTELEA_E_CONFLICT);
	CHECK(!entelea_security_revoke(&service, &change));
	CHECK(vault.installs == 2 && vault.current.revocation == 37);

	/* 从受保护端独立恢复了更新的状态，旧批准号不会跟随快照。 */
	vault.current.revision++;
	CHECK(!entelea_security_recover(&service, &vault.current));
	change.next = vault.current;
	CHECK(entelea_security_revoke(&service, &change) ==
	      ENTELEA_E_CONFLICT);
	CHECK(vault.installs == 2 && !entelea_security_close(&service));
	return true;
}

static bool authentication_deadline(void)
{
	struct entelea_guard_ref ref = { .serial = 51 };
	struct entelea_identity_binding current = { .revoked = true };
	uint64_t untouched = 63;

	CHECK(setup_security());
	vault.after_authentication = channel.expires.ticks;
	CHECK(entelea_security_resolve(&service, &channel, binding, &current) ==
	      ENTELEA_E_STALE);
	CHECK(current.revoked && !current.channel);
	CHECK(!entelea_security_close(&service));

	CHECK(setup_security());
	CHECK(!entelea_security_unbind(&service, binding));
	vault.after_authentication = channel.expires.ticks;
	CHECK(entelea_security_bind(&service, &channel, &proof, &untouched) ==
	      ENTELEA_E_STALE);
	CHECK(untouched == 63 && store.binding_serial == binding);
	CHECK(!entelea_security_close(&service));

	/* 动作期限为 20，通道本身到 25 才过期。分别核对两个边界。 */
	CHECK(setup_security());
	vault.after_authentication = 20;
	CHECK(entelea_security_sign(&service, &job, &content, &ref) ==
	      ENTELEA_E_TIMEOUT);
	CHECK(!vault.signatures && ref.serial == 51);
	CHECK(!entelea_security_close(&service));

	CHECK(setup_security());
	CHECK(!entelea_security_sign(&service, &job, &content, &ref));
	vault.after_authentication = 21;
	CHECK(entelea_security_release(&service, ref) == ENTELEA_E_TIMEOUT);
	CHECK(!vault.deliveries && complete(ref, ENTELEA_GUARD_DENIED));
	CHECK(!entelea_security_close(&service));
	return true;
}

int main(void)
{
	BCRYPT_ALG_HANDLE algorithm = NULL;
	bool success = false;
	size_t i;

	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM,
					NULL, 0))
		return 1;
	for (i = 1; i <= ENTELEA_SIGN_DOMAINS; i++) {
		BCRYPT_KEY_HANDLE *key = i == ENTELEA_SIGN_DOMAINS ?
					 &vault.other : &vault.keys[i];

		if (BCryptGenerateKeyPair(algorithm, key, 256, 0) ||
		    BCryptFinalizeKeyPair(*key, 0))
			goto cleanup;
	}
	if (!roots() || !signatures() || !revoke() || !attest_device() ||
	    !signing_boundaries())
		goto cleanup;
	success = decision_replay();
	if (!authentication_deadline())
		success = false;
	if (!success)
		goto cleanup;
	puts("PASS: Governance replay binds approval, operation and revision");
	puts("PASS: Binding, signing and delivery recheck expiry");
	puts("PASS: Private channel, trust roots, rotation and rollback");
	puts("PASS: CNG ephemeral keys, signed bytes and restricted stream");
	puts("PASS: Revocation, failed installation, recovery and lost reply");
	puts("PASS: Production boundary, quota, rebinding and expired release");
	puts("PASS: Attestation binds challenge and four measurements");
cleanup:
	for (i = 1; i < ENTELEA_SIGN_DOMAINS; i++)
		if (vault.keys[i])
			BCryptDestroyKey(vault.keys[i]);
	if (vault.other)
		BCryptDestroyKey(vault.other);
	BCryptCloseAlgorithmProvider(algorithm, 0);
	return success ? 0 : 1;
}
