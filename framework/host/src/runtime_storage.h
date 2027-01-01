/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_RUNTIME_STORAGE_H
#define ENTELEA_RUNTIME_STORAGE_H

#include "host_lifecycle.h"

#include <entelea/broker.h>
#include <entelea/host_runtime.h>

/* UCRT64 装配上限。记录数包含等待消费的结果，执行数只算未释放的工作。 */
#define ENTELEA_LOCAL_SLOTS 4
#define ENTELEA_LOCAL_WORKERS 3
#define ENTELEA_LOCAL_BYTES 256
#define ENTELEA_LOCAL_OPERATIONS 16

/**
 * struct entelea_local_operation - 可信启动表中的纯计算
 * @id: 非零本地操作号。不能解释为动作、函数地址或外部服务号。
 * @resource: 实际共用的执行资源编号，同号操作共享并发上限。
 * @limit: 该资源允许同时借出多少份输入。同号必须给出相同上限。
 * @input_min: 输入下界，单位为字节，零允许空输入。
 * @input_max: 输入上界，含端点。
 * @output_min: 成功结果的最小字节数。
 * @output_max: 成功结果的最大字节数，须能放入槽内。
 * @brief: 可信装配已核实操作成本，允许使用短时预留。
 */
struct entelea_local_operation {
	uint32_t id;
	uint32_t resource;
	size_t limit;
	size_t input_min, input_max;
	size_t output_min, output_max;
	bool brief;
};

/**
 * struct entelea_local_report - 一次轮询取得的完整快照
 * @facts: 沿用 M2 的标识、执行次数、终态和释放证明。单字节 value
 *         留给 M2，本接口只从 data 取值。
 * @length: 有效结果字节数，待定或失败必须为零。
 * @data: 由执行端写入的副本，回调返回后不得再访问报告地址。
 */
struct entelea_local_report {
	struct entelea_task_report facts;
	size_t length;
	uint8_t data[ENTELEA_LOCAL_BYTES];
};

/**
 * struct entelea_host_route - 私有通道已核实的排队资格
 * @channel: 从实际入口取得的通道，整个绑定期内不得换绑或复用。
 * @identity: 与通道一起核实的主体绑定。取票及受理还会重新核实。
 * @target: 可信目录中的完整目标，含实例代际和操作语义。
 * @kind: 登记的入口类别。
 * @request: 子调用须绑定具体请求。独立短时操作可填零匹配该入口。
 * @parent: 非零表示宿主核实的直接父项，优先计入子调用组。
 * @root: 与直接父项配套的根请求号。
 * @brief: 允许使用短时票据。子调用即使有此资格也只计入一组。
 */
struct entelea_host_route {
	const struct entelea_identity_channel *channel;
	const struct entelea_identity_binding *identity;
	struct entelea_call_target target;
	uint32_t kind;
	uint64_t request, parent, root;
	bool brief;
};

/**
 * struct entelea_runtime_config - 调用方独占的可信装配
 * @source: 本地时钟，读取须有界且不可重入。动作端独立核实时基。
 * @current: 当前映射，借用至解绑。仅在本地调用之间串行更新。
 * @record: 本地诊断，独占到关闭。读取统计或弹出事件须与本地访问串行。
 * @operations: 只读纯计算表。所有操作只允许访问已复制的数据。
 * @count: 表内有效项数。表及下方通道绑定借用至成功解绑。
 * @workers: 独立可用的本地执行位置数，普通与短时各至多用两个。
 * @routes: 本地票据资格表。空表仍保留两种机会，不默认授予资格。
 * @route_count: 资格数，最多与普通请求索引一样多。
 * @storage: 账本与后端端口。runtime 提供真实登记、解析、执行和
 *           验证，宿主复制端口后接入适配器。不得预填 host。
 * @action_capacity: 后端为普通执行引用保留的独立位置，含清理中任务。
 * @context: 下列回调借用的上下文。两条路径可能并行，须隔离可变数据。
 * @attach: 按已登记代次独占接入。先隔离旧写入、核清遗留本地引用。
 *          失败自行撤销接入。成功后仅 detach 可解除。
 * @detach: 幂等解除，未确认时保留上下文和全部依赖。
 * @handoff: 只交一次。输入借到可信释放，唯有 E_NOT_SENT 明确未接手。
 * @poll: 按原标识查完整报告。待定写入报告，不能用回调返回码表达。
 * @stop: 幂等停止，成功只说明收到，仍须核实释放。
 * @sync: 后端对照独立记录和提交下界，只清除已持久确认的事实。
 *        重建时拒绝缺失记录、写入者冲突和回退。失败保留待核实事实。
 *
 * 端口只在调用内借用结构参数，禁止重入。异步工作必须复制参数或
 * 遵守上面的输入寿命。执行端在实际提交边界串行核实期限和授权版本。
 */
struct entelea_runtime_config {
	const entelea_clock_t *source;
	const struct entelea_timebase *current;
	struct entelea_host_diagnostic_record *record;
	const struct entelea_local_operation *operations;
	size_t count;
	size_t workers;
	const struct entelea_host_route *routes;
	size_t route_count;
	struct entelea_broker_storage storage;
	size_t action_capacity;
	void *context;
	entelea_result_t (*attach)(void *context, uint64_t generation);
	entelea_result_t (*detach)(void *context);
	entelea_result_t (*handoff)(void *context,
				    struct entelea_task_id task_id,
				    uint32_t operation_id,
				    struct entelea_task_input input);
	entelea_result_t (*poll)(void *context, struct entelea_task_id task_id,
				 struct entelea_local_report *out);
	entelea_result_t (*stop)(void *context, struct entelea_task_id task_id);
	entelea_result_t (*sync)(
		void *context, const struct entelea_broker_progress *progress);
};

