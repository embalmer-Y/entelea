/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_COUNTER_H
#define ENTELEA_COUNTER_H

#include <entelea/result.h>

/**
 * entelea_counter_next() - 试算同一计数域内的下一个非零值
 * @current: 已经发布的最后一个值。尚未分配过时可传零。
 * @out: 调用方独占的候选值存储，只借用至返回。失败保持原值。
 *
 * 本函数不占号也不加锁。调用方须在自己的串行区内完成试算、取得
 * 资源和发布，避免两次申请拿到同一候选值。不能据此比较不同设备、
 * 不同代次的序号，也不能代替允许饱和的诊断计数。
 *
 * Return: 空输出为 ENTELEA_E_INVALID，耗尽为 ENTELEA_E_RANGE，
 * 其余返回 ENTELEA_OK。最大值本身可以分配，但不能再加一。
 */
static inline entelea_result_t
entelea_counter_next(uint64_t current, uint64_t *out)
{
	if (!out)
		return ENTELEA_E_INVALID;
	if (current == UINT64_MAX)
		return ENTELEA_E_RANGE;
	*out = current + 1;
	return ENTELEA_OK;
}

#endif /* ENTELEA_COUNTER_H */
