/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_HOST_RUNTIME_H
#define ENTELEA_HOST_RUNTIME_H

#include <entelea/broker_runtime.h>
#include <entelea/task_buffer.h>
#include <entelea/task_id.h>
#include <entelea/time.h>

/*
 * 供可信的进程内调用方使用。宿主装配层负责提供稳定地址的运行时与配置。
 * 调用方只借用指针，不能复制运行时、直接操作槽或越过 Broker 访问后端。
 * 输入和输出不得相互重叠，也不得指向宿主内部存储。除启动绑定的资源外，
 * 函数只在调用期间借用参数。调用方负责让运行时存活到最后一个调用返回。
 *
 * 本地任务用 task_id 追踪。受控动作按票据取准入结果，再按请求号查回执。
 * 两路分别推进，入口争用返回 E_BUSY。关闭开始后仍需推进、消费并重试关闭。
 */
struct entelea_admission;
struct entelea_host_runtime;
struct entelea_runtime_config;

/**
 * struct entelea_local_status - 仅在查询成功时整体交给调用方
 * @result: 调用方结论。可先于执行端结束，PENDING 表示仍待结论。
 * @length: 本次成功复制的字节数，零长度成功仍须确认消费。
 * @execution_known: 执行端已明确报告执行次数，区别于暂时未知。
 * @execution_count: 已采信的累计执行次数，独立于交接尝试。
 * @released: 输入已不再被借用。此位不表示调用方已消费结果。
 */
struct entelea_local_status {
	entelea_result_t result;
	size_t length;
	bool execution_known;
	uint64_t execution_count;
	bool released;
};

/**
 * entelea_host_runtime_start() - 核实装配、接入后端并从账本恢复
 * @runtime: 装配层提供的全零对象或已关闭的原对象，禁止复制或移动。
 * @config: 可信装配。配置按值复制，所引用的时基、表、诊断、账本及
 *          回调上下文由装配方保活，直至关闭成功。
 *
 * 启动与关闭互斥。首次就绪前核对容量和写入代次，重建原账本的执行进度。
 * 接入失败由接入端自行撤销。后续失败逆序解除已取得的绑定，若解除失败，
 * 优先返回清理错误，保留依赖供 close 重试。原对象不能换账本或来源。
 *
 * Return: ENTELEA_OK 表示两路可用。空参数或配置非法返回 E_INVALID，
 * 争用 E_BUSY，重复启动 E_STATE，缺依赖 E_UNAVAILABLE，容量越界 E_RANGE，
 * 能力不足 E_UNSUPPORTED，复用代次 E_STALE，换绑 E_CONFLICT。
 * 其他错误沿用绑定、恢复和同步端口的结果。
 */
entelea_result_t
entelea_host_runtime_start(struct entelea_host_runtime *runtime,
			   const struct entelea_runtime_config *config);

/**
 * entelea_host_runtime_submit() - 将纯计算输入复制到本地任务槽
 * @runtime: 已就绪的宿主，关闭开始后拒绝新任务。
 * @operation_id: 可信登记表中的非零操作号，由登记项决定资源和调度资格。
 * @input: 仅在调用期间借用，长度须落在该操作声明的闭区间。
 * @deadline: 全零表示无期限。有期限时到达指定刻度即超时。
 * @saved: 生成期限时保存的可信时基，按值复制。无期限时允许 NULL。
 * @out: 成功才写入本次启动代次与新序号，失败不消耗序号。
 *
 * 入队仅发布输入副本，计算由 step_local 推进。无空位时不能挤占另一组预留。
 * 失败后调用方仍拥有原输入，不会发布可见任务。
 *
 * Return: 入队成功返回 ENTELEA_OK。非法参数 E_INVALID，尚未就绪 E_STATE，
 * 争用或无可用槽 E_BUSY，未知操作 E_UNSUPPORTED，长度或序号越界 E_RANGE。
 * 缺时基 E_UNAVAILABLE，到期 E_TIMEOUT，其他时钟错误沿用 Common。
 */
entelea_result_t
entelea_host_runtime_submit(struct entelea_host_runtime *runtime,
			    uint32_t operation_id,
			    struct entelea_task_input input,
			    entelea_instant_t deadline,
			    const struct entelea_timebase *saved,
			    struct entelea_task_id *out);

/**
 * entelea_host_runtime_query() - 读取本地任务的调用方结论和执行证据
 * @runtime: 原宿主，关闭排空期间仍可查询。
 * @task_id: 原启动代次和序号，均须非零。
 * @output: 由调用方提供的可写范围。仅任务成功时复制全部有效字节。
 * @out: 成功时取得独立状态副本。其 result 才是任务结论。
 *
 * 待定也可查询成功。读到终态后允许再次读取或调用 ack，零字节成功也须
 * 消费。超时或取消后仍可观察执行和释放进展，迟到结果不会覆盖原结论。
 *
 * Return: 查询成功返回 ENTELEA_OK。参数非法 E_INVALID，争用 E_BUSY，
 * 无此任务 E_STALE，未运行或已消费 E_STATE，容量不足 E_NOMEM。
 * 失败保留两个输出，未完成的读取不赋予确认资格。
 */
