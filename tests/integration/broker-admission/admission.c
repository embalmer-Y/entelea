/* SPDX-License-Identifier: Apache-2.0 */
#include <broker_fixture.h>

#include "host_diagnostics.h"

#include <process.h>
#include <windows.h>

static bool prepare(struct fixture *fixture)
{
	return prepare_capacity(fixture, 2, 4, grant.limit);
}

static bool accepted(const struct entelea_action_receipt *receipt,
		     uint64_t request_id)
{
	return receipt->request_id == request_id && receipt->source_id == 7 &&
	       receipt->state == ENTELEA_RECEIPT_STATE_ACCEPTED &&
	       receipt->result == ENTELEA_PENDING &&
	       receipt->effect == ENTELEA_RECEIPT_EFFECT_NONE;
}

static bool admit(struct fixture *fixture,
		  entelea_result_t expected, bool replay)
{
	struct entelea_admission out;
	uint8_t saved[sizeof(out)];
	entelea_result_t result;

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	result = entelea_broker_admit(&fixture->broker, &fixture->context,
				      &fixture->call, &out);
	CHECK(result == expected);
	if (result != ENTELEA_OK)
		CHECK(!memcmp(saved, &out, sizeof(saved)));
	else
		CHECK(accepted(&out.receipt,
			       fixture->call.request.request_id) &&
		      out.replay == replay);
	return true;
}

static bool query(struct fixture *fixture,
		  uint64_t request_id, entelea_result_t expected)
{
	struct entelea_action_receipt out;
	uint8_t saved[sizeof(out)];

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	CHECK(entelea_broker_query(&fixture->broker, &fixture->context,
				   request_id, &out) ==
	      expected);
	if (expected == ENTELEA_OK)
		CHECK(accepted(&out, request_id));
	else
		CHECK(!memcmp(saved, &out, sizeof(saved)));
	return true;
}

/* 两笔申请各自有独立批准的规范摘要。原样重投不重复计量。 */
static void second(struct fixture *fixture)
{
	fixture->call.request.request_id = 42;
	fixture->call.idempotency_key = 89;
	memcpy(fixture->approval.call_digest, approved_second, 32);
}

static bool check_replay(void)
{
	struct fixture fixture;
	struct entelea_action_envelope original;
	struct entelea_host_diagnostic_record record = { 0 };
	struct entelea_host_diagnostics diag = { 0 };
	struct entelea_host_event event = { .kind = ENTELEA_HOST_QUEUED };
	size_t i;

	CHECK(prepare(&fixture));
	CHECK(entelea_host_diagnostics_bind(&diag, &record) == ENTELEA_OK);
	for (i = 0; i <= ENTELEA_HOST_EVENT_CAPACITY; i++)
		entelea_host_diagnostics_note(&diag, event);
	CHECK(record.count == 8 && record.dropped == 1);
	CHECK(admit(&fixture, ENTELEA_OK, false));
	original = fixture.call;
	memset(&fixture.call, 0, sizeof(fixture.call));
	CHECK(query(&fixture, 41, ENTELEA_OK));
	fixture.call = original;
	CHECK(admit(&fixture, ENTELEA_OK, true));
	CHECK(fixture.medium.heads[0] == 1 && fixture.medium.heads[1] == 1);
	CHECK(record.count == 8 && record.dropped == 1);
	CHECK(entelea_host_diagnostics_unbind(&diag) == ENTELEA_OK);

	/* 请求已到期且目标离线。授权查询和原样重投不产生新执行权。 */
	fixture.current.now = boundary;
	fixture.runtime.ready = false;
	CHECK(query(&fixture, 41, ENTELEA_OK));
	CHECK(admit(&fixture, ENTELEA_OK, true));
	fixture.current.now = before;
	fixture.runtime.ready = true;
	fixture.context.source_id++;
	CHECK(admit(&fixture, ENTELEA_E_CONFLICT, false));
	fixture.context.source_id--;
	fixture.call.arguments[7]++;
	CHECK(admit(&fixture, ENTELEA_E_CONFLICT, false));
	fixture.call = original;
	fixture.call.target.generation++;
	CHECK(admit(&fixture, ENTELEA_E_CONFLICT, false));
	fixture.call = original;
	fixture.call.budget.memory_bytes++;
	CHECK(admit(&fixture, ENTELEA_E_CONFLICT, false));
	fixture.call = original;
	fixture.call.idempotency_key++;
	CHECK(admit(&fixture, ENTELEA_E_CONFLICT, false));
	fixture.call = original;
	fixture.call.request.request_id++;
	CHECK(admit(&fixture, ENTELEA_E_CONFLICT, false));
	second(&fixture);
	CHECK(admit(&fixture, ENTELEA_E_BUSY, false));
	CHECK(fixture.medium.commits == 1 && fixture.medium.stages == 4);
	CHECK(fixture.broker.held_slots == 1 &&
	      fixture.broker.held.cpu_us == 100);
	CHECK(fixture.broker.held.memory_bytes == 4096 &&
	      fixture.broker.count == 1);

	/* 主体已无查询权时，不区分记录不存在和对方无权。 */
	fixture.policy.can_query = false;
	fixture.call = original;
	CHECK(admit(&fixture, ENTELEA_E_PERM, false));
	CHECK(query(&fixture, 41, ENTELEA_E_PERM) &&
	      query(&fixture, 42, ENTELEA_E_PERM));
	fixture.policy.can_query = true;
	fixture.identity.revoked = true;
	CHECK(query(&fixture, 41, ENTELEA_E_STALE));
	fixture.identity.revoked = false;
	/* 同一主体换了安全版本也不能接管旧调用。 */
	fixture.channel.authenticated.security_revision++;
	fixture.identity.principal = fixture.channel.authenticated;
	fixture.policy.principal = fixture.identity.principal;
	CHECK(query(&fixture, 41, ENTELEA_E_PERM));
	CHECK(admit(&fixture, ENTELEA_E_CONFLICT, false));
	fixture.channel.authenticated.subject_id++;
	fixture.identity.principal = fixture.channel.authenticated;
	fixture.policy.principal = fixture.identity.principal;
	CHECK(query(&fixture, 41, ENTELEA_E_PERM));
	fixture.call = original;
	fixture.call.requester++;
	CHECK(admit(&fixture, ENTELEA_E_PERM, false));
	CHECK(fixture.medium.commits == 1);
	return true;
}

