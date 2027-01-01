/* SPDX-License-Identifier: Apache-2.0 */
#include "host_lifecycle.h"

#include <test_clock.h>

#include <stdio.h>

/* 保留出错行和表达式。即使定义 NDEBUG，也必须执行每个带调用的断言。 */
#define CHECK(test)							\
	do {								\
		if (!(test)) {						\
			fprintf(stderr, "%s:%d: %s\n", __func__,	\
				__LINE__, #test);			\
			return false;					\
		}							\
	} while (0)

_Static_assert(ENTELEA_HOST_STOPPED == 0, "zero must mean stopped");

/* 测试驱动持有全部外部资源。地址写入配置后，整套对象不再移动。 */
struct fixture {
	struct entelea_host host;	/* 被测宿主，启动前清零一次 */
	struct entelea_test_clock clock;	/* 提供可控读数和读取故障 */
	entelea_clock_t source;		/* 记录采样次数的读取接口 */
	struct entelea_timebase current;	/* 当前时基，独立于宿主快照 */
	struct entelea_host_diagnostic_record record; /* 调用方保管的计数 */
	struct entelea_host_config config;	/* 仅在启动期间借出 */
	unsigned int reads;		/* 实际进入读取接口的次数 */
	unsigned int attaches;		/* 包含失败的接入尝试 */
	unsigned int detaches;		/* 包含尚未确认的解除尝试 */
	entelea_result_t attach_result;	/* 模拟本次接入结果 */
	entelea_result_t detach_result;	/* 模拟本次解除结果 */
	bool attached;			/* 执行端独立记录的绑定事实 */
	bool bad_order;			/* 回调观察到资源顺序错误 */
};

static entelea_result_t read_clock(void *context, entelea_instant_t *out)
{
	struct fixture *fixture = context;

	fixture->reads++;
	return entelea_test_clock_read(&fixture->clock, out);
}

static bool has_bindings(const struct fixture *fixture)
{
	const struct entelea_host *host = &fixture->host;

	return host->clock.source.context == fixture &&
	       host->clock.source.read == read_clock &&
	       host->diagnostics.record == &fixture->record &&
	       fixture->record.bound;
}

static entelea_result_t attach(void *context)
{
	struct fixture *fixture = context;

	fixture->attaches++;
	/* 第二个宿主借用同一执行端时，原宿主的绑定必须继续有效。 */
	if (fixture->attached)
		return ENTELEA_E_BUSY;
	if (fixture->host.state != ENTELEA_HOST_STARTING ||
	    !has_bindings(fixture) ||
	    fixture->host.slot.state != ENTELEA_TASK_SLOT_EMPTY)
		fixture->bad_order = true;
	if (fixture->attach_result == ENTELEA_OK)
		fixture->attached = true;
	return fixture->attach_result;
}

static entelea_result_t detach(void *context)
{
	struct fixture *fixture = context;

	fixture->detaches++;
	/* 即使本次能够解除，进入回调时三项依赖也应仍在。 */
	if (!fixture->attached || fixture->host.state != ENTELEA_HOST_CLOSING ||
	    !has_bindings(fixture) ||
	    fixture->host.slot.state != ENTELEA_TASK_SLOT_EMPTY)
		fixture->bad_order = true;
	if (fixture->detach_result == ENTELEA_OK)
		fixture->attached = false;
	return fixture->detach_result;
}

static void prepare(struct fixture *fixture)
{
	*fixture = (struct fixture){
		.clock = { { 7, 10 }, 1, false },
		.source = { fixture, read_clock },
		.current = { 7, 1000, 1, true },
		.record = { .handoffs = 9 },
		.config = {
			.source = &fixture->source,
			.current = &fixture->current,
			.record = &fixture->record,
			.executor = { fixture, attach, detach },
		},
	};
}

/* 只检查宿主自己的引用。争用失败时，外部记录可能仍归其他宿主。 */
static bool stopped(const struct fixture *fixture, uint64_t generation)
{
	const struct entelea_host *host = &fixture->host;

	return host->state == ENTELEA_HOST_STOPPED &&
	       host->generation == generation && !fixture->bad_order &&
	       !host->clock.source.read && !host->clock.source.context &&
	       !host->diagnostics.record && !host->executor.context &&
	       !host->executor.attach && !host->executor.detach;
}

static bool check_arguments(void)
{
	struct fixture fixture;
	struct entelea_host_config config;

	prepare(&fixture);
	CHECK(entelea_host_close(NULL) == ENTELEA_E_INVALID);
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	CHECK(entelea_host_start(NULL, &fixture.config) == ENTELEA_E_INVALID);
	CHECK(entelea_host_start(&fixture.host, NULL) == ENTELEA_E_INVALID);

	config = fixture.config;
	config.source = NULL;
	CHECK(entelea_host_start(&fixture.host, &config) == ENTELEA_E_INVALID);
	config = fixture.config;
	config.record = NULL;
	CHECK(entelea_host_start(&fixture.host, &config) == ENTELEA_E_INVALID);

	config = fixture.config;
	config.current = NULL;
	CHECK(entelea_host_start(&fixture.host,
				 &config) == ENTELEA_E_UNAVAILABLE);
	config = fixture.config;
	config.executor.attach = NULL;
	CHECK(entelea_host_start(&fixture.host,
				 &config) == ENTELEA_E_UNAVAILABLE);
	config = fixture.config;
	config.executor.detach = NULL;
	CHECK(entelea_host_start(&fixture.host,
				 &config) == ENTELEA_E_UNAVAILABLE);
	fixture.source.read = NULL;
	CHECK(entelea_host_start(&fixture.host,
				 &fixture.config) == ENTELEA_E_UNAVAILABLE);
	CHECK(stopped(&fixture, 0) && !fixture.reads &&
	      !fixture.attaches && !fixture.detaches);
	CHECK(!fixture.record.bound && fixture.record.handoffs == 9);

	/* 这两种状态都不允许关闭或启动，不能误报清理成功。 */
	fixture.host.state = ENTELEA_HOST_STARTING;
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_E_STATE);
	CHECK(entelea_host_start(&fixture.host,
				 &fixture.config) == ENTELEA_E_STATE);
	fixture.host.state = (enum entelea_host_state)UINT8_MAX;
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_E_STATE);
	CHECK(entelea_host_start(&fixture.host,
				 &fixture.config) == ENTELEA_E_STATE);
	return true;
}