/**
 * struct entelea_local_slot - 本地任务在宿主内的固定地址记录
 * @id: sequence 为零表示空闲。复用同一位置时必须分配新序号。
 * @operation: 从只读登记表借用到回收，决定资源配额及调度资格。
 * @task: 独立保存调用方结论、执行证据和消费状态，沿用单槽规则。
 * @size: 入队时复制的输入字节数，允许为零。
 * @length: 执行端首次可信成功报告中的结果长度，可能晚于本地超时。
 * @input: 交接后可能仍被执行端引用，未释放前禁止移动或重用。
 * @output: 保存执行端结果，供重复报告比对。仅调用方成功时允许读出。
 *
 * 只有结果已消费或放弃、输入已释放且无待合并回调时才可清空。
 */
struct entelea_local_slot {
	struct entelea_task_id id;
	const struct entelea_local_operation *operation;
	struct entelea_host_task task;
	size_t size, length;
	uint8_t input[ENTELEA_LOCAL_BYTES];
	uint8_t output[ENTELEA_LOCAL_BYTES];
};

enum entelea_local_call {
	ENTELEA_LOCAL_IDLE,
	ENTELEA_LOCAL_HANDOFF,
	ENTELEA_LOCAL_POLL,
	ENTELEA_LOCAL_STOP,
};

/**
 * struct entelea_local_reply - 跨越入口锁的一次本地调用
 * @call: 正在调用或等待合并的端口。IDLE 表示没有未结调用。
 * @id: 发出调用时的完整标识，重新取锁后按此查找原任务。
 * @status: 回调的接口结果，不能用它替代任务结论。
 * @observed: 交接前采到的实际时点，未采样时为全零。
 * @report: 仅成功轮询时才可使用，仍须核对标识、执行次数和释放状态。
 *
 * 只由本地推进者写。重取锁失败时原样留存，下一轮先合并再发新调用。
 */
struct entelea_local_reply {
	enum entelea_local_call call;
	struct entelea_task_id id;
	entelea_result_t status;
	entelea_instant_t observed;
	struct entelea_local_report report;
};

/**
 * struct entelea_action_work - 一个受控动作的执行端进度
 * @ref: 包括原写入代次的执行引用，request 为零表示空位。
 * @proposal: 不可变参数副本，避免异步端保留 Broker 临时视图。
 * @evidence: 最近一份尚待持久确认的事实，原来源须保留到 sync。
 * @command: 与许可绑定的实际命令摘要，不接受调用方自行替换。
 * @revision: 准备时核准的授权版本，后续交接不得换版。
 * @sequence: 已见的持久证据下界，拒绝回退。
 * @item: 持续操作上次尝试提交的许可序号，应答丢失也不回退。
 * @prepared: 无效果的准备成功，仍待再次核权。
 * @attempted: 已消耗唯一交接机会，接手不明也不复位。
 * @interrupted: 停止端口已收到请求，不据此推断已停止。
 * @acknowledged: 确认回音已到，仍须等 Broker 持久化后再归还。
 */
struct entelea_action_work {
	struct entelea_broker_ref ref;
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;	/* 尚待落账的事实 */
	uint8_t command[32];
	uint64_t revision, sequence, item;	/* 许可、落账、逐项尝试 */
	bool prepared, attempted, interrupted, acknowledged;
};

/**
 * struct entelea_host_runtime - 可信宿主私有存储，首次使用为 {0}
 * @gate: 保护短暂的入口判定、槽状态与新工作发布，争用不等待。
 * @local: 本地推进权，释放 gate 调用计算端时仍然持有。
 * @actions: 动作端独占权，防止恢复或解绑与动作调用交叠。
 * @admin: 启动与关闭串行，不能同时拆装同一资源。
 * @closing: 与 Broker 共用的关停决定。
 * @state: 装配状态，清理受阻期间不再开放入口。
 * @config: 配置副本，指向的借用对象由调用方保活。
 * @clock: 仅本地任务使用的连续采样记录。
 * @diagnostics: 仅本地路径修改，普通事件丢失不影响关键事实。
 * @generation: 由独占登记提供，防止进程重建导致本地旧号复用。
 * @sequence: 本次启动最后发布的本地任务号。
 * @slots: 所有本地操作共用的固定地址存储。
 * @reply: 一次未合并的本地回调，调用中或归并前均禁止解绑。
 * @broker: 本装配独占的 Broker，宿主只调用接口。
 * @binding: 可信排队和关闭协作，身份由对象地址绑定。
 * @backend: 启动时复制的原始可信端口，避免运行中被替换。
 * @ports: 适配后的 Broker 回调，实际执行仍经 backend。
 * @storage: 地址稳定的账本绑定，恢复时不得切换设备或介质。
 * @work: 按五项执行引用关联，位置与请求号无关。
 * @pending: 上次快照仍有未决票据或未释放的工作。
 * @restricted: 对账受阻，暂停普通交接。账本隔离还须显式恢复。
 * @attached: 已接入后端，只有成功解除才清零。
 */
struct entelea_host_runtime {
	atomic_bool gate, local, actions, admin, closing;
	atomic_int state;
	struct entelea_runtime_config config;
	struct entelea_host_clock clock;
	struct entelea_host_diagnostics diagnostics;
	uint64_t generation, sequence;
	struct entelea_local_slot slots[ENTELEA_LOCAL_SLOTS];
	struct entelea_local_reply reply;
	struct entelea_broker broker;
	struct entelea_broker_host binding;
	struct entelea_broker_runtime backend, ports;
	struct entelea_broker_storage storage;
	struct entelea_action_work work[ENTELEA_BROKER_CAPACITY];
	bool pending, restricted, attached;
};

#endif /* ENTELEA_RUNTIME_STORAGE_H */