entelea_result_t
entelea_host_runtime_query(struct entelea_host_runtime *runtime,
			   struct entelea_task_id task_id,
			   struct entelea_task_output output,
			   struct entelea_local_status *out);

/**
 * entelea_host_runtime_ack() - 确认已读取本地终态
 * @runtime: 原宿主，关闭排空期间可用。
 * @task_id: 已通过 query 取到终态的任务，按完整标识匹配。
 *
 * 确认后不能再读。若执行端仍持有输入，继续推进直至释放才回收。
 * 在记录仍占槽时重复确认成功，回收后同一标识失效。
 *
 * Return: 确认成功返回 ENTELEA_OK。参数非法 E_INVALID，争用 E_BUSY，
 * 旧标识 E_STALE，未运行、尚未读到终态或已放弃 E_STATE。
 */
entelea_result_t
entelea_host_runtime_ack(struct entelea_host_runtime *runtime,
			 struct entelea_task_id task_id);

/**
 * entelea_host_runtime_abandon() - 放弃本地结果的读取权
 * @runtime: 原宿主，关闭排空期间可用。
 * @task_id: 可以尚未交接或执行中，无需先查询。
 *
 * 成功后不可再读或确认。任务仍可交接和执行，放弃本身不会请求停止。
 * 执行端已释放则立即回收，否则继续保留输入。未回收前可重复放弃。
 *
 * Return: 放弃成功返回 ENTELEA_OK。参数非法 E_INVALID，争用 E_BUSY，
 * 旧标识 E_STALE，未运行或已确认 E_STATE。
 */
entelea_result_t
entelea_host_runtime_abandon(struct entelea_host_runtime *runtime,
			     struct entelea_task_id task_id);

/**
 * entelea_host_runtime_cancel() - 固定仍待定的本地任务结论
 * @runtime: 原宿主。函数本身不调用执行端，锁外的回调仍可能在途。
 * @task_id: 仅用于本地任务。受控动作的取消须另行提交控制提案。
 *
 * 排队项取消后不再交接，若关闭已生效则记 E_NOT_SENT。其余待定项记
 * E_CANCELLED，由 step_local 处理停止和释放。已定结论不变。
 * 取消不代替确认或放弃。调用成功不能证明计算已停止。
 *
 * Return: 已处理或仍占槽时重复取消返回 ENTELEA_OK。参数非法 E_INVALID，
 * 争用 E_BUSY，旧标识 E_STALE，宿主未运行 E_STATE。
 */
entelea_result_t
entelea_host_runtime_cancel(struct entelea_host_runtime *runtime,
			    struct entelea_task_id task_id);

/**
 * entelea_host_runtime_step_local() - 推进一轮本地停止、轮询与交接
 * @runtime: 就绪或正在排空的原宿主。同一时刻只允许一个本地推进者。
 *
 * 先合并上轮保留的回调，再检查已有任务和期限。未关闭时，普通与短时
 * 各至多新交接一次。执行端回调期间释放入口锁，重新取锁失败则留待
 * 下轮合并。即使返回错误，部分任务也可能已推进，须按原标识查询。
 *
 * Return: 有进展且无错误返回 ENTELEA_OK，无进展 E_UNAVAILABLE。
 * 空指针 E_INVALID，争用 E_BUSY，未运行 E_STATE。报告错误优先于
 * 停止错误和期限错误，同级保留首错。关闭时未交接项可返回 E_NOT_SENT。
 */
entelea_result_t
entelea_host_runtime_step_local(struct entelea_host_runtime *runtime);

/**
 * entelea_host_runtime_step_broker() - 推进一轮动作并同步已提交的证据
 * @runtime: 就绪或正在排空的原宿主，与其他动作入口互斥。
 *
 * 本调用可访问介质。对账受阻时先重试同步，保留停止与清理机会，
 * 继续限制普通派发。推进后再次核对持久进度，确认前后端须保留原证据。
 * 按请求号查询动作结果，禁止因本次推进报错重新派发。
 *
 * Return: 正常推进返回 ENTELEA_OK，无进展可返回 E_UNAVAILABLE。
 * 空指针 E_INVALID，争用 E_BUSY，未运行 E_STATE。同步失败通常优先返回，
 * 若同步仅报 E_STATE 则保留 Broker 的具体故障。
 */
entelea_result_t
entelea_host_runtime_step_broker(struct entelea_host_runtime *runtime);

