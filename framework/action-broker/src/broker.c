/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

#include <string.h>

/*
 * exchange 同时写入 true 并取回旧值。只有读到 false 的调用者才持有
 * 独占权，能把最后一份额度的检查、预留和记录发布放在同一临界区。
 * 竞争失败立即返回，不能替当前持有者调用 broker_leave()。
 */
bool broker_enter(struct entelea_broker *b)
{
	return !atomic_exchange_explicit(&b->busy, true, memory_order_acquire);
}

/*
 * 成功进入后，所有返回路径都通过这里释放一次独占权。
 * release 与下一位成功进入者的 acquire 配对，使它能看到此前对索引、
 * 回执和占用量的修改。释放后不得再经旧指针访问 Broker 内部记录。
 *
 * 原样返回本次接口的结果。失败路径需要保留的暂占或隔离状态，
 * 必须在调用前处理好。这里不回滚，也不负责确认账本已持久化。
 */
entelea_result_t broker_leave(struct entelea_broker *b, entelea_result_t result)
{
	atomic_store_explicit(&b->busy, false, memory_order_release);
	return result;
}

/*
 * 同一主体号可跨实例或凭据轮换继续存在。旧回执和去重键绑定到
 * 受理时的完整主体快照，不能仅靠相同的主体号恢复访问权。
 */
bool broker_same(const struct entelea_principal *a,
		 const struct entelea_principal *b)
{
	return a->device_id == b->device_id && a->subject_id == b->subject_id &&
	       a->instance_id == b->instance_id &&
	       a->generation == b->generation &&
	       a->credential_revision == b->credential_revision &&
	       a->security_revision == b->security_revision &&
	       a->revocation_epoch == b->revocation_epoch &&
	       a->scope_id == b->scope_id;
}

/* 先核实连接和查询权限，避免外部调用者通过猜测请求号读取索引。 */
entelea_result_t
broker_identify(const struct entelea_broker *b,
		const struct entelea_broker_context *c,
		struct entelea_principal *caller)
{
	entelea_result_t result;

