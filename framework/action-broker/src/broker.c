/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

#include <string.h>

/*
 * exchange 同时写入 true 并取回旧值。只有读到 false 的调用者才持有
 * 独占权，能把最后一份额度的检查、预留和记录发布放在同一临界区。
 * 竞争失败立即返回，不能替当前持有者调用 broker_leave()。
 */
bool broker_enter(struct entelea_broker *broker)
{
	return !atomic_exchange_explicit(&broker->busy, true,
					 memory_order_acquire);
}

/*
 * 成功进入后，所有返回路径都通过这里释放一次独占权。
 * release 与下一位成功进入者的 acquire 配对，使它能看到此前对索引、
 * 回执和占用量的修改。释放后不得再经旧指针访问 Broker 内部记录。
 *
 * 原样返回本次接口的结果。失败路径需要保留的暂占或隔离状态，
 * 必须在调用前处理好。这里不回滚，也不负责确认账本已持久化。
 */
entelea_result_t broker_leave(struct entelea_broker *broker,
			      entelea_result_t rc)
{
	atomic_store_explicit(&broker->busy, false, memory_order_release);
	return rc;
}

/*
 * 同一主体号可跨实例或凭据轮换继续存在。旧回执和去重键绑定到
 * 受理时的完整主体快照，不能仅靠相同的主体号恢复访问权。
 */
bool broker_same(const struct entelea_principal *left,
		 const struct entelea_principal *right)
{
	return left->device_id == right->device_id &&
	       left->subject_id == right->subject_id &&
	       left->instance_id == right->instance_id &&
	       left->generation == right->generation &&
	       left->credential_revision == right->credential_revision &&
	       left->security_revision == right->security_revision &&
	       left->revocation_epoch == right->revocation_epoch &&
	       left->scope_id == right->scope_id;
}

/* 先核实连接和查询权限，避免外部调用者通过猜测请求号读取索引。 */
entelea_result_t
broker_identify(const struct entelea_broker *broker,
		const struct entelea_broker_context *context,
		struct entelea_principal *caller)
{
	entelea_result_t result;

