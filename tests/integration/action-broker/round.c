/* SPDX-License-Identifier: Apache-2.0 */
#include <action_fixture.h>

/*
 * 从执行端观察调用的先后次序。每项始终同时核对操作和请求号，避免两个
 * 任务的次数刚好相抵。记录满时测试必须失败，不能覆盖先前的调用。
 */
struct invocation {
	uint32_t operation;
	uint64_t request_id;
};

static struct invocation calls[12];
static size_t count;

static entelea_result_t trace(void *context, uint32_t operation,
			      const struct entelea_broker_job *job,
			      struct entelea_broker_evidence *out)
{
	if (count == sizeof(calls) / sizeof(calls[0]))
		return ENTELEA_E_RANGE;
	calls[count++] = (struct invocation){ operation, job->ref.request };
	return invoke(context, operation, job, out);
}

/* 按显式指定的类别签发提案。排队以后不再补签。 */
static bool enqueue(uint64_t request_id, bool cancel,
		    struct entelea_broker_ticket *ticket)
{
	struct entelea_broker_proposal proposal;

	if (cancel)
		proposal = make_proposal(request_id, 3, ENTELEA_OP_CANCEL);
	else
		proposal = make_proposal(request_id, 1, 0);
	CHECK(issue(&proposal));
	CHECK(!entelea_broker_enqueue(&fixture->broker, &fixture->context,
				      &proposal, ticket));
	return true;
}

/*
 * 41 正在运行，43 和 44 先排普通队列，最后才排取消 41 的控制请求 42。
 * 同一轮必须先发停，再取停止证明并结算 42，最后至多交接一个新任务。
 */
static bool mixed_round(void)
{
	static const struct invocation expected[] = {
		{ ENTELEA_INTERRUPT, 41 }, { ENTELEA_POLL, 41 },
		{ ENTELEA_PREPARE, 43 }, { ENTELEA_DISPATCH, 43 },
	};
	struct entelea_broker_ticket control, first, next;
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	struct entelea_admission out;
	size_t i;

	CHECK(setup(3));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal));
	CHECK(!entelea_broker_submit(&fixture->broker, &fixture->context,
				     &proposal, &out));
	CHECK(!entelea_broker_step(&fixture->broker));
	CHECK(enqueue(43, false, &first) && enqueue(44, false, &next));
	CHECK(enqueue(42, true, &control));
	lab.next = event(41, 1, ENTELEA_STOPPED);
	count = 0;
	lab.ports.invoke = trace;
	CHECK(!entelea_broker_step(&fixture->broker));
	CHECK(count == sizeof(expected) / sizeof(expected[0]));
	for (i = 0; i < count; i++) {
		CHECK(calls[i].operation == expected[i].operation);
		CHECK(calls[i].request_id == expected[i].request_id);
	}

	/* 票据给出受理时的副本，当前回执应已反映刚刚取得的停止证明。 */
	CHECK(!entelea_broker_take(&fixture->broker, &fixture->context,
				   control, &out));
	CHECK(out.receipt.request_id == 42 &&
	      out.receipt.result == ENTELEA_PENDING);
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      42, &view));
	CHECK(view.receipt.result == ENTELEA_OK);
	CHECK(!entelea_broker_take(&fixture->broker, &fixture->context,
				   first, &out));
	CHECK(out.receipt.request_id == 43 && !out.replay);
	CHECK(entelea_broker_take(&fixture->broker, &fixture->context,
				  next, &out) == ENTELEA_PENDING);
	CHECK(out.receipt.request_id == 43 && lab.executed == 2);
	return true;
}

/* 同级的两次轮询各报不同错误。首错必须保留，第二项也必须获得处理。 */
static entelea_result_t fail_poll(void *context, uint32_t operation,
				  const struct entelea_broker_job *job,
				  struct entelea_broker_evidence *out)
{
	if (operation == ENTELEA_POLL)
		lab.error[operation] = job->ref.request == 41 ?
			ENTELEA_E_IO : ENTELEA_E_BUSY;
	return trace(context, operation, job, out);
}

