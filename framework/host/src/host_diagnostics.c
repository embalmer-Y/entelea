/* SPDX-License-Identifier: Apache-2.0 */
#include "host_diagnostics.h"

#include <stddef.h>

entelea_result_t
entelea_host_diagnostics_bind(struct entelea_host_diagnostics *binding,
			      struct entelea_host_diagnostic_record *record)
{
	if (!binding || !record)
		return ENTELEA_E_INVALID;

	/* 同一宿主再次绑定原记录时，优先报告它已有绑定。 */
	if (binding->record)
		return ENTELEA_E_STATE;
	if (record->bound)
		return ENTELEA_E_BUSY;

	/* 所有检查通过后才开始新一轮。未列出的计数字段均初始化为零。 */
	*record = (struct entelea_host_diagnostic_record){ .bound = true };
	binding->record = record;
	return ENTELEA_OK;
}

entelea_result_t
entelea_host_diagnostics_unbind(struct entelea_host_diagnostics *binding)
{
	if (!binding)
		return ENTELEA_E_INVALID;
	if (!binding->record)
		return ENTELEA_OK;

	/* 留下计数供调用方核对。断开引用后，重复解绑不会影响新借用者。 */
	binding->record->bound = false;
	binding->record = NULL;
	return ENTELEA_OK;
}
