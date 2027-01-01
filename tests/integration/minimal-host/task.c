/* SPDX-License-Identifier: Apache-2.0 */
#include "host_lifecycle.h"

#include <test_clock.h>

#include <stdio.h>

/* 断言中的调用必须执行，不能随 NDEBUG 消失。 */
#define CHECK(test)							\
	do {								\
		if (!(test)) {						\
			fprintf(stderr, "%s:%d: %s\n", __func__,	\
				__LINE__, #test);			\
			return false;					\
		}							\
	} while (0)

static const uint8_t bytes_a[] = { 3, 9 };
static const uint8_t bytes_b[] = { 8, 2 };
static const struct entelea_task_input input_a = { bytes_a, 2 };
static const struct entelea_task_input input_b = { bytes_b, 2 };
static const struct entelea_task_output no_space = { NULL, 0 };
static const struct entelea_task_id sentinel = { UINT64_MAX, 47 };

/* 执行端独立记录实际调用。让交接应答、计算和归还引用分别发生。 */
struct executor {
	bool attached;			/* 是否接入本轮宿主 */
	struct entelea_task_input input;	/* 借用的槽内副本 */
	struct entelea_task_id id;	/* 实际接手的标识 */
	struct entelea_task_report report; /* 可替换为迟到或冲突的快照 */
	entelea_result_t handoff_status; /* 交接调用的应答，可模拟丢失 */
	entelea_result_t poll_status;	/* 查询调用的应答，独立于任务结果 */
	entelea_result_t stop_status;	/* 停止调用应答，E_IO 模拟送达后丢包 */
	bool stop_received;		/* 当前标识的停止请求是否已经送达 */
	unsigned int stops;		/* 停止尝试，包含未送达和应答丢失 */
	unsigned int received;		/* 按完整任务标识去重后的送达次数 */
	struct entelea_test_clock *during_poll; /* 在查询期间改变这个时钟 */
	uint64_t poll_ticks;		/* 注入查询结束时的刻度 */
	bool fail_after_poll;		/* 只让查询后的读钟失败 */
	unsigned int attempts;		/* 进入交接回调的次数 */
	unsigned int not_sent;		/* 明确拒绝，未持有输入的次数 */
	unsigned int executions;	/* 实际读取输入并计算的次数 */
	unsigned int polls;		/* 查询原交接的次数 */
};

/*
 * 驱动持有宿主、配置、外部记录和执行端。准备后不得移动它们。
 * clock 控制读数，current 独立提供时基，source 负责记录读取次数。
 * 这样可以只换映射、不改读数，检查宿主是否误用了过期的时点。
 */
struct fixture {
	struct entelea_host host;
	struct entelea_host_config config;
	struct entelea_host_diagnostic_record record;
	struct executor executor;
	struct entelea_test_clock clock;
	struct entelea_timebase current;
	entelea_clock_t source;
	unsigned int reads;		/* 时钟读取次数，包括启动采样 */
	bool change_epoch;		/* 模拟读取期间时基起点改变 */
	unsigned int reclaims;		/* 驱动观察到的占用到空闲次数 */
};

static bool same_id(struct entelea_task_id left, struct entelea_task_id right)
{
	return left.generation == right.generation &&
	       left.sequence == right.sequence;
}

static entelea_result_t attach(void *context)
{
	struct executor *executor = context;

	if (executor->attached)
		return ENTELEA_E_BUSY;
	executor->attached = true;
	return ENTELEA_OK;
}

static entelea_result_t detach(void *context)
{
	struct executor *executor = context;

	if (!executor->attached || executor->input.data)
		return ENTELEA_E_STATE;
	executor->attached = false;
	return ENTELEA_OK;
}

static entelea_result_t handoff(void *context, struct entelea_task_id task_id,
				struct entelea_task_input input)
{
	struct executor *executor = context;

	executor->attempts++;
	if (!executor->attached || executor->input.data ||
	    !input.data || input.size != 2)
		return ENTELEA_E_STATE;
	if (executor->handoff_status == ENTELEA_E_NOT_SENT) {
		executor->not_sent++;
		return ENTELEA_E_NOT_SENT;
	}

	/* 即使应答丢失，执行端仍保存输入引用，下一步才实际读取。 */
	executor->id = task_id;
	executor->input = input;
	executor->stop_received = false;
	executor->report = (struct entelea_task_report){
		.id = task_id, .result = ENTELEA_PENDING,
		.execution_known = true,
	};
	return executor->handoff_status;
}

static entelea_result_t poll(void *context, struct entelea_task_id task_id,
			     struct entelea_task_report *out)
{
	struct executor *executor = context;

	executor->polls++;
	if (!executor->attached || !same_id(executor->id, task_id))
		return ENTELEA_E_STATE;
	if (executor->during_poll) {
		executor->during_poll->now.ticks = executor->poll_ticks;
		executor->during_poll->fail_read = executor->fail_after_poll;
	}
	/* 先写报告再返回错误，验证宿主不会采信失败调用的输出。 */
	*out = executor->report;
	return executor->poll_status;
}

/* 送达只改变执行端的停止记录。计算、报告与释放仍由驱动分开触发。 */
static entelea_result_t stop(void *context, struct entelea_task_id task_id)
{
	struct executor *executor = context;

	executor->stops++;
	if (!executor->attached || !same_id(executor->id, task_id))
		return ENTELEA_E_STATE;
	if (!executor->stop_received && (executor->stop_status == ENTELEA_OK ||
				  executor->stop_status == ENTELEA_E_IO)) {
		executor->stop_received = true;
		executor->received++;
	}
	return executor->stop_status;
}

/* 可以在真正开始计算后先报告执行，稍后才产生结果或遇到故障。 */
static bool begin_compute(struct executor *executor)
{
	CHECK(executor->input.data &&
	      executor->report.result == ENTELEA_PENDING);
	/* 驱动累计实际计算，报告只累计当前标识，两者独立核对。 */
	executor->executions++;
	executor->report.execution_known = true;
	executor->report.execution_count++;
	return true;
}

static bool compute(struct executor *executor)
{
	const uint8_t *data = executor->input.data;

	CHECK(begin_compute(executor));
	executor->report.value = data[0] > data[1] ? data[0] : data[1];
	executor->report.result = ENTELEA_OK;
	return true;
}

static void release(struct executor *executor)
{
	executor->input = (struct entelea_task_input){ 0 };
	executor->report.released = true;
}

static entelea_result_t read_clock(void *context, entelea_instant_t *out)
{
	struct fixture *fixture = context;

	fixture->reads++;
	if (fixture->change_epoch)
		fixture->current.epoch++;
	return entelea_test_clock_read(&fixture->clock, out);
}

static void prepare(struct fixture *fixture)
{
	*fixture = (struct fixture){
		.clock = { { 7, 10 }, 1, false },
		.current = { 7, 1000, 1, true },
		.source = { fixture, read_clock },
		.config = {
			.source = &fixture->source,
			.current = &fixture->current,
			.record = &fixture->record,
			.executor = { &fixture->executor, attach, detach },
			.tasks = { handoff, poll, stop },
		},
	};
}

static entelea_result_t submit(struct fixture *fixture,
			       struct entelea_task_input input, uint64_t ticks,
			       struct entelea_task_id *out)
{
	entelea_instant_t deadline = { 7, ticks };

	return entelea_host_submit(&fixture->host, input, deadline,
				   &fixture->current,
				   &fixture->current, out);
}

/* 只由驱动观测槽的变化。重复确认、晚到的事件都不能增加回收次数。 */
static entelea_result_t observe(struct fixture *fixture,
				struct entelea_task_id task_id,
				entelea_result_t (*operation)(
					struct entelea_host *,
					struct entelea_task_id))
{
	enum entelea_task_slot_state before = fixture->host.slot.state;
	entelea_result_t result = operation(&fixture->host, task_id);

	if (before == ENTELEA_TASK_SLOT_OCCUPIED &&
	    fixture->host.slot.state == ENTELEA_TASK_SLOT_EMPTY)
		fixture->reclaims++;
	return result;
}

static entelea_result_t step(struct fixture *fixture)
{
	enum entelea_task_slot_state before = fixture->host.slot.state;
	entelea_result_t result = entelea_host_step(&fixture->host,
						    &fixture->current);

	if (before == ENTELEA_TASK_SLOT_OCCUPIED &&
	    fixture->host.slot.state == ENTELEA_TASK_SLOT_EMPTY)
		fixture->reclaims++;
	return result;
}

static bool busy(struct fixture *fixture)
{
	struct entelea_task_id out = sentinel;
	unsigned int reads = fixture->reads;

	CHECK(submit(fixture, input_b, 30, &out) == ENTELEA_E_BUSY);
	CHECK(same_id(out, sentinel) && fixture->reads == reads);
	CHECK(fixture->host.slot.state == ENTELEA_TASK_SLOT_OCCUPIED);
	CHECK(fixture->host.slot.input[0] == 3 &&
	      fixture->host.slot.input[1] == 9);
	return true;
}

/*
 * 宿主重启会清零诊断，测试执行端和驱动的计数继续累计。若 A 已在
 * 上轮执行并回收，核对 B 时从三项独立观察值各减一。
 */
static bool counts(const struct fixture *fixture,
		   unsigned int prior, uint64_t lost)
{
	const struct executor *executor = &fixture->executor;
	const struct entelea_host_diagnostic_record *record = &fixture->record;

	CHECK(record->handoffs + prior == executor->attempts -
	      executor->not_sent);
	CHECK(record->executions + prior == executor->executions);
	CHECK(record->reclaims + prior == fixture->reclaims);
	CHECK(record->dropped == lost && !record->overflow);
	return true;
}

/* 这里用零表示样例没有观察时间。有效样例均从刻度 10 开始。 */
static bool take(struct fixture *fixture, struct entelea_task_id task_id,
		 enum entelea_host_event_kind kind, uint64_t ticks,
		 entelea_result_t result)
{
	struct entelea_host_event event;

	CHECK(entelea_host_diagnostics_pop(&fixture->record,
					   &event) == ENTELEA_OK);
	CHECK(same_id(event.id, task_id) && event.kind == kind);
	CHECK(event.time_valid == (ticks != 0));
	CHECK(event.observed.clock_id == (ticks ? 7U : 0U));
	CHECK(event.observed.ticks == ticks && event.result == result);
	CHECK(event.occupied == (kind != ENTELEA_HOST_RECLAIMED));
	return true;
}

/* A 的入队及交接时刻固定。仅在接受实际执行证据时保留执行事件。 */
static bool trace_a(struct fixture *fixture, struct entelea_task_id task_id,
		    entelea_result_t handoff_result, uint64_t executed_at,
		    entelea_result_t conclusion)
{
	CHECK(counts(fixture, 0, 0));
	CHECK(take(fixture, task_id, ENTELEA_HOST_QUEUED, 10, ENTELEA_PENDING));
	CHECK(take(fixture, task_id, ENTELEA_HOST_HANDOFF, 12, handoff_result));
	CHECK(take(fixture, task_id, ENTELEA_HOST_EXECUTED,
		   executed_at, ENTELEA_OK));
	CHECK(take(fixture, task_id, ENTELEA_HOST_RECLAIMED, 0, conclusion));
	CHECK(!fixture->record.count);
	return true;
}

/* 在 B 占槽时注入 A 的结果和释放通知。分别覆盖同轮和重启。 */
static bool old_report(struct fixture *fixture, struct entelea_task_id old)
{
	struct entelea_task_report saved = fixture->executor.report;
	entelea_result_t result = ENTELEA_E_BUSY;

	fixture->executor.report = (struct entelea_task_report){
		.id = old, .result = ENTELEA_OK, .value = 9, .released = true,
		.execution_known = true, .execution_count = 1,
	};
	CHECK(step(fixture) == ENTELEA_E_STALE);
	CHECK(entelea_host_cancel(&fixture->host, old) == ENTELEA_E_STALE);
	CHECK(entelea_host_ack(&fixture->host, old) == ENTELEA_E_STALE);
	CHECK(entelea_host_abandon(&fixture->host, old) == ENTELEA_E_STALE);
	CHECK(entelea_host_query(&fixture->host, old, no_space, &result) ==
	      ENTELEA_E_STALE);
	CHECK(result == ENTELEA_E_BUSY && fixture->reclaims == 1);
	CHECK(fixture->host.slot.state == ENTELEA_TASK_SLOT_OCCUPIED);
	CHECK(fixture->host.task.result == ENTELEA_PENDING);
	CHECK(fixture->host.slot.input[0] == 8 &&
	      fixture->host.slot.input[1] == 2);
	fixture->executor.report = saved;
	return true;
}

/* 正常、超时及带任务关闭后都实际执行 B，核对旧通知无权停止它。 */
static bool run_b(struct fixture *fixture,
		  struct entelea_task_id first, bool restart)
{
	struct executor *executor = &fixture->executor;
	struct entelea_host *host = &fixture->host;
	struct entelea_task_id second;
	unsigned int stops = executor->stops;
	uint64_t ticks = fixture->clock.now.ticks;
	uint8_t bytes[] = { 0xa5, 0x5a };
	struct entelea_task_output out = { bytes, 1 };
	entelea_result_t result = ENTELEA_E_IO;

	/* 满载时被拒的 B 必须重新显式提交。重启后首项可重用序号 1。 */
	CHECK(executor->attempts == 1 &&
	      submit(fixture, input_b, 30, &second) == ENTELEA_OK);
	CHECK(second.generation == (restart ? 2U : 1U));
	CHECK(second.sequence == (restart ? 1U : 2U));
	CHECK(step(fixture) == ENTELEA_OK && old_report(fixture, first));
	CHECK(executor->stops == stops && !executor->stop_received);
	CHECK(compute(executor) && executor->report.value == 8);
	release(executor);
	CHECK(step(fixture) == ENTELEA_OK);
	CHECK(entelea_host_query(host, second, out, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_OK && bytes[0] == 8 && bytes[1] == 0x5a);
	CHECK(observe(fixture, second, entelea_host_ack) == ENTELEA_OK);
	CHECK(executor->attempts == 2 && executor->executions == 2 &&
	      fixture->reclaims == 2);
	CHECK(entelea_host_close(host) == ENTELEA_OK && !executor->attached);
	CHECK(!fixture->record.bound && !host->clock.source.read);
	CHECK(host->slot.state == ENTELEA_TASK_SLOT_UNPREPARED);
	CHECK(counts(fixture, restart ? 1 : 0, 0));
	CHECK(take(fixture, second, ENTELEA_HOST_QUEUED, ticks,
		   ENTELEA_PENDING));
	CHECK(take(fixture, second, ENTELEA_HOST_HANDOFF, ticks, ENTELEA_OK));
	CHECK(take(fixture, second, ENTELEA_HOST_EXECUTED, ticks, ENTELEA_OK));
	CHECK(take(fixture, second, ENTELEA_HOST_RECLAIMED, 0, ENTELEA_OK));
	CHECK(!fixture->record.count);
	return true;
}

static bool run_pair(bool release_first, bool restart)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_host *host = &fixture.host;
	uint8_t original[] = { 3, 9 };
	struct entelea_task_input input = { original, 2 };
	struct entelea_task_id first;
	uint8_t bytes[] = { 0xa5, 0x5a };
	struct entelea_task_output out = { bytes, 2 };
	entelea_result_t result = ENTELEA_E_IO;

	prepare(&fixture);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(step(&fixture) == ENTELEA_OK && !executor->attempts);
	CHECK(submit(&fixture, input, 20, &first) == ENTELEA_OK);
	CHECK(first.generation == 1 && first.sequence == 1);
	original[0] = original[1] = 0;
	CHECK(busy(&fixture) && !executor->attempts);
	CHECK(entelea_host_query(host, first, out, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_PENDING && bytes[0] == 0xa5);
	CHECK(entelea_host_ack(host, first) == ENTELEA_E_STATE);

	fixture.clock.now.ticks = 12;
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reads == 3);
	CHECK(executor->input.data == host->slot.input &&
	      same_id(executor->id, first));
	CHECK(busy(&fixture) && step(&fixture) == ENTELEA_OK);
	CHECK(executor->attempts == 1 && !executor->executions &&
	      executor->polls == 1);
	CHECK(compute(executor) && executor->report.value == 9);
	if (release_first)
		release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && busy(&fixture));
	CHECK(entelea_host_ack(host, first) == ENTELEA_E_STATE);

	/* 取值失败不能算作已读取，也不能交付半个结果或改写结果码。 */
	out.capacity = 0;
	CHECK(entelea_host_query(host, first, out, &result) == ENTELEA_E_NOMEM);
	CHECK(result == ENTELEA_PENDING && bytes[0] == 0xa5);
	CHECK(entelea_host_ack(host, first) == ENTELEA_E_STATE);
	out.capacity = 1;
	CHECK(entelea_host_query(host, first, out, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_OK && bytes[0] == 9 && bytes[1] == 0x5a);
	bytes[0] = 0;
	CHECK(entelea_host_query(host, first, out, &result) == ENTELEA_OK);
	CHECK(bytes[0] == 9 && busy(&fixture));

	/* 模拟重复释放。首份已确认后，不需要再向执行端取证。 */
	if (release_first) {
		unsigned int polls = executor->polls;

		release(executor);
		CHECK(step(&fixture) == ENTELEA_OK && executor->polls == polls);
		CHECK(!fixture.reclaims && busy(&fixture));
	}

	/* 第一次确认前已释放时可立即回收。反过来必须继续保留副本。 */
	CHECK(observe(&fixture, first, entelea_host_ack) == ENTELEA_OK);
	if (!release_first) {
		CHECK(observe(&fixture, first, entelea_host_ack) == ENTELEA_OK);
		CHECK(busy(&fixture) && !fixture.reclaims);
		CHECK(entelea_host_abandon(host, first) == ENTELEA_E_STATE);
		CHECK(entelea_host_query(host, first, out, &result) ==
		      ENTELEA_E_STATE);
		release(executor);
		CHECK(step(&fixture) == ENTELEA_OK);
	}

	CHECK(step(&fixture) == ENTELEA_OK && fixture.reclaims == 1);
	CHECK(host->slot.state == ENTELEA_TASK_SLOT_EMPTY);
	CHECK(!host->slot.input[0] && !host->slot.input[1]);
	CHECK(!host->slot.output[0] && executor->executions == 1);
	CHECK(entelea_host_ack(host, first) == ENTELEA_E_STALE);
	CHECK(trace_a(&fixture, first, ENTELEA_OK, 12, ENTELEA_OK));
	if (restart) {
		CHECK(entelea_host_close(host) == ENTELEA_OK);
		CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	}

	return run_b(&fixture, first, restart);
}

static bool check_abandon(bool before_handoff)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_task_id task_id;
	uint8_t original[] = { 3, 9 };
	struct entelea_task_input input = { original, 2 };
	entelea_result_t result = ENTELEA_E_BUSY;

	prepare(&fixture);
	CHECK(entelea_host_start(&fixture.host, &fixture.config) == ENTELEA_OK);
	CHECK(submit(&fixture, input, 20, &task_id) == ENTELEA_OK);
	if (before_handoff) {
		CHECK(observe(&fixture, task_id,
			      entelea_host_abandon) == ENTELEA_OK);
		original[0] = original[1] = 0;
		CHECK(busy(&fixture));
	} else {
		/* 对方已接手，只有应答丢失。放弃后仍要核对原交接。 */
		executor->handoff_status = ENTELEA_E_IO;
	}

	fixture.clock.now.ticks = 12;
	CHECK(step(&fixture) == executor->handoff_status && busy(&fixture));
	CHECK(observe(&fixture, task_id, entelea_host_abandon) == ENTELEA_OK);
	CHECK(observe(&fixture, task_id, entelea_host_abandon) == ENTELEA_OK);
	CHECK(entelea_host_ack(&fixture.host, task_id) == ENTELEA_E_STATE);
	CHECK(step(&fixture) == ENTELEA_OK && step(&fixture) == ENTELEA_OK);
	CHECK(executor->attempts == 1 && executor->polls == 2 &&
	      !executor->executions);
	CHECK(compute(executor) && executor->report.value == 9);
	CHECK(step(&fixture) == ENTELEA_OK && busy(&fixture));
	CHECK(entelea_host_query(&fixture.host, task_id, no_space, &result) ==
	      ENTELEA_E_STATE);
	CHECK(result == ENTELEA_E_BUSY && !fixture.reclaims);
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && step(&fixture) == ENTELEA_OK);
	CHECK(executor->executions == 1 && executor->attempts == 1 &&
	      fixture.reclaims == 1);
	CHECK(!executor->stops);
	CHECK(trace_a(&fixture, task_id, executor->handoff_status,
		      12, ENTELEA_OK));
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 宿主只接受与原终态一致的释放证据。先制造查询失败，再制造冲突。 */
static bool check_reports(void)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_task_id task_id;
	entelea_result_t result;
	uint8_t value = 9;
	struct entelea_task_output out = { &value, 1 };

	prepare(&fixture);
	CHECK(entelea_host_start(&fixture.host, &fixture.config) == ENTELEA_OK);
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_OK);
	executor->handoff_status = ENTELEA_PENDING;
	CHECK(step(&fixture) == ENTELEA_E_STATE);
	executor->report.id.sequence = 0;
	CHECK(step(&fixture) == ENTELEA_E_INVALID && busy(&fixture));
	executor->report.id = task_id;
	executor->report.released = true;
	CHECK(step(&fixture) == ENTELEA_E_STATE && busy(&fixture));
	executor->report.result = INT32_MAX;
	CHECK(step(&fixture) == ENTELEA_E_STATE && busy(&fixture));

	executor->poll_status = INT32_MIN;
	CHECK(step(&fixture) == ENTELEA_E_STATE && busy(&fixture));
	/* 让执行端进入计算，再单独注入成功字节为零的边界值。 */
	executor->report.result = ENTELEA_PENDING;
	CHECK(begin_compute(executor));
	executor->report.result = ENTELEA_OK;
	executor->report.value = 0;
	executor->poll_status = ENTELEA_E_IO;
	CHECK(step(&fixture) == ENTELEA_E_IO && busy(&fixture));
	CHECK(entelea_host_query(&fixture.host, task_id, out,
				 &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_PENDING && value == 9);
	executor->poll_status = ENTELEA_OK;
	executor->report.released = false;
	CHECK(step(&fixture) == ENTELEA_OK);

	executor->report.released = true;
	executor->report.value = 7;
	CHECK(step(&fixture) == ENTELEA_E_CONFLICT);
	executor->report.result = ENTELEA_E_IO;
	CHECK(step(&fixture) == ENTELEA_E_CONFLICT);
	CHECK(entelea_host_query(&fixture.host, task_id, out,
				 &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_OK && !value);
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK &&
	      busy(&fixture));
	executor->report.result = ENTELEA_OK;
	executor->report.value = 0;
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reclaims == 1);
	CHECK(executor->attempts == 1 &&
	      entelea_host_close(&fixture.host) == ENTELEA_OK);
	CHECK(counts(&fixture, 0, 0));
	return true;
}

