/* SPDX-License-Identifier: Apache-2.0 */
#include <admission_fixture.h>

#include "host_diagnostics.h"
#include <entelea/broker.h>

#include <process.h>
#include <windows.h>

/* 同第 38 批。登记、运行实例、交付资格和请求来自不同的存储。 */
struct fixture {
	struct test_medium medium;
	struct entelea_journal journal;
	struct entelea_broker_storage storage;
	struct entelea_broker broker;
	struct entelea_identity_channel channel;
	struct entelea_identity_binding identity;
	struct entelea_delivery_qualification qualification;
	struct entelea_app_runtime runtime;
	struct entelea_app_registry registry;
	struct entelea_app_context current;
	struct entelea_broker_policy policy;
	struct entelea_broker_approval approval;
	struct entelea_broker_context context;
	struct entelea_action_envelope call;
};

static const struct entelea_resource_grant grant = {
	.resources = {
		{ ENTELEA_RESOURCE_WINDOW, ENTELEA_ACCESS_READ, 72, 73 },
		{ ENTELEA_RESOURCE_COMPUTE, ENTELEA_ACCESS_USE, 100, 74 },
	},
	.limit = { 100, 4096 },
};

/* 每个场景从独立的空介质开始。准备后有内部引用，不能移动夹具。 */
static bool prepare_capacity(struct fixture *f, size_t slots, size_t records,
			     struct entelea_call_budget capacity)
{
	const struct entelea_app_binding verified = {
		.package = observer_package,
		.instance = { 51, 52, 53 },
		.operation = { 54, 2, 61, 63, true },
		.scope_id = 37,
	};

	*f = (struct fixture){
		.storage = {
			.device_id = observer_client.device_id,
			.source_id = 7,
			.slots = slots,
			.capacity = capacity,
			.journal = &f->journal,
		},
		.channel = {
			.authenticated = observer_client,
			.expires = { 7, 30 },
			.timebase = mapping,
		},
		.identity = {
			.channel = &f->channel,
			.principal = observer_client,
		},
		.qualification = {
			.package = observer_package,
			.granted = true,
			.expires = { 7, 25 },
			.timebase = mapping,
		},
		.runtime = {
			.active = verified,
			.ready = true,
			.healthy_until = { 7, 24 },
			.timebase = mapping,
		},
		.current = {
			.runtime = &f->runtime,
			.qualification = &f->qualification,
			.now = before,
			.current = &mapping,
		},
		.policy = {
			.principal = observer_client,
			.can_query = true,
			.key_id = 14,
			.profile = 12,
			.profile_epoch = 13,
			.permissions_id = 44,
			.budget_id = 45,
			.manifest = grant,
			.policy = grant,
			.scope = grant,
		},
		.approval = {
			.principal = observer_client,
			.approval = 91, .permit = 92, .active = true,
			.expires = { 7, 23 },
			.timebase = mapping,
		},
		.context = {
			.source_id = 7,
			.channel = &f->channel,
			.identity = &f->identity,
			.apps = &f->registry,
			.current = &f->current,
			.requirements = &requirements,
			.policy = &f->policy,
			.approval = &f->approval,
			.adapter_available = true,
		},
	};
	memcpy(f->policy.auth_digest, verified_auth, 32);
	memcpy(f->policy.scope_digest, verified_scope, 32);
	memcpy(f->approval.call_digest, approved_first, 32);
	f->journal = test_journal(&f->medium);
	f->journal.capacity = records;
	CHECK(entelea_app_register(&f->registry, &verified, &f->current) ==
	      ENTELEA_OK);
	CHECK(entelea_action_envelope_decode(message, sizeof(message),
					     &f->call) == ENTELEA_OK);
	CHECK(entelea_broker_recover(&f->broker, &f->storage) == ENTELEA_OK);
	return true;
}

static bool prepare(struct fixture *f)
{
	return prepare_capacity(f, 2, 4, grant.limit);
}

static bool accepted(const struct entelea_action_receipt *r, uint64_t id)
{
	return r->request_id == id && r->source_id == 7 &&
	       r->state == ENTELEA_RECEIPT_STATE_ACCEPTED &&
	       r->result == ENTELEA_PENDING &&
	       r->effect == ENTELEA_RECEIPT_EFFECT_NONE;
}

