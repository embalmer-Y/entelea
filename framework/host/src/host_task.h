/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_HOST_TASK_H
#define ENTELEA_HOST_TASK_H

#include <entelea/task_buffer.h>
#include <entelea/time.h>

struct entelea_host;

/**
 * struct entelea_task_id - 同一宿主实例中一项任务的完整标识
 * @generation: 宿主成功启动的代次，从 1 开始，跨重启区分旧通知。
 * @sequence: 本轮成功入队的序号，从 1 开始，区分同一槽的不同使用者。
 *
 * 两个数都要相同才能处理通知。不同宿主的同号任务彼此独立。
 * 这个标识不能替代动作请求号，也不提供任何授权。
 */
struct entelea_task_id {
	uint64_t generation;
	uint64_t sequence;
};

/**
 * struct entelea_task_report - 执行端按原交接提供的一份完整快照
 * @id: 报告实际所属的任务。不能用本次查询的标识覆盖迟到通知的原号。
 * @result: 仍在等待时为 ENTELEA_PENDING，成功为 ENTELEA_OK，
 *          失败为已定义的负值。终态确定后，后续快照须重复同一终态。
 * @value: 仅成功时有效的一个结果字节。零也是合法结果。
 * @released: 已确认退出、清理完毕且不再访问输入时才为真。此时快照
 *            必须包含最终结果。结果可以先于释放到达。
 */
struct entelea_task_report {
	struct entelea_task_id id;
	entelea_result_t result;
	uint8_t value;
	bool released;
};

/**
 * struct entelea_task_ops - 与已接入的执行端共用上下文的任务回调
 * @handoff: 只交接一次。按值接收标识及只读输入视图，底层字节可用
 *           至执行端确认释放。只有 ENTELEA_E_NOT_SENT 能证明没有
 *           接手且不会再访问输入。其余情况都要按原标识继续查询。
 * @poll: 查询原交接，不再次提交。仅 ENTELEA_OK 时写入完整快照。
 *        调用失败时忽略快照，不能从查询错误推断任务已释放。
 *
 * 两者均为串行、非阻塞调用，禁止重入宿主。回调只返回 ENTELEA_OK
 * 或已定义的负值。任务待处理用快照中的 result 表达。不得保留报告
 * 输出地址。执行端须能在交接应答丢失后按原标识查询。
 */
struct entelea_task_ops {
	entelea_result_t (*handoff)(void *context, struct entelea_task_id id,
				    struct entelea_task_input input);
	entelea_result_t (*poll)(void *context, struct entelea_task_id id,
				 struct entelea_task_report *out);
};

/* 只有占用中的槽才有以下两组状态。由宿主串行修改。 */
enum entelea_task_phase {
	ENTELEA_TASK_QUEUED,	/* 尚未尝试交接 */
	ENTELEA_TASK_TRACKING,	/* 已尝试交接，接手情况可能仍不明确 */
	ENTELEA_TASK_RELEASED,	/* 已释放，或可证明未交出且不会再交出 */
};

enum entelea_task_delivery {
	ENTELEA_TASK_UNREAD,	/* 尚未成功取走最终结果 */
	ENTELEA_TASK_READ,	/* 已取走，仍可重取，等待明确确认 */
	ENTELEA_TASK_ACKED,	/* 调用方已确认消费 */
	ENTELEA_TASK_ABANDONED,	/* 已放弃读取，执行仍须继续推进 */
};

/**
 * struct entelea_host_task - 宿主为当前占槽任务保存的控制信息
 * @deadline: 调用方指定的截止时点，全零表示未指定。
 * @deadline_saved: 可信装配为该截止时点提供的原始时基，按值保存。
 *                  未指定期限时不用。交接时不能用新时基解释旧期限。
 * @phase: 输入副本是否还可能被执行端使用。
 * @delivery: 调用方对结果的处理进度，与输入的释放进度相互独立。
 * @result: 宿主保存的任务结果。入队时为 ENTELEA_PENDING，确定后
 *          不得被另一份快照改写。成功字节另存于槽的 output 数组。
 */
struct entelea_host_task {
	entelea_instant_t deadline;
	struct entelea_timebase deadline_saved;
	enum entelea_task_phase phase;
	enum entelea_task_delivery delivery;
	entelea_result_t result;
};

