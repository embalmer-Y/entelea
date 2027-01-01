/* SPDX-License-Identifier: Apache-2.0 */
#include <safety_fixture.h>
#include <windows.h>

static struct entelea_broker_proposal proposal;
static struct entelea_broker_job job;
static struct entelea_safety_command command;
static struct entelea_guard_ref ref;

static bool setup_output(void)
{
	static const uint8_t digest[32] = { 9 };

	CHECK(activate_device());
	proposal = (struct entelea_broker_proposal){
		.request = { 42, ENTELEA_ACTION_PLATFORM_OPERATION, { 7, 20 }, true },
		.target = {
			.device = hardware.device, .generation = 53, .operation = 54,
		},
		.profile = 12, .epoch = 13, .approval = 91, .permit = 92,
		.scope = { 1, 2, 3, 4, 5, 6 }, .observation = 88, .prediction = 66,
		.flags = ENTELEA_OP_PHYSICAL, .effect = 2,
	};
	proposal.budget.value[ENTELEA_COST_ENERGY] = 4;
	proposal.budget.value[ENTELEA_COST_UNITS] = 3;
	job = (struct entelea_broker_job){
		.ref = { hardware.device, 7, 42, 53, 101 }, .owner = &observer_client,
		.proposal = &proposal, .revision = 5, .command = digest,
	};
	command = device.expected;
	ref = (struct entelea_guard_ref){ .serial = 77 };
	return true;
}

static void next_request(void)
{
	proposal.request.request_id++;
	job.ref.request++;
}

static struct entelea_guard_evidence final_proof(uint32_t outcome)
{
	return (struct entelea_guard_evidence){
		.ref = ref, .proof = 73, .outcome = outcome,
		.stopped = true, .released = true, .accounted = true,
	};
}

static bool ordered(void)
{
	struct entelea_safety_record record;
	struct entelea_guard_evidence evidence;
	struct entelea_guard_ref old;

	CHECK(setup_output());
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	CHECK(!device.writes && output_store.energy == 3);
	/* 原内存可被重用。驱动必须收到准备时的内容和期限。 */
	command.value = -5;
	proposal.request.deadline.ticks = 10;
	CHECK(!entelea_safety_commit(&plane, ref));
	CHECK(!entelea_safety_commit(&plane, ref));
	CHECK(device.writes == 1 && device.value == 7 && device.attempts == 1);
	device.facts.revoked = true;
	device.interrupt_error = ENTELEA_E_IO;
	CHECK(entelea_safety_cancel(&plane, ref) == ENTELEA_E_IO);
	device.interrupt_error = 0;
	CHECK(!entelea_safety_cancel(&plane, ref));
	CHECK(!entelea_safety_cancel(&plane, ref) && device.interrupts == 2);
	CHECK(!entelea_safety_query(&plane, ref, &record));
	CHECK(record.submission == 89 && record.cancelled && record.stop_requested);
	CHECK(record.outcome == ENTELEA_GUARD_SENT && record.at.ticks == 19);
	evidence = final_proof(ENTELEA_GUARD_DENIED);
	CHECK(entelea_safety_reconcile(&plane, ref, &evidence) ==
	      ENTELEA_E_CONFLICT);
	evidence.outcome = ENTELEA_GUARD_SENT;
	CHECK(!entelea_safety_reconcile(&plane, ref, &evidence));
	CHECK(output_store.energy == 3);
	old = ref;
	proposal.request.deadline.ticks = 20;
	command = device.expected;
	next_request();
	CHECK(entelea_safety_prepare(&plane, &job, &command, &ref) ==
	      ENTELEA_E_STALE);
	CHECK(guard_equal(old, ref) && device.writes == 1);
	device.facts.revoked = false;
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	CHECK(entelea_safety_cancel(&plane, old) == ENTELEA_E_STALE);
	CHECK(!entelea_safety_cancel(&plane, ref));
	CHECK(entelea_safety_commit(&plane, ref) == ENTELEA_E_CANCELLED);
	evidence = final_proof(ENTELEA_GUARD_DENIED);
	CHECK(!entelea_safety_reconcile(&plane, ref, &evidence));
	CHECK(output_store.energy == 3 && device.writes == 1);
	return true;
}