/**
 * entelea_host_runtime_recover() - 按原绑定重建 Broker 索引并与后端对账
 * @runtime: 原宿主。与动作推进、票据访问及解除绑定互斥。
 *
 * 用于提交应答不明或账本隔离后的核实。仅恢复账本已证实的进度，
 * 不能靠重新交接消除不确定性。恢复后按原请求号查询，旧票据可能失效。
 * 失败时保留受限状态和未确认的执行引用，仍须继续处理停止与清理。
 *
 * Return: 重建和同步均成功返回 ENTELEA_OK。空指针 E_INVALID，
 * 争用 E_BUSY，未运行 E_STATE。其余沿用账本恢复和后端核对错误。
 */
entelea_result_t
entelea_host_runtime_recover(struct entelea_host_runtime *runtime);

/**
 * entelea_host_runtime_close() - 关闭两路入口并尝试排空
 * @runtime: 原装配对象。成功返回前不得销毁依赖或复用其存储。
 *
 * 取得关闭入口后拒绝新工作，尝试推进两路。调用方仍须消费或放弃本地
 * 结果、领取票据并推进在途工作。入口争用也可返回忙，不能据此推断已
 * 设置关闭标志。排空后逆序解绑，解除失败时下次只重试未完成的清理。
 *
 * Return: 关闭完成或已经停止返回 ENTELEA_OK。空指针 E_INVALID，
 * 争用、尚未排空或仍待复核 E_BUSY。推进或解除失败返回相应错误。
 * 保留原对象并重试，只有成功关闭后才可重新启动。
 */
entelea_result_t
entelea_host_runtime_close(struct entelea_host_runtime *runtime);

/**
 * entelea_host_runtime_enqueue() - 按真实主体复制提案到有界队列
 * @runtime: 已就绪的原宿主。关闭后拒绝入队，对账受阻时仅允许控制提案。
 * @context: 可信入口提供的当前通道、身份及策略，调用期间保持稳定。
 * @proposal: 只读借用到返回。取消已有动作同样须提供受控提案。
 * @out: 成功才写入票据，后续交给 take 领取本次准入判定。
 *
 * 本入口不等待账本提交。取得票据只表明已经排队，不能推断已受理、
 * 已交接或已产生效果。由 step_broker 继续推进。
 *
 * Return: 入队成功返回 ENTELEA_OK。参数非法 E_INVALID，争用或队满
 * E_BUSY，状态不允许 E_STATE，编号耗尽 E_RANGE。其余沿用 Broker 校验错误。
 */
entelea_result_t
entelea_host_runtime_enqueue(struct entelea_host_runtime *runtime,
			     const struct entelea_broker_context *context,
			     const struct entelea_broker_proposal *proposal,
			     struct entelea_broker_ticket *out);

/**
 * entelea_host_runtime_take() - 领取原主体的一次准入判定
 * @runtime: 原宿主，关闭排空期间仍可领取。
 * @context: 当前可信通道，须重新通过身份及绑定检查。
 * @ticket: enqueue 返回的完整票据，不能换主体或跨代次使用。
 * @out: 仅 ENTELEA_OK 时写入独立的受理副本，其他返回值保持原值。
 *
 * 调用方资格核实后，领取受理或明确拒绝都会消费票据。未决时保留票据。
 * 若提交状态存疑，按原请求号对账。调用方需包含 <entelea/broker.h>
 * 以取得凭据上下文和受理结果的完整类型。
 *
 * Return: 已受理返回 ENTELEA_OK，未决 ENTELEA_PENDING，已领取或过期
 * E_STALE，参数非法 E_INVALID，争用 E_BUSY，未运行 E_STATE。
 * 拒绝时返回准入错误，资格核对失败不会替原主体消费票据。
 */
entelea_result_t
entelea_host_runtime_take(struct entelea_host_runtime *runtime,
			  const struct entelea_broker_context *context,
			  struct entelea_broker_ticket ticket,
			  struct entelea_admission *out);

/**
 * entelea_host_runtime_inspect() - 查询当前主体可见的已提交动作
 * @runtime: 原宿主，关闭排空期间仍可查询。
 * @context: 当前可信身份及查询资格，每次读取都重新核对。
 * @request_id: 执行设备内的非零请求号，不能使用票据编号或本地任务号。
 * @out: 成功才写入独立副本，含回执和对账信息，失败保持原值。
 *
 * 查询不消费票据或推进任务。仅成功终态且授权范围仍匹配时交付结果
 * 字节，否则清空长度和数据区。调用方须另行检查回执和不确定标志。
 *
 * Return: 读取成功返回 ENTELEA_OK。参数非法 E_INVALID，争用 E_BUSY，
 * 未运行 E_STATE，查无本人记录或无权读取 E_PERM。其余沿用身份核对错误。
 */
entelea_result_t
entelea_host_runtime_inspect(struct entelea_host_runtime *runtime,
			     const struct entelea_broker_context *context,
			     uint64_t request_id,
			     struct entelea_broker_view *out);

#endif /* ENTELEA_HOST_RUNTIME_H */
