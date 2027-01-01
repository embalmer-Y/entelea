/* SPDX-License-Identifier: Apache-2.0 */
#include "runtime_internal.h"

#include <string.h>

static bool same_target(const struct entelea_call_target *left,
			const struct entelea_call_target *right)
{
	return left->device == right->device && left->app == right->app &&
	       left->manager == right->manager && left->slot == right->slot &&
	       left->generation == right->generation &&
	       left->operation == right->operation &&
	       left->version == right->version && left->input == right->input &&
	       left->output == right->output;
}

/* 这里只匹配可信私有通道和本地缓存。父项是否仍在运行由 Broker 查表。 */
static enum entelea_queue_group
classify(void *context, const struct entelea_broker_context *caller,
	 const struct entelea_principal *owner,
	 const struct entelea_broker_proposal *proposal)
{
	struct entelea_host_runtime *runtime = context;
	size_t i;

	for (i = 0; i < runtime->config.route_count; i++) {
		const struct entelea_host_route *route =
			&runtime->config.routes[i];

		if (caller->channel != route->channel ||
		    caller->identity != route->identity ||
		    owner->device_id != route->target.device ||
		    route->kind != proposal->request.target_kind ||
		    !same_target(&route->target, &proposal->target) ||
		    (route->request &&
		     route->request != proposal->request.request_id) ||
		    route->parent != proposal->parent ||
		    route->root != proposal->root)
			continue;
		if (route->parent)
			return ENTELEA_QUEUE_CHILD;
		if (route->brief)
			return ENTELEA_QUEUE_SHORT;
	}
	return ENTELEA_QUEUE_GENERAL;
}

/* 保留原服务上下文。登记、实时许可与证明资格均由独立提供方回答。 */
static entelea_result_t registered(void *context, uint64_t device,
				   uint64_t source, uint64_t writer)
{
	struct entelea_host_runtime *runtime = context;
	const struct entelea_broker_runtime *ports = &runtime->backend;

	return ports->registered(ports->context, device, source, writer);
}

static entelea_result_t resolve(void *context,
				const struct entelea_principal *owner,
				const struct entelea_broker_proposal *proposal,
				struct entelea_broker_context *current,
				struct entelea_broker_rule *rule)
{
	struct entelea_host_runtime *runtime = context;
	const struct entelea_broker_runtime *ports = &runtime->backend;

	return ports->resolve(ports->context, owner, proposal, current, rule);
}

static entelea_result_t verify(void *context,
			       const struct entelea_broker_evidence *evidence)
{
	struct entelea_host_runtime *runtime = context;
	const struct entelea_broker_runtime *ports = &runtime->backend;

	return ports->verify(ports->context, evidence);
}

static bool same_work(const struct entelea_broker_ref *left,
		      const struct entelea_broker_ref *right)
{
	return left->device == right->device && left->source == right->source &&
	       left->request == right->request &&
	       left->generation == right->generation &&
	       left->writer == right->writer;
}

/*
 * 重建后首次进入的端口可能是停止、轮询或消费确认。仅重建索引和
 * 只读副本，不能把查到旧引用解释成宿主可以再次交接。
 */
static struct entelea_action_work *
locate(struct entelea_host_runtime *runtime,
       const struct entelea_broker_job *job)
{
	struct entelea_action_work *empty = NULL;
	size_t i;

	for (i = 0; i < ENTELEA_BROKER_CAPACITY; i++) {
		struct entelea_action_work *work = &runtime->work[i];

		if (same_work(&work->ref, &job->ref))
			return work;
		if (!work->ref.request)
			empty = work;
	}
	if (empty) {
		empty->ref = job->ref;
		empty->proposal = *job->proposal;
		empty->revision = job->revision;
		empty->sequence = job->sequence;
		memcpy(empty->command, job->command, sizeof(empty->command));
	}
	return empty;
}

/*
 * 交接及逐项提交在调用之前消耗本次尝试。即便后端返回错误，
 * 也可能已经实际执行。只有停止与消费确认可按原引用重试。
 */
