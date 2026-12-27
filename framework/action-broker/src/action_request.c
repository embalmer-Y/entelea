/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_request.h>

entelea_result_t
entelea_action_deadline_check(entelea_instant_t deadline,
			      const struct entelea_timebase *deadline_saved,
			      entelea_instant_t now,
			      const struct entelea_timebase *now_saved,
			      const struct entelea_timebase *current)
{
	entelea_result_t result;
	int order;

	/* 先区分非法表示和明确缺省，只有全零才免去本项的时基检查。 */
	if (!entelea_action_deadline_is_valid(deadline))
		return ENTELEA_E_INVALID;
	if (entelea_instant_is_zero(deadline))
		return ENTELEA_OK;

	/* 直接比较时点。剩余不足一纳秒时，换算后的零会掩盖正差。 */
	result = entelea_instant_compare(now, now_saved, deadline,
					 deadline_saved, current, &order);
	if (result != ENTELEA_OK)
		return result;

	/* 截止刻度是第一个不允许新交接的刻度，相等也已耗尽时限。 */
	return order < 0 ? ENTELEA_OK : ENTELEA_E_TIMEOUT;
}
