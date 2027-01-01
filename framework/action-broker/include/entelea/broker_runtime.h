/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_BROKER_RUNTIME_H
#define ENTELEA_BROKER_RUNTIME_H

#include <entelea/action_envelope.h>
#include <entelea/action_receipt.h>
#include <entelea/identity.h>

#define ENTELEA_BROKER_BYTES 2048
#define ENTELEA_BROKER_PAYLOAD 256
#define ENTELEA_BROKER_RESOURCES 8
#define ENTELEA_BROKER_QUEUE 8

/* 编号同时决定格式 2 中的预算顺序。只有内存和进程属于可复用量。 */
enum {
	ENTELEA_COST_CPU,	/* CPU 微秒 */
	ENTELEA_COST_MEMORY,	/* 同时占用的字节 */
	ENTELEA_COST_PROCESS,	/* 同时存活的进程数 */
	ENTELEA_COST_OUTPUT,	/* 输出次数 */
	ENTELEA_COST_BYTES,	/* 外发字节 */
	ENTELEA_COST_TOKENS,	/* 模型令牌数 */
	ENTELEA_COST_FEE,	/* 审批约定的最小货币单位 */
	ENTELEA_COST_ENERGY,	/* 微焦 */
	ENTELEA_COST_UNITS,	/* 产物件数或流样本数 */
	ENTELEA_COST_COUNT
};

/**
 * struct entelea_cost - 按统一顺序保存一组资源数量
 * @value: 以 ENTELEA_COST_* 为下标。预算表示上限，证据表示累计用量。
 *
 * 各维度使用各自的单位。零预算表示没有该项额度，不能解释成无限制。
 * 释放后可复用内存和进程名额，已经消耗的 CPU 时间等仍计入总量。
 */
struct entelea_cost {
	uint64_t value[ENTELEA_COST_COUNT];
};

/* 这些约束由已核实的操作登记决定。请求不能自行去掉任意一项。 */
enum {
	ENTELEA_OP_STREAM = 1,		/* 有界持续操作 */
	ENTELEA_OP_PHYSICAL = 2,	/* 需要实际命令和独立回读 */
	ENTELEA_OP_PREDICTION = 4,	/* 必须匹配本次预测 */
	ENTELEA_OP_WORK = 8,		/* 需要独立制造工作许可 */
	ENTELEA_OP_EXPORT = 16,		/* 受出口策略约束 */
	ENTELEA_OP_PROTECTED = 32,	/* 需要独立维护授权 */
	ENTELEA_OP_CANCEL = 64,		/* 仅取消一次调用 */
	ENTELEA_OP_STOP = 128,		/* 停止整个实例 */
	ENTELEA_OP_BACKGROUND = 256,	/* 独立的后台授权 */
};

/**
 * struct entelea_broker_scope - 不可拆分的一组访问条件
 * @purpose: 受认可的用途。零只用于原有只读观察员。
 * @origin: 数据来源或受控对象。
 * @destination: 操作对象、收件范围或实际设备。
 * @category: 数据类别，不能用遥测授权发送原始样本。
 * @filter: 已批准的脱敏或变换规则引用。
 * @zone: 部署区域或工作单元。
 */
struct entelea_broker_scope {
	uint64_t purpose;
	uint64_t origin;
	uint64_t destination;
	uint64_t category;
	uint64_t filter;
	uint64_t zone;
};

/**
 * struct entelea_broker_proposal - 有界的本机操作提案，不含授权句柄
 * @request: 请求号、入口、截止时间和幂等声明。
 * @goal: 上层目标，仅用于追溯。
 * @origin: 目标来源，1 所有者、2 本机、3 对端。无优先级含义。
 * @profile: 执行环境编号，实验和生产分别登记。
 * @epoch: 配置代次。换版后不能重新使用旧许可。
 * @subject: 主体声明，还要核对实际私有通道。
 * @key: 通道凭据标识。
 * @auth: 认证上下文摘要。
 * @scope_digest: 授权范围摘要。
 * @target: 设备、服务、实例、操作及输入输出语义的唯一绑定。
 * @scope: 本次操作完整的用途与目标组合。
 * @length: 参数有效字节数。
 * @arguments: 参数的独立副本，不含外部指针。
 * @digest: 上述有效参数字节的 SHA-256。
 * @count: 严格递增且无重复的资源项数。
 * @resources: 资源、访问方式、限制与修订号。
 * @budget: 本次操作及其委托分支共享的上限。
 * @risk: 可信操作合同要复核的风险级别。
 * @effect: 1 无外部效果，2 需要独立确认。
 * @flags: 约束位，必须与实际登记完全一致。
 * @idempotency_key: 本机去重键，不能据此自动派发。
 * @approval: 审批记录号。
 * @permit: 审批覆盖的许可号。
 * @work: 制造工作单，非制造操作必须为零。
 * @parent: 直接父请求号，独立操作为零。
 * @root: 可信委托链的根请求号，独立操作为零。
 * @model: 本次选择依赖的模型代际，无依赖时为零。
 * @prediction: 已核对的预测引用。缺失时由登记给出原因。
 * @observation: 效果判据和通道绑定引用。
 * @cancel_policy: 1 只针对本次调用，不能据此取得实例管理权。
 * @cancel_id: 取消操作关联的原请求号。
 * @cancel_source: 原请求的逻辑来源。
 * @cancel_generation: 原目标的实例代际，避免复用后误停。
 */