/* 故障依次移向后一步。每次都在原对象上重试，防止遗漏解绑。 */
static bool check_start_failures(void)
{
	struct fixture fixture;
	struct entelea_host *host = &fixture.host;

	prepare(&fixture);
	fixture.clock.fail_read = true;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_IO);
	CHECK(stopped(&fixture, 0) && fixture.reads == 1 &&
	      fixture.record.handoffs == 9);
	fixture.clock.fail_read = false;
	fixture.current.valid = false;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STALE);
	CHECK(stopped(&fixture, 0) && fixture.reads == 2 &&
	      fixture.record.handoffs == 9);
	fixture.current.valid = true;

	/* 用已空闲的旧槽触发初始化失败。误清理会破坏状态和字节。 */
	host->slot.state = ENTELEA_TASK_SLOT_EMPTY;
	host->slot.input[0] = 3;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	CHECK(stopped(&fixture, 0) && !fixture.record.bound &&
	      !fixture.record.handoffs);
	CHECK(host->slot.state == ENTELEA_TASK_SLOT_EMPTY);
	CHECK(host->slot.input[0] == 3 && fixture.reads == 3 &&
	      !fixture.attaches);
	host->slot.state = ENTELEA_TASK_SLOT_OCCUPIED;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_BUSY);
	CHECK(stopped(&fixture, 0) && !fixture.record.bound &&
	      fixture.reads == 4);
	CHECK(host->slot.state == ENTELEA_TASK_SLOT_OCCUPIED);
	CHECK(host->slot.input[0] == 3 && !fixture.attaches);

	/* 测试驱动撤掉旧槽，继续验证最后一步的失败和结果码边界。 */
	host->slot = (struct entelea_task_slot){ 0 };
	fixture.attach_result = ENTELEA_E_IO;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_IO);
	CHECK(stopped(&fixture, 0) && !fixture.record.bound &&
	      !fixture.attached);
	CHECK(host->slot.state == ENTELEA_TASK_SLOT_UNPREPARED);
	fixture.attach_result = ENTELEA_PENDING;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	fixture.attach_result = INT32_MIN;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	CHECK(stopped(&fixture, 0) && fixture.attaches == 3 &&
	      !fixture.detaches);
	/* 接入失败和逆序清理不产生交接、执行、回收或普通事件。 */
	CHECK(!fixture.record.handoffs && !fixture.record.executions &&
	      !fixture.record.reclaims);
	CHECK(!fixture.record.count && !fixture.record.dropped &&
	      !fixture.record.overflow);

	fixture.attach_result = ENTELEA_OK;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(host->generation == 1 && fixture.attaches == 4 &&
	      fixture.reads == 8);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	CHECK(stopped(&fixture, 1) && !fixture.attached &&
	      fixture.detaches == 1);
	return true;
}