/* 注入未知内部状态，验证既不会覆盖旧输入，也不会把它交给执行端。 */
static bool check_invalid_state(void)
{
	struct fixture fixture;
	struct entelea_task_id task_id = sentinel;

	prepare(&fixture);
	CHECK(entelea_host_start(&fixture.host, &fixture.config) == ENTELEA_OK);
	fixture.host.slot.state = (enum entelea_task_slot_state)UINT8_MAX;
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_E_STATE);
	CHECK(same_id(task_id, sentinel) && step(&fixture) == ENTELEA_E_STATE);
	fixture.host.slot.state = ENTELEA_TASK_SLOT_EMPTY;
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_OK);
	fixture.host.task.phase = (enum entelea_task_phase)UINT8_MAX;
	CHECK(step(&fixture) == ENTELEA_E_STATE && busy(&fixture));
	CHECK(entelea_host_cancel(&fixture.host, task_id) == ENTELEA_E_STATE);
	CHECK(!fixture.executor.attempts && !fixture.executor.polls);

	/* 撤销注入后，放弃结果并让排队任务到期，检查仍能正常清理。 */
	fixture.host.task.phase = ENTELEA_TASK_QUEUED;
	CHECK(observe(&fixture, task_id, entelea_host_abandon) == ENTELEA_OK);
	fixture.clock.now.ticks = 20;
	CHECK(step(&fixture) == ENTELEA_E_TIMEOUT && fixture.reclaims == 1);
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

