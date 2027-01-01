/* SPDX-License-Identifier: Apache-2.0 */
#include "fixture.h"

static entelea_result_t step(void)
{
	return entelea_host_runtime_step_broker(runtime);
}

static entelea_result_t inspect(struct entelea_broker_view *out)
{
	return entelea_host_runtime_inspect(runtime, &fixture->context,
					    41, out);
}

/* 入队和受理分开观察。出错的交接仍可能有持久化的受理记录。 */
static bool launch(struct entelea_broker_proposal proposal,
		   entelea_result_t expected)
{
	struct entelea_broker_ticket ticket;
	struct entelea_admission admission;

	CHECK(issue(&proposal));
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					    &proposal, &ticket));
	proposal.arguments[0]++;
	CHECK(entelea_host_runtime_take(runtime, &fixture->context,
					ticket, &admission) ==
	      ENTELEA_PENDING);
	CHECK(step() == expected);
	CHECK(!entelea_host_runtime_take(runtime, &fixture->context,
					 ticket, &admission));
	CHECK(admission.receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED);
	CHECK(entelea_host_runtime_take(runtime, &fixture->context,
					ticket, &admission) ==
	      ENTELEA_E_STALE);
	return true;
}

static bool replay(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_admission admission;
	struct entelea_broker_view view;

	CHECK(boot());
	proposal = make_proposal(41, 1, 0);
	proposal.request.idempotent = false;
	lab.error[ENTELEA_DISPATCH] = ENTELEA_E_IO;
	CHECK(launch(proposal, ENTELEA_E_IO));
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					    &proposal, &ticket));
	CHECK(!step());
	CHECK(!entelea_host_runtime_take(runtime, &fixture->context, ticket,
					 &admission) && admission.replay);
	CHECK(lab.executed == 1 && lab.calls[ENTELEA_DISPATCH] == 1);
	lab.next = event(41, 1, ENTELEA_RESULT);
	lab.next.ref.writer++;
	CHECK(step() == ENTELEA_E_CONFLICT);
	lab.next.ref.writer--;
	lab.next.ref.generation++;
	CHECK(step() == ENTELEA_E_CONFLICT);
	lab.next.ref.generation--;
	lab.next.length = 1;
	lab.next.data[0] = 9;
	lab.trust = ENTELEA_E_INVALID_SIG;
	CHECK(step() == ENTELEA_E_INVALID_SIG);
	CHECK(lab.next.sequence && !test.committed.positions[0].sequence);
	lab.trust = 0;
	lab.error[ENTELEA_ACK_RESULT] = ENTELEA_E_IO;
	CHECK(step() == ENTELEA_E_IO);
	CHECK(!lab.next.sequence && !inspect(&view));
	CHECK(!view.receipt.result && view.length == 1 && view.data[0] == 9);
	CHECK(!view.released && !view.acknowledged);
	lab.next = event(41, 2, ENTELEA_CLEANED);
	CHECK(step() == ENTELEA_E_IO);
	CHECK(!inspect(&view) && view.cleaned && !view.released);
	lab.error[ENTELEA_ACK_RESULT] = 0;
	CHECK(!step());
	CHECK(!inspect(&view) && view.released && view.acknowledged);
	CHECK(lab.calls[ENTELEA_ACK_RESULT] == 3 && lab.executed == 1);
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

