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
static const struct entelea_task_input a = { bytes_a, 2 };
static const struct entelea_task_input b = { bytes_b, 2 };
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
	unsigned int attempts;		/* 进入交接回调的次数 */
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

static bool same_id(struct entelea_task_id x, struct entelea_task_id y)
{
	return x.generation == y.generation && x.sequence == y.sequence;
}

static entelea_result_t attach(void *context)
{
	struct executor *e = context;

	if (e->attached)
		return ENTELEA_E_BUSY;
	e->attached = true;
	return ENTELEA_OK;
}

static entelea_result_t detach(void *context)
{
	struct executor *e = context;

	if (!e->attached || e->input.data)
		return ENTELEA_E_STATE;
	e->attached = false;
	return ENTELEA_OK;
}

static entelea_result_t handoff(void *context, struct entelea_task_id id,
			       struct entelea_task_input input)
{
	struct executor *e = context;

	e->attempts++;
	if (!e->attached || e->input.data || !input.data || input.size != 2)
		return ENTELEA_E_STATE;
	if (e->handoff_status == ENTELEA_E_NOT_SENT)
		return ENTELEA_E_NOT_SENT;

	/* 即使应答丢失，执行端仍保存输入引用，下一步才实际读取。 */
	e->id = id;
	e->input = input;
	e->report = (struct entelea_task_report){
		.id = id, .result = ENTELEA_PENDING,
	};
	return e->handoff_status;
}

static entelea_result_t poll(void *context, struct entelea_task_id id,
			    struct entelea_task_report *out)
{
	struct executor *e = context;

	e->polls++;
	if (!e->attached || !same_id(e->id, id))
		return ENTELEA_E_STATE;
	/* 先写报告再返回错误，验证宿主不会采信失败调用的输出。 */
	*out = e->report;
	return e->poll_status;
}

static bool compute(struct executor *e)
{
	const uint8_t *p = e->input.data;

	CHECK(p && e->report.result == ENTELEA_PENDING);
	e->executions++;
	e->report.value = p[0] > p[1] ? p[0] : p[1];
	e->report.result = ENTELEA_OK;
	return true;
}

static void release(struct executor *e)
{
	e->input = (struct entelea_task_input){ 0 };
	e->report.released = true;
}

static entelea_result_t read_clock(void *context, entelea_instant_t *out)
{
	struct fixture *f = context;

	f->reads++;
	if (f->change_epoch)
		f->current.epoch++;
	return entelea_test_clock_read(&f->clock, out);
}

static void prepare(struct fixture *f)
{
	*f = (struct fixture){
		.clock = { { 7, 10 }, 1, false },
		.current = { 7, 1000, 1, true },
		.source = { f, read_clock },
		.config = {
			.source = &f->source,
			.current = &f->current,
			.record = &f->record,
			.executor = { &f->executor, attach, detach },
			.tasks = { handoff, poll },
		},
	};
}

static entelea_result_t submit(struct fixture *f, struct entelea_task_input in,
			       uint64_t ticks, struct entelea_task_id *out)
{
	entelea_instant_t deadline = { 7, ticks };

	return entelea_host_submit(&f->host, in, deadline, &f->current,
				    &f->current, out);
}

/* 只由驱动观测槽的变化。重复确认、晚到的事件都不能增加回收次数。 */
static entelea_result_t observe(struct fixture *f, struct entelea_task_id id,
				entelea_result_t (*operation)(
					struct entelea_host *,
					struct entelea_task_id))
{
	enum entelea_task_slot_state before = f->host.slot.state;
	entelea_result_t result = operation(&f->host, id);

	if (before == ENTELEA_TASK_SLOT_OCCUPIED &&
	    f->host.slot.state == ENTELEA_TASK_SLOT_EMPTY)
		f->reclaims++;
	return result;
}

static entelea_result_t step(struct fixture *f)
{
	enum entelea_task_slot_state before = f->host.slot.state;
	entelea_result_t result = entelea_host_step(&f->host, &f->current);

	if (before == ENTELEA_TASK_SLOT_OCCUPIED &&
	    f->host.slot.state == ENTELEA_TASK_SLOT_EMPTY)
		f->reclaims++;
	return result;
}