enum fault {
	NORMAL,
	READ_ERROR,
	ROLLBACK,
	RESTART,
	INVALIDATED,
	RATE_CHANGE,
	DURING_READ,
	WRONG_DOMAIN,
	MISSING_MAP,
};

struct time_case {
	uint64_t ticks;			/* 本次检查的读数，启动时为 10 */
	enum fault fault;		/* 单独改变一个比较前提 */
	entelea_result_t expected;	/* 提交、交接或执行中复核的预期值 */
};

static const struct time_case cases[] = {
	{ 19, NORMAL, ENTELEA_OK },
	{ 20, NORMAL, ENTELEA_E_TIMEOUT },
	{ 21, NORMAL, ENTELEA_E_TIMEOUT },
	{ 12, READ_ERROR, ENTELEA_E_IO },
	{ 11, ROLLBACK, ENTELEA_E_STALE },
	{ 12, RESTART, ENTELEA_E_STALE },
	{ 13, RESTART, ENTELEA_E_STALE },
	{ 12, INVALIDATED, ENTELEA_E_STALE },
	{ 12, RATE_CHANGE, ENTELEA_E_STALE },
	{ 12, DURING_READ, ENTELEA_E_STALE },
	{ 12, WRONG_DOMAIN, ENTELEA_E_INVALID },
	{ 12, MISSING_MAP, ENTELEA_E_UNAVAILABLE },
};