/* 可信通道获得两类预留。消息自报的父号不能替代通道关联。 */
static bool pressure(bool reverse)
{
	struct entelea_broker_proposal root, child, brief, other, cancel;
	struct entelea_broker_ticket tickets[9], keep = { 88, 99 };
	struct entelea_admission admission;
	struct entelea_broker_view view;
	size_t i;

	CHECK(configure());
	root = make_proposal(41, 1, 0);
	child = make_proposal(42, 2, ENTELEA_OP_STREAM);
	child.parent = child.root = 41;
	brief = make_proposal(43, 1, 0);
	other = make_proposal(44, 1, 0);
	cancel = make_proposal(45, 3, ENTELEA_OP_CANCEL);
	test.routes[0] = (struct entelea_host_route){
		.channel = &fixture->channel, .identity = &fixture->identity,
		.target = child.target, .kind = 2, .request = 42,
		.parent = 41, .root = 41, .brief = true,
	};
	test.routes[1] = (struct entelea_host_route){
		.channel = &fixture->channel, .identity = &fixture->identity,
		.target = brief.target, .kind = 1, .request = 43, .brief = true,
	};
	test.config.route_count = 2;
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	CHECK(launch(root, 0) && issue(&child));
	CHECK(issue(&brief) && issue(&cancel));
	/* 六个重投票据不增加执行次数。判定后未领取仍占用六位。 */
	for (i = 0; i < 6; i++)
		CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
						     &root, &tickets[i]));
	CHECK(!step());
	other.parent = other.root = 41;
	CHECK(entelea_host_runtime_enqueue(runtime, &fixture->context,
					   &other, &keep) ==
	      ENTELEA_E_BUSY);
	CHECK(keep.writer == 88 && keep.number == 99);
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					     reverse ? &child : &brief,
					     &tickets[6]));
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					     reverse ? &brief : &child,
					     &tickets[7]));
	CHECK(entelea_host_runtime_enqueue(runtime, &fixture->context,
					   &root, &keep) ==
	      ENTELEA_E_BUSY);
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context, &cancel,
					     &tickets[8]));
	CHECK(!step());
	CHECK(!entelea_host_runtime_take(runtime, &fixture->context,
					 tickets[8], &admission));
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(!inspect(&view) && view.receipt.result == ENTELEA_E_CANCELLED);
	lab.next = event(41, 1, ENTELEA_STOPPED);
	CHECK(!step());
	lab.next = event(41, 2, ENTELEA_CLEANED);
	CHECK(!step());
	CHECK(!inspect(&view) && view.released);
	/* 父项已结束，子提案的排队资格不产生授权。 */
	CHECK(!step() && !step());
	CHECK(step() == (reverse ? ENTELEA_E_PERM : ENTELEA_OK));
	CHECK(step() == (reverse ? ENTELEA_OK : ENTELEA_E_PERM));
	for (i = 0; i < 8; i++) {
		bool denied = i == (reverse ? 6U : 7U);

		CHECK(entelea_host_runtime_take(runtime,
						&fixture->context, tickets[i],
						  &admission) ==
		      (denied ? ENTELEA_E_PERM : 0));
	}
	CHECK(lab.executed == 2);
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					    &root, &keep));
	CHECK(entelea_host_runtime_close(runtime) == ENTELEA_E_BUSY);
	CHECK(entelea_host_runtime_take(runtime, &fixture->context,
					keep, &admission) ==
	      ENTELEA_E_NOT_SENT);
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 2);
	/* 已执行的工作绝不能用未交付证明清理。改由原执行端报告停止。 */
	lab.next = event(43, 1, ENTELEA_STOPPED);
	CHECK(!step());
	lab.next = event(43, 2, ENTELEA_CLEANED);
	CHECK(!step());
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

static bool stream(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;

	CHECK(boot());
	proposal = make_proposal(41, 2, ENTELEA_OP_STREAM);
	CHECK(launch(proposal, 0));
	evidence = event(41, 1, ENTELEA_NEXT_ITEM);
	evidence.scope = proposal.scope;
	evidence.submission = 1;
	evidence.usage.value[ENTELEA_COST_UNITS] = 1;
	lab.next = evidence;
	lab.error[ENTELEA_COMMIT_ITEM] = ENTELEA_E_IO;
	CHECK(step() == ENTELEA_E_IO && lab.commits == 1);
	lab.next = evidence;
	CHECK(step() == ENTELEA_E_UNAVAILABLE && lab.commits == 1);
	evidence.kind = ENTELEA_SUBMITTED;
	evidence.sequence++;
	lab.next = evidence;
	CHECK(!step() && lab.commits == 1);
	return true;
}

/* 在独立后端已经看到准备后撤权，验证第二次核权能阻断交接。 */
static entelea_result_t revoke(void *context, uint32_t operation,
			       const struct entelea_broker_job *job,
			       struct entelea_broker_evidence *out)
{
	entelea_result_t rc = backend(context, operation, job, out);

	if (operation == ENTELEA_PREPARE)
		lab.table[0].rule.enabled = false;
	return rc;
}