static bool refused(struct fixture *fixture, entelea_result_t expected)
{
	CHECK(admit(fixture, expected, false));
	CHECK(!fixture->broker.count && !fixture->broker.held_slots &&
	      !fixture->medium.stages);
	CHECK(!fixture->broker.held.cpu_us &&
	      !fixture->broker.held.memory_bytes);
	return true;
}

static bool check_gates(void)
{
	struct fixture fixture;

	CHECK(prepare(&fixture));
	fixture.current.now = boundary;
	CHECK(refused(&fixture, ENTELEA_E_TIMEOUT));
	fixture.current.now = before;
	fixture.identity.revoked = true;
	CHECK(refused(&fixture, ENTELEA_E_STALE));
	fixture.identity.revoked = false;
	fixture.qualification.expires = before;
	CHECK(refused(&fixture, ENTELEA_E_STALE));
	fixture.qualification.expires.ticks = 25;
	fixture.runtime.ready = false;
	CHECK(refused(&fixture, ENTELEA_E_UNAVAILABLE));
	fixture.runtime.ready = true;
	fixture.call.profile_epoch++;
	CHECK(refused(&fixture, ENTELEA_E_STALE));
	fixture.call.profile_epoch--;
	fixture.call.requester++;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.call.requester--;
	fixture.call.scope_digest[31] ^= 1;
	CHECK(refused(&fixture, ENTELEA_E_INVALID_SIG));
	fixture.call.scope_digest[31] ^= 1;
	fixture.call.resources[1].resource = 0;
	CHECK(refused(&fixture, ENTELEA_E_INVALID));

	CHECK(prepare(&fixture));
	fixture.policy.manifest.resources[0].access = ENTELEA_ACCESS_USE;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.policy.manifest = grant;
	fixture.policy.policy.resources[1].revision++;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.policy.policy = grant;
	fixture.policy.scope.limit.memory_bytes--;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.policy.scope = grant;
	fixture.policy.budget_id++;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.policy.budget_id--;
	fixture.approval.active = false;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.approval.active = true;
	fixture.approval.permit++;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.approval.permit--;
	fixture.approval.expires = before;
	CHECK(refused(&fixture, ENTELEA_E_STALE));
	fixture.approval.expires.ticks = 23;
	fixture.call.parent_goal++;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.call.parent_goal--;
	fixture.context.adapter_available = false;
	CHECK(refused(&fixture, ENTELEA_E_UNSUPPORTED));
	fixture.context.adapter_available = true;
	CHECK(admit(&fixture, ENTELEA_OK, false));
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
	struct fixture fixture;
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		CHECK(prepare_capacity(&fixture, cases[i].slots,
				       cases[i].records,
				       cases[i].capacity));
		CHECK(admit(&fixture, ENTELEA_OK, false));
		CHECK(admit(&fixture, ENTELEA_OK, true));
		second(&fixture);
		CHECK(admit(&fixture, cases[i].error, false));
		CHECK(fixture.medium.commits == 1 && fixture.broker.count == 1);
		CHECK(query(&fixture, 41, ENTELEA_OK));
	}
	return true;
}

