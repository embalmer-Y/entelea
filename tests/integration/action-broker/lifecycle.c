/* SPDX-License-Identifier: Apache-2.0 */
#include <action_fixture.h>
#include <ledger_history.h>
#include <entelea/bytes.h>

#include <inttypes.h>
#include <process.h>
#include <windows.h>

static bool submit(const struct entelea_broker_proposal *proposal,
		   entelea_result_t rc)
{
	struct entelea_admission out;
	uint8_t saved[sizeof(out)];
	entelea_result_t actual;

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	actual = entelea_broker_submit(&fixture->broker,
				       &fixture->context, proposal, &out);
	if (actual != rc)
		fprintf(stderr, "submit expected=%d actual=%d\n", rc, actual);
	CHECK(actual == rc);
	if (rc)
		CHECK(!memcmp(saved, &out, sizeof(out)));
	else
		CHECK(out.receipt.request_id == proposal->request.request_id);
	return true;
}

static entelea_result_t send_proof(struct entelea_broker_evidence *evidence)
{
	return entelea_broker_reconcile(&fixture->broker,
					&fixture->context, evidence);
}

static bool inspect(uint64_t request_id, entelea_result_t result,
		    uint32_t effect)
{
	struct entelea_broker_view view;

	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      request_id, &view));
	CHECK(view.receipt.result == result && view.receipt.effect == effect);
	/* 回执由 Broker 提供。交接、执行和逐项提交次数由后端独立记录。 */
	printf("id=%" PRIu64 " state=%u rc=%d effect=%u seq=%" PRIu64
	       " dispatch=%u executed=%u items=%u held=%zu cpu=%" PRIu64
	       " cleaned=%d released=%d\n",
	       request_id, view.receipt.state, view.receipt.result,
	       view.receipt.effect,
	       view.sequence, lab.calls[ENTELEA_DISPATCH], lab.executed,
	       lab.commits, fixture->broker.held_slots,
	       fixture->broker.held.cpu_us,
	       view.cleaned, view.released);
	return true;
}

/*
 * 同一只读请求先走旧受理入口，再从通用入口重投。
 * 结果消费应答丢失后允许重复确认，交接和实际执行必须始终各一次。
 */
static bool observer(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence proof;
	struct entelea_broker_view view;
	struct entelea_admission admission;

	CHECK(setup(1));
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(issue(&proposal));
	CHECK(!entelea_broker_admit(&fixture->broker, &fixture->context,
				    &fixture->call, &admission));
	CHECK(!admission.replay && admission.receipt.result == ENTELEA_PENDING);
	CHECK(!entelea_broker_submit(&fixture->broker, &fixture->context,
				     &proposal, &admission));
	CHECK(admission.replay && fixture->broker.count == 1);
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(lab.executed == 1 && lab.calls[ENTELEA_DISPATCH] == 1);
	proof = event(41, 1, ENTELEA_RESULT);
	proof.length = 1;
	proof.data[0] = 9;
	proof.usage.value[0] = 7;
	lab.next = proof;
	lab.error[ENTELEA_ACK_RESULT] = ENTELEA_E_IO;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_IO);
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &view));
	CHECK(!view.receipt.result && view.length == 1 && view.data[0] == 9);
	CHECK(inspect(41, ENTELEA_OK, 0));
	CHECK(!view.acknowledged && !view.released &&
	      fixture->broker.held_slots == 1);
	CHECK(!send_proof(&proof));
	proof.data[0]++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof = event(41, 2, ENTELEA_CLEANED);
	proof.usage.value[0] = 7;
	lab.error[ENTELEA_ACK_RESULT] = 0;
	lab.next = proof;
	CHECK(!entelea_broker_step(&fixture->broker));
	CHECK(lab.calls[ENTELEA_ACK_RESULT] == 2);
	CHECK(!send_proof(&proof));
	CHECK(fixture->broker.held_slots == 0 &&
	      fixture->broker.held.cpu_us == 7);
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(!entelea_broker_submit(&fixture->broker, &fixture->context,
				     &proposal, &admission));
	CHECK(admission.replay && !admission.receipt.result);
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &view));
	CHECK(view.released && view.data[0] == 9 && view.usage.value[0] == 7);
	CHECK(inspect(41, ENTELEA_OK, 0));
	CHECK(lab.executed == 1 && fixture->broker.held.cpu_us == 7);
	proposal.arguments[0]++;
	CHECK(submit(&proposal, ENTELEA_E_CONFLICT));
	proposal.subject++;
	CHECK(submit(&proposal, ENTELEA_E_PERM));
	return true;
}

/*
 * 先制造已提交、已返回结果但缺少独立回读的中间态。此时连
 * 候选结果字节也不能对外可见。逐个纠正承重、姿态、通道和引用，
 * 最后一份完全匹配的测量才可令效果变为 CONFIRMED。
 */
static bool physical(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence proof;
	struct entelea_broker_view view;

	CHECK(setup(1));
	proposal = make_proposal(41, 2,
				 ENTELEA_OP_PHYSICAL | ENTELEA_OP_PREDICTION);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	proof = event(41, 1, ENTELEA_SUBMITTED);
	proof.submission = 87;
	proof.command[0]++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.command[0]--;
	CHECK(!send_proof(&proof));
	proof = event(41, 2, ENTELEA_RESULT);
	proof.length = 1;
	proof.data[0] = 9;
	CHECK(!send_proof(&proof));
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &view));
	CHECK(view.receipt.result == ENTELEA_PENDING && !view.data[0] &&
	      !view.length);
	fixture->current.now.ticks = 13;
	proof = event(41, 3, ENTELEA_READBACK);
	proof.submission = 87;
	proof.channel = 55;
	proof.sensor = 56;
	proof.observation = 88;
	proof.confirmed = true;
	lab.supported = true;
	CHECK(send_proof(&proof) == ENTELEA_E_INVALID_SIG);
	lab.aligned = true;
	proof.channel++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.channel--;
	proof.sensor++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.sensor--;
	proof.ref.device++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.ref.device--;
	proof.submission++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.submission--;
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(!send_proof(&proof));
	CHECK(inspect(41, 0, ENTELEA_RECEIPT_EFFECT_CONFIRMED));
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(inspect(41, 0, ENTELEA_RECEIPT_EFFECT_CONFIRMED));
	return true;
}

/*
 * 轮询前一律在刻度 19。依次模拟可信成功、待处理、查询出错和
 * 旧执行代次四条路径。即使推进接口优先报告端口或证据错误，
 * 在刻度 20 和 21 查到的任务结论也都必须是超时。
 */