static bool equal_priority(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	struct entelea_admission out;
	uint64_t request_id;

	CHECK(setup(2));
	for (request_id = 41; request_id <= 42; request_id++) {
		proposal = make_proposal(request_id, 1, 0);
		CHECK(issue(&proposal));
		CHECK(!entelea_broker_submit(&fixture->broker,
					     &fixture->context, &proposal,
					     &out));
		CHECK(!entelea_broker_step(&fixture->broker));
	}
	count = 0;
	lab.ports.invoke = fail_poll;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_IO);
	CHECK(count == 2 && calls[0].operation == ENTELEA_POLL &&
	      calls[1].operation == ENTELEA_POLL);
	CHECK(calls[0].request_id == 41 && calls[1].request_id == 42);
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      42, &view));
	CHECK(view.port_error == ENTELEA_E_BUSY && lab.executed == 2);
	return true;
}

/* 准备期间目录更换命令。第二个用例还同时到期，须先报告期限错误。 */
static entelea_result_t change_command(void *context, uint32_t operation,
				       const struct entelea_broker_job *job,
				       struct entelea_broker_evidence *out)
{
	if (operation == ENTELEA_PREPARE) {
		lab.table[0].rule.command[0]++;
		if (lab.jump)
			fixture->current.now.ticks = lab.jump;
	}
	return trace(context, operation, job, out);
}

static bool recheck_after_prepare(uint64_t ticks, entelea_result_t expected)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	struct entelea_admission out;

	CHECK(setup(1));
	count = 0;
	lab.ports.invoke = change_command;
	lab.jump = ticks;
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal));
	CHECK(!entelea_broker_submit(&fixture->broker, &fixture->context,
				     &proposal, &out));
	CHECK(entelea_broker_step(&fixture->broker) == expected);
	CHECK(count == 2 && calls[0].operation == ENTELEA_PREPARE &&
	      calls[1].operation == ENTELEA_INTERRUPT);
	CHECK(!lab.executed && !lab.calls[ENTELEA_DISPATCH]);
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &view));
	CHECK(view.reason == expected && !view.released);
	return true;
}

/*
 * 受理后撤权。原样重投可读到原回执，但不能重占额度或借此跳过交接前
 * 的复核。相同请求号换去重键要拒绝，失败不改上一份成功输出。
 */
static bool replay_after_revocation(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_admission out;
	uint8_t saved[sizeof(out)];
	size_t commits;

	CHECK(setup(1));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal));
	CHECK(!entelea_broker_submit(&fixture->broker, &fixture->context,
				     &proposal, &out));
	CHECK(!out.replay && out.receipt.result == ENTELEA_PENDING);
	commits = fixture->medium.commits;
	lab.table[0].rule.enabled = false;
	CHECK(!entelea_broker_submit(&fixture->broker, &fixture->context,
				     &proposal, &out));
	CHECK(out.replay && out.receipt.request_id == 41);
	memcpy(saved, &out, sizeof(saved));
	proposal.idempotency_key++;
	CHECK(entelea_broker_submit(&fixture->broker, &fixture->context,
				    &proposal, &out) == ENTELEA_E_CONFLICT);
	CHECK(!memcmp(saved, &out, sizeof(saved)));
	CHECK(fixture->medium.commits == commits);
	CHECK(fixture->broker.count == 1 && fixture->broker.held_slots == 1);
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_PERM);
	CHECK(!lab.executed && !lab.calls[ENTELEA_PREPARE]);
	return true;
}

int main(void)
{
	if (!replay_after_revocation())
		return 1;
	puts("PASS: Broker replay after revocation and changed key");
	if (!mixed_round() || !equal_priority())
		return 1;
	puts("PASS: Broker round order and equal-priority failures");
	if (!recheck_after_prepare(19, ENTELEA_E_STALE) ||
	    !recheck_after_prepare(20, ENTELEA_E_TIMEOUT))
		return 1;
	puts("PASS: Broker authorization recheck after preparation");
	return 0;
}