/* 三个阶段注入相同故障，避免各组测试对同一种换代有不同解释。 */
static const struct entelea_timebase *inject_time(struct fixture *fixture,
						  struct time_case test_case)
{
	fixture->clock.now.ticks = test_case.ticks;
	fixture->clock.fail_read = test_case.fault == READ_ERROR;
	fixture->change_epoch = test_case.fault == DURING_READ;
	if (test_case.fault == RESTART)
		fixture->current.epoch++;
	if (test_case.fault == INVALIDATED)
		fixture->current.valid = false;
	if (test_case.fault == RATE_CHANGE)
		fixture->current.ticks_per_second++;
	if (test_case.fault == WRONG_DOMAIN)
		fixture->clock.now.clock_id++;
	return test_case.fault == MISSING_MAP ? NULL : &fixture->current;
}

/* 同一故障分别在首次提交和成功排队后注入。只有后者应留下可查结果。 */
static bool check_time(struct time_case test_case, bool queued)
{
	struct fixture fixture;
	struct entelea_host *host = &fixture.host;
	struct entelea_task_id task_id = sentinel;
	const entelea_instant_t deadline = { 7, 20 };
	const struct entelea_timebase *current = &fixture.current;
	struct entelea_timebase saved;
	entelea_result_t status, result;

	prepare(&fixture);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	saved = fixture.current;
	if (queued) {
		fixture.clock.now.ticks = 12;
		CHECK(entelea_host_submit(host, input_a, deadline,
					  &saved, current,
					  &task_id) == ENTELEA_OK);
		saved.epoch++;	/* 入队后的原时基已不能影响槽内副本。 */
	} else if (test_case.fault == ROLLBACK) {
		/* 即使上次提交已超时，新读数也不能退到启动样本和它之间。 */
		fixture.clock.now.ticks = 21;
		CHECK(submit(&fixture, input_a, 20,
			     &task_id) == ENTELEA_E_TIMEOUT);
	}

	current = inject_time(&fixture, test_case);
	if (queued)
		status = entelea_host_step(host, current);
	else
		status = entelea_host_submit(host, input_a, deadline,
					     &saved, current,
					     &task_id);
	CHECK(status == test_case.expected);

	if (test_case.expected == ENTELEA_OK) {
		if (!queued)
			CHECK(step(&fixture) == ENTELEA_OK);
		CHECK(fixture.executor.attempts == 1 &&
		      compute(&fixture.executor));
		release(&fixture.executor);
		CHECK(step(&fixture) == ENTELEA_OK);
		CHECK(observe(&fixture, task_id,
			      entelea_host_abandon) == ENTELEA_OK);
		CHECK(fixture.reclaims == 1 &&
		      fixture.executor.executions == 1);
	} else if (queued) {
		/* 即使时钟故障已消失，也不能把这项任务重新交出。 */
		fixture.clock.fail_read = false;
		fixture.change_epoch = false;
		CHECK(step(&fixture) == ENTELEA_OK && busy(&fixture));
		CHECK(entelea_host_ack(host, task_id) == ENTELEA_E_STATE);
		CHECK(entelea_host_query(host, task_id, no_space, &result) ==
		      ENTELEA_OK);
		CHECK(result == test_case.expected);
		CHECK(observe(&fixture, task_id,
			      entelea_host_ack) == ENTELEA_OK);
		CHECK(fixture.reclaims == 1 && !fixture.executor.attempts);
		CHECK(!fixture.executor.executions && !fixture.executor.polls);
	} else {
		CHECK(same_id(task_id, sentinel) && !host->sequence);
		CHECK(host->slot.state == ENTELEA_TASK_SLOT_EMPTY);
		CHECK(!host->slot.input[0] && !host->slot.input[1]);
		CHECK(!fixture.executor.attempts && !fixture.reclaims);
	}

	CHECK(entelea_host_close(host) == ENTELEA_OK);
	return true;
}

static bool check_close(bool cancel_after_close)
{
	struct fixture fixture;
	struct entelea_host *host = &fixture.host;
	struct entelea_task_id task_id, other = sentinel;
	entelea_result_t result;

	prepare(&fixture);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	CHECK(submit(&fixture, input_b, 30, &other) == ENTELEA_E_STATE);
	if (cancel_after_close)
		CHECK(entelea_host_cancel(host, task_id) == ENTELEA_OK);
	CHECK(same_id(other, sentinel) && step(&fixture) == ENTELEA_E_NOT_SENT);
	CHECK(!fixture.executor.attempts && fixture.reads == 2 &&
	      !fixture.executor.stops);
	CHECK(entelea_host_query(host, task_id, no_space,
				 &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_E_NOT_SENT);
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_OK && fixture.reclaims == 1);

	/* 关闭请求停止，仍能取到执行端的错误，不能用停止应答冒充释放。 */
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_OK);
	CHECK(step(&fixture) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	CHECK(fixture.executor.stops == 1 && fixture.executor.input.data);
	fixture.executor.report.result = ENTELEA_E_IO;
	CHECK(step(&fixture) == ENTELEA_OK);
	CHECK(entelea_host_query(host, task_id, no_space,
				 &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_E_IO);
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	release(&fixture.executor);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reclaims == 2);
	CHECK(fixture.executor.stops == 1 && fixture.executor.received == 1);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	return true;
}

static bool check_arguments(void)
{
	struct fixture fixture;
	struct entelea_host *host = &fixture.host;
	struct entelea_task_id task_id = sentinel;
	struct entelea_task_id zero = { 0 };
	struct entelea_task_input input = { NULL, 2 };
	struct entelea_task_output out = { NULL, 1 };
	entelea_instant_t deadline = { 0, 7 };
	struct entelea_timebase saved;
	entelea_result_t result = ENTELEA_E_RANGE;

	prepare(&fixture);
	CHECK(entelea_host_submit(NULL, input_a, deadline, NULL,
				  NULL, &task_id) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_host_step(NULL, NULL) == ENTELEA_E_INVALID);
	CHECK(step(&fixture) == ENTELEA_E_STATE);
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_E_STATE);
	CHECK(entelea_host_ack(NULL, task_id) == ENTELEA_E_INVALID);
	CHECK(entelea_host_abandon(host, zero) == ENTELEA_E_INVALID);
	CHECK(entelea_host_query(host, task_id, out,
				 &result) == ENTELEA_E_INVALID);
	CHECK(entelea_host_query(host, task_id, no_space, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(result == ENTELEA_E_RANGE);

	/* 宿主可以只验证启动，但缺少任一任务回调时不能借出输入。 */
	fixture.config.tasks.handoff = NULL;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_E_UNAVAILABLE);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	fixture.config.tasks.handoff = handoff;
	fixture.config.tasks.poll = NULL;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_E_UNAVAILABLE);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	fixture.config.tasks.poll = poll;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	fixture.config.tasks = (struct entelea_task_ops){ 0 };

	CHECK(submit(&fixture, input_a, 20, NULL) == ENTELEA_E_INVALID);
	CHECK(submit(&fixture, input, 20, &task_id) == ENTELEA_E_INVALID);
	input.data = bytes_a;
	input.size = 1;
	CHECK(submit(&fixture, input, 20, &task_id) == ENTELEA_E_RANGE);
	input.size = SIZE_MAX;
	CHECK(submit(&fixture, input, 20, &task_id) == ENTELEA_E_RANGE);
	CHECK(entelea_host_submit(host, input_a, deadline, NULL,
				  NULL, &task_id) ==
	      ENTELEA_E_INVALID);
	deadline = (entelea_instant_t){ 7, 20 };
	CHECK(entelea_host_submit(host, input_a, deadline, NULL,
				  &fixture.current, &task_id) ==
	      ENTELEA_E_UNAVAILABLE);
	saved = fixture.current;
	saved.epoch++;
	CHECK(entelea_host_submit(host, input_a, deadline, &saved,
				  &fixture.current, &task_id) ==
	      ENTELEA_E_STALE);
	CHECK(same_id(task_id, sentinel) && !host->sequence &&
	      fixture.reads == 4);

	/* 显式无期限不依赖映射。最后一个序号可以分配，不能回绕。 */
	fixture.clock.fail_read = true;
	deadline = (entelea_instant_t){ 0 };
	host->sequence = UINT64_MAX - 1;
	CHECK(entelea_host_submit(host, input_a, deadline, NULL,
				  NULL, &task_id) ==
	      ENTELEA_OK);
	CHECK(task_id.sequence == UINT64_MAX && task_id.generation == 3);
	CHECK(entelea_host_query(host, zero, no_space, &result) ==
	      ENTELEA_E_INVALID);
	zero.generation = 3;
	CHECK(entelea_host_ack(host, zero) == ENTELEA_E_INVALID);
	CHECK(observe(&fixture, task_id, entelea_host_abandon) == ENTELEA_OK);
	fixture.executor.handoff_status = ENTELEA_E_NOT_SENT;
	CHECK(step(&fixture) == ENTELEA_E_NOT_SENT && fixture.reclaims == 1);
	CHECK(fixture.executor.attempts == 1 && !fixture.executor.input.data);
	CHECK(counts(&fixture, 0, 0) && !fixture.record.handoffs);
	CHECK(take(&fixture, task_id, ENTELEA_HOST_QUEUED, 0, ENTELEA_PENDING));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_RECLAIMED, 0,
		   ENTELEA_E_NOT_SENT));
	CHECK(!fixture.record.count);
	task_id = sentinel;
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_E_RANGE);
	CHECK(same_id(task_id, sentinel) && fixture.reads == 4);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	return true;
}

