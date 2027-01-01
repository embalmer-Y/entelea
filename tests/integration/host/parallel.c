/* SPDX-License-Identifier: Apache-2.0 */
#include "fixture.h"

#include <process.h>
#include <windows.h>

/*
 * 事件只规定先后。超时用于中止挂死的测试，不把 Windows 实际耗时
 * 当作实时性指标。等待只发生在测试线程和主动暂停的故障注入点。
 */
enum { WATCHDOG = 10000 };

static bool ready(HANDLE handle)
{
	return WaitForSingleObject(handle, WATCHDOG) == WAIT_OBJECT_0;
}

static HANDLE thread(unsigned int (__stdcall *run)(void *), void *context)
{
	return (HANDLE)_beginthreadex(NULL, 0, run, context, 0, NULL);
}

static bool join(HANDLE handle)
{
	DWORD code;

	CHECK(ready(handle) && GetExitCodeThread(handle, &code));
	CHECK(CloseHandle(handle) && !code);
	return true;
}

/* 每个执行线程只写自己的结果，线程退出后轮询才读取。 */
struct worker {
	HANDLE entered, release, handle;
	struct entelea_task_input input;
	uint8_t result;
	unsigned int runs;
};

static struct worker workers[5];

static unsigned int __stdcall calculate(void *context)
{
	struct worker *worker = context;

	worker->runs++;
	if (!SetEvent(worker->entered))
		return 1;
	if (worker->release && !ready(worker->release))
		return 1;
	if (worker->input.size != 2)
		return 1;
	worker->result = worker->input.data[0] > worker->input.data[1] ?
		    worker->input.data[0] : worker->input.data[1];
	return 0;
}

static entelea_result_t dispatch(void *context,
				 struct entelea_task_id task_id,
				 uint32_t operation_id,
				 struct entelea_task_input input)
{
	struct worker *worker;
	entelea_result_t rc;

	if (task_id.sequence > 4)
		return ENTELEA_E_NOT_SENT;
	worker = &workers[task_id.sequence];
	if (worker->handle)
		return ENTELEA_E_CONFLICT;
	rc = handoff(context, task_id, operation_id, input);
	if (rc)
		return rc;
	worker->input = input;
	worker->handle = thread(calculate, worker);
	return worker->handle ? ENTELEA_OK : ENTELEA_E_NOT_SENT;
}

static entelea_result_t report(void *context, struct entelea_task_id task_id,
			       struct entelea_local_report *out)
{
	struct worker *worker = &workers[task_id.sequence];
	struct accepted *job = &test.jobs[task_id.sequence];
	DWORD code;

	if (WaitForSingleObject(worker->handle, 0) == WAIT_OBJECT_0) {
		if (!GetExitCodeThread(worker->handle, &code) || code ||
		    worker->runs != 1)
			return ENTELEA_E_IO;
		finish(job);
		job->report.data[0] = worker->result;
		job->report.length = 1;
	}
	return poll_job(context, task_id, out);
}

/* 单独暂停一次真实的镜像介质提交。其他线程必须仍能走完本地周期。 */
static HANDLE writing, resume_io;
static entelea_result_t (*commit_record)(void *, size_t);
static entelea_result_t broker_result;

static entelea_result_t pause_commit(void *context, size_t index)
{
	if (!index && (!SetEvent(writing) || !ready(resume_io)))
		return ENTELEA_E_IO;
	return commit_record(context, index);
}

static unsigned int __stdcall run_broker(void *context)
{
	broker_result = entelea_host_runtime_step_broker(context);
	return 0;
}

static bool pause_io(HANDLE *driver, struct entelea_broker_ticket *ticket)
{
	struct entelea_broker_proposal proposal = make_proposal(41, 1, 0);
	struct entelea_broker_ticket untouched = { 42, 80 };

	writing = CreateEventW(NULL, TRUE, FALSE, NULL);
	resume_io = CreateEventW(NULL, TRUE, FALSE, NULL);
	CHECK(writing && resume_io);
	CHECK(issue(&proposal));
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					    &proposal, ticket));
	*driver = thread(run_broker, runtime);
	CHECK(*driver && ready(writing));
	CHECK(entelea_host_runtime_enqueue(runtime, &fixture->context,
					   &proposal, &untouched) ==
	      ENTELEA_E_BUSY);
	CHECK(untouched.writer == 42 && untouched.number == 80);
	CHECK(entelea_host_runtime_step_broker(runtime) == ENTELEA_E_BUSY);
	return true;
}

