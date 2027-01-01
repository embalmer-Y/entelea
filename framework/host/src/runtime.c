/* SPDX-License-Identifier: Apache-2.0 */
#include "runtime_internal.h"

/* 资源号相等的操作必须声明相同并发上限，不能挑一个更宽的入口绕开。 */
static entelea_result_t operations(const struct entelea_runtime_config *config)
{
	size_t i, j;

	if (!config->count || config->count > ENTELEA_LOCAL_OPERATIONS ||
	    config->route_count > ENTELEA_BROKER_CAPACITY)
		return ENTELEA_E_RANGE;
	if (!config->operations || (config->route_count && !config->routes))
		return ENTELEA_E_INVALID;
	for (i = 0; i < config->count; i++) {
		const struct entelea_local_operation *operation =
			&config->operations[i];

		if (!operation->id || !operation->resource ||
		    !operation->limit ||
		    operation->input_min > operation->input_max ||
		    operation->output_min > operation->output_max)
			return ENTELEA_E_INVALID;
		if (operation->input_max > ENTELEA_LOCAL_BYTES ||
		    operation->output_max > ENTELEA_LOCAL_BYTES)
			return ENTELEA_E_RANGE;
		for (j = 0; j < i; j++) {
			const struct entelea_local_operation *other;

			other = &config->operations[j];
			if (other->id == operation->id ||
			    (other->resource == operation->resource &&
			     other->limit != operation->limit))
				return ENTELEA_E_INVALID;
		}
	}
	for (i = 0; i < config->route_count; i++) {
		const struct entelea_host_route *route = &config->routes[i];

		if (!route->channel || !route->identity ||
		    !route->target.operation ||
		    !route->kind || (!!route->parent != !!route->root) ||
		    (route->parent && !route->request))
			return ENTELEA_E_INVALID;
	}
	return ENTELEA_OK;
}

static entelea_result_t validate(const struct entelea_host_runtime *runtime,
				 const struct entelea_runtime_config *config)
{
	const struct entelea_broker_storage *storage = &config->storage;
	const struct entelea_broker_runtime *ports = storage->runtime;

	if (!config->source || !config->record || storage->host ||
	    !storage->device_id || !storage->source_id || !storage->slots)
		return ENTELEA_E_INVALID;
	if (!config->attach || !config->detach || !config->handoff ||
	    !config->poll || !config->stop || !config->sync || !ports ||
	    !storage->journal || !ports->registered || !ports->resolve ||
	    !ports->invoke || !ports->verify ||
	    !!ports->reserve != !!ports->finish_reservation)
		return ENTELEA_E_UNAVAILABLE;
	if (!ports->writer || storage->slots > ENTELEA_BROKER_CAPACITY)
		return ENTELEA_E_RANGE;
	if (ports->writer == runtime->generation)
		return ENTELEA_E_STALE;
	if (config->workers < ENTELEA_LOCAL_WORKERS ||
	    config->action_capacity < storage->slots)
		return ENTELEA_E_UNSUPPORTED;
	/* 同一对象保留提交下界，不能原地替换账本或逻辑来源。 */
	if (runtime->storage.journal &&
	    (runtime->storage.journal != storage->journal ||
	     runtime->storage.device_id != storage->device_id ||
	     runtime->storage.source_id != storage->source_id))
		return ENTELEA_E_CONFLICT;
	return operations(config);
}

/* 启动撤回和正常退出共享逆序路径。解除失败时只允许再次尝试解除。 */
static entelea_result_t unwind(struct entelea_host_runtime *runtime)
{
	entelea_result_t rc;

	if (runtime->attached) {
		rc = runtime->config.detach(runtime->config.context);
		if (rc)
			return entelea_host_callback_result(rc);
		runtime->attached = false;
	}
	entelea_host_diagnostics_unbind(&runtime->diagnostics);
	entelea_host_clock_unbind(&runtime->clock);
	runtime->config = (struct entelea_runtime_config){ 0 };
	runtime->state = ENTELEA_HOST_STOPPED;
	return ENTELEA_OK;
}