static bool crossing(void)
{
	struct entelea_safety_record record;
	unsigned int phase;

	for (phase = 0; phase < 7; phase++) {
		entelea_result_t expected;

		CHECK(setup_output());
		CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
		switch (phase) {
		case 0:
			device.facts.revoked = true;
			expected = ENTELEA_E_STALE;
			break;
		case 1:
			device.before_write = true;
			expected = ENTELEA_E_NOT_SENT;
			break;
		case 2:
			device.trip = true;
			expected = ENTELEA_E_NOT_SENT;
			break;
		case 6:
			device.late = true;
			expected = ENTELEA_E_NOT_SENT;
			break;
		case 3:
			device.input.now.ticks--;
			expected = ENTELEA_E_STALE;
			break;
		default:
			device.input.now.ticks = 20 + phase - 4;
			expected = ENTELEA_E_TIMEOUT;
			break;
		}
		CHECK(entelea_safety_commit(&plane, ref) == expected);
		CHECK(entelea_safety_commit(&plane, ref) == expected);
		CHECK(!entelea_safety_query(&plane, ref, &record));
		CHECK(record.outcome == ENTELEA_GUARD_DENIED && !device.writes);
		CHECK(device.attempts ==
		      (phase == 1 || phase == 2 || phase == 6 ? 1U : 0U));
	}
	return true;
}

static bool unknown(void)
{
	struct entelea_guard_evidence evidence;
	struct entelea_safety_record record;

	CHECK(setup_output());
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	device.drop_reply = true;
	CHECK(entelea_safety_commit(&plane, ref) == ENTELEA_E_IO);
	CHECK(device.writes == 1);
	/* 只重建设备控制对象，保留受保护记录。原引用不得再次驱动。 */
	plane = (struct entelea_safety){ 0 };
	device.persisted.epoch++;
	CHECK(!entelea_safety_open(&plane, &hardware));
	CHECK(!entelea_safety_recover(&plane, 12));
	CHECK(!entelea_safety_step(&plane, 55));
	CHECK(entelea_safety_commit(&plane, ref) == ENTELEA_E_IO);
	CHECK(!entelea_safety_query(&plane, ref, &record));
	CHECK(record.outcome == ENTELEA_GUARD_UNCERTAIN && !record.submission);
	/* 应答丢失后误报未交付，不得退回已经消耗的额度。 */
	evidence = final_proof(ENTELEA_GUARD_DENIED);
	CHECK(entelea_safety_reconcile(&plane, ref, &evidence) ==
	      ENTELEA_E_INVALID_SIG);
	CHECK(output_store.energy == 3 && output_store.units == 1);
	CHECK(!entelea_safety_query(&plane, ref, &record));
	CHECK(record.outcome == ENTELEA_GUARD_UNCERTAIN);
	evidence = final_proof(ENTELEA_GUARD_SENT);
	evidence.released = false;
	CHECK(entelea_safety_reconcile(&plane, ref, &evidence) ==
	      ENTELEA_E_BUSY);
	evidence.released = true;
	device.untrusted = true;
	CHECK(entelea_safety_reconcile(&plane, ref, &evidence) ==
	      ENTELEA_E_INVALID_SIG);
	device.untrusted = false;
	CHECK(!entelea_safety_reconcile(&plane, ref, &evidence));
	CHECK(entelea_safety_query(&plane, ref, &record) == ENTELEA_E_STALE);
	CHECK(record.outcome == ENTELEA_GUARD_UNCERTAIN);
	CHECK(entelea_safety_prepare(&plane, &job, &command, &ref) ==
	      ENTELEA_E_STALE);
	CHECK(device.writes == 1 && output_store.energy == 3);
	return true;
}

static bool reject(entelea_result_t expected)
{
	CHECK(entelea_safety_prepare(&plane, &job, &command, &ref) == expected);
	CHECK(ref.serial == 77 && !output_store.energy && !output_store.units);
	CHECK(!device.writes && !device.attempts);
	return true;
}

static bool limits(void)
{
	CHECK(setup_output());
	device.facts.zone++;
	CHECK(reject(ENTELEA_E_PERM));
	device.facts.zone--;
	device.facts.experiment = false;
	CHECK(reject(ENTELEA_E_PERM));
	device.facts.experiment = true;
	device.facts.shadow = true;
	CHECK(reject(ENTELEA_E_PERM));
	device.facts.shadow = false;
	device.facts.stop_ready = false;
	CHECK(reject(ENTELEA_E_PERM));
	device.facts.stop_ready = true;
	device.facts.mapping++;
	CHECK(reject(ENTELEA_E_STALE));
	device.facts.mapping--;
	device.facts.minimum = 8;
	CHECK(reject(ENTELEA_E_PERM));
	device.facts.minimum = -8;
	device.facts.previous_at++;
	CHECK(reject(ENTELEA_E_PERM));
	device.facts.previous_at--;
	device.input.calibrated = false;
	CHECK(reject(ENTELEA_E_STATE));
	device.input.calibrated = true;
	device.facts.tolerance++;
	CHECK(reject(ENTELEA_E_PERM));
	device.facts.tolerance--;
	device.expected.limited = command.limited = true;
	device.facts.predicted[0]++;
	CHECK(reject(ENTELEA_E_STALE));
	device.facts.predicted[0]--;
	device.facts.digest[0]++;
	CHECK(reject(ENTELEA_E_INVALID_SIG));
	device.facts.digest[0]--;
	device.fact_error = ENTELEA_PENDING;
	CHECK(reject(ENTELEA_E_STATE));
	device.fact_error = ENTELEA_OK;
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	next_request();
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	next_request();
	CHECK(entelea_safety_prepare(&plane, &job, &command, &ref) ==
	      ENTELEA_E_NOMEM);
	CHECK(output_store.energy == 6);
	CHECK(setup_output());
	output_store.history.serial = UINT64_MAX;
	CHECK(reject(ENTELEA_E_RANGE));
	return true;
}