static bool deadline(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence proof;
	uint64_t tick;
	size_t path;

	for (tick = 19; tick <= 21; tick++) {
		for (path = 0; path < 4; path++) {
			entelea_result_t rc;

			CHECK(setup(1));
			proposal = make_proposal(41, 2, 0);
			CHECK(issue(&proposal) && submit(&proposal, 0));
			CHECK(!entelea_broker_step(&fixture->broker));
			fixture->current.now.ticks = 19;
			lab.jump = tick;
			if (!path || path == 3) {
				lab.next = event(41, 1, ENTELEA_RESULT);
				if (path == 3)
					lab.next.ref.writer++;
			}
			if (path == 2)
				lab.error[ENTELEA_POLL] = ENTELEA_E_IO;
			rc = entelea_broker_step(&fixture->broker);
			if (path == 2)
				CHECK(rc == ENTELEA_E_IO);
			else if (path == 3)
				CHECK(rc == ENTELEA_E_CONFLICT);
			else if (tick >= 20)
				CHECK(rc == ENTELEA_E_TIMEOUT);
			else
				CHECK(rc == (path ? ENTELEA_E_UNAVAILABLE : 0));
			CHECK(inspect(41, tick >= 20 ? ENTELEA_E_TIMEOUT :
				      path ? ENTELEA_PENDING : 0, 0));
			CHECK(lab.calls[ENTELEA_INTERRUPT] == (tick >= 20));
			CHECK(fixture->broker.held_slots == 1);
		}
	}
	/* 原结果已超时。换写入代次后，迟到证据仍关联原始执行代次。 */
	lab.ports.writer = ++lab.writer;
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	proposal = make_proposal(42, 2, 0);
	proposal.request.deadline.ticks = 23;
	CHECK(issue(&proposal) && submit(&proposal, ENTELEA_E_BUSY));
	proof = event(41, 1, ENTELEA_STOPPED);
	CHECK(!send_proof(&proof) && fixture->broker.held_slots == 1);
	proof = event(41, 2, ENTELEA_CLEANED);
	proof.ref.writer++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.ref.writer--;
	CHECK(!send_proof(&proof) && !send_proof(&proof));
	CHECK(!fixture->broker.held_slots && submit(&proposal, 0));
	CHECK(inspect(41, ENTELEA_E_TIMEOUT, 0));
	CHECK(setup(1));
	proposal = make_proposal(41, 2, ENTELEA_OP_PHYSICAL);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	proof = event(41, 1, ENTELEA_SUBMITTED);
	proof.submission = 1;
	CHECK(!send_proof(&proof));
	fixture->current.now.ticks += 4;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_TIMEOUT);
	CHECK(inspect(41, ENTELEA_E_TIMEOUT, ENTELEA_RECEIPT_EFFECT_UNKNOWN));
	CHECK(setup(1));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	fixture->current.now.ticks = 11;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_STALE);
	CHECK(inspect(41, ENTELEA_E_CANCELLED, 0) && !lab.executed);
	return true;
}

/*
 * 对照交接前和交接后的取消。取消请求有独立回执，停止回音、
 * 停止证明及清理证明分步到达。最后再提交一次，确认实例仍可用。
 */
static bool cancellation(void)
{
	struct entelea_broker_proposal proposal, cancel_proposal;
	struct entelea_broker_evidence proof;
	struct entelea_admission admission;
	unsigned int running;

	for (running = 0; running <= 1; running++) {
		CHECK(setup(1));
		proposal = make_proposal(41, 1, 0);
		cancel_proposal = make_proposal(42, 3, ENTELEA_OP_CANCEL);
		CHECK(issue(&proposal) && submit(&proposal, 0) &&
		      issue(&cancel_proposal));
		if (running)
			CHECK(!entelea_broker_step(&fixture->broker));
		lab.table[1].rule.enabled = false;
		CHECK(submit(&cancel_proposal, ENTELEA_E_PERM));
		lab.table[1].rule.enabled = true;
		CHECK(!entelea_broker_cancel(&fixture->broker,
					     &fixture->context,
					     &cancel_proposal, &admission));
		CHECK(admission.receipt.result == ENTELEA_PENDING);
		CHECK(!entelea_broker_step(&fixture->broker));
		CHECK(inspect(41, ENTELEA_E_CANCELLED, running ? 2 : 0));
		CHECK(lab.calls[ENTELEA_INTERRUPT] == running);
		CHECK(lab.executed == running);
		if (running) {
			CHECK(inspect(42, ENTELEA_PENDING, 0));
			fixture->current.now.ticks += 3;
			CHECK(entelea_broker_step(&fixture->broker) ==
			      ENTELEA_E_TIMEOUT);
			CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
			proof = event(41, 1, ENTELEA_STOPPED);
			CHECK(!send_proof(&proof));
			CHECK(!entelea_broker_step(&fixture->broker));
			CHECK(fixture->broker.held_slots == 1);
			proof = event(41, 2, ENTELEA_RESULT);
			CHECK(!send_proof(&proof));
			lab.next = event(41, 3, ENTELEA_CLEANED);
			CHECK(!entelea_broker_step(&fixture->broker));
			CHECK(inspect(41, ENTELEA_E_CANCELLED, 2));
		}
		CHECK(inspect(42, 0, 0) && !fixture->broker.held_slots);
		proposal = make_proposal(43, 1, 0);
		CHECK(issue(&proposal) && submit(&proposal, 0));
		CHECK(!entelea_broker_step(&fixture->broker));
		CHECK(lab.executed == running + 1);
	}
	CHECK(setup(1));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal));
	lab.table[0].rule.cooperative = false;
	CHECK(submit(&proposal, 0) && issue(&cancel_proposal));
	CHECK(submit(&cancel_proposal, ENTELEA_E_UNSUPPORTED));
	return true;
}

/*
 * 先拒绝越界用途，再在允许提交的那一项注入回音丢失。
 * 重报许可不能触发第二次提交，实际提交证据另行到达。
 * 下一项分别受频率、累计用量和模型换代约束。
 */
