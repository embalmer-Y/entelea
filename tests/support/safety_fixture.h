/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_SAFETY_FIXTURE_H
#define ENTELEA_TEST_SAFETY_FIXTURE_H

#include "safety_internal.h"
#include <admission_vector.h>

/*
 * 独立的设备侧记录。驱动计数、停止回音、恢复证据和 Broker 输入
 * 分开注入，禁止从被测模块读回结论充当模拟设备实测。
 */
struct simulated_device {
	struct safety_input input;
	struct safety_facts facts;
	struct entelea_safety_status persisted;
	struct entelea_safety_command expected;
	/* 每次确实交给模拟驱动时保存完整引用，在回复丢失时仍可对账。 */
	struct entelea_guard_ref accepted[GUARD_HISTORY];
	struct entelea_safety *plane;
	uint64_t stop_epoch, fence;
	unsigned int readings, stops, adjustments, attempts, writes, interrupts;
	int32_t value;
	entelea_result_t control_error, input_error, fact_error, interrupt_error;
	bool drop_reply, before_write, trip, recurse, untrusted, refuse_restore;
	bool late, new_epoch, change_rate, invalidate_clock;
	/* 测试专用的交错点，只暂停普通提交线程，独立保护不调用它。 */
	bool (*pause_output)(bool accepted);
};

static struct simulated_device device;
static struct entelea_safety plane;
static struct safety_store output_store;
static struct entelea_safety_config hardware;

static entelea_result_t sensor(void *context, struct safety_input *out)
{
	struct simulated_device *actual = context;

	actual->readings++;
	if (actual->input_error)
		return actual->input_error;
	if (actual->recurse) {
		actual->recurse = false;
		entelea_safety_step(actual->plane, 55);
	}
	*out = actual->input;
	return ENTELEA_OK;
}

static entelea_result_t control(void *context, uint32_t cause,
				uint64_t epoch, int32_t value)
{
	struct simulated_device *actual = context;

	if (cause) {
		actual->stops++;
		actual->stop_epoch = epoch;
	} else {
		actual->adjustments++;
		actual->value = value;
	}
	return actual->control_error;
}

static entelea_result_t restore_device(void *context, uint64_t evidence,
				       struct entelea_safety_status *out)
{
	const struct simulated_device *actual = context;

	if (actual->refuse_restore || evidence != 12)
		return ENTELEA_E_CORRUPT;
	*out = actual->persisted;
	return ENTELEA_OK;
}

static entelea_result_t reset_device(void *context, uint64_t authorization,
				     const struct entelea_safety_status *status)
{
	const struct simulated_device *actual = context;

	if (authorization != 87 || status->epoch != actual->stop_epoch)
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}

/* 数据来自预先固定的设备登记。测试可单独替换命令与登记的一方。 */
static entelea_result_t facts_for_output(void *context,
					 const struct entelea_broker_job *job,
					 const struct entelea_safety_command *command,
					 struct safety_facts *out)
{
	struct simulated_device *actual = context;
	const struct entelea_safety_command *expected = &actual->expected;

	if (actual->fact_error)
		return actual->fact_error;
	if (command->channel != expected->channel ||
	    command->value != expected->value ||
	    command->energy != expected->energy ||
	    command->units != expected->units ||
	    command->replicate != expected->replicate ||
	    command->limited != expected->limited ||
	    job->proposal->target.operation != 54)
		return ENTELEA_E_PERM;
	*out = actual->facts;
	out->input = actual->input;
	out->fence = actual->fence;
	return ENTELEA_OK;
}

/*
 * 用受控交错替代真实驱动临界区。撤权在写前改变 fence，急停先关门。
 * 交接失败的另一分支先记一次实际写入，再丢失回复。
 */