static bool permits(void)
{
	struct safety_permit *permit = &device.facts.permit;
	struct entelea_guard_evidence evidence;

	CHECK(setup_output());
	device.facts.ambiguous = true;
	CHECK(reject(ENTELEA_E_PERM));
	proposal.target.app = 99;
	CHECK(reject(ENTELEA_E_PERM));
	device.facts.work_required = true;
	proposal.work = 1;
	proposal.flags |= ENTELEA_OP_WORK;
	proposal.permit = 92;
	command.step = 1;
	command.material = 2;
	command.artifact[0] = 7;
	*permit = (struct safety_permit){
		.permit = 92, .work = 1, .step = 1, .approval = 91,
		.order = 100, .total_units = 1, .total_energy = 3,
		.device = hardware.device, .cell = 5, .zone = 6, .operation = 54,
		.tool = 3, .target = 77, .material = 2, .units = 1, .energy = 3,
		.revocation = 36, .expires = 23, .artifact = { 7 },
		.minimum = 0, .maximum = 8, .attendance = true,
	};
	CHECK(reject(ENTELEA_E_PERM));
	permit->present = true;
	permit->tool++;
	CHECK(reject(ENTELEA_E_PERM));
	permit->tool--;
	command.artifact[1]++;
	CHECK(reject(ENTELEA_E_PERM));
	command.artifact[1]--;
	command.step++;
	CHECK(reject(ENTELEA_E_PERM));
	command.step--;
	command.replicate = device.expected.replicate = true;
	CHECK(reject(ENTELEA_E_PERM));
	permit->replication = true;
	permit->energy--;
	CHECK(reject(ENTELEA_E_PERM));
	permit->energy++;
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	permit->revocation++;
	CHECK(entelea_safety_commit(&plane, ref) == ENTELEA_E_STALE);
	evidence = final_proof(ENTELEA_GUARD_DENIED);
	CHECK(!entelea_safety_reconcile(&plane, ref, &evidence));
	permit->revocation--;
	next_request();
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	CHECK(!entelea_safety_commit(&plane, ref));
	CHECK(device.writes == 1);
	/* 独立提供方仍报原额度。不同请求不能重复占用工作单总额。 */
	proposal.target.app++;
	next_request();
	CHECK(entelea_safety_prepare(&plane, &job, &command, &ref) ==
	      ENTELEA_E_PERM);
	CHECK(device.writes == 1 && output_store.units == 1);
	return true;
}

/* 两次准备在同一额度下完成。第一笔应答不明时，第二笔不能直接写。 */
static bool queued_and_stream(void)
{
	struct entelea_guard_ref second;
	struct entelea_guard_evidence evidence;
	struct entelea_broker_evidence permit = { 0 };

	CHECK(setup_output());
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	next_request();
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &second));
	device.drop_reply = true;
	CHECK(entelea_safety_commit(&plane, ref) == ENTELEA_E_IO);
	CHECK(entelea_safety_commit(&plane, second) == ENTELEA_E_BUSY);
	CHECK(device.writes == 1);
	evidence = final_proof(ENTELEA_GUARD_SENT);
	CHECK(!entelea_safety_reconcile(&plane, ref, &evidence));
	device.drop_reply = false;
	device.facts.revoked = true;
	CHECK(entelea_safety_commit(&plane, second) == ENTELEA_E_STALE);
	CHECK(device.writes == 1);

	CHECK(setup_output());
	proposal.flags |= ENTELEA_OP_STREAM;
	CHECK(reject(ENTELEA_E_PERM));
	permit.ref = job.ref;
	permit.kind = ENTELEA_NEXT_ITEM;
	permit.submission = 89;
	job.item = &permit;
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	CHECK(!entelea_safety_commit(&plane, ref));
	CHECK(!entelea_safety_cancel(&plane, ref));
	evidence = final_proof(ENTELEA_GUARD_SENT);
	CHECK(!entelea_safety_reconcile(&plane, ref, &evidence));
	permit.submission++;
	CHECK(entelea_safety_prepare(&plane, &job, &command, &ref) ==
	      ENTELEA_E_CANCELLED);
	CHECK(device.writes == 1);
	return true;
}

