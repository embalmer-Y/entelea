/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

/*
 * 同步端口只允许成功或已定义的负结果码。把未知码和意外的
 * PENDING 归为端口违反合同，不能直接写入失败回执。
 */
entelea_result_t broker_status(entelea_result_t rc)
{
	return rc <= 0 && entelea_result_is_valid(rc) ? rc : ENTELEA_E_STATE;
}

/*
 * 本机快照与宿主登记要同时匹配。前者阻止原地改配置后跳过恢复，
 * 后者阻止旧进程继续使用此前合法的来源号。最终写入还需介质核权。
 */
entelea_result_t broker_writer(const struct entelea_broker *broker)
{
	const struct entelea_broker_storage *storage = broker->storage;
	const struct entelea_broker_runtime *ports;

	if (!storage || !storage->runtime)
		return ENTELEA_E_UNAVAILABLE;
	ports = storage->runtime;
	if (!ports->writer)
		return ENTELEA_E_RANGE;
	if (broker->writer != ports->writer)
		return ENTELEA_E_STALE;
	if (!ports->registered)
		return ENTELEA_E_UNAVAILABLE;
	return broker_status(ports->registered(ports->context,
					       storage->device_id,
					       storage->source_id,
					       ports->writer));
}

bool broker_scope(const struct entelea_broker_scope *left,
		  const struct entelea_broker_scope *right)
{
	return left->purpose == right->purpose &&
	       left->origin == right->origin &&
	       left->destination == right->destination &&
	       left->category == right->category &&
	       left->filter == right->filter && left->zone == right->zone;
}

bool broker_fits(const struct entelea_cost *need,
		 const struct entelea_cost *limit)
{
	size_t i;

	for (i = 0; i < ENTELEA_COST_COUNT; i++)
		if (need->value[i] > limit->value[i])
			return false;
	return true;
}

/*
 * 只累加临时账。任一维度可能回绕时丢弃整次试算，
 * 不能把已经累加的前几项发布为服务的当前用量。
 */
static bool add(struct entelea_cost *sum, const struct entelea_cost *cost)
{
	size_t i;

	for (i = 0; i < ENTELEA_COST_COUNT; i++) {
		if (cost->value[i] > UINT64_MAX - sum->value[i])
			return false;
		sum->value[i] += cost->value[i];
	}
	return true;
}

/*
 * 父节点先于子节点入账。逆序累计一次就能核查整棵树，不能把同一份
 * 根预算同时作为子节点的新额度。执行端只上报自身用量，不含子树。
 * 回收后只有内存和进程可复用，消耗量留在父级和设备账上。
 */
entelea_result_t broker_account(struct entelea_broker *broker)
{
	struct entelea_cost sum[ENTELEA_BROKER_TOTAL] = { 0 };
	struct entelea_cost total = { 0 };
	const struct entelea_broker_storage *storage = broker->storage;
	size_t slots = 0, i, j;

	for (i = broker->count; i-- > 0;) {
		const struct entelea_admission_entry *entry =
			&broker->entries[i];
		const struct entelea_broker_proposal *proposal =
			&entry->proposal;
		struct entelea_cost own = entry->view.usage;

		/* 控制请求另有索引和存储预留，普通槽占满时仍能取消。 */
		if (proposal->cancel_id)
			continue;
		if (entry->view.released) {
			own.value[ENTELEA_COST_MEMORY] = 0;
			own.value[ENTELEA_COST_PROCESS] = 0;
		} else {
			slots++;
			/* 逐项回报可能滞后，按许可和实报中的较大值暂占。 */
			for (j = 0; j < ENTELEA_COST_COUNT; j++)
				if (own.value[j] < entry->reserved.value[j])
					own.value[j] = entry->reserved.value[j];
		}
		if (!add(&sum[i], &own) ||
		    !broker_fits(&sum[i], &proposal->budget))
			return ENTELEA_E_BUSY;

		/*
		 * 子树先核对实际需求，再将未释放节点的整份上限计入
		 * 父级。这样两个兄弟请求不能分别花掉同一份余额。
		 */
		if (!entry->view.released)
			sum[i] = proposal->budget;
		if (!proposal->parent) {
			if (!add(&total, &sum[i]))
				return ENTELEA_E_BUSY;
			continue;
		}
		for (j = 0; j < i; j++)
			if (broker->entries[j].receipt.request_id ==
			    proposal->parent)
				break;
		if (j == i || broker->entries[j].proposal.cancel_id)
			return ENTELEA_E_CONFLICT;
		if (!add(&sum[j], &sum[i]))
			return ENTELEA_E_BUSY;
	}
	if (slots > storage->slots ||
	    !broker_fits(&total, &storage->runtime->limit) ||
	    total.value[0] > storage->capacity.cpu_us ||
	    total.value[1] > storage->capacity.memory_bytes)
		return ENTELEA_E_BUSY;
	broker->charged = total;
	broker->held_slots = slots;
	broker->held.cpu_us = total.value[0];
	broker->held.memory_bytes = total.value[1];
	return ENTELEA_OK;
}