/* 从提交到一次实际交接。即使接手应答丢失，也必须沿原标识推进。 */
static bool start_tracking(struct fixture *fixture,
			   struct entelea_task_id *task_id,
			   entelea_result_t handoff_status)
{
	prepare(fixture);
	CHECK(entelea_host_start(&fixture->host,
				 &fixture->config) == ENTELEA_OK);
	CHECK(submit(fixture, input_a, 20, task_id) == ENTELEA_OK);
	fixture->clock.now.ticks = 12;
	fixture->executor.handoff_status = handoff_status;
	CHECK(step(fixture) == handoff_status);
	CHECK(fixture->executor.attempts == 1 && fixture->reads == 3);
	CHECK(same_id(fixture->executor.id, *task_id) &&
	      fixture->executor.input.data);
	return true;
}

/* 接口成功不保证任务成功。失败和待定均不得泄露迟到的结果字节。 */
static bool query_a(struct fixture *fixture, struct entelea_task_id task_id,
		    entelea_result_t expected)
{
	uint8_t byte = 0xa5;
	struct entelea_task_output out = { &byte, 1 };
	entelea_result_t result = INT32_MAX;

	CHECK(entelea_host_query(&fixture->host, task_id, out,
				 &result) == ENTELEA_OK);
	CHECK(result == expected);
	CHECK(byte == (expected == ENTELEA_OK ? 9 : 0xa5));
	return true;
}

/* 执行端已算出 09，但没有可证明它按时完成的时间戳。 */
static bool check_running_time(struct time_case test_case)
{
	struct fixture fixture;
	struct entelea_task_id task_id;
	struct executor *executor = &fixture.executor;
	const struct entelea_timebase *current;
	unsigned int reads;

	/* 交接应答丢失后时基换代，仍须向可能已接手的执行端请求停止。 */
	CHECK(start_tracking(&fixture, &task_id, test_case.fault == RESTART ?
			     ENTELEA_E_IO : ENTELEA_OK));
	CHECK(compute(executor));
	current = inject_time(&fixture, test_case);
	CHECK(entelea_host_step(&fixture.host, current) == test_case.expected);
	CHECK(executor->polls == 1 &&
	      executor->stops == (test_case.expected != ENTELEA_OK));
	CHECK(fixture.host.task.executor_result == ENTELEA_OK);
	CHECK(fixture.host.task.executor_value == 9);
	CHECK(fixture.host.clock.sample.ticks ==
	      (test_case.fault == NORMAL ? test_case.ticks : 12));
	CHECK(query_a(&fixture, task_id, test_case.expected) && busy(&fixture));

	/* 即使成功后时钟坏了，取消和清理都不能改变已交付的结论。 */
	reads = fixture.reads;
	fixture.clock.fail_read = true;
	CHECK(entelea_host_cancel(&fixture.host, task_id) == ENTELEA_OK);
	CHECK(query_a(&fixture, task_id, test_case.expected));
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reads == reads);
	CHECK(executor->attempts == 1 &&
	      executor->stops == (test_case.expected != ENTELEA_OK));
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);
	CHECK(trace_a(&fixture, task_id, executor->handoff_status,
		      test_case.fault == NORMAL ? test_case.ticks : 0,
		      test_case.expected));
	CHECK(fixture.reclaims == 1 &&
	      entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 19 开始查询，20 才拿到带释放证明的首次终态。不能按 19 交付。 */
static bool check_crossing(void)
{
	struct fixture fixture;
	struct entelea_task_id task_id;

	CHECK(start_tracking(&fixture, &task_id, ENTELEA_OK));
	CHECK(compute(&fixture.executor));
	release(&fixture.executor);
	fixture.clock.now.ticks = 19;
	fixture.executor.during_poll = &fixture.clock;
	fixture.executor.poll_ticks = 20;
	CHECK(step(&fixture) == ENTELEA_E_TIMEOUT && fixture.reads == 5);
	CHECK(fixture.host.clock.sample.ticks == 20 && !fixture.executor.stops);
	CHECK(query_a(&fixture, task_id, ENTELEA_E_TIMEOUT) && busy(&fixture));
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);
	CHECK(trace_a(&fixture, task_id, ENTELEA_OK, 20, ENTELEA_E_TIMEOUT));
	CHECK(fixture.reclaims == 1 &&
	      entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 无期限任务从提交到清理都不能把缺失映射或故障读数当成超时。 */
static bool check_no_deadline(void)
{
	struct fixture fixture;
	struct entelea_task_id task_id;
	entelea_instant_t none = { 0 };

	prepare(&fixture);
	CHECK(entelea_host_start(&fixture.host, &fixture.config) == ENTELEA_OK);
	fixture.clock.fail_read = true;
	CHECK(entelea_host_submit(&fixture.host, input_a, none,
				  NULL, NULL, &task_id) ==
	      ENTELEA_OK);
	CHECK(entelea_host_step(&fixture.host, NULL) == ENTELEA_OK);
	CHECK(entelea_host_step(&fixture.host, NULL) == ENTELEA_OK);
	CHECK(query_a(&fixture, task_id, ENTELEA_PENDING) &&
	      compute(&fixture.executor));
	release(&fixture.executor);
	CHECK(entelea_host_step(&fixture.host, NULL) == ENTELEA_OK);
	CHECK(query_a(&fixture, task_id, ENTELEA_OK) && fixture.reads == 1);
	CHECK(!fixture.executor.stops && fixture.executor.attempts == 1);
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);
	CHECK(take(&fixture, task_id, ENTELEA_HOST_QUEUED, 0, ENTELEA_PENDING));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_HANDOFF, 0, ENTELEA_OK));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_EXECUTED, 0, ENTELEA_OK));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_RECLAIMED, 0, ENTELEA_OK));
	CHECK(!fixture.record.count && counts(&fixture, 0, 0));
	CHECK(fixture.reclaims == 1 &&
	      entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 先收到迟到的成功，随后注入矛盾终态。伪造的释放位不能单独生效。 */
static bool late_success(struct fixture *fixture)
{
	struct executor *executor = &fixture->executor;

	CHECK(compute(executor) && step(fixture) == ENTELEA_OK);
	CHECK(fixture->host.task.executor_result == ENTELEA_OK);
	CHECK(fixture->host.task.executor_value == 9 &&
	      !fixture->host.slot.output[0]);
	executor->report.released = true;
	executor->report.value = 8;
	CHECK(step(fixture) == ENTELEA_E_CONFLICT && busy(fixture));
	executor->report.result = ENTELEA_E_CANCELLED;
	CHECK(step(fixture) == ENTELEA_E_CONFLICT && busy(fixture));
	executor->report.released = false;
	executor->report.result = ENTELEA_PENDING;
	CHECK(step(fixture) == ENTELEA_E_CONFLICT && busy(fixture));
	executor->report.result = ENTELEA_OK;
	executor->report.value = 9;
	CHECK(!fixture->reclaims && executor->input.data &&
	      executor->input.data[1] == 9);
	return true;
}

/* 交换两项回收条件的顺序，并分别用确认和放弃满足调用方条件。 */
static bool check_timeout(bool release_first, bool abandon)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_task_id first;

	CHECK(start_tracking(&fixture, &first, ENTELEA_OK));
	fixture.clock.now.ticks = 19;
	CHECK(step(&fixture) == ENTELEA_OK && !executor->stops);
	CHECK(query_a(&fixture, first, ENTELEA_PENDING));
	fixture.clock.now.ticks = 20;
	CHECK(step(&fixture) == ENTELEA_E_TIMEOUT && executor->stops == 1);
	CHECK(executor->stop_received && executor->input.data &&
	      !fixture.reclaims);
	CHECK(fixture.host.task.executor_result == ENTELEA_PENDING);
	fixture.clock.now.ticks = 21;
	CHECK(entelea_host_cancel(&fixture.host, first) == ENTELEA_OK);
	CHECK(entelea_host_ack(&fixture.host, first) == ENTELEA_E_STATE);
	if (release_first) {
		CHECK(late_success(&fixture));
		release(executor);
		CHECK(step(&fixture) == ENTELEA_OK && busy(&fixture));
		CHECK(!fixture.reclaims &&
		      query_a(&fixture, first, ENTELEA_E_TIMEOUT));
	}
	if (abandon) {
		CHECK(observe(&fixture, first,
			      entelea_host_abandon) == ENTELEA_OK);
	} else {
		CHECK(query_a(&fixture, first, ENTELEA_E_TIMEOUT));
		CHECK(observe(&fixture, first, entelea_host_ack) == ENTELEA_OK);
	}
	if (!release_first) {
		CHECK(busy(&fixture) && late_success(&fixture));
		release(executor);
		CHECK(step(&fixture) == ENTELEA_OK);
	}
	CHECK(fixture.reclaims == 1 && executor->stops == 1 &&
	      executor->attempts == 1);
	/* 19 时仍待处理，查询前后各读一次。20 时首次核时即到期。 */
	CHECK(fixture.reads == 6 && executor->executions == 1);
	CHECK(trace_a(&fixture, first, ENTELEA_OK, 0, ENTELEA_E_TIMEOUT));
	CHECK(entelea_host_cancel(&fixture.host, first) == ENTELEA_E_STALE);

	/* 复用时分别制造同代不同序号、跨代同序号的迟到报告。 */
	if (release_first) {
		CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
		CHECK(entelea_host_start(&fixture.host,
					 &fixture.config) == ENTELEA_OK);
	}
	return run_b(&fixture, first, release_first);
}

