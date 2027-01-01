/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_BROKER_H
#define ENTELEA_BROKER_H

#include <stdatomic.h>

#include <entelea/action_envelope.h>
#include <entelea/action_receipt.h>
#include <entelea/app_discovery.h>
#include <entelea/journal.h>
#include <entelea/broker_runtime.h>

/*
 * 普通请求和控制请求分别计数。控制索引独立保留，
 * 普通索引耗尽时仍可为取消操作建立自己的回执。
 */
#define ENTELEA_BROKER_CONTROLS 2
#define ENTELEA_BROKER_TOTAL (ENTELEA_BROKER_CAPACITY + ENTELEA_BROKER_CONTROLS)

/* 本机离线场景不淘汰已受理请求。容量耗尽显式拒绝。 */
#define ENTELEA_BROKER_CAPACITY 8

/**
 * struct entelea_resource_grant - 一个来源对本次操作的完整资源约束
 * @resources: 已核验的两项资源、访问方式、对象限制及版本。
 * @limit: 两项预算的上限。任何一个来源拒绝就不能使用该资源。
 */
struct entelea_resource_grant {
	struct entelea_resource_request resources[ENTELEA_CALL_RESOURCES];
	struct entelea_call_budget limit;
};

/**
 * struct entelea_broker_policy - 可信宿主为实际主体与操作取得的策略
 * @principal: 本轮规则所属的主体和安全版本。不能从请求中构造。
 * @can_query: 当前是否可读取自己的受理记录，也约束原样重投。
 * @key_id: 当前认证通道使用的凭据号，不是凭据版本号。
 * @auth_digest: 本地验证后的认证上下文摘要。
 * @scope_digest: 当前完整授权范围的摘要，必须与声明一致。
 * @profile: 允许的本地执行配置。
 * @profile_epoch: 当前配置代次，切换后拒绝旧请求。
 * @permissions_id: 可信声明所属权限定义，须匹配运行包。
 * @budget_id: 可信声明所属预算定义，须匹配运行包。
 * @manifest: 交付时核实的声明允许的资源。
 * @policy: 当前安全策略给出的约束。
 * @scope: 本次运行范围给出的约束。
 */
struct entelea_broker_policy {
	struct entelea_principal principal;
	bool can_query;
	uint64_t key_id;
	uint8_t auth_digest[32];
	uint8_t scope_digest[32];
	uint64_t profile;
	uint64_t profile_epoch;
	uint64_t permissions_id;
	uint64_t budget_id;
	struct entelea_resource_grant manifest;
	struct entelea_resource_grant policy;
	struct entelea_resource_grant scope;
};

/**
 * struct entelea_broker_approval - 独立核实的单次审批与许可
 * @principal: 审批覆盖的主体、调用实例及安全版本。
 * @approval: 宿主查到的审批记录号。
 * @permit: 该审批下有效的许可号，不能拼接另一份审批。
 * @active: 审批和许可均有效、未撤销且适用于本机本次操作。
 * @call_digest: 对完整规范调用取摘要，覆盖目标、参数、预算和时限。
 * @expires: 两项依据中较早的截止时点，等于它时已失效。
 * @timebase: 解释审批过期时点的原时基，须与当前可信映射相容。
 */
struct entelea_broker_approval {
	struct entelea_principal principal;
	uint64_t approval;
	uint64_t permit;
	bool active;
	uint8_t call_digest[32];
	entelea_instant_t expires;
	struct entelea_timebase timebase;
};

/**
 * struct entelea_broker_context - 本次可信调用上下文，禁止从消息还原
 * @source_id: 宿主核实的本次逻辑 Broker 来源，不是 App 编号。
 * @channel: 接收消息的私有通道。
 * @identity: 安全服务的当前主体登记。
 * @apps: 只读操作的登记表。
 * @current: 当前运行端、交付资格和已核对连续性的同一时刻。
 * @requirements: 对实际目标和触觉样本的独立要求，含平台摘要接口。
 * @policy: 针对当前主体、目标和范围装配的规则。
 * @approval: 新受理和运行中复核所需的独立审批，查询历史回执不依赖它。
 * @adapter_available: 当前已确认有对应适配器。实际交接另由 step 推进。
 *
 * 调用方提供的上下文及其指针只在本次调用内借用。排队只复制主体
 * 和提案。后续推进通过运行时重新取得通道、许可和当前时点。
 */