static bool streams(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;

	CHECK(setup(1));
	proposal = make_proposal(41, 2, ENTELEA_OP_STREAM | ENTELEA_OP_EXPORT);
	CHECK(issue(&proposal) && submit(&proposal, ENTELEA_E_PERM));
	lab.table[0].rule.egress = true;
	CHECK(submit(&proposal, 0) && !entelea_broker_step(&fixture->broker));
	evidence = event(41, 1, ENTELEA_NEXT_ITEM);
	evidence.scope = proposal.scope;
	evidence.scope.destination++;
	evidence.submission = 1;
	evidence.usage.value[ENTELEA_COST_UNITS] = 1;
	CHECK(send_proof(&evidence) == ENTELEA_E_PERM);
	evidence.scope = proposal.scope;
	lab.error[ENTELEA_COMMIT_ITEM] = ENTELEA_E_IO;
	CHECK(send_proof(&evidence) == ENTELEA_E_IO);
	CHECK(!send_proof(&evidence) && lab.commits == 1);
	evidence.sequence++;
	evidence.kind = ENTELEA_SUBMITTED;
	CHECK(!send_proof(&evidence));
	evidence.sequence++;
	evidence.kind = ENTELEA_NEXT_ITEM;
	evidence.submission++;
	evidence.usage.value[ENTELEA_COST_UNITS]++;
	CHECK(send_proof(&evidence) == ENTELEA_E_PERM);
	evidence.ticks = fixture->current.now.ticks = 14;
	evidence.usage.value[ENTELEA_COST_UNITS] = 5;
	CHECK(send_proof(&evidence) == ENTELEA_E_CONFLICT);
	evidence.usage.value[ENTELEA_COST_UNITS] = 2;
	lab.table[0].rule.model++;
	CHECK(send_proof(&evidence) == ENTELEA_E_STALE);
	CHECK(lab.commits == 1 && lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(inspect(41, ENTELEA_E_CANCELLED, 2));
	return true;
}

/*
 * 每次只改变一项独立依据。先让两份授权各缺一个条件，
 * 再逐份恢复。受理后撤销维护授权仍须在交接前被拦截。
 */
static bool authority(void)
{
	struct entelea_broker_proposal proposal, changed;
	struct entelea_broker_rule *rule = &lab.table[0].rule;
	struct entelea_broker_view view;
	uint8_t saved[sizeof(view)];

	CHECK(setup(1));
	proposal = make_proposal(41, 3, ENTELEA_OP_STOP | ENTELEA_OP_PROTECTED);
	CHECK(issue(&proposal) && submit(&proposal, ENTELEA_E_PERM));
	rule->maintenance = true;
	rule->grants[0].scope.destination++;
	rule->grants[1].scope.category++;
	CHECK(submit(&proposal, ENTELEA_E_PERM));
	rule->grants[0] = rule->required;
	CHECK(submit(&proposal, ENTELEA_E_PERM));
	rule->grants[1] = rule->required;
	CHECK(submit(&proposal, 0));
	rule->maintenance = false;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_PERM);
	CHECK(!lab.executed && inspect(41, ENTELEA_E_CANCELLED, 0));
	changed = proposal;
	changed.target.generation++;
	CHECK(submit(&changed, ENTELEA_E_CONFLICT));
	changed = proposal;
	changed.target.output++;
	CHECK(submit(&changed, ENTELEA_E_CONFLICT));
	changed = proposal;
	changed.parent = changed.root = 7;
	CHECK(submit(&changed, ENTELEA_E_CONFLICT));
	changed = proposal;
	changed.request.request_id++;
	CHECK(submit(&changed, ENTELEA_E_CONFLICT));
	memset(&view, 0x44, sizeof(view));
	memcpy(saved, &view, sizeof(view));
	fixture->context.source_id++;
	CHECK(entelea_broker_inspect(&fixture->broker, &fixture->context,
				     41, &view) ==
	      ENTELEA_E_PERM);
	CHECK(!memcmp(saved, &view, sizeof(view)));
	fixture->context.source_id--;
	CHECK(setup(1));
	proposal = make_proposal(41, 2,
				 ENTELEA_OP_WORK | ENTELEA_OP_PREDICTION);
	proposal.work = 6;
	proposal.prediction = 7;
	proposal.model = 8;
	proposal.budget.value[ENTELEA_COST_FEE] = 23;
	CHECK(issue(&proposal));
	rule->work++;
	CHECK(submit(&proposal, ENTELEA_E_PERM));
	rule->work--;
	rule->prediction = 0;
	CHECK(submit(&proposal, ENTELEA_E_PERM));
	rule->prediction = 7;
	rule->grants[3].limit.value[ENTELEA_COST_FEE]--;
	CHECK(submit(&proposal, ENTELEA_E_PERM));
	rule->grants[3] = rule->required;
	rule->model++;
	CHECK(submit(&proposal, ENTELEA_E_STALE));
	rule->model--;
	rule->kind = 1;
	CHECK(submit(&proposal, ENTELEA_E_UNSUPPORTED));
	rule->kind = 2;
	changed = proposal;
	changed.arguments[0]++;
	CHECK(submit(&changed, ENTELEA_E_INVALID_SIG));
	changed = proposal;
	changed.origin = 3;
	CHECK(submit(&changed, ENTELEA_E_PERM));
	changed = proposal;
	changed.epoch++;
	CHECK(issue(&changed) && submit(&changed, ENTELEA_E_STALE));
	CHECK(issue(&proposal));
	lab.table[0].approval.expires = fixture->current.now;
	CHECK(submit(&proposal, ENTELEA_E_STALE));
	lab.writer++;
	CHECK(submit(&proposal, ENTELEA_E_STALE));
	lab.ports.writer = 0;
	CHECK(submit(&proposal, ENTELEA_E_RANGE));
	CHECK(!lab.executed && !lab.commits);
	return true;
}

/*
 * 同样的交接错误，分别配合未接手和已执行两种事实。
 * 重启前后都必须只查询原任务，最终由可信证明决定结算方式。
 */
static bool handoff(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;
	size_t i;

	for (i = 0; i < 2; i++) {
		CHECK(setup(1));
		proposal = make_proposal(41, 1, 0);
		proposal.request.idempotent = i == 0;
		lab.reject = !i;
		lab.error[ENTELEA_DISPATCH] = ENTELEA_E_IO;
		CHECK(issue(&proposal) && submit(&proposal, 0));
		CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_IO);
		CHECK(submit(&proposal, 0) && inspect(41, ENTELEA_PENDING, 0));
		CHECK(entelea_broker_step(&fixture->broker) ==
		      ENTELEA_E_UNAVAILABLE);
		CHECK(!entelea_broker_recover(&fixture->broker,
					      &fixture->storage));
		CHECK(entelea_broker_step(&fixture->broker) ==
		      ENTELEA_E_UNAVAILABLE);
		CHECK(lab.calls[ENTELEA_DISPATCH] == 1 && lab.executed == i);
		evidence = event(41, 1,
				 i ? ENTELEA_RESULT : ENTELEA_NOT_DELIVERED);
		lab.trust = ENTELEA_E_INVALID_SIG;
		CHECK(send_proof(&evidence) == ENTELEA_E_INVALID_SIG);
		lab.trust = 0;
		CHECK(!send_proof(&evidence));
		CHECK(inspect(41, i ? 0 : ENTELEA_E_NOT_SENT, 0));
		CHECK(fixture->broker.held_slots == i);
	}
	return true;
}