static entelea_result_t install(struct entelea_host_runtime *runtime,
				const struct entelea_runtime_config *config)
{
	entelea_result_t rc, cleanup;

	runtime->state = ENTELEA_HOST_STARTING;
	runtime->config = *config;
	runtime->closing = false;
	rc = entelea_host_clock_bind(&runtime->clock, config->source,
				     config->current);
	if (!rc)
		rc = entelea_host_diagnostics_bind(&runtime->diagnostics,
						   config->record);
	if (!rc)
		rc = entelea_host_callback_result(config->attach(
			config->context, config->storage.runtime->writer));
	if (!rc) {
		runtime->attached = true;
		host_install(runtime);
		rc = host_restore(runtime);
	}
	if (rc) {
		cleanup = unwind(runtime);
		return cleanup ? cleanup : rc;
	}
	runtime->generation = runtime->ports.writer;
	runtime->sequence = 0;
	/* 发布就绪之前，所有公有入口只观察状态，不访问装配中的成员。 */
	runtime->state = ENTELEA_HOST_READY;
	return ENTELEA_OK;
}

entelea_result_t
entelea_host_runtime_start(struct entelea_host_runtime *runtime,
			   const struct entelea_runtime_config *config)
{
	entelea_result_t rc;

	if (!runtime || !config)
		return ENTELEA_E_INVALID;
	if (!host_try(&runtime->admin))
		return ENTELEA_E_BUSY;
	if (runtime->state != ENTELEA_HOST_STOPPED)
		return host_leave(&runtime->admin, ENTELEA_E_STATE);
	rc = validate(runtime, config);
	if (!rc)
		rc = install(runtime, config);
	return host_leave(&runtime->admin, rc);
}

/* 只有关停者可使两路同时停止。先排除锁外调用，再核对尚未消费的槽。 */
static bool drained(struct entelea_host_runtime *runtime)
{
	size_t i;

	if (runtime->local || runtime->actions || runtime->restricted ||
	    runtime->pending || runtime->reply.call != ENTELEA_LOCAL_IDLE)
		return false;
	for (i = 0; i < ENTELEA_LOCAL_SLOTS; i++)
		if (runtime->slots[i].id.sequence)
			return false;
	return true;
}

static entelea_result_t drain(struct entelea_host_runtime *runtime)
{
	entelea_result_t local, actions;
	bool pending;

	if (!host_try(&runtime->gate))
		return ENTELEA_E_BUSY;
	runtime->closing = true;
	runtime->state = ENTELEA_HOST_CLOSING;
	/* 已在途的回调仍可归并。不得从另一线程强行调用其清理端口。 */
	pending = runtime->actions || runtime->pending || runtime->restricted;
	host_leave(&runtime->gate, ENTELEA_OK);

	local = entelea_host_runtime_step_local(runtime);
	actions = entelea_host_runtime_step_broker(runtime);
	if (actions && actions != ENTELEA_E_UNAVAILABLE)
		return actions;
	if (local && local != ENTELEA_E_UNAVAILABLE &&
	    local != ENTELEA_E_NOT_SENT)
		return local;

	if (!host_try(&runtime->gate))
		return ENTELEA_E_BUSY;
	/* 至少给旧票据一次领取拒绝的机会，下次关闭再确认解绑。 */
	if (pending || !drained(runtime))
		return host_leave(&runtime->gate, ENTELEA_E_BUSY);
	/* 进入独占拆装期。若解除失败，后续 close 只重试 unwind。 */
	runtime->state = ENTELEA_HOST_STARTING;
	host_leave(&runtime->gate, ENTELEA_OK);
	return unwind(runtime);
}

entelea_result_t
entelea_host_runtime_close(struct entelea_host_runtime *runtime)
{
	entelea_result_t rc = ENTELEA_OK;

	if (!runtime)
		return ENTELEA_E_INVALID;
	if (!host_try(&runtime->admin))
		return ENTELEA_E_BUSY;
	if (runtime->state == ENTELEA_HOST_STARTING)
		rc = unwind(runtime);
	else if (host_active(runtime))
		rc = drain(runtime);
	return host_leave(&runtime->admin, rc);
}