struct entelea_broker_context {
	uint64_t source_id;
	const struct entelea_identity_channel *channel;
	const struct entelea_identity_binding *identity;
	const struct entelea_app_registry *apps;
	const struct entelea_app_context *current;
	const struct entelea_call_requirements *requirements;
	const struct entelea_broker_policy *policy;
	const struct entelea_broker_approval *approval;
	bool adapter_available;
};

/* 仅用于内存票据容量。控制请求沿用独立队列，不参与此分类。 */
enum entelea_queue_group {
	ENTELEA_QUEUE_GENERAL,
	ENTELEA_QUEUE_SHORT,
	ENTELEA_QUEUE_CHILD,
};

/**
 * struct entelea_broker_host - 可选的可信宿主绑定
 * @closing: 两条推进路径共用的关停标记，宿主只在新装配时复位。
 * @paused: 同一动作推进者在证据对账受阻时置位，暂停新许可，保留停止。
 * @classify: 只查宿主本地的不可变通道绑定，不得访问介质或重入。
 *            传入 runtime 的上下文及已核实的主体。分类不签发许可。
 */
struct entelea_broker_host {
	const atomic_bool *closing;
	const bool *paused;
	enum entelea_queue_group (*classify)(
		void *context, const struct entelea_broker_context *caller,
		const struct entelea_principal *owner,
		const struct entelea_broker_proposal *proposal);
};

/**
 * struct entelea_broker_storage - 可信宿主为单个逻辑 Broker 绑定的介质
 * @device_id: 执行设备。该设备内一个独占写入者维护请求号及键索引。
 * @source_id: 该账本登记的非零逻辑来源，重建后不变。
 * @slots: 普通调度槽总数。每个未释放的普通请求占一槽，含子请求。
 * @capacity: CPU 和内存总额度，均为正数。
 * @journal: 独占的受保护双副本账本，包含同笔关键审计事件。
 * @runtime: 可信操作端口。空指针保留只读受理模式，不能派发。
 * @host: 可选宿主协作。为空时维持原排队和推进规则。
 *
 * 配置、回调和介质在绑定期间地址及含义不变。重建前须停止旧写入者。
 */
struct entelea_broker_storage {
	uint64_t device_id;
	uint64_t source_id;
	size_t slots;
	struct entelea_call_budget capacity;
	const struct entelea_journal *journal;
	const struct entelea_broker_runtime *runtime;
	const struct entelea_broker_host *host;
};

/**
 * struct entelea_admission_entry - 一笔已提交的受理与预留
 * @receipt: 最后一次可靠提交的五字段回执。
 * @owner: 本次实际授权的主体快照，保护历史查询。
 * @call: 格式 1 完整调用。格式 2 只在此保留公共索引使用的去重键。
 * @observed: 最近一次核实的本机时点。
 * @timebase: 当时可信映射，恢复不重解释旧刻度。
 * @proposal: 受理时的完整提案，旧记录按原字节导入。
 * @view: 对账状态，可能含待回读的结果。公开副本须经 inspect 裁剪。
 * @digest: 规范调用摘要，关联后续审计事件。
 * @command: 核准的实际命令摘要。
 * @last: 最后采信的证据摘要，识别重复与换绑。
 * @revision: 操作与授权快照代次。
 * @channel: 登记的独立观察通道。
 * @sensor: 观察源或校准代次。
 * @window: 观察窗口长度。
 * @stop_window: 停止确认窗口长度。
 * @interval: 连续提交最短间隔。
 * @born: 受理刻度，用于排除早于调用的证据。
 * @missing: 可选预测缺失原因。
 * @submitted_at: 最近提交刻度。
 * @closing_at: 关闭新提交权的刻度。
 * @item: 最近消费的逐项提交许可序号。
 * @item_at: 逐项许可的生效刻度，提交证据不得早于此时。
 * @reserved: 已核准的累计消耗上界，未收到证据前仍占用。
 * @done: 执行端已提供结果。
 * @confirmed: 当前提交的独立效果判据已经满足。
 * @interrupted: 本次启动已收到停止请求回音。
 * @restored: 恢复得到的请求，禁止重新交接。
 * @legacy: 旧账本中缺少代次的记录，只允许对账。
 * @cooperative: 受理时登记的单次取消能力。
 * @disputed: 受理与执行证据矛盾，禁止派发及无效果取消，等待核查。
 */