/* 受理、调度权、终态三个提交点，分别注入同一组故障。 */
static bool fault_matrix(void)
{
	static const enum test_fault faults[] = {
		NO_WRITE, PARTIAL, AUDIT_FULL, LOST_BEFORE_COMMIT,
		LOST_AFTER_COMMIT, SPLIT_COMMIT, BAD_READBACK
	};
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	size_t i, phase;

	/*
	 * phase 依次表示写受理、写运行态、写执行结果。
	 * 每次先正常到达待测边界，再开启故障，避免在上一步提前失败。
	 */
	for (phase = 0; phase < 3; phase++) {
		for (i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
			enum test_fault fault = faults[i];
			entelea_result_t rc = ENTELEA_E_IO;
			bool committed = fault == LOST_AFTER_COMMIT;

			CHECK(setup(1));
			proposal = make_proposal(41, 2, 0);
			CHECK(issue(&proposal));
			if (phase)
				CHECK(submit(&proposal, 0));
			if (phase == 2) {
				CHECK(!entelea_broker_step(&fixture->broker));
				lab.next = event(41, 1, ENTELEA_RESULT);
				lab.next.length = 1;
				lab.next.data[0] = 9;
			}
			fixture->medium.fault = fault;
			if (fault == AUDIT_FULL)
				rc = ENTELEA_E_NOMEM;
			if (fault == BAD_READBACK)
				rc = ENTELEA_E_CORRUPT;
			if (!phase)
				CHECK(submit(&proposal, rc));
			else
				CHECK(entelea_broker_step(&fixture->broker) ==
				      rc);
			CHECK(fixture->broker.blocked &&
			      fixture->broker.held_slots == 1);
			CHECK(!lab.calls[ENTELEA_ACK_RESULT]);
			CHECK(lab.executed == (phase == 2));
			if (phase == 2) {
				rc = entelea_broker_inspect(
					&fixture->broker,
					&fixture->context, 41, &view);
				CHECK(!rc);
				CHECK(!view.length && view.uncertain);
				CHECK(view.receipt.result == ENTELEA_PENDING);
			}
			fixture->medium.fault = NORMAL;
			rc = entelea_broker_recover(&fixture->broker,
						    &fixture->storage);
			if (fault == SPLIT_COMMIT) {
				CHECK(rc == ENTELEA_E_CONFLICT);
				CHECK(fixture->broker.blocked);
				CHECK(fixture->broker.held_slots);
				continue;
			}
			CHECK(!rc);
			CHECK(fixture->broker.count == (phase || committed));

			/*
			 * 应答丢失可能发生在提交之后。恢复只承认两个副本
			 * 已确认的内容，不能用上一次接口是否报错判断是否生效。
			 */
			if (phase || committed)
				CHECK(inspect(41, phase == 2 && committed ?
					      0 : ENTELEA_PENDING, 0));
			if (phase == 2 && committed) {
				CHECK(!entelea_broker_step(&fixture->broker));
				CHECK(lab.calls[ENTELEA_ACK_RESULT] == 1);
			}
			CHECK(lab.executed == (phase == 2));
		}
	}
	puts("3 durable boundaries x 7 injected faults");
	return true;
}

/*
 * 旧输入来自改动前的双副本介质，测试本身不生成旧编码。
 * 可以只装入前几条，复现发生在两次提交之间的升级。
 */
static const struct entelea_bytes history[] = {
	{ old_accepted, sizeof(old_accepted) },
	{ old_running, sizeof(old_running) },
	{ old_timeout, sizeof(old_timeout) },
	{ old_failure, sizeof(old_failure) },
};

static void install(size_t index, struct entelea_bytes bytes)
{
	struct test_slot *slot = &fixture->medium.copies[0][index];

	memcpy(slot->data, bytes.data, bytes.size);
	slot->length = bytes.size;
	fixture->medium.copies[1][index] = *slot;
	fixture->medium.heads[0] = fixture->medium.heads[1] = index + 1;
}

static bool restore_history(size_t count)
{
	struct entelea_broker_proposal proposal;
	size_t i;

	CHECK(setup(1));
	proposal = make_proposal(41, 2, 0);
	CHECK(issue(&proposal));
	for (i = 0; i < count; i++)
		install(i, history[i]);
	lab.ports.writer = ++lab.writer;
	/* 交接发生于 12，关闭和迟到结果都在 20。 */
	fixture->current.now.ticks = count == 2 ? 12 : 20;
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(!fixture->medium.commits && !lab.executed);
	return true;
}

/* 旧关闭原因 -9 与迟到的执行结果 -8 分开恢复。后者仍要确认消费。 */
static bool upgrade(void)
{
	struct entelea_broker_evidence proof;
	struct entelea_broker_view view;
	size_t i, copy;

	CHECK(restore_history(4));
	CHECK(inspect(41, ENTELEA_E_TIMEOUT, 0));
	CHECK(fixture->broker.held_slots == 1);
	proof = event(41, 1, ENTELEA_RESULT);
	proof.result = ENTELEA_E_IO;
	proof.usage.value[0] = 7;
	/* 跨格式重投仍须验证来源，不能仅凭相同摘要绕过验证。 */
	lab.trust = ENTELEA_E_INVALID_SIG;
	CHECK(send_proof(&proof) == ENTELEA_E_INVALID_SIG);
	lab.trust = ENTELEA_OK;
	CHECK(!send_proof(&proof));
	proof.result = ENTELEA_E_TIMEOUT;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	CHECK(!fixture->medium.commits && !lab.executed);

	/* 清理与确认写入新格式。原四条记录及两份副本保持原样。 */
	lab.next = event(41, 2, ENTELEA_CLEANED);
	lab.next.usage.value[0] = 7;
	CHECK(!entelea_broker_step(&fixture->broker));
	CHECK(lab.calls[ENTELEA_ACK_RESULT] == 1 &&
	      fixture->medium.commits == 2);
	for (copy = 0; copy < 2; copy++) {
		for (i = 0; i < 4; i++) {
			const struct test_slot *slot =
				&fixture->medium.copies[copy][i];

			CHECK(slot->length == history[i].size);
			CHECK(!memcmp(slot->data, history[i].data,
				      slot->length));
		}
		CHECK(lab.extra[0][copy].data[0] == 3);
		CHECK(lab.extra[1][copy].data[0] == 3);
	}
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &view));
	CHECK(view.receipt.result == ENTELEA_E_TIMEOUT && view.sequence == 2);
	CHECK(view.acknowledged && view.released &&
	      !fixture->broker.held_slots);
	CHECK(view.usage.value[0] == 7 && fixture->broker.held.cpu_us == 7);
	CHECK(send_proof(&proof) == ENTELEA_E_STALE);
	proof = event(41, 2, ENTELEA_CLEANED);
	proof.usage.value[0] = 7;
	CHECK(!send_proof(&proof));
	CHECK(!lab.executed && !lab.calls[ENTELEA_DISPATCH]);
	CHECK(fixture->medium.commits == 2 && fixture->broker.held.cpu_us == 7);
	return true;
}

