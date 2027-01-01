/* SPDX-License-Identifier: Apache-2.0 */
#include "safety_internal.h"

/* 系统失效一旦记下，重启只允许完成停机，不能按普通故障恢复。 */
static bool terminal(uint32_t state)
{
	return state == ENTELEA_SYSTEM_FAIL || state == ENTELEA_HALT;
}

static bool channel_valid(const struct entelea_safety *plane, uint64_t channel)
{
	return plane && channel && channel == plane->config.channel;
}

entelea_result_t entelea_safety_open(struct entelea_safety *plane,
				     const struct entelea_safety_config *config)
{
	struct safety_store *store;

	if (!plane || !config || !config->store || !config->slots ||
	    config->slots > GUARD_SLOTS || !config->device ||
	    !config->channel ||
	    config->channel == UINT64_MAX || !config->period ||
	    !config->source ||
	    !config->zone || !config->freshness || !config->rate ||
	    !config->units || config->minimum > config->maximum)
		return ENTELEA_E_INVALID;
	if (plane->config.channel)
		return ENTELEA_E_STATE;
	if (!config->sample || !config->control || !config->recover ||
	    !config->reset || !config->facts || !config->submit ||
	    !config->interrupt || !config->proof)
		return ENTELEA_E_UNAVAILABLE;
	store = config->store;
	if (store->device && (store->device != config->device ||
			      store->channel != config->channel))
		return ENTELEA_E_CONFLICT;
	atomic_init(&plane->gate, 0);
	if (!atomic_is_lock_free(&plane->gate))
		return ENTELEA_E_UNAVAILABLE;
	store->device = config->device;
	store->channel = config->channel;
	plane->config = *config;
	/* 启动先封锁。恢复前发生的独立停止也不能倒退原锁存代次。 */
	plane->status = store->retained;
	plane->status.channel = config->channel;
	if (terminal(plane->status.state))
		plane->status.state = ENTELEA_HALT;
	else if (!plane->status.state || plane->status.state == ENTELEA_ACTIVE)
		plane->status.state = ENTELEA_SAFE_POWERON;
	return ENTELEA_OK;
}

entelea_result_t entelea_safety_recover(struct entelea_safety *plane,
					uint64_t evidence)
{
	struct entelea_safety_status actual = { 0 };
	const struct entelea_safety_config *config;
	entelea_result_t rc;
	size_t i;

	if (!plane || !evidence || !plane->config.channel)
		return ENTELEA_E_INVALID;
	if (plane->recovered)
		return ENTELEA_E_STATE;
	config = &plane->config;
	rc = guard_status(config->recover(config->context, evidence, &actual));
	if (rc)
		return rc;
	if (actual.channel != config->channel || !actual.epoch ||
	    actual.state < ENTELEA_SAFE_POWERON ||
	    actual.state > ENTELEA_HALT ||
	    (actual.stopped && !actual.requested) ||
	    (actual.latched && !actual.requested))
		return ENTELEA_E_CORRUPT;
	/*
	 * 保护状态独立于普通账本。即使拿到一份格式正确的设备快照，
	 * 也不能倒退代次或靠重启清除上次尚未独立解除的锁存与故障。
	 */
	if (actual.epoch < config->store->retained.epoch)
		return ENTELEA_E_STALE;
	if (terminal(actual.state))
		actual.state = ENTELEA_HALT;
	if ((config->store->retained.latched && !actual.latched) ||
	    (terminal(config->store->retained.state) &&
	     actual.state != ENTELEA_HALT) ||
	    (config->store->retained.state == ENTELEA_SAFE_FAULT &&
	     actual.state != ENTELEA_SAFE_FAULT &&
	     actual.state != ENTELEA_HALT) ||
	    (config->store->retained.requested && !actual.requested))
		return ENTELEA_E_CONFLICT;
	if (actual.state == ENTELEA_ACTIVE)
		actual.state = ENTELEA_SAFE_POWERON;
	if (actual.latched && actual.state != ENTELEA_HALT)
		actual.state = ENTELEA_SAFE_FAULT;

	/* 上一轮尚未越过边界的命令一律失去提交资格。 */
	for (i = 0; i < GUARD_SLOTS; i++) {
		struct safety_entry *entry = &config->store->entries[i];

		if (entry->saved.outcome == ENTELEA_GUARD_READY) {
			entry->saved.outcome = ENTELEA_GUARD_DENIED;
			entry->record.result = ENTELEA_E_STALE;
		}
	}
	plane->status = actual;
	config->store->retained = actual;
	plane->recovered = true;
	return ENTELEA_OK;
}