static entelea_result_t drive(void *context, const atomic_uint_fast64_t *gate,
			      const struct entelea_safety_record *record,
			      const struct safety_facts *facts, uint64_t *submission)
{
	struct simulated_device *actual = context;

	actual->attempts++;
	if (actual->pause_output && !actual->pause_output(false))
		return ENTELEA_E_IO;
	if (actual->before_write) {
		actual->facts.revoked = true;
		actual->fence++;
	}
	if (actual->trip)
		entelea_safety_stop(actual->plane, 55, ENTELEA_STOP_EMERGENCY);
	if (actual->late)
		actual->input.now.ticks++;
	if (actual->new_epoch)
		actual->input.basis.epoch++;
	if (actual->change_rate)
		actual->input.basis.ticks_per_second++;
	if (actual->invalidate_clock)
		actual->input.basis.valid = false;
	if (!safety_can_write(gate, record, facts, actual->fence,
			      &actual->input))
		return ENTELEA_E_NOT_SENT;
	if (actual->writes == GUARD_HISTORY)
		return ENTELEA_E_NOT_SENT;
	actual->accepted[actual->writes] = record->ref;
	actual->value = record->command.value;
	actual->writes++;
	if (actual->pause_output && !actual->pause_output(true))
		return ENTELEA_E_IO;
	*submission = 89;
	return actual->drop_reply ? ENTELEA_E_IO : ENTELEA_OK;
}

static entelea_result_t interrupt_output(void *context, struct entelea_guard_ref ref)
{
	struct simulated_device *actual = context;

	if (ref.domain != 55)
		return ENTELEA_E_INVALID;
	actual->interrupts++;
	return actual->interrupt_error;
}

static entelea_result_t output_proof(void *context,
				      const struct entelea_guard_evidence *evidence)
{
	const struct simulated_device *actual = context;
	bool found = false;
	size_t i;

	for (i = 0; i < actual->writes; i++) {
		if (guard_equal(actual->accepted[i], evidence->ref)) {
			found = true;
			break;
		}
	}
	if (actual->untrusted || evidence->proof != 73 ||
	    found != (evidence->outcome == ENTELEA_GUARD_SENT))
		return ENTELEA_E_INVALID_SIG;
	return ENTELEA_OK;
}

static inline void prepare_device(void)
{
	struct entelea_safety_command command = {
		.channel = 55, .mapping = 8, .tool = 3, .target = 77, .zone = 6,
		.value = 7, .units = 1, .energy = 3, .window = 4, .tolerance = 2,
		.digest = { 9 },
	};

	plane = (struct entelea_safety){ 0 };
	output_store = (struct safety_store){ 0 };
	device = (struct simulated_device){
		.plane = &plane, .fence = 8, .expected = command,
		.persisted = {
			.channel = 55, .epoch = 5, .state = ENTELEA_SAFE_POWERON,
		},
		.input = {
			.now = before, .basis = mapping, .source = 21, .sampled = 18,
			.self_test = true, .calibrated = true, .linked = true,
			.healthy = true,
		},
		.facts = {
			.owner = observer_client, .revision = 5, .mapping = 8,
			.approval = 91, .permission = 92, .observation = 88,
			.profile = 12, .epoch = 13, .expires = 23, .zone = 6,
			.units = 4, .energy = 7, .window = 4, .tolerance = 2,
			.prediction = 66, .previous_at = 17, .tool = 3, .target = 77,
			.minimum = -9, .maximum = 9,
			.digest = { 9 }, .predicted = { 9 },
			.authorized = true, .delegated = true, .stop_ready = true,
			.experiment = true, .prediction_required = true,
		},
	};
	hardware = (struct entelea_safety_config){
		.context = &device, .store = &output_store, .slots = 2,
		.device = observer_client.device_id, .channel = 55, .source = 21,
		.zone = 6, .cell = 5, .period = 6, .freshness = 3,
		.rate = 4, .energy = 6, .units = 3, .minimum = -10, .maximum = 10,
		.experiment = true, .halt_on_failure = true, .sample = sensor,
		.control = control, .recover = restore_device, .reset = reset_device,
		.facts = facts_for_output, .submit = drive,
		.interrupt = interrupt_output,
		.proof = output_proof,
	};
}

static inline bool activate_device(void)
{
	prepare_device();
	CHECK(!entelea_safety_open(&plane, &hardware));
	CHECK(!entelea_safety_recover(&plane, 12));
	CHECK(!entelea_safety_step(&plane, 55));
	return true;
}

#endif /* ENTELEA_TEST_SAFETY_FIXTURE_H */