static bool busy(struct fixture *f)
{
	struct entelea_task_id out = sentinel;
	unsigned int reads = f->reads;

	CHECK(submit(f, b, 30, &out) == ENTELEA_E_BUSY);
	CHECK(same_id(out, sentinel) && f->reads == reads);
	CHECK(f->host.slot.state == ENTELEA_TASK_SLOT_OCCUPIED);
	CHECK(f->host.slot.input[0] == 3 && f->host.slot.input[1] == 9);
	return true;
}

/* 在 B 占槽时注入 A 的结果和释放通知。分别覆盖同轮和重启。 */
static bool old_report(struct fixture *f, struct entelea_task_id old)
{
	struct entelea_task_report saved = f->executor.report;
	entelea_result_t result = ENTELEA_E_BUSY;

	f->executor.report = (struct entelea_task_report){
		.id = old, .result = ENTELEA_OK, .value = 9, .released = true,
	};
	CHECK(step(f) == ENTELEA_E_STALE);
	CHECK(entelea_host_ack(&f->host, old) == ENTELEA_E_STALE);
	CHECK(entelea_host_abandon(&f->host, old) == ENTELEA_E_STALE);
	CHECK(entelea_host_query(&f->host, old, no_space, &result) ==
	      ENTELEA_E_STALE);
	CHECK(result == ENTELEA_E_BUSY && f->reclaims == 1);
	CHECK(f->host.slot.state == ENTELEA_TASK_SLOT_OCCUPIED);
	CHECK(f->host.task.result == ENTELEA_PENDING);
	CHECK(f->host.slot.input[0] == 8 && f->host.slot.input[1] == 2);
	f->executor.report = saved;
	return true;
}

