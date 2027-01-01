/* SPDX-License-Identifier: Apache-2.0 */
#include "task_slot.h"
#include "host_clock.h"
#include "host_diagnostics.h"

#include <test_clock.h>

#include <stdio.h>

/* 固定的是两个数组的字节容量，结构体总大小还受枚举和对齐影响。 */
static const struct entelea_task_slot unprepared = { 0 };
static const struct entelea_task_slot empty = {
	.state = ENTELEA_TASK_SLOT_EMPTY,
};

_Static_assert(ENTELEA_TASK_SLOT_UNPREPARED == 0, "zero must mean unprepared");
_Static_assert(sizeof(empty.input) == 2, "expected two input bytes");
_Static_assert(sizeof(empty.output) == 1, "expected one output byte");

/* 直接构造槽内数据，模拟已保存的输入和结果，不引入提交或执行接口。 */
static struct entelea_task_slot marked_slot(enum entelea_task_slot_state state)
{
	return (struct entelea_task_slot){
		.state = state,
		.input = { 0x03, 0x09 },
		.output = { 0xa5 },
	};
}

static bool same_slot(const struct entelea_task_slot *left,
		      const struct entelea_task_slot *right)
{
	return left->state == right->state &&
	       left->input[0] == right->input[0] &&
	       left->input[1] == right->input[1] &&
	       left->output[0] == right->output[0];
}

static bool check_lifetime(void)
{
	struct entelea_task_slot slot = { 0 };
	struct entelea_task_slot before;

	if (entelea_task_slot_init(NULL) != ENTELEA_E_INVALID ||
	    entelea_task_slot_deinit(NULL) != ENTELEA_E_INVALID)
		return false;
	if (entelea_task_slot_deinit(&slot) != ENTELEA_OK ||
	    !same_slot(&slot, &unprepared))
		return false;

	/* 故意填入非零字节，防止只改变状态而未清理存储。 */
	slot = marked_slot(ENTELEA_TASK_SLOT_UNPREPARED);
	if (entelea_task_slot_init(&slot) != ENTELEA_OK ||
	    !same_slot(&slot, &empty))
		return false;

	/* 重复初始化必须保留空槽中的旧字节，正常清理则应清除它们。 */
	slot = marked_slot(ENTELEA_TASK_SLOT_EMPTY);
	before = slot;
	if (entelea_task_slot_init(&slot) != ENTELEA_E_STATE ||
	    !same_slot(&slot, &before))
		return false;
	if (entelea_task_slot_deinit(&slot) != ENTELEA_OK ||
	    !same_slot(&slot, &unprepared))
		return false;

	/* 清理可以重试，随后同一对象可以再次启动。 */
	if (entelea_task_slot_deinit(&slot) != ENTELEA_OK ||
	    !same_slot(&slot, &unprepared))
		return false;
	if (entelea_task_slot_init(&slot) != ENTELEA_OK ||
	    !same_slot(&slot, &empty))
		return false;
	return entelea_task_slot_deinit(&slot) == ENTELEA_OK &&
	       same_slot(&slot, &unprepared);
}

static bool check_protection(enum entelea_task_slot_state state,
			     entelea_result_t expected)
{
	const struct entelea_task_slot before = marked_slot(state);
	struct entelea_task_slot slot = before;

	/* 初始化和清理都不能绕过任务回收条件或擅自修复未知状态。 */
	if (entelea_task_slot_init(&slot) != expected ||
	    !same_slot(&slot, &before))
		return false;
	return entelea_task_slot_deinit(&slot) == expected &&
	       same_slot(&slot, &before);
}

/* 由测试驱动编排已实现的三步，分别在准备槽时和接入执行端前中断。 */
static bool check_startup_cleanup(bool busy)
{
	struct entelea_test_clock clock = { { 7, 10 }, 1, false };
	const entelea_clock_t source = { &clock, entelea_test_clock_read };
	const struct entelea_timebase current = { 7, 1000, 1, true };
	struct entelea_host_clock timer = { 0 };
	struct entelea_host_diagnostic_record record = { 0 };
	struct entelea_host_diagnostics diagnostics = { 0 };
	struct entelea_task_slot slot = { 0 };
	struct entelea_task_slot before;
	entelea_result_t result;

	if (busy)
		slot = marked_slot(ENTELEA_TASK_SLOT_OCCUPIED);
	before = slot;
	if (entelea_host_clock_bind(&timer, &source, &current) != ENTELEA_OK)
		return false;
	result = entelea_host_diagnostics_bind(&diagnostics, &record);
	if (result != ENTELEA_OK)
		return false;

	result = entelea_task_slot_init(&slot);
	if (busy) {
		/* 本轮未取得槽，只能清理已绑定的诊断和时钟。 */
		if (result != ENTELEA_E_BUSY || !same_slot(&slot, &before))
			return false;
	} else {
		/* 在执行端接入前中断，必须先清理已准备好的空槽。 */
		if (result != ENTELEA_OK || !same_slot(&slot, &empty))
			return false;
		if (entelea_task_slot_deinit(&slot) != ENTELEA_OK)
			return false;
	}

	/* 空槽清理不计作任务回收。归还诊断时，时钟仍应有效。 */
	if (!same_slot(&slot, &before) || diagnostics.record != &record ||
	    !record.bound || record.reclaims || timer.source.context != &clock)
		return false;
	result = entelea_host_diagnostics_unbind(&diagnostics);
	if (result != ENTELEA_OK || diagnostics.record || record.bound ||
	    timer.source.read != source.read)
		return false;
	return entelea_host_clock_unbind(&timer) == ENTELEA_OK &&
	       !timer.source.read && !timer.source.context &&
	       !record.reclaims && same_slot(&slot, &before);
}

int main(void)
{
	unsigned int value;

	if (!check_lifetime()) {
		fprintf(stderr, "task slot initialization and cleanup\n");
		return 1;
	}
	if (!check_protection(ENTELEA_TASK_SLOT_OCCUPIED, ENTELEA_E_BUSY)) {
		fprintf(stderr, "occupied task slot\n");
		return 1;
	}
	/* 两种枚举宽度均核对 0 到 255，不假定内部枚举只占一字节。 */
	for (value = 0; value <= UINT8_MAX; value++) {
		enum entelea_task_slot_state state;

		state = (enum entelea_task_slot_state)value;
		if (state == ENTELEA_TASK_SLOT_UNPREPARED ||
		    state == ENTELEA_TASK_SLOT_EMPTY ||
		    state == ENTELEA_TASK_SLOT_OCCUPIED)
			continue;
		if (!check_protection(state, ENTELEA_E_STATE)) {
			fprintf(stderr, "unknown task slot state %u\n", value);
			return 1;
		}
	}
	if (!check_startup_cleanup(true) || !check_startup_cleanup(false)) {
		fprintf(stderr, "task slot startup cleanup\n");
		return 1;
	}
	return 0;
}