/*
 * 资源已按编号严格递增，逐位置比较才能同时排除缺项、额外项和
 * 不同修订号。先核对整组用途条件，避免从多份授权中各取一部分。
 */
static bool covers(const struct entelea_broker_grant *grant,
		   const struct entelea_broker_proposal *proposal)
{
	size_t i;

	if (grant->denied || !broker_scope(&grant->scope, &proposal->scope) ||
	    grant->count != proposal->count ||
	    !broker_fits(&proposal->budget, &grant->limit))
		return false;
	for (i = 0; i < proposal->count; i++) {
		const struct entelea_resource_request *granted =
			&grant->resources[i];
		const struct entelea_resource_request *requested =
			&proposal->resources[i];

		if (granted->resource != requested->resource ||
		    granted->access != requested->access ||
		    granted->constraint != requested->constraint ||
		    granted->revision != requested->revision)
			return false;
	}
	return true;
}

/*
 * 普通操作权限不能代替维护、后台或出口许可。先判断是否获准，
 * 再判断执行端能力是否齐全，避免缺少设备掩盖明确拒绝。
 */
static entelea_result_t
check_constraints(const struct entelea_broker_proposal *proposal,
		  const struct entelea_broker_rule *rule)
{
	const struct entelea_broker_scope *scope = &proposal->scope;
	uint64_t flags = proposal->flags;

	if ((flags & ENTELEA_OP_PROTECTED) && !rule->maintenance)
		return ENTELEA_E_PERM;
	if ((flags & ENTELEA_OP_BACKGROUND) &&
	    (!rule->background || proposal->parent))
		return ENTELEA_E_PERM;
	if ((flags & ENTELEA_OP_EXPORT) &&
	    (!rule->egress || !scope->destination || !scope->origin ||
	     !scope->filter || !scope->category))
		return ENTELEA_E_PERM;
	/* 允许缺省预测时，仍须有可追溯的缺失原因。 */
	if (!proposal->prediction &&
	    ((flags & ENTELEA_OP_PREDICTION) || !rule->missing_reason))
		return ENTELEA_E_PERM;

	if (!rule->stop_window)
		return ENTELEA_E_UNAVAILABLE;
	if (proposal->effect == 2 &&
	    (!rule->channel || !rule->sensor || !rule->window ||
	     !proposal->observation ||
	     !memcmp(rule->command, (uint8_t[32]){ 0 }, 32)))
		return ENTELEA_E_UNAVAILABLE;
	if ((flags & ENTELEA_OP_STREAM) &&
	    (!rule->interval || !proposal->budget.value[ENTELEA_COST_UNITS]))
		return ENTELEA_E_UNAVAILABLE;
	return ENTELEA_OK;
}

/* 核准的映射、限制和可观察效果来自操作目录。逐份检查完整元组。 */
static entelea_result_t match(const struct entelea_broker_proposal *proposal,
			      const struct entelea_broker_rule *rule)
{
	const struct entelea_call_target *target = &proposal->target;
	const struct entelea_call_target *registered = &rule->target;
	size_t i;

	if (rule->kind != proposal->request.target_kind ||
	    target->app != registered->app ||
	    target->operation != registered->operation ||
	    target->version != registered->version)
		return ENTELEA_E_UNSUPPORTED;
	if (!rule->revision || target->manager != registered->manager ||
	    target->slot != registered->slot ||
	    target->generation != registered->generation ||
	    proposal->model != rule->model)
		return ENTELEA_E_STALE;
	if (target->input != registered->input ||
	    target->output != registered->output)
		return ENTELEA_E_INVALID;
	if (!rule->enabled || target->device != registered->device ||
	    proposal->flags != rule->flags ||
	    proposal->risk != rule->risk || proposal->effect != rule->effect ||
	    proposal->work != rule->work || proposal->parent != rule->parent ||
	    proposal->root != rule->root ||
	    proposal->observation != rule->observation ||
	    proposal->prediction != rule->prediction ||
	    !covers(&rule->required, proposal))
		return ENTELEA_E_PERM;
	/* 声明、策略、运行范围和审批许可必须逐份覆盖整个申请。 */
	for (i = 0; i < sizeof(rule->grants) / sizeof(rule->grants[0]); i++)
		if (!covers(&rule->grants[i], proposal))
			return ENTELEA_E_PERM;
	return check_constraints(proposal, rule);
}

