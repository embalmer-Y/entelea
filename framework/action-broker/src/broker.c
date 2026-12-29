/* SPDX-License-Identifier: Apache-2.0 */
#include "admission_internal.h"

#include <string.h>

/* 不等待也不重入。最后一份额度的核对、预留、提交和发布不可拆开。 */
static bool enter(struct entelea_broker *b)
{
	return !atomic_exchange_explicit(&b->busy, true, memory_order_acquire);
}

static entelea_result_t leave(struct entelea_broker *b, entelea_result_t result)
{
	atomic_store_explicit(&b->busy, false, memory_order_release);
	return result;
}

static bool same_principal(const struct entelea_principal *a,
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

/* 先验实际连接及当前查询权限。即使对方猜中请求号也不能读取索引。 */
static entelea_result_t
identify(const struct entelea_broker *b, const struct entelea_broker_context *c,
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
	    !same_principal(caller, &c->policy->principal))
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

/* 设备内请求号和去重键各自唯一。任一命中都必须核对另一项。 */
static const struct entelea_admission_entry *
find(const struct entelea_broker *b, uint64_t request_id, uint64_t key)
{
	size_t i;

	for (i = 0; i < b->count; i++) {
		const struct entelea_admission_entry *e = &b->entries[i];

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
	if (!enter(b))
		return ENTELEA_E_BUSY;
	result = identify(b, c, &caller);
	if (result != ENTELEA_OK)
		return leave(b, result);
	e = find(b, request_id, 0);
	if (!e || !same_principal(&e->owner, &caller) ||
	    c->source_id != e->receipt.source_id)
		return leave(b, ENTELEA_E_PERM);
	*out = e->receipt;
	return leave(b, ENTELEA_OK);
}

static bool within(struct entelea_call_budget need,
		   struct entelea_call_budget limit)
{
	return need.cpu_us <= limit.cpu_us &&
	       need.memory_bytes <= limit.memory_bytes;
}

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

static entelea_result_t
check_new(const struct entelea_broker_context *c,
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

	if (!a->active || !same_principal(&a->principal, &e->owner) ||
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
	result = identify(b, c, &entry.owner);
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
	prior = find(b, call->request.request_id, call->idempotency_key);
	if (prior) {
		struct entelea_call_bytes saved;

		if (prior->owner.subject_id != entry.owner.subject_id)
			return ENTELEA_E_PERM;
		entelea_call_encode(&prior->call, &saved);
		if (!same_principal(&prior->owner, &entry.owner) ||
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
	result = check_new(c, call);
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
	if (!enter(b))
		return ENTELEA_E_BUSY;
	result = admit_locked(b, c, call, out);
	return leave(b, result);
}

/* 仅发布已逐条核清的前缀。故障时旧的占用下界与本次核实量取大，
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

	/* 两个提交点一致且未倒退。即使后续内容不能读取，也不能
	 * 允许下一次恢复直接退回更短的前缀。
	 */
	b->committed_floor = count;
	for (i = 0; i < count; i++) {
		result = entelea_admission_load(storage, i, &e);
		if (result != ENTELEA_OK)
			return result;
		if (find(b, e.receipt.request_id, e.call.idempotency_key) ||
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
	if (!enter(b))
		return ENTELEA_E_BUSY;
	if (b->storage && b->storage != storage)
		return leave(b, ENTELEA_E_CONFLICT);
	result = rebuild(b, storage);
	if (result != ENTELEA_OK && b->storage_failures != UINT64_MAX)
		b->storage_failures++;
	return leave(b, result);
}
