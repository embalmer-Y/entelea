/* SPDX-License-Identifier: Apache-2.0 */
#include "task_slot.h"

entelea_result_t entelea_task_slot_init(struct entelea_task_slot *slot)
{
	if (!slot)
		return ENTELEA_E_INVALID;

	/* 仅允许从未准备状态启动，防止重复初始化覆盖已有任务。 */
	if (slot->state == ENTELEA_TASK_SLOT_OCCUPIED)
		return ENTELEA_E_BUSY;
	if (slot->state != ENTELEA_TASK_SLOT_UNPREPARED)
		return ENTELEA_E_STATE;

	/* 指定状态后，其余成员按 C 的初始化规则全部置零。 */
	*slot = (struct entelea_task_slot){ .state = ENTELEA_TASK_SLOT_EMPTY };
	return ENTELEA_OK;
}

entelea_result_t entelea_task_slot_deinit(struct entelea_task_slot *slot)
{
	if (!slot)
		return ENTELEA_E_INVALID;
	if (slot->state == ENTELEA_TASK_SLOT_UNPREPARED)
		return ENTELEA_OK;

	/* 关闭请求不能代替回收证据。状态不明时也要保留槽内数据。 */
	if (slot->state == ENTELEA_TASK_SLOT_OCCUPIED)
		return ENTELEA_E_BUSY;
	if (slot->state != ENTELEA_TASK_SLOT_EMPTY)
		return ENTELEA_E_STATE;

	*slot = (struct entelea_task_slot){ 0 };
	return ENTELEA_OK;
}