static bool resume(HANDLE driver)
{
	CHECK(SetEvent(resume_io) && join(driver));
	CHECK(CloseHandle(resume_io) && CloseHandle(writing));
	return true;
}

static void instrument(void)
{
	commit_record = fixture->journal.commit;
	fixture->journal.commit = pause_commit;
}

/*
 * 实际计算与派发计数分开。运行线程只使用已复制的引用，在提交边界
 * 再查一次当前授权版本。测试在写入线程退出、操作线程结束后才读结果。
 */
struct action {
	struct entelea_broker_ref ref;
	uint64_t revision;
	entelea_instant_t deadline;
	HANDLE thread;
	unsigned int executed;
};

static struct action action;

static unsigned int __stdcall execute(void *context)
{
	struct action *work = context;
	const struct registration *entry = &lab.table[0];

	if (!entry->approval.active || !entry->rule.enabled ||
	    entry->rule.revision != work->revision ||
	    work->ref.writer != lab.writer || work->ref.request != 41 ||
	    fixture->current.now.ticks >= work->deadline.ticks)
		return 1;
	work->executed++;
	return 0;
}

static entelea_result_t asynchronous(void *context, uint32_t operation,
				     const struct entelea_broker_job *job,
				     struct entelea_broker_evidence *out)
{
	if (operation != ENTELEA_DISPATCH)
		return backend(context, operation, job, out);
	lab.calls[operation]++;
	if (action.thread)
		return ENTELEA_E_CONFLICT;
	action.ref = job->ref;
	action.revision = job->revision;
	action.deadline = job->proposal->request.deadline;
	action.thread = thread(execute, &action);
	return action.thread ? ENTELEA_OK : ENTELEA_E_IO;
}

static bool independent(void)
{
	struct entelea_task_id ids[5];
	struct entelea_broker_ticket ticket;
	struct entelea_admission admission;
	struct entelea_local_status status;
	uint8_t source[] = { 3, 9 }, dest = 0;
	struct entelea_task_input input = { source, 2 };
	struct entelea_task_output output = { &dest, 1 };
	HANDLE driver, release;
	size_t i;

	CHECK(configure());
	memset(workers, 0, sizeof(workers));
	action = (struct action){ 0 };
	instrument();
	lab.ports.invoke = asynchronous;
	test.config.handoff = dispatch;
	test.config.poll = report;
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	release = CreateEventW(NULL, TRUE, FALSE, NULL);
	CHECK(release);
	for (i = 1; i <= 4; i++) {
		workers[i].entered = CreateEventW(NULL, TRUE, FALSE, NULL);
		CHECK(workers[i].entered);
		if (i < 3)
			workers[i].release = release;
	}
	for (i = 1; i <= 3; i++)
		CHECK(!entelea_host_runtime_submit(runtime, 1,
						   input, none, NULL,
						  &ids[i]));
	for (i = 1; i <= 2; i++) {
		CHECK(!entelea_host_runtime_step_local(runtime));
		CHECK(ready(workers[i].entered));
	}
	CHECK(!workers[3].handle);
	CHECK(pause_io(&driver, &ticket));
	CHECK(!entelea_host_runtime_submit(runtime, 2, input,
					   boundary, &mapping,
					  &ids[4]));
	source[1] = 0;
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(ready(workers[4].handle));
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(!entelea_host_runtime_query(runtime, ids[4], output, &status));
	CHECK(status.released && dest == 9);
	CHECK(!entelea_host_runtime_ack(runtime, ids[4]));
	CHECK(test.diagnostics.reclaims == 1 && !workers[3].handle);
	CHECK(WaitForSingleObject(release, 0) == WAIT_TIMEOUT);
	CHECK(WaitForSingleObject(driver, 0) == WAIT_TIMEOUT);

	/* 在放行普通计算前，受控动作也必须能由自己的执行线程接手。 */
	CHECK(resume(driver) && !broker_result);
	CHECK(!entelea_host_runtime_take(runtime, &fixture->context,
					 ticket, &admission));
	CHECK(join(action.thread) && action.executed == 1);
	CHECK(lab.calls[ENTELEA_DISPATCH] == 1);
	lab.next = event(41, 1, ENTELEA_RESULT);
	CHECK(!entelea_host_runtime_step_broker(runtime));
	lab.next = event(41, 2, ENTELEA_CLEANED);
	CHECK(!entelea_host_runtime_step_broker(runtime));
	CHECK(SetEvent(release));
	CHECK(ready(workers[1].handle) && ready(workers[2].handle));
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(ready(workers[3].handle));
	CHECK(!entelea_host_runtime_step_local(runtime));
	for (i = 1; i <= 4; i++) {
		CHECK(join(workers[i].handle) && workers[i].runs == 1);
		CHECK(CloseHandle(workers[i].entered));
		if (i != 4) {
			CHECK(!entelea_host_runtime_query(runtime,
				ids[i], output,
						  &status));
			CHECK(dest == 9 && status.execution_count == 1);
			CHECK(!entelea_host_runtime_ack(runtime, ids[i]));
		}
	}
	CHECK(CloseHandle(release) && !entelea_host_runtime_close(runtime));
	CHECK(test.diagnostics.executions == 4 &&
	      test.diagnostics.reclaims == 4);
	return true;
}

