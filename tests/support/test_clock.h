/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_CLOCK_H
#define ENTELEA_TEST_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

#include <entelea/time.h>

/**
 * struct entelea_test_clock - 仅由测试驱动控制的时钟来源
 * @now: 当前读数。clock_id 必须非零，ticks 是该域内的绝对刻度。
 *       驱动直接设置 ticks，调小它可以模拟同一起点下的时钟回退。
 * @epoch: 测试驱动记录的起点代次，从非零值开始。重启后即使域和
 *         刻度都与旧读数相同，驱动仍能分辨两次读数属于不同起点。
 * @fail_read: 为 true 时持续模拟读取失败，直到驱动关闭故障或重启。
 *
 * 每个实例由测试驱动持有，作为 entelea_clock_t 的 context 借出。
 * 驱动只在两次读取之间修改状态，最后一次读取返回后才能释放实例。
 * 被测组件只借用读取接口，公共时点不携带测试用的代次和故障开关。
 */
struct entelea_test_clock {
	entelea_instant_t now;
	uint64_t epoch;
	bool fail_read;
};

/**
 * entelea_test_clock_read() - 供 entelea_clock_read() 调用的同步回调
 * @context: 本次借用的测试时钟实例
 * @out: Common 提供的临时时点，与来源状态独立，仅本次调用有效
 *
 * 读取不推进刻度，也不消耗故障。多一次查询不会改变测试的时间线。
 *
 * Return: 成功返回 ENTELEA_OK。缺少来源、时钟域或代次返回
 * ENTELEA_E_UNAVAILABLE，已注入的读取故障返回 ENTELEA_E_IO。
 * 直接调用时空输出返回 ENTELEA_E_INVALID。失败不写输出。
 */
static inline entelea_result_t
entelea_test_clock_read(void *context, entelea_instant_t *out)
{
	const struct entelea_test_clock *clock = context;

	if (!out)
		return ENTELEA_E_INVALID;
	if (!clock || !clock->epoch ||
	    !entelea_instant_has_clock_id(clock->now))
		return ENTELEA_E_UNAVAILABLE;
	if (clock->fail_read)
		return ENTELEA_E_IO;

	*out = clock->now;
	return ENTELEA_OK;
}

/**
 * entelea_test_clock_restart() - 在原时钟域内模拟更换起点
 * @clock: 测试驱动独占的时钟，已有的读取接口仍指向这个实例
 *
 * Return: 成功返回 ENTELEA_OK，代次加一、刻度归零、清除读取故障。
 * 空实例、零时钟域或零代次返回 ENTELEA_E_INVALID，代次耗尽返回
 * ENTELEA_E_RANGE。失败保留全部字段。
 */
static inline entelea_result_t
entelea_test_clock_restart(struct entelea_test_clock *clock)
{
	if (!clock || !clock->epoch ||
	    !entelea_instant_has_clock_id(clock->now))
		return ENTELEA_E_INVALID;

	/* 先检查能否分配新代次，避免回绕到零或只重置一部分状态。 */
	if (clock->epoch == UINT64_MAX)
		return ENTELEA_E_RANGE;

	clock->epoch++;
	clock->now.ticks = 0;
	clock->fail_read = false;
	return ENTELEA_OK;
}

#endif /* ENTELEA_TEST_CLOCK_H */
