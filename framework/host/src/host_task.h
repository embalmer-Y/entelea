/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_HOST_TASK_H
#define ENTELEA_HOST_TASK_H

#include <entelea/task_buffer.h>
#include <entelea/task_id.h>
#include <entelea/time.h>

struct entelea_host;

/**
 * struct entelea_task_report - 执行端按原交接提供的一份完整快照
 * @id: 报告实际所属的任务。不能用本次查询的标识覆盖迟到通知的原号。
 * @result: 本次计算仍在进行时为 ENTELEA_PENDING，成功为 ENTELEA_OK，
 *          失败为已定义的负值。后续快照须重复同一终态。即使调用方
 *          已超时，此处仍报告执行端自己的结果。
 * @value: 仅成功时有效的一个结果字节。零也是合法结果。
 * @execution_known: 执行端能否核实本任务从交接至今进入计算的次数。
 *                   仅待处理阶段可暂时未知。未知时计数字段必须为零。
 * @execution_count: 按完整标识累计，进入计算就记一次，失败也计入。
 *                   已知零表示尚未执行。成功须为一次，超过一次说明
 *                   发生了重复执行，不能靠重复通知去重来掩盖。
 * @released: 已确认退出、清理完毕且不再访问输入时才为真。此时快照
 *            必须包含最终结果。结果可以先于释放到达。
 */
struct entelea_task_report {
	struct entelea_task_id id;
	entelea_result_t result;
	uint8_t value;
	bool execution_known;
	uint64_t execution_count;
	bool released;
};

/**
 * struct entelea_task_ops - 与已接入的执行端共用上下文的任务回调
 * @handoff: 只交接一次。按值接收标识及只读输入视图，底层字节可用
 *           至执行端确认释放。只有 ENTELEA_E_NOT_SENT 能证明没有
 *           接手且不会再访问输入。其余情况都要按原标识继续查询。
 * @poll: 查询原交接，不再次提交。仅 ENTELEA_OK 时写入完整快照。
 *        调用失败时忽略快照，不能从查询错误推断任务已释放。
 * @stop: 请求停止指定交接。执行端须按完整标识幂等处理，即使交接或
 *        停止应答丢失也能接收重试。成功只确认收到请求。退出、清理
 *        和不再访问输入仍须由 poll 在同一标识的终态快照中确认。
 *
 * 三者均为串行、非阻塞调用，禁止重入宿主。回调只返回 ENTELEA_OK
 * 或已定义的负值。任务待处理用快照中的 result 表达。不得保留报告
 * 输出地址。执行端须能在交接应答丢失后按原标识查询。
 */
struct entelea_task_ops {
	entelea_result_t (*handoff)(void *context,
				    struct entelea_task_id task_id,
				    struct entelea_task_input input);
	entelea_result_t (*poll)(void *context, struct entelea_task_id task_id,
				 struct entelea_task_report *out);
	entelea_result_t (*stop)(void *context, struct entelea_task_id task_id);
};

/* 只有占用中的槽才有以下状态。由宿主串行修改。 */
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

/* 只描述停止请求的送达情况。即使送达也不能据此修改输入的寿命。 */
enum entelea_task_stop {
	ENTELEA_TASK_STOP_NONE,		/* 尚未要求停止 */
	ENTELEA_TASK_STOP_UNCONFIRMED,	/* 未确认送达，仍在运行时可重试 */
	ENTELEA_TASK_STOP_ACCEPTED,	/* 已确认收到，不再发送 */
};

/**
 * struct entelea_host_task - 宿主为当前占槽任务保存的控制信息
 * @deadline: 调用方指定的截止时点，全零表示未指定。
 * @deadline_saved: 可信装配为该截止时点提供的原始时基，按值保存。
 *                  未指定期限时不用。交接时不能用新时基解释旧期限。
 * @phase: 输入副本是否还可能被执行端使用。
 * @delivery: 调用方对结果的处理进度，与输入的释放进度相互独立。
 * @result: 调用方可查询的结论。初始为 ENTELEA_PENDING。超时、取消
 *          或时钟错误可以先于执行端的终态确定，之后不再改写。
 * @executor_result: 执行端首次有效报告的终态。未收到前一直保持
 *                   ENTELEA_PENDING，不能用调用方的超时补填。
 * @executor_value: 执行端成功时的一个字节，用于核对后续释放报告。
 *                  迟到的成功也要核对，但不能写入调用方的输出槽。
 * @execution_known: 已收到可核实的累计次数。后续报告不能撤回证据。
 * @execution_count: 本标识已采信的执行次数，初始为零。只在首次确认
 *                   执行时增加本轮计数，回收后随这项任务清除。
 * @stop: 停止请求的送达进度。执行端已报终态后只需核对清理证据。
 */
struct entelea_host_task {
	entelea_instant_t deadline;
	struct entelea_timebase deadline_saved;
	enum entelea_task_phase phase;
	enum entelea_task_delivery delivery;
	entelea_result_t result;
	entelea_result_t executor_result;
	uint8_t executor_value;
	bool execution_known;
	uint64_t execution_count;
	enum entelea_task_stop stop;
};

struct entelea_host_clock;

/* 单槽与多槽共用。读钟成功才更新连续读数，未采样时 observed 为零。 */
entelea_result_t
entelea_host_deadline(struct entelea_host_clock *clock,
		      const struct entelea_host_task *task,
		      const struct entelea_timebase *current,
		      entelea_instant_t *observed);