struct entelea_admission_entry {
	struct entelea_action_receipt receipt;
	struct entelea_principal owner;
	struct entelea_action_envelope call;
	entelea_instant_t observed;
	struct entelea_timebase timebase;
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	uint8_t digest[32], command[32], last[32];
	uint64_t revision, channel, sensor, window, stop_window, interval;
	uint64_t born, missing, submitted_at, closing_at, item, item_at;
	struct entelea_cost reserved;
	bool done, confirmed, interrupted, restored, legacy, cooperative;
	bool disputed;
};

/**
 * struct entelea_broker_pending - 排队项只保存值，不保留宿主通道指针
 * @group: 可信装配选定的排队组，领取或重建前一直占用。
 * @number: 本次启动签发的队号，零代表空位。
 * @owner: 实际入队主体，用于重新判权和领取。
 * @proposal: 独立的提案副本。
 * @status: 等待判定时为 PENDING，已判定时保存准入返回码。
 * @receipt: 判定成功时保存当时已提交的回执副本。
 * @replay: 命中原调用时置位，领取不再次执行。
 */
struct entelea_broker_pending {
	enum entelea_queue_group group;
	uint64_t number;
	struct entelea_principal owner;
	struct entelea_broker_proposal proposal;
	entelea_result_t status;
	struct entelea_action_receipt receipt;
	bool replay;
};

/**
 * struct entelea_broker - 受理服务本地索引，首次使用以 { 0 } 初始化
 * @busy: 串行保护队列、索引、回执与额度。争用直接返回，不等待。
 * @storage: 已绑定的独占介质。首次使用必须先恢复，即使是空账本。
 * @blocked: 恢复未核清或提交结果不明时关闭新受理。
 * @count: 已核清的唯一请求数，不含中间分段和进展记录。
 * @committed_floor: 本服务已确认的提交条数下界。恢复失败不能降低
 *                   下界，否则下一轮会把丢失的已确认记录误当空闲。
 * @storage_failures: 本服务受理写入及恢复故障次数，饱和后保持最大值。
 *                    仅用于诊断，不作为提交或回收依据。
 * @held_slots: 占用下界，含提交不明的暂留项。受限期间不可用于分配。
 * @held: CPU 已用量和预留量之和，以及当前内存预留。
 * @charged: 所有根请求的预留和已消耗量，子请求从直接父级分配。
 * @writer: 本次恢复取得的写入代次。切换代次必须重新恢复。
 * @serial: 排队凭据高水位，不因恢复而回退。
 * @queue: 普通和控制队列，已判定项保留到领取。
 * @entries: 按受理顺序建立索引，已提交的后续事件更新对应条目。
 *
 * 该结构由宿主提供存储。首次使用前清零，使用期间禁止复制或绕过
 * 公共接口读写内部条目。回调运行期间仍处于独占区，不允许重入。
 */
struct entelea_broker {
	atomic_bool busy;
	const struct entelea_broker_storage *storage;
	bool blocked;
	size_t count;
	size_t committed_floor;
	uint64_t storage_failures;
	size_t held_slots;
	struct entelea_call_budget held;
	struct entelea_cost charged;
	uint64_t writer, serial;
	struct entelea_broker_pending queue[ENTELEA_BROKER_QUEUE +
					    ENTELEA_BROKER_CONTROLS];
	struct entelea_admission_entry entries[ENTELEA_BROKER_TOTAL];
};

/**
 * struct entelea_admission - 成功时交还的受理结果
 * @receipt: 已提交的原回执副本。受理没有交出执行权。
 * @replay: 原请求且所有绑定相同为真，不重复预留。
 */
