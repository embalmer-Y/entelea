/* SPDX-License-Identifier: Apache-2.0 */
#include <safety_fixture.h>
#include <windows.h>

/* 独立控制线程没有普通服务、日志、模型、网络或任务分配入口。 */
static DWORD WINAPI independent_worker(void *context)
{
	struct simulated_device *actual = context;

	actual->input.regulate = true;
	actual->input.regulation = 2;
	if (entelea_safety_step(actual->plane, 55) || actual->value != 2)
		return 1;
	actual->input.reflex = true;
	actual->input.correction = -1;
	if (entelea_safety_step(actual->plane, 55) || actual->value != -1)
		return 2;
	actual->input.emergency = true;
	if (entelea_safety_step(actual->plane, 55) != ENTELEA_E_STATE)
		return 3;
	return 0;
}

static bool independence(void)
{
	struct entelea_safety_status status;
	HANDLE worker;
	DWORD exit_code = 1;

	CHECK(activate_device());
	/* 填满普通槽后停止推进普通上下文，只等独立线程完成。 */
	output_store.entries[0].saved.outcome = ENTELEA_GUARD_UNCERTAIN;
	output_store.entries[1].saved.outcome = ENTELEA_GUARD_UNCERTAIN;
	worker = CreateThread(NULL, 0, independent_worker, &device, 0, NULL);
	CHECK(worker);
	CHECK(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
	CHECK(GetExitCodeThread(worker, &exit_code));
	CHECK(CloseHandle(worker) && !exit_code);
	CHECK(device.adjustments == 2 && device.stops == 1 && !device.writes);
	CHECK(!entelea_safety_inspect(&plane, 55, &status));
	CHECK(status.latched && status.requested && !status.stopped);
	CHECK(entelea_safety_reset(&plane, 87) == ENTELEA_E_STATE);
	device.input.emergency = false;
	device.input.stop_epoch = device.stop_epoch - 1;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(!plane.status.stopped);
	device.input.stop_epoch++;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(plane.status.stopped);
	CHECK(entelea_safety_reset(&plane, 1) == ENTELEA_E_PERM);
	CHECK(!entelea_safety_reset(&plane, 87));
	CHECK(!atomic_load(&plane.gate));
	CHECK(!entelea_safety_step(&plane, 55));
	CHECK(plane.status.epoch > status.epoch);
	return true;
}

static bool faults(void)
{
	CHECK(activate_device());
	device.input.linked = false;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_UNAVAILABLE);
	CHECK(plane.status.state == ENTELEA_SAFE_LINKLOSS);
	device.input.linked = true;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	device.input.stop_epoch = device.stop_epoch;
	CHECK(!entelea_safety_step(&plane, 55));
	CHECK(!device.writes && plane.status.state == ENTELEA_ACTIVE);
	device.input.interlocked = true;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(plane.status.cause == ENTELEA_STOP_INTERLOCK);
	CHECK(activate_device());
	device.input.sampled = 16;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STALE);
	CHECK(device.stops == 1);
	CHECK(activate_device());
	device.input.now.ticks += hardware.period;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_TIMEOUT);
	CHECK(plane.status.cause == ENTELEA_STOP_WATCHDOG);
	CHECK(activate_device());
	device.recurse = true;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(device.stops == 1 && !atomic_load(&plane.gate));
	CHECK(activate_device());
	device.input.regulate = true;
	device.input.regulation = 11;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_RANGE);
	CHECK(!device.adjustments);
	CHECK(activate_device());
	device.input_error = device.control_error = ENTELEA_E_IO;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_IO);
	CHECK(plane.status.state == ENTELEA_HALT && !plane.status.stopped);
	CHECK(entelea_safety_reset(&plane, 87) == ENTELEA_E_STATE);
	CHECK(activate_device());
	device.input.healthy = false;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(plane.status.state == ENTELEA_HALT && device.stops == 1);
	return true;
}

static bool recovery(void)
{
	prepare_device();
	CHECK(!entelea_safety_open(&plane, &hardware));
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	device.refuse_restore = true;
	CHECK(entelea_safety_recover(&plane, 12) == ENTELEA_E_CORRUPT);
	CHECK(!atomic_load(&plane.gate));
	device.refuse_restore = false;
	device.persisted.latched = device.persisted.requested = true;
	CHECK(!entelea_safety_recover(&plane, 12));
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(plane.status.latched && !atomic_load(&plane.gate));
	/* 重启后向恢复端提供同号但清除锁存的快照，再试更老的代次。 */
	plane = (struct entelea_safety){ 0 };
	CHECK(!entelea_safety_open(&plane, &hardware));
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(output_store.retained.latched);
	device.persisted.latched = false;
	CHECK(entelea_safety_recover(&plane, 12) == ENTELEA_E_CONFLICT);
	device.persisted.epoch--;
	CHECK(entelea_safety_recover(&plane, 12) == ENTELEA_E_STALE);
	CHECK(!atomic_load(&plane.gate));
	return true;
}

/* 即使停机过程在写入 HALT 之前中断，也只能沿原决定进入停机。 */
static bool interrupted_halt(void)
{
	CHECK(activate_device());
	output_store.retained.state = ENTELEA_SYSTEM_FAIL;
	output_store.retained.cause = ENTELEA_STOP_SYSTEM;
	output_store.retained.requested = true;
	device.persisted = output_store.retained;
	device.persisted.state = ENTELEA_SAFE_LINKLOSS;
	device.persisted.stopped = true;
	plane = (struct entelea_safety){ 0 };
	CHECK(!entelea_safety_open(&plane, &hardware));
	CHECK(entelea_safety_recover(&plane, 12) == ENTELEA_E_CONFLICT);
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(!atomic_load(&plane.gate));
	device.persisted = output_store.retained;
	CHECK(!entelea_safety_recover(&plane, 12));
	CHECK(plane.status.state == ENTELEA_HALT);
	CHECK(entelea_safety_reset(&plane, 87) == ENTELEA_E_STATE);
	CHECK(entelea_safety_stop(&plane, 55, ENTELEA_STOP_LINK) ==
	      ENTELEA_E_STATE);
	CHECK(!device.adjustments && !device.writes);
	CHECK(!atomic_load(&plane.gate));
	return true;
}

/* 断链时曾经停止，恢复那一轮却只看到了旧代回音。不得恢复普通输出。 */
static bool stale_stop_on_reconnect(void)
{
	CHECK(activate_device());
	device.input.linked = false;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_UNAVAILABLE);
	device.input.stop_epoch = device.stop_epoch;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_UNAVAILABLE);
	CHECK(plane.status.stopped);
	device.input.linked = true;
	device.input.stop_epoch--;
	CHECK(entelea_safety_step(&plane, 55) == ENTELEA_E_STATE);
	CHECK(!atomic_load(&plane.gate));
	device.input.stop_epoch = device.stop_epoch;
	CHECK(!entelea_safety_step(&plane, 55));
	CHECK(atomic_load(&plane.gate) > device.stop_epoch);
	return true;
}

int main(void)
{
	bool success;

	if (!independence() || !faults() || !recovery())
		return 1;
	success = interrupted_halt();
	if (!stale_stop_on_reconnect() || !success)
		return 1;
	puts("PASS: Interrupted halt remains terminal across restart");
	puts("PASS: Reconnection requires current stop evidence");
	puts("PASS: Independent regulation, reflex and emergency stop with full slots");
	puts("PASS: Link loss, interlock, stale input, watchdog and halt");
	puts("PASS: Startup, retained latch and independent reset");
	return 0;
}
