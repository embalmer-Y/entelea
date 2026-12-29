/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_HOST_LIFECYCLE_H
#define ENTELEA_HOST_LIFECYCLE_H

#include "host_clock.h"
#include "host_diagnostics.h"
#include "host_task.h"
#include "task_slot.h"

/**
 * struct entelea_host_executor - 装配方提供的执行端生命周期接口
 * @context: 执行端的私有数据。宿主只借用地址，无状态实现可以为空。
 * @attach: 同步接入一次。仅返回 ENTELEA_OK 时才建立本轮绑定。
 *          其余返回值均要求执行端已撤销本次接入，保留其他宿主的绑定。
 * @detach: 尝试解除本轮绑定。仅返回 ENTELEA_OK 才确认解除。暂时
 *          无法解除可返回 ENTELEA_E_BUSY，后续调用须能继续清理。
 *
 * 两个回调均须提供，不能阻塞等待退出，也不能重入宿主或改写宿主
 * 字段。只允许返回 ENTELEA_OK 或已定义的负结果码。接入不交接任务。
 */
struct entelea_host_executor {
	void *context;
	entelea_result_t (*attach)(void *context);
	entelea_result_t (*detach)(void *context);
};

/**
 * struct entelea_host_config - 一次启动使用的可信配置
 * @source: 时钟来源。宿主复制读取接口，借用时钟上下文。
 * @current: 采样时的可信时基。缺失时传 NULL，无法启动。宿主保存
 *           快照，不保留指向这份可变映射的指针。
 * @record: 调用方的诊断记录。成功绑定时即清零，即使此后启动失败，
 *          也不会恢复上一轮计数。需要对比时须在启动前另存。
 * @executor: 执行端的回调及上下文。成功接入后宿主保存这份描述，
 *            关闭时调用原执行端，不能通过改写配置切换解除对象。
 * @tasks: 同一执行端的任务接口。只验证启动与退出时可以留空。
 *         提交任务前必须同时具备交接、查询和按标识停止的能力。
 *
 * 配置和来源描述只在启动期间借用，调用过程中须保持稳定。时钟和
 * 执行端的上下文、诊断记录由调用方持有，直到相应绑定解除。
 */
struct entelea_host_config {
	const entelea_clock_t *source;
	const struct entelea_timebase *current;
	struct entelea_host_diagnostic_record *record;
	struct entelea_host_executor executor;
	struct entelea_task_ops tasks;
};

/**
 * enum entelea_host_state - 宿主资源的装配进度
 * @ENTELEA_HOST_STOPPED: 初次使用或已完成清理，可以尝试启动。
 * @ENTELEA_HOST_STARTING: 正在装配，执行端就绪前不得对外提供服务。
 * @ENTELEA_HOST_READY: 四项资源均已就绪。只有此状态允许接收新工作。
 * @ENTELEA_HOST_CLOSING: 已停止接收新工作，仍须保留尚未解除的绑定。
 */
enum entelea_host_state {
	ENTELEA_HOST_STOPPED = 0,
	ENTELEA_HOST_STARTING,
	ENTELEA_HOST_READY,
	ENTELEA_HOST_CLOSING,
};

/**
 * struct entelea_host - 一个最小宿主实例持有的资源
 * @state: 宿主生命周期，独立于槽内任务的状态。
 * @generation: 此实例成功启动的次数。零表示从未就绪，关闭后保留。
 *              只在本实例内区分各轮启动，与时钟起点代次相互独立。
 * @clock: 本轮的时钟来源、时基快照及最近一次有效读数，最后解绑。
 * @diagnostics: 本轮独占的诊断记录。清理槽后才归还给调用方。
 * @slot: 宿主持有的输入和结果存储。仍被占用时禁止解除执行端。
 * @executor: 已接入的执行端。detach 非空表示尚需确认解除。
 * @tasks: 接入时复制的任务接口，与 executor 共用上下文和绑定寿命。
 * @sequence: 本轮最后分配的序号。占槽时与 generation 一起标识
 *            当前任务。回收时保留，下一轮启动成功时才归零。
 * @task: 与槽内字节配套的控制信息，只在槽处于占用状态时有效。
 *
 * 首次使用前以 { 0 } 初始化，重启时沿用原对象。所有操作串行进行，
 * 不得复制、移动或手工修改实例。关闭成功前不能销毁它。
 */
struct entelea_host {
	enum entelea_host_state state;
	uint64_t generation;
	struct entelea_host_clock clock;
	struct entelea_host_diagnostics diagnostics;
	struct entelea_task_slot slot;
	struct entelea_host_executor executor;
	struct entelea_task_ops tasks;
	uint64_t sequence;
	struct entelea_host_task task;
};

/**
 * entelea_host_callback_result() - 核对执行端同步回调的返回码
 * @result: 接入、解除、交接、查询或停止回调返回的调用结果。
 *
 * Return: 成功和已定义的负值原样返回。未知值和 ENTELEA_PENDING
 * 返回 ENTELEA_E_STATE。等待中的任务用报告的结果字段表达。
 */
static inline entelea_result_t
entelea_host_callback_result(entelea_result_t result)
{
	if (!entelea_result_is_valid(result) || result == ENTELEA_PENDING)
		return ENTELEA_E_STATE;
	return result;
}

/**
 * entelea_host_start() - 依次绑定时钟和诊断记录，准备槽，接入执行端
 * @host: 已停止的宿主，存储与配置及借用的资源相互独立。
 * @config: 本次启动配置，调用方保证来源和时基相符。
 *
 * 全部成功才增加代次。启动失败只逆序清理本轮取得的资源，未完成
 * 清理时停在 CLOSING，须继续调用 entelea_host_close()。
 *
 * Return: 成功返回 ENTELEA_OK。宿主、配置、来源或记录指针为空返回
 * ENTELEA_E_INVALID。未停止返回 ENTELEA_E_STATE，代次耗尽返回
 * ENTELEA_E_RANGE。缺失必要回调或时基返回 ENTELEA_E_UNAVAILABLE。
 * 各步骤的错误原样返回，回调违反结果码约定返回 ENTELEA_E_STATE。
 * 若回退本身受阻，优先报告清理错误。
 */
entelea_result_t entelea_host_start(struct entelea_host *host,
				    const struct entelea_host_config *config);

/**
 * entelea_host_close() - 尝试关闭宿主一次，不等待资源释放
 * @host: 已停止、就绪或正在清理的宿主。重复关闭已停止的实例安全。
 *
 * 先离开就绪状态。可能仍在执行时按原标识请求停止，继续由调用方
 * 推进、查询和处理结果。关闭本身不替调用方取消、确认或放弃结果。
 * 执行端解除未确认时，保留它以及槽、诊断和时钟。
 * 解除成功后即使槽清理受阻，重试也不会重复解除执行端。
 *
 * Return: 清理完成返回 ENTELEA_OK。空指针返回 ENTELEA_E_INVALID，
 * 槽被占用返回 ENTELEA_E_BUSY，停止失败优先返回该错误，均留在
 * 关闭中并保留全部依赖。启动中、状态未知或回调结果不符合
 * 约定返回 ENTELEA_E_STATE。其余解除及清理错误原样返回。
 */
entelea_result_t entelea_host_close(struct entelea_host *host);

#endif /* ENTELEA_HOST_LIFECYCLE_H */