static entelea_result_t reserve(struct entelea_host_runtime *runtime,
				struct entelea_action_work *work,
				const struct entelea_broker_job *job,
				uint32_t operation)
{
	if (job->revision != work->revision || job->sequence < work->sequence ||
	    memcmp(job->command, work->command, sizeof(work->command)))
		return ENTELEA_E_CONFLICT;
	switch (operation) {
	case ENTELEA_PREPARE:
		if (work->prepared || work->attempted || work->interrupted)
			return ENTELEA_E_STATE;
		break;
	case ENTELEA_DISPATCH:
		if (!work->prepared || work->attempted || work->interrupted)
			return ENTELEA_E_STATE;
		break;
	case ENTELEA_COMMIT_ITEM:
		if (!work->attempted || work->interrupted || !job->item ||
		    job->item->sequence != job->sequence ||
		    job->item->sequence <= work->item)
			return ENTELEA_E_CONFLICT;
		break;
	default:
		return ENTELEA_OK;
	}

	/* 此处与关闭按原子标记排序。执行端仍须在实际提交边界再判权。 */
	if (runtime->closing || runtime->restricted)
		return ENTELEA_E_STATE;
	if (operation == ENTELEA_DISPATCH)
		work->attempted = true;
	if (operation == ENTELEA_COMMIT_ITEM)
		work->item = job->item->sequence;
	return ENTELEA_OK;
}

static entelea_result_t invoke(void *context, uint32_t operation,
			       const struct entelea_broker_job *job,
			       struct entelea_broker_evidence *out)
{
	struct entelea_host_runtime *runtime = context;
	const struct entelea_broker_runtime *ports = &runtime->backend;
	struct entelea_action_work *work = locate(runtime, job);
	struct entelea_broker_job copy = *job;
	entelea_result_t rc;

	if (!work)
		return ENTELEA_E_BUSY;
	rc = reserve(runtime, work, job, operation);
	if (rc)
		return rc;
	copy.proposal = &work->proposal;
	copy.command = work->command;
	rc = ports->invoke(ports->context, operation, &copy, out);
	if (rc)
		return rc;

	switch (operation) {
	case ENTELEA_PREPARE:
		work->prepared = true;
		break;
	case ENTELEA_INTERRUPT:
		work->interrupted = true;
		work->prepared = false;
		break;
	case ENTELEA_ACK_RESULT:
		work->acknowledged = true;
		break;
	case ENTELEA_POLL:
		/* 不让另一引用的事实进入验证路径。确认游标仍以落账为准。 */
		if (!same_work(&out->ref, &work->ref))
			return ENTELEA_E_CONFLICT;
		work->evidence = *out;
		break;
	}
	return ENTELEA_OK;
}

/* 受理预留使用原装配上下文，不能提前创建只在交接后使用的 work。 */
static entelea_result_t reserve_call(void *context,
				     const struct entelea_broker_job *job)
{
	struct entelea_host_runtime *runtime = context;
	const struct entelea_broker_runtime *ports = &runtime->backend;

	return ports->reserve(ports->context, job);
}

static void finish_call(void *context, const struct entelea_broker_ref *ref,
			enum entelea_reservation_outcome outcome)
{
	struct entelea_host_runtime *runtime = context;
	const struct entelea_broker_runtime *ports = &runtime->backend;

	ports->finish_reservation(ports->context, ref, outcome);
}

void host_install(struct entelea_host_runtime *runtime)
{
	runtime->binding = (struct entelea_broker_host){
		.closing = &runtime->closing, .paused = &runtime->restricted,
		.classify = classify,
	};
	runtime->backend = *runtime->config.storage.runtime;
	runtime->ports = runtime->backend;
	runtime->ports.context = runtime;
	runtime->ports.registered = registered;
	runtime->ports.resolve = resolve;
	runtime->ports.verify = verify;
	runtime->ports.invoke = invoke;
	if (runtime->backend.reserve) {
		runtime->ports.reserve = reserve_call;
		runtime->ports.finish_reservation = finish_call;
	}
	runtime->storage = runtime->config.storage;
	runtime->storage.runtime = &runtime->ports;
	runtime->storage.host = &runtime->binding;
}

static const struct entelea_broker_position *
position(const struct entelea_broker_progress *progress,
	 const struct entelea_broker_ref *ref)
{
	size_t i;

	for (i = 0; i < progress->count; i++)
		if (same_work(ref, &progress->positions[i].ref))
			return &progress->positions[i];
	return NULL;
}