static bool preparation(bool withdraw)
{
	struct entelea_broker_view view;

	CHECK(configure());
	if (withdraw)
		lab.ports.invoke = revoke;
	else
		lab.error[ENTELEA_PREPARE] = ENTELEA_E_IO;
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	CHECK(launch(make_proposal(41, 1, 0),
		     withdraw ? ENTELEA_E_PERM : ENTELEA_E_IO));
	CHECK(!lab.calls[ENTELEA_DISPATCH] && !lab.executed);
	CHECK(lab.calls[ENTELEA_PREPARE] == 1);
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(!inspect(&view) && !view.released);
	lab.next = event(41, 1, ENTELEA_NOT_DELIVERED);
	CHECK(!step());
	CHECK(!inspect(&view) && view.released);
	return true;
}

static bool readback(bool result_first)
{
	struct entelea_broker_view view;
	unsigned int i;

	CHECK(boot());
	CHECK(launch(make_proposal(41, 2, ENTELEA_OP_PHYSICAL), 0));
	lab.next = event(41, 1, ENTELEA_SUBMITTED);
	lab.next.submission = 89;
	CHECK(!step());
	for (i = 0; i < 2; i++) {
		if ((i == 0) == result_first) {
			lab.next = event(41, i + 2, ENTELEA_RESULT);
			lab.next.length = 1;
			lab.next.data[0] = 9;
		} else {
			lab.next = event(41, i + 2, ENTELEA_READBACK);
			lab.next.submission = 89;
			lab.next.channel = 55;
			lab.next.sensor = 56;
			lab.next.observation = 88;
			lab.next.confirmed = true;
			CHECK(step() == ENTELEA_E_INVALID_SIG);
			lab.supported = lab.aligned = true;
		}
		CHECK(!step() && !inspect(&view));
		if (!i)
			CHECK(view.receipt.result == ENTELEA_PENDING &&
			      !view.length);
	}
	CHECK(!view.receipt.result && view.acknowledged && view.data[0] == 9);
	CHECK(view.receipt.effect == ENTELEA_RECEIPT_EFFECT_CONFIRMED);
	lab.next = event(41, 4, ENTELEA_CLEANED);
	CHECK(!step() && !entelea_host_runtime_close(runtime));
	return true;
}

static size_t fail_at;
static entelea_result_t (*commit_record)(void *, size_t);

/* 两份提交点均推进后丢回音。按实际介质序号选择注入点。 */
static entelea_result_t lose_commit(void *context, size_t index)
{
	entelea_result_t rc = commit_record(context, index);

	return index == fail_at && !rc ? ENTELEA_E_IO : rc;
}

static bool restart(size_t boundary_index)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_admission admission;
	struct entelea_broker_view view;
	unsigned int dispatched;

	CHECK(configure());
	commit_record = fixture->journal.commit;
	fixture->journal.commit = lose_commit;
	fail_at = boundary_index;
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal));
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					    &proposal, &ticket));
	if (boundary_index > 1) {
		CHECK(!step());
		lab.next = event(41, 1, ENTELEA_RESULT);
		lab.next.length = 1;
		lab.next.data[0] = 9;
	}
	CHECK(step() == ENTELEA_E_IO);
	dispatched = boundary_index > 1 ? 1U : 0U;
	CHECK(lab.executed == dispatched);
	CHECK(entelea_host_runtime_enqueue(runtime, &fixture->context,
					   &proposal, &ticket) ==
	      ENTELEA_E_STATE);

	/* 模拟进程对象消失。介质和独立执行记录仍在，先切断旧写入。 */
	lab.ports.writer = ++lab.writer;
	fail_at = SIZE_MAX;
	memset(runtime, 0, sizeof(*runtime));
	test.diagnostics = (struct entelea_host_diagnostic_record){ 0 };
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	CHECK(entelea_host_runtime_take(runtime, &fixture->context,
					ticket, &admission) ==
	      ENTELEA_E_STALE);
	CHECK(!inspect(&view) && view.ref.writer == 101 && !view.released);
	if (boundary_index < 2) {
		/* 旧受理或运行态仍需由独立来源证明未交付。 */
		CHECK(step() == ENTELEA_E_UNAVAILABLE);
		lab.next = event(41, 1, ENTELEA_NOT_DELIVERED);
	} else {
		CHECK(!view.receipt.result && view.length == 1 &&
		      view.data[0] == 9);
		CHECK(!lab.next.sequence);
		lab.next = event(41, 2, ENTELEA_CLEANED);
	}
	CHECK(!step() && !inspect(&view));
	CHECK(view.released && lab.calls[ENTELEA_DISPATCH] == dispatched);
	CHECK(lab.calls[ENTELEA_ACK_RESULT] == dispatched);
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