/*
 * 审批绑定完整规范调用。即使主体和许可编号未变，参数、目标、
 * 预算或委托链发生变化也不能沿用旧摘要。到达过期刻度即失效。
 */
static entelea_result_t approval(const struct entelea_broker_context *context,
				 const struct entelea_admission_entry *entry)
{
	const struct entelea_broker_proposal *proposal = &entry->proposal;
	const struct entelea_broker_policy *policy = context->policy;
	const struct entelea_broker_approval *approval = context->approval;
	entelea_result_t rc;
	int order;

	if (!approval || !approval->active ||
	    !broker_same(&entry->owner, &approval->principal) ||
	    approval->approval != proposal->approval ||
	    approval->permit != proposal->permit ||
	    memcmp(entry->digest, approval->call_digest, 32) ||
	    proposal->profile != policy->profile ||
	    proposal->key != policy->key_id)
		return ENTELEA_E_PERM;
	if (proposal->epoch != policy->profile_epoch)
		return ENTELEA_E_STALE;
	rc = broker_binding(context, proposal);
	if (rc)
		return rc;
	rc = entelea_instant_compare(entry->observed, &entry->timebase,
				     approval->expires,
				     &approval->timebase,
				     &entry->timebase, &order);
	if (rc || order >= 0)
		return rc ? rc : ENTELEA_E_STALE;
	if (!context->adapter_available && !proposal->cancel_id)
		return ENTELEA_E_UNSUPPORTED;
	return proposal->scope.purpose ? ENTELEA_OK :
		broker_observer(context, &entry->call);
}

/*
 * 首次受理时保存可信时基，之后只能用新读数与原快照比较。读数连续就
 * 更新 observed，即使接下来发现期限已到或授权失效，停止仍需按它计时。
 */
static entelea_result_t
check_deadline(struct entelea_admission_entry *entry,
	       const struct entelea_app_context *sample, bool first)
{
	const struct entelea_timebase *saved = &entry->timebase;
	entelea_result_t rc;

	if (!sample || !sample->current)
		return ENTELEA_E_UNAVAILABLE;
	if (first) {
		entry->timebase = *sample->current;
		entry->observed = sample->now;
		entry->born = sample->now.ticks;
	}
	rc = entelea_clock_check_progress(entry->observed, saved, sample->now,
					  sample->current);
	if (rc)
		return rc;
	entry->observed = sample->now;
	return entelea_action_deadline_check(entry->proposal.request.deadline,
					     saved, entry->observed,
					     saved, saved);
}

/*
 * 初次核准后固定执行与回读条件。后续目录即使仍允许该请求，也不能把
 * 原许可用于不同的命令、通道、传感器代次或时窗。missing 记录受理时
 * 的缺省依据，当前是否允许缺省由 match 每次核实。
 */
static entelea_result_t
bind_rule(struct entelea_admission_entry *entry,
	  const struct entelea_broker_rule *rule, bool first)
{
	if (first) {
		entry->revision = rule->revision;
		entry->channel = rule->channel;
		entry->sensor = rule->sensor;
		entry->window = rule->window;
		entry->interval = rule->interval;
		entry->stop_window = rule->stop_window;
		entry->cooperative = rule->cooperative;
		entry->missing = rule->missing_reason;
		memcpy(entry->command, rule->command, sizeof(entry->command));
		return ENTELEA_OK;
	}
	if (entry->revision != rule->revision ||
	    entry->channel != rule->channel || entry->sensor != rule->sensor ||
	    entry->window != rule->window ||
	    entry->interval != rule->interval ||
	    entry->stop_window != rule->stop_window ||
	    entry->cooperative != rule->cooperative ||
	    memcmp(entry->command, rule->command, sizeof(entry->command)))
		return ENTELEA_E_STALE;
	return ENTELEA_OK;
}

