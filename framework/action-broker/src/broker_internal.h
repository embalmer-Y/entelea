/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_BROKER_INTERNAL_H
#define ENTELEA_BROKER_INTERNAL_H

#include "admission_internal.h"

#include <string.h>

/* 原装配没有宿主扩展。标记跨线程读取，绑定指针在整个运行期稳定。 */
static inline bool broker_closing(const struct entelea_broker *broker)
{
	const struct entelea_broker_host *host = broker->storage->host;

	return host && atomic_load_explicit(host->closing,
					    memory_order_acquire);
}

/* 仅动作推进者读写。对账受阻期间仍核时和响应关权。 */
static inline bool broker_paused(const struct entelea_broker *broker)
{
	return broker->storage->host && *broker->storage->host->paused;
}

/**
 * struct broker_bytes - 用于比对、审批与落盘的规范调用副本
 * @size: 编码成功后有效的字节数。错误时不可使用部分结果。
 * @data: 调用方持有的连续存储，摘要只覆盖前 size 个字节。
 */
struct broker_bytes {
	size_t size;
	uint8_t data[ENTELEA_BROKER_BYTES];
};

/* 每一项都必须能在恢复时仅凭前态和记录重新计算，不调用执行端。 */
enum broker_change {
	BROKER_ACCEPT = 1,	/* 核准提案及预留，建立初始回执 */
	BROKER_START,		/* 消费一次调度权，尚无实际执行证明 */
	BROKER_CLOSE,		/* 固定关权原因，停止和清理另行核实 */
	BROKER_PROOF,		/* 经独立来源核实的执行或观测事实 */
	BROKER_ACK,		/* 已收到执行端的结果消费确认 */
	BROKER_CONTROL_DONE,	/* 原任务停止已获证实，结算取消请求 */
};

/**
 * struct broker_event - 现场更新和恢复共用的逻辑事件
 * @type: broker_change 中的事件种类。写入时显式编码为大端整数。
 * @cause: 仅关权事件填写的负结果码，保留回执无法表达的原因。
 * @ticks: Broker 最近一次核实的本机刻度，可能晚于证据采样刻度。
 * @proof: 仅证明事件使用的值副本，包含执行引用、用量和结果。
 */
struct broker_event {
	uint64_t type;
	entelea_result_t cause;
	uint64_t ticks;
	struct entelea_broker_evidence proof;
};

/*
 * 以下访问 Broker 的内部函数均由独占区内的调用者串行使用。
 * 进入失败不取得任何所有权。成功后包括错误分支都须配对离开，
 * 并在离开前将对外可见结果复制到调用方存储。
 */
bool broker_enter(struct entelea_broker *broker);
entelea_result_t broker_leave(struct entelea_broker *broker,
			      entelea_result_t rc);

/* 比较完整主体绑定。实际通道的真实性和时效另由身份解析核实。 */
bool broker_same(const struct entelea_principal *left,
		 const struct entelea_principal *right);

/* 仅成功时可使用 caller。解析出主体后还可能因缺查询资格被拒绝。 */
entelea_result_t broker_identify(const struct entelea_broker *broker,
				 const struct entelea_broker_context *context,
				 struct entelea_principal *caller);

/*
 * 请求号或非零去重键任一命中即返回内部指针。调用者还须核对
 * 完整绑定。指针不能跨越解锁或索引重建，未命中返回 NULL。
 */
struct entelea_admission_entry *
broker_find(struct entelea_broker *broker, uint64_t request_id, uint64_t key);

/* 保留格式 1 的 App 查找和资源约束，使用已核实的通道上下文。 */
entelea_result_t
broker_observer(const struct entelea_broker_context *context,
		const struct entelea_action_envelope *envelope);

/* 将旧只读调用复制到统一提案，扩展约束置零。此时尚未判权。 */
void broker_import(const struct entelea_action_envelope *envelope,
		   struct entelea_broker_proposal *proposal);

/* 可在排队前执行的纯字段检查，不读取外部目录、时钟或介质。 */
entelea_result_t broker_shape(const struct entelea_broker_proposal *proposal);