static bool admit(struct fixture *f, entelea_result_t expected, bool replay)
{
	struct entelea_admission out;
	uint8_t saved[sizeof(out)];
	entelea_result_t result;

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	result = entelea_broker_admit(&f->broker, &f->context, &f->call, &out);
	CHECK(result == expected);
	if (result != ENTELEA_OK)
		CHECK(!memcmp(saved, &out, sizeof(saved)));
	else
		CHECK(accepted(&out.receipt, f->call.request.request_id) &&
		      out.replay == replay);
	return true;
}

static bool query(struct fixture *f, uint64_t id, entelea_result_t expected)
{
	struct entelea_action_receipt out;
	uint8_t saved[sizeof(out)];

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	CHECK(entelea_broker_query(&f->broker, &f->context, id, &out) ==
	      expected);
	if (expected == ENTELEA_OK)
		CHECK(accepted(&out, id));
	else
		CHECK(!memcmp(saved, &out, sizeof(saved)));
	return true;
}

/* 两笔申请各自有独立批准的规范摘要。原样重投不重复计量。 */
static void second(struct fixture *f)
{
	f->call.request.request_id = 42;
	f->call.idempotency_key = 89;
	memcpy(f->approval.call_digest, approved_second, 32);
}

static bool check_replay(void)
{
	struct fixture f;
	struct entelea_action_envelope original;
	struct entelea_host_diagnostic_record record = { 0 };
	struct entelea_host_diagnostics diag = { 0 };
	struct entelea_host_event event = { .kind = ENTELEA_HOST_QUEUED };
	size_t i;

	CHECK(prepare(&f));
	CHECK(entelea_host_diagnostics_bind(&diag, &record) == ENTELEA_OK);
	for (i = 0; i <= ENTELEA_HOST_EVENT_CAPACITY; i++)
		entelea_host_diagnostics_note(&diag, event);
	CHECK(record.count == 8 && record.dropped == 1);
	CHECK(admit(&f, ENTELEA_OK, false));
	original = f.call;
	memset(&f.call, 0, sizeof(f.call));
	CHECK(query(&f, 41, ENTELEA_OK));
	f.call = original;
	CHECK(admit(&f, ENTELEA_OK, true));
	CHECK(f.medium.heads[0] == 1 && f.medium.heads[1] == 1);
	CHECK(record.count == 8 && record.dropped == 1);
	CHECK(entelea_host_diagnostics_unbind(&diag) == ENTELEA_OK);

	/* 请求已到期且目标离线。授权查询和原样重投不产生新执行权。 */
	f.current.now = boundary;
	f.runtime.ready = false;
	CHECK(query(&f, 41, ENTELEA_OK));
	CHECK(admit(&f, ENTELEA_OK, true));
	f.current.now = before;
	f.runtime.ready = true;
	f.context.source_id++;
	CHECK(admit(&f, ENTELEA_E_CONFLICT, false));
	f.context.source_id--;
	f.call.arguments[7]++;
	CHECK(admit(&f, ENTELEA_E_CONFLICT, false));
	f.call = original;
	f.call.target.generation++;
	CHECK(admit(&f, ENTELEA_E_CONFLICT, false));
	f.call = original;
	f.call.budget.memory_bytes++;
	CHECK(admit(&f, ENTELEA_E_CONFLICT, false));
	f.call = original;
	f.call.idempotency_key++;
	CHECK(admit(&f, ENTELEA_E_CONFLICT, false));
	f.call = original;
	f.call.request.request_id++;
	CHECK(admit(&f, ENTELEA_E_CONFLICT, false));
	second(&f);
	CHECK(admit(&f, ENTELEA_E_BUSY, false));
	CHECK(f.medium.commits == 1 && f.medium.stages == 4);
	CHECK(f.broker.held_slots == 1 && f.broker.held.cpu_us == 100);
	CHECK(f.broker.held.memory_bytes == 4096 && f.broker.count == 1);

	/* 主体已无查询权时，不区分记录不存在和对方无权。 */
	f.policy.can_query = false;
	f.call = original;
	CHECK(admit(&f, ENTELEA_E_PERM, false));
	CHECK(query(&f, 41, ENTELEA_E_PERM) && query(&f, 42, ENTELEA_E_PERM));
	f.policy.can_query = true;
	f.identity.revoked = true;
	CHECK(query(&f, 41, ENTELEA_E_STALE));
	f.identity.revoked = false;
	/* 同一主体换了安全版本也不能接管旧调用。 */
	f.channel.authenticated.security_revision++;
	f.identity.principal = f.channel.authenticated;
	f.policy.principal = f.identity.principal;
	CHECK(query(&f, 41, ENTELEA_E_PERM));
	CHECK(admit(&f, ENTELEA_E_CONFLICT, false));
	f.channel.authenticated.subject_id++;
	f.identity.principal = f.channel.authenticated;
	f.policy.principal = f.identity.principal;
	CHECK(query(&f, 41, ENTELEA_E_PERM));
	f.call = original;
	f.call.requester++;
	CHECK(admit(&f, ENTELEA_E_PERM, false));
	CHECK(f.medium.commits == 1);
	return true;
}

