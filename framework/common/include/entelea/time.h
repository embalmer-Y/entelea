/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TIME_H
#define ENTELEA_TIME_H

#include <stdbool.h>
#include <stdint.h>

/**
 * struct entelea_instant - Entelea V1 逻辑时点
 * @clock_id: 时钟域标识，零表示未指定时钟域
 * @ticks: 该域内的刻度计数，允许从零开始
 *
 * 刻度单位和起点由可信装配确定。相同的刻度值在不同域中可能
 * 指向不同的时刻。跨边界传输须逐字段编码，不能复制结构体内存。
 */
typedef struct entelea_instant {
	uint32_t clock_id;
	uint64_t ticks;
} entelea_instant_t;

/**
 * entelea_instant_is_zero() - 检查时点的两个字段是否全零
 * @instant: 待检查的时点
 *
 * 只有字段合同明确允许时，全零才表示缺省，例如没有截止时间。
 * 未知的采样时间须单独标记，不能用全零代替。
 *
 * Return: 两个字段都为零时返回 true，否则返回 false。
 */
static inline bool entelea_instant_is_zero(entelea_instant_t instant)
{
	return instant.clock_id == 0 && instant.ticks == 0;
}

/**
 * entelea_instant_has_clock_id() - 检查时点是否携带时钟域标识
 * @instant: 待检查的时点
 *
 * 有标识的时点允许刻度为零。反过来，非零刻度缺少标识时，
 * 调用方必须拒绝该时点，不能自行补上本地时钟域。
 * 标识是否对应可信时钟域，仍须由装配方确认。
 *
 * Return: 时钟域标识非零时返回 true，否则返回 false。
 */
static inline bool entelea_instant_has_clock_id(entelea_instant_t instant)
{
	return instant.clock_id != 0;
}

/**
 * entelea_instant_same_clock_id() - 检查两个时点是否携带相同的时钟域标识
 * @a: 第一个时点
 * @b: 第二个时点
 *
 * 两个零标识无法证明时点同域。即使标识匹配，比较刻度前仍须
 * 确认时基可信，并排除时钟回退或重启导致的起点变化。
 *
 * Return: 两个标识相同且非零时返回 true，否则返回 false。
 */
static inline bool entelea_instant_same_clock_id(entelea_instant_t a,
						 entelea_instant_t b)
{
	return entelea_instant_has_clock_id(a) && a.clock_id == b.clock_id;
}

#endif /* ENTELEA_TIME_H */