/* 先整体核对，后通知来源。任一引用缺失都不能部分归还。 */
static entelea_result_t synchronize(struct entelea_host_runtime *runtime)
{
	struct entelea_broker_progress progress;
	const struct entelea_broker_position *at[ENTELEA_BROKER_CAPACITY];
	entelea_result_t rc;
	size_t i;

	rc = entelea_broker_progress(&runtime->broker, &runtime->binding,
				     &progress);
	if (rc)
		return rc;
	for (i = 0; i < ENTELEA_BROKER_CAPACITY; i++) {
		const struct entelea_action_work *work = &runtime->work[i];

		if (!work->ref.request)
			continue;
		at[i] = position(&progress, &work->ref);
		if (!at[i] || at[i]->sequence < work->sequence)
			return ENTELEA_E_CONFLICT;
	}
	rc = runtime->config.sync(runtime->config.context, &progress);
	if (rc)
		return entelea_host_callback_result(rc);
	for (i = 0; i < ENTELEA_BROKER_CAPACITY; i++) {
		struct entelea_action_work *work = &runtime->work[i];

		if (!work->ref.request)
			continue;
		work->sequence = at[i]->sequence;
		if (work->evidence.sequence <= work->sequence)
			work->evidence = (struct entelea_broker_evidence){ 0 };
		if (at[i]->released)
			*work = (struct entelea_action_work){ 0 };
	}
	runtime->pending = progress.pending;
	return ENTELEA_OK;
}

entelea_result_t host_restore(struct entelea_host_runtime *runtime)
{
	entelea_result_t rc = entelea_broker_recover(&runtime->broker,
						     &runtime->storage);

	if (!rc)
		rc = synchronize(runtime);
	runtime->restricted = rc != ENTELEA_OK;
	return rc;
}

/* actions 保护整个适配器的借用期。入口锁不跨 Broker、介质或同步端口。 */
static entelea_result_t acquire(struct entelea_host_runtime *runtime)
{
	if (!runtime)
		return ENTELEA_E_INVALID;
	if (!host_try(&runtime->gate))
		return ENTELEA_E_BUSY;
	if (!host_active(runtime))
		return host_leave(&runtime->gate, ENTELEA_E_STATE);
	if (!host_try(&runtime->actions))
		return host_leave(&runtime->gate, ENTELEA_E_BUSY);
	return host_leave(&runtime->gate, ENTELEA_OK);
}

entelea_result_t
entelea_host_runtime_recover(struct entelea_host_runtime *runtime)
{
	entelea_result_t rc = acquire(runtime);

	if (rc)
		return rc;
	return host_leave(&runtime->actions, host_restore(runtime));
}

entelea_result_t
entelea_host_runtime_step_broker(struct entelea_host_runtime *runtime)
{
	entelea_result_t rc = acquire(runtime);
	entelea_result_t sync;

	if (rc)
		return rc;
	/*
	 * 隔离中的 Broker 仍须尝试停止。外部对账失败时先重试确认，
	 * 未核清前不允许把新请求交给执行端。
	 */
	if (runtime->restricted) {
		sync = synchronize(runtime);
		runtime->restricted = sync != ENTELEA_OK;
	}
	rc = entelea_broker_step(&runtime->broker);
	sync = synchronize(runtime);
	runtime->restricted = sync != ENTELEA_OK;
	if (sync && (sync != ENTELEA_E_STATE || rc >= 0 ||
		     rc == ENTELEA_E_UNAVAILABLE))
		rc = sync;
	return host_leave(&runtime->actions, rc);
}

entelea_result_t
entelea_host_runtime_enqueue(struct entelea_host_runtime *runtime,
			     const struct entelea_broker_context *context,
			     const struct entelea_broker_proposal *proposal,
			     struct entelea_broker_ticket *out)
{
	entelea_result_t rc;

	if (!context || !proposal || !out)
		return ENTELEA_E_INVALID;
	rc = acquire(runtime);
	if (rc)
		return rc;
	if (runtime->closing || (runtime->restricted && !proposal->cancel_id))
		rc = ENTELEA_E_STATE;
	else
		rc = entelea_broker_enqueue(&runtime->broker,
					    context, proposal, out);
	if (!rc)
		runtime->pending = true;
	return host_leave(&runtime->actions, rc);
}

entelea_result_t
entelea_host_runtime_take(struct entelea_host_runtime *runtime,
			  const struct entelea_broker_context *context,
			  struct entelea_broker_ticket ticket,
			  struct entelea_admission *out)
{
	entelea_result_t rc = acquire(runtime);

	if (rc)
		return rc;
	rc = entelea_broker_take(&runtime->broker, context, ticket, out);
	return host_leave(&runtime->actions, rc);
}

entelea_result_t
entelea_host_runtime_inspect(struct entelea_host_runtime *runtime,
			     const struct entelea_broker_context *context,
			     uint64_t request_id,
			     struct entelea_broker_view *out)
{
	entelea_result_t rc = acquire(runtime);

	if (rc)
		return rc;
	rc = entelea_broker_inspect(&runtime->broker, context, request_id, out);
	return host_leave(&runtime->actions, rc);
}