static bool check_contention(void)
{
	struct fixture first, second;

	prepare(&first);
	prepare(&second);
	CHECK(entelea_host_start(&first.host, &first.config) == ENTELEA_OK);
	first.record.executions = 4;

	/* B 在第二步失败，只应解绑自己的时钟。 */
	second.config.record = &first.record;
	CHECK(entelea_host_start(&second.host,
				 &second.config) == ENTELEA_E_BUSY);
	CHECK(stopped(&second, 0) && second.reads == 1 && !second.attaches);
	CHECK(has_bindings(&first) && first.record.executions == 4);

	/* B 换回独立记录后，在第四步争用 A 的执行端。 */
	second.config.record = &second.record;
	second.config.executor = first.config.executor;
	CHECK(entelea_host_start(&second.host,
				 &second.config) == ENTELEA_E_BUSY);
	CHECK(stopped(&second, 0) && second.reads == 2 && !second.record.bound);
	CHECK(second.host.slot.state == ENTELEA_TASK_SLOT_UNPREPARED);
	CHECK(first.attached && first.attaches == 2 && !first.detaches);
	CHECK(entelea_host_close(&second.host) == ENTELEA_OK);
	CHECK(has_bindings(&first) && first.record.executions == 4);
	CHECK(entelea_host_close(&first.host) == ENTELEA_OK);
	CHECK(stopped(&first, 1) && first.detaches == 1 && !first.record.bound);
	return true;
}

static bool check_close_retry(void)
{
	struct fixture fixture;
	struct entelea_host *host = &fixture.host;
	struct entelea_task_slot *slot = &host->slot;

	prepare(&fixture);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(host->state == ENTELEA_HOST_READY && fixture.attached);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	CHECK(host->state == ENTELEA_HOST_READY && fixture.reads == 1);

	/* 只模拟占用，不交接任务。关闭未完成时不能覆盖输入或借用者。 */
	slot->input[1] = 9;
	slot->state = ENTELEA_TASK_SLOT_OCCUPIED;
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	CHECK(host->state == ENTELEA_HOST_CLOSING && has_bindings(&fixture));
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	CHECK(slot->state == ENTELEA_TASK_SLOT_OCCUPIED && slot->input[1] == 9);
	slot->state = (enum entelea_task_slot_state)UINT8_MAX;
	CHECK(entelea_host_close(host) == ENTELEA_E_STATE);
	CHECK(!fixture.detaches && fixture.attached && has_bindings(&fixture));

	/* 槽已归还，执行端仍未确认解除。改写原配置不能换掉解除回调。 */
	slot->state = ENTELEA_TASK_SLOT_EMPTY;
	fixture.config.executor = (struct entelea_host_executor){ 0 };
	fixture.detach_result = ENTELEA_E_BUSY;
	CHECK(entelea_host_close(host) == ENTELEA_E_BUSY);
	CHECK(host->state == ENTELEA_HOST_CLOSING && fixture.detaches == 1);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	fixture.detach_result = ENTELEA_E_IO;
	CHECK(entelea_host_close(host) == ENTELEA_E_IO);
	fixture.detach_result = ENTELEA_PENDING;
	CHECK(entelea_host_close(host) == ENTELEA_E_STATE);
	fixture.detach_result = INT32_MAX;
	CHECK(entelea_host_close(host) == ENTELEA_E_STATE);
	CHECK(has_bindings(&fixture) && fixture.attached &&
	      fixture.detaches == 4);
	CHECK(host->generation == 1 && fixture.reads == 1 &&
	      fixture.attaches == 1);
	CHECK(slot->state == ENTELEA_TASK_SLOT_EMPTY && slot->input[1] == 9);

	fixture.detach_result = ENTELEA_OK;
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	CHECK(slot->state == ENTELEA_TASK_SLOT_UNPREPARED && !slot->input[1]);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	CHECK(stopped(&fixture, 1) && !fixture.attached &&
	      !fixture.record.bound);
	CHECK(fixture.detaches == 5 && fixture.reads == 1);
	return true;
}