/*
 * 故障注入后重算两层校验，两个副本给出同一份故障记录。
 * 多段用例只改段头，整笔摘要不变。参数仅取前四个测试槽。
 */
static bool reseal(size_t index, bool single)
{
	struct test_slot *slot = &fixture->medium.copies[0][index];
	size_t size = slot->length - 32;

	if (single)
		CHECK(!test_sha256(slot->data + 66, size - 66,
				   slot->data + 34));
	CHECK(!test_sha256(slot->data, size, slot->data + size));
	fixture->medium.copies[1][index] = *slot;
	return true;
}

static bool corrupt_history(void)
{
	CHECK(entelea_broker_recover(&fixture->broker, &fixture->storage) ==
	      ENTELEA_E_CORRUPT);
	CHECK(fixture->broker.blocked && fixture->broker.held_slots == 1);
	CHECK(!lab.executed && !lab.calls[ENTELEA_DISPATCH]);
	return true;
}

/* 每项偏差都从独立的健康账本开始，只改变指定条件。 */
enum damage {
	BAD_RESULT,
	SHORT_BODY,
	EXTRA_BYTE,
	UNKNOWN_FORMAT,
	WIDE_OLD_RESULT,
};

static bool damage_result(enum damage fault)
{
	struct entelea_broker_evidence proof;
	struct test_slot *slot = &fixture->medium.copies[0][3];

	if (fault == WIDE_OLD_RESULT) {
		CHECK(restore_history(4));
		/* 低位仍为合法值 8，不能在检查前丢掉高位。 */
		slot->data[slot->length - 48] = 1;
	} else {
		CHECK(restore_history(3));
		proof = event(41, 1, ENTELEA_RESULT);
		proof.result = ENTELEA_E_IO;
		CHECK(!send_proof(&proof));
		CHECK(slot->data[0] == 3 && slot->length == 482);
		if (fault == BAD_RESULT) {
			/* 将 -8 改成表外的 -17。 */
			slot->data[slot->length - 41] = 0xef;
		} else if (fault == UNKNOWN_FORMAT) {
			slot->data[0] = 99;
		} else {
			/* 单段长度 384，调整总长末字节不会进位或借位。 */
			int delta = fault == SHORT_BODY ? -1 : 1;

			slot->length = (size_t)(482 + delta);
			slot->data[25] = (uint8_t)(128 + delta);
		}
	}
	CHECK(reseal(3, true) && corrupt_history());
	return true;
}

static bool ledger_formats(void)
{
	const uint8_t timeout[] = { 0xff, 0xff, 0xff, 0xf7 };
	const uint8_t failure[] = { 0xff, 0xff, 0xff, 0xf8 };
	struct entelea_broker_evidence proof;
	struct test_slot *slot;
	struct entelea_broker_proposal proposal;

	/* 升级时只完成了交接，之后由原任务的证明触发终态。 */
	CHECK(restore_history(2));
	proof = event(41, 1, ENTELEA_RESULT);
	proof.result = ENTELEA_E_IO;
	CHECK(!send_proof(&proof));
	slot = &fixture->medium.copies[0][2];
	CHECK(slot->data[0] == 3 && slot->length == sizeof(old_failure) - 8);
	/* 最后一个字段是八字节结果长度，此后只有介质封印。 */
	CHECK(!memcmp(slot->data + slot->length - 44, failure,
		      sizeof(failure)));
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(inspect(41, ENTELEA_E_IO, 0) && !lab.executed);

	CHECK(damage_result(BAD_RESULT) && damage_result(SHORT_BODY));
	CHECK(damage_result(EXTRA_BYTE) && damage_result(UNKNOWN_FORMAT));
	CHECK(damage_result(WIDE_OLD_RESULT));

	/* 新格式关闭原因从 66 字节段头之后的第 88 字节偏移开始。 */
	CHECK(setup(1));
	proposal = make_proposal(41, 2, 0);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	fixture->current.now.ticks = 20;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_TIMEOUT);
	slot = &fixture->medium.copies[0][2];
	CHECK(slot->data[0] == 3 && slot->length == sizeof(old_timeout) - 4);
	CHECK(!memcmp(slot->data + 154, timeout, sizeof(timeout)));
	/* 关闭原因在事件头。表外值属于编码损坏，不是执行引用冲突。 */
	slot->data[157] = 0xef;
	CHECK(reseal(2, true));
	CHECK(entelea_broker_recover(&fixture->broker, &fixture->storage) ==
	      ENTELEA_E_CORRUPT);
	CHECK(fixture->broker.blocked && fixture->broker.held_slots == 1);
	CHECK(lab.executed == 1 && lab.calls[ENTELEA_DISPATCH] == 1);

	/* 版本回退。旧交接本身完全合法，且能绑定同一个请求。 */
	CHECK(setup(1));
	CHECK(issue(&proposal) && submit(&proposal, 0));
	install(1, history[1]);
	CHECK(corrupt_history());
	return true;
}

/*
 * 两份副本一致且物理封印正确时，仍须拒绝错误的续段和被改写的正文。
 * 前两级验证分别依赖段头和整笔摘要。每次只改一个字节，随后恢复原样，
 * 用成功重建确认上次隔离没有污染下一次扫描。
 */
