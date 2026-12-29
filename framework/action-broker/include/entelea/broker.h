/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_BROKER_H
#define ENTELEA_BROKER_H

#include <stdatomic.h>

#include <entelea/action_envelope.h>
#include <entelea/action_receipt.h>
#include <entelea/app_discovery.h>
#include <entelea/journal.h>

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
 * @active: 审批和许可均有效、未撤销且适用于本机只读操作。
 * @call_digest: 对完整规范调用取摘要，覆盖目标、参数、预算和时限。
 * @expires: 两项依据中较早的截止时点，等于它时已失效。
 * @timebase: 审批时固定的时基，本批请求期限也使用该时基。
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
 * @approval: 已独立核实的审批与许可，仅新受理使用。
 * @adapter_available: 已核实存在对应适配器。本批不交给它执行。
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

/**
 * struct entelea_broker_storage - 可信宿主为单个逻辑 Broker 绑定的介质
 * @device_id: 执行设备。该设备内一个独占写入者维护请求号及键索引。
 * @source_id: 该账本登记的非零逻辑来源，重建后不变。
 * @slots: 当前可预留调度槽总数，每次受理占一个。
 * @capacity: CPU 和内存总额度，均为正数。
 * @journal: 独占的受保护双副本账本，包含同笔关键审计事件。
 *
 * 配置、回调和介质在绑定期间地址及含义不变。重建前须停止旧写入者。
 */
struct entelea_broker_storage {
	uint64_t device_id;
	uint64_t source_id;
	size_t slots;
	struct entelea_call_budget capacity;
	const struct entelea_journal *journal;
};

/**
 * struct entelea_admission_entry - 一笔已提交的受理与预留
 * @receipt: 唯一初始回执，保持 ACCEPTED，不能由审计推断。
 * @owner: 本次实际授权的主体快照，保护历史查询。
 * @call: 已核验的调用副本，含去重键及两项预留量。
 * @observed: 受理时核对的本地时点。
 * @timebase: 当时可信映射，恢复不重解释旧刻度。
 */
struct entelea_admission_entry {
	struct entelea_action_receipt receipt;
	struct entelea_principal owner;
	struct entelea_action_envelope call;
	entelea_instant_t observed;
	struct entelea_timebase timebase;
};

/**
 * struct entelea_broker - 受理服务本地索引，首次使用以 { 0 } 初始化
 * @busy: 互斥保护恢复、查询和整次准入。争用直接返回，不等待后端。
 * @storage: 已绑定的独占介质。首次使用必须先恢复，即使是空账本。
 * @blocked: 恢复未核清或提交结果不明时关闭新受理。
 * @count: 已核实的连续记录数。只有这些记录可按授权查询。
 * @committed_floor: 本服务已确认的提交条数下界。恢复失败不能降低
 *                   下界，否则下一轮会把丢失的已确认记录误当空闲。
 * @storage_failures: 本服务受理写入及恢复故障次数，饱和后保持最大值。
 *                    仅用于诊断，不作为提交或回收依据。
 * @held_slots: 占用下界，含提交不明的暂留项。受限期间不可用于分配。
 * @held: 同一组槽对应的 CPU 与内存预留，不是实际消耗量。
 * @entries: 仅按序追加。恢复遇到冲突时不使用不可信的后续记录。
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
	struct entelea_admission_entry entries[ENTELEA_BROKER_CAPACITY];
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
 * @storage: 可信绑定，在服务整个使用期保持可用。
 *
 * Return: 成功为 ENTELEA_OK。损坏返回 ENTELEA_E_CORRUPT，归属、
 * 副本或重复记录冲突返回 ENTELEA_E_CONFLICT。失败保持受限，
 * 只允许查询已核清的记录，不重放任何操作。
 */
entelea_result_t
entelea_broker_recover(struct entelea_broker *broker,
		       const struct entelea_broker_storage *storage);

#endif /* ENTELEA_BROKER_H */