/* 缺停止能力时在入队前拒绝。非法和过期的取消不能碰任务或时钟。 */
static bool check_queued_cancel(void)
{
	struct fixture fixture;
	struct entelea_host *host = &fixture.host;
	struct entelea_task_id task_id = sentinel;
	struct entelea_task_id zero = { 0, 1 };

	prepare(&fixture);
	fixture.config.tasks.stop = NULL;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_E_UNAVAILABLE);
	CHECK(same_id(task_id, sentinel) && fixture.reads == 1 &&
	      !host->sequence);
	CHECK(host->slot.state == ENTELEA_TASK_SLOT_EMPTY);
	CHECK(entelea_host_close(host) == ENTELEA_OK);

	fixture.config.tasks.stop = stop;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	fixture.config.tasks.stop = NULL;	/* 启动时已复制回调。 */
	CHECK(submit(&fixture, input_a, 20, &task_id) == ENTELEA_OK);
	CHECK(entelea_host_cancel(NULL, task_id) == ENTELEA_E_INVALID);
	CHECK(entelea_host_cancel(host, zero) == ENTELEA_E_INVALID);
	zero = (struct entelea_task_id){ task_id.generation, 0 };
	CHECK(entelea_host_cancel(host, zero) == ENTELEA_E_INVALID);
	CHECK(entelea_host_cancel(host, sentinel) == ENTELEA_E_STALE);
	CHECK(query_a(&fixture, task_id, ENTELEA_PENDING));

	fixture.clock.fail_read = true;
	CHECK(entelea_host_cancel(host, task_id) == ENTELEA_OK &&
	      busy(&fixture));
	CHECK(entelea_host_cancel(host, task_id) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reads == 3);
	CHECK(query_a(&fixture, task_id, ENTELEA_E_CANCELLED));
	CHECK(observe(&fixture, task_id, entelea_host_abandon) == ENTELEA_OK);
	CHECK(fixture.reclaims == 1 && !fixture.executor.attempts &&
	      !fixture.executor.stops);
	CHECK(!fixture.executor.executions && !fixture.executor.polls);
	CHECK(counts(&fixture, 0, 0));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_QUEUED, 10,
		   ENTELEA_PENDING));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_RECLAIMED, 0,
		   ENTELEA_E_CANCELLED));
	CHECK(!fixture.record.count);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	return true;
}

/* 交接和停止的应答均丢失。重试同一停止，不得把输入重新交出。 */
static bool check_cancel_retry(void)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_task_id task_id;

	CHECK(start_tracking(&fixture, &task_id, ENTELEA_E_IO));
	fixture.config.tasks.stop = NULL;
	fixture.clock.now.ticks = 20;
	executor->stop_status = ENTELEA_E_IO;
	CHECK(entelea_host_cancel(&fixture.host, task_id) == ENTELEA_E_IO);
	CHECK(query_a(&fixture, task_id, ENTELEA_E_CANCELLED) &&
	      busy(&fixture));
	CHECK(executor->stops == 1 && executor->received == 1 &&
	      !executor->polls);
	executor->stop_status = ENTELEA_PENDING;
	CHECK(step(&fixture) == ENTELEA_E_STATE && executor->polls == 1);
	executor->stop_status = INT32_MAX;
	CHECK(step(&fixture) == ENTELEA_E_STATE && executor->polls == 2);
	executor->stop_status = ENTELEA_OK;
	CHECK(step(&fixture) == ENTELEA_OK && executor->polls == 3 &&
	      executor->stops == 4);
	CHECK(entelea_host_cancel(&fixture.host, task_id) == ENTELEA_OK);
	CHECK(observe(&fixture, task_id, entelea_host_abandon) == ENTELEA_OK);
	CHECK(observe(&fixture, task_id, entelea_host_abandon) == ENTELEA_OK);
	CHECK(busy(&fixture) && !fixture.reclaims && late_success(&fixture));
	CHECK(fixture.host.task.result == ENTELEA_E_CANCELLED);
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reclaims == 1);
	CHECK(executor->attempts == 1 && executor->stops == 4 &&
	      executor->received == 1);
	CHECK(trace_a(&fixture, task_id, ENTELEA_E_IO, 0, ENTELEA_E_CANCELLED));
	CHECK(fixture.reads == 3 &&
	      entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 停止错误不能挡住查询，查询错误也不能撤销同一步已确定的超时。 */
static bool check_stop_errors(bool poll_fails)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_task_id task_id;
	entelea_result_t expected = poll_fails ? ENTELEA_E_IO :
						ENTELEA_E_NOT_SENT;

	CHECK(start_tracking(&fixture, &task_id, ENTELEA_OK));
	fixture.clock.now.ticks = 20;
	executor->stop_status = ENTELEA_E_NOT_SENT;
	if (poll_fails) {
		executor->poll_status = ENTELEA_E_IO;
		executor->report.result = ENTELEA_OK;
		executor->report.released = true;
	}
	CHECK(step(&fixture) == expected && executor->polls == 1 &&
	      executor->stops == 1);
	CHECK(query_a(&fixture, task_id, ENTELEA_E_TIMEOUT) && busy(&fixture));
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);
	CHECK(!executor->received && !fixture.reclaims && executor->input.data);

	/* 即使停止从未送达，可信的原任务终态与释放仍可分两步到达。 */
	executor->poll_status = ENTELEA_OK;
	executor->report.id.sequence++;
	executor->report.result = ENTELEA_E_IO;
	CHECK(step(&fixture) == ENTELEA_E_STALE && busy(&fixture));
	executor->report.id = task_id;
	executor->report.released = false;
	CHECK(step(&fixture) == ENTELEA_E_NOT_SENT && busy(&fixture));
	CHECK(fixture.host.task.executor_result == ENTELEA_E_IO);
	CHECK(fixture.host.task.result == ENTELEA_E_TIMEOUT &&
	      executor->stops == 3);
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reclaims == 1);
	CHECK(executor->polls == 4 && executor->stops == 3 &&
	      executor->attempts == 1);
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 放弃后仍复核期限。18 高于交接时的 12，却低于上次推进时的 19。 */
static bool check_abandoned_rollback(void)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_task_id task_id;

	CHECK(start_tracking(&fixture, &task_id, ENTELEA_OK));
	CHECK(observe(&fixture, task_id, entelea_host_abandon) == ENTELEA_OK);
	fixture.clock.now.ticks = 19;
	CHECK(step(&fixture) == ENTELEA_OK && !executor->stops);
	CHECK(fixture.host.clock.sample.ticks == 19 && busy(&fixture));

	/* 同一步收到释放证明，即使停止应答丢了，槽也应恰好回收一次。 */
	fixture.clock.now.ticks = 18;
	executor->stop_status = ENTELEA_E_IO;
	executor->report.result = ENTELEA_E_CANCELLED;
	release(executor);
	CHECK(step(&fixture) == ENTELEA_E_IO && fixture.reclaims == 1);
	CHECK(fixture.host.clock.sample.ticks == 19 && executor->received == 1);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reclaims == 1);
	CHECK(executor->attempts == 1 && executor->stops == 1 &&
	      executor->polls == 2);
	CHECK(!executor->executions &&
	      fixture.host.slot.state == ENTELEA_TASK_SLOT_EMPTY);
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 关闭仍需推进。显式取消先到、后到，或只靠期限结束等待，分别检查。 */
static bool check_closing(bool cancel_first, bool timeout)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_host *host = &fixture.host;
	struct entelea_task_id task_id, other = sentinel;

	CHECK(start_tracking(&fixture, &task_id, ENTELEA_E_IO));
	if (cancel_first) {
		CHECK(entelea_host_cancel(host, task_id) == ENTELEA_OK);
		CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	} else {
		executor->stop_status = ENTELEA_E_IO;
		CHECK(entelea_host_close(host) == ENTELEA_E_IO);
		CHECK(query_a(&fixture, task_id, ENTELEA_PENDING));
		executor->stop_status = ENTELEA_OK;
	}
	CHECK(host->state == ENTELEA_HOST_CLOSING && executor->stops == 1);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	CHECK(submit(&fixture, input_b, 30, &other) == ENTELEA_E_STATE);
	CHECK(same_id(other, sentinel) && fixture.record.bound &&
	      executor->attached);
	fixture.clock.now.ticks = 20;
	if (timeout) {
		CHECK(step(&fixture) == ENTELEA_E_TIMEOUT);
		CHECK(query_a(&fixture, task_id, ENTELEA_E_TIMEOUT));
		CHECK(observe(&fixture, task_id,
			      entelea_host_ack) == ENTELEA_OK);
	} else {
		CHECK(entelea_host_cancel(host, task_id) == ENTELEA_OK);
		CHECK(step(&fixture) == ENTELEA_OK && fixture.reads == 3);
		CHECK(query_a(&fixture, task_id, ENTELEA_E_CANCELLED));
		CHECK(observe(&fixture, task_id,
			      entelea_host_abandon) == ENTELEA_OK);
	}
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY && !fixture.reclaims);
	CHECK(executor->stops == (cancel_first ? 1U : 2U) &&
	      executor->received == 1);
	CHECK(fixture.record.bound && host->clock.source.read &&
	      executor->input.data);
	CHECK(compute(executor));
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reclaims == 1);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	CHECK(entelea_host_close(host) == ENTELEA_OK && !fixture.record.bound);
	CHECK(!executor->attached && !host->clock.source.read &&
	      executor->attempts == 1);
	CHECK(trace_a(&fixture, task_id, ENTELEA_E_IO, 0, timeout ?
		      ENTELEA_E_TIMEOUT : ENTELEA_E_CANCELLED));
	/* 丢失的是 A 的交接应答。重启后让 B 正常接手，保留 A 的旧号。 */
	executor->handoff_status = ENTELEA_OK;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(host->generation == 2 && !host->sequence);
	return run_b(&fixture, task_id, true);
}