/* 只比较执行次数与结论。结果字节及完整标识由各自的存储层核对。 */
entelea_result_t
entelea_host_execution(const struct entelea_host_task *task,
		       const struct entelea_task_report *report);

/* 消费与释放互不推导。多槽还必须保证该任务没有待合并的回调。 */
static inline bool
entelea_host_reclaimable(const struct entelea_host_task *task)
{
	return task->phase == ENTELEA_TASK_RELEASED &&
	       (task->delivery == ENTELEA_TASK_ACKED ||
		task->delivery == ENTELEA_TASK_ABANDONED);
}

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
 * entelea_host_step() - 交接一次，或推进原任务的停止与查询
 * @host: 已就绪或正在关闭的宿主。空闲或只等调用方处理时无需推进。
 * @current: 采样时的可信映射。交接前及跟踪查询前后复核期限，包括
 *           查询失败的情况。无期限或调用方结论已定时不再采样。
 *
 * 跟踪阶段每步至多请求停止一次，调用失败仍查询原交接一次。查询或
 * 报告错误优先于停止错误，最后报告本步新发现的期限或时钟错误。
 * 即使本步返回错误，调用方结论也可能已经确定，须用 query 读取。
 *
 * Return: 本步成功或无需操作返回 ENTELEA_OK。空宿主或报告中的零
 * 标识返回 ENTELEA_E_INVALID。交接前期限检查失败或关闭阻止交接时，返回
 * 并保存相应错误，后者为 ENTELEA_E_NOT_SENT。回调错误原样返回，
 * 不代表任务已结束。旧报告返回 ENTELEA_E_STALE，终态冲突返回
 * ENTELEA_E_CONFLICT，状态非法或回调违约返回 ENTELEA_E_STATE。
 */
entelea_result_t entelea_host_step(struct entelea_host *host,
				   const struct entelea_timebase *current);

/**
 * entelea_host_cancel() - 结束调用方的等待，要求原任务停止
 * @host: 正在服务或关闭的宿主。与推进、关闭等操作串行调用。
 * @task_id: 同一宿主内的完整任务标识，按值传入。
 *
 * 不读时钟。排队取消阻止交接，已先关闭的队列仍由下一步按未交出
 * 处理。已尝试交接时只把待定结论置为 ENTELEA_E_CANCELLED。
 * 取消不代替确认或放弃，停止应答也不归还执行端借用的输入。
 *
 * Return: 已处理或无需再停止返回 ENTELEA_OK。空宿主或零标识返回
 * ENTELEA_E_INVALID，已回收或不匹配返回 ENTELEA_E_STALE。停止
 * 回调失败返回其错误，回调违约返回 ENTELEA_E_STATE。失败不撤销
 * 已确定的结论，后续可按原标识重试停止。
 */
entelea_result_t entelea_host_cancel(struct entelea_host *host,
				     struct entelea_task_id task_id);

/**
 * entelea_host_request_stop() - 宿主内部共用的停止步骤
 * @host: 已确认占槽的本实例。只供关闭、推进和核对过标识的取消使用。
 *
 * Return: 无需发送或已送达返回 ENTELEA_OK。其余情况返回停止错误，
 * 回调违约返回 ENTELEA_E_STATE。只记送达进度，不结算结果或释放槽。
 */
entelea_result_t entelea_host_request_stop(struct entelea_host *host);

/**
 * entelea_host_query() - 读取任务结果，不自动确认消费
 * @host: 持有任务的宿主。关闭期间仍可查询。
 * @task_id: 完整的任务标识。
 * @output: 仅任务成功时写入一个字节。调用方提供独立于宿主的存储。
 * @result: 与输出区和宿主分开存放。调用成功时写入当前任务结果，
 *          包括 ENTELEA_PENDING。调用失败时两个输出均不变。
 *
 * Return: 查询成功返回 ENTELEA_OK。非法参数或零标识返回
 * ENTELEA_E_INVALID，旧标识返回 ENTELEA_E_STALE，已经确认或
 * 放弃返回 ENTELEA_E_STATE，容量不足返回 ENTELEA_E_NOMEM。
 */
entelea_result_t entelea_host_query(struct entelea_host *host,
				    struct entelea_task_id task_id,
				    struct entelea_task_output output,
				    entelea_result_t *result);

/**
 * entelea_host_ack() - 确认已经取走最终结果
 * @host: 持有任务的宿主。
 * @task_id: 已成功查询到终态的任务标识。
 *
 * Return: 成功及仍占槽时重复确认返回 ENTELEA_OK。空宿主或零标识
 * 返回 ENTELEA_E_INVALID，旧标识返回 ENTELEA_E_STALE，未取走终态
 * 或已放弃返回 ENTELEA_E_STATE。
 */
entelea_result_t entelea_host_ack(struct entelea_host *host,
				  struct entelea_task_id task_id);

/**
 * entelea_host_abandon() - 放弃读取，即使任务还在排队也允许
 * @host: 持有任务的宿主。放弃不取消执行，也不证明输入已经释放。
 * @task_id: 不再需要取回结果的任务标识。
 *
 * Return: 成功及仍占槽时重复放弃返回 ENTELEA_OK。空宿主或零标识
 * 返回 ENTELEA_E_INVALID，旧标识返回 ENTELEA_E_STALE，已经确认
 * 消费返回 ENTELEA_E_STATE。
 */
entelea_result_t entelea_host_abandon(struct entelea_host *host,
				      struct entelea_task_id task_id);

#endif /* ENTELEA_HOST_TASK_H */