static bool damaged_continuation(void)
{
	/* 起始序号末字节、偏移末字节、整笔摘要首字节、续段正文首字节。 */
	static const size_t positions[] = { 17, 33, 34, 66 };
	struct test_slot *slot = &fixture->medium.copies[0][1];
	size_t i;

	CHECK(slot->length > 66 + 32 && slot->data[1] == 1);
	for (i = 0; i < sizeof(positions) / sizeof(positions[0]); i++) {
		slot->data[positions[i]] ^= 1;
		CHECK(reseal(1, false) && corrupt_history());
		CHECK(!fixture->broker.count);
		slot->data[positions[i]] ^= 1;
		CHECK(reseal(1, false));
		CHECK(!entelea_broker_recover(&fixture->broker,
					       &fixture->storage));
		CHECK(!fixture->broker.blocked && fixture->broker.count == 1);
	}
	return true;
}

static bool recovery(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;
	struct entelea_admission out;
	size_t i;

	CHECK(setup(1));
	/* 用真实旧受理入口制造旧记录，再用新写入者装配并对账。 */
	fixture->storage.runtime = NULL;
	CHECK(!entelea_broker_admit(&fixture->broker, &fixture->context,
				    &fixture->call, &out));
	fixture->storage.runtime = &lab.ports;
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_UNAVAILABLE);
	CHECK(!lab.executed && fixture->broker.held_slots == 1);
	evidence = event(41, 1, ENTELEA_RESULT);
	evidence.ref.writer = 0;
	evidence.revision = 0;
	evidence.command[0] = 0;
	CHECK(send_proof(&evidence) == ENTELEA_E_CONFLICT);
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	evidence.kind = ENTELEA_NOT_DELIVERED;
	evidence.sequence++;
	CHECK(send_proof(&evidence) == ENTELEA_E_CONFLICT);
	CHECK(fixture->broker.held_slots == 1 && !lab.executed);
	CHECK(setup(1));
	proposal = make_proposal(41, 2, 0);
	proposal.length = sizeof(proposal.arguments);
	CHECK(!test_sha256(proposal.arguments, proposal.length,
			   proposal.digest));
	proposal.count = 8;
	for (i = 0; i < 8; i++)
		proposal.resources[i] = (struct entelea_resource_request){
			UINT64_MAX - 7 + i, UINT64_MAX, UINT64_MAX, UINT64_MAX
		};
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(fixture->medium.heads[0] == 2 && fixture->broker.count == 1);
	/* 首段标作旧版，续段仍为新版。不能在同一笔中升级。 */
	fixture->medium.copies[0][0].data[0] = 2;
	CHECK(reseal(0, false) && corrupt_history());
	fixture->medium.copies[0][0].data[0] = 3;
	CHECK(reseal(0, false));
	CHECK(damaged_continuation());
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(inspect(41, ENTELEA_PENDING, 0) && !lab.executed);
	evidence = event(41, 1, ENTELEA_NOT_DELIVERED);
	CHECK(!send_proof(&evidence) && inspect(41, ENTELEA_E_CANCELLED, 0));
	/* 冷启动只看见第一段时没有已发布回执。热恢复不能降低高水位。 */
	fixture->medium.heads[0] = fixture->medium.heads[1] = 1;
	CHECK(entelea_broker_recover(&fixture->broker, &fixture->storage) ==
	      ENTELEA_E_CONFLICT);
	fixture->broker = (struct entelea_broker){ 0 };
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(!fixture->broker.count && !fixture->broker.held_slots);
	CHECK(submit(&proposal, 0));
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(fixture->broker.count == 1 &&
	      fixture->broker.committed_floor == 3);
	CHECK(fixture->medium.copies[0][2].length > 66 + 32);
	fixture->medium.copies[0][2].data[66] ^= 1;
	CHECK(entelea_broker_recover(&fixture->broker, &fixture->storage) ==
	      ENTELEA_E_CORRUPT);
	CHECK(fixture->broker.blocked && fixture->broker.held_slots == 1);
	return true;
}

/*
 * 让读提交点的回调始终失败。此时仍能排满普通队列，
 * 证明排队未依赖账本读取。恢复介质后优先受理独立控制项。
 */
static bool queue(void)
{
	struct entelea_broker_proposal proposal, cancel_proposal;
	struct entelea_broker_ticket ticket[8], control, spare = { 8, 9 };
	struct entelea_admission admission;
	size_t i;

	CHECK(setup(1));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	fixture->medium.fault = HEAD_IO;
	for (i = 0; i < 8; i++) {
		proposal = make_proposal(i + 43, 2, 0);
		CHECK(issue(&proposal));
		CHECK(!entelea_broker_enqueue(&fixture->broker,
					      &fixture->context, &proposal,
					      &ticket[i]));
	}
	CHECK(entelea_broker_enqueue(&fixture->broker, &fixture->context,
				     &proposal, &spare) ==
	      ENTELEA_E_BUSY);
	CHECK(spare.writer == 8 && spare.number == 9);
	CHECK(fixture->broker.serial == 8);
	CHECK(entelea_broker_take(&fixture->broker, &fixture->context,
				  ticket[0], &admission) ==
	      ENTELEA_PENDING);
	cancel_proposal = make_proposal(42, 3, ENTELEA_OP_CANCEL);
	CHECK(issue(&cancel_proposal));
	CHECK(!entelea_broker_enqueue(&fixture->broker, &fixture->context,
				      &cancel_proposal, &control));
	fixture->medium.fault = NORMAL;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_BUSY);
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 1 && lab.executed == 1);
	CHECK(!entelea_broker_take(&fixture->broker, &fixture->context,
				   control, &admission));
	CHECK(admission.receipt.request_id == 42);
	CHECK(entelea_broker_take(&fixture->broker, &fixture->context,
				  ticket[0], &admission) ==
	      ENTELEA_E_BUSY);
	CHECK(entelea_broker_take(&fixture->broker, &fixture->context,
				  ticket[0], &admission) ==
	      ENTELEA_E_STALE);
	fixture->broker.serial = UINT64_MAX - 1;
	CHECK(!entelea_broker_enqueue(&fixture->broker, &fixture->context,
				      &proposal, &spare));
	CHECK(spare.number == UINT64_MAX);
	spare = (struct entelea_broker_ticket){ 8, 9 };
	CHECK(entelea_broker_enqueue(&fixture->broker, &fixture->context,
				     &proposal, &spare) ==
	      ENTELEA_E_RANGE);
	CHECK(spare.writer == 8 && spare.number == 9);
	CHECK(fixture->broker.serial == UINT64_MAX);
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(entelea_broker_take(&fixture->broker, &fixture->context,
				  ticket[1], &admission) ==
	      ENTELEA_E_STALE);
	return true;
}

struct contender {
	struct entelea_broker_proposal proposal;
	HANDLE start;
	entelea_result_t rc;
};