static bool refused(struct fixture *f, entelea_result_t expected)
{
	CHECK(admit(f, expected, false));
	CHECK(!f->broker.count && !f->broker.held_slots && !f->medium.stages);
	CHECK(!f->broker.held.cpu_us && !f->broker.held.memory_bytes);
	return true;
}

static bool check_gates(void)
{
	struct fixture f;

	CHECK(prepare(&f));
	f.current.now = boundary;
	CHECK(refused(&f, ENTELEA_E_TIMEOUT));
	f.current.now = before;
	f.identity.revoked = true;
	CHECK(refused(&f, ENTELEA_E_STALE));
	f.identity.revoked = false;
	f.qualification.expires = before;
	CHECK(refused(&f, ENTELEA_E_STALE));
	f.qualification.expires.ticks = 25;
	f.runtime.ready = false;
	CHECK(refused(&f, ENTELEA_E_UNAVAILABLE));
	f.runtime.ready = true;
	f.call.profile_epoch++;
	CHECK(refused(&f, ENTELEA_E_STALE));
	f.call.profile_epoch--;
	f.call.requester++;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.call.requester--;
	f.call.scope_digest[31] ^= 1;
	CHECK(refused(&f, ENTELEA_E_INVALID_SIG));
	f.call.scope_digest[31] ^= 1;
	f.call.resources[1].resource = 0;
	CHECK(refused(&f, ENTELEA_E_INVALID));

	CHECK(prepare(&f));
	f.policy.manifest.resources[0].access = ENTELEA_ACCESS_USE;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.policy.manifest = grant;
	f.policy.policy.resources[1].revision++;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.policy.policy = grant;
	f.policy.scope.limit.memory_bytes--;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.policy.scope = grant;
	f.policy.budget_id++;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.policy.budget_id--;
	f.approval.active = false;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.approval.active = true;
	f.approval.permit++;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.approval.permit--;
	f.approval.expires = before;
	CHECK(refused(&f, ENTELEA_E_STALE));
	f.approval.expires.ticks = 23;
	f.call.parent_goal++;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.call.parent_goal--;
	f.context.adapter_available = false;
	CHECK(refused(&f, ENTELEA_E_UNSUPPORTED));
	f.context.adapter_available = true;
	CHECK(admit(&f, ENTELEA_OK, false));
	return true;
}

/* 逐个限制维度，确认回执容量、调度槽、CPU 和内存不能互相替换。 */
static bool check_limits(void)
{
	const struct {
		size_t slots, records;
		struct entelea_call_budget capacity;
		entelea_result_t error;
	} cases[] = {
		{ 2, 1, { 200, 8192 }, ENTELEA_E_NOMEM },
		{ 1, 2, { 200, 8192 }, ENTELEA_E_BUSY },
		{ 2, 2, { 199, UINT64_MAX }, ENTELEA_E_BUSY },
		{ 2, 2, { UINT64_MAX, 8191 }, ENTELEA_E_BUSY },
	};
	struct fixture f;
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		CHECK(prepare_capacity(&f, cases[i].slots, cases[i].records,
				       cases[i].capacity));
		CHECK(admit(&f, ENTELEA_OK, false));
		CHECK(admit(&f, ENTELEA_OK, true));
		second(&f);
		CHECK(admit(&f, cases[i].error, false));
		CHECK(f.medium.commits == 1 && f.broker.count == 1);
		CHECK(query(&f, 41, ENTELEA_OK));
	}
	return true;
}