static bool check_arguments(void)
{
	struct fixture fixture;
	struct entelea_broker empty = { 0 };
	struct entelea_action_receipt receipt;
	struct entelea_broker_storage other;

	CHECK(prepare(&fixture));
	CHECK(entelea_broker_query(&empty, &fixture.context, 41, &receipt) ==
	      ENTELEA_E_STATE);
	CHECK(entelea_broker_admit(&fixture.broker, &fixture.context,
				   &fixture.call, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_broker_recover(&empty, NULL) == ENTELEA_E_INVALID);
	CHECK(query(&fixture, 0, ENTELEA_E_INVALID));
	other = fixture.storage;
	CHECK(entelea_broker_recover(&fixture.broker,
				     &other) == ENTELEA_E_CONFLICT);
	atomic_store(&fixture.broker.busy, true);
	CHECK(query(&fixture, 41, ENTELEA_E_BUSY));
	CHECK(entelea_broker_recover(&fixture.broker,
				     &fixture.storage) == ENTELEA_E_BUSY);
	CHECK(admit(&fixture, ENTELEA_E_BUSY, false));
	atomic_store(&fixture.broker.busy, false);
	fixture.context.source_id = 0;
	CHECK(refused(&fixture, ENTELEA_E_INVALID));
	fixture.context.source_id = 8;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.context.source_id = 7;
	fixture.call.idempotency_key = 0;
	CHECK(refused(&fixture, ENTELEA_E_INVALID));
	fixture.call.idempotency_key = 88;
	fixture.approval.timebase.valid = false;
	CHECK(refused(&fixture, ENTELEA_E_STALE));
	fixture.approval.timebase = mapping;
	fixture.call.profile++;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.call.profile--;
	fixture.call.approval = 0;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.call.approval = 91;
	fixture.call.permit = 0;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	fixture.call.permit = 92;
	fixture.context.approval = NULL;
	CHECK(refused(&fixture, ENTELEA_E_PERM));
	return true;
}

static bool check_faults(void)
{
	const enum test_fault faults[] = {
		NO_WRITE, PARTIAL, AUDIT_FULL, AUDIT_IO, BAD_READBACK,
		LOST_BEFORE_COMMIT, LOST_AFTER_COMMIT, SPLIT_COMMIT,
		NO_ADVANCE, VERIFY_IO,
	};
	struct fixture fixture;
	size_t i;

	for (i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
		struct entelea_broker next = { 0 };
		struct entelea_admission out;
		enum test_fault fault = faults[i];
		bool published = fault == LOST_AFTER_COMMIT ||
				 fault == VERIFY_IO;
		entelea_result_t result = ENTELEA_E_IO;

		CHECK(prepare(&fixture));
		fixture.medium.fault = fault;
		if (fault == AUDIT_FULL)
			result = ENTELEA_E_NOMEM;
		if (fault == BAD_READBACK)
			result = ENTELEA_E_CORRUPT;
		CHECK(admit(&fixture, result, false));
		CHECK(fixture.broker.storage_failures == 1);
		CHECK(!fixture.broker.count &&
		      query(&fixture, 41, ENTELEA_E_PERM));
		if (fault >= LOST_BEFORE_COMMIT) {
			CHECK(fixture.broker.held_slots == 1 &&
			      fixture.broker.blocked);
			CHECK(fixture.broker.held.cpu_us == 100);
			CHECK(fixture.broker.held.memory_bytes == 4096);
			CHECK(admit(&fixture, ENTELEA_E_STATE, false));
		} else {
			CHECK(!fixture.broker.held_slots &&
			      !fixture.medium.commits);
			CHECK(!fixture.medium.heads[0] &&
			      !fixture.medium.heads[1]);
		}
		printf("fault=%u status=%d heads=%zu,%zu held=%zu\n",
		       (unsigned int)fault, (int)result,
		       fixture.medium.heads[0],
		       fixture.medium.heads[1], fixture.broker.held_slots);

		/* 保留介质。旧服务退出后重建，不主动再提交原请求。 */
		fixture.medium.fault = NORMAL;
		if (fault == SPLIT_COMMIT) {
			CHECK(entelea_broker_recover(&next, &fixture.storage) ==
			      ENTELEA_E_CONFLICT);
			CHECK(next.blocked && !next.count);
			CHECK(entelea_broker_admit(&next, &fixture.context,
						   &fixture.call,
						   &out) == ENTELEA_E_STATE);
			continue;
		}
		CHECK(entelea_broker_recover(&next,
					     &fixture.storage) == ENTELEA_OK);
		if (published) {
			CHECK(next.count == 1 && next.held_slots == 1);
			CHECK(next.held.memory_bytes == 4096);
		} else {
			CHECK(!next.count && !next.held_slots);
		}
		/* 模拟调用者显式重投。提交前故障可重新受理，已提交只查原项。 */
		CHECK(entelea_broker_admit(&next, &fixture.context,
					   &fixture.call, &out) ==
		      ENTELEA_OK);
		CHECK(out.replay == published);
		CHECK(accepted(&out.receipt, 41) && next.count == 1);
		CHECK(fixture.medium.heads[0] == 1 &&
		      fixture.medium.heads[1] == 1);
	}
	return true;
}

/* 在测试介质中构造内容可读但相互矛盾的记录，区别于简单位损坏。 */
static bool seal(struct test_slot *slot)
{
	size_t size = slot->length - 32;

	return test_sha256(slot->data, size, slot->data + size) == ENTELEA_OK;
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
	struct fixture fixture;
	struct test_slot original, *slot;
	size_t i;

	CHECK(prepare(&fixture) && admit(&fixture, ENTELEA_OK, false));
	slot = &fixture.medium.copies[0][0];
	original = *slot;
	CHECK(original.length == 140 + 220 + 97 + 32);
	fixture.broker.storage_failures = UINT64_MAX - 1;
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		*slot = original;
		slot->data[cases[i].offset] = cases[i].value;
		CHECK(seal(slot));
		fixture.medium.copies[1][0] = *slot;
		CHECK(entelea_broker_recover(&fixture.broker,
					     &fixture.storage) ==
		      cases[i].error);
		CHECK(fixture.broker.storage_failures == UINT64_MAX);
		CHECK(fixture.broker.blocked && fixture.broker.held_slots == 1);
		CHECK(!fixture.broker.count &&
		      query(&fixture, 41, ENTELEA_E_PERM));
		CHECK(admit(&fixture, ENTELEA_E_STATE, false));
	}
	*slot = original;
	fixture.medium.copies[1][0] = original;
	CHECK(entelea_broker_recover(&fixture.broker,
				     &fixture.storage) == ENTELEA_OK);
	CHECK(admit(&fixture, ENTELEA_OK, true) && fixture.medium.commits == 1);
	return true;
}

