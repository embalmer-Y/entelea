/* SPDX-License-Identifier: Apache-2.0 */
#include "host_lifecycle.h"

#include <entelea/counter.h>

/* 执行端已解除或从未接入。清理槽失败时，保留它依赖的两项绑定。 */
static entelea_result_t release_slot_and_bindings(struct entelea_host *host)
{
	entelea_result_t result;

	result = entelea_task_slot_deinit(&host->slot);
	if (result != ENTELEA_OK)
		return result;

	/* 两个解绑接口对非空绑定总是成功，均不释放调用方的存储。 */
	entelea_host_diagnostics_unbind(&host->diagnostics);
	entelea_host_clock_unbind(&host->clock);
	host->state = ENTELEA_HOST_STOPPED;
	return ENTELEA_OK;
}

entelea_result_t entelea_host_start(struct entelea_host *host,
				    const struct entelea_host_config *config)
{
	const struct entelea_host_executor *executor;
	entelea_result_t result, cleanup;
	uint64_t generation;

	if (!host || !config || !config->source || !config->record)
		return ENTELEA_E_INVALID;
	if (host->state != ENTELEA_HOST_STOPPED)
		return ENTELEA_E_STATE;

	/* 在采样或清零诊断记录前，先排除无法分配代次或解除的配置。 */
	result = entelea_counter_next(host->generation, &generation);
	if (result)
		return result;
	executor = &config->executor;
	if (!executor->attach || !executor->detach)
		return ENTELEA_E_UNAVAILABLE;

	host->state = ENTELEA_HOST_STARTING;
	result = entelea_host_clock_bind(&host->clock, config->source,
					 config->current);
	if (result != ENTELEA_OK)
		goto stopped;

	result = entelea_host_diagnostics_bind(&host->diagnostics,
					       config->record);
	if (result != ENTELEA_OK)
		goto unbind_clock;

	result = entelea_task_slot_init(&host->slot);
	if (result != ENTELEA_OK)
		goto unbind_diagnostics;

	result = executor->attach(executor->context);
	result = entelea_host_callback_result(result);
	if (result != ENTELEA_OK) {
		/* 接入失败由执行端自行撤销。调用 detach 可能误拆原绑定。 */
		host->state = ENTELEA_HOST_CLOSING;
		cleanup = release_slot_and_bindings(host);
		return cleanup == ENTELEA_OK ? result : cleanup;
	}

	host->executor = *executor;
	host->tasks = config->tasks;
	/* 新代次的首项任务从 1 开始。重复启动失败不能消耗或重置序号。 */
	host->sequence = 0;
	host->generation = generation;
	host->state = ENTELEA_HOST_READY;
	return ENTELEA_OK;

	/* 尚未取得槽。只沿本次已成功的步骤回退，不能清理别人的槽。 */
unbind_diagnostics:
	entelea_host_diagnostics_unbind(&host->diagnostics);
unbind_clock:
	entelea_host_clock_unbind(&host->clock);
stopped:
	host->state = ENTELEA_HOST_STOPPED;
	return result;
}

entelea_result_t entelea_host_close(struct entelea_host *host)
{
	struct entelea_host_executor *executor;
	entelea_result_t result;

	if (!host)
		return ENTELEA_E_INVALID;
	if (host->state == ENTELEA_HOST_STOPPED)
		return ENTELEA_OK;
	if (host->state != ENTELEA_HOST_READY &&
	    host->state != ENTELEA_HOST_CLOSING)
		return ENTELEA_E_STATE;

	/* 先关闭入口。任务仍占槽时，后续清理还需要原执行端的证据。 */
	host->state = ENTELEA_HOST_CLOSING;
	if (host->slot.state == ENTELEA_TASK_SLOT_OCCUPIED) {
		result = entelea_host_request_stop(host);
		return result == ENTELEA_OK ? ENTELEA_E_BUSY : result;
	}
	if (host->slot.state != ENTELEA_TASK_SLOT_EMPTY)
		return ENTELEA_E_STATE;

	executor = &host->executor;
	if (executor->detach) {
		result = executor->detach(executor->context);
		result = entelea_host_callback_result(result);
		if (result != ENTELEA_OK)
			return result;

		/* 先记下已解除，再清理槽。重试时只处理尚未归还的资源。 */
		*executor = (struct entelea_host_executor){ 0 };
		host->tasks = (struct entelea_task_ops){ 0 };
	}
	return release_slot_and_bindings(host);
}