static bool run_pair(bool release_first, bool restart)
{
	struct fixture f;
	struct executor *e = &f.executor;
	struct entelea_host *host = &f.host;
	uint8_t original[] = { 3, 9 };
	struct entelea_task_input in = { original, 2 };
	struct entelea_task_id first, second;
	uint8_t bytes[] = { 0xa5, 0x5a };
	struct entelea_task_output out = { bytes, 2 };
	entelea_result_t result = ENTELEA_E_IO;

	prepare(&f);
	CHECK(entelea_host_start(host, &f.config) == ENTELEA_OK);
	CHECK(step(&f) == ENTELEA_OK && !e->attempts);
	CHECK(submit(&f, in, 20, &first) == ENTELEA_OK);
	CHECK(first.generation == 1 && first.sequence == 1);
	original[0] = original[1] = 0;
	CHECK(busy(&f) && !e->attempts);
	CHECK(entelea_host_query(host, first, out, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_PENDING && bytes[0] == 0xa5);
	CHECK(entelea_host_ack(host, first) == ENTELEA_E_STATE);

	f.clock.now.ticks = 12;
	CHECK(step(&f) == ENTELEA_OK && f.reads == 3);
	CHECK(e->input.data == host->slot.input && same_id(e->id, first));
	CHECK(busy(&f) && step(&f) == ENTELEA_OK);
	CHECK(e->attempts == 1 && !e->executions && e->polls == 1);
	CHECK(compute(e) && e->report.value == 9);
	if (release_first)
		release(e);
	CHECK(step(&f) == ENTELEA_OK && busy(&f));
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
	CHECK(bytes[0] == 9 && busy(&f));

	/* 模拟重复释放。首份已确认后，不需要再向执行端取证。 */
	if (release_first) {
		unsigned int polls = e->polls;

		release(e);
		CHECK(step(&f) == ENTELEA_OK && e->polls == polls);
		CHECK(!f.reclaims && busy(&f));
	}

	/* 第一次确认前已释放时可立即回收。反过来必须继续保留副本。 */
	CHECK(observe(&f, first, entelea_host_ack) == ENTELEA_OK);
	if (!release_first) {
		CHECK(observe(&f, first, entelea_host_ack) == ENTELEA_OK);
		CHECK(busy(&f) && !f.reclaims);
		CHECK(entelea_host_abandon(host, first) == ENTELEA_E_STATE);
		CHECK(entelea_host_query(host, first, out, &result) ==
		      ENTELEA_E_STATE);
		release(e);
		CHECK(step(&f) == ENTELEA_OK);
	}

	CHECK(step(&f) == ENTELEA_OK && f.reclaims == 1);
	CHECK(host->slot.state == ENTELEA_TASK_SLOT_EMPTY);
	CHECK(!host->slot.input[0] && !host->slot.input[1]);
	CHECK(!host->slot.output[0] && e->executions == 1);
	CHECK(entelea_host_ack(host, first) == ENTELEA_E_STALE);
	if (restart) {
		CHECK(entelea_host_close(host) == ENTELEA_OK);
		CHECK(entelea_host_start(host, &f.config) == ENTELEA_OK);
	}

	/* 满载时被拒的 B 必须重新显式提交。重启后首项可重用序号 1。 */
	CHECK(e->attempts == 1 && submit(&f, b, 30, &second) == ENTELEA_OK);
	CHECK(second.generation == (restart ? 2U : 1U));
	CHECK(second.sequence == (restart ? 1U : 2U));
	CHECK(step(&f) == ENTELEA_OK && old_report(&f, first));
	CHECK(compute(e) && e->report.value == 8);
	release(e);
	CHECK(step(&f) == ENTELEA_OK);
	CHECK(entelea_host_query(host, second, out, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_OK && bytes[0] == 8);
	CHECK(observe(&f, second, entelea_host_ack) == ENTELEA_OK);
	CHECK(e->attempts == 2 && e->executions == 2 && f.reclaims == 2);
	CHECK(entelea_host_close(host) == ENTELEA_OK && !e->attached);
	return true;
}

static bool check_abandon(bool before_handoff)
{
	struct fixture f;
	struct executor *e = &f.executor;
	struct entelea_task_id id;
	uint8_t original[] = { 3, 9 };
	struct entelea_task_input in = { original, 2 };
	entelea_result_t result = ENTELEA_E_BUSY;

	prepare(&f);
	CHECK(entelea_host_start(&f.host, &f.config) == ENTELEA_OK);
	CHECK(submit(&f, in, 20, &id) == ENTELEA_OK);
	if (before_handoff) {
		CHECK(observe(&f, id, entelea_host_abandon) == ENTELEA_OK);
		original[0] = original[1] = 0;
		CHECK(busy(&f));
	} else {
		/* 对方已接手，只有应答丢失。放弃后仍要核对原交接。 */
		e->handoff_status = ENTELEA_E_IO;
	}

	f.clock.now.ticks = 12;
	CHECK(step(&f) == e->handoff_status && busy(&f));
	CHECK(observe(&f, id, entelea_host_abandon) == ENTELEA_OK);
	CHECK(observe(&f, id, entelea_host_abandon) == ENTELEA_OK);
	CHECK(entelea_host_ack(&f.host, id) == ENTELEA_E_STATE);
	CHECK(step(&f) == ENTELEA_OK && step(&f) == ENTELEA_OK);
	CHECK(e->attempts == 1 && e->polls == 2 && !e->executions);
	CHECK(compute(e) && e->report.value == 9);
	CHECK(step(&f) == ENTELEA_OK && busy(&f));
	CHECK(entelea_host_query(&f.host, id, no_space, &result) ==
	      ENTELEA_E_STATE);
	CHECK(result == ENTELEA_E_BUSY && !f.reclaims);
	release(e);
	CHECK(step(&f) == ENTELEA_OK && step(&f) == ENTELEA_OK);
	CHECK(e->executions == 1 && e->attempts == 1 && f.reclaims == 1);
	CHECK(entelea_host_close(&f.host) == ENTELEA_OK);
	return true;
}

/* 宿主只接受与原终态一致的释放证据。先制造查询失败，再制造冲突。 */
static bool check_reports(void)
{
	struct fixture f;
	struct executor *e = &f.executor;
	struct entelea_task_id id;
	entelea_result_t result;
	uint8_t value = 9;
	struct entelea_task_output out = { &value, 1 };

	prepare(&f);
	CHECK(entelea_host_start(&f.host, &f.config) == ENTELEA_OK);
	CHECK(submit(&f, a, 20, &id) == ENTELEA_OK);
	e->handoff_status = ENTELEA_PENDING;
	CHECK(step(&f) == ENTELEA_E_STATE);
	e->report.id.sequence = 0;
	CHECK(step(&f) == ENTELEA_E_INVALID && busy(&f));
	e->report.id = id;
	e->report.released = true;
	CHECK(step(&f) == ENTELEA_E_STATE && busy(&f));
	e->report.result = INT32_MAX;
	CHECK(step(&f) == ENTELEA_E_STATE && busy(&f));

	e->poll_status = INT32_MIN;
	CHECK(step(&f) == ENTELEA_E_STATE && busy(&f));
	e->report.result = ENTELEA_OK;
	e->report.value = 0;
	e->poll_status = ENTELEA_E_IO;
	CHECK(step(&f) == ENTELEA_E_IO && busy(&f));
	CHECK(entelea_host_query(&f.host, id, out, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_PENDING && value == 9);
	e->poll_status = ENTELEA_OK;
	e->report.released = false;
	CHECK(step(&f) == ENTELEA_OK);

	e->report.released = true;
	e->report.value = 7;
	CHECK(step(&f) == ENTELEA_E_CONFLICT);
	e->report.result = ENTELEA_E_IO;
	CHECK(step(&f) == ENTELEA_E_CONFLICT);
	CHECK(entelea_host_query(&f.host, id, out, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_OK && !value);
	CHECK(observe(&f, id, entelea_host_ack) == ENTELEA_OK && busy(&f));
	e->report.result = ENTELEA_OK;
	e->report.value = 0;
	release(e);
	CHECK(step(&f) == ENTELEA_OK && f.reclaims == 1);
	CHECK(e->attempts == 1 && entelea_host_close(&f.host) == ENTELEA_OK);
	return true;
}

/* 注入未知内部状态，验证既不会覆盖旧输入，也不会把它交给执行端。 */
static bool check_invalid_state(void)
{
	struct fixture f;
	struct entelea_task_id id = sentinel;

	prepare(&f);
	CHECK(entelea_host_start(&f.host, &f.config) == ENTELEA_OK);
	f.host.slot.state = (enum entelea_task_slot_state)UINT8_MAX;
	CHECK(submit(&f, a, 20, &id) == ENTELEA_E_STATE);
	CHECK(same_id(id, sentinel) && step(&f) == ENTELEA_E_STATE);
	f.host.slot.state = ENTELEA_TASK_SLOT_EMPTY;
	CHECK(submit(&f, a, 20, &id) == ENTELEA_OK);
	f.host.task.phase = (enum entelea_task_phase)UINT8_MAX;
	CHECK(step(&f) == ENTELEA_E_STATE && busy(&f));
	CHECK(!f.executor.attempts && !f.executor.polls);

	/* 撤销注入后，放弃结果并让排队任务到期，检查仍能正常清理。 */
	f.host.task.phase = ENTELEA_TASK_QUEUED;
	CHECK(observe(&f, id, entelea_host_abandon) == ENTELEA_OK);
	f.clock.now.ticks = 20;
	CHECK(step(&f) == ENTELEA_E_TIMEOUT && f.reclaims == 1);
	CHECK(entelea_host_close(&f.host) == ENTELEA_OK);
	return true;
}

enum fault {
	NORMAL,
	READ_ERROR,
	ROLLBACK,
	RESTART,
	DURING_READ,
	WRONG_DOMAIN,
	MISSING_MAP,
};

struct time_case {
	uint64_t ticks;			/* 本次检查的读数，启动时为 10 */
	enum fault fault;		/* 单独改变一个比较前提 */
	entelea_result_t expected;	/* 提交或交接前的检查结果 */
};

static const struct time_case cases[] = {
	{ 19, NORMAL, ENTELEA_OK },
	{ 20, NORMAL, ENTELEA_E_TIMEOUT },
	{ 21, NORMAL, ENTELEA_E_TIMEOUT },
	{ 12, READ_ERROR, ENTELEA_E_IO },
	{ 11, ROLLBACK, ENTELEA_E_STALE },
	{ 12, RESTART, ENTELEA_E_STALE },
	{ 12, DURING_READ, ENTELEA_E_STALE },
	{ 12, WRONG_DOMAIN, ENTELEA_E_INVALID },
	{ 12, MISSING_MAP, ENTELEA_E_UNAVAILABLE },
};

/* 同一故障分别在首次提交和成功排队后注入。只有后者应留下可查结果。 */
static bool check_time(struct time_case c, bool queued)
{
	struct fixture f;
	struct entelea_host *host = &f.host;
	struct entelea_task_id id = sentinel;
	const entelea_instant_t deadline = { 7, 20 };
	const struct entelea_timebase *current = &f.current;
	struct entelea_timebase saved;
	entelea_result_t status, result;

	prepare(&f);
	CHECK(entelea_host_start(host, &f.config) == ENTELEA_OK);
	saved = f.current;
	if (queued) {
		f.clock.now.ticks = 12;
		CHECK(entelea_host_submit(host, a, deadline, &saved, current,
					  &id) == ENTELEA_OK);
		saved.epoch++;	/* 入队后的原时基已不能影响槽内副本。 */
	} else if (c.fault == ROLLBACK) {
		/* 即使上次提交已超时，新读数也不能退到启动样本和它之间。 */
		f.clock.now.ticks = 21;
		CHECK(submit(&f, a, 20, &id) == ENTELEA_E_TIMEOUT);
	}

	f.clock.now.ticks = c.ticks;
	f.clock.fail_read = c.fault == READ_ERROR;
	f.change_epoch = c.fault == DURING_READ;
	if (c.fault == RESTART)
		f.current.epoch++;
	if (c.fault == WRONG_DOMAIN)
		f.clock.now.clock_id++;
	if (c.fault == MISSING_MAP)
		current = NULL;
	if (queued)
		status = entelea_host_step(host, current);
	else
		status = entelea_host_submit(host, a, deadline, &saved, current,
					     &id);
	CHECK(status == c.expected);

	if (c.expected == ENTELEA_OK) {
		if (!queued)
			CHECK(step(&f) == ENTELEA_OK);
		CHECK(f.executor.attempts == 1 && compute(&f.executor));
		release(&f.executor);
		CHECK(step(&f) == ENTELEA_OK);
		CHECK(observe(&f, id, entelea_host_abandon) == ENTELEA_OK);
		CHECK(f.reclaims == 1 && f.executor.executions == 1);
	} else if (queued) {
		/* 即使时钟故障已消失，也不能把这项任务重新交出。 */
		f.clock.fail_read = false;
		f.change_epoch = false;
		CHECK(step(&f) == ENTELEA_OK && busy(&f));
		CHECK(entelea_host_ack(host, id) == ENTELEA_E_STATE);
		CHECK(entelea_host_query(host, id, no_space, &result) ==
		      ENTELEA_OK);
		CHECK(result == c.expected);
		CHECK(observe(&f, id, entelea_host_ack) == ENTELEA_OK);
		CHECK(f.reclaims == 1 && !f.executor.attempts);
		CHECK(!f.executor.executions && !f.executor.polls);
	} else {
		CHECK(same_id(id, sentinel) && !host->sequence);
		CHECK(host->slot.state == ENTELEA_TASK_SLOT_EMPTY);
		CHECK(!host->slot.input[0] && !host->slot.input[1]);
		CHECK(!f.executor.attempts && !f.reclaims);
	}

	CHECK(entelea_host_close(host) == ENTELEA_OK);
	return true;
}

static bool check_close(void)
{
	struct fixture f;
	struct entelea_host *host = &f.host;
	struct entelea_task_id id, other = sentinel;
	entelea_result_t result;

	prepare(&f);
	CHECK(entelea_host_start(host, &f.config) == ENTELEA_OK);
	CHECK(submit(&f, a, 20, &id) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	CHECK(submit(&f, b, 30, &other) == ENTELEA_E_STATE);
	CHECK(same_id(other, sentinel) && step(&f) == ENTELEA_E_NOT_SENT);
	CHECK(!f.executor.attempts && f.reads == 2);
	CHECK(entelea_host_query(host, id, no_space, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_E_NOT_SENT);
	CHECK(observe(&f, id, entelea_host_ack) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_OK && f.reclaims == 1);

	/* 交接已发生时只能继续查询，不能用关闭请求冒充已释放。 */
	CHECK(entelea_host_start(host, &f.config) == ENTELEA_OK);
	CHECK(submit(&f, a, 20, &id) == ENTELEA_OK);
	CHECK(step(&f) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	f.executor.report.result = ENTELEA_E_IO;
	CHECK(step(&f) == ENTELEA_OK);
	CHECK(entelea_host_query(host, id, no_space, &result) == ENTELEA_OK);
	CHECK(result == ENTELEA_E_IO);
	CHECK(observe(&f, id, entelea_host_ack) == ENTELEA_OK);
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	release(&f.executor);
	CHECK(step(&f) == ENTELEA_OK && f.reclaims == 2);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	return true;
}

static bool check_arguments(void)
{
	struct fixture f;
	struct entelea_host *host = &f.host;
	struct entelea_task_id id = sentinel;
	struct entelea_task_id zero = { 0 };
	struct entelea_task_input in = { NULL, 2 };
	struct entelea_task_output out = { NULL, 1 };
	entelea_instant_t deadline = { 0, 7 };
	struct entelea_timebase saved;
	entelea_result_t result = ENTELEA_E_RANGE;

	prepare(&f);
	CHECK(entelea_host_submit(NULL, a, deadline, NULL, NULL, &id) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_host_step(NULL, NULL) == ENTELEA_E_INVALID);
	CHECK(step(&f) == ENTELEA_E_STATE);
	CHECK(submit(&f, a, 20, &id) == ENTELEA_E_STATE);
	CHECK(entelea_host_ack(NULL, id) == ENTELEA_E_INVALID);
	CHECK(entelea_host_abandon(host, zero) == ENTELEA_E_INVALID);
	CHECK(entelea_host_query(host, id, out, &result) == ENTELEA_E_INVALID);
	CHECK(entelea_host_query(host, id, no_space, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(result == ENTELEA_E_RANGE);

	/* 宿主可以只验证启动，但缺少任一任务回调时不能借出输入。 */
	f.config.tasks.handoff = NULL;
	CHECK(entelea_host_start(host, &f.config) == ENTELEA_OK);
	CHECK(submit(&f, a, 20, &id) == ENTELEA_E_UNAVAILABLE);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	f.config.tasks.handoff = handoff;
	f.config.tasks.poll = NULL;
	CHECK(entelea_host_start(host, &f.config) == ENTELEA_OK);
	CHECK(submit(&f, a, 20, &id) == ENTELEA_E_UNAVAILABLE);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	f.config.tasks.poll = poll;
	CHECK(entelea_host_start(host, &f.config) == ENTELEA_OK);
	f.config.tasks = (struct entelea_task_ops){ 0 };

	CHECK(submit(&f, a, 20, NULL) == ENTELEA_E_INVALID);
	CHECK(submit(&f, in, 20, &id) == ENTELEA_E_INVALID);
	in.data = bytes_a;
	in.size = 1;
	CHECK(submit(&f, in, 20, &id) == ENTELEA_E_RANGE);
	in.size = SIZE_MAX;
	CHECK(submit(&f, in, 20, &id) == ENTELEA_E_RANGE);
	CHECK(entelea_host_submit(host, a, deadline, NULL, NULL, &id) ==
	      ENTELEA_E_INVALID);
	deadline = (entelea_instant_t){ 7, 20 };
	CHECK(entelea_host_submit(host, a, deadline, NULL, &f.current, &id) ==
	      ENTELEA_E_UNAVAILABLE);
	saved = f.current;
	saved.epoch++;
	CHECK(entelea_host_submit(host, a, deadline, &saved, &f.current, &id) ==
	      ENTELEA_E_STALE);
	CHECK(same_id(id, sentinel) && !host->sequence && f.reads == 4);

	/* 显式无期限不依赖映射。最后一个序号可以分配，不能回绕。 */
	f.clock.fail_read = true;
	deadline = (entelea_instant_t){ 0 };
	host->sequence = UINT64_MAX - 1;
	CHECK(entelea_host_submit(host, a, deadline, NULL, NULL, &id) ==
	      ENTELEA_OK);
	CHECK(id.sequence == UINT64_MAX && id.generation == 3);
	CHECK(entelea_host_query(host, zero, no_space, &result) ==
	      ENTELEA_E_INVALID);
	zero.generation = 3;
	CHECK(entelea_host_ack(host, zero) == ENTELEA_E_INVALID);
	CHECK(observe(&f, id, entelea_host_abandon) == ENTELEA_OK);
	f.executor.handoff_status = ENTELEA_E_NOT_SENT;
	CHECK(step(&f) == ENTELEA_E_NOT_SENT && f.reclaims == 1);
	CHECK(f.executor.attempts == 1 && !f.executor.input.data);
	id = sentinel;
	CHECK(submit(&f, a, 20, &id) == ENTELEA_E_RANGE);
	CHECK(same_id(id, sentinel) && f.reads == 4);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	return true;
}

int main(void)
{
	size_t i;

	if (!check_arguments() || !check_invalid_state() ||
	    !run_pair(false, false) ||
	    !run_pair(true, false) || !run_pair(false, true) ||
	    !run_pair(true, true) || !check_abandon(true) ||
	    !check_abandon(false) || !check_reports() || !check_close())
		return 1;
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		if (!check_time(cases[i], false) ||
		    !check_time(cases[i], true)) {
			fprintf(stderr, "time case %zu\n", i);
			return 1;
		}
	}
	return 0;
}