/* 保持时钟号和刻度不变，只在实际交接边界替换时基。 */
static bool clock_at_handoff(void)
{
	struct entelea_safety_record record;
	unsigned int i;

	for (i = 0; i < 3; i++) {
		CHECK(setup_output());
		CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
		device.new_epoch = i == 0;
		device.change_rate = i == 1;
		device.invalidate_clock = i == 2;
		CHECK(entelea_safety_commit(&plane, ref) == ENTELEA_E_NOT_SENT);
		CHECK(!entelea_safety_query(&plane, ref, &record));
		CHECK(record.outcome == ENTELEA_GUARD_DENIED);
		CHECK(device.attempts == 1 && !device.writes);
	}
	return true;
}

/*
 * 两个事件只负责安排测试顺序。普通线程在接收边界的指定一侧暂停，
 * 独立控制端必须能在普通线程继续之前关门并发出停止请求。
 */
static struct {
	HANDLE reached, resume;
	bool accepted;
	entelea_result_t result;
} handoff;

static bool pause_output(bool accepted)
{
	if (accepted != handoff.accepted)
		return true;
	return SetEvent(handoff.reached) &&
	       WaitForSingleObject(handoff.resume, 5000) == WAIT_OBJECT_0;
}

static DWORD WINAPI ordinary_worker(void *context)
{
	struct entelea_safety *output = context;

	handoff.result = entelea_safety_commit(output, ref);
	return 0;
}

static bool concurrent_stop(bool write_first)
{
	struct entelea_safety_record record;
	struct entelea_guard_evidence evidence;
	entelea_result_t stop_result = ENTELEA_E_IO;
	HANDLE worker;
	bool reached, resumed;
	DWORD joined;

	CHECK(setup_output());
	CHECK(!entelea_safety_prepare(&plane, &job, &command, &ref));
	handoff.accepted = write_first;
	handoff.result = ENTELEA_PENDING;
	handoff.reached = CreateEventW(NULL, FALSE, FALSE, NULL);
	handoff.resume = CreateEventW(NULL, FALSE, FALSE, NULL);
	if (!handoff.reached || !handoff.resume)
		goto failed;
	device.pause_output = pause_output;
	worker = CreateThread(NULL, 0, ordinary_worker, &plane, 0, NULL);
	if (!worker)
		goto failed;
	reached = WaitForSingleObject(handoff.reached, 5000) == WAIT_OBJECT_0;
	if (reached)
		stop_result = entelea_safety_stop(&plane, 55,
						  ENTELEA_STOP_EMERGENCY);
	resumed = SetEvent(handoff.resume) != 0;
	/* 普通线程等待放行自带超时。先等它退出，再关闭仍可能使用的事件。 */
	joined = WaitForSingleObject(worker, INFINITE);
	CloseHandle(worker);
	CloseHandle(handoff.reached);
	CloseHandle(handoff.resume);
	CHECK(reached && resumed && joined == WAIT_OBJECT_0 && !stop_result);
	CHECK(device.attempts == 1 && device.stops == 1);
	CHECK(plane.status.latched && !plane.status.stopped);
	CHECK(!atomic_load(&plane.gate));
	CHECK(handoff.result ==
	      (write_first ? ENTELEA_OK : ENTELEA_E_NOT_SENT));
	CHECK(device.writes == (write_first ? 1U : 0U));
	CHECK(!entelea_safety_query(&plane, ref, &record));
	CHECK(record.outcome == (write_first ? ENTELEA_GUARD_SENT :
				 ENTELEA_GUARD_DENIED));
	/* 两种顺序都必须等独立停止证明，不能从中断返回值推断。 */
	device.input.stop_epoch = device.stop_epoch;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(plane.status.stopped);
	evidence = final_proof(record.outcome);
	CHECK(!entelea_safety_reconcile(&plane, ref, &evidence));
	CHECK(output_store.units == (write_first ? 1U : 0U));
	return true;

failed:
	if (handoff.reached)
		CloseHandle(handoff.reached);
	if (handoff.resume)
		CloseHandle(handoff.resume);
	return false;
}

int main(void)
{
	if (!ordered() || !crossing() || !unknown() || !limits() ||
	    !permits() || !queued_and_stream() || !clock_at_handoff())
		return 1;
	if (!concurrent_stop(false) || !concurrent_stop(true))
		return 1;
	puts("PASS: Two-thread stop before and after driver acceptance");
	puts("PASS: Last-moment clock replacement, frequency and validity");
	puts("PASS: I42 commit first, cancellation and idempotent interruption");
	puts("PASS: Preemption, revocation, 19/20/21 and clock regression");
	puts("PASS: Lost reply, frozen quota, restart and reconciliation");
	puts("PASS: Profile, shadow, rate, calibration, clamping and allocation");
	puts("PASS: Frozen predecessor and cancelled stream block new output");
	puts("PASS: Work gate, artifact, personnel, replication and shared budget");
	return 0;
}