static bool check_arguments(void)
{
	struct fixture f;
	struct entelea_broker empty = { 0 };
	struct entelea_action_receipt receipt;
	struct entelea_broker_storage other;

	CHECK(prepare(&f));
	CHECK(entelea_broker_query(&empty, &f.context, 41, &receipt) ==
	      ENTELEA_E_STATE);
	CHECK(entelea_broker_admit(&f.broker, &f.context, &f.call, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_broker_recover(&empty, NULL) == ENTELEA_E_INVALID);
	CHECK(query(&f, 0, ENTELEA_E_INVALID));
	other = f.storage;
	CHECK(entelea_broker_recover(&f.broker, &other) == ENTELEA_E_CONFLICT);
	atomic_store(&f.broker.busy, true);
	CHECK(query(&f, 41, ENTELEA_E_BUSY));
	CHECK(entelea_broker_recover(&f.broker, &f.storage) == ENTELEA_E_BUSY);
	CHECK(admit(&f, ENTELEA_E_BUSY, false));
	atomic_store(&f.broker.busy, false);
	f.context.source_id = 0;
	CHECK(refused(&f, ENTELEA_E_INVALID));
	f.context.source_id = 8;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.context.source_id = 7;
	f.call.idempotency_key = 0;
	CHECK(refused(&f, ENTELEA_E_INVALID));
	f.call.idempotency_key = 88;
	f.approval.timebase.valid = false;
	CHECK(refused(&f, ENTELEA_E_STALE));
	f.approval.timebase = mapping;
	f.call.profile++;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.call.profile--;
	f.call.approval = 0;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.call.approval = 91;
	f.call.permit = 0;
	CHECK(refused(&f, ENTELEA_E_PERM));
	f.call.permit = 92;
	f.context.approval = NULL;
	CHECK(refused(&f, ENTELEA_E_PERM));
	return true;
}

static bool check_faults(void)
{
	const enum test_fault faults[] = {
		NO_WRITE, PARTIAL, AUDIT_FULL, AUDIT_IO, BAD_READBACK,
		LOST_BEFORE_COMMIT, LOST_AFTER_COMMIT, SPLIT_COMMIT,
		NO_ADVANCE, VERIFY_IO,
	};
	struct fixture f;
	size_t i;

	for (i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
		struct entelea_broker next = { 0 };
		struct entelea_admission out;
		enum test_fault fault = faults[i];
		bool published = fault == LOST_AFTER_COMMIT ||
				 fault == VERIFY_IO;
		entelea_result_t result = ENTELEA_E_IO;

		CHECK(prepare(&f));
		f.medium.fault = fault;
		if (fault == AUDIT_FULL)
			result = ENTELEA_E_NOMEM;
		if (fault == BAD_READBACK)
			result = ENTELEA_E_CORRUPT;
		CHECK(admit(&f, result, false));
		CHECK(f.broker.storage_failures == 1);
		CHECK(!f.broker.count && query(&f, 41, ENTELEA_E_PERM));
		if (fault >= LOST_BEFORE_COMMIT) {
			CHECK(f.broker.held_slots == 1 && f.broker.blocked);
			CHECK(f.broker.held.cpu_us == 100);
			CHECK(f.broker.held.memory_bytes == 4096);
			CHECK(admit(&f, ENTELEA_E_STATE, false));
		} else {
			CHECK(!f.broker.held_slots && !f.medium.commits);
			CHECK(!f.medium.heads[0] && !f.medium.heads[1]);
		}
		printf("fault=%u status=%d heads=%zu,%zu held=%zu\n",
		       (unsigned int)fault, (int)result, f.medium.heads[0],
		       f.medium.heads[1], f.broker.held_slots);

		/* 保留介质。旧服务退出后重建，不主动再提交原请求。 */
		f.medium.fault = NORMAL;
		if (fault == SPLIT_COMMIT) {
			CHECK(entelea_broker_recover(&next, &f.storage) ==
			      ENTELEA_E_CONFLICT);
			CHECK(next.blocked && !next.count);
			CHECK(entelea_broker_admit(&next, &f.context, &f.call,
						   &out) == ENTELEA_E_STATE);
			continue;
		}
		CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_OK);
		if (published) {
			CHECK(next.count == 1 && next.held_slots == 1);
			CHECK(next.held.memory_bytes == 4096);
		} else {
			CHECK(!next.count && !next.held_slots);
		}
		/* 模拟调用者显式重投。提交前故障可重新受理，已提交只查原项。 */
		CHECK(entelea_broker_admit(&next, &f.context, &f.call, &out) ==
		      ENTELEA_OK);
		CHECK(out.replay == published);
		CHECK(accepted(&out.receipt, 41) && next.count == 1);
		CHECK(f.medium.heads[0] == 1 && f.medium.heads[1] == 1);
	}
	return true;
}

/* 在测试介质中构造内容可读但相互矛盾的记录，区别于简单位损坏。 */
static bool seal(struct test_slot *s)
{
	size_t size = s->length - 32;

	return test_sha256(s->data, size, s->data + size) == ENTELEA_OK;
}