/* 两个子项都拿到排队机会，只有一个能取得最后一份父级预算。 */
static bool parent_budget(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket[2];
	struct entelea_admission admission;
	size_t i;

	CHECK(boot());
	CHECK(launch(make_proposal(41, 1, 0), ENTELEA_OK));
	for (i = 0; i < 2; i++) {
		proposal = make_proposal(42 + i, 2, ENTELEA_OP_STREAM);
		proposal.parent = proposal.root = 41;
		CHECK(issue(&proposal));
		CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
						    &proposal, &ticket[i]));
	}
	lab.table[0].rule.delegation = lab.table[1].rule.required;
	CHECK(!step() && !entelea_host_runtime_take(runtime, &fixture->context,
						    ticket[0], &admission));
	CHECK(step() == ENTELEA_E_BUSY);
	CHECK(entelea_host_runtime_take(runtime, &fixture->context,
					ticket[1], &admission) ==
	      ENTELEA_E_BUSY);
	CHECK(lab.executed == 2 && lab.calls[ENTELEA_PREPARE] == 2);
	lab.next = event(42, 1, ENTELEA_RESULT);
	CHECK(!step());
	lab.next = event(42, 2, ENTELEA_CLEANED);
	CHECK(!step());
	lab.next = event(41, 1, ENTELEA_RESULT);
	CHECK(!step());
	lab.next = event(41, 2, ENTELEA_CLEANED);
	CHECK(!step() && !entelea_host_runtime_close(runtime));
	return true;
}

/* 八个普通执行引用全占用时，控制仍可独立派发和结算。清理不淘汰历史。 */
static bool full_index(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_admission admission;
	struct entelea_broker_view view;
	uint64_t i;

	CHECK(boot());
	for (i = 41; i < 49; i++)
		CHECK(launch(make_proposal(i, 1, 0), ENTELEA_OK));
	CHECK(lab.executed == 8 && test.committed.count == 8);
	CHECK(launch(make_proposal(49, 3, ENTELEA_OP_CANCEL), ENTELEA_OK));
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
	lab.next = event(41, 1, ENTELEA_STOPPED);
	CHECK(!step());
	lab.next = event(41, 2, ENTELEA_CLEANED);
	CHECK(!step() && !inspect(&view) && view.released);
	proposal = make_proposal(50, 1, 0);
	CHECK(issue(&proposal));
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					    &proposal, &ticket));
	CHECK(step() == ENTELEA_E_NOMEM);
	CHECK(entelea_host_runtime_take(runtime, &fixture->context,
					ticket, &admission) ==
	      ENTELEA_E_NOMEM);
	CHECK(lab.executed == 8);
	return true;
}