entelea_result_t entelea_safety_inspect(struct entelea_safety *plane,
					uint64_t channel,
					struct entelea_safety_status *out)
{
	if (!out || !channel_valid(plane, channel))
		return ENTELEA_E_INVALID;
	*out = plane->status;
	return ENTELEA_OK;
}

entelea_result_t entelea_safety_stop(struct entelea_safety *plane,
				     uint64_t channel, uint32_t cause)
{
	struct entelea_safety_status *status;
	const struct entelea_safety_config *config;
	entelea_result_t rc;

	if (!channel_valid(plane, channel) || !cause ||
	    cause > ENTELEA_STOP_CANCEL)
		return ENTELEA_E_INVALID;
	/* 在所有外部调用之前关门。保护端不等待普通任务归还任何资源。 */
	atomic_store(&plane->gate, 0);
	config = &plane->config;
	status = &plane->status;
	if (status->state == ENTELEA_HALT)
		return ENTELEA_E_STATE;
	if (cause == ENTELEA_STOP_EMERGENCY)
		status->latched = true;
	if (status->state == ENTELEA_SAFE_FAULT || status->latched ||
	    cause != ENTELEA_STOP_LINK)
		status->state = ENTELEA_SAFE_FAULT;
	else
		status->state = ENTELEA_SAFE_LINKLOSS;
	if (cause == ENTELEA_STOP_SYSTEM || status->epoch == UINT64_MAX)
		status->state = ENTELEA_SYSTEM_FAIL;
	else
		status->epoch++;
	status->requested = true;
	status->stopped = false;
	status->cause = cause;
	config->store->retained = *status;
	/* cause 非零时由设备选择已验证的安全策略，value 无效。 */
	rc = guard_status(config->control(config->context, cause, status->epoch, 0));
	status->error = rc;
	if (status->state == ENTELEA_SYSTEM_FAIL || (rc &&
	    config->halt_on_failure))
		status->state = ENTELEA_HALT;
	else if (rc)
		status->state = ENTELEA_SAFE_FAULT;
	config->store->retained = *status;
	return rc;
}

entelea_result_t safety_input_valid(const struct entelea_safety_config *config,
				    const struct safety_input *input)
{
	if (!input->healthy || !input->self_test || !input->calibrated ||
	    !input->linked || input->interlocked || input->emergency)
		return ENTELEA_E_STATE;
	if (input->source != config->source)
		return ENTELEA_E_PERM;
	if (input->sampled > input->now.ticks ||
	    input->now.ticks - input->sampled >= config->freshness)
		return ENTELEA_E_STALE;
	return ENTELEA_OK;
}

static entelea_result_t protect(struct entelea_safety *plane, uint32_t cause,
				entelea_result_t reason)
{
	entelea_result_t rc;

	rc = entelea_safety_stop(plane, plane->config.channel, cause);
	return rc ? rc : reason;
}

/*
 * 断链时仍可从独立通道确认停止。不能要求普通链路已连通，
 * 也不能在链路恢复后沿用此前样本的资格。
 */
static bool stop_confirmed(const struct entelea_safety_config *config,
			   const struct safety_input *input, uint64_t epoch)
{
	return input->stop_epoch == epoch && input->source == config->source &&
	       input->calibrated && input->healthy &&
	       input->sampled <= input->now.ticks &&
	       input->now.ticks - input->sampled < config->freshness;
}