struct entelea_broker_proposal {
	struct entelea_action_request request;
	uint64_t goal, origin, profile, epoch, subject, key;
	uint8_t auth[32], scope_digest[32];
	struct entelea_call_target target;
	struct entelea_broker_scope scope;
	size_t length;
	uint8_t arguments[ENTELEA_BROKER_PAYLOAD], digest[32];
	size_t count;
	struct entelea_resource_request resources[ENTELEA_BROKER_RESOURCES];
	struct entelea_cost budget;
	uint64_t risk, effect, flags, idempotency_key;
	uint64_t approval, permit, work, parent, root, model;
	uint64_t prediction, observation, cancel_policy;
	uint64_t cancel_id, cancel_source, cancel_generation;
};

/**
 * struct entelea_broker_grant - 一份声明、策略、运行范围或委托
 * @scope: 整组匹配，不能跨记录拼接。
 * @count: 有效资源数。
 * @resources: 每个必须资源的访问模式、限制和版本。
 * @limit: 各维上限，零表示不允许使用。
 * @denied: 明确拒绝优先于允许。
 */
struct entelea_broker_grant {
	struct entelea_broker_scope scope;
	size_t count;
	struct entelea_resource_request resources[ENTELEA_BROKER_RESOURCES];
	struct entelea_cost limit;
	bool denied;
};

/**
 * struct entelea_broker_rule - 由可信目录和独立审批服务提供
 * @target: 实际注册的服务、入口实例和操作语义。
 * @kind: 登记入口，独立于请求声明。
 * @risk: 实际风险类别。
 * @effect: 真实操作要求的效果类别。
 * @flags: 必需约束，不从消息反填。
 * @revision: 覆盖策略、映射、校准和撤权状态的本地版本。
 * @parent: 宿主记录的实际直接父调用。
 * @root: 宿主确认的根调用。
 * @model: 当前有效的相关模型代际。
 * @prediction: 对实际命令有效的预测引用。
 * @missing_reason: 允许无预测时的明确原因。
 * @observation: 本次操作所需独立测量的判据号。
 * @window: 提交后观察窗口，单位为当前时基的刻度。
 * @stop_window: 停止确认期限长度，超时仍须对账。
 * @interval: 持续提交的最小刻度间隔。
 * @work: 验证过的工作单引用。
 * @channel: 独立回读通道号。
 * @sensor: 独立来源的代次。
 * @executor: 实际执行实例的主体，只有它可发起本调用的子请求。
 * @required: 操作和实际参数推导出的完整资源需求及上限。
 * @grants: 依次为声明、策略、运行范围和审批许可。
 * @delegation: 此操作可向下委托的范围，空集表示不许可。
 * @command: 实际允许的命令摘要，包含映射和限幅结果。
 * @maintenance: 已独立核准保护实例的维护操作。
 * @cooperative: 当前实例支持单次协作取消。
 * @background: 具有独立后台许可。
 * @egress: 当前出口已落实目的地、用途和脱敏规则。
 * @enabled: 操作当前可用且未被撤权。
 */
struct entelea_broker_rule {
	struct entelea_call_target target;
	uint32_t kind;
	uint64_t risk, effect, flags, revision, parent, root, model;
	uint64_t prediction, missing_reason, observation, window;
	uint64_t stop_window, interval, work, channel, sensor;
	struct entelea_principal executor;
	struct entelea_broker_grant required, grants[4], delegation;
	uint8_t command[32];
	bool maintenance, cooperative, background, egress, enabled;
};

