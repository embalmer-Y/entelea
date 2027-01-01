/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/app_discovery.h>

#include <entelea/action_request.h>

static bool ref_valid(const struct entelea_app_ref *ref)
{
	return ref->manager_generation && ref->slot && ref->generation;
}

static bool same_instance(const struct entelea_app_ref *left,
			  const struct entelea_app_ref *right)
{
	return left->manager_generation == right->manager_generation &&
	       left->slot == right->slot &&
	       left->generation == right->generation;
}

static bool operation_valid(const struct entelea_app_operation *operation)
{
	return operation->operation_id && operation->interface_version &&
	       operation->input_binding && operation->output_binding;
}

/* 区分接口不可用与字段含义错误。二者都不能靠解释同名字段来补救。 */
static entelea_result_t
match_operation(const struct entelea_app_operation *expected,
		const struct entelea_app_operation *actual)
{
	if (!operation_valid(expected) || !operation_valid(actual))
		return ENTELEA_E_INVALID;
	if (!expected->read_only || !actual->read_only)
		return ENTELEA_E_PERM;
	if (expected->operation_id != actual->operation_id ||
	    expected->interface_version != actual->interface_version)
		return ENTELEA_E_UNSUPPORTED;
	if (expected->input_binding != actual->input_binding ||
	    expected->output_binding != actual->output_binding)
		return ENTELEA_E_INVALID;
	return ENTELEA_OK;
}

/*
 * ready 只反映实例已经就绪。最近一次健康确认有独立有效期，
 * 上界刻度本身就不再可信，不能用上一次登记的成功替代当前检查。
 */
static entelea_result_t check_health(const struct entelea_app_context *context)
{
	const struct entelea_app_runtime *runtime = context->runtime;
	entelea_result_t result;
	int order;

	if (!runtime->ready)
		return ENTELEA_E_UNAVAILABLE;
	result = entelea_instant_compare(context->now, context->current,
					 runtime->healthy_until,
					 &runtime->timebase, context->current,
					 &order);
	if (result != ENTELEA_OK)
		return result;
	return order < 0 ? ENTELEA_OK : ENTELEA_E_UNAVAILABLE;
}

static entelea_result_t
check_package(const struct entelea_app_binding *entry,
	      const struct entelea_app_context *context)
{
	return entelea_delivery_check_qualification(&entry->package,
						    context->qualification,
						    context->now,
						    context->current);
}

/* 登记和查找共用同一条核对路径。健康与资格都可能在两次调用间失效。 */
static entelea_result_t
check_target(const struct entelea_app_binding *expected,
	     const struct entelea_app_context *context)
{
	const struct entelea_app_binding *active = &context->runtime->active;
	entelea_result_t result;

	if (!ref_valid(&expected->instance) || !ref_valid(&active->instance) ||
	    !expected->scope_id || !active->scope_id)
		return ENTELEA_E_INVALID;
	if (!same_instance(&expected->instance, &active->instance))
		return ENTELEA_E_STALE;
	if (expected->scope_id != active->scope_id)
		return ENTELEA_E_PERM;

	/*
	 * 分别与同一份当前资格核对。只查旧登记会漏掉载荷被换，
	 * 只查实际部署则会让已获资格的新包继承旧包的语义验证。
	 */
	result = check_package(expected, context);
	if (result != ENTELEA_OK)
		return result;
	result = check_package(active, context);
	if (result != ENTELEA_OK)
		return result;

	result = match_operation(&expected->operation, &active->operation);
	if (result != ENTELEA_OK)
		return result;
	return check_health(context);
}

entelea_result_t
entelea_app_register(struct entelea_app_registry *registry,
		     const struct entelea_app_binding *verified,
		     const struct entelea_app_context *context)
{
	const struct entelea_app_binding *old;
	entelea_result_t result;

	if (!registry || !verified || !context || !context->runtime ||
	    !context->qualification)
		return ENTELEA_E_INVALID;

	if (registry->registered) {
		old = &registry->entry;
		if (!ref_valid(&verified->instance) || !verified->scope_id ||
		    !operation_valid(&verified->operation))
			return ENTELEA_E_INVALID;
		if (!same_instance(&old->instance, &verified->instance))
			return ENTELEA_E_STALE;
		result = match_operation(&old->operation, &verified->operation);
		if (old->scope_id != verified->scope_id || result != ENTELEA_OK)
			return ENTELEA_E_CONFLICT;
	}

	result = check_target(verified, context);
	if (result != ENTELEA_OK)
		return result;
	if (registry->registered) {
		/* 新绑定已与当前资格完全一致，旧包也须匹配才能视为重投。 */
		if (check_package(&registry->entry, context) != ENTELEA_OK)
			return ENTELEA_E_CONFLICT;
		return ENTELEA_OK;
	}

	registry->entry = *verified;
	registry->registered = true;
	return ENTELEA_OK;
}

static entelea_result_t
match_query(const struct entelea_app_query *query,
	    const struct entelea_app_binding *entry)
{
	const struct entelea_app_ref *ref = &query->instance;

	if (query->app_id != entry->package.app_id)
		return ENTELEA_E_UNSUPPORTED;
	/* 只有三项全零才是首次发现。部分缺失不能退回到重新选实例。 */
	if (ref->manager_generation || ref->slot || ref->generation) {
		if (!ref_valid(ref))
			return ENTELEA_E_INVALID;
		if (!same_instance(ref, &entry->instance))
			return ENTELEA_E_STALE;
	}
	return match_operation(&query->operation, &entry->operation);
}

entelea_result_t
entelea_app_resolve(const struct entelea_app_registry *registry,
		    const struct entelea_app_query *query,
		    const struct entelea_identity_channel *channel,
		    const struct entelea_identity_binding *binding,
		    const struct entelea_app_context *context,
		    struct entelea_app_match *out)
{
	struct entelea_principal caller;
	const struct entelea_app_binding *entry;
	entelea_result_t result;

	if (!registry || !query || !channel || !binding || !context ||
	    !context->runtime || !context->qualification || !out)
		return ENTELEA_E_INVALID;
	if (query->target_kind != ENTELEA_ACTION_APP_OPERATION ||
	    !query->app_id)
		return ENTELEA_E_INVALID;
	if (query->identity_supplied)
		return ENTELEA_E_PERM;

	/* 先核实通道。不能让未验证的主体通过差异错误枚举登记内容。 */
	result = entelea_identity_resolve(channel, binding, context->now,
					  context->current, &caller);
	if (result != ENTELEA_OK)
		return result;
	if (!registry->registered)
		return ENTELEA_E_UNAVAILABLE;
	entry = &registry->entry;
	if (caller.device_id != entry->package.device_id ||
	    caller.scope_id != entry->scope_id)
		return ENTELEA_E_PERM;

	result = match_query(query, entry);
	if (result != ENTELEA_OK)
		return result;
	result = check_target(entry, context);
	if (result != ENTELEA_OK)
		return result;

	/* 所有输入已核实。只返回本次匹配的事实，不把通道地址带出去。 */
	out->caller = caller;
	out->target = *entry;
	return ENTELEA_OK;
}
