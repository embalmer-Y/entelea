/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_HOST_DIAGNOSTICS_H
#define ENTELEA_HOST_DIAGNOSTICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <entelea/result.h>
#include <entelea/task_id.h>
#include <entelea/time.h>

/* 最小宿主只保留八项普通事件。关键控制路径不向这里申请容量。 */
#define ENTELEA_HOST_EVENT_CAPACITY 8

enum entelea_host_event_kind {
	ENTELEA_HOST_QUEUED,	/* 成功复制输入并分配标识 */
	ENTELEA_HOST_HANDOFF,	/* 已交出或接手情况不明 */
	ENTELEA_HOST_EXECUTED,	/* 首次核实实际进入计算 */
	ENTELEA_HOST_RECLAIMED,	/* 调用方和执行端两项条件到齐，槽已空 */
};

/**
 * struct entelea_host_event - 一项可能因普通队列满载而丢失的观察记录
 * @id: 本宿主内的原任务标识。回收事件也保留归还前的代次与序号。
 * @kind: 记录产生的环节。不能从事件是否存在推断任务是否已执行。
 * @observed: 本步最近一次核时得到的域和刻度。它描述宿主的观察，
 *            不能证明执行端实际开始或结束的时刻。
 * @time_valid: 本步取得可信读数才为真。未采样或核时失败时为假，
 *              observed 全零。有效读数即使已达期限也可记录。
 * @result: 排队时为待定，交接时为回调状态，执行时为快照中的结果，
 *          回收时为调用方结论。迟到执行与调用方超时可同时成立。
 * @occupied: 事件发生后槽是否仍被占用。回收时为假。
 */
struct entelea_host_event {
	struct entelea_task_id id;
	enum entelea_host_event_kind kind;
	entelea_instant_t observed;
	bool time_valid;
	entelea_result_t result;
	bool occupied;
};

/**
 * struct entelea_host_diagnostic_record - 调用方持有的一轮宿主诊断计数
 * @handoffs: 已交出或接手不明的任务数。明确未交出、仅排队和重复
 *            查询不计。一次交接也不能证明已执行。
 * @executions: 执行端报告的实际执行次数。交接后可能尚未执行，
 *              也可能在超时前已经执行，不能从交接次数或结果推断。
 * @reclaims: 宿主回收任务槽的次数。只有结果已处理且执行端已释放
 *            才能回收，同一任务的重复通知不能重复计数。
 * @dropped: 未能保留的普通诊断条数。它只反映普通记录的丢失，
 *           不能作为执行失败或关键证据缺失的判断依据。
 * @overflow: 任一计数已无法再增加。该计数保持最大值，其他计数、
 *            停止和清理仍继续。置位后不得将统计视为精确总数。
 * @events: 普通事件的环形存储，满时保留旧项，丢弃新项。
 * @head: 最早未取出事件的数组下标，取出一项后循环推进。
 * @count: 尚未取出的事件条数，范围为零至队列容量，包含两端。
 * @bound: 为 true 表示某个宿主正独占此记录。它只用于串行检查，
 *         不提供线程间同步，也不表示任务槽是否被占用。
 *
 * 首次使用前用 { 0 } 初始化。解绑后计数和未读事件保留至下一次
 * 成功绑定。调用方需要跨轮比较时，应在复用前另存记录。
 */
struct entelea_host_diagnostic_record {
	uint64_t handoffs;
	uint64_t executions;
	uint64_t reclaims;
	uint64_t dropped;
	bool overflow;
	struct entelea_host_event events[ENTELEA_HOST_EVENT_CAPACITY];
	size_t head;
	size_t count;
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
 * 成功时清空计数、溢出标志和普通队列。失败时绑定、原记录和候选记录均不变。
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

/* 仅供宿主在确认一次状态变化后调用。先更新计数，再尝试保留事件。 */
void entelea_host_diagnostics_note(struct entelea_host_diagnostics *binding,
				   struct entelea_host_event event);

/**
 * entelea_host_diagnostics_pop() - 按产生顺序取走一项普通事件
 * @record: 调用方持有的记录。可在绑定期间或解绑后与宿主串行访问。
 * @out: 独立于记录的可写存储，成功时收到副本，失败保持原值。
 *
 * Return: 取出一项返回 ENTELEA_OK，空指针返回 ENTELEA_E_INVALID，
 * 队列为空返回 ENTELEA_E_UNAVAILABLE。读取不改变计数或任务状态。
 */
entelea_result_t
entelea_host_diagnostics_pop(struct entelea_host_diagnostic_record *record,
			     struct entelea_host_event *out);

#endif /* ENTELEA_HOST_DIAGNOSTICS_H */