/* 只有可信报告的首次增量可以增加执行次数。终态和释放分别核实。 */
static bool check_execution_reports(void)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_task_report *report = &executor->report;
	struct entelea_task_id task_id;

	CHECK(start_tracking(&fixture, &task_id, ENTELEA_OK));
	report->execution_known = false;
	CHECK(step(&fixture) == ENTELEA_OK &&
	      !fixture.host.task.execution_known);
	report->execution_count = 1;
	CHECK(step(&fixture) == ENTELEA_E_STATE);
	report->execution_count = 0;
	report->result = ENTELEA_E_IO;
	report->released = true;
	CHECK(step(&fixture) == ENTELEA_E_STATE && busy(&fixture));
	report->execution_known = true;
	report->result = ENTELEA_OK;
	CHECK(step(&fixture) == ENTELEA_E_STATE && busy(&fixture));
	report->execution_count = 2;
	CHECK(step(&fixture) == ENTELEA_E_CONFLICT && busy(&fixture));
	report->execution_count = UINT64_MAX;
	CHECK(step(&fixture) == ENTELEA_E_CONFLICT && busy(&fixture));
	CHECK(counts(&fixture, 0, 0) && fixture.record.count == 2);

	/* 已知零可以变为一次。查询调用失败不能提前采信已经写入的报告。 */
	report->result = ENTELEA_PENDING;
	report->released = false;
	report->execution_count = 0;
	CHECK(step(&fixture) == ENTELEA_OK &&
	      fixture.host.task.execution_known);
	report->execution_known = false;
	CHECK(step(&fixture) == ENTELEA_E_CONFLICT);
	CHECK(begin_compute(executor));
	executor->poll_status = ENTELEA_E_IO;
	CHECK(step(&fixture) == ENTELEA_E_IO && !fixture.record.executions);
	executor->poll_status = ENTELEA_OK;
	CHECK(step(&fixture) == ENTELEA_OK && step(&fixture) == ENTELEA_OK);
	CHECK(query_a(&fixture, task_id, ENTELEA_PENDING));
	CHECK(counts(&fixture, 0, 0) && fixture.record.executions == 1);
	CHECK(fixture.record.count == 3 && !fixture.reclaims);

	/* 同一次计算最终失败。次数回退与声称未交出都不能释放原输入。 */
	report->released = true;
	report->result = ENTELEA_E_IO;
	report->execution_count = 0;
	CHECK(step(&fixture) == ENTELEA_E_CONFLICT && busy(&fixture));
	report->execution_count = 1;
	report->result = ENTELEA_E_NOT_SENT;
	CHECK(step(&fixture) == ENTELEA_E_STATE && busy(&fixture));
	report->result = ENTELEA_E_IO;
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK &&
	      query_a(&fixture, task_id, ENTELEA_E_IO));
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);
	CHECK(counts(&fixture, 0, 0) && fixture.record.count == 4);
	CHECK(take(&fixture, task_id, ENTELEA_HOST_QUEUED, 10,
		   ENTELEA_PENDING));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_HANDOFF, 12, ENTELEA_OK));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_EXECUTED, 12,
		   ENTELEA_PENDING));
	CHECK(take(&fixture, task_id, ENTELEA_HOST_RECLAIMED, 0, ENTELEA_E_IO));
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 执行端先报执行前失败，随后不能把同一终态的次数从零改为一。 */
static bool check_final_count(entelea_result_t failure)
{
	struct fixture fixture;
	struct entelea_task_id task_id;

	/* 应答丢失时已记录交接。后续报告零执行不抹去原交接。 */
	CHECK(start_tracking(&fixture, &task_id, ENTELEA_E_IO));
	fixture.executor.report.result = failure;
	CHECK(step(&fixture) == ENTELEA_OK &&
	      query_a(&fixture, task_id, failure));
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);
	fixture.executor.report.execution_count = 1;
	fixture.executor.report.released = true;
	CHECK(step(&fixture) == ENTELEA_E_CONFLICT && busy(&fixture));
	CHECK(!fixture.record.executions && !fixture.record.reclaims);
	fixture.executor.report.execution_count = 0;
	release(&fixture.executor);
	CHECK(step(&fixture) == ENTELEA_OK && counts(&fixture, 0, 0));
	CHECK(fixture.reclaims == 1 && fixture.record.count == 3);
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

enum poll_fault {
	STILL_PENDING,
	POLL_ERROR,
	OLD_REPORT,
	INVALID_REPORT,
	CLOCK_ERROR,
	STOP_ERROR,
	RETRY_STOP,
};

struct crossing_case {
	enum poll_fault fault;		/* 让一次查询跨期，或破坏核时条件 */
	uint64_t ticks;			/* 查询后读到的刻度 */
	entelea_result_t status;	/* 推进调用返回值 */
	entelea_result_t conclusion;	/* 由 query 另行读取的任务结论 */
};

