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

/* 从队首取走一部分，再从数组开头补写，检查回绕顺序和丢新策略。 */
static bool check_queue(void)
{
	struct entelea_host_diagnostics binding = { 0 };
	struct entelea_host_diagnostic_record record = { 0 };
	struct entelea_host_event event = {
		.kind = ENTELEA_HOST_QUEUED,
		.id = { 7, 1 },
		.occupied = true,
		.result = ENTELEA_PENDING,
	};
	struct entelea_host_event out = { .id = { 4, UINT64_MAX } };
	unsigned int i;

	if (entelea_host_diagnostics_bind(&binding, &record) != ENTELEA_OK)
		return false;
	if (entelea_host_diagnostics_pop(NULL, &out) != ENTELEA_E_INVALID ||
	    entelea_host_diagnostics_pop(&record, &out) !=
		    ENTELEA_E_UNAVAILABLE ||
	    out.id.sequence != UINT64_MAX || out.id.generation != 4)
		return false;

	event.kind = (enum entelea_host_event_kind)UINT8_MAX;
	entelea_host_diagnostics_note(&binding, event);
	if (record.count || !counts_zero(&record))
		return false;
	event.kind = ENTELEA_HOST_QUEUED;
	for (i = 1; i <= 8; i++) {
		event.id.sequence = i;
		entelea_host_diagnostics_note(&binding, event);
	}
	if (entelea_host_diagnostics_pop(&record, NULL) != ENTELEA_E_INVALID ||
	    record.count != 8 || record.dropped)
		return false;
	for (i = 1; i <= 3; i++) {
		if (entelea_host_diagnostics_pop(&record, &out) != ENTELEA_OK ||
		    out.id.sequence != i)
			return false;
	}
	for (i = 9; i <= 13; i++) {
		event.id.sequence = i;
		entelea_host_diagnostics_note(&binding, event);
	}
	if (entelea_host_diagnostics_unbind(&binding) != ENTELEA_OK ||
	    record.count != 8 || record.dropped != 2)
		return false;

	/* 解绑不清空。最后两项未能入队，剩下的八项仍按原顺序可取。 */
	for (i = 4; i <= 11; i++) {
		if (entelea_host_diagnostics_pop(&record, &out) != ENTELEA_OK ||
		    out.id.sequence != i || out.id.generation != 7)
			return false;
	}
	return !record.count && !record.handoffs && !record.executions &&
	       !record.reclaims && record.dropped == 2 &&
	       entelea_host_diagnostics_pop(&record, &out) ==
		       ENTELEA_E_UNAVAILABLE && out.id.sequence == 11;
}

/* 每种计数各自到达上限。丢失项本身不产生诊断，避免满队列递归。 */
static bool check_limits(void)
{
	struct entelea_host_diagnostics binding = { 0 };
	struct entelea_host_diagnostic_record record = { 0 };
	struct entelea_host_event event = { .id = { 1, 1 } };
	const enum entelea_host_event_kind kinds[] = {
		ENTELEA_HOST_HANDOFF, ENTELEA_HOST_EXECUTED,
		ENTELEA_HOST_RECLAIMED, ENTELEA_HOST_QUEUED,
	};
	uint64_t *counters[] = {
		&record.handoffs, &record.executions,
		&record.reclaims, &record.dropped,
	};
	size_t i, j;

	for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
		if (entelea_host_diagnostics_bind(&binding, &record) !=
			    ENTELEA_OK ||
		    record.overflow || record.count || !counts_zero(&record))
			return false;
		event.kind = kinds[i];
		if (event.kind == ENTELEA_HOST_QUEUED) {
			for (j = 0; j < ENTELEA_HOST_EVENT_CAPACITY; j++)
				entelea_host_diagnostics_note(&binding, event);
		}
		*counters[i] = UINT64_MAX - 1;
		entelea_host_diagnostics_note(&binding, event);
		if (*counters[i] != UINT64_MAX || record.overflow)
			return false;
		entelea_host_diagnostics_note(&binding, event);
		if (*counters[i] != UINT64_MAX || !record.overflow)
			return false;

		/* 一项饱和不能冻结其余统计。丢失数饱和时队列仍是满的。 */
		if (event.kind == ENTELEA_HOST_RECLAIMED) {
			event.kind = ENTELEA_HOST_HANDOFF;
			entelea_host_diagnostics_note(&binding, event);
			if (record.handoffs != 1)
				return false;
		} else {
			event.kind = ENTELEA_HOST_RECLAIMED;
			entelea_host_diagnostics_note(&binding, event);
			if (record.reclaims != 1)
				return false;
		}
		if (entelea_host_diagnostics_unbind(&binding) != ENTELEA_OK ||
		    *counters[i] != UINT64_MAX || !record.overflow)
			return false;
	}
	if (entelea_host_diagnostics_bind(&binding, &record) != ENTELEA_OK)
		return false;
	return !record.count && !record.overflow && counts_zero(&record) &&
	       entelea_host_diagnostics_unbind(&binding) == ENTELEA_OK;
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
	if (!check_queue() || !check_limits()) {
		fprintf(stderr, "host diagnostic queue or counter limits\n");
		return 1;
	}
	return 0;
}
