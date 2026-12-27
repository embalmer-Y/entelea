/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_HOST_DIAGNOSTICS_H
#define ENTELEA_HOST_DIAGNOSTICS_H

#include <stdbool.h>
#include <stdint.h>

#include <entelea/result.h>

/**
 * struct entelea_host_diagnostic_record - 调用方持有的一轮宿主诊断计数
 * @handoffs: 宿主向执行端交接任务的次数。提交后仍在排队的任务
 *            尚未交接，查询同一笔交接的进展也不增加次数。
 * @executions: 执行端报告的实际执行次数。交接后可能尚未执行，
 *              也可能在超时前已经执行，不能从交接次数或结果推断。
 * @reclaims: 宿主回收任务槽的次数。只有结果已处理且执行端已释放
 *            才能回收，同一任务的重复通知不能重复计数。
 * @dropped: 未能保留的普通诊断条数。它只反映普通记录的丢失，
 *           不能作为执行失败或关键证据缺失的判断依据。
 * @bound: 为 true 表示某个宿主正独占此记录。它只用于串行检查，
 *         不提供线程间同步，也不表示任务槽是否被占用。
 *
 * 首次使用前用 { 0 } 初始化。解绑后计数保留至下一次成功绑定，
 * 调用方需要跨轮比较时，应在复用前另存这四个计数。
 */
struct entelea_host_diagnostic_record {
	uint64_t handoffs;
	uint64_t executions;
	uint64_t reclaims;
	uint64_t dropped;
	bool bound;
};

/**
 * struct entelea_host_diagnostics - 宿主内部的诊断绑定
 * @record: 本轮借用的记录，NULL 表示当前未绑定。宿主不释放它。
 *
 * 首次使用前用 { 0 } 初始化。绑定和记录由不同对象存放，所有
 * 访问串行进行。绑定期间不得复制、移动或手工清空任一对象。
 */
struct entelea_host_diagnostics {
	struct entelea_host_diagnostic_record *record;
};

/**
 * entelea_host_diagnostics_bind() - 独占一份诊断记录并开始本轮计数
 * @binding: 宿主持有的绑定对象，已有绑定须先解除。
 * @record: 调用方提供的记录，须保持可写且地址稳定直至解绑。
 *
 * 成功时将四项计数清零。失败时绑定、原记录和候选记录均不变。
 *
 * Return: 任一指针为空返回 ENTELEA_E_INVALID。宿主已有绑定返回
 * ENTELEA_E_STATE。记录已被其他宿主占用返回 ENTELEA_E_BUSY。
 * 成功返回 ENTELEA_OK。
 */
entelea_result_t
entelea_host_diagnostics_bind(struct entelea_host_diagnostics *binding,
			      struct entelea_host_diagnostic_record *record);

/**
 * entelea_host_diagnostics_unbind() - 归还诊断记录，保留本轮计数
 * @binding: 已停止使用诊断记录的宿主绑定，允许尚未绑定或已解绑。
 *
 * Return: 空指针返回 ENTELEA_E_INVALID，其余情况返回 ENTELEA_OK。
 */
entelea_result_t
entelea_host_diagnostics_unbind(struct entelea_host_diagnostics *binding);

#endif /* ENTELEA_HOST_DIAGNOSTICS_H */