/* 来源丢失确认回音期间暂停新交接，保留原证明，停止不能被饿死。 */
static bool confirmation(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_broker_view view;

	CHECK(boot());
	CHECK(launch(make_proposal(41, 1, 0), ENTELEA_OK));
	test.sync = ENTELEA_E_IO;
	CHECK(step() == ENTELEA_E_IO);
	proposal = make_proposal(42, 1, 0);
	CHECK(entelea_host_runtime_enqueue(runtime, &fixture->context,
					   &proposal, &ticket) ==
	      ENTELEA_E_STATE);
	fixture->current.now.ticks = 20;
	CHECK(step() == ENTELEA_E_IO);
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(!inspect(&view) && view.receipt.result == ENTELEA_E_TIMEOUT);
	test.sync = 0;
	lab.next = event(41, 1, ENTELEA_RESULT);
	lab.next.length = 1;
	lab.next.data[0] = 9;
	CHECK(!step() && !inspect(&view));
	CHECK(!view.length && view.receipt.result == ENTELEA_E_TIMEOUT);
	lab.next = event(41, 2, ENTELEA_CLEANED);
	test.sync = ENTELEA_E_IO;
	CHECK(step() == ENTELEA_E_IO && lab.next.sequence == 2);
	test.sync = 0;
	CHECK(!entelea_host_runtime_recover(runtime));
	CHECK(!lab.next.sequence && !inspect(&view) && view.released);
	CHECK(lab.executed == 1);
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

/* 在准备返回前撤掉旧写入权。Broker 在交接前须再次核实登记。 */
static entelea_result_t fence(void *context, uint32_t operation,
			      const struct entelea_broker_job *job,
			      struct entelea_broker_evidence *out)
{
	entelea_result_t rc = backend(context, operation, job, out);

	if (operation == ENTELEA_PREPARE)
		lab.writer++;
	return rc;
}

/* 同一 RUNNING 持久态可能对应尚未交接，也可能已接手但应答丢失。
 * 进程重建后只能由原执行端补证，没有第二次交接机会。
 */
static bool rebuild_running(bool sent)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_broker_view view;

	CHECK(configure());
	if (sent)
		lab.error[ENTELEA_DISPATCH] = ENTELEA_E_IO;
	else
		lab.ports.invoke = fence;
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal));
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					    &proposal, &ticket));
	CHECK(step() == (sent ? ENTELEA_E_IO : ENTELEA_E_STALE));
	CHECK(lab.calls[ENTELEA_PREPARE] == 1);
	CHECK(lab.calls[ENTELEA_DISPATCH] == (unsigned int)sent);
	if (sent)
		lab.writer++;
	lab.ports.writer = lab.writer;
	memset(runtime, 0, sizeof(*runtime));
	test.diagnostics = (struct entelea_host_diagnostic_record){ 0 };
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	CHECK(!inspect(&view) && view.ref.writer == 101 && !view.released);
	CHECK(step() == ENTELEA_E_UNAVAILABLE);
	lab.next = event(41, 1, sent ? ENTELEA_RESULT : ENTELEA_NOT_DELIVERED);
	CHECK(!step());
	if (sent) {
		lab.next = event(41, 2, ENTELEA_CLEANED);
		CHECK(!step());
	}
	CHECK(!inspect(&view) && view.released);
	CHECK(lab.calls[ENTELEA_DISPATCH] == (unsigned int)sent);
	CHECK(view.receipt.result == (sent ? 0 : ENTELEA_E_NOT_SENT));
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

/* 即使新对象没有历史，后端仍记得旧代已经取得的执行引用。 */
static bool stale_ledger(void)
{
	size_t head;

	CHECK(boot());
	CHECK(launch(make_proposal(41, 1, 0), ENTELEA_OK));
	head = fixture->medium.heads[0];
	CHECK(test.committed.floor == head && head == 2);
	fixture->medium.heads[0] = fixture->medium.heads[1] = 0;
	lab.ports.writer = ++lab.writer;
	memset(runtime, 0, sizeof(*runtime));
	test.diagnostics = (struct entelea_host_diagnostic_record){ 0 };
	CHECK(entelea_host_runtime_start(runtime, &test.config) ==
	      ENTELEA_E_CONFLICT);
	CHECK(!test.diagnostics.bound && lab.executed == 1);
	fixture->medium.heads[0] = fixture->medium.heads[1] = head;
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	lab.next = event(41, 1, ENTELEA_RESULT);
	CHECK(!step() && lab.executed == 1);
	lab.next = event(41, 2, ENTELEA_CLEANED);
	CHECK(!step() && !entelea_host_runtime_close(runtime));
	return true;
}

int main(void)
{
	size_t i;

	if (!replay() || !pressure(false) || !pressure(true) || !stream() ||
	    !preparation(false) || !preparation(true) ||
	    !readback(false) || !readback(true) || !parent_budget() ||
	    !full_index() || !confirmation() || !rebuild_running(false) ||
	    !rebuild_running(true) || !stale_ledger())
		return 1;
	for (i = 0; i < 4; i++)
		if (!restart(i))
			return 1;
	puts("PASS: Host actions, control, proof, replay, recovery");
	return 0;
}