/*
 * 每一层都按当前登记重新取证。context 中借用的地址只在本次核验期间
 * 有效，下一次 resolve 可能覆盖它们。上层只使用核验成功的规则副本。
 */
static entelea_result_t check_one(struct entelea_broker *broker,
				  struct entelea_admission_entry *entry,
				  struct entelea_broker_rule *rule, bool first)
{
	const struct entelea_broker_runtime *ports = broker->storage->runtime;
	struct entelea_broker_context context = { 0 };
	struct entelea_principal principal;
	entelea_result_t rc;

	*rule = (struct entelea_broker_rule){ 0 };
	if (!ports->resolve || !ports->verify || !ports->invoke)
		return ENTELEA_E_UNAVAILABLE;
	rc = ports->resolve(ports->context, &entry->owner, &entry->proposal,
			    &context, rule);
	if (rc)
		return broker_status(rc);

	/* 时钟或期限失败优先，未经身份核实的主体不能进入审批检查。 */
	rc = check_deadline(entry, context.current, first);
	if (!rc)
		rc = broker_identify(broker, &context, &principal);
	if (rc)
		return rc;
	if (context.source_id != broker->storage->source_id ||
	    !broker_same(&principal, &entry->owner))
		return ENTELEA_E_PERM;
	rc = approval(&context, entry);
	if (!rc)
		rc = match(&entry->proposal, rule);
	if (rc)
		return rc;
	return bind_rule(entry, rule, first);
}

/* 提交时必须再次查找，不能沿用取得排队资格时看到的父项。 */
struct entelea_admission_entry *
broker_live_parent(struct entelea_broker *broker,
		   const struct entelea_broker_proposal *proposal)
{
	struct entelea_admission_entry *parent;
	uint64_t root;

	parent = broker_find(broker, proposal->parent, 0);
	if (!parent || parent->restored || parent->done ||
	    parent->view.reason ||
	    parent->receipt.state != ENTELEA_RECEIPT_STATE_RUNNING ||
	    broker_cancelling(broker, parent->receipt.request_id))
		return NULL;
	root = parent->proposal.root ? parent->proposal.root :
		parent->receipt.request_id;
	return root == proposal->root ? parent : NULL;
}

/*
 * 沿直接父请求逐层复核。每一步都要验证实际发起者是上一级的
 * 执行主体，并核对本级委托范围。知道根请求号不能跳过中间约束。
 * 深度从当前请求算起，损坏的循环引用也必须在固定次数内退出。
 */
entelea_result_t broker_check(struct entelea_broker *broker,
			      struct entelea_admission_entry *entry, bool first)
{
	struct entelea_broker_rule rule;
	entelea_result_t rc = broker_writer(broker);
	size_t depth = 1;

	if (rc)
		return rc;
	rc = check_one(broker, entry, &rule, first);
	while (!rc && entry->proposal.parent) {
		const struct entelea_broker_proposal *proposal =
			&entry->proposal;
		struct entelea_admission_entry *ancestor;
		entelea_instant_t end;

		if (++depth > ENTELEA_BROKER_CAPACITY)
			return ENTELEA_E_PERM;
		ancestor = broker_live_parent(broker, proposal);
		if (!ancestor || ancestor == entry)
			return ENTELEA_E_PERM;
		end = ancestor->proposal.request.deadline;
		if (entry->timebase.clock_id != ancestor->timebase.clock_id ||
		    entry->timebase.epoch != ancestor->timebase.epoch ||
		    entry->timebase.ticks_per_second !=
		    ancestor->timebase.ticks_per_second)
			return ENTELEA_E_STALE;

		/*
		 * 父级限时，子级必须同域且不晚于父级。子级全零时钟号
		 * 在这里也会不匹配，不能借缺省值绕过上游期限。
		 */
		if (end.clock_id &&
		    (end.clock_id != proposal->request.deadline.clock_id ||
		     end.ticks < proposal->request.deadline.ticks))
			return ENTELEA_E_PERM;
		rc = check_one(broker, ancestor, &rule, false);
		if (!rc && (!broker_same(&rule.executor, &entry->owner) ||
			    !covers(&rule.delegation, proposal)))
			return ENTELEA_E_PERM;
		entry = ancestor;
	}
	return rc;
}