static bool check_recovery(void)
{
	struct fixture fixture;
	struct test_slot *slot;
	struct test_slot original;
	struct entelea_broker next = { 0 };
	struct entelea_action_receipt receipt;

	CHECK(prepare_capacity(&fixture, 2, 4,
			       (struct entelea_call_budget){ 200, 8192 }));
	CHECK(admit(&fixture, ENTELEA_OK, false));
	second(&fixture);
	CHECK(admit(&fixture, ENTELEA_OK, false));
	CHECK(entelea_broker_recover(&next, &fixture.storage) == ENTELEA_OK);
	CHECK(next.count == 2 && next.held_slots == 2);
	CHECK(next.held.cpu_us == 200 && next.held.memory_bytes == 8192);
	CHECK(entelea_broker_query(&next, &fixture.context, 42, &receipt) ==
	      ENTELEA_OK && accepted(&receipt, 42));

	slot = &fixture.medium.copies[1][1];
	original = *slot;
	slot->data[10] ^= 1;
	CHECK(entelea_broker_recover(&next,
				     &fixture.storage) == ENTELEA_E_CORRUPT);
	CHECK(next.blocked && next.count == 1 && next.held_slots == 2);
	CHECK(entelea_broker_query(&next, &fixture.context, 41, &receipt) ==
	      ENTELEA_OK && accepted(&receipt, 41));
	CHECK(entelea_broker_query(&next, &fixture.context, 42, &receipt) ==
	      ENTELEA_E_PERM && accepted(&receipt, 41));
	CHECK(seal(slot));
	CHECK(entelea_broker_recover(&next,
				     &fixture.storage) == ENTELEA_E_CONFLICT);

	/* 两副本校验值都正确，也不允许审计与账本分离。 */
	*slot = original;
	slot->data[slot->length - 33] ^= 1;
	CHECK(seal(slot));
	fixture.medium.copies[0][1] = *slot;
	CHECK(entelea_broker_recover(&next,
				     &fixture.storage) == ENTELEA_E_CORRUPT);
	*slot = original;
	fixture.medium.copies[0][1] = original;
	CHECK(entelea_broker_recover(&next, &fixture.storage) == ENTELEA_OK);
	CHECK(next.count == 2 && !next.blocked);

	/* 重复第一笔，单独修正账本和审计的序号。每条合法，合并后冲突。 */
	*slot = fixture.medium.copies[0][0];
	slot->data[11] = 2;
	slot->data[140 + 220 + 8] = 2;
	CHECK(seal(slot));
	fixture.medium.copies[0][1] = *slot;
	CHECK(entelea_broker_recover(&next,
				     &fixture.storage) == ENTELEA_E_CONFLICT);
	CHECK(next.blocked && next.count == 1 && next.held_slots == 2);
	*slot = original;
	fixture.medium.copies[0][1] = original;

	/* 连续两次恢复同一份回退的提交点，第二次也不能吞掉缺口。 */
	fixture.medium.heads[0] = fixture.medium.heads[1] = 1;
	CHECK(entelea_broker_recover(&next,
				     &fixture.storage) == ENTELEA_E_CONFLICT);
	CHECK(entelea_broker_recover(&next,
				     &fixture.storage) == ENTELEA_E_CONFLICT);
	CHECK(next.blocked && next.held_slots == 2);
	CHECK(next.committed_floor == 2);
	fixture.medium.heads[0] = fixture.medium.heads[1] = 2;
	CHECK(entelea_broker_recover(&next, &fixture.storage) == ENTELEA_OK);

	/* 缩小可用额度的全新服务不能无条件承接两条旧预留。 */
	struct entelea_broker smaller = { 0 };
	struct entelea_broker_storage reduced = fixture.storage;

	reduced.capacity.cpu_us--;
	CHECK(entelea_broker_recover(&smaller, &reduced) ==
	      ENTELEA_E_CONFLICT);
	CHECK(smaller.blocked && smaller.count == 1);

	/* 同一介质交给另一逻辑来源，不能接管旧记录。 */
	struct entelea_broker other = { 0 };
	struct entelea_broker_storage wrong = fixture.storage;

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
	struct attempt *attempt = data;

	if (WaitForSingleObject(attempt->start, 5000) != WAIT_OBJECT_0)
		return 1;
	attempt->result = entelea_broker_admit(attempt->broker,
					       attempt->context, attempt->call,
					 &attempt->out);
	return 0;
}

/* 两个真实线程各带一份有效审批，共用同一个 Broker 和最后一份额度。 */
static bool check_race(void)
{
	struct fixture fixture, other_fixture;
	struct attempt args[2] = { 0 };
	HANDLE start, threads[2];
	unsigned int i, winner;
	DWORD code;

	CHECK(prepare(&fixture) && prepare(&other_fixture));
	second(&other_fixture);
	start = CreateEventW(NULL, TRUE, FALSE, NULL);
	CHECK(start);
	for (i = 0; i < 2; i++) {
		args[i].broker = &fixture.broker;
		args[i].context = i ? &other_fixture.context : &fixture.context;
		args[i].call = i ? &other_fixture.call : &fixture.call;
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
	CHECK(fixture.broker.count == 1 && fixture.broker.held_slots == 1);
	CHECK(fixture.broker.held.cpu_us == 100);
	CHECK(fixture.broker.held.memory_bytes == 4096);
	CHECK(fixture.medium.commits == 1);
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