static HANDLE polling, release_poll;
static entelea_result_t local_result;

static unsigned int __stdcall run_local(void *context)
{
	local_result = entelea_host_runtime_step_local(context);
	return 0;
}

/* 故意让回调违反非阻塞前提，固定恰好在返回前的并发窗口。 */
static entelea_result_t delayed(void *context, struct entelea_task_id task_id,
				struct entelea_local_report *out)
{
	if (entelea_host_runtime_step_local(runtime) != ENTELEA_E_BUSY ||
	    !SetEvent(polling) || !ready(release_poll))
		return ENTELEA_E_STATE;
	return poll_job(context, task_id, out);
}

static bool simultaneous(void)
{
	struct entelea_task_id task_id;
	struct entelea_broker_ticket ticket;
	struct entelea_admission admission;
	struct entelea_local_status status;
	struct entelea_task_output out = { 0 };
	HANDLE local, driver;

	CHECK(configure());
	instrument();
	test.config.poll = delayed;
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	CHECK(!queue(1, &task_id) && !entelea_host_runtime_step_local(runtime));
	finish(&test.jobs[1]);
	polling = CreateEventW(NULL, TRUE, FALSE, NULL);
	release_poll = CreateEventW(NULL, TRUE, FALSE, NULL);
	CHECK(polling && release_poll);
	CHECK(pause_io(&driver, &ticket));
	local = thread(run_local, runtime);
	CHECK(local && ready(polling));
	CHECK(!entelea_host_runtime_cancel(runtime, task_id));
	CHECK(entelea_host_runtime_close(runtime) == ENTELEA_E_BUSY);
	CHECK(!entelea_host_runtime_query(runtime, task_id, out, &status));
	CHECK(status.result == ENTELEA_E_CANCELLED && !status.released);
	CHECK(!entelea_host_runtime_ack(runtime, task_id));
	/* 测试线程模拟另一个线程正在短临界区，强制回调合并延后。 */
	CHECK(!atomic_exchange(&runtime->gate, true));
	CHECK(SetEvent(release_poll) && join(local));
	CHECK(local_result == ENTELEA_E_BUSY && !test.diagnostics.reclaims);
	atomic_store(&runtime->gate, false);
	CHECK(!entelea_host_runtime_step_local(runtime));
	CHECK(test.jobs[1].polls == 1 && test.jobs[1].calls == 1);
	CHECK(test.diagnostics.reclaims == 1 &&
	      test.diagnostics.executions == 1);
	CHECK(!test.detaches && resume(driver));
	CHECK(!broker_result && !lab.calls[ENTELEA_DISPATCH]);
	CHECK(!entelea_host_runtime_take(runtime, &fixture->context,
					 ticket, &admission));
	CHECK(!runtime->pending && test.committed.positions[0].released);
	CHECK(!entelea_host_runtime_close(runtime) && test.detaches == 1);
	CHECK(CloseHandle(polling) && CloseHandle(release_poll));
	return true;
}

/*
 * 负对照也让线程实际进入计算。前两组用两个、三个执行位置接纳
 * 同样多的慢计算。第三组给三个位置，但只有一个互斥设备。
 * 第四个任务有自己的数据副本，仍不能使用已占满的执行资源。
 */
struct control {
	HANDLE workers, device, resume;
	HANDLE entered;
};

static unsigned int __stdcall occupy(void *context)
{
	struct control *control = context;

	if (!ready(control->workers) ||
	    (control->device && !ready(control->device)) ||
	    !SetEvent(control->entered) || !ready(control->resume))
		return 1;
	if (control->device && !ReleaseSemaphore(control->device, 1, NULL))
		return 1;
	return ReleaseSemaphore(control->workers, 1, NULL) ? 0U : 1U;
}