static unsigned int __stdcall compete(void *context)
{
	struct contender *contender = context;
	struct entelea_admission admission;

	if (WaitForSingleObject(contender->start, 5000) != WAIT_OBJECT_0)
		return 1;
	contender->rc = entelea_broker_submit(&fixture->broker,
					      &fixture->context,
					      &contender->proposal, &admission);
	return 0;
}

/*
 * 两个真实线程各有完整许可，且设备仍有普通槽。两项都请求
 * 同一父级的全部余额。竞争结束后再次提交败者，排除仅因锁忙
 * 而未发现预算重复分配的假通过。
 */
static bool delegation(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;
	struct contender args[2];
	HANDLE start, threads[2];
	unsigned int i, winner;
	DWORD code;

	CHECK(setup(4));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	start = CreateEventW(NULL, TRUE, FALSE, NULL);
	CHECK(start);
	for (i = 0; i < 2; i++) {
		proposal = make_proposal(42 + i, 2, ENTELEA_OP_STREAM);
		proposal.parent = proposal.root = 41;
		CHECK(issue(&proposal));
		args[i] = (struct contender){
			.proposal = proposal, .start = start,
		};
	}
	CHECK(submit(&proposal, ENTELEA_E_PERM));
	lab.table[0].rule.delegation = lab.table[1].rule.required;
	for (i = 0; i < 2; i++) {
		threads[i] = (HANDLE)_beginthreadex(NULL, 0, compete, &args[i],
						    0, NULL);
		if (!threads[i]) {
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
	winner = args[0].rc ? 1U : 0U;
	CHECK(!args[winner].rc && args[1 - winner].rc == ENTELEA_E_BUSY);
	CHECK(submit(&args[1 - winner].proposal, ENTELEA_E_BUSY));
	CHECK(fixture->broker.held_slots == 2 &&
	      fixture->broker.held.cpu_us == 100);
	CHECK(!entelea_broker_step(&fixture->broker));
	evidence = event(42 + winner, 1, ENTELEA_NEXT_ITEM);
	evidence.submission = 1;
	evidence.scope = proposal.scope;
	evidence.usage.value[ENTELEA_COST_UNITS] = 1;
	lab.table[0].rule.enabled = false;
	CHECK(send_proof(&evidence) == ENTELEA_E_PERM);
	CHECK(!lab.commits && lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(inspect(42 + winner, ENTELEA_E_CANCELLED, 2));

	/* 子操作已完成时父操作仍可单独失败，不能合并两个结果。 */
	CHECK(setup(2));
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	proposal = make_proposal(42, 2, 0);
	proposal.parent = proposal.root = 41;
	CHECK(issue(&proposal));
	lab.table[0].rule.delegation = lab.table[1].rule.required;
	CHECK(submit(&proposal, 0) && !entelea_broker_step(&fixture->broker));
	evidence = event(42, 1, ENTELEA_RESULT);
	CHECK(!send_proof(&evidence));
	evidence = event(41, 1, ENTELEA_RESULT);
	evidence.result = ENTELEA_E_IO;
	CHECK(!send_proof(&evidence));
	CHECK(inspect(42, 0, 0) && inspect(41, ENTELEA_E_IO, 0));
	return true;
}

/*
 * 先保留第一台设备的执行引用，再用第二台设备受理同号请求。
 * 认证成功也不能把一台设备的证明挂到另一台设备的账本上。
 */
static bool devices(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;
	struct entelea_broker_view prior, other;

	CHECK(setup(1));
	proposal = make_proposal(41, 2, 0);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &prior));
	evidence = event(41, 1, ENTELEA_RESULT);
	CHECK(setup(1));
	fixture->channel.authenticated.device_id++;
	fixture->identity.principal = fixture->channel.authenticated;
	fixture->policy.principal = fixture->channel.authenticated;
	fixture->approval.principal = fixture->channel.authenticated;
	fixture->storage.device_id++;
	proposal.target.device++;
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &other));
	CHECK(prior.ref.request == other.ref.request);
	CHECK(prior.ref.device != other.ref.device);
	CHECK(send_proof(&evidence) == ENTELEA_E_CONFLICT);
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	evidence.ref = other.ref;
	CHECK(!send_proof(&evidence));
	evidence.result = ENTELEA_E_IO;
	CHECK(send_proof(&evidence) == ENTELEA_E_CONFLICT);
	return true;
}

/*
 * 分别在受理前耗尽关键预留、在撤权后让审计写满。
 * 前者不能占槽，后者必须尝试停止并保留占用直到恢复和清理。
 */
static bool pressure(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;

	CHECK(setup(1));
	fixture->journal.capacity = 3;
	proposal = make_proposal(41, 1, 0);
	CHECK(issue(&proposal) && submit(&proposal, ENTELEA_E_NOMEM));
	CHECK(!fixture->broker.held_slots && !fixture->medium.commits);
	fixture->journal.capacity = 96;
	CHECK(submit(&proposal, 0) && !entelea_broker_step(&fixture->broker));
	lab.table[0].rule.enabled = false;
	fixture->medium.fault = AUDIT_FULL;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_NOMEM);
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(fixture->broker.blocked && fixture->broker.held_slots == 1);
	fixture->medium.fault = NORMAL;
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_PERM);
	CHECK(inspect(41, ENTELEA_E_CANCELLED, 2));
	evidence = event(41, 1, ENTELEA_STOPPED);
	CHECK(!send_proof(&evidence));
	evidence = event(41, 2, ENTELEA_CLEANED);
	CHECK(!send_proof(&evidence) && !fixture->broker.held_slots);
	return true;
}

/*
 * 检查非法输入与排队后撤权，再核对保留容量、写入代次、
 * 最大结果长度和查询裁剪。最后用满普通索引，单独验证控制容量。
 */
