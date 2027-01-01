/* SPDX-License-Identifier: Apache-2.0 */
#include "managed_fixture.h"

static bool observer(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	struct observation *record = &records[0];
	struct entelea_app_call_status status;

	CHECK(ready());
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(send(proposal, 0, 0));
	CHECK(record->attempts == 1);
	CHECK(send(proposal, 0, 0));
	CHECK(record->attempts == 1 && preparations == 2);
	memset(recorded, 0, sizeof(recorded));
	CHECK(run_observer());
	CHECK(!advance());
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.receipt.result == ENTELEA_OK && view.data[0] == 82);
	CHECK(!entelea_app_manager_query_request(&manager, &fixture->context,
						  view.ref, &status));
	CHECK(status.acknowledged && !status.released);
	report(41, 2, ENTELEA_CLEANED);
	CHECK(!advance());
	CHECK(record->attempts == 1 && record->executions == 1 &&
	      record->acks == 1 && record->releases == 1);
	printf("request=41 score=%u attempts=%u executions=%u acks=%u releases=%u\n",
	       (unsigned int)view.data[0], record->attempts, record->executions,
	       record->acks, record->releases);
	return true;
}

/* 相同编码下改变独立样本、错换实例及语义，不允许用正常路径掩盖拒绝。 */
static bool output_checks(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	struct app_report *result = &records[0].report;

	CHECK(ready());
	memcpy(recorded, (uint8_t[]){ 20, 5, 40, 20 }, sizeof(recorded));
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(send(proposal, 0, 0) && run_observer());
	result->instance.generation++;
	CHECK(advance() == ENTELEA_E_CONFLICT);
	result->instance.generation--;
	result->output++;
	CHECK(advance() == ENTELEA_E_INVALID);
	result->output--;
	result->valid = false;
	CHECK(advance() == ENTELEA_E_INVALID);
	result->valid = true;
	result->evidence.length++;
	CHECK(advance() == ENTELEA_E_RANGE);
	result->evidence.length--;
	CHECK(result->evidence.data[0] == 35);
	result->evidence.data[0] = 101;
	CHECK(advance() == ENTELEA_E_INVALID);
	CHECK(!records[0].acks);
	result->evidence.data[0] = 35;
	drop_ack = true;
	CHECK(advance() == ENTELEA_E_IO);
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(!view.acknowledged && !view.released && view.data[0] == 35);
	drop_ack = false;
	block_release = true;
	report(41, 2, ENTELEA_CLEANED);
	CHECK(advance() == ENTELEA_E_IO);
	CHECK(manager.restricted && records[0].acks && !records[0].releases);
	block_release = false;
	CHECK(!entelea_host_runtime_recover(runtime));
	CHECK(!entelea_host_runtime_recover(runtime));
	CHECK(records[0].releases == 1 && records[0].executions == 1);
	return true;
}

static bool cancellation(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;

	CHECK(ready());
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	lose_dispatch = true;
	CHECK(send(proposal, ENTELEA_E_IO, 0));
	lose_dispatch = false;
	CHECK(advance() == ENTELEA_E_UNAVAILABLE && records[0].attempts == 1);
	drop_ack = true;
	CHECK(send(command_for(0, 42, 3, ENTELEA_OP_CANCEL), ENTELEA_E_IO, 0));
	CHECK(records[0].cancels == 1 && !stops && records[0].retained);
	drop_ack = false;
	report(41, 1, ENTELEA_STOPPED);
	CHECK(!advance() && records[0].cancels == 2 && !stops);
	report(41, 2, ENTELEA_CLEANED);
	CHECK(!advance());
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.receipt.result == ENTELEA_E_CANCELLED &&
	      view.receipt.effect == ENTELEA_RECEIPT_EFFECT_UNKNOWN);
	CHECK(view.released && records[0].attempts == 1 && launches == 1);
	CHECK(!records[0].retained);
	/* 同一个常驻实例继续接受新请求。 */
	proposal.request.request_id = 43;
	proposal.idempotency_key++;
	CHECK(send(proposal, 0, 0) && records[2].attempts == 1 && !stops);
	return true;
}