enum entelea_broker_event {
	ENTELEA_NOT_DELIVERED = 1, /* 执行方证明尚未接手 */
	ENTELEA_SUBMITTED,	/* 实际提交或持续操作的一次提交 */
	ENTELEA_READBACK,	/* 独立测量 */
	ENTELEA_RESULT,		/* 执行端成功或失败，尚未结算 */
	ENTELEA_STOPPED,	/* 工作已停止，不能推出资源已清理 */
	ENTELEA_CLEANED,	/* 已清理，附最终累计用量 */
	ENTELEA_NEXT_ITEM,	/* 执行端请求在持续授权内提交下一项 */
};

/**
 * struct entelea_broker_ref - 执行和证据共用的关联键
 * @device: 实际执行设备，不能用转发方替换。
 * @source: 所属逻辑 Broker。
 * @request: 设备内唯一的请求号。
 * @generation: 服务实例代际。
 * @writer: 签发调度许可的宿主代次，恢复时保留原值。
 */
struct entelea_broker_ref {
	uint64_t device, source, request, generation, writer;
};

/**
 * struct entelea_broker_evidence - 执行端或独立来源的有序事实
 * @ref: 证据唯一归属。
 * @sequence: 本请求内从 1 起的可信事件序号，补报使用原序号。
 * @kind: 上述事件种类。
 * @ticks: 采样或确认发生时的刻度。
 * @epoch: 原时基代次。
 * @clock_id: 原时钟域。
 * @revision: 实际提交时的映射和授权版本。
 * @command: 所关联的实际命令摘要。
 * @submission: 实际提交的事件号，供独立观测关联。
 * @channel: 可信回读通道。
 * @sensor: 回读来源代次。
 * @observation: 独立判据引用。
 * @confirmed: 独立判断通过质量、容差和全部必要条件。
 * @usage: 本次报告的累计消耗，清理后不得更改。
 * @scope: 持续操作本项的实际访问范围。
 * @result: 仅执行结果事件携带终结码。
 * @length: 成功时的有效结果长度。
 * @data: 结果副本。失败时不得返回数据。
 */
struct entelea_broker_evidence {
	struct entelea_broker_ref ref;
	uint64_t sequence;
	uint32_t kind;
	uint64_t ticks, epoch, clock_id, revision;
	uint8_t command[32];
	uint64_t submission, channel, sensor, observation;
	bool confirmed;
	struct entelea_cost usage;
	struct entelea_broker_scope scope;
	entelea_result_t result;
	size_t length;
	uint8_t data[ENTELEA_BROKER_PAYLOAD];
};

/**
 * struct entelea_broker_view - 经授权的对账结果
 * @receipt: 最新已提交回执。
 * @ref: 受理时固定的执行引用。仅有引用无法证明已经交接或实际提交。
 * @sequence: 最后一个已持久化的外部事实。
 * @submission: 最后一次实际提交的证据号，零表示未取得。
 * @usage: 已核实的累计用量。
 * @reason: 关闭原因，独立于回执的规范结果码。
 * @port_error: 本次装配最近一次执行端错误，诊断用，不参与结算。
 * @stop_error: 本次装配最近一次停止错误，独立于关权原因和查询错误。
 * @stopped: 已证实停止，或已确定没有在途执行。仅停止回音不能置位。
 * @cleaned: 已确认无待清理的执行引用，包括明确未交付的情况。
 * @released: 预留已结算，可复用额度已归还，已消耗的用量仍保留。
 * @acknowledged: 后端已确认消费结果。
 * @uncertain: 交接、停止或账本归属仍需核对。不得据此重发动作。
 * @length: 有权读取的结果字节数。
 * @data: 成功结果，不暴露执行端缓冲区地址。
 */
struct entelea_broker_view {
	struct entelea_action_receipt receipt;
	struct entelea_broker_ref ref;
	uint64_t sequence, submission;
	struct entelea_cost usage;
	entelea_result_t reason, port_error, stop_error;
	bool stopped, cleaned, released, acknowledged, uncertain;
	size_t length;
	uint8_t data[ENTELEA_BROKER_PAYLOAD];
};

