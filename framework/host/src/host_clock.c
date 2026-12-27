/* SPDX-License-Identifier: Apache-2.0 */
#include "host_clock.h"

entelea_result_t
entelea_host_clock_bind(struct entelea_host_clock *binding,
			const entelea_clock_t *source,
			const struct entelea_timebase *current)
{
	struct entelea_host_clock next;
	entelea_result_t result;

	if (!binding || !source)
		return ENTELEA_E_INVALID;

	/* 不能覆盖仍在使用的上下文，也不能为重复绑定读取新来源。 */
	if (binding->source.read)
		return ENTELEA_E_STATE;
	if (!current)
		return ENTELEA_E_UNAVAILABLE;

	/* 先留存采样前的映射，读完才能发现期间发生的换代或变频。 */
	next.source = *source;
	next.timebase = *current;
	result = entelea_clock_read(&next.source, &next.sample);
	if (result != ENTELEA_OK)
		return result;

	result = entelea_instant_check_timebase(next.sample, &next.timebase,
						current);
	if (result != ENTELEA_OK)
		return result;

	/* 只有完整样本才能成为后续读数的比较起点。 */
	*binding = next;
	return ENTELEA_OK;
}

entelea_result_t
entelea_host_clock_unbind(struct entelea_host_clock *binding)
{
	if (!binding)
		return ENTELEA_E_INVALID;

	/* 只清除宿主自己的副本。重复清理不需要访问原来的来源。 */
	*binding = (struct entelea_host_clock){ 0 };
	return ENTELEA_OK;
}