static const struct crossing_case crossings[] = {
	{ STILL_PENDING, 20, ENTELEA_E_TIMEOUT, ENTELEA_E_TIMEOUT },
	{ STILL_PENDING, 21, ENTELEA_E_TIMEOUT, ENTELEA_E_TIMEOUT },
	{ POLL_ERROR, 20, ENTELEA_E_IO, ENTELEA_E_TIMEOUT },
	{ OLD_REPORT, 20, ENTELEA_E_STALE, ENTELEA_E_TIMEOUT },
	{ INVALID_REPORT, 21, ENTELEA_E_STATE, ENTELEA_E_TIMEOUT },
	{ CLOCK_ERROR, 19, ENTELEA_E_IO, ENTELEA_E_IO },
	{ STOP_ERROR, 20, ENTELEA_E_BUSY, ENTELEA_E_TIMEOUT },
	{ RETRY_STOP, 20, ENTELEA_E_BUSY, ENTELEA_E_TIMEOUT },
};

/* 查询没有带回可信终态时，不能等下一次推进才发现已过期。 */
static bool check_unsettled_crossing(struct crossing_case test_case)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_task_id task_id;
	unsigned int prior_stops = 0;

	CHECK(start_tracking(&fixture, &task_id, ENTELEA_OK));
	fixture.clock.now.ticks = 19;
	executor->during_poll = &fixture.clock;
	executor->poll_ticks = test_case.ticks;
	executor->fail_after_poll = test_case.fault == CLOCK_ERROR;
	if (test_case.fault == POLL_ERROR || test_case.fault == OLD_REPORT ||
	    test_case.fault == INVALID_REPORT) {
		/* 注入伪成功和释放，确保错误报告不会阻止停止或污染统计。 */
		executor->report.result = ENTELEA_OK;
		executor->report.execution_count = 1;
		executor->report.released = true;
		if (test_case.fault == POLL_ERROR) {
			executor->poll_status = ENTELEA_E_IO;
			executor->stop_status = ENTELEA_E_BUSY;
		} else if (test_case.fault == OLD_REPORT) {
			executor->report.id.generation++;
		} else {
			executor->report.execution_known = false;
		}
	}
	if (test_case.fault == STOP_ERROR || test_case.fault == RETRY_STOP)
		executor->stop_status = ENTELEA_E_BUSY;
	if (test_case.fault == RETRY_STOP) {
		/* 关闭停止失败，查询前已重试。查询后到期不能再发一次。 */
		CHECK(entelea_host_close(&fixture.host) == ENTELEA_E_BUSY);
		CHECK(executor->stops == 1);
		prior_stops = 1;
	}
	CHECK(step(&fixture) == test_case.status &&
	      executor->stops == prior_stops + 1);
	CHECK(fixture.reads == 5 && executor->polls == 1 && !fixture.reclaims);
	CHECK(query_a(&fixture, task_id, test_case.conclusion) &&
	      counts(&fixture, 0, 0));
	CHECK(fixture.host.task.executor_result == ENTELEA_PENDING);
	CHECK(fixture.record.count == 2 && fixture.host.slot.input[1] == 9);
	CHECK(observe(&fixture, task_id, entelea_host_ack) == ENTELEA_OK);

	executor->during_poll = NULL;
	executor->poll_status = ENTELEA_OK;
	executor->stop_status = ENTELEA_OK;
	executor->report = (struct entelea_task_report){
		.id = task_id, .result = ENTELEA_E_CANCELLED,
		.execution_known = true,
	};
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && fixture.reads == 5);
	CHECK(executor->received == 1 && executor->attempts == 1 &&
	      fixture.reclaims == 1);
	CHECK(counts(&fixture, 0, 0) && !fixture.record.executions);
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	return true;
}

/* 用两项完整任务产生八条事件。之后不读队列，直到第三项清理完毕。 */
static bool check_full_queue(void)
{
	struct fixture fixture;
	struct executor *executor = &fixture.executor;
	struct entelea_host *host = &fixture.host;
	struct entelea_task_id ids[3];
	unsigned int i;

	prepare(&fixture);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	for (i = 0; i < 2; i++) {
		CHECK(submit(&fixture, input_a, 20, &ids[i]) == ENTELEA_OK);
		CHECK(step(&fixture) == ENTELEA_OK && compute(executor));
		release(executor);
		CHECK(step(&fixture) == ENTELEA_OK);
		CHECK(query_a(&fixture, ids[i], ENTELEA_OK));
		CHECK(observe(&fixture, ids[i],
			      entelea_host_ack) == ENTELEA_OK);
	}
	CHECK(fixture.record.count == 8 && counts(&fixture, 0, 0));
	CHECK(submit(&fixture, input_a, 20, &ids[2]) == ENTELEA_OK);
	CHECK(fixture.record.dropped == 1);
	fixture.clock.now.ticks = 12;
	executor->handoff_status = ENTELEA_E_IO;
	CHECK(step(&fixture) == ENTELEA_E_IO && counts(&fixture, 0, 2));
	fixture.clock.now.ticks = 20;
	executor->stop_status = ENTELEA_E_IO;
	CHECK(step(&fixture) == ENTELEA_E_IO && executor->stops == 1);
	CHECK(query_a(&fixture, ids[2], ENTELEA_E_TIMEOUT));
	CHECK(observe(&fixture, ids[2], entelea_host_ack) == ENTELEA_OK);
	CHECK(busy(&fixture) && fixture.reclaims == 2 && executor->input.data);
	executor->stop_status = ENTELEA_OK;
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	CHECK(executor->stops == 2 && executor->received == 1);
	CHECK(compute(executor) && step(&fixture) == ENTELEA_OK &&
	      counts(&fixture, 0, 3));
	CHECK(step(&fixture) == ENTELEA_OK && counts(&fixture, 0, 3));
	CHECK(fixture.reclaims == 2 && host->task.result == ENTELEA_E_TIMEOUT);
	release(executor);
	CHECK(step(&fixture) == ENTELEA_OK && counts(&fixture, 0, 4));
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	CHECK(!fixture.record.bound && !host->clock.source.read &&
	      !executor->attached);
	CHECK(fixture.reclaims == 3 && executor->attempts == 3 &&
	      executor->executions == 3);
	CHECK(fixture.record.count == 8 && fixture.record.dropped == 4);

	/* 最老的八条仍完整保留。已丢弃的四条不能覆盖旧记录。 */
	for (i = 0; i < 2; i++) {
		CHECK(take(&fixture, ids[i], ENTELEA_HOST_QUEUED, 10,
			   ENTELEA_PENDING));
		CHECK(take(&fixture, ids[i], ENTELEA_HOST_HANDOFF,
			   10, ENTELEA_OK));
		CHECK(take(&fixture, ids[i], ENTELEA_HOST_EXECUTED,
			   10, ENTELEA_OK));
		CHECK(take(&fixture, ids[i], ENTELEA_HOST_RECLAIMED,
			   0, ENTELEA_OK));
	}
	CHECK(!fixture.record.count && counts(&fixture, 0, 4));
	return true;
}

int main(void)
{
	size_t i;

	if (!check_arguments() || !check_invalid_state() ||
	    !run_pair(false, false) ||
	    !run_pair(true, false) || !run_pair(false, true) ||
	    !run_pair(true, true) || !check_abandon(true) ||
	    !check_abandon(false) || !check_reports() ||
	    !check_close(false) || !check_close(true))
		return 1;
	if (!check_execution_reports() || !check_final_count(ENTELEA_E_IO) ||
	    !check_final_count(ENTELEA_E_NOT_SENT) || !check_full_queue())
		return 1;
	for (i = 0; i < sizeof(crossings) / sizeof(crossings[0]); i++) {
		if (!check_unsettled_crossing(crossings[i])) {
			fprintf(stderr, "crossing case %zu\n", i);
			return 1;
		}
	}
	if (!check_crossing() || !check_no_deadline() ||
	    !check_timeout(false, false) || !check_timeout(false, true) ||
	    !check_timeout(true, false) || !check_timeout(true, true) ||
	    !check_queued_cancel() || !check_cancel_retry() ||
	    !check_stop_errors(false) || !check_stop_errors(true) ||
	    !check_abandoned_rollback() ||
	    !check_closing(true, false) || !check_closing(false, false) ||
	    !check_closing(false, true))
		return 1;
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		if (!check_time(cases[i], false) ||
		    !check_time(cases[i], true) ||
		    !check_running_time(cases[i])) {
			fprintf(stderr, "time case %zu\n", i);
			return 1;
		}
	}
	return 0;
}
