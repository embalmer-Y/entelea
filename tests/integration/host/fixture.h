/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_RUNTIME_H
#define ENTELEA_TEST_RUNTIME_H

#include "runtime_storage.h"
#include <action_fixture.h>
#include <test_clock.h>

/* 执行端独立持有每次交接的地址、快照和尝试记录。不可从宿主倒填。 */
struct accepted {
	struct entelea_task_input input;
	struct entelea_local_report report;
	unsigned int calls, polls, stops;
	uint32_t operation;
};

struct bench {
	struct entelea_test_clock clock;
	struct entelea_timebase current;
	entelea_clock_t source;
	struct entelea_host_diagnostic_record diagnostics;
	struct entelea_local_operation ops[4];
	struct entelea_host_route routes[2];
	struct entelea_runtime_config config;
	struct accepted jobs[32];
	struct entelea_broker_progress committed;
	uint64_t jump;
	unsigned int attaches, detaches;
	entelea_result_t attach, detach, handoff, stop, poll, sync;
};

static struct bench test;
static struct entelea_host_runtime runtime_storage;
static struct entelea_host_runtime *const runtime = &runtime_storage;
static const entelea_instant_t none;
static const struct entelea_task_input empty;

static entelea_result_t attach(void *context, uint64_t writer)
{
	struct bench *bench = context;

	bench->attaches++;
	if (lab.writer != writer)
		return ENTELEA_E_STALE;
	return bench->attach;
}

static entelea_result_t detach(void *context)
{
	struct bench *bench = context;

	bench->detaches++;
	return bench->detach;
}

static entelea_result_t handoff(void *context, struct entelea_task_id task_id,
				uint32_t operation_id,
				struct entelea_task_input input)
{
	struct bench *bench = context;
	struct accepted *job;

	if (task_id.sequence >= 32)
		return ENTELEA_E_NOT_SENT;
	job = &bench->jobs[task_id.sequence];
	job->input = input;
	job->operation = operation_id;
	job->calls++;
	job->report.facts.id = task_id;
	job->report.facts.result = ENTELEA_PENDING;
	return bench->handoff;
}

static entelea_result_t poll_job(void *context, struct entelea_task_id task_id,
				 struct entelea_local_report *out)
{
	struct bench *bench = context;
	struct accepted *job = &bench->jobs[task_id.sequence];

	job->polls++;
	if (bench->jump)
		bench->clock.now.ticks = bench->jump;
	*out = job->report;
	return bench->poll;
}

static entelea_result_t stop_job(void *context, struct entelea_task_id task_id)
{
	struct bench *bench = context;

	bench->jobs[task_id.sequence].stops++;
	return bench->stop;
}

/*
 * 宿主轮询不消费事实。原测试介质的单次取走语义仅用于第 41 批，
 * 此处留到 sync 看到同一执行引用下已提交的序号才归还。
 */
static entelea_result_t backend(void *context, uint32_t operation,
				const struct entelea_broker_job *job,
				struct entelea_broker_evidence *out)
{
	struct entelea_broker_evidence held = lab.next;
	entelea_result_t rc = invoke(context, operation, job, out);

	if (operation == ENTELEA_POLL)
		lab.next = held;
	return rc;
}

static entelea_result_t confirm(void *context,
				const struct entelea_broker_progress *progress)
{
	struct bench *bench = context;
	const struct entelea_broker_ref *ref = &lab.next.ref;
	size_t i;

	if (bench->sync)
		return bench->sync;
	/* 本装配不淘汰历史。即使宿主内存重建也不能忘掉已确认的事实。 */
	if (progress->floor < bench->committed.floor ||
	    progress->count < bench->committed.count)
		return ENTELEA_E_CONFLICT;
	for (i = 0; i < bench->committed.count; i++) {
		const struct entelea_broker_position *old;
		const struct entelea_broker_position *now;

		old = &bench->committed.positions[i];
		now = &progress->positions[i];
		if (old->ref.device != now->ref.device ||
		    old->ref.source != now->ref.source ||
		    old->ref.request != now->ref.request ||
		    old->ref.generation != now->ref.generation ||
		    old->ref.writer != now->ref.writer ||
		    old->sequence > now->sequence ||
		    (old->acknowledged && !now->acknowledged) ||
		    (old->released && !now->released))
			return ENTELEA_E_CONFLICT;
	}
	bench->committed = *progress;
	for (i = 0; i < progress->count; i++) {
		const struct entelea_broker_position *position =
			&progress->positions[i];

		if (ref->device == position->ref.device &&
		    ref->source == position->ref.source &&
		    ref->request == position->ref.request &&
		    ref->writer == position->ref.writer &&
		    ref->generation == position->ref.generation &&
		    lab.next.sequence <= position->sequence)
			lab.next = (struct entelea_broker_evidence){ 0 };
	}
	return ENTELEA_OK;
}

/* 每个独立场景重建装配，重启实验另保留原介质和后端。 */
static bool configure(void)
{
	CHECK(setup(8));
	memset(&test, 0, sizeof(test));
	memset(runtime, 0, sizeof(*runtime));
	test.clock = (struct entelea_test_clock){ { 7, 12 }, 3, false };
	test.current = mapping;
	test.source = (entelea_clock_t){ &test.clock, entelea_test_clock_read };
	/* 前两项是独立资源，后两项模拟不同操作共用一个独占设备。 */
	test.ops[0] = (struct entelea_local_operation){
		.id = 1, .resource = 1, .limit = 2,
		.input_max = 256, .output_max = 256,
	};
	test.ops[1] = test.ops[0];
	test.ops[1].id = 2;
	test.ops[1].resource = 2;
	test.ops[1].brief = true;
	test.ops[2] = (struct entelea_local_operation){
		.id = 3, .resource = 3, .limit = 1,
		.input_min = 2, .input_max = 2,
		.output_min = 1, .output_max = 1,
	};
	test.ops[3] = test.ops[2];
	test.ops[3].id = 4;
	test.ops[3].brief = true;
	lab.ports.invoke = backend;
	test.config = (struct entelea_runtime_config){
		.source = &test.source, .current = &test.current,
		.record = &test.diagnostics, .operations = test.ops,
		.count = 4, .workers = 3, .storage = fixture->storage,
		.routes = test.routes, .action_capacity = 8, .context = &test,
		.attach = attach, .detach = detach, .handoff = handoff,
		.poll = poll_job, .stop = stop_job, .sync = confirm,
	};
	return true;
}

static inline bool boot(void)
{
	CHECK(configure());
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	return true;
}

static inline entelea_result_t queue(uint32_t operation_id,
				     struct entelea_task_id *task_id)
{
	return entelea_host_runtime_submit(runtime, operation_id,
					   empty, none, NULL, task_id);
}

static inline void finish(struct accepted *job)
{
	job->report.facts.execution_known = true;
	job->report.facts.execution_count = 1;
	job->report.facts.result = ENTELEA_OK;
	job->report.facts.released = true;
}

#endif /* ENTELEA_TEST_RUNTIME_H */