/* 按记录格式独立选取字节。重算两份摘要，确保真正走到领域校验。 */
static bool check_layout(void)
{
	const struct {
		size_t offset;
		uint8_t value;
		entelea_result_t error;
	} cases[] = {
		{ 0, 2, ENTELEA_E_CORRUPT }, /* 未知记录格式 */
		{ 1, 2, ENTELEA_E_CORRUPT }, /* 不能恢复成 RUNNING */
		{ 11, 2, ENTELEA_E_CONFLICT }, /* 起始序号应为 1 */
		{ 19, 42, ENTELEA_E_CORRUPT }, /* 请求与回执不同 */
		{ 27, 8, ENTELEA_E_CONFLICT }, /* 逻辑来源变化 */
		{ 43, 0, ENTELEA_E_CORRUPT }, /* 缺少主体 */
		{ 92, 1, ENTELEA_E_CORRUPT }, /* 时钟号超出 32 位 */
		{ 107, 20, ENTELEA_E_CORRUPT }, /* 受理时已经到期 */
		{ 139, 1, ENTELEA_E_CORRUPT }, /* 内存预留不符 */
		{ 140, 0xa2, ENTELEA_E_CORRUPT }, /* 旧片段 */
	};
	struct fixture f;
	struct test_slot original, *slot;
	size_t i;

	CHECK(prepare(&f) && admit(&f, ENTELEA_OK, false));
	slot = &f.medium.copies[0][0];
	original = *slot;
	CHECK(original.length == 140 + 220 + 97 + 32);
	f.broker.storage_failures = UINT64_MAX - 1;
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		*slot = original;
		slot->data[cases[i].offset] = cases[i].value;
		CHECK(seal(slot));
		f.medium.copies[1][0] = *slot;
		CHECK(entelea_broker_recover(&f.broker, &f.storage) ==
		      cases[i].error);
		CHECK(f.broker.storage_failures == UINT64_MAX);
		CHECK(f.broker.blocked && f.broker.held_slots == 1);
		CHECK(!f.broker.count && query(&f, 41, ENTELEA_E_PERM));
		CHECK(admit(&f, ENTELEA_E_STATE, false));
	}
	*slot = original;
	f.medium.copies[1][0] = original;
	CHECK(entelea_broker_recover(&f.broker, &f.storage) == ENTELEA_OK);
	CHECK(admit(&f, ENTELEA_OK, true) && f.medium.commits == 1);
	return true;
}

static bool check_recovery(void)
{
	struct fixture f;
	struct test_slot *s;
	struct test_slot original;
	struct entelea_broker next = { 0 };
	struct entelea_action_receipt receipt;

	CHECK(prepare_capacity(&f, 2, 4,
			       (struct entelea_call_budget){ 200, 8192 }));
	CHECK(admit(&f, ENTELEA_OK, false));
	second(&f);
	CHECK(admit(&f, ENTELEA_OK, false));
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_OK);
	CHECK(next.count == 2 && next.held_slots == 2);
	CHECK(next.held.cpu_us == 200 && next.held.memory_bytes == 8192);
	CHECK(entelea_broker_query(&next, &f.context, 42, &receipt) ==
	      ENTELEA_OK && accepted(&receipt, 42));

	s = &f.medium.copies[1][1];
	original = *s;
	s->data[10] ^= 1;
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_E_CORRUPT);
	CHECK(next.blocked && next.count == 1 && next.held_slots == 2);
	CHECK(entelea_broker_query(&next, &f.context, 41, &receipt) ==
	      ENTELEA_OK && accepted(&receipt, 41));
	CHECK(entelea_broker_query(&next, &f.context, 42, &receipt) ==
	      ENTELEA_E_PERM && accepted(&receipt, 41));
	CHECK(seal(s));
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_E_CONFLICT);

	/* 两副本校验值都正确，也不允许审计与账本分离。 */
	*s = original;
	s->data[s->length - 33] ^= 1;
	CHECK(seal(s));
	f.medium.copies[0][1] = *s;
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_E_CORRUPT);
	*s = original;
	f.medium.copies[0][1] = original;
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_OK);
	CHECK(next.count == 2 && !next.blocked);

	/* 重复第一笔，单独修正账本和审计的序号。每条合法，合并后冲突。 */
	*s = f.medium.copies[0][0];
	s->data[11] = 2;
	s->data[140 + 220 + 8] = 2;
	CHECK(seal(s));
	f.medium.copies[0][1] = *s;
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_E_CONFLICT);
	CHECK(next.blocked && next.count == 1 && next.held_slots == 2);
	*s = original;
	f.medium.copies[0][1] = original;

	/* 连续两次恢复同一份回退的提交点，第二次也不能吞掉缺口。 */
	f.medium.heads[0] = f.medium.heads[1] = 1;
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_E_CONFLICT);
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_E_CONFLICT);
	CHECK(next.blocked && next.held_slots == 2);
	CHECK(next.committed_floor == 2);
	f.medium.heads[0] = f.medium.heads[1] = 2;
	CHECK(entelea_broker_recover(&next, &f.storage) == ENTELEA_OK);

	/* 缩小可用额度的全新服务不能无条件承接两条旧预留。 */
	struct entelea_broker smaller = { 0 };
	struct entelea_broker_storage reduced = f.storage;

	reduced.capacity.cpu_us--;
	CHECK(entelea_broker_recover(&smaller, &reduced) ==
	      ENTELEA_E_CONFLICT);
	CHECK(smaller.blocked && smaller.count == 1);

	/* 同一介质交给另一逻辑来源，不能接管旧记录。 */
	struct entelea_broker other = { 0 };
	struct entelea_broker_storage wrong = f.storage;

	wrong.source_id++;
	CHECK(entelea_broker_recover(&other, &wrong) == ENTELEA_E_CONFLICT);
	CHECK(other.blocked && !other.count);
	return true;
}

