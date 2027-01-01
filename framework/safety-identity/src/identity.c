/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/identity.h>

static bool principal_valid(const struct entelea_principal *principal)
{
	return principal->device_id && principal->subject_id &&
	       principal->instance_id &&
	       principal->generation && principal->credential_revision &&
	       principal->security_revision && principal->revocation_epoch &&
	       principal->scope_id;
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

	/*
	 * 设备、主体、实例或范围不一致表示当前通道不属于该授权对象。
	 * 对象相同但代际或凭据已变化，则返回过期，要求重新取得绑定。
	 */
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

	/*
	 * 有效区间不包含过期刻度。必须按通道签发时的时基解释它，
	 * 避免重启后较小的本地读数延长凭据寿命。
	 */
	result = entelea_instant_compare(now, current, channel->expires,
					 &channel->timebase, current, &order);
	if (result != ENTELEA_OK)
		return result;
	if (order >= 0)
		return ENTELEA_E_STALE;

	*out = *active;
	return ENTELEA_OK;
}