static bool limits(void)
{
	struct entelea_broker_proposal proposal, other;
	struct entelea_broker_ticket ticket;
	struct entelea_admission out;
	struct entelea_broker_evidence proof;
	struct entelea_broker_view view;
	size_t i;

	CHECK(setup(1));
	proposal = make_proposal(41, 2, 0);
	CHECK(issue(&proposal));
	CHECK(entelea_broker_step(NULL) == ENTELEA_E_INVALID);
	CHECK(entelea_broker_enqueue(&fixture->broker, &fixture->context,
				     &proposal, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_broker_reconcile(&fixture->broker,
				       &fixture->context, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_broker_inspect(&fixture->broker, &fixture->context,
				     0, &view) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_broker_cancel(&fixture->broker, &fixture->context,
				    &proposal, &out) ==
	      ENTELEA_E_INVALID);
	fixture->current.now = boundary;
	CHECK(submit(&proposal, ENTELEA_E_TIMEOUT));
	fixture->current.now = before;
	CHECK(!entelea_broker_enqueue(&fixture->broker, &fixture->context,
				      &proposal, &ticket));
	lab.table[0].rule.enabled = false;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_PERM);
	CHECK(entelea_broker_take(&fixture->broker, &fixture->context,
				  ticket, &out) ==
	      ENTELEA_E_PERM);
	CHECK(!fixture->broker.count && !lab.executed);
	lab.table[0].rule.enabled = true;

	/*
	 * 最小容量恰好容纳 1 条受理记录、8 条普通任务后续预留，
	 * 以及 2 组各 5 条控制预留。把这个边界与实际占用分开核对。
	 */
	fixture->journal.capacity = 19;
	CHECK(submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	lab.ports.writer = ++lab.writer;
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_STALE);
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	proof = event(41, 1, ENTELEA_RESULT);
	proof.length = 257;
	CHECK(send_proof(&proof) == ENTELEA_E_RANGE);
	proof.length = 256;
	proof.data[255] = 91;
	CHECK(!send_proof(&proof));
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &view));
	CHECK(view.length == 256 && view.data[255] == 91);
	fixture->policy.scope_digest[0]++;
	CHECK(!entelea_broker_inspect(&fixture->broker, &fixture->context,
				      41, &view));
	CHECK(!view.length && !view.data[255]);
	CHECK(submit(&proposal, ENTELEA_E_INVALID_SIG));
	CHECK(setup(8));
	for (i = 0; i < 8; i++) {
		proposal = make_proposal(41 + i, 1, 0);
		CHECK(issue(&proposal) && submit(&proposal, 0));
	}
	other = make_proposal(49, 1, 0);
	CHECK(issue(&other) && submit(&other, ENTELEA_E_NOMEM));
	proposal = make_proposal(50, 3, ENTELEA_OP_CANCEL);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	CHECK(!entelea_broker_step(&fixture->broker));
	CHECK(inspect(41, ENTELEA_E_CANCELLED, 0));
	CHECK(inspect(50, ENTELEA_OK, 0));
	CHECK(fixture->broker.held_slots == 7 && lab.executed == 1);
	return true;
}

/*
 * 尚未交接就收到可信的实际提交证明，说明账本与执行方存在矛盾。
 * 重启后也不得派发或以未交付为由取消，须保留原占用供核查。
 */
static bool quarantine(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence evidence;

	CHECK(setup(1));
	proposal = make_proposal(41, 2, 0);
	CHECK(issue(&proposal) && submit(&proposal, 0));
	evidence = event(41, 1, ENTELEA_SUBMITTED);
	evidence.submission = 77;
	CHECK(send_proof(&evidence) == ENTELEA_E_CONFLICT);
	CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_UNAVAILABLE);
	CHECK(!lab.executed && fixture->broker.held_slots == 1);
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	proposal = make_proposal(42, 3, ENTELEA_OP_CANCEL);
	CHECK(issue(&proposal) && submit(&proposal, ENTELEA_E_CONFLICT));
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(!lab.executed && fixture->broker.held_slots == 1);
	return true;
}

/* 第一笔刚超时，第二笔的冲突或关键写入失败不能被它遮住。 */
static bool precedence(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	size_t pass;

	for (pass = 0; pass < 2; pass++) {
		CHECK(setup(2));
		proposal = make_proposal(41, 2, 0);
		CHECK(issue(&proposal) && submit(&proposal, 0));
		CHECK(!entelea_broker_step(&fixture->broker));
		proposal = make_proposal(42, 2, 0);
		proposal.request.deadline.ticks = 22;
		CHECK(issue(&proposal) && submit(&proposal, 0));
		CHECK(!entelea_broker_step(&fixture->broker));
		fixture->current.now.ticks = 20;
		lab.next = event(42, 1, ENTELEA_RESULT);
		lab.next.ref.generation++;
		lab.error[ENTELEA_INTERRUPT] = ENTELEA_E_BUSY;
		if (pass)
			lab.error[ENTELEA_POLL] = ENTELEA_E_IO;
		CHECK(entelea_broker_step(&fixture->broker) ==
		      (pass ? ENTELEA_E_IO : ENTELEA_E_CONFLICT));
		CHECK(!entelea_broker_inspect(&fixture->broker,
					      &fixture->context, 41, &view));
		CHECK(view.reason == ENTELEA_E_TIMEOUT);
		CHECK(view.stop_error == ENTELEA_E_BUSY);
		if (pass)
			CHECK(view.port_error == ENTELEA_E_IO);
		CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
		CHECK(inspect(42, ENTELEA_PENDING, 0));
		lab.error[ENTELEA_POLL] = 0;
		lab.next = event(42, 1, ENTELEA_RESULT);
		fixture->medium.fault = AUDIT_FULL;
		CHECK(entelea_broker_step(&fixture->broker) == ENTELEA_E_NOMEM);
		CHECK(lab.calls[ENTELEA_INTERRUPT] == 2);
		CHECK(!lab.calls[ENTELEA_ACK_RESULT] &&
		      fixture->broker.blocked);
	}
	return true;
}

int main(void)
{
	if (!observer())
		return 1;
	puts("PASS: Broker observer");
	if (!physical())
		return 1;
	puts("PASS: Broker physical");
	if (!deadline())
		return 1;
	puts("PASS: Broker deadline");
	if (!cancellation())
		return 1;
	puts("PASS: Broker cancellation");
	if (!streams())
		return 1;
	puts("PASS: Broker streams");
	if (!authority())
		return 1;
	puts("PASS: Broker authority");
	if (!handoff())
		return 1;
	puts("PASS: Broker handoff");
	if (!fault_matrix())
		return 1;
	puts("PASS: Broker fault_matrix");
	if (!recovery())
		return 1;
	puts("PASS: Broker recovery");
	if (!upgrade() || !ledger_formats())
		return 1;
	puts("PASS: Broker ledger upgrade and signed results");
	if (!queue())
		return 1;
	puts("PASS: Broker queue");
	if (!delegation())
		return 1;
	puts("PASS: Broker delegation");
	if (!devices())
		return 1;
	puts("PASS: Broker devices");
	if (!pressure())
		return 1;
	puts("PASS: Broker pressure");
	if (!limits())
		return 1;
	puts("PASS: Broker limits");
	if (!quarantine())
		return 1;
	puts("PASS: Broker quarantine");
	if (!precedence())
		return 1;
	puts("PASS: Broker precedence");
	return 0;
}
