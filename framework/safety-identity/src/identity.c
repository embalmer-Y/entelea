/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/identity.h>

static bool principal_valid(const struct entelea_principal *p)
{
	return p->device_id && p->subject_id && p->instance_id &&
	       p->generation && p->credential_revision &&
	       p->security_revision && p->revocation_epoch && p->scope_id;
}

entelea_result_t
entelea_identity_resolve(const struct entelea_identity_channel *channel,
			 const struct entelea_identity_binding *binding,
			 entelea_instant_t now,
			 const struct entelea_timebase *current,
			 struct entelea_principal *out)
{
	const struct entelea_principal *saved, *active;
	entelea_result_t result;
	int order;

	if (!channel || !binding || !out)
		return ENTELEA_E_INVALID;
	if (!binding->channel || binding->revoked)
		return ENTELEA_E_STALE;

	/* 即使另一条通道逐字段复制了身份，也不接受它替换原连接。 */
	if (binding->channel != channel)
		return ENTELEA_E_PERM;
	saved = &channel->authenticated;
	active = &binding->principal;
	if (!principal_valid(saved) || !principal_valid(active))
		return ENTELEA_E_INVALID;

	if (saved->device_id != active->device_id ||
	    saved->subject_id != active->subject_id ||
	    saved->instance_id != active->instance_id ||
	    saved->scope_id != active->scope_id)
		return ENTELEA_E_PERM;
	if (saved->generation != active->generation ||
	    saved->credential_revision != active->credential_revision ||
	    saved->security_revision != active->security_revision ||
	    saved->revocation_epoch != active->revocation_epoch)
		return ENTELEA_E_STALE;

	result = entelea_instant_compare(now, current, channel->expires,
					 &channel->timebase, current, &order);
	if (result != ENTELEA_OK)
		return result;
	if (order >= 0)
		return ENTELEA_E_STALE;

	*out = *active;
	return ENTELEA_OK;
}
