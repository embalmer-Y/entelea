/* SPDX-License-Identifier: Apache-2.0 */
#include "host_clock.h"
#include "host_diagnostics.h"

#include <test_clock.h>

#include <stdio.h>

/* 直接放入可区分的高位值，检查归还时是否清零、截断或混淆字段。 */
static void set_counts(struct entelea_host_diagnostic_record *record)
{
	record->handoffs = UINT64_MAX;
	record->executions = UINT64_MAX - 1;
	record->reclaims = UINT64_C(1) << 32;
	record->dropped = UINT64_C(1) << 63;
}

static bool
counts_preserved(const struct entelea_host_diagnostic_record *record)
{
	return record->handoffs == UINT64_MAX &&
	       record->executions == UINT64_MAX - 1 &&
	       record->reclaims == (UINT64_C(1) << 32) &&
	       record->dropped == (UINT64_C(1) << 63);
}

static bool counts_zero(const struct entelea_host_diagnostic_record *record)
{
	return !record->handoffs && !record->executions &&
	       !record->reclaims && !record->dropped;
}

static bool check_arguments(void)
{
	struct entelea_host_diagnostics binding = { 0 };
	struct entelea_host_diagnostic_record record = { 0 };
	entelea_result_t result;

	/* 参数错误不能提前占用记录或抹掉上轮计数。 */
	set_counts(&record);
	result = entelea_host_diagnostics_bind(NULL, &record);
	if (result != ENTELEA_E_INVALID || record.bound ||
	    !counts_preserved(&record))
		return false;
	result = entelea_host_diagnostics_bind(&binding, NULL);
	if (result != ENTELEA_E_INVALID || binding.record)
		return false;
	if (entelea_host_diagnostics_unbind(NULL) != ENTELEA_E_INVALID)
		return false;
	return entelea_host_diagnostics_unbind(&binding) == ENTELEA_OK &&
	       !binding.record;
}

static bool check_exclusive_use(void)
{
	struct entelea_host_diagnostics first = { 0 }, second = { 0 };
	struct entelea_host_diagnostic_record record = { 0 }, other = { 0 };
	entelea_result_t result;

	result = entelea_host_diagnostics_bind(&first, &record);
	if (result != ENTELEA_OK || first.record != &record || !record.bound ||
	    !counts_zero(&record))
		return false;
	set_counts(first.record);

	/* 同一记录已被借用。区分本宿主误操作和另一宿主争用。 */
	result = entelea_host_diagnostics_bind(&first, NULL);
	if (result != ENTELEA_E_INVALID || first.record != &record ||
	    !record.bound || !counts_preserved(&record))
		return false;
	result = entelea_host_diagnostics_bind(&first, &record);
	if (result != ENTELEA_E_STATE || first.record != &record ||
	    !record.bound || !counts_preserved(&record))
		return false;
	result = entelea_host_diagnostics_bind(&second, &record);
	if (result != ENTELEA_E_BUSY || second.record || !record.bound ||
	    !counts_preserved(&record))
		return false;

	/* 尝试换到一份空闲记录也须先解绑，两份记录都要保持原值。 */
	set_counts(&other);
	result = entelea_host_diagnostics_bind(&first, &other);
	if (result != ENTELEA_E_STATE || first.record != &record ||
	    !record.bound || !counts_preserved(&record) ||
	    other.bound || !counts_preserved(&other))
		return false;

	/* 解绑后可以核对旧计数，下一次成功绑定才开始新一轮。 */
	result = entelea_host_diagnostics_unbind(&first);
	if (result != ENTELEA_OK || first.record || record.bound ||
	    !counts_preserved(&record))
		return false;
	result = entelea_host_diagnostics_bind(&second, &record);
	if (result != ENTELEA_OK || second.record != &record || !record.bound ||
	    !counts_zero(&record))
		return false;

	/* 原宿主再次清理时，必须保留新宿主的占用和新一轮计数。 */
	second.record->executions = 3;
	result = entelea_host_diagnostics_unbind(&first);
	if (result != ENTELEA_OK || first.record || !record.bound ||
	    second.record != &record || record.executions != 3)
		return false;
	return entelea_host_diagnostics_unbind(&second) == ENTELEA_OK &&
	       !second.record && !record.bound && record.executions == 3;
}

/* 测试驱动只编排已实现的两步，逐步核对启动中断时的清理边界。 */
static bool check_startup_cleanup(void)
{
	struct entelea_test_clock clock = { { 7, 10 }, 1, false };
	const entelea_clock_t source = { &clock, entelea_test_clock_read };
	const struct entelea_timebase current = { 7, 1000, 1, true };
	struct entelea_host_clock timer = { 0 };
	struct entelea_host_diagnostics owner = { 0 }, binding = { 0 };
	struct entelea_host_diagnostic_record record = { 0 };
	entelea_result_t result;

	/* 诊断准备失败，本次启动只取得时钟。不能替另一宿主解绑。 */
	result = entelea_host_diagnostics_bind(&owner, &record);
	if (result != ENTELEA_OK)
		return false;
	set_counts(&record);
	if (entelea_host_clock_bind(&timer, &source, &current) != ENTELEA_OK)
		return false;
	result = entelea_host_diagnostics_bind(&binding, &record);
	if (result != ENTELEA_E_BUSY || binding.record)
		return false;
	if (entelea_host_clock_unbind(&timer) != ENTELEA_OK ||
	    timer.source.read || owner.record != &record ||
	    !record.bound || !counts_preserved(&record))
		return false;

	/* 原宿主归还后重试。两步都成功，此后中断须先还诊断再还时钟。 */
	if (entelea_host_diagnostics_unbind(&owner) != ENTELEA_OK ||
	    entelea_host_clock_bind(&timer, &source, &current) != ENTELEA_OK)
		return false;
	result = entelea_host_diagnostics_bind(&binding, &record);
	if (result != ENTELEA_OK || !counts_zero(&record))
		return false;
	result = entelea_host_diagnostics_unbind(&binding);
	if (result != ENTELEA_OK || binding.record || record.bound ||
	    timer.source.context != &clock || timer.source.read != source.read)
		return false;
	return entelea_host_clock_unbind(&timer) == ENTELEA_OK &&
	       !timer.source.read && !timer.source.context;
}

int main(void)
{
	if (!check_arguments()) {
		fprintf(stderr, "host diagnostics arguments\n");
		return 1;
	}
	if (!check_exclusive_use()) {
		fprintf(stderr, "host diagnostics exclusive use and reuse\n");
		return 1;
	}
	if (!check_startup_cleanup()) {
		fprintf(stderr, "host diagnostics startup cleanup\n");
		return 1;
	}
	return 0;
}