/* 不用普通任务时钟，失察或回退期间不能继续执行控制周期。 */
static entelea_result_t watch(struct entelea_safety *plane)
{
	const struct entelea_safety_config *config = &plane->config;
	struct entelea_safety_status *status = &plane->status;
	struct safety_input input = { 0 };
	struct guard_clock previous = plane->clock;
	int32_t value;
	entelea_result_t rc;

	rc = guard_status(config->sample(config->context, &input));
	if (!rc)
		rc = guard_sample(&plane->clock, input.now, &input.basis);
	if (rc)
		return protect(plane, ENTELEA_STOP_INPUT, rc);
	if (status->requested)
		status->stopped = stop_confirmed(config, &input, status->epoch);
	if (input.emergency && !status->latched)
		return protect(plane, ENTELEA_STOP_EMERGENCY, ENTELEA_E_STATE);
	if (!input.healthy)
		return protect(plane, ENTELEA_STOP_SYSTEM, ENTELEA_E_STATE);
	if (status->state == ENTELEA_SAFE_FAULT || status->latched)
		return ENTELEA_E_STATE;
	if (previous.basis.clock_id &&
	    input.now.ticks - previous.last.ticks >= config->period)
		return protect(plane, ENTELEA_STOP_WATCHDOG, ENTELEA_E_TIMEOUT);
	if (input.interlocked)
		return protect(plane, ENTELEA_STOP_INTERLOCK, ENTELEA_E_STATE);
	if (!input.linked) {
		if (status->state == ENTELEA_SAFE_LINKLOSS)
			return ENTELEA_E_UNAVAILABLE;
		return protect(plane, ENTELEA_STOP_LINK, ENTELEA_E_UNAVAILABLE);
	}
	rc = safety_input_valid(config, &input);
	if (rc)
		return protect(plane, ENTELEA_STOP_INPUT, rc);
	if (!plane->recovered || (status->requested && !status->stopped))
		return ENTELEA_E_STATE;
	/* 未核实当前周期的控制量时，不能短暂开放普通写入口。 */
	value = input.reflex ? input.correction : input.regulation;
	if ((input.regulate || input.reflex) &&
	    (value < config->minimum || value > config->maximum))
		return protect(plane, ENTELEA_STOP_INPUT, ENTELEA_E_RANGE);
	if (status->state != ENTELEA_ACTIVE) {
		if (status->epoch == UINT64_MAX)
			return protect(plane, ENTELEA_STOP_SYSTEM, ENTELEA_E_RANGE);
		status->state = ENTELEA_ACTIVE;
		status->requested = false;
		status->stopped = false;
		status->epoch++;
		config->store->retained = *status;
	}

	/* 固定反射优先于同周期的常规调节。控制值只能来自独立输入。 */
	if (input.regulate || input.reflex) {
		rc = guard_status(config->control(config->context, 0,
						  status->epoch, value));
		if (rc)
			return protect(plane, ENTELEA_STOP_INPUT, rc);
	}
	if (status->state != ENTELEA_ACTIVE)
		return ENTELEA_E_STATE;
	atomic_store(&plane->gate, status->epoch);
	return ENTELEA_OK;
}

entelea_result_t entelea_safety_step(struct entelea_safety *plane,
				     uint64_t channel)
{
	entelea_result_t rc;

	if (!channel_valid(plane, channel))
		return ENTELEA_E_INVALID;
	if (plane->status.state == ENTELEA_HALT)
		return ENTELEA_E_STATE;
	if (plane->stepping)
		return protect(plane, ENTELEA_STOP_WATCHDOG, ENTELEA_E_STATE);
	plane->stepping = true;
	rc = watch(plane);
	/* 未完成恢复的普通巡视不能把临时上电状态当成恢复依据。 */
	if (plane->recovered)
		plane->config.store->retained = plane->status;
	plane->stepping = false;
	return rc;
}

entelea_result_t entelea_safety_reset(struct entelea_safety *plane,
				      uint64_t authorization)
{
	struct entelea_safety_status *status;
	const struct entelea_safety_config *config;
	struct safety_input input = { 0 };
	entelea_result_t rc;

	if (!plane || !authorization || !plane->config.channel)
		return ENTELEA_E_INVALID;
	status = &plane->status;
	config = &plane->config;
	if (status->state != ENTELEA_SAFE_FAULT || !status->stopped ||
	    !plane->recovered)
		return ENTELEA_E_STATE;
	rc = guard_status(config->reset(config->context, authorization, status));
	if (!rc)
		rc = guard_status(config->sample(config->context, &input));
	if (!rc)
		rc = guard_sample(&plane->clock, input.now, &input.basis);
	if (!rc)
		rc = safety_input_valid(config, &input);
	if (rc)
		return rc;
	if (input.stop_epoch != status->epoch)
		return ENTELEA_E_STALE;
	status->state = ENTELEA_SAFE_POWERON;
	status->latched = false;
	config->store->retained = *status;
	return ENTELEA_OK;
}