struct attempt {
	struct entelea_broker *broker;
	const struct entelea_broker_context *context;
	const struct entelea_action_envelope *call;
	HANDLE start;
	entelea_result_t result;
	struct entelea_admission out;
};

static unsigned int __stdcall compete(void *data)
{
	struct attempt *a = data;

	if (WaitForSingleObject(a->start, 5000) != WAIT_OBJECT_0)
		return 1;
	a->result = entelea_broker_admit(a->broker, a->context, a->call,
					 &a->out);
	return 0;
}

/* 两个真实线程各带一份有效审批，共用同一个 Broker 和最后一份额度。 */
static bool check_race(void)
{
	struct fixture f, g;
	struct attempt args[2] = { 0 };
	HANDLE start, threads[2];
	unsigned int i, winner;
	DWORD code;

	CHECK(prepare(&f) && prepare(&g));
	second(&g);
	start = CreateEventW(NULL, TRUE, FALSE, NULL);
	CHECK(start);
	for (i = 0; i < 2; i++) {
		args[i].broker = &f.broker;
		args[i].context = i ? &g.context : &f.context;
		args[i].call = i ? &g.call : &f.call;
		args[i].start = start;
		threads[i] = (HANDLE)_beginthreadex(NULL, 0, compete, &args[i],
						    0, NULL);
		if (!threads[i]) {
			/* 不让已启动的线程在夹具退出作用域后再访问它。 */
			SetEvent(start);
			if (i) {
				WaitForSingleObject(threads[0], INFINITE);
				CloseHandle(threads[0]);
			}
			CloseHandle(start);
			return false;
		}
	}
	CHECK(SetEvent(start));
	CHECK(WaitForMultipleObjects(2, threads, TRUE, 10000) == WAIT_OBJECT_0);
	for (i = 0; i < 2; i++) {
		CHECK(GetExitCodeThread(threads[i], &code) && !code);
		CHECK(CloseHandle(threads[i]));
	}
	CHECK(CloseHandle(start));
	winner = args[0].result == ENTELEA_OK ? 0U : 1U;
	CHECK(args[winner].result == ENTELEA_OK);
	CHECK(args[1 - winner].result == ENTELEA_E_BUSY);
	CHECK(!args[winner].out.replay);
	CHECK(accepted(&args[winner].out.receipt, 41 + winner));
	CHECK(f.broker.count == 1 && f.broker.held_slots == 1);
	CHECK(f.broker.held.cpu_us == 100);
	CHECK(f.broker.held.memory_bytes == 4096);
	CHECK(f.medium.commits == 1);
	return true;
}

int main(void)
{
	unsigned int i;

	if (!check_arguments() || !check_gates() || !check_limits() ||
	    !check_replay() || !check_faults() ||
	    !check_layout() || !check_recovery())
		return 1;
	for (i = 0; i < 32; i++)
		if (!check_race())
			return 1;
	return 0;
}