	if (!b->storage)
		return ENTELEA_E_STATE;
	if (!c->current || !c->policy || !c->source_id)
		return ENTELEA_E_INVALID;
	result = entelea_identity_resolve(c->channel, c->identity,
					  c->current->now, c->current->current,
					  caller);
	if (result != ENTELEA_OK)
		return result;
	if (!c->policy->can_query ||
	    caller->device_id != b->storage->device_id ||
	    !broker_same(caller, &c->policy->principal))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

/* 设备内请求号和去重键各自唯一。任一命中都必须核对另一项。 */
struct entelea_admission_entry *
broker_find(struct entelea_broker *b, uint64_t request_id, uint64_t key)
{
	size_t i;

	for (i = 0; i < b->count; i++) {
		struct entelea_admission_entry *e = &b->entries[i];

		if (e->receipt.request_id == request_id ||
		    (key && e->call.idempotency_key == key))
			return e;
	}
	return NULL;
}

entelea_result_t
entelea_broker_query(struct entelea_broker *b,
		     const struct entelea_broker_context *c,
		     uint64_t request_id, struct entelea_action_receipt *out)
{
	const struct entelea_admission_entry *e;
	struct entelea_principal caller;
	entelea_result_t result;

	if (!b || !c || !request_id || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;
	result = broker_identify(b, c, &caller);
	if (result != ENTELEA_OK)
		return broker_leave(b, result);

	/*
	 * 查询只按请求号查找。缺记录、来源不符和主体不同统一返回拒绝，
	 * 防止调用方通过错误码探测别人的请求号。
	 */
	e = broker_find(b, request_id, 0);
	if (!e || !broker_same(&e->owner, &caller) ||
	    c->source_id != e->receipt.source_id)
		return broker_leave(b, ENTELEA_E_PERM);
	*out = e->receipt;
	return broker_leave(b, ENTELEA_OK);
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
		    const struct entelea_action_envelope *call)
{
	size_t i;

	if (!within(call->budget, grant->limit))
		return false;
	for (i = 0; i < ENTELEA_CALL_RESOURCES; i++) {
		const struct entelea_resource_request *a = &grant->resources[i];
		const struct entelea_resource_request *r = &call->resources[i];

		if (a->resource != r->resource || a->access != r->access ||
		    a->constraint != r->constraint ||
		    a->revision != r->revision)
			return false;
	}
	return true;
}

/* 只读性质来自已经确认的操作，不能由消息中的风险标记自行降级。 */
static entelea_result_t
resolve_target(const struct entelea_broker_context *c,
	       const struct entelea_action_envelope *call)
{
	const struct entelea_call_target *t = &call->target;
	const struct entelea_broker_policy *policy = c->policy;
	const struct entelea_app_query query = {
		.target_kind = call->request.target_kind,
		.app_id = t->app,
		.instance = { t->manager, t->slot, t->generation },
		.operation = {
			.operation_id = t->operation,
			.interface_version = t->version,
			.input_binding = t->input,
			.output_binding = t->output,
			.read_only = true,
		},
	};
	struct entelea_app_match match;
	entelea_result_t result;

	/* 身份声明已另行比对，不把它作为 App 查询的主体输入。 */
	result = entelea_app_resolve(c->apps, &query, c->channel, c->identity,
				     c->current, &match);
	if (result != ENTELEA_OK)
		return result;
	if (t->device != match.target.package.device_id ||
	    match.target.package.permissions_id != policy->permissions_id ||
	    match.target.package.budget_id != policy->budget_id ||
	    !allowed(&policy->manifest, call) ||
	    !allowed(&policy->policy, call) ||
	    !allowed(&policy->scope, call))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

/*
 * 两种装配共用原只读校验。先核实参数和时基，再用实际实例的
 * 登记信息判定只读资格。整份调用的审批摘要由对应受理路径核对。
 */
entelea_result_t
broker_observer(const struct entelea_broker_context *c,
		const struct entelea_action_envelope *call)
{
	const struct entelea_broker_policy *p = c->policy;
	const struct entelea_app_context *now = c->current;
	entelea_result_t result;

	result = entelea_action_envelope_validate(call, c->requirements);
	if (result != ENTELEA_OK)
		return result;
	if (!c->approval || p->profile != call->profile)
		return ENTELEA_E_PERM;
	if (p->profile_epoch != call->profile_epoch)
		return ENTELEA_E_STALE;
	result = entelea_action_deadline_check(call->request.deadline,
					       &c->approval->timebase,
					       now->now, now->current,
					       now->current);
	if (result != ENTELEA_OK)
		return result;
	return resolve_target(c, call);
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
check_approval(const struct entelea_broker_context *c,
	       const struct entelea_admission_entry *e, const uint8_t *digest)
{
	const struct entelea_broker_approval *a = c->approval;
	entelea_result_t result;
	int order;

	if (!a->active || !broker_same(&a->principal, &e->owner) ||
	    a->approval != e->call.approval || a->permit != e->call.permit ||
	    memcmp(a->call_digest, digest, sizeof(a->call_digest)))
		return ENTELEA_E_PERM;
	result = entelea_instant_compare(e->observed, &e->timebase, a->expires,
					 &a->timebase, &e->timebase, &order);
	if (result != ENTELEA_OK)
		return result;
	if (order >= 0)
		return ENTELEA_E_STALE;
	return c->adapter_available ? ENTELEA_OK : ENTELEA_E_UNSUPPORTED;
}

/* 调用者已经持有唯一写入权。局部预留在离开独占区前不能被其他请求使用。 */
static entelea_result_t
commit_new(struct entelea_broker *b, const struct entelea_broker_context *c,
	   struct entelea_admission_entry *e,
	   const struct entelea_call_bytes *bytes)
{
	const struct entelea_broker_storage *storage = b->storage;
	const struct entelea_journal *journal = storage->journal;
	struct entelea_call_budget reserved = b->held;
	bool uncertain = false;
	entelea_result_t result;
	uint8_t digest[32];

	if (b->count >= ENTELEA_BROKER_CAPACITY ||
	    b->count >= journal->capacity)
		return ENTELEA_E_NOMEM;
	if (b->held_slots >= storage->slots ||
	    !fits(storage, reserved, e->call.budget))
		return ENTELEA_E_BUSY;
	reserved.cpu_us += e->call.budget.cpu_us;
	reserved.memory_bytes += e->call.budget.memory_bytes;

	result = journal->sha256(bytes->data, bytes->size, digest);
	if (result != ENTELEA_OK)
		return ENTELEA_E_IO;
	result = check_approval(c, e, digest);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_action_receipt_init(e->call.request.request_id,
					     storage->source_id, &e->receipt);
	if (result != ENTELEA_OK)
		return result;
	result = entelea_admission_store(journal, b->count, e, bytes, digest,
					 &uncertain);

	/*
	 * 介质可能已经提交，只丢了应答。此时也要先占住额度，
	 * 但不能把未核清的条目计入 count 或作为成功回执返回。
	 */
	if (result == ENTELEA_OK || uncertain) {
		b->held = reserved;
		b->held_slots++;
	}
	if (result == ENTELEA_OK) {
		b->entries[b->count++] = *e;
		b->committed_floor = b->count;
	} else {
		if (b->storage_failures != UINT64_MAX)
			b->storage_failures++;
		if (uncertain || result != ENTELEA_E_NOMEM)
			b->blocked = true;
	}
	return result;
}

/*
 * 仅供未装配运行时的只读入口。调用者已持有独占权，此路径只写
 * 初始回执，不能把找到的 ACCEPTED 当成可以交给执行端的指令。
 */
static entelea_result_t
admit_locked(struct entelea_broker *b, const struct entelea_broker_context *c,
	     const struct entelea_action_envelope *call,
	     struct entelea_admission *out)
{
	const struct entelea_admission_entry *prior;
	struct entelea_admission_entry entry = { 0 };
	struct entelea_call_bytes bytes;
	entelea_result_t result;

	if (b->blocked || !b->storage)
		return ENTELEA_E_STATE;
	if (!call->request.request_id || !call->idempotency_key)
		return ENTELEA_E_INVALID;
	result = broker_identify(b, c, &entry.owner);
	if (result != ENTELEA_OK)
		return result;
	if (call->requester != entry.owner.subject_id ||
	    call->key_id != c->policy->key_id || !call->key_id)
		return ENTELEA_E_PERM;
	if (memcmp(call->auth_digest, c->policy->auth_digest, 32) ||
	    memcmp(call->scope_digest, c->policy->scope_digest, 32))
		return ENTELEA_E_INVALID_SIG;

	/* 原样重投只读原记录，既不需要新额度也不能重开已失效的许可。 */
	entelea_call_encode(call, &bytes);
	prior = broker_find(b, call->request.request_id, call->idempotency_key);
	if (prior) {
		struct entelea_call_bytes saved;

		if (prior->owner.subject_id != entry.owner.subject_id)
			return ENTELEA_E_PERM;
		entelea_call_encode(&prior->call, &saved);
		if (!broker_same(&prior->owner, &entry.owner) ||
		    prior->receipt.source_id != c->source_id ||
		    saved.size != bytes.size ||
		    memcmp(saved.data, bytes.data, bytes.size))
			return ENTELEA_E_CONFLICT;
		out->receipt = prior->receipt;
		out->replay = true;
		return ENTELEA_OK;
	}

	if (c->source_id != b->storage->source_id)
		return ENTELEA_E_PERM;
	result = broker_observer(c, call);
	if (result != ENTELEA_OK)
		return result;

	entry.observed = c->current->now;
	entry.timebase = *c->current->current;
	entry.call = *call;
	result = commit_new(b, c, &entry, &bytes);
	if (result != ENTELEA_OK)
		return result;
	out->receipt = entry.receipt;
	out->replay = false;
	return ENTELEA_OK;
}

entelea_result_t
entelea_broker_admit(struct entelea_broker *b,
		     const struct entelea_broker_context *c,
		     const struct entelea_action_envelope *call,
		     struct entelea_admission *out)
{
	entelea_result_t result;

	if (!b || !c || !call || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;

	/*
	 * 从旧入口进入的新装配也要走统一索引和额度核算。已持锁，
	 * 直接调用内部受理函数，避免再次进入公共入口被判为争用。
	 */
	if (b->storage && b->storage->runtime) {
		struct entelea_broker_proposal p;
		struct entelea_principal owner;

		broker_import(call, &p);
		result = broker_identify(b, c, &owner);
		if (!result && c->source_id != b->storage->source_id)
			result = ENTELEA_E_PERM;
		if (!result)
			result = broker_binding(c, &p);
		if (!result)
			result = broker_submit_locked(b, &owner, &p, out);
	} else {
		result = admit_locked(b, c, call, out);
	}
	return broker_leave(b, result);
}

/*
 * 仅发布已逐条核清的前缀。故障时旧的占用下界与本次核实量取大，
 * 整个服务保持受限。无法核实的余额绝不作为空闲额度继续分配。
 */
static entelea_result_t
rebuild(struct entelea_broker *b, const struct entelea_broker_storage *storage)
{
	struct entelea_call_budget held = { 0 };
	struct entelea_admission_entry e;
	size_t count, i;
	entelea_result_t result;

	b->blocked = true;
	b->count = 0;
	b->storage = storage;
	result = entelea_journal_count(storage->journal, &count);
	if (result != ENTELEA_OK)
		return result;
	if (count < b->committed_floor || count > ENTELEA_BROKER_CAPACITY ||
	    count > storage->slots)
		return ENTELEA_E_CONFLICT;

	/*
	 * 两个提交点一致且未倒退。即使后续内容不能读取，也不能
	 * 允许下一次恢复直接退回更短的前缀。
	 */
	b->committed_floor = count;
	for (i = 0; i < count; i++) {
		result = entelea_admission_load(storage, i, &e);
		if (result != ENTELEA_OK)
			return result;
		if (broker_find(b, e.receipt.request_id,
				e.call.idempotency_key) ||
		    !fits(storage, held, e.call.budget))
			return ENTELEA_E_CONFLICT;
		held.cpu_us += e.call.budget.cpu_us;
		held.memory_bytes += e.call.budget.memory_bytes;
		b->entries[b->count++] = e;
		if (b->count > b->held_slots)
			b->held_slots = b->count;
		if (held.cpu_us > b->held.cpu_us)
			b->held.cpu_us = held.cpu_us;
		if (held.memory_bytes > b->held.memory_bytes)
			b->held.memory_bytes = held.memory_bytes;
	}

	/* 只有核清完整提交点后，才允许归还确定没有提交的暂留部分。 */
	b->held_slots = count;
	b->held = held;
	b->blocked = false;
	return ENTELEA_OK;
}

entelea_result_t
entelea_broker_recover(struct entelea_broker *b,
		       const struct entelea_broker_storage *storage)
{
	entelea_result_t result;

	if (!b || !storage || !storage->journal || !storage->device_id ||
	    !storage->source_id || !storage->slots ||
	    !storage->capacity.cpu_us || !storage->capacity.memory_bytes)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;

	/*
	 * 同一服务不能中途换账本，否则已有的提交下界和占用量
	 * 就可能被错误地套到另一台设备或另一份记录上。
	 */
	if (b->storage && b->storage != storage)
		return broker_leave(b, ENTELEA_E_CONFLICT);
	result = storage->runtime ? broker_restore(b, storage) :
		 rebuild(b, storage);
	if (result != ENTELEA_OK && b->storage_failures != UINT64_MAX)
		b->storage_failures++;
	return broker_leave(b, result);
}