static bool boundaries(size_t boundary_index, bool before_commit)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_broker_view view;
	struct observation *record = &records[0];

	CHECK(ready());
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	fail_before = before_commit;
	fail_at = fixture->medium.heads[0] + boundary_index;
	CHECK(enqueue(&proposal, &ticket));
	if (boundary_index == 2) {
		CHECK(!advance());
		CHECK(run_observer());
	}
	CHECK(advance() == ENTELEA_E_IO);
	CHECK(record->attempts == (boundary_index == 2 ? 1U : 0U));
	CHECK(!record->acks && !record->releases);
	/* 切断旧宿主并换代。独立的执行记录和介质不随进程清空。 */
	fail_at = SIZE_MAX;
	manager = (struct entelea_app_manager){ 0 };
	config.generation++;
	config.upstream.writer = ++lab.writer;
	memset(runtime, 0, sizeof(*runtime));
	test.diagnostics = (struct entelea_host_diagnostic_record){ 0 };
	CHECK(connect_manager());
	CHECK(take(ticket, ENTELEA_E_STALE));
	if (!boundary_index && before_commit) {
		CHECK(!app_lookup(&store, event(41, 1, ENTELEA_RESULT).ref));
		CHECK(!record->attempts);
		return true;
	}
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.ref.writer == 101 && !view.released);
	if (boundary_index < 2) {
		report(41, 1, ENTELEA_NOT_DELIVERED);
		/* RUNNING 复核发现管理代次已变，关权同时采信未交付证据。 */
		CHECK(advance() == (boundary_index && !before_commit ?
				    ENTELEA_E_STALE : ENTELEA_OK));
		CHECK(!record->attempts && !record->acks);
	} else {
		if (!before_commit)
			CHECK(!view.receipt.result && view.data[0] == 82);
		CHECK(advance() == (before_commit ? ENTELEA_E_STALE : ENTELEA_OK));
		CHECK(record->acks == 1);
		report(41, 2, ENTELEA_CLEANED);
		CHECK(!advance() && record->releases == 1);
		CHECK(record->attempts == 1 && record->executions == 1);
	}
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.released);
	return true;
}

static bool faults(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;
	struct entelea_broker_progress damaged;
	size_t i;

	CHECK(ready());
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	refuse_handoff = true;
	CHECK(send(proposal, ENTELEA_E_NOT_SENT, 0));
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.receipt.result == ENTELEA_PENDING);
	report(41, 1, ENTELEA_RESULT);
	CHECK(advance() == ENTELEA_E_CONFLICT);
	report(41, 1, ENTELEA_NOT_DELIVERED);
	CHECK(!advance() && !records[0].executions);
	damaged = store.committed;
	damaged.positions[0].ref.writer++;
	CHECK(entelea_app_manager_recover(&manager, &damaged) == ENTELEA_E_CONFLICT);
	CHECK(manager.restricted && !entelea_host_runtime_recover(runtime));

	CHECK(ready());
	reject_prepare = true;
	CHECK(send(proposal, ENTELEA_E_UNAVAILABLE, 0));
	CHECK(!records[0].attempts);
	report(41, 1, ENTELEA_NOT_DELIVERED);
	CHECK(!advance() && !records[0].releases);
	for (i = 0; i < 3; i++) {
		CHECK(boundaries(i, true));
		CHECK(boundaries(i, false));
	}
	return true;
}