static bool check_restart(void)
{
	struct fixture fixture;
	struct entelea_host *host = &fixture.host;

	prepare(&fixture);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(host->generation == 1 && host->clock.sample.ticks == 10);
	fixture.record.dropped = UINT64_MAX;
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	CHECK(stopped(&fixture, 1) && fixture.record.dropped == UINT64_MAX);

	/* 同一时基上重启，宿主代次单独增加，样本也应重新取得。 */
	fixture.clock.now.ticks = 12;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(host->generation == 2 && host->clock.timebase.epoch == 1);
	CHECK(host->clock.sample.ticks == 12 && !fixture.record.dropped);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	CHECK(stopped(&fixture, 2) && fixture.detaches == 2);

	/* 最后一个代次仍能使用。先让接入失败，检查没有消耗代次。 */
	host->generation = UINT64_MAX - 1;
	fixture.attach_result = ENTELEA_E_UNAVAILABLE;
	CHECK(entelea_host_start(host,
				 &fixture.config) == ENTELEA_E_UNAVAILABLE);
	CHECK(stopped(&fixture, UINT64_MAX - 1));
	fixture.attach_result = ENTELEA_OK;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_OK);
	CHECK(host->generation == UINT64_MAX);
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_STATE);
	CHECK(entelea_host_close(host) == ENTELEA_OK);
	fixture.record.reclaims = 6;
	CHECK(entelea_host_start(host, &fixture.config) == ENTELEA_E_RANGE);
	CHECK(stopped(&fixture, UINT64_MAX) && fixture.record.reclaims == 6);
	CHECK(fixture.reads == 4 && fixture.attaches == 4 &&
	      fixture.detaches == 3);
	return true;
}

/* 无状态执行端允许空上下文。判断是否仍须解除要看回调，不能看地址。 */
static unsigned int stateless_calls;

static entelea_result_t stateless(void *context)
{
	stateless_calls++;
	return context ? ENTELEA_E_INVALID : ENTELEA_OK;
}

static bool check_stateless(void)
{
	struct fixture fixture;

	prepare(&fixture);
	stateless_calls = 0;
	fixture.config.executor = (struct entelea_host_executor){
		.attach = stateless,
		.detach = stateless,
	};
	CHECK(entelea_host_start(&fixture.host, &fixture.config) == ENTELEA_OK);
	CHECK(stateless_calls == 1 && !fixture.host.executor.context);
	CHECK(entelea_host_close(&fixture.host) == ENTELEA_OK);
	CHECK(stopped(&fixture, 1) && !fixture.record.bound &&
	      stateless_calls == 2);
	return true;
}

int main(void)
{
	if (!check_arguments() || !check_start_failures() ||
	    !check_contention() || !check_close_retry() || !check_restart() ||
	    !check_stateless())
		return 1;
	return 0;
}
