/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/time.h>

/*
 * 接口约束和返回码见 <entelea/time.h>。下列实现共用时点和时基
 * 的检查规则，调用方只需链接一份编译后的 Common 时间实现。
 */
entelea_result_t
entelea_clock_read(const entelea_clock_t *clock, entelea_instant_t *out)
{
	/* 零标识无效，回调漏写标识时不能沿用调用方上次的时钟域。 */
	entelea_instant_t sample = { 0 };
	entelea_result_t result;

	if (!clock || !out)
		return ENTELEA_E_INVALID;
	if (!clock->read)
		return ENTELEA_E_UNAVAILABLE;

	/* 来源可能先写数据再报告失败，只让它接触本次的临时时点。 */
	result = clock->read(clock->context, &sample);
	switch (result) {
	case ENTELEA_OK:
		if (!entelea_instant_has_clock_id(sample))
			return ENTELEA_E_STATE;
		*out = sample;
		return ENTELEA_OK;
	case ENTELEA_E_IO:
	case ENTELEA_E_UNAVAILABLE:
	case ENTELEA_E_STALE:
	case ENTELEA_E_RANGE:
		return result;
	default:
		/* 同步读取没有待完成状态，也不能透传其他领域的错误。 */
		return ENTELEA_E_STATE;
	}
}

entelea_result_t
entelea_instant_check_timebase(entelea_instant_t instant,
			       const struct entelea_timebase *saved,
			       const struct entelea_timebase *current)
{
	if (!saved || !current)
		return ENTELEA_E_UNAVAILABLE;

	/* 两份映射都必须属于该时点，彼此相同仍可能同时指错时钟域。 */
	if (!entelea_instant_has_clock_id(instant) ||
	    saved->clock_id != instant.clock_id ||
	    current->clock_id != instant.clock_id ||
	    !saved->ticks_per_second || !current->ticks_per_second ||
	    !saved->epoch || !current->epoch)
		return ENTELEA_E_INVALID;

	if (!saved->valid || !current->valid ||
	    saved->ticks_per_second != current->ticks_per_second ||
	    saved->epoch != current->epoch)
		return ENTELEA_E_STALE;

	return ENTELEA_OK;
}

entelea_result_t
entelea_clock_check_progress(entelea_instant_t previous,
			     const struct entelea_timebase *saved,
			     entelea_instant_t now,
			     const struct entelea_timebase *current)
{
	entelea_result_t result;

	/* 两个接口都先报告缺失映射，再检查所有参与读数的时钟域。 */
	if (!saved || !current)
		return ENTELEA_E_UNAVAILABLE;
	if (!entelea_instant_same_clock_id(previous, now))
		return ENTELEA_E_INVALID;

	result = entelea_instant_check_timebase(previous, saved, current);
	if (result != ENTELEA_OK)
		return result;

	/* 同一刻度内可连续采样。直接比较可避免无符号相减发生回绕。 */
	if (now.ticks < previous.ticks)
		return ENTELEA_E_STALE;
	return ENTELEA_OK;
}

entelea_result_t
entelea_instant_compare(entelea_instant_t left,
			const struct entelea_timebase *left_saved,
			entelea_instant_t right,
			const struct entelea_timebase *right_saved,
			const struct entelea_timebase *current, int *order)
{
	entelea_result_t left_result, right_result;

	if (!order)
		return ENTELEA_E_INVALID;

	/* 两份旧快照可能彼此相同，却都属于重启前的起点。 */
	left_result = entelea_instant_check_timebase(left, left_saved,
						     current);
	right_result = entelea_instant_check_timebase(right, right_saved,
						      current);

	/* 先核对两侧再按错误类别返回，避免交换参数改变错误码。 */
	if (left_result == ENTELEA_E_UNAVAILABLE ||
	    right_result == ENTELEA_E_UNAVAILABLE)
		return ENTELEA_E_UNAVAILABLE;
	if (left_result == ENTELEA_E_INVALID ||
	    right_result == ENTELEA_E_INVALID)
		return ENTELEA_E_INVALID;
	if (left_result != ENTELEA_OK || right_result != ENTELEA_OK)
		return ENTELEA_E_STALE;

	/* 直接比较无符号刻度，避免相减回绕或转成有符号数时丢失范围。 */
	if (left.ticks < right.ticks)
		*order = -1;
	else if (left.ticks > right.ticks)
		*order = 1;
	else
		*order = 0;

	return ENTELEA_OK;
}

entelea_result_t
entelea_instant_delta_ticks(entelea_instant_t start,
			    const struct entelea_timebase *start_saved,
			    entelea_instant_t end,
			    const struct entelea_timebase *end_saved,
			    const struct entelea_timebase *current,
			    uint64_t *out)
{
	entelea_result_t result;
	int order;

	if (!out)
		return ENTELEA_E_INVALID;

	result = entelea_instant_compare(start, start_saved, end, end_saved,
					 current, &order);
	if (result != ENTELEA_OK)
		return result;

	/* 先排除反向区间，否则相差一个刻度也可能回绕为最大等待值。 */
	if (order > 0)
		return ENTELEA_E_RANGE;

	*out = end.ticks - start.ticks;
	return ENTELEA_OK;
}

entelea_result_t
entelea_instant_delta_ns(entelea_instant_t start,
			 const struct entelea_timebase *start_saved,
			 entelea_instant_t end,
			 const struct entelea_timebase *end_saved,
			 const struct entelea_timebase *current, uint64_t *out)
{
	const uint64_t ns_per_second = UINT64_C(1000000000);
	uint64_t ticks, rate, ns, remainder;
	entelea_result_t result;
	unsigned int i, j;

	if (!out)
		return ENTELEA_E_INVALID;

	result = entelea_instant_delta_ticks(start, start_saved, end, end_saved,
					     current, &ticks);
	if (result != ENTELEA_OK)
		return result;

	/* 此时时基有效且频率非零。乘积可表示时，一次整数除法即可。 */
	rate = current->ticks_per_second;
	if (ticks <= UINT64_MAX / ns_per_second) {
		*out = ticks * ns_per_second / rate;
		return ENTELEA_OK;
	}

	/*
	 * 乘积超宽时，商仍可能合法。从整秒开始做十进制长除法，
	 * 每轮追加一位小数。取满九位即为整纳秒，丢弃剩余的小数。
	 */
	ns = ticks / rate;
	remainder = ticks % rate;
	for (i = 0; i < 9; i++) {
		uint64_t step = remainder;
		uint64_t gap = rate - step;
		unsigned int digit = 0;

		/*
		 * 求 (10 * step) 除以 rate 的商和余数，避免直接乘十。
		 * 已有一份 step，再累加九份。每次若达到 rate 就进一，
		 * 用减 gap 代替先加 step 再减 rate。否则和小于 rate，
		 * 可以直接相加。这样余数始终小于 rate，商最多为 9。
		 */
		for (j = 1; j < 10; j++) {
			if (remainder >= gap) {
				remainder -= gap;
				digit++;
			} else {
				remainder += step;
			}
		}

		/* 同时为十倍扩位和末位加法留出空间，失败不写出部分值。 */
		if (ns > (UINT64_MAX - digit) / 10)
			return ENTELEA_E_RANGE;
		ns = ns * 10 + digit;
	}

	*out = ns;
	return ENTELEA_OK;
}