/* 容量充足但 Broker 设备预算不足时，已暂留的一份记录要原样归还。 */
static bool admission_failures(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_broker_view view;
	struct entelea_app_call_status status = { .released = true };

	CHECK(ready());
	proposal = command_for(0, 41, 3, 0);
	proposal.target.operation = 101;
	proposal.flags = ENTELEA_OP_STOP;
	proposal.budget.value[ENTELEA_COST_MEMORY] = 32769;
	CHECK(send(proposal, ENTELEA_E_BUSY, ENTELEA_E_BUSY));
	CHECK(!app_lookup(&store, event(41, 1, ENTELEA_RESULT).ref));
	CHECK(!stops);
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(enqueue(&proposal, &ticket));
	nodes[0].revoked = true;
	CHECK(advance() == ENTELEA_E_STALE && take(ticket, ENTELEA_E_STALE));
	CHECK(!records[0].attempts);
	nodes[0].revoked = false;
	revoke_prepared = true;
	CHECK(send(proposal, ENTELEA_E_STALE, 0));
	CHECK(!records[0].attempts);
	report(41, 1, ENTELEA_NOT_DELIVERED);
	CHECK(!advance());
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.released);
	view.ref.writer++;
	CHECK(entelea_app_manager_query_request(&manager, &fixture->context,
						 view.ref, &status) ==
	      ENTELEA_E_PERM);
	CHECK(status.released && !status.attempted);
	return true;
}

static bool late_result(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;

	CHECK(ready());
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(send(proposal, 0, 0));
	fixture->current.now.ticks = 19;
	CHECK(run_observer());
	delay_query = true;
	CHECK(advance() == ENTELEA_E_TIMEOUT);
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.receipt.result == ENTELEA_E_TIMEOUT && !view.length);
	CHECK(!view.released && records[0].retained);
	report(41, 2, ENTELEA_CLEANED);
	CHECK(!advance() && !records[0].retained && records[0].attempts == 1);
	return true;
}

/* 结果已提交但确认暂时失败。先到的清理不能让释放绕过确认。 */
static bool cleanup_before_ack(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_view view;

	CHECK(ready());
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(send(proposal, 0, 0) && run_observer());
	drop_ack = true;
	CHECK(advance() == ENTELEA_E_IO);
	report(41, 2, ENTELEA_CLEANED);
	CHECK(advance() == ENTELEA_E_IO);
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.cleaned && !view.acknowledged && !view.released);
	CHECK(records[0].retained && !records[0].releases);
	drop_ack = false;
	CHECK(!advance());
	CHECK(records[0].acks == 1 && records[0].releases == 1);
	CHECK(!records[0].retained);
	return true;
}

/* 同一独占宿主先受理、尚未推进时收到取消。预留不能遗留到下一轮。 */
static bool cancel_reserved(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_admission admission;
	struct entelea_broker_view view;
	struct entelea_app_call_status status;

	CHECK(ready());
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(issue(&proposal));
	CHECK(!entelea_broker_submit(&runtime->broker, &fixture->context,
				      &proposal, &admission));
	CHECK(admission.receipt.state == ENTELEA_RECEIPT_STATE_ACCEPTED);
	CHECK(send(command_for(0, 42, 3, ENTELEA_OP_CANCEL), 0, 0));
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.released && view.receipt.result == ENTELEA_E_CANCELLED &&
	      view.receipt.effect == ENTELEA_RECEIPT_EFFECT_NONE);
	CHECK(!entelea_app_manager_query_request(&manager, &fixture->context,
						  view.ref, &status));
	CHECK(status.released && !status.attempted && !records[0].attempts);
	CHECK(!records[0].cancels && !stops && preparations == 1);
	return true;
}

int main(void)
{
	if (!observer() || !output_checks() || !cancellation() || !faults() ||
	    !admission_failures() || !late_result() || !cleanup_before_ack() ||
	    !cancel_reserved())
		return 1;
	printf("manager_bytes=%zu store_bytes=%zu call_bytes=%zu\n",
	       sizeof(manager), sizeof(store), sizeof(struct app_call));
	puts("PASS: Managed observer, two windows 82/35, one dispatch per request");
	puts("PASS: Managed cancellation, lost acknowledgements and release");
	puts("PASS: Managed rollback, revoked during preparation, poll deadline");
	puts("PASS: Managed cancellation before handoff and cleanup before ack");
	puts("PASS: Managed recovery, 3 commit boundaries x 2 failure sides");
	return 0;
}