	if (!broker->storage)
		return ENTELEA_E_STATE;
	if (!context->current || !context->policy || !context->source_id)
		return ENTELEA_E_INVALID;
	result = entelea_identity_resolve(context->channel, context->identity,
					  context->current->now,
					  context->current->current,
					  caller);
	if (result != ENTELEA_OK)
		return result;
	if (!context->policy->can_query ||
	    caller->device_id != broker->storage->device_id ||
	    !broker_same(caller, &context->policy->principal))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

/* 设备内请求号和去重键各自唯一。任一命中都必须核对另一项。 */
struct entelea_admission_entry *
broker_find(struct entelea_broker *broker, uint64_t request_id, uint64_t key)
{
	size_t i;

	for (i = 0; i < broker->count; i++) {
		struct entelea_admission_entry *entry = &broker->entries[i];

		if (entry->receipt.request_id == request_id ||
		    (key && entry->call.idempotency_key == key))
			return entry;
	}
	return NULL;
}

entelea_result_t
entelea_broker_query(struct entelea_broker *broker,
		     const struct entelea_broker_context *context,
		     uint64_t request_id, struct entelea_action_receipt *out)
{
	const struct entelea_admission_entry *entry;
	struct entelea_principal caller;
	entelea_result_t result;

	if (!broker || !context || !request_id || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;
	result = broker_identify(broker, context, &caller);
	if (result != ENTELEA_OK)
		return broker_leave(broker, result);

	/*
	 * 查询只按请求号查找。缺记录、来源不符和主体不同统一返回拒绝，
	 * 防止调用方通过错误码探测别人的请求号。
	 */
	entry = broker_find(broker, request_id, 0);
	if (!entry || !broker_same(&entry->owner, &caller) ||
	    context->source_id != entry->receipt.source_id)
		return broker_leave(broker, ENTELEA_E_PERM);
	*out = entry->receipt;
	return broker_leave(broker, ENTELEA_OK);
}

static bool within(struct entelea_call_budget need,
		   struct entelea_call_budget limit)
{
	return need.cpu_us <= limit.cpu_us &&
	       need.memory_bytes <= limit.memory_bytes;
}

/*
 * 原只读格式的两项资源按固定顺序排列。每份授权都要同时覆盖
 * 预算、读取窗口和计算资源，不能把不同授权的部分条件拼在一起。
 */
static bool allowed(const struct entelea_resource_grant *grant,
		    const struct entelea_action_envelope *envelope)
{
	size_t i;

	if (!within(envelope->budget, grant->limit))
		return false;
	for (i = 0; i < ENTELEA_CALL_RESOURCES; i++) {
		const struct entelea_resource_request *granted =
			&grant->resources[i];
		const struct entelea_resource_request *requested =
			&envelope->resources[i];

		if (granted->resource != requested->resource ||
		    granted->access != requested->access ||
		    granted->constraint != requested->constraint ||
		    granted->revision != requested->revision)
			return false;
	}
	return true;
}

/* 只读性质来自已经确认的操作，不能由消息中的风险标记自行降级。 */
static entelea_result_t
resolve_target(const struct entelea_broker_context *context,
	       const struct entelea_action_envelope *envelope)
{
	const struct entelea_call_target *target = &envelope->target;
	const struct entelea_broker_policy *policy = context->policy;
	const struct entelea_app_query query = {
		.target_kind = envelope->request.target_kind,
		.app_id = target->app,
		.instance = { target->manager, target->slot,
			target->generation },
		.operation = {
			.operation_id = target->operation,
			.interface_version = target->version,
			.input_binding = target->input,
			.output_binding = target->output,
			.read_only = true,
		},
	};
	struct entelea_app_match match;
	entelea_result_t result;

	/* 身份声明已另行比对，不把它作为 App 查询的主体输入。 */
	result = entelea_app_resolve(context->apps, &query,
				     context->channel, context->identity,
				     context->current, &match);
	if (result != ENTELEA_OK)
		return result;
	if (target->device != match.target.package.device_id ||
	    match.target.package.permissions_id != policy->permissions_id ||
	    match.target.package.budget_id != policy->budget_id ||
	    !allowed(&policy->manifest, envelope) ||
	    !allowed(&policy->policy, envelope) ||
	    !allowed(&policy->scope, envelope))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

/*
 * 两种装配共用原只读校验。先核实参数和时基，再用实际实例的
 * 登记信息判定只读资格。整份调用的审批摘要由对应受理路径核对。
 */
entelea_result_t
broker_observer(const struct entelea_broker_context *context,
		const struct entelea_action_envelope *envelope)
{
	const struct entelea_broker_policy *policy = context->policy;
	const struct entelea_app_context *now = context->current;
	entelea_result_t result;

	result = entelea_action_envelope_validate(envelope,
						  context->requirements);
	if (result != ENTELEA_OK)
		return result;
	if (!context->approval || policy->profile != envelope->profile)
		return ENTELEA_E_PERM;
	if (policy->profile_epoch != envelope->profile_epoch)
		return ENTELEA_E_STALE;
	result = entelea_action_deadline_check(envelope->request.deadline,
					       &context->approval->timebase,
					       now->now, now->current,
					       now->current);
	if (result != ENTELEA_OK)
		return result;
	return resolve_target(context, envelope);
}

/* 两项预留都用减法判界。即使总额度为 UINT64_MAX 也不会相加回绕。 */
static bool fits(const struct entelea_broker_storage *storage,
		 struct entelea_call_budget held,
		 struct entelea_call_budget need)
{
	return within(held, storage->capacity) &&
	       need.cpu_us <= storage->capacity.cpu_us - held.cpu_us &&
	       need.memory_bytes <= storage->capacity.memory_bytes -
				     held.memory_bytes;
}

static entelea_result_t
check_approval(const struct entelea_broker_context *context,
	       const struct entelea_admission_entry *entry,
	       const uint8_t *digest)
{
	const struct entelea_broker_approval *approval = context->approval;
	entelea_result_t result;
	int order;

	if (!approval->active ||
	    !broker_same(&approval->principal, &entry->owner) ||
	    approval->approval != entry->call.approval ||
	    approval->permit != entry->call.permit ||
	    memcmp(approval->call_digest, digest,
		   sizeof(approval->call_digest)))
		return ENTELEA_E_PERM;
	result = entelea_instant_compare(entry->observed,
					 &entry->timebase, approval->expires,
					 &approval->timebase,
					 &entry->timebase, &order);
	if (result != ENTELEA_OK)
		return result;
	if (order >= 0)
		return ENTELEA_E_STALE;
	return context->adapter_available ? ENTELEA_OK : ENTELEA_E_UNSUPPORTED;
}

/* 调用者已经持有唯一写入权。局部预留在离开独占区前不能被其他请求使用。 */
static entelea_result_t
commit_new(struct entelea_broker *broker,
	   const struct entelea_broker_context *context,
	   struct entelea_admission_entry *entry,
	   const struct entelea_call_bytes *bytes)
{
	const struct entelea_broker_storage *storage = broker->storage;
	const struct entelea_journal *journal = storage->journal;
	struct entelea_call_budget reserved = broker->held;
	bool uncertain = false;
	entelea_result_t result;
	uint8_t digest[32];

	if (broker->count >= ENTELEA_BROKER_CAPACITY ||
	    broker->count >= journal->capacity)
		return ENTELEA_E_NOMEM;
	if (broker->held_slots >= storage->slots ||
	    !fits(storage, reserved, entry->call.budget))
		return ENTELEA_E_BUSY;
	reserved.cpu_us += entry->call.budget.cpu_us;
	reserved.memory_bytes += entry->call.budget.memory_bytes;

	result = journal->sha256(bytes->data, bytes->size, digest);
	if (result != ENTELEA_OK)
		return ENTELEA_E_IO;
	result = check_approval(context, entry, digest);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_action_receipt_init(entry->call.request.request_id,
					     storage->source_id,
					     &entry->receipt);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_admission_store(journal, broker->count,
					 entry, bytes, digest,
					 &uncertain);

	/*
	 * 介质可能已经提交，只丢了应答。此时也要先占住额度，
	 * 但不能把未核清的条目计入 count 或作为成功回执返回。
	 */
	if (result == ENTELEA_OK || uncertain) {
		broker->held = reserved;
		broker->held_slots++;
	}
	if (result == ENTELEA_OK) {
		broker->entries[broker->count++] = *entry;
		broker->committed_floor = broker->count;
	} else {
		if (broker->storage_failures != UINT64_MAX)
			broker->storage_failures++;
		if (uncertain || result != ENTELEA_E_NOMEM)
			broker->blocked = true;
	}
	return result;
}

/*
 * 仅供未装配运行时的只读入口。调用者已持有独占权，此路径只写
 * 初始回执，不能把找到的 ACCEPTED 当成可以交给执行端的指令。
 */
static entelea_result_t
admit_locked(struct entelea_broker *broker,
	     const struct entelea_broker_context *context,
	     const struct entelea_action_envelope *envelope,
	     struct entelea_admission *out)
{
	const struct entelea_admission_entry *prior;
	struct entelea_admission_entry entry = { 0 };
	struct entelea_call_bytes bytes;
	entelea_result_t result;

	if (broker->blocked || !broker->storage)
		return ENTELEA_E_STATE;
	if (!envelope->request.request_id || !envelope->idempotency_key)
		return ENTELEA_E_INVALID;
	result = broker_identify(broker, context, &entry.owner);
	if (result != ENTELEA_OK)
		return result;
	if (envelope->requester != entry.owner.subject_id ||
	    envelope->key_id != context->policy->key_id || !envelope->key_id)
		return ENTELEA_E_PERM;
	if (memcmp(envelope->auth_digest, context->policy->auth_digest, 32) ||
	    memcmp(envelope->scope_digest, context->policy->scope_digest, 32))
		return ENTELEA_E_INVALID_SIG;

	/* 原样重投只读原记录，既不需要新额度也不能重开已失效的许可。 */
	entelea_call_encode(envelope, &bytes);
	prior = broker_find(broker, envelope->request.request_id,
			    envelope->idempotency_key);
	if (prior) {
		struct entelea_call_bytes saved;

		if (prior->owner.subject_id != entry.owner.subject_id)
			return ENTELEA_E_PERM;
		entelea_call_encode(&prior->call, &saved);
		if (!broker_same(&prior->owner, &entry.owner) ||
		    prior->receipt.source_id != context->source_id ||
		    saved.size != bytes.size ||
		    memcmp(saved.data, bytes.data, bytes.size))
			return ENTELEA_E_CONFLICT;
		out->receipt = prior->receipt;
		out->replay = true;
		return ENTELEA_OK;
	}

	if (context->source_id != broker->storage->source_id)
		return ENTELEA_E_PERM;
	result = broker_observer(context, envelope);
	if (result != ENTELEA_OK)
		return result;

	entry.observed = context->current->now;
	entry.timebase = *context->current->current;
	entry.call = *envelope;
	result = commit_new(broker, context, &entry, &bytes);
	if (result != ENTELEA_OK)
		return result;
	out->receipt = entry.receipt;
	out->replay = false;
	return ENTELEA_OK;
}

entelea_result_t
entelea_broker_admit(struct entelea_broker *broker,
		     const struct entelea_broker_context *context,
		     const struct entelea_action_envelope *envelope,
		     struct entelea_admission *out)
{
	entelea_result_t result;

	if (!broker || !context || !envelope || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;

	/*
	 * 从旧入口进入的新装配也要走统一索引和额度核算。已持锁，
	 * 直接调用内部受理函数，避免再次进入公共入口被判为争用。
	 */
	if (broker->storage && broker->storage->runtime) {
		struct entelea_broker_proposal proposal;
		struct entelea_principal owner;

		broker_import(envelope, &proposal);
		result = broker_identify(broker, context, &owner);
		if (!result && context->source_id != broker->storage->source_id)
			result = ENTELEA_E_PERM;
		if (!result)
			result = broker_binding(context, &proposal);
		if (!result)
			result = broker_submit_locked(broker,
						      &owner, &proposal, out);
	} else {
		result = admit_locked(broker, context, envelope, out);
	}
	return broker_leave(broker, result);
}

/*
 * 仅发布已逐条核清的前缀。故障时旧的占用下界与本次核实量取大，
 * 整个服务保持受限。无法核实的余额绝不作为空闲额度继续分配。
 */
static entelea_result_t
rebuild(struct entelea_broker *broker,
	const struct entelea_broker_storage *storage)
{
	struct entelea_call_budget held = { 0 };
	struct entelea_admission_entry entry;
	size_t count, i;
	entelea_result_t result;

	broker->blocked = true;
	broker->count = 0;
	broker->storage = storage;
	result = entelea_journal_count(storage->journal, &count);
	if (result != ENTELEA_OK)
		return result;
	if (count < broker->committed_floor ||
	    count > ENTELEA_BROKER_CAPACITY || count > storage->slots)
		return ENTELEA_E_CONFLICT;

	/*
	 * 两个提交点一致且未倒退。即使后续内容不能读取，也不能
	 * 允许下一次恢复直接退回更短的前缀。
	 */
	broker->committed_floor = count;
	for (i = 0; i < count; i++) {
		result = entelea_admission_load(storage, i, &entry);
		if (result != ENTELEA_OK)
			return result;
		if (broker_find(broker, entry.receipt.request_id,
				entry.call.idempotency_key) ||
		    !fits(storage, held, entry.call.budget))
			return ENTELEA_E_CONFLICT;
		held.cpu_us += entry.call.budget.cpu_us;
		held.memory_bytes += entry.call.budget.memory_bytes;
		broker->entries[broker->count++] = entry;
		if (broker->count > broker->held_slots)
			broker->held_slots = broker->count;
		if (held.cpu_us > broker->held.cpu_us)
			broker->held.cpu_us = held.cpu_us;
		if (held.memory_bytes > broker->held.memory_bytes)
			broker->held.memory_bytes = held.memory_bytes;
	}

	/* 只有核清完整提交点后，才允许归还确定没有提交的暂留部分。 */
	broker->held_slots = count;
	broker->held = held;
	broker->blocked = false;
	return ENTELEA_OK;
}

entelea_result_t
entelea_broker_recover(struct entelea_broker *broker,
		       const struct entelea_broker_storage *storage)
{
	entelea_result_t result;

	if (storage && storage->runtime &&
	    !!storage->runtime->reserve != !!storage->runtime->finish_reservation)
		return ENTELEA_E_UNAVAILABLE;
	if (storage && storage->host &&
	    (!storage->host->closing || !storage->host->paused ||
	     !storage->host->classify ||
	     !storage->runtime))
		return ENTELEA_E_INVALID;
	if (!broker || !storage || !storage->journal || !storage->device_id ||
	    !storage->source_id || !storage->slots ||
	    !storage->capacity.cpu_us || !storage->capacity.memory_bytes)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;

	/*
	 * 同一服务不能中途换账本，否则已有的提交下界和占用量
	 * 就可能被错误地套到另一台设备或另一份记录上。
	 */
	if (broker->storage && broker->storage != storage)
		return broker_leave(broker, ENTELEA_E_CONFLICT);
	result = storage->runtime ? broker_restore(broker, storage) :
		 rebuild(broker, storage);
	if (result != ENTELEA_OK && broker->storage_failures != UINT64_MAX)
		broker->storage_failures++;
	return broker_leave(broker, result);
}

/* 与记录发布共用互斥。写入存疑时不出具确认，也不借出内部指针。 */
entelea_result_t
entelea_broker_progress(struct entelea_broker *broker,
			const struct entelea_broker_host *host,
			struct entelea_broker_progress *out)
{
	struct entelea_broker_progress next = { 0 };
	entelea_result_t rc;
	size_t i;

	if (!broker || !host || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;
	if (!broker->storage || broker->storage->host != host)
		return broker_leave(broker, ENTELEA_E_PERM);
	if (broker->blocked)
		return broker_leave(broker, ENTELEA_E_STATE);

	/* 旧写入者不得通知后端丢弃证据。 */
	rc = broker_writer(broker);
	if (rc)
		return broker_leave(broker, rc);
	next.floor = broker->committed_floor;
	for (i = 0; i < sizeof(broker->queue) / sizeof(broker->queue[0]); i++)
		if (broker->queue[i].number &&
		    broker->queue[i].status == ENTELEA_PENDING)
			next.pending = true;
	for (i = 0; i < broker->count; i++) {
		const struct entelea_admission_entry *entry =
			&broker->entries[i];

		if (!entry->view.released)
			next.pending = true;
		if (entry->proposal.cancel_id)
			continue;
		if (next.count == ENTELEA_BROKER_CAPACITY)
			return broker_leave(broker, ENTELEA_E_CONFLICT);
		next.positions[next.count++] = (struct entelea_broker_position){
			.ref = entry->view.ref,
			.sequence = entry->view.sequence,
			.acknowledged = entry->view.acknowledged,
			.released = entry->view.released,
		};
	}
	*out = next;
	return broker_leave(broker, ENTELEA_OK);
}
