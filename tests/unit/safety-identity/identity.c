/* SPDX-License-Identifier: Apache-2.0 */
#include <discovery_fixture.h>

/* 输出先填哨兵，检查每种失败都没有提前写出部分身份。 */
static bool refused(const struct entelea_identity_channel *channel,
		    const struct entelea_identity_binding *binding,
		    entelea_instant_t now, const struct entelea_timebase *base,
		    entelea_result_t expected)
{
	struct entelea_principal out;
	unsigned char saved[sizeof(out)];

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	CHECK(entelea_identity_resolve(channel, binding, now, base, &out) ==
	      expected);
	CHECK(!memcmp(saved, &out, sizeof(out)));
	return true;
}

static bool check_channel(void)
{
	struct entelea_identity_channel channel = {
		.authenticated = observer_client,
		.expires = boundary,
		.timebase = mapping,
	};
	struct entelea_identity_channel copy = channel;
	struct entelea_identity_binding binding = {
		.channel = &channel,
		.principal = observer_client,
	};
	struct entelea_principal out;
	struct entelea_timebase current = mapping;

	CHECK(entelea_identity_resolve(&channel, &binding, before, &current,
				       &out) == ENTELEA_OK);
	CHECK(out.device_id == UINT64_C(0x100000007) && out.subject_id == 31);
	CHECK(out.instance_id == 32 && out.generation == 33);
	CHECK(out.credential_revision == 34 && out.security_revision == 35);
	CHECK(out.revocation_epoch == 36 && out.scope_id == 37);
	CHECK(refused(NULL, &binding, before, &mapping, ENTELEA_E_INVALID));
	CHECK(refused(&channel, NULL, before, &mapping, ENTELEA_E_INVALID));
	CHECK(entelea_identity_resolve(&channel, &binding, before, &mapping,
				       NULL) == ENTELEA_E_INVALID);

	/* 数字完全相同也不能替换连接。解绑和撤销均使原通道失效。 */
	CHECK(refused(&copy, &binding, before, &mapping, ENTELEA_E_PERM));
	binding.channel = NULL;
	CHECK(refused(&channel, &binding, before, &mapping, ENTELEA_E_STALE));
	binding.channel = &channel;
	binding.revoked = true;
	CHECK(refused(&channel, &binding, before, &mapping, ENTELEA_E_STALE));
	binding.revoked = false;

	CHECK(refused(&channel, &binding, boundary, &mapping, ENTELEA_E_STALE));
	CHECK(refused(&channel, &binding, before, NULL, ENTELEA_E_UNAVAILABLE));
	current.epoch++;
	CHECK(refused(&channel, &binding, before, &current, ENTELEA_E_STALE));
	current = mapping;
	current.clock_id++;
	CHECK(refused(&channel, &binding, before, &current, ENTELEA_E_INVALID));
	channel.authenticated.subject_id = 0;
	CHECK(refused(&channel, &binding, before, &mapping, ENTELEA_E_INVALID));
	return true;
}

static bool check_fields(void)
{
	const struct entelea_identity_channel channel = {
		.authenticated = observer_client,
		.expires = boundary,
		.timebase = mapping,
	};
	struct entelea_identity_binding binding = { .channel = &channel };
	struct entelea_principal *principal = &binding.principal;
	uint64_t *fields[] = {
		&principal->device_id, &principal->subject_id,
			&principal->instance_id, &principal->scope_id,
		&principal->generation, &principal->credential_revision,
			&principal->security_revision,
		&principal->revocation_epoch,
	};
	size_t i;

	/* 前四项替换身份或范围，后四项只改变已有身份的有效版本。 */
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		*principal = observer_client;
		*fields[i] ^= UINT64_C(1) << 32;
		CHECK(refused(&channel, &binding, before, &mapping,
			      i < 4 ? ENTELEA_E_PERM : ENTELEA_E_STALE));
		*fields[i] = 0;
		CHECK(refused(&channel, &binding, before, &mapping,
			      ENTELEA_E_INVALID));
	}
	return true;
}

int main(void)
{
	return check_channel() && check_fields() ? 0 : 1;
}