struct entelea_admission {
	struct entelea_action_receipt receipt;
	bool replay;
};

/**
 * entelea_broker_admit() - 核实并提交一次只读受理
 * @broker: 已恢复的服务。串行或并发调用均不等待已有写入者。
 * @context: 可信宿主的当前依据，整个调用内稳定。
 * @envelope: 调用期间只读借用，不持有外部地址。
 * @out: 独立结果副本，失败保持原值，不能凭失败推断提交状态。
 *
 * Return: 成功为 ENTELEA_OK。额度或并发争用为 ENTELEA_E_BUSY，
 * 账本满为 ENTELEA_E_NOMEM，换绑为 ENTELEA_E_CONFLICT。其余沿用
 * 合同、判权和存储错误。提交不明保留暂留额度直至恢复。
 */
entelea_result_t
entelea_broker_admit(struct entelea_broker *broker,
		     const struct entelea_broker_context *context,
		     const struct entelea_action_envelope *envelope,
		     struct entelea_admission *out);

/**
 * entelea_broker_query() - 仅查询授权主体自己的已提交记录
 * @broker: 已绑定服务，遵守与受理相同的互斥规则。
 * @context: 借用当前身份与查询策略，不要求 App 仍在线。
 * @request_id: 本设备内的非零请求号。
 * @out: 独立回执副本，失败保持不变。
 *
 * Return: 成功为 ENTELEA_OK，无权或查不到本人的记录均为
 * ENTELEA_E_PERM。未核清的记录不作为已受理结果返回。
 */
entelea_result_t
entelea_broker_query(struct entelea_broker *broker,
		     const struct entelea_broker_context *context,
		     uint64_t request_id, struct entelea_action_receipt *out);

/**
 * entelea_broker_recover() - 从独占账本重建索引及预留
 * @broker: 首次启动或待核实的服务。禁止复制正在使用的服务。
 * @storage: 提供首轮绑定的原对象。地址和引用的后端在使用期保持稳定。
 *
 * 首次调用前将服务置零。已绑定服务按对象地址核实 storage，不能用字段
 * 相同的临时副本换绑。调用可能读取介质并重建索引和占用量，禁止持有
 * 指向旧索引的地址。提交应答不明时，须据原请求号核实结果。
 *
 * Return: 参数非法返回 ENTELEA_E_INVALID，争用返回 ENTELEA_E_BUSY。
 * 成功为 ENTELEA_OK。损坏返回 ENTELEA_E_CORRUPT，归属、
 * 副本或重复记录冲突返回 ENTELEA_E_CONFLICT。重建失败保持受限，
 * 只允许查询已核清的记录，不重放任何操作。
 */
entelea_result_t
entelea_broker_recover(struct entelea_broker *broker,
		       const struct entelea_broker_storage *storage);

/**
 * entelea_broker_decode() - 解码完整提案，不作授权
 * @data: 只读的确定性 CBOR 消息。
 * @size: 消息的实际字节数。
 * @out: 成功写入独立副本，失败保持原值。
 *
 * 只接受完整只读消息或完整通用提案。解析时复制参数，不保留指向
 * 输入缓冲区的地址。成功解码后仍需提交，才能核对身份、许可和额度。
 *
 * Return: 成功返回 ENTELEA_OK。片段和错误编码返回 ENTELEA_E_INVALID，
 * 未知正版本返回 ENTELEA_E_UNSUPPORTED，超出通用容量返回 ENTELEA_E_RANGE。
 */
entelea_result_t
entelea_broker_decode(const uint8_t *data,
		      size_t size,
		      struct entelea_broker_proposal *out);

/**
 * entelea_broker_submit() - 同步核验并提交受理记录
 * @broker: 独占装配的本机服务，争用直接返回忙。
 * @context: 当前可信通道和查询资格。
 * @proposal: 只借用本次调用期间的提案。
 * @out: 成功写入独立副本，失败保持原值。
 *
 * 写入成功后返回受理回执。重投只返回原请求当前回执，不能据此
 * 重新调度。写入应答不明时保留暂占，应按原请求号恢复对账。
 *
 * Return: 受理或重投返回 ENTELEA_OK。换绑返回 ENTELEA_E_CONFLICT，
 * 缺执行额度返回 ENTELEA_E_BUSY，索引或记录空间不足返回 ENTELEA_E_NOMEM。
 */