static bool controls(void)
{
	unsigned int i, j;

	for (i = 0; i < 3; i++) {
		struct control control = { 0 };
		HANDLE slow[3];
		LONG count = i ? 3 : 2;
		unsigned int active = i == 2 ? 1U : (unsigned int)count;

		control.workers = CreateSemaphoreW(NULL, count, count, NULL);
		control.resume = CreateEventW(NULL, TRUE, FALSE, NULL);
		control.entered = CreateEventW(NULL, FALSE, FALSE, NULL);
		if (i == 2) {
			control.device = CreateSemaphoreW(NULL, 1, 1, NULL);
			CHECK(control.device);
		}
		CHECK(control.workers && control.resume && control.entered);
		for (j = 0; j < active; j++) {
			slow[j] = thread(occupy, &control);
			CHECK(slow[j] && ready(control.entered));
		}
		if (control.device) {
			CHECK(WaitForSingleObject(control.workers, 0) ==
			      WAIT_OBJECT_0);
			CHECK(WaitForSingleObject(control.device,
						  0) == WAIT_TIMEOUT);
			CHECK(ReleaseSemaphore(control.workers, 1, NULL));
		} else {
			CHECK(WaitForSingleObject(control.workers, 0) ==
			      WAIT_TIMEOUT);
		}

		CHECK(SetEvent(control.resume));
		for (j = 0; j < active; j++)
			CHECK(join(slow[j]));
		CHECK(WaitForSingleObject(control.workers, 0) == WAIT_OBJECT_0);
		if (control.device) {
			CHECK(WaitForSingleObject(control.device, 0) ==
			      WAIT_OBJECT_0);
			CHECK(CloseHandle(control.device));
		}
		CHECK(CloseHandle(control.workers));
		CHECK(CloseHandle(control.entered) &&
		      CloseHandle(control.resume));
	}
	return true;
}

/* 两个提交线程同时争取最后一份普通容量。并发查询要么读到原任务，
 * 要么明确返回忙。两类失败都不得改写输出，失败提交也不消耗序号。
 */
struct contender {
	HANDLE ready;
	struct entelea_task_id original, id;
	entelea_result_t result, query;
	struct entelea_local_status status;
};

static unsigned int __stdcall submit_last(void *context)
{
	struct contender *contender = context;
	struct entelea_task_output out = { 0 };

	if (!ready(contender->ready))
		return 1;
	contender->result = queue(1, &contender->id);
	contender->query = entelea_host_runtime_query(
		runtime, contender->original, out, &contender->status);
	return 0;
}

static bool submissions(void)
{
	struct entelea_task_id old, next;
	struct contender args[2];
	HANDLE threads[2], start;
	unsigned int i, winners = 0;

	CHECK(boot() && !queue(1, &old) && !queue(1, &next));
	start = CreateEventW(NULL, TRUE, FALSE, NULL);
	CHECK(start);
	for (i = 0; i < 2; i++) {
		args[i] = (struct contender){
			.ready = start, .original = old, .id = { 47, 82 },
			.status.length = 37,
		};
		threads[i] = thread(submit_last, &args[i]);
		CHECK(threads[i]);
	}
	CHECK(SetEvent(start));
	for (i = 0; i < 2; i++) {
		struct contender *contender = &args[i];

		CHECK(join(threads[i]));
		if (!contender->result) {
			winners++;
			CHECK(contender->id.sequence == 3);
		} else {
			CHECK(contender->result == ENTELEA_E_BUSY);
			CHECK(contender->id.generation == 47 &&
			      contender->id.sequence == 82);
		}
		if (!contender->query) {
			CHECK(contender->status.result == ENTELEA_PENDING);
			CHECK(!contender->status.length);
		} else {
			CHECK(contender->query == ENTELEA_E_BUSY);
			CHECK(contender->status.length == 37);
		}
	}
	CHECK(CloseHandle(start) && winners == 1);
	CHECK(!queue(2, &next) && next.sequence == 4);
	return true;
}

int main(void)
{
	unsigned int i;

	if (!controls())
		return 1;
	for (i = 0; i < 32; i++)
		if (!submissions() || !independent() || !simultaneous())
			return 1;
	puts("PASS: Host parallel, 32 submission, isolation and close rounds");
	return 0;
}