/* 按可表示的格式生成规范字节。只有成功后才可取摘要或比对。 */
entelea_result_t broker_encode(const struct entelea_broker_proposal *proposal,
			       struct broker_bytes *out);

/* 规范化同步回调返回码。轮询允许的 PENDING 在进入此函数前处理。 */
entelea_result_t broker_status(entelea_result_t rc);

/* 复核本次恢复取得的写入代次及宿主登记，不能用历史执行引用写账。 */
entelea_result_t broker_writer(const struct entelea_broker *broker);

/* 已受理的取消请求在原任务下一次推进前也能阻止新的子提交。 */
bool broker_cancelling(const struct entelea_broker *broker,
		       uint64_t request_id);

/* 用途、来源、去向、类别、过滤和区域必须由同一授权同时覆盖。 */
bool broker_scope(const struct entelea_broker_scope *left,
		  const struct entelea_broker_scope *right);

/* 各维度独立比较，不能以一项富余抵消另一项不足。 */
bool broker_fits(const struct entelea_cost *need,
		 const struct entelea_cost *limit);

/* 根据当前请求树从头核算，所有维度通过后才替换服务的总占用。 */
entelea_result_t broker_account(struct entelea_broker *broker);

/*
 * 供排队分类和受理复核共用。只查直接父项是否仍在途且根号一致。
 * 未命中返回 NULL，命中只借用至本次解锁。调用者仍须逐级核实授权、
 * 期限和预算，不能仅凭此指针授予执行资格。
 */
struct entelea_admission_entry *
broker_live_parent(struct entelea_broker *broker,
		   const struct entelea_broker_proposal *proposal);

/*
 * first 为真时保存受理依据，后续只允许与原绑定兼容的当前授权。
 * 复核会刷新有效时点，失败也可能留下用于停止计时的最新读数。
 */
entelea_result_t broker_check(struct entelea_broker *broker,
			      struct entelea_admission_entry *entry,
			      bool first);

/* 核对通道凭据与提案携带的摘要。调用前必须已解析当前策略。 */
entelea_result_t broker_binding(const struct entelea_broker_context *context,
				const struct entelea_broker_proposal *proposal);

/*
 * 同步与排队共用受理入口。owner 来自可信通道或入队时的值副本。
 * 成功才写 out。提交存疑时保持隔离和暂占，等待恢复。
 */
entelea_result_t
broker_submit_locked(struct entelea_broker *broker,
		     const struct entelea_principal *owner,
		     const struct entelea_broker_proposal *proposal,
		     struct entelea_admission *out);

/* 每次只判定指定队列中最早的一个未决项。没有工作时返回 PENDING。 */
entelea_result_t broker_dequeue(struct entelea_broker *broker, bool control);

/* 从介质重建可核清前缀。失败保留占用下界，禁止重新派发。 */
entelea_result_t broker_restore(struct entelea_broker *broker,
				const struct entelea_broker_storage *storage);

/* 将新请求及预留作为一笔逻辑事件发布，bytes 必须对应同一提案。 */
entelea_result_t broker_accept(struct entelea_broker *broker,
			       struct entelea_admission_entry *entry,
			       const struct broker_bytes *bytes);

/* 用副本验证状态变化并追加记录，成功才发布候选回执。 */
entelea_result_t broker_record(struct entelea_broker *broker,
			       struct entelea_admission_entry *entry,
			       const struct broker_event *event);

/*
 * 只在候选条目上计算后态。重复证明返回内部标志 PENDING，
 * 调用者据此跳过追加和再次提交。此函数本身不访问介质或执行端。
 */
entelea_result_t broker_apply(struct entelea_broker *broker,
			      struct entelea_admission_entry *entry,
			      const struct broker_event *event,
			      const uint8_t digest[32]);

/*
 * 统一处理轮询和外部证据。允许触发关权、停止和逐项提交，
 * 恢复仅重算已存事实，不能走这条有副作用的路径。
 */
entelea_result_t broker_receive(struct entelea_broker *broker,
				struct entelea_admission_entry *entry,
				const struct entelea_broker_evidence *evidence);

#endif /* ENTELEA_BROKER_INTERNAL_H */