entelea_result_t
entelea_broker_submit(struct entelea_broker *broker,
		      const struct entelea_broker_context *context,
		      const struct entelea_broker_proposal *proposal,
		      struct entelea_admission *out);

/**
 * entelea_broker_enqueue() - 有界复制提案，不访问介质或执行端
 * @broker: 独占装配的本机服务，争用直接返回忙。
 * @context: 当前可信通道和查询资格。
 * @proposal: 只借用本次调用期间的提案。
 * @ticket: 成功写入独立副本，失败保持原值。
 *
 * 只复制提案和调用者身份，不读取账本或调用执行端。凭据只用于
 * 领取本次排队的判定，不能代替已提交回执。恢复后须按请求号对账。
 *
 * Return: 排队成功返回 ENTELEA_OK，争用或队满返回 ENTELEA_E_BUSY，
 * 本轮编号已耗尽返回 ENTELEA_E_RANGE。写入代次不符返回 ENTELEA_E_STALE，
 * 隔离或关闭返回 ENTELEA_E_STATE。其余沿用提案、身份及绑定核对错误。
 */
entelea_result_t
entelea_broker_enqueue(struct entelea_broker *broker,
		       const struct entelea_broker_context *context,
		       const struct entelea_broker_proposal *proposal,
		       struct entelea_broker_ticket *ticket);

/**
 * entelea_broker_take() - 领取排队判定，已决项只消费一次
 * @broker: 独占装配的本机服务，争用直接返回忙。
 * @context: 当前可信通道和查询资格。
 * @ticket: 同一启动代次的排队凭据。
 * @out: 成功写入独立副本，失败保持原值。
 *
 * 主体与凭据核对通过后，领取成功或明确拒绝都会释放排队位。
 * 未决时保留原排队项。若需了解受理后的状态，按请求号另行查询。
 *
 * Return: 未决返回 ENTELEA_PENDING，已决返回受理时的接口结果，
 * 凭据过期或已被领取返回 ENTELEA_E_STALE。空参数或零票号返回
 * ENTELEA_E_INVALID，争用返回 ENTELEA_E_BUSY。身份或绑定检查不通过
 * 时保留排队项，其他主体不能替原主体领取或丢弃判定。
 */
entelea_result_t
entelea_broker_take(struct entelea_broker *broker,
		    const struct entelea_broker_context *context,
		    struct entelea_broker_ticket ticket,
		    struct entelea_admission *out);

/**
 * entelea_broker_step() - 推进一轮控制、证据、清理及调度
 * @broker: 独占装配的本机服务，争用直接返回忙。
 *
 * 每轮先接纳至多一个控制提案，再推进在途请求和清理，最后处理
 * 至多一个普通提案和一次新交接。已恢复的请求只对账，不重新交接。
 *
 * Return: 有进展且无错误返回 ENTELEA_OK，无进展返回 ENTELEA_E_UNAVAILABLE。
 * 空指针返回 ENTELEA_E_INVALID，争用返回 ENTELEA_E_BUSY。
 * 多个错误优先报告提交异常。即使返回错误，仍可能已处理其他请求。
 * 动作本身的结果须另行查询，禁止据此重复交接。
 */
entelea_result_t
entelea_broker_step(struct entelea_broker *broker);

/**
 * entelea_broker_inspect() - 领取主体有权访问的当前结果副本
 * @broker: 独占装配的本机服务，争用直接返回忙。
 * @context: 当前可信通道和查询资格。
 * @request_id: 当前设备内的非零请求号。
 * @out: 成功写入独立副本，失败保持原值。
 *
 * 仅成功终态且凭据和授权范围仍匹配时交付结果字节。其他可查询
 * 状态仍返回回执和对账信息，但清零结果长度和整个数据区。
 *
 * Return: 成功读取副本返回 ENTELEA_OK，动作仍可处于执行中。
 * 未知或他人请求统一返回 ENTELEA_E_PERM。
 */
