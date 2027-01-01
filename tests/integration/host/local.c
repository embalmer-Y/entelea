/* SPDX-License-Identifier: Apache-2.0 */
#include "fixture.h"

static const struct entelea_task_output no_bytes;

/* 先按旧策略填满，再任意顺序回收。旧布局只用于构造历史，
 * 新宿主不能依赖这些物理位置。0、1、2、3 分别对应 F、N、N、共享。
 */
static bool layout(unsigned int mask, unsigned int shared, uint32_t candidate)
{
	struct entelea_task_id ids[4], next = { 80, 90 };
	unsigned int i, normal = 0, brief = 0;
	uint32_t order[] = { 2, 1, 1, shared };
	bool allowed;
	entelea_result_t rc;

	CHECK(boot());
	for (i = 0; i < 4; i++)
		CHECK(!queue(order[i], &ids[i]));
	for (i = 0; i < 4; i++) {
		if (mask & (1U << i)) {
			if (order[i] == 1)
				normal++;
			else
				brief++;
			continue;
		}
		CHECK(!entelea_host_runtime_cancel(runtime, ids[i]));
		CHECK(!entelea_host_runtime_abandon(runtime, ids[i]));
		CHECK(entelea_host_runtime_cancel(runtime, ids[i]) ==
		      ENTELEA_E_STALE);
	}
	allowed = normal + brief < 4 &&
		  (candidate == 1 ? normal < 3 : brief < 2);
	rc = queue(candidate, &next);
	CHECK(rc == (allowed ? ENTELEA_OK : ENTELEA_E_BUSY));
	if (allowed)
		CHECK(next.sequence == 5);
	else
		CHECK(next.generation == 80 && next.sequence == 90);
	CHECK(!test.diagnostics.handoffs && !test.diagnostics.executions);
	return true;
}

static bool layouts(void)
{
	unsigned int i, op;

	/* 共享位空时两个填充次序等价，去重后恰好 24 × 2。 */
	for (i = 0; i < 16; i++) {
		for (op = 1; op <= 2; op++) {
			CHECK(layout(i, 1, op));
			if (i & 8U)
				CHECK(layout(i, 2, op));
		}
	}
	return true;
}