enum entelea_broker_operation {
	ENTELEA_PREPARE = 1,	/* 不得执行，失败必须撤回本次准备 */
	ENTELEA_DISPATCH,	/* 只交一次。错误也不能推断未发 */
	ENTELEA_POLL,		/* 返回下一项证据或 PENDING */
	ENTELEA_INTERRUPT,	/* 按引用幂等停止，成功只表示收到 */
	ENTELEA_ACK_RESULT,	/* 持久化后幂等确认结果消费 */
	ENTELEA_COMMIT_ITEM,	/* 逐项核对并提交，响应不明只对账 */
};

/**
 * struct entelea_broker_job - 仅在调用适配器期间有效
 * @ref: 本次操作与后续证据使用的引用。
 * @proposal: 只读请求副本，异步接手须自行复制。
 * @revision: 当前授权版本，实际提交方必须与撤权串行复核。
 * @command: 已核准的实际命令摘要。
 * @sequence: 已确认的最后一项证据序号。
 * @item: 仅逐项提交时提供本次已经核对的输入。
 * @owner: 受理时由真实通道解析出的主体。预留和交接都要使用这份绑定。
 */
struct entelea_broker_job {
	struct entelea_broker_ref ref;
	const struct entelea_broker_proposal *proposal;
	uint64_t revision;
	const uint8_t *command;
	uint64_t sequence;
	const struct entelea_broker_evidence *item;
	const struct entelea_principal *owner;
};

struct entelea_broker_context;

/* 只描述受理事务能证明的事实。存疑时不得把原容量发给另一请求。 */
enum entelea_reservation_outcome {
	ENTELEA_RESERVATION_ABORTED,
	ENTELEA_RESERVATION_COMMITTED,
	ENTELEA_RESERVATION_UNCERTAIN,
};

/**
 * struct entelea_broker_runtime - 可信宿主装配，绑定期间保持有效
 * @context: 不向 App 传递的宿主上下文。
 * @writer: 由独占登记分配的非零启动代次，重启必须换代。
 * @limit: 设备总量，CPU 和内存还受原有容量配置约束。
 * @registered: 核对设备、来源和当前写入权。未知来源或旧写入者拒绝。
 * @resolve: 按真实主体、请求及目标取当前独立证据。指向的内容在
 *           下一次回调前有效，必须包含经连续性校验的当前时点。
 * @invoke: 唯一执行入口。仅轮询提供非空输出并允许 PENDING。
 *          禁止回调 Broker。准备不产生效果，失败须撤销准备。
 *          一次交接和逐项提交不重试。停止和结果确认须按引用幂等。
 *          实际提交者必须在同一授权版本下复核时限并串行提交。
 * @verify: 独立验证事件的真实来源、完整性和类型对应的证明资格。
 *          远端证据须核对执行设备而非转发方。不能只核对消息字段。
 * @reserve: 可选配对端口。仅新普通请求判权后、受理写入前调用。
 *           job 只在回调中有效。成功预留本地容量，失败自行撤回并返回
 *           负结果码。不可把请求交给后端。旧装配两个端口均为空。
 * @finish_reservation: 成功预留后同步通知一次受理写入结果。仅更新本地
 *                      记录，不可失败、阻塞或重入。引用只借用到返回。
 *                      中断漏通知或结果存疑时，按原引用核对可信账本。
 */
struct entelea_broker_runtime {
	void *context;
	uint64_t writer;
	struct entelea_cost limit;
	entelea_result_t (*registered)(void *context, uint64_t device,
				       uint64_t source, uint64_t writer);
	entelea_result_t (*resolve)(
		void *context, const struct entelea_principal *owner,
		const struct entelea_broker_proposal *proposal,
		struct entelea_broker_context *current,
		struct entelea_broker_rule *rule);
	entelea_result_t (*invoke)(void *context, uint32_t operation,
				   const struct entelea_broker_job *job,
				   struct entelea_broker_evidence *out);
	entelea_result_t (*verify)(
		void *context, const struct entelea_broker_evidence *evidence);
	entelea_result_t (*reserve)(void *context,
				     const struct entelea_broker_job *job);
	void (*finish_reservation)(void *context,
				   const struct entelea_broker_ref *ref,
				   enum entelea_reservation_outcome outcome);
};

/**
 * struct entelea_broker_ticket - 仅代表已排队
 * @writer: 宿主启动代次，不能跨重启使用。
 * @number: 本轮非零序号，耗尽后拒绝入队。
 */
struct entelea_broker_ticket {
	uint64_t writer, number;
};

#endif /* ENTELEA_BROKER_RUNTIME_H */