entelea_result_t
entelea_broker_inspect(struct entelea_broker *broker,
		       const struct entelea_broker_context *context,
		       uint64_t request_id,
		       struct entelea_broker_view *out);

/**
 * entelea_broker_cancel() - 受理具有独立审批的单次取消
 * @broker: 独占装配的本机服务，争用直接返回忙。
 * @context: 当前可信通道和查询资格。
 * @proposal: 只借用本次调用期间的提案。
 * @out: 成功写入独立副本，失败保持原值。
 *
 * 使用独立的系统请求号和去重键，指明原请求、来源与实例代际。
 * 取消回执等待原任务停止证明。已发生的外部效果不会因此撤销。
 *
 * Return: 受理或重投返回 ENTELEA_OK。目标不支持协作取消时返回
 * ENTELEA_E_UNSUPPORTED，不会自动改成停止整个实例。
 */
entelea_result_t
entelea_broker_cancel(struct entelea_broker *broker,
		      const struct entelea_broker_context *context,
		      const struct entelea_broker_proposal *proposal,
		      struct entelea_admission *out);

/**
 * entelea_broker_reconcile() - 核实独立证据并与原操作对账
 * @broker: 独占装配的本机服务，争用直接返回忙。
 * @context: 宿主选择的来源。证据的真实性与资格由 verify 独立核验。
 * @evidence: 仍须独立验真的原始事件。
 *
 * 调用期间只读借用证据。逐项提交许可、新执行事实和迟到清理
 * 均须关联原执行引用。已定的调用方终态不能被迟到成功覆盖。
 *
 * Return: 新证据已采信或最近证据原样重放通常返回 ENTELEA_OK。
 * 更早序号返回 ENTELEA_E_STALE，矛盾证据返回 ENTELEA_E_CONFLICT。
 * 同轮还可能报告关权、停止或写入错误，应查询原请求确认实际状态。
 */
entelea_result_t
entelea_broker_reconcile(struct entelea_broker *broker,
			 const struct entelea_broker_context *context,
			 const struct entelea_broker_evidence *evidence);

/**
 * struct entelea_broker_position - 供原执行端核对的持久进展
 * @ref: 原执行引用，恢复时仍含原写入代次。
 * @sequence: 已落账的最后一份事实，之前的事实才可退出待交付集合。
 * @acknowledged: 结果消费确认已落账。
 * @released: 执行端清理和消费要求均已满足。
 */
struct entelea_broker_position {
	struct entelea_broker_ref ref;
	uint64_t sequence;
	bool acknowledged;
	bool released;
};

/**
 * struct entelea_broker_progress - 仅供独占装配使用的只读快照
 * @floor: 已确认的账本记录数，重建时不得倒退。
 * @count: 下方有效普通引用数量，含已释放的历史记录。
 * @positions: 不含提案参数和结果字节。控制操作无外部执行引用。
 * @pending: 仍有待判定票据或未释放的请求，关闭不得解绑。
 */
struct entelea_broker_progress {
	size_t floor;
	size_t count;
	struct entelea_broker_position positions[ENTELEA_BROKER_CAPACITY];
	bool pending;
};

/**
 * entelea_broker_progress() - 固定本轮成功提交的证据下界
 * @broker: 已恢复的服务。
 * @host: 原绑定对象，仅可信宿主持有，不能通过请求提供。
 * @out: 成功才写入独立快照。失败时执行端继续保留原事实。
 *
 * 与记录发布共用独占权。读取快照不推进任务，也不代替执行端确认。
 * 由原后端按完整执行引用核对各自序号，不能把其他请求的提交下界
 * 当成本任务的释放证明。
 *
 * Return: 参数无效、争用、绑定不符或隔离分别返回 E_INVALID、
 * E_BUSY、E_PERM、E_STATE。成功返回 ENTELEA_OK。
 */
entelea_result_t
entelea_broker_progress(struct entelea_broker *broker,
			const struct entelea_broker_host *host,
			struct entelea_broker_progress *out);

#endif /* ENTELEA_BROKER_H */