/**
 * entelea_host_submit() - 复制两个输入字节并排队，不调用执行端
 * @host: 已就绪的宿主。以下各接口均须串行调用。
 * @input: 独立于宿主存储，只在调用内借用，返回后可以改写原输入。
 * @deadline: 截止时点，恰好到达该刻度也不允许交接。
 * @deadline_saved: 该期限的原始时基。由可信装配提供，不能由任务自报。
 * @current: 本次采样时的可信映射。无期限时两份时基均可为空。
 * @out: 成功入队后写入的标识。独立于宿主及输入存储，失败不变。
 *
 * Return: 成功返回 ENTELEA_OK。非法参数返回 ENTELEA_E_INVALID，
 * 非就绪返回 ENTELEA_E_STATE，满槽返回 ENTELEA_E_BUSY，长度不符
 * 或序号耗尽返回 ENTELEA_E_RANGE。缺少任务回调或所需的时基返回
 * ENTELEA_E_UNAVAILABLE。其余时钟和期限错误沿用 Common 和 Broker。
 */
entelea_result_t
entelea_host_submit(struct entelea_host *host, struct entelea_task_input input,
		    entelea_instant_t deadline,
		    const struct entelea_timebase *deadline_saved,
		    const struct entelea_timebase *current,
		    struct entelea_task_id *out);

/**
 * entelea_host_step() - 至多交接一次或查询一次原交接
 * @host: 已就绪或正在关闭的宿主。空闲或只等调用方处理时无需推进。
 * @current: 交接前采样使用的可信映射，其他步骤不访问。
 *
 * Return: 本步成功或无需操作返回 ENTELEA_OK。空宿主或报告中的零
 * 标识返回 ENTELEA_E_INVALID。期限检查失败或关闭阻止交接时，返回
 * 并保存相应错误，后者为 ENTELEA_E_NOT_SENT。回调错误原样返回，
 * 不代表任务已结束。旧报告返回 ENTELEA_E_STALE，终态冲突返回
 * ENTELEA_E_CONFLICT，状态非法或回调违约返回 ENTELEA_E_STATE。
 */
entelea_result_t entelea_host_step(struct entelea_host *host,
				   const struct entelea_timebase *current);

/**
 * entelea_host_query() - 读取任务结果，不自动确认消费
 * @host: 持有任务的宿主。关闭期间仍可查询。
 * @id: 完整的任务标识。
 * @output: 仅任务成功时写入一个字节。调用方提供独立于宿主的存储。
 * @result: 与输出区和宿主分开存放。调用成功时写入当前任务结果，
 *          包括 ENTELEA_PENDING。调用失败时两个输出均不变。
 *
 * Return: 查询成功返回 ENTELEA_OK。非法参数或零标识返回
 * ENTELEA_E_INVALID，旧标识返回 ENTELEA_E_STALE，已经确认或
 * 放弃返回 ENTELEA_E_STATE，容量不足返回 ENTELEA_E_NOMEM。
 */
entelea_result_t entelea_host_query(struct entelea_host *host,
				    struct entelea_task_id id,
				    struct entelea_task_output output,
				    entelea_result_t *result);

/**
 * entelea_host_ack() - 确认已经取走最终结果
 * @host: 持有任务的宿主。
 * @id: 已成功查询到终态的任务标识。
 *
 * Return: 成功及仍占槽时重复确认返回 ENTELEA_OK。空宿主或零标识
 * 返回 ENTELEA_E_INVALID，旧标识返回 ENTELEA_E_STALE，未取走终态
 * 或已放弃返回 ENTELEA_E_STATE。
 */
entelea_result_t entelea_host_ack(struct entelea_host *host,
				  struct entelea_task_id id);

/**
 * entelea_host_abandon() - 放弃读取，即使任务还在排队也允许
 * @host: 持有任务的宿主。放弃不取消执行，也不证明输入已经释放。
 * @id: 不再需要取回结果的任务标识。
 *
 * Return: 成功及仍占槽时重复放弃返回 ENTELEA_OK。空宿主或零标识
 * 返回 ENTELEA_E_INVALID，旧标识返回 ENTELEA_E_STALE，已经确认
 * 消费返回 ENTELEA_E_STATE。
 */
entelea_result_t entelea_host_abandon(struct entelea_host *host,
				      struct entelea_task_id id);

#endif /* ENTELEA_HOST_TASK_H */