static bool lengths(void)
{
	uint8_t bytes[257] = { 7 }, dest[256] = { 11 };
	struct entelea_task_input input = { bytes, 257 };
	struct entelea_task_output output = { dest, 255 };
	struct entelea_local_status status = { .length = 82 };
	struct entelea_task_id task_id = { 3, 4 };
	struct accepted *job = &test.jobs[1];

	CHECK(boot());
	CHECK(queue(0, &task_id) == ENTELEA_E_INVALID);
	CHECK(queue(99, &task_id) == ENTELEA_E_UNSUPPORTED);
	CHECK(queue(3, &task_id) == ENTELEA_E_RANGE);
	CHECK(entelea_host_runtime_submit(runtime, 1, input, none,
					  NULL, &task_id) ==
	      ENTELEA_E_RANGE);
	CHECK(task_id.generation == 3 && task_id.sequence == 4);
	input.size = 256;
	CHECK(!entelea_host_runtime_submit(runtime, 1, input, none,
					   NULL, &task_id));
	bytes[0] = 0;
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(job->input.size == 256 && job->input.data[0] == 7);
	CHECK(entelea_host_runtime_ack(runtime, task_id) == ENTELEA_E_STATE);
	finish(job);
	job->report.length = 257;
	CHECK(entelea_host_runtime_step_local(runtime) == ENTELEA_E_RANGE);
	CHECK(!test.diagnostics.executions);
	job->report.length = 256;
	job->report.data[255] = 9;
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(entelea_host_runtime_query(runtime, task_id, output, &status) ==
	      ENTELEA_E_NOMEM);
	CHECK(status.length == 82 && dest[0] == 11 && !dest[255]);
	CHECK(entelea_host_runtime_ack(runtime, task_id) == ENTELEA_E_STATE);
	output.capacity++;
	CHECK(!entelea_host_runtime_query(runtime, task_id, output, &status));
	CHECK(status.released && status.length == 256 && dest[255] == 9);
	CHECK(!entelea_host_runtime_ack(runtime, task_id));
	CHECK(test.diagnostics.reclaims == 1);
	runtime->sequence = UINT64_MAX;
	CHECK(queue(1, &task_id) == ENTELEA_E_RANGE && task_id.sequence == 1);
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

/* 轮询跨过截止刻度，即使证据被拒或回调报错也要当步固定期限结论。 */
static bool crossed(unsigned int fault, uint64_t end)
{
	struct entelea_task_id task_id;
	struct entelea_local_status status;
	struct accepted *job = &test.jobs[1];
	entelea_result_t rc;

	CHECK(boot());
	CHECK(!entelea_host_runtime_submit(runtime, 2, empty, boundary,
					  &mapping, &task_id));
	CHECK(!entelea_host_runtime_step_local(runtime));
	test.clock.now.ticks = 19;
	test.jump = end;
	if (fault == 1)
		test.poll = ENTELEA_E_IO;
	if (fault == 2)
		job->report.facts.id.generation++;
	if (fault == 3)
		finish(job);
	rc = entelea_host_runtime_step_local(runtime);
	if (fault == 1)
		CHECK(rc == ENTELEA_E_IO);
	else if (fault == 2)
		CHECK(rc == ENTELEA_E_STALE);
	else
		CHECK(rc == (end < 20 ? ENTELEA_OK : ENTELEA_E_TIMEOUT));
	CHECK(!entelea_host_runtime_query(runtime, task_id, no_bytes, &status));
	CHECK(status.result == (end < 20 ? ENTELEA_OK : ENTELEA_E_TIMEOUT));
	CHECK(job->stops == (fault == 3 ? 0U : 1U));
	CHECK(!entelea_host_runtime_ack(runtime, task_id));
	if (fault != 3) {
		CHECK(!test.diagnostics.reclaims);
		test.poll = 0;
		job->report.facts.id = task_id;
		finish(job);
		CHECK(!entelea_host_runtime_step_local(runtime));
	}
	CHECK(test.diagnostics.reclaims == 1 &&
	      test.diagnostics.executions == 1);
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

static bool tracking(void)
{
	struct entelea_task_id task_id;
	struct entelea_local_status status;
	struct accepted *job = &test.jobs[1];

	CHECK(boot());
	CHECK(!queue(1, &task_id));
	test.handoff = ENTELEA_E_BUSY;
	CHECK(entelea_host_runtime_step_local(runtime) == ENTELEA_E_BUSY);
	CHECK(!entelea_host_runtime_cancel(runtime, task_id));
	CHECK(!entelea_host_runtime_cancel(runtime, task_id));
	test.stop = ENTELEA_E_IO;
	CHECK(entelea_host_runtime_step_local(runtime) == ENTELEA_E_IO);
	test.stop = 0;
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(job->calls == 1 && job->stops == 2 && job->polls == 2);
	finish(job);
	job->report.facts.released = false;
	job->report.length = 1;
	job->report.data[0] = 9;
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(!entelea_host_runtime_query(runtime, task_id, no_bytes, &status));
	CHECK(status.result == ENTELEA_E_CANCELLED && !status.length);
	CHECK(!entelea_host_runtime_ack(runtime, task_id));
	job->report.facts.released = true;
	job->report.data[0]++;
	CHECK(entelea_host_runtime_step_local(runtime) == ENTELEA_E_CONFLICT);
	job->report.data[0]--;
	job->report.facts.execution_count++;
	CHECK(entelea_host_runtime_step_local(runtime) == ENTELEA_E_CONFLICT);
	CHECK(!test.diagnostics.reclaims && job->stops == 2);
	job->report.facts.execution_count--;
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(test.diagnostics.reclaims == 1 &&
	      test.diagnostics.executions == 1);
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

static bool lifecycle(void)
{
	struct entelea_runtime_config *config = &test.config;
	struct entelea_task_id task_id;
	struct entelea_local_status status;

	CHECK(configure());
	config->workers = 2;
	CHECK(entelea_host_runtime_start(runtime,
					 config) == ENTELEA_E_UNSUPPORTED);
	config->workers++;
	test.ops[0].id++;
	CHECK(entelea_host_runtime_start(runtime, config) == ENTELEA_E_INVALID);
	test.ops[0].id--;
	test.clock.fail_read = true;
	CHECK(entelea_host_runtime_start(runtime, config) == ENTELEA_E_IO);
	test.clock.fail_read = false;
	test.diagnostics.bound = true;
	CHECK(entelea_host_runtime_start(runtime, config) == ENTELEA_E_BUSY);
	test.diagnostics.bound = false;
	test.attach = ENTELEA_E_BUSY;
	CHECK(entelea_host_runtime_start(runtime, config) == ENTELEA_E_BUSY);
	CHECK(!test.diagnostics.bound && !test.detaches);
	test.attach = 0;
	test.sync = ENTELEA_E_CONFLICT;
	test.detach = ENTELEA_E_IO;
	CHECK(entelea_host_runtime_start(runtime, config) == ENTELEA_E_IO);
	CHECK(test.diagnostics.bound && test.detaches == 1);
	CHECK(entelea_host_runtime_start(runtime, config) == ENTELEA_E_STATE);
	test.sync = test.detach = 0;
	CHECK(!entelea_host_runtime_close(runtime));
	CHECK(!test.diagnostics.bound && test.detaches == 2);
	CHECK(!entelea_host_runtime_start(runtime, config));
	CHECK(!queue(1, &task_id));
	CHECK(entelea_host_runtime_close(runtime) == ENTELEA_E_BUSY);
	CHECK(!entelea_host_runtime_query(runtime, task_id, no_bytes, &status));
	CHECK(status.result == ENTELEA_E_NOT_SENT);
	CHECK(!entelea_host_runtime_ack(runtime, task_id));
	CHECK(!entelea_host_runtime_close(runtime));
	CHECK(entelea_host_runtime_start(runtime, config) == ENTELEA_E_STALE);
	lab.ports.writer = ++lab.writer;
	CHECK(!entelea_host_runtime_start(runtime, config));
	CHECK(entelea_host_runtime_ack(runtime, task_id) == ENTELEA_E_STALE);
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

static bool timing(void)
{
	struct entelea_task_id task_id;
	unsigned int fault;

	for (fault = 0; fault < 4; fault++) {
		CHECK(crossed(fault, 20));
		CHECK(crossed(fault, 21));
	}
	CHECK(crossed(3, 19));
	CHECK(boot());
	CHECK(!entelea_host_runtime_submit(runtime, 1, empty, boundary,
					  &mapping, &task_id));
	test.current.epoch++;
	CHECK(entelea_host_runtime_step_local(runtime) == ENTELEA_E_STALE);
	CHECK(!test.jobs[1].calls);
	CHECK(!entelea_host_runtime_abandon(runtime, task_id));
	test.current = mapping;
	test.current.ticks_per_second++;
	CHECK(entelea_host_runtime_submit(runtime, 1, empty, boundary,
					  &mapping, &task_id) ==
	      ENTELEA_E_STALE);
	test.current = mapping;
	test.clock.now.ticks = 11;
	CHECK(entelea_host_runtime_submit(runtime, 1, empty, boundary,
					  &mapping, &task_id) ==
	      ENTELEA_E_STALE);
	test.clock.fail_read = true;
	CHECK(entelea_host_runtime_submit(runtime, 1, empty, boundary,
					  &mapping, &task_id) ==
	      ENTELEA_E_IO);
	return true;
}

/* 同一资源只能有一份借用。释放后即使未取结果也可把执行额度交给下一项。 */
static bool sharing(void)
{
	uint8_t bytes[] = { 2, 9 };
	struct entelea_task_input input = { bytes, 2 };
	struct entelea_task_id first_id, second_id, third_id, fourth_id;

	CHECK(boot());
	CHECK(!entelea_host_runtime_submit(runtime, 3, input, none,
					   NULL, &first_id));
	CHECK(!entelea_host_runtime_submit(runtime, 4, input, none,
					   NULL, &second_id));
	CHECK(!queue(2, &third_id));
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(test.jobs[1].calls && !test.jobs[2].calls && test.jobs[3].calls);
	CHECK(!queue(1, &fourth_id));
	finish(&test.jobs[1]);
	test.jobs[1].report.length = 1;
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(test.jobs[2].calls && test.jobs[4].calls);
	CHECK(queue(1, &fourth_id) == ENTELEA_E_BUSY);
	CHECK(!entelea_host_runtime_abandon(runtime, first_id));
	CHECK(test.diagnostics.reclaims == 1);
	CHECK(!entelea_host_runtime_abandon(runtime, second_id));
	CHECK(!entelea_host_runtime_abandon(runtime, third_id));
	CHECK(!entelea_host_runtime_abandon(runtime, fourth_id));
	CHECK(entelea_host_runtime_close(runtime) == ENTELEA_E_BUSY);
	CHECK(test.jobs[2].stops == 1 && test.jobs[3].stops == 1);
	finish(&test.jobs[2]);
	test.jobs[2].report.length = 1;
	finish(&test.jobs[3]);
	finish(&test.jobs[4]);
	CHECK(!entelea_host_runtime_close(runtime));
	CHECK(test.diagnostics.dropped && test.diagnostics.reclaims == 4);
	return true;
}

/* 短时计算持续到达时，普通计算每轮仍能交接。槽地址反复复用，
 * 延迟到达的原标识不能确认、放弃或释放新的占用。
 */
static bool fairness(void)
{
	struct entelea_task_id fast, normal, prior = { 0 };
	struct accepted *first_job, *second_job;
	unsigned int i;

	CHECK(boot());
	for (i = 0; i < 12; i++) {
		CHECK(!queue(2, &fast));
		CHECK(!queue(1, &normal));
		/* 后端写完报告尚未合并，先前两项仍须占槽。 */
		CHECK(test.diagnostics.reclaims == (i ? 2 * (i - 1) : 0));
		CHECK(!entelea_host_runtime_step_local(runtime));
		CHECK(test.diagnostics.reclaims == 2 * i);
		if (i)
			CHECK(entelea_host_runtime_abandon(runtime, prior) ==
			      ENTELEA_E_STALE);
		first_job = &test.jobs[fast.sequence];
		second_job = &test.jobs[normal.sequence];
		CHECK(first_job->calls == 1 && second_job->calls == 1);
		CHECK(!entelea_host_runtime_abandon(runtime, fast));
		CHECK(!entelea_host_runtime_abandon(runtime, normal));
		finish(first_job);
		finish(second_job);
		prior = normal;
	}
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(test.diagnostics.handoffs == 24);
	CHECK(test.diagnostics.executions == 24);
	CHECK(test.diagnostics.reclaims == 24);
	CHECK(!entelea_host_runtime_close(runtime));
	return true;
}

int main(void)
{
	if (!layouts() || !lengths() || !tracking() || !timing() ||
	    !lifecycle() || !sharing() || !fairness())
		return 1;
	puts("PASS: Host local, 48 admissions, deadlines and restart");
	return 0;
}
